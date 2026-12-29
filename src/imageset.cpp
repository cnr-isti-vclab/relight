#include "imageset.h"
#include "dome.h"
#include "image_decoder.h"
#include "project.h"
#include "colorprofile.h"
#include "icc_profiles.h"
#include "exif.h"

#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QVariant>

#include <string>
#include <set>
#include <iostream>
#include <cmath>


#include <assert.h>
using namespace std;
using namespace Eigen;

ImageSet::ImageSet(const char *path) {
	if(path)
		initFromFolder(path);
}

ImageSet::~ImageSet() {
	if(color_transform)
		cmsDeleteTransform(color_transform);
	if(output_color_transform)
		cmsDeleteTransform(output_color_transform);
	if(output_color_transform_float)
		cmsDeleteTransform(output_color_transform_float);

	//TODO decoders should take care to properly finish
	for(ImageDecoder *dec: decoders)
		delete dec;
}



bool ImageSet::initFromFolder(const char *_path, int skip_image) {

	QDir dir(_path);

	QStringList img_ext;
	for(const std::string &e: ImageDecoder::supportedExtensions()) {
		QString qe = QString::fromStdString(e);
		img_ext << "*." + qe << "*." + qe.toUpper();
	}
	images = dir.entryList(img_ext);

	if(skip_image >= 0)
		images.removeAt(skip_image);

	return initImages(_path);
}

bool ImageSet::initFromProject(Project &project) {

	vector<bool> visibles;
	for(Image &img: project.images) {
		if(img.skip)
			continue;
		visibles.push_back(img.visible);
		if(img.visible) {
			images.push_back(img.filename);
		}
	}
	//The code is a bit messy: initImages will read the focal length, but we need to use the project.
	initImages(project.dir.absolutePath().toStdString().c_str(), project.forced_input_colorspace);
	lens = project.lens;

	// replicate project-level compensation settings into this ImageSet
	compensateVignettingEnabled = project.compensateVignettingEnabled;
	compensateIntensityEnabled = project.compensateIntensityEnabled;

	initFromDome(project.dome);
	if(lights1.size() != visibles.size()) {
		throw QString("Number of lights in dome needs to be equal to the number of images");
	}
	int count = 0;
	for(size_t i = 0; i < lights1.size(); i++) {
		if(visibles[i])
			lights1[count++] = lights1[i];
	}
	lights1.resize(count);
	return true;
}

bool ImageSet::initFromProject(QJsonObject &obj, const QString &filename) {

	QFileInfo info(filename);
	QDir folder = info.dir();
	path = QString(folder.absolutePath());
	folder.cd(obj["folder"].toString());

	for(auto img: obj["images"].toArray()) {
		auto image = img.toObject();

		bool skip = image["skip"].toBool();
		if(skip)
			continue;

		QString filename = image["filename"].toString();

		QFileInfo imginfo(folder.filePath(filename));
		if(!imginfo.exists())
			throw QString("Could not find the image: " + filename) + " in folder: " + folder.absolutePath();

		images.push_back(filename);
	}
	Project::ForcedInputColorspace force_colorspace = Project::FORCE_NONE;
	if(obj.contains("forcedInputColorspace")) {
		QString forced = obj["forcedInputColorspace"].toString();
		if(forced == "linear")
			force_colorspace = Project::FORCE_LINEAR;
		else if(forced == "srgb")
			force_colorspace = Project::FORCE_LINEAR;
	}
	bool ok = initImages(folder.path().toStdString().c_str(), force_colorspace);
	if(!ok)
		return false;

	//needs image_width and height to apply crop
	Crop crop;
	if(obj.contains("crop")) {
		QJsonObject c = obj["crop"].toObject();
		crop.setLeft(c["left"].toInt());
		crop.setTop(c["top"].toInt());
		crop.setWidth(c["width"].toInt());
		crop.setHeight(c["height"].toInt());
		if(c.contains("angle"))
			crop.angle = c["angle"].toDouble();
		setCrop(crop);
		//TODO should take int account align values!!!!
	}

	lens.fromJson(obj["lens"].toObject());
	return true;
}

void ImageSet::initFromDome(Dome &dome) {
	light3d = dome.lightConfiguration != Dome::DIRECTIONAL;

	assert(image_width != 0);
	pixel_size = dome.imageWidth / image_width;
	switch(dome.lightConfiguration) {
	case Dome::DIRECTIONAL:
		setLights(dome.directions, dome.lightConfiguration);
		break;
	case Dome::SPHERICAL:
		setLights(dome.positionsSphere, dome.lightConfiguration);
		break;
	case Dome::LIGHTS3D:
		setLights(dome.positions3d, dome.lightConfiguration);
		break;
	}
}

void ImageSet::setLights(const std::vector<Eigen::Vector3f> &lights, const Dome::LightConfiguration configuration) {
	lights1 = lights;
	light3d = (configuration != Dome::DIRECTIONAL);
	if(light3d) {
		idealLightDistance2 = 0.0f;
		for(auto l: lights1) {
			idealLightDistance2 += l.squaredNorm();
		}
		idealLightDistance2 /= lights1.size();
	}
}

/*
void ImageSet::initLights() {
	if(light3d) {
		//if dome radius we assume lights are directionals
		if(dome_radius) {
			lights3d = lights;
			//temporary if no better wayto get 3d positions
			for(size_t i = 0; i < lights.size(); i++) {
				lights3d[i] *= dome_radius;
				lights3d[i][2] += vertical_offset;
			}

		} else {
			lights.resize(lights3d.size());
			//we assume lights are NOT directionals and we autodetect a reasonable radius
			//intensity will be corrected using dome_radius as reference in sample
			dome_radius = 0.0f;
			for(size_t i = 0; i < lights3d.size(); i++) {
				float r = lights3d[i].norm();
				dome_radius += r;
				lights[i] = lights3d[i]/r;
			}
			dome_radius /= lights3d.size();
		}
	}
	for(Vector3f &light: lights)
		light.normalize();
}
*/

#ifdef _WIN32
#include <stdio.h>
#else
#include <sys/time.h>
#include <sys/resource.h>
#endif
bool ImageSet::initImages(const char *_path,  Project::ForcedInputColorspace force_colorspace) {
	int noFilesNeeded = images.size() + 50;
#ifdef _WIN32
	int maxfiles = _getmaxstdio();
	if(maxfiles < noFilesNeeded) {
		throw QString("The max number of files that can be opened is: %1.\nIt depends on system security configurations.\nContact us to work on this problem.").arg(maxfiles);
	}
#elif __APPLE__
	struct rlimit limits;
	getrlimit(RLIMIT_NOFILE, &limits);
	if(int(limits.rlim_cur) < noFilesNeeded) {
		throw QString("The max number of files that can be opened is: %1.\nIt depends on system security configurations.\nContact us to work on this problem.").arg(limits.rlim_max);
	}
#elif __linux__
	struct rlimit limits;
	getrlimit(RLIMIT_NOFILE, &limits);
	if(int(limits.rlim_max) < noFilesNeeded) {
		throw QString("The max number of files that can be opened is: %1.\nIt depends on system security configurations.\nContact us to work on this problem.").arg(limits.rlim_max);
	}
	limits.rlim_cur = limits.rlim_max;
	setrlimit(RLIMIT_NOFILE, &limits);
#endif

	QDir dir(_path);
	icc_profile_data.clear();
	bool first = true;
	bool has_profile = false;
	bool is_exif_srgb = false;

	for(int i = 0; i < images.size(); i++) {
		QString filepath = dir.filePath(images[i]);
		int w, h;
		ImageDecoder *dec = new ImageDecoder;
		if(!dec->init(filepath.toStdString().c_str(), w, h))
			throw QString("Failed decoding image: " + filepath);

		if(width && (width != w || height != h)) {
			std::cout << width << " " << w << " h: " << height << " " << h << endl;
			throw QString("Inconsistent image size for " + filepath);
		}



		lens.width = right = image_width = width = w;
		lens.height = bottom = image_height = height = h;
		bool current_is_exif_srgb = false;
		bool current_has_profile = false;
		if(dec->getFormat() == ImageFormat::JPEG) {
			try {
				Exif exif;
				exif.parse(filepath);
				lens.readExif(exif);
				current_is_exif_srgb = exif.getValue("Exif.Photo.ColorSpace", 0xFFFF).toUInt() == 1;
			} catch(QString error) {
				if(first)
					cout << "Failed reading exif: " << qPrintable(error) << endl;
			}
		}

		current_has_profile = dec->hasICCProfile();
		if(first) {
			is_exif_srgb = current_is_exif_srgb;
			has_profile = current_has_profile;
			if(has_profile) {
				icc_profile_data = dec->getICCProfile();
			} else {
				icc_profile_data = ICCProfiles::sRGBData();
			}
			first = false;
		}
		if(current_is_exif_srgb != is_exif_srgb)
			throw QString("Input image %1 has a different colorprofile (sRBG vs. other color profiles").arg(filepath);
		if(current_has_profile  &&  !has_profile)
			throw QString("Input image %1 lacks an explicit colorprofile while previous images have it").arg(filepath);
		if(!current_has_profile  &&  has_profile)
			throw QString("Input image %1 has an explicit colorprofile while previous images lacks it").arg(filepath);
		if(has_profile && icc_profile_data != dec->getICCProfile())
			throw QString("Input images use different ICC profiles. Mismatch detected in %1").arg(filepath);
		decoders.push_back(dec);
	}

	if(force_colorspace == Project::FORCE_LINEAR) {
		icc_profile_data = ICCProfiles::linearRGBData();
	} else if(force_colorspace == Project::FORCE_SRGB || icc_profile_data.empty()) {
		icc_profile_data = ICCProfiles::sRGBData();
	}

	createColorTransform();
	updateSamplingBounds();
	return true;
}

void ImageSet::setColorProfileMode(ColorProfileMode mode) {
	if(color_profile_mode == mode)
		return;
	color_profile_mode = mode;

	// Rebuild input transform to target the new working space.
	if(!icc_profile_data.empty())
		createColorTransform();

	if(output_color_transform) {
		cmsDeleteTransform(output_color_transform);
		output_color_transform = nullptr;
	}
	if(output_color_transform_float) {
		cmsDeleteTransform(output_color_transform_float);
		output_color_transform_float = nullptr;
	}
}


void ImageSet::setCrop(int _left, int _top, int _width, int _height) {
	row_cache_initialized = false;
	crop.setRect(QPoint(_left, _top), QSize(_width, _height));
	left = _left;
	top = _top;
	if(_width > 0) {
		width = _width;
		height = _height;
	}
	right = left + width;
	bottom = top + height;
	if(left < 0 || left >= right || top < 0 || top >= bottom || right > image_width || bottom > image_height) {
		cout << "Invalid crop parameters: " << endl;
		cout << "left: " << left << " top: " << top << " right: " << right << " bottom: " << bottom << " width: " << width << " height: " << height << endl;
		throw "Invalid crop parameters";
	}
	updateSamplingBounds();
}

QImage ImageSet::maxImage(std::function<bool(std::string stage, int percent)> *callback) {
	int w = image_width;
	int h = image_height;
	QImage image(w, h, QImage::Format::Format_RGB888);
	image.fill(0);
	
	std::vector<float> row(size_t(w)*3);
	
	restart();
	for(int y = 0; y < image_height; y++) {
		if(callback) {
			bool keep_going = (*callback)(std::string("Sampling images"), 100*(y-top)/(height-1));
			if(!keep_going)
				throw 1;
		}
		uint8_t *rowmax = image.scanLine(y);
		for(uint32_t i = 0; i < decoders.size(); i++) {
			ImageDecoder *dec = decoders[i];
			dec->readRows(1, row.data());
			applyColorTransform(row.data(), w);
			
			for(int x = 0; x < image_width; x++) {
				for(int c = 0; c < 3; c++) {
					uint8_t value = uint8_t(std::min(std::max(row[x*3 + c], 0.0f), 1.0f) * 255.0f + 0.5f);
					rowmax[x*3 + c] = std::max(rowmax[x*3 + c], value);
				}
			}
		}
	}
	return image;
}

void ImageSet::decode(size_t img, unsigned char *buffer) {
	//TODO FIX for crop!;
	assert(width == image_width && height == image_height);
	size_t samples = size_t(width)*size_t(height)*3;
	std::vector<float> decoded(samples);
	decoders[img]->readRows(height, decoded.data());
	applyColorTransform(decoded.data(), size_t(width)*size_t(height));
	for(size_t i = 0; i < samples; i++)
		buffer[i] = uint8_t(std::min(std::max(decoded[i], 0.0f), 1.0f) * 255.0f + 0.5f);
}


//adjust light for pixel,light is mm coords, return light again in mm. //y is expected with UP axis.
Vector3f ImageSet::relativeLight(const Vector3f &light3d, int x, int y){
	Vector3f l = light3d;
	//relative position to the center in mm

	float dx = pixel_size*(float(x) - image_width/2.0f);
	float dy = pixel_size*(float(y) - image_height/2.0f);
	l[0]  -= dx;
	l[1]  -= dy;

	if(angle != 0.0f) {
		//rotate lights by angle
		float x = l[0]*cos_a - l[1]*sin_a;
		float y = l[0]*sin_a + l[1]*cos_a;
		l[0] = x;
		l[1] = y;
	}
	return l;
}
void ImageSet::compensateVignetting(PixelArray &pixels) {
    if(!compensateVignettingEnabled)
        return;
	if(!lens.focalLength) //this should not really happens.
		return;
	#pragma omp parallel for
	for(int x = 0; x < int(pixels.size()); x++) {
		Pixel &pixel = pixels[x];
		float angle = lens.viewAngle(pixel.x, pixel.y);
		float f = 1/pow(cos(angle), 4);
		for(size_t i = 0; i < pixel.size(); i++) {
			pixel[i].r *= f;
			pixel[i].g *= f;
			pixel[i].b *= f;
		}
	}
}

void ImageSet::compensateIntensity(PixelArray &pixels) {
	if(!compensateIntensityEnabled)
		return;
	assert(pixel_size != 0.0f);
	assert(lights1.size() == size_t(images.size()));
	assert(lights1.size() == pixels.nlights);
	#pragma omp parallel for
	for(int x = 0; x < int(pixels.size()); x++) {
		Pixel &pixel = pixels[x];
		for(size_t i = 0; i < pixel.size(); i++) {
			Vector3f l = relativeLight(lights1[i], pixel.x, pixel.y);
			float f = l.squaredNorm() / idealLightDistance2;
			pixel[i].r *= f;
			pixel[i].g *= f;
			pixel[i].b *= f;
		}
	}
}

void ImageSet::readLine(PixelArray &pixels) {
	const int n = int(decoders.size());
	if(!row_cache_initialized)
		skipToTop();
	readOneRow(row_buffers);

	pixels.resize(width, images.size());
	for(uint32_t x = 0; x < pixels.size(); x++) {
		Pixel &pixel = pixels[x];
		pixel.x = x + left;
		pixel.y = image_height - 1 - current_line;
	}

	//Keep writes to the result contiguous by assigning one complete pixel per worker.
	#pragma omp parallel for
	for(int x = left; x < right; x++) {
		Pixel &pixel = pixels[x - left];
		for(int i = 0; i < n; i++) {
			const SamplingBounds &bounds = sampling_bounds[size_t(i)];
			const QPointF &delta = sampling_deltas[size_t(i)];
			const int x0 = bounds.first_x + x - left;
			const int x1 = delta.x() == 0.0 ? x0 : x0 + 1;
			const int y0 = bounds.first_y + current_line - top;
			assert(x0 < bounds.first_x + bounds.width);
			assert(x1 < bounds.first_x + bounds.width);
			assert(y0 < bounds.first_y + bounds.height);
			if(delta.y() != 0.0)
				assert(y0 + 1 < bounds.first_y + bounds.height);
			const float *row0 = delta.y() == 0.0
				? row_buffers[size_t(i)].data()
				: previous_row_buffers[size_t(i)].data();
			const float *row1 = delta.y() == 0.0
				? row0
				: row_buffers[size_t(i)].data();
			const float *p00 = row0 + x0 * 3;
			const float *p10 = row0 + x1 * 3;
			const float *p01 = row1 + x0 * 3;
			const float *p11 = row1 + x1 * 3;
			float color[3];
			for(int c = 0; c < 3; c++) {
				const float top_color = p00[c] * (1.0f - float(delta.x())) + p10[c] * float(delta.x());
				const float bottom_color = p01[c] * (1.0f - float(delta.x())) + p11[c] * float(delta.x());
				color[c] = top_color * (1.0f - float(delta.y())) + bottom_color * float(delta.y());
			}
			pixel[i] = Color3f(color[0]*255.0f, color[1]*255.0f, color[2]*255.0f);
		}
	}
	compensateVignetting(pixels);
	if(light3d) {
		compensateIntensity(pixels);
	}
	previous_row_buffers.swap(row_buffers);
	current_line++;
}

//return a subset of k integers from 0 to n-1;
class StupidSampler {
public:
	set<uint32_t> res;
	StupidSampler() { srand(0); }
	set<uint32_t> &result(uint32_t k, uint32_t n) {
		res.clear();
		//res.insert(0);
		while (res.size() < k)
			res.insert(rand()%n);
		return res;
	}
};

uint32_t ImageSet::sample(PixelArray &resample, uint32_t ndimensions, std::function<void(Pixel &, Pixel &)> resampler, uint32_t samplingram, const QImage &mask) {
	uint32_t bytes_per_sample = ndimensions*12;
	uint32_t nsamples = samplingram*((1<<20)/bytes_per_sample);
	
	if(nsamples > (uint32_t)width*height)
		nsamples = width*height;

	uint32_t samplexrow = std::min((int)(nsamples/height), (int)(width/4));
	nsamples = samplexrow*height;
	resample.resize(nsamples, ndimensions);

	StupidSampler sampler;
	PixelArray sample(samplexrow, images.size());
	PixelArray line;

	uint32_t offset = 0;
	for(int y = top; y < bottom; y++) {
		if(callback && !(*callback)("Sampling images:", 100*(y-top)/(height-1)))
			throw std::string("Cancelled");

		//read one row per image at a time
		if(!mask.isNull()) {
			const uchar *row = mask.constScanLine(y - top);
			std::vector<int> foreground;
			for(int x = 0; x < width; x++)
				if(row[x]) foreground.push_back(x);
			readLine(line);
			const uint32_t count = std::min<uint32_t>(samplexrow, foreground.size());
			for(uint32_t i : sampler.result(count, foreground.size()))
				resampler(line[foreground[i]], resample[offset++]);
			continue;
		}
		auto &selection = sampler.result(samplexrow, width);
		readLine(line);

		vector<int> columns(selection.begin(), selection.end());
		for(int x = 0; x < int(columns.size()); x++) {
			sample[x] = line[size_t(columns[x])];
		}

		for(uint32_t x = 0; x < selection.size(); x++)
			resampler(sample[x], resample[offset + x]);

		offset += samplexrow;
	}
	if(offset < nsamples)
		resample.resize(offset, ndimensions);
	return offset;
}

void ImageSet::createColorTransform() {
	if(color_transform) {
		cmsDeleteTransform(color_transform);
		color_transform = nullptr;
	}
	// Detect identity transforms (input == target) and skip.
	if(color_profile_mode == COLOR_PROFILE_LINEAR_RGB && icc_profile_data == ICCProfiles::linearRGBData()) {
		std::cout << "Color transform: linear RGB -> linear RGB (no-op)" << std::endl;
		return;
	}
	if(color_profile_mode == COLOR_PROFILE_SRGB && icc_profile_data == ICCProfiles::sRGBData()) {
		std::cout << "Color transform: sRGB -> sRGB (no-op)" << std::endl;
		return;
	}

	static const char *modeNames[] = { "linear RGB", "sRGB", "Display P3" };
	std::string src;
	if(icc_profile_data.empty()) {
		src = "sRGB (assumed, no embedded profile)";
	} else {
		src = ColorProfile::getProfileDescription(icc_profile_data).toStdString();
		if(src.empty()) src = "embedded ICC";
	}
	std::cout << "Color transform: " << src << " -> " << modeNames[color_profile_mode] << std::endl;
	color_transform = ColorProfile::createColorTransform(icc_profile_data, color_profile_mode, TYPE_RGB_FLT);
}

void ImageSet::applyColorTransform(float *data, size_t pixel_count) {
	if(color_transform)
		cmsDoTransform(color_transform, data, data, pixel_count);
}

const std::vector<uint8_t> ImageSet::getOutputICCProfile() const {
	return getOutputICCProfile(color_profile_mode);
}

const std::vector<uint8_t> ImageSet::getOutputICCProfile(ColorProfileMode mode) const {
	switch(mode) {
	case COLOR_PROFILE_LINEAR_RGB: return ICCProfiles::linearRGBData();
	case COLOR_PROFILE_SRGB:       return ICCProfiles::sRGBData();
	case COLOR_PROFILE_DISPLAY_P3: return ICCProfiles::displayP3Data();
	default:                       return ICCProfiles::linearRGBData();
	}
}

void ImageSet::createOutputColorTransform() {
	createOutputColorTransform(color_profile_mode);
}

void ImageSet::createOutputColorTransform(ColorProfileMode target) {
	if(output_color_transform) {
		cmsDeleteTransform(output_color_transform);
		output_color_transform = nullptr;
	}
	if(output_color_transform_float) {
		cmsDeleteTransform(output_color_transform_float);
		output_color_transform_float = nullptr;
	}
	static const char *modeNames[] = { "linear RGB", "sRGB", "Display P3" };
	if(target == color_profile_mode) {
		std::cout << "Output color transform: " << modeNames[color_profile_mode] << " -> " << modeNames[target] << " (no-op)" << std::endl;
		return;
	}
	std::cout << "Output color transform: " << modeNames[color_profile_mode] << " -> " << modeNames[target] << std::endl;
	cmsHPROFILE src = ColorProfile::createOutputProfile(color_profile_mode);
	cmsHPROFILE dst = ColorProfile::createOutputProfile(target);
	output_color_transform = cmsCreateTransform(src, TYPE_RGB_8,
												 dst, TYPE_RGB_8,
												 INTENT_PERCEPTUAL, 0);
	output_color_transform_float = cmsCreateTransform(src, TYPE_RGB_FLT,
													  dst, TYPE_RGB_8,
													  INTENT_PERCEPTUAL, 0);
	cmsCloseProfile(src);
	cmsCloseProfile(dst);
}

void ImageSet::applyOutputColorTransform(uint8_t *data, size_t pixel_count) {
	if(output_color_transform)
		cmsDoTransform(output_color_transform, data, data, pixel_count);
}

void ImageSet::applyOutputColorTransformFloat(float *in01, uint8_t *out, size_t pixel_count) {
	if(output_color_transform_float)
		cmsDoTransform(output_color_transform_float, in01, out, pixel_count);
}

void ImageSet::restart() {
	for(uint32_t i = 0; i < decoders.size(); i++)
		decoders[i]->restart();
	
	current_line = 0;
	row_cache_initialized = false;
}

void ImageSet::setCrop(const Crop &_crop) {

	QRect r = _crop.boundingRect(imageSize());
	setCrop(r.left(), r.top(), r.width(), r.height());
	rotateLights(-_crop.angle);
	crop = _crop; //setCrop overwrites this.crop
}

void ImageSet::setCrop(const Crop &_crop, const std::vector<QPointF> &_offsets) {
	//an empty crop means the whole image
	QRect c = (_crop.width() > 0 && _crop.height() > 0) ? _crop.boundingRect(imageSize()) : QRect();

	//find min and max of offsets to adjust the maxCrop;
	int l = 0;
	int r = image_width;;
	int t = 0;
	int b = image_height;
	for(const QPointF &offset: _offsets) {
		//For bilinear sampling, x + offset must stay in [0, image_width - 1].
		l = std::max(l, int(std::ceil(-offset.x())));
		r = std::min(r, int(std::floor(image_width - 1 - offset.x())) + 1);
		t = std::max(t, int(std::ceil(-offset.y())));
		b = std::min(b, int(std::floor(image_height - 1 - offset.y())) + 1);
	}
	//The exclusive right and bottom bounds account for both bilinear neighbors.
	QRect max_crop(l, t, r - l, b - t);
	if(max_crop.width() <= 0 || max_crop.height() <= 0)
		throw "Images are too misaligned: no common area";
	if(c.isNull())
		c = max_crop;
	else
		c = max_crop.intersected(c);

	setCrop(c.left(), c.top(), c.width(), c.height());
	offsets = _offsets;
	updateSamplingBounds();

	rotateLights(-_crop.angle);
	crop = _crop;
}

void ImageSet::updateSamplingBounds() {
	sampling_bounds.resize(decoders.size());
	sampling_deltas.resize(decoders.size());
	row_cache_initialized = false;
	for(size_t i = 0; i < decoders.size(); i++) {
		const QPointF offset = i < offsets.size() ? offsets[i] : QPointF();
		const double source_x = left + offset.x();
		const double source_y = top + offset.y();
		SamplingBounds &bounds = sampling_bounds[i];
		bounds.first_x = int(std::floor(source_x));
		bounds.first_y = int(std::floor(source_y));
		bounds.width = int(std::ceil(right - 1 + offset.x())) - bounds.first_x + 1;
		bounds.height = int(std::ceil(bottom - 1 + offset.y())) - bounds.first_y + 1;
		sampling_deltas[i] = QPointF(source_x - bounds.first_x, source_y - bounds.first_y);
	}
}

void ImageSet::rotateLights(float a) {
	angle = a;
	cos_a = cos(a*M_PI/180.0f);
	sin_a = sin(a*M_PI/180.0f);
	if(!light3d) {
		for(Vector3f &v: lights1) {
			float x = v[0]*cos_a - v[1]*sin_a;
			float y = v[0]*sin_a + v[1]*cos_a;
			v[0] = x;
			v[1] = y;
		}
	}
}

//Read the next source row and transform only the columns needed by the crop.
void ImageSet::readOneRow(std::vector<std::vector<float>> &rows, bool fractional_y_only) {
	rows.resize(decoders.size());
	#pragma omp parallel for schedule(dynamic)
	for(int i = 0; i < int(decoders.size()); i++) {
		if(fractional_y_only && sampling_deltas[size_t(i)].y() == 0.0)
			continue;
		std::vector<float> &row = rows[size_t(i)];
		row.resize(size_t(image_width)*3);
		decoders[i]->readRows(1, row.data());

		const SamplingBounds &bounds = sampling_bounds[size_t(i)];
		const int first_x = bounds.first_x;
		applyColorTransform(row.data() + size_t(first_x) * 3, size_t(bounds.width));
	}
}

void ImageSet::skipToTop() {
	//batches of images are skipped in parallel, the callback is called between batches.
	const int batch = 8;
	int n = int(decoders.size());
	for(int start = 0; start < n; start += batch) {
		int end = std::min(n, start + batch);
		#pragma omp parallel for
		for(int i = start; i < end; i++) {
			std::vector<float> row(size_t(image_width)*3);
			const int first_row = sampling_bounds[size_t(i)].first_y;
			for(int y = 0; y < first_row; y++)
				decoders[i]->readRows(1, row.data());
		}
		if(callback && !(*callback)("Skipping cropped lines...", 100*end/n))
			throw std::string("Cancelled");
	}
	readOneRow(previous_row_buffers, true);
	current_line += top;
	row_cache_initialized = true;
}
