#include "rtibuilder.h"
#include "../src/dome.h"
#include "../src/lp.h"
#include "../src/jpeg_decoder.h"
#include "../src/jpeg_encoder.h"
#include "../src/icc_profiles.h"
#include "../src/eigenpca.h"
#include "../src/pixel.h"
#include "../image_decoder.h"

#include <QDir>
#include <QFile>
#include <QStringList>
#include <QTextStream>
#include <QImage>
#include <QRunnable>
#include <QThreadPool>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrent/QtConcurrent>
#include <QFuture>
#include <QRegularExpression>

#include <Eigen/Core>

#include <algorithm>
#include <set>
#include <iostream>
#include <future>

#include <assert.h>
#include <math.h>

using namespace std;
using namespace Eigen;

/* reampling model:
 *
 * the parametrized octa space is [-1,-1][-1,-1] mapped from 0,0 to res,res
 *
 * here we need only the fromOcta. where we want 0,0 to be mapped in (-1, 0) and 7,7 to (0, 1)
 */

static void toOcta(Vector3f d, float &x, float &y, int resolution) {
	//convert to octa space [-1,1] diamond
	float s = fabs(d[0]) + fabs(d[1]) + fabs(d[2]);
	//rotated 45 degs this is scaled to [-1,1] square
	x = (d[0] + d[1])/s;
	y = (d[1] - d[0])/s;
	//bring it to [0,1] square]
	x = (x + 1.0f)/2.0f;
	y = (y + 1.0f)/2.0f;
	//scale from [0-7]
	x = std::max(0.0f, std::min(resolution-1.0f, x*(resolution-1.0f)));
	y = std::max(0.0f, std::min(resolution-1.0f, y*(resolution-1.0f)));
	assert(x >= 0 && x <= (resolution-1));
	assert(y >= 0 && y <= (resolution-1));
}

static Vector3f fromOcta(int x, int y, int resolution) {
	//rescale to [-1,1]
	float oX = 2.0f*x/float(resolution-1) -1.0f; //(((x + 0.5f)/(resolution-1)) - 0.5f);
	float oY = 2.0f*y/float(resolution-1) -1.0f; //(((y + 0.5f)/(resolution-1)) - 0.5f);
	
	//rotate 45 deg and keep it to [-1,1] diamond
	float X = (oX - oY)/2.0f;
	float Y = (oX + oY)/2.0f;
	
	Vector3f n(X, Y, 1.0f - fabs(X) -fabs(Y));
	if(n[2] < 0) //approx error.
		n[2] = 0;
	n = n/float(n.norm());
	return n;
}
RtiBuilder::RtiBuilder() {}
RtiBuilder::~RtiBuilder() {}

bool RtiBuilder::setupFromFolder(const string &folder, Dome &dome, const std::vector<QPointF> &offsets) {
	
	try {
		QDir dir(folder.c_str());

		QStringList img_ext;
		for(const std::string &e: ImageDecoder::supportedExtensions()) {
			QString qe = QString::fromStdString(e);
			img_ext << "*." + qe << "*." + qe.toUpper();
		}
		imageset.images = dir.entryList(img_ext);

		if(skip_image >= 0) {
			imageset.images.removeAt(skip_image);
			dome.directions.erase(dome.directions.begin() + skip_image);
		}
		imageset.initImages(folder.c_str());
		imageset.setColorProfileMode(colorProfileMode);
		imageset.initFromDome(dome);

	} catch(QString e) {
		error = e.toStdString();
		return false;
	}
	if(offsets.size()) {
		std::vector<QPointF> shifts = offsets;
		if(skip_image >= 0)
			shifts.erase(shifts.begin() + skip_image);
		Crop c;
		if(crop[2] != 0)
			c.setRect(QRect(crop[0], crop[1], crop[2], crop[3]));
		imageset.setCrop(c, shifts);
	} else if(crop[2] != 0) //some width specified
		imageset.setCrop(crop[0], crop[1], crop[2], crop[3]);

	width = imageset.width;
	height = imageset.height;
	return true;
}


bool RtiBuilder::setupFromProject(const std::string &_filename) {
	QString filename (_filename.c_str());
	try {
		QFile file(filename);
		if(!file.open(QFile::ReadOnly))
			throw QString("Failed opening: ") + QString(filename);

		QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
		QJsonObject obj = doc.object();
		if(obj.contains("pixelSizeInMM"))
			imageset.pixel_size = obj["pixelSizeInMM"].toDouble();


		imageset.initFromProject(obj, filename);
		imageset.setColorProfileMode(colorProfileMode);
		//overwrite project crop if specified in builder.
		if(crop[2] != 0) //some width specified
			imageset.setCrop(crop[0], crop[1], crop[2], crop[3]);

		width = imageset.width;
		height = imageset.height;
	} catch(QString e) {
		error = e.toStdString();
		return false;
	}
	return true;
}

/*
void RtiBuilder::saveLightPixel(Color3f *p, int side, const QString &file) {
	QImage img(side, side, QImage::Format_RGB32);
	img.fill(qRgb(0, 0, 0));
	for(size_t i = 0; i < lights.size(); i++) {
		float dx, dy;
		toOcta(lights[i], dx, dy, side);
		int x = dx;
		int y = dy;
		
		img.setPixel(x, y, qRgb((int)p[i].r, (int)p[i].g, (int)p[i].b));
	}
	img.save(file);
}

void RtiBuilder::savePixel(Color3f *p, int side, const QString &file) {
	QImage img(resolution, resolution, QImage::Format_RGB32);
	img.fill(qRgb(0, 0, 0));
	for(uint32_t y = 0, i = 0; y < resolution; y++)
		for(uint32_t x = 0; x < resolution; x++, i++)
			img.setPixel(x, y, qRgb((int)p[i].r, (int)p[i].g, (int)p[i].b));
	img = img.scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	img.save(file);
}
*/

bool RtiBuilder::init(std::function<bool(QString stage, int percent)> *_callback) {

	if(imageset.lights1.size() != size_t(imageset.images.size()))
		throw QString("Number of lights in dome needs to be equal to the number of images");

	if((type == PTM || type == HSH || type == SH || type == H) && (colorspace == MRGB || colorspace == MYCC)) {
		error = "PTM and HSH do not support MRGB";
		return false;
	}
	if(type == PTM) {
		if(colorspace == LRGB && (nplanes != 6 && nplanes != 9)) {
			error = "PTM with LRGB colorspace supports only 6 or 9 planes";
			return false;
		}
		if(colorspace == RGB && (nplanes != 9 && nplanes != 18)) {
			error = "PTM with RGB colorspace supports only 9 or 18 planes";
			return false;
		}
	}

	if((type == RBF || type == BILINEAR) &&  (colorspace != MRGB && colorspace != MYCC)) {
		error = "RBF and BILINEAR support only MRGB and MYCC";
		return false;
	}

	callback = _callback;


	if(type == BILINEAR) {
		ndimensions = resolution*resolution;
		buildResampleMaps();
	} else {
		ndimensions = imageset.size();
	}
	if(samplingram == 0) {
		cerr << "Sampling RAM must be > 0\n";
		return false;
	}

	imageset.setCallback(callback);

	try {
		//we don't actually need to store the samples, we can just add to (resample) add to PCA, or use to compute material.
		//collect a set of samples resampled
		PixelArray resample;
		imageset.sample(resample, ndimensions, [&](Pixel &sample, Pixel &resample) { this->resamplePixel(sample, resample); }, samplingram, mask);
		nsamples = resample.npixels();
		if(!mask.isNull() && (nsamples < 2 || ((type == RBF || type == BILINEAR) && nsamples <= nplanes))) {
			error = "Not enough foreground samples for the requested basis.";
			return false;
		}

		pickBases(resample);
	} catch(std::exception &e) {
		error = "Could not create a base.";
		return false;
	} catch(...) {
		error = "Could not create a base.";
		return false;
	}
	return true;
}


//assumes pixel intensities are already fixed.
MaterialBuilder RtiBuilder::pickBasePCA(PixelArray &sample) {
	
	
	//let's work pixel by pixel
	
	//let's weight worse errors:
	//1 compute weights
	//2 center should be in sum w_iX_i (so save it)
	//3 multiply each X_i by sqrt(w_i)
	//4 solve
	//5 now mean is in sqrt(w_i)X_i, use the other one.
	//6 compute the error per pixel, and update weihgts
	//loop

	MaterialBuilder mat;
	
	if(callback)
		if(!(*callback)("Computing PCA:", 0))
			throw QString("Cancelled.");

	if(colorspace == MRGB) {
		uint32_t dim = sample.components()*3;
		
		vector<double> record(dim);
		
		vector<double> means;
		PCA pca(dim, nsamples);
		means.resize(dim, 0.0);

		//compute mean
		for(Pixel &pixel: sample) {
			for(uint32_t k = 0; k < sample.components(); k ++) {
				Color3f &c = pixel[k];
				means[k*3 + 0] += double(c.r);
				means[k*3 + 1] += double(c.g);
				means[k*3 + 2] += double(c.b);
			}
		}
		for(double &d: means)
			d /= nsamples;

		if(callback && !(*callback)("Computing PCA:", 5))
			throw QString("Cancelled.");

		for(uint32_t i = 0; i < sample.size(); i++) {
			Pixel &pixel = sample[i];
			for(uint32_t k = 0; k < sample.components(); k ++) {
				Color3f c = pixel[k];
				record[k*3 + 0] = (double(c.r) - means[k*3+0]);
				record[k*3 + 1] = (double(c.g) - means[k*3+1]);
				record[k*3 + 2] = (double(c.b) - means[k*3+2]);
			}
			pca.setRecord(i, record);
		}

		if(callback && !(*callback)("Computing PCA:", 10))
			throw QString("Cancelled.");

		pca.solve(nplanes);

		mat.mean.resize(dim, 0.0f);

		//ensure the mean is within range (might be slightly negative due to resampling bilinear
		for(uint32_t k = 0; k < dim; k++)
			mat.mean[k] = std::max(0.0f, std::min(255.0f, float(means[k])));

		mat.proj.resize(nplanes*dim);

		for(uint32_t p = 0; p < nplanes; p++) {
			for(uint32_t k = 0; k < dim; k++)
				mat.proj[k + p*dim] = float(pca.proj()(k, p));
		}

	} else { //MYCC!
		uint32_t dim = sample.components();
		
		vector<double> record(dim);
		vector<double> means;
		
		for(int component = 0; component < 3; component++) {
			//std::vector<PCA *> pcas;
			means.resize(dim, 0.0);
			
			PCA pca(dim, nsamples);
			
			//compute mean
			for(Pixel &pixel: sample) {
				for(uint32_t k = 0; k < sample.components(); k ++) {
					Color3f &c = pixel[k];
					means[k] += double(c[component]);
				}
			}
			for(double &d: means)
				d /= nsamples;
			
			
			for(uint32_t i = 0; i < nsamples; i++) {
				//TODO iterate over rawdata.
				Pixel &pixel = sample[i];
				for(uint32_t k = 0; k < sample.components(); k ++) {
					Color3f &c = pixel[k];
					record[k] = (c[component] - means[k]);
				}
				pca.setRecord(i, record);
			}

			
			pca.solve(yccplanes[component]);

			mat.mean.resize(dim*3, 0.0f);
			//ensure the mean is within range (might be slightly negative due to resampling bilinear
			for(uint32_t k = 0; k < dim; k++)
				mat.mean[k*3 + component] = std::max(0.0, std::min(255.0, means[k])); // pca->mean()[k]));

			/*		for(int k = 0; k < dim; k += 3) {
				Color3f &c = *(Color3f *)&mat.mean[k];
				c = lab2rgb(c);
				} */
			mat.proj.resize(nplanes*dim*3, 0.0f); //actual;y redundant but harmless

			//ycc has interleaved first then the remaining y components
			for(uint32_t yp = 0; yp < yccplanes[component]; yp++) {
				uint32_t p = 0;
				if(component == 0) {
					if(yp < yccplanes[1])
						p = yp*3 + component;
					else if(component == 0)
						p = yccplanes[1]*2 + yp;
				} else
					p = yp*3 + component;
				for(uint32_t k = 0; k < dim; k++) {
					assert(k*3 + component + p*dim*3 < mat.proj.size());
					mat.proj[k*3 + component + p*dim*3] = pca.proj()(k, yp);
				}
			}


			if(callback && !(*callback)("Computing PCA:", 100*component/3))
				throw QString("Cancelled.");
		}
	}
	//normalize coeffs
	uint32_t dim = sample.components()*3;
	float *c = mat.proj.data(); //colptr(0);

	for(uint32_t p = 0; p < nplanes; p++) {
		double e = 0.0;
		for(uint32_t k = 0; k < dim; k++)
			e += c[k + p*dim]*c[k+p*dim];
		e = sqrt(e);
		for(uint32_t k = 0; k < dim; k++)
			c[k+p*dim] /= e;
	}

	if(callback && !(*callback)("Computing PCA:", 100))
		throw QString("Cancelled.");
	return mat;
}

//assume directional lights and intensity already fixed.
MaterialBuilder RtiBuilder::pickBasePTM(std::vector<Vector3f> &lights) {
	
	/* every light is linear combination of 6 pol coeff
		b = w00x00 + w01x01 + ... w05x
	solution is closed form matrix
	b = Ax  matrix A is 6 col Time 116 rows.
	//we only want the least square sol.
	invert it:
	x = (At * A)^-1*At*b
	*/

	uint32_t nlights = lights.size();
	uint32_t dim = nlights*3; //number of lights *3
	MaterialBuilder mat;
	mat.mean.resize(dim, 0.0);

	bool first_degree = (colorspace == LRGB && nplanes == 6) || (colorspace == RGB && nplanes == 9);

	Eigen::MatrixXf A(lights.size(), first_degree ? 3 : 6);
	for(uint32_t l = 0; l < nlights; l++) {
		Vector3f &light = lights[l];
		A(l, 0) = 1.0;
		A(l, 1) = light[0];
		A(l, 2) = light[1];
		if(!first_degree) {
			A(l, 3) = light[0]*light[0];
			A(l, 4) = light[0]*light[1];
			A(l, 5) = light[1]*light[1];
		}
	}

	Eigen::MatrixXf iA = (A.transpose()*A).inverse()*A.transpose();
	if(iA.hasNaN()) {
		if(colorspace != LRGB) {
			A = Eigen::MatrixXf::Zero(nlights*3, nplanes);

			for(uint32_t l = 0; l < lights.size(); l++) {
				Vector3f &light = lights[l];
				for(int k = 0; k < 3; k++) {
					A(l*3+k, 0*3+k) = 1.0;
					A(l*3+k, 1*3+k) = light[0];
					A(l*3+k, 2*3+k) = light[1];
					if(!first_degree) {
						A(l*3+k, 3*3+k) = light[0]*light[0];
						A(l*3+k, 4*3+k) = light[0]*light[1];
						A(l*3+k, 5*3+k) = light[1]*light[1];
					}
				}
			}
		}
		mat.svd.compute(A, Eigen::ComputeThinU | Eigen::ComputeThinV);
		mat.useEigen = true;
		Eigen::Index rank = mat.svd.rank();
		cerr << "PTM least-squares inverse produced NaN; design matrix rank is "
			 << rank << "/" << A.cols();
		if(rank < A.cols())
			cerr << " (rank deficient)";
		else
			cerr << " (full rank; check conditioning or non-finite input)";
		cerr << ". Light directions (x y z):\n";
		for(size_t l = 0; l < lights.size(); l++)
			cerr << "  " << l << ": " << lights[l].transpose() << '\n';
	} else {
		if(colorspace == LRGB) {
			//we could generalize for different polynomials

			std::vector<float> &proj = mat.proj;
			proj.resize((nplanes-3)*ndimensions, 0.0);
			for(uint32_t p = 0; p < nplanes-3; p++) {
				for(uint32_t k = 0; k < lights.size(); k++) {
					uint32_t off = k + p*ndimensions;
					proj[off] = float(iA(p, k));
				}
			}
		} else {
			std::vector<float> &proj = mat.proj;
			proj.resize(nplanes*dim, 0.0);
			for(uint32_t p = 0; p < nplanes; p += 3) {
				for(uint32_t k = 0; k < lights.size(); k ++) {
					proj[k*3+0 + (p+0)*dim] = proj[k*3+1 + (p+1)*dim] = proj[k*3+2 + (p+2)*dim] = float(iA(p/3, k));
				}
			}
		}
	}
	return mat;
}

//assume directional lights and intensity already fixed.

MaterialBuilder RtiBuilder::pickBaseHSH(std::vector<Vector3f> &lights, Rti::Type base) {
	uint32_t dim = ndimensions*3;
	MaterialBuilder mat;
	mat.mean.resize(dim, 0.0);
	
	vector<float> lweights;

	Eigen::MatrixXd A(lights.size(), nplanes/3);
	for(uint32_t l = 0; l < lights.size(); l++) {
		Vector3f &light = lights[l];
		switch(base) {
		case HSH:
			lweights = lightWeightsHsh(light[0], light[1]);
			break;
		case SH:
			lweights = lightWeightsSh(light[0], light[1]);
			break;
		case H:
			lweights = lightWeightsH(light[0], light[1]);
			break;
		default:
			break;
		}
		for(uint32_t p = 0; p < nplanes/3; p++)
			A(l, p) = double(lweights[p]);
	}
	Eigen::MatrixXd iA = (A.transpose()*A).inverse()*A.transpose();

	assert(nplanes == 27 || nplanes == 12);
	
	std::vector<float> &proj = mat.proj;
	proj.resize(nplanes*dim, 0.0);
	for(uint32_t p = 0; p < nplanes; p += 3) {
		for(uint32_t k = 0; k < lights.size(); k ++) {
			proj[k*3+0 + (p+0)*dim] = proj[k*3+1 + (p+1)*dim] = proj[k*3+2 + (p+2)*dim] = iA(p/3, k);
		}
	}
	return mat;
}

void RtiBuilder::pickBases(PixelArray &sample) {
	//rbf can't 3d, bilinear just resample (and then single base)
	if(!imageset.light3d) {
		materialbuilder = pickBase(sample, imageset.lights());

	} else {

		if(type == RBF || type == BILINEAR) {

			materialbuilder = pickBase(sample, imageset.lights()); //lights are unused for rbf

		} else {
			materialbuilders.resize(resample_width * resample_height);

			for(int y = 0; y < resample_height; y++) {
				for(int x = 0; x < resample_width; x++) {
					int pixel_x = imageset.width*x/(resample_width-1);
					int pixel_y = imageset.height*y/(resample_height-1);
					auto relights = relativeNormalizedLights(pixel_x, pixel_y);
					materialbuilders[x + y*resample_width] = pickBase(sample, relights);
				}
			}
		}
	}
	
	if(type == RBF || type == BILINEAR) {
		uint32_t dim = ndimensions*3;
		projT.resize(dim*nplanes);
		for(uint32_t p = 0; p < nplanes; p++)
			for(uint32_t k = 0; k < dim; k++)
				projT[k*nplanes + p] = materialbuilder.proj[k + p*dim];
	}

	// Use histogram-based quantile approach for range computation
	minmaxMaterial(sample);
	finalizeMaterial();
}


MaterialBuilder RtiBuilder::pickBase(PixelArray &sample, std::vector<Vector3f> &lights) {


	vector<Vector3f> directions = lights;
	for(Vector3f &light: directions)
		light.normalize();


	//TODO PTM and HSH need only 1 pass to compute max and min, do not need to read tge samples in an array, can be done on the fly.
	//RBF and BILINEAR instead need 2 passes: 1 for the PCA and the second for the min/max.
	MaterialBuilder builder;
	switch(type) {
	case RBF:
	case BILINEAR: builder = pickBasePCA(sample); break;
	case PTM:      builder = pickBasePTM(directions); break;
	case HSH:
	case SH:
	case H:        builder = pickBaseHSH(directions, type); break;
	default: cerr << "Unknown basis" << endl; exit(0);
	}

	return builder;
}

//PTM or HSH with bad light distribution can over (or under) estimate.
//we cane work on the histogram.
//actually we could also work in post production (it's the same!).
void RtiBuilder::normalizeHistogram(PixelArray &sample, double percentile) {
	std::vector<int> histogram[3]; //goes from -1.0 to 2.0
	double step = 0.05;
	int side = (int) 1.0/step;
	for(int i = 0; i < 3; i++)
		histogram[i].resize(side*3, 0);

	for(uint32_t i = 0; i < sample.npixels(); i++) {
		if(callback && (i % 8000) == 0)
			if(!(*callback)("Histogram normalization:", 100*i/sample.npixels()))
				throw QString("Cancelled.");

		vector<float> principal = toPrincipal(sample[i]);

		//check for top light: [1, 0....0]
		for(int c = 0; c < 3; c++) {
			float value = 1.0f*principal[0]/255.0f;
			int bin = (int)round((value/step)) + side;
			bin = max(0, min( side*3-1, bin));
			histogram[c][bin]++;
		}
	}
	//find top percentile value
	int tot[3] = { 0, 0, 0 };
	int top = 0;
	for(int i = 0; i < side*3; i++) {
		for(int c = 0; c < 3; c++) {
			tot[c] += histogram[c][i];
			if(tot[c] < sample.npixels()*percentile)
				top = i; //last channel updadating wins.
		}
	}
	float scale = 1/((top/float(side))-1.0f);
	if(scale >= 1.0)
		return;

	if(materialbuilders.size()) {
		for(auto &builder: materialbuilders) {
			for(auto &v: builder.proj)
				v *= scale;
		}
	} else {
		for(auto &v: materialbuilder.proj)
			v *= scale;
	}
}

void RtiBuilder::minmaxMaterial(PixelArray &sample) {
	uint32_t dim = sample.components()*3;

	//material.planes.clear();
	material.planes.resize(nplanes);

	//normalize
	if(type == RBF || type == BILINEAR) {
		float *c = materialbuilder.proj.data(); //colptr(0);
		for(uint32_t p = 0; p < nplanes; p++) {
			Material::Plane &plane = material.planes[p];
			for(uint32_t k = 0; k < dim; k++)
				plane.range = std::max(plane.range, fabs(c[k + p*dim]));

			//basis coefficients can be negative, usually centered in zero
			//so quantization formula is 127 + range*eigen,  hence scaling range (which is based on fabs)
			plane.range = 127/plane.range;
		}
	}

	if(callback && !(*callback)("Coefficients quantization:", 0))
		throw QString("Cancelled.");

	if(colorspace == RGB && histogram_fix) {
		normalizeHistogram(sample, 0.95);
	}

	// Build histograms for each plane using quantile-based approach
	// This clamps outliers and improves resolution for the vast majority of the image
	std::vector<std::vector<float>> values(nplanes);
	
	for(uint32_t p = 0; p < nplanes; p++)
		values[p].resize(sample.npixels());

	// Collect all coefficient values from sampled pixels, in parallel chunks to report progress.
	int npixels = int(sample.npixels());
	int chunk = std::max(1, npixels/50);
	for(int start = 0; start < npixels; start += chunk) {
		if(callback && !(*callback)("Computing histogram quantiles:", 50*start/npixels))
			throw QString("Cancelled.");

		int end = std::min(npixels, start + chunk);
		#pragma omp parallel for
		for(int i = start; i < end; i++) {
			vector<float> principal = toPrincipal(sample[i]);
			for(uint32_t p = 0; p < nplanes; p++)
				values[p][i] = principal[p];
		}
	}

	// Compute quantile-based min/max for each plane, one plane per task.
	if(callback && !(*callback)("Computing histogram quantiles:", 50))
		throw QString("Cancelled.");
	#pragma omp parallel for
	for(int p = 0; p < int(nplanes); p++) {
		Material::Plane &plane = material.planes[p];
		
		size_t n = values[p].size();
		if(n == 0)
			continue;
			
		// Compute quantile indices
		size_t lowIdx = (size_t)((1.0 - rangeQuantile) / 2.0 * n);
		size_t highIdx = (size_t)((1.0 + rangeQuantile) / 2.0 * n);
		lowIdx = std::min(lowIdx, n - 1);
		highIdx = std::min(highIdx, n - 1);
		
		std::nth_element(values[p].begin(), values[p].begin() + lowIdx, values[p].end());
		plane.min = values[p][lowIdx];
		
		std::nth_element(values[p].begin() + lowIdx, values[p].begin() + highIdx, values[p].end());
		plane.max = values[p][highIdx];
		
		// Ensure we have a valid range
		if(plane.max <= plane.min) {
			plane.max = plane.min + 1e-6f;
		}
	}
	if(callback && !(*callback)("Computing histogram quantiles:", 100))
		throw QString("Cancelled.");

	//compute common min max for 3 colors
	if(commonMinMax && colorspace == RGB) {
		auto &planes = material.planes;
		for(uint32_t i = 0; i < nplanes; i += 3) {
			float min = std::min(planes[i+0].min, std::min(planes[i+1].min, planes[i+2].min));
			float max = std::max(planes[i+0].max, std::max(planes[i+1].max, planes[i+2].max));
			for(int k = 0; k < 3; k++) {
				planes[i+k].min = min;
				planes[i+k].max = max;
			}
		}
	}
}

void RtiBuilder::finalizeMaterial() {
	// Quantization uses the histogram-based min/max from each plane
	// This provides better resolution by clamping outliers
	int c = 0;
	for(Material::Plane &plane: material.planes) {
		plane.scale = plane.max - plane.min;
		plane.bias = -plane.min/plane.scale;
		plane.scale /= 255.0f;
		if(colorspace == LRGB && c < 3) { //no need to scale the base image.
			plane.scale = 1;
			plane.bias = 0;
			plane.scale = 1;
		}
		c++;
	}

	if(callback && !(*callback)("Coefficients quantization:", 100))
		throw QString("Cancelled.");
	//	estimateError(sample, indices, weights);
}


void RtiBuilder::estimateError(PixelArray &sample, std::vector<float> &weights) {
	weights.clear();
	weights.resize(sample.npixels(), 0.0f);
	uint32_t dim = sample.components()*3;
	double e = 0.0;
	double m = 0.0;
	for(size_t i = 0; i < sample.npixels(); i++) {
		MaterialBuilder &matb = materialbuilder;
		Material &mat = material;
		
		vector<float> principal = toPrincipal(sample[i], materialbuilder);
		for(size_t p = 0; p < principal.size(); p++) {
			Material::Plane &plane = mat.planes[p];
			principal[p] = plane.quantize(principal[p]);
			principal[p] = plane.dequantize(principal[p]);
		}
		
		vector<float> variable(dim, 0.0f);
		for(uint32_t k = 0; k < dim; k++)
			variable[k] = matb.mean[k];
		
		for(uint32_t p = 0; p < nplanes; p++) {
			float *eigen = matb.proj.data() + p*dim;//colptr(k);
			for(uint32_t k = 0; k < dim; k++)
				variable[k] += principal[p]*eigen[k];
			
			/*for(int y = 0; y < resolution; y++) {
				for(int x = 0; x < resolution; x++) {
					int o = (x + y*resolution)*3;
					variable[o + 0] += principal[p]*eigen[o+0];
					variable[o + 1] += principal[p]*eigen[o+1];
					variable[o + 2] += principal[p]*eigen[o+2];
				}
			}*/
		}
		float *s = (float *)sample[i].data();
		double se = 0.0;
		for(uint32_t k = 0; k < variable.size(); k++) {
			double d = variable[k] - s[k];
			se += d*d;
		}
		for(uint32_t k = 0; k < variable.size()/3; k++) {
			//			float O = variable[k*3+0] + variable[k*3+1] + variable[k*3+2];
			//			float S = s[k*3+0] + s[k*3+1] + s[k*3+2];
			
			float Or = (variable[k*3+1] - variable[k*3+0]);
			float Ob = (variable[k*3+1] - variable[k*3+2]);
			float Sr = (s[k*3+1] - s[k*3+0]);
			float Sb = (s[k*3+1] - s[k*3+2]);
			//weights[i] += pow(Sr, 2.0f);
			weights[i] += pow(Or - Sr, 4.0f) + pow(Ob - Sb, 4.0f);
		}
		e += se;
		se = sqrt(se);
		//weights[i] += se;
	}
	//normalization of weights
	
	e = sqrt(e/(sample.size()*3));
	
	for(float w: weights)
		m += w;
	
	for(float &w: weights)
		w = (w/m)*weights.size();
}

struct SwitchCost {
	int m0;
	int m1;
	double cost;
	SwitchCost(int _m0 = 0, int _m1 = 0, double _cost = 0):
		m0(_m0), m1(_m1), cost(_cost) {}
	//sort inverted from big to small
	bool operator<(const SwitchCost &c) { return fabs(cost) > fabs(c.cost); }
};


bool RtiBuilder::saveJSON(QDir &dir, int quality, QString color_profile) {
	//save info.json
	QFile info(dir.filePath("info.json"));
	info.open(QFile::WriteOnly);
	int w = width;
	int h = height;
	if(imageset.crop.angle) {
		QSize s = imageset.crop.rect().size();
		w = s.width();
		h = s.height();
	}
	QTextStream stream(&info);
	stream << "{\n\"width\": " << w << ", \"height\": " << h << ",\n"
		   << "\"format\": \"jpg\",\n";
	if(!mask.isNull())
		stream << "\"mask\": \"mask.png\",\n";
	if(imageset.pixel_size > 0)
		stream << "\"pixelSizeInMM\": " << imageset.pixel_size << ",\n";
	stream << "\"type\":\"";
	switch(type) {
	case PTM: stream << "ptm"; break;
	case HSH: stream << "hsh"; break;
	case SH:  stream << "sh"; break;
	case H:   stream << "h"; break;
	case RBF: stream << "rbf"; break;
	case BILINEAR: stream << "bilinear"; break;
	default: error = "Unknown RTI type"; return false;
	}
	stream << "\",\n";
	if(type == BILINEAR)
		stream << "\"resolution\": " << resolution << ",\n";
	
	stream << "\"colorspace\":\"";
	switch(colorspace) {
	case RGB: stream << "rgb"; break;
	case LRGB: stream << "lrgb"; break;
	case YCC: stream << "ycc"; break;
	case MRGB: stream << "mrgb"; break;
	case MYCC: stream << "mycc"; break;
	default: error = "Unknown RTI colorspace."; return false;
	}
	stream << "\",\n";
	
	if(imageset.lights().size()) {
		if(type == RBF)
			stream << "\"sigma\": " << sigma << ",\n";
		stream << "\"lights\": [";
		for(uint32_t i = 0; i < imageset.lights().size(); i++) {
			Vector3f &l = imageset.lights()[i];
			stream << QString::number(l[0], 'f', 3) << ", " << QString::number(l[1], 'f', 3) << ", " << QString::number(l[2], 'f', 3);
			if(i != imageset.lights().size()-1)
				stream << ", ";
		}
		stream << "],\n";
	}

	if(colorspace == MYCC)
		stream << "\"yccplanes\": [" << yccplanes[0] << ", " << yccplanes[1] << ", " << yccplanes[2] << "],\n";
	else
		stream << "\"nplanes\": " << nplanes << ",\n";
	
	stream << "\"quality\": " << quality << ",\n";

	if(!color_profile.isEmpty())
		stream << "\"colorprofile\": \"" << color_profile << "\",\n";
		
	if(type == RBF || type == BILINEAR) {
		stream << "\"basis\": [\n";
		for(size_t i = 0; i < basis.size(); i++) {
			if(i != 0) {
				stream << ",";
				if((i % 80) == 0)
					stream << "\n";
			}
			stream << (int)basis[i];
		}
		stream << "],\n";
	}
	
	stream << "\"materials\": [\n";
	stream << "{\n";
	if(colorspace == MRGB || colorspace == MYCC) {
		stream<< " \"range\": [";
		for(uint32_t p = 0; p < nplanes; p++) {
			if(p != 0) stream << ",";
			stream << range[p];
		}
		stream << "],\n";
	}
	stream << " \"scale\": [";
	for(uint32_t p = 0; p < nplanes; p++) {
		if(p != 0) stream << ",";
		stream << scale[p];
	}
	stream << "],\n \"bias\": [";
	for(uint32_t p = 0; p < nplanes; p++) {
		if(p != 0) stream << ",";
		stream << bias[p];
	}

	stream << "] }";
	stream << "\n";

	
	stream << "]\n";
	stream << "}\n";
	info.close();
	return true;
}

Vector3f extractMean(Pixel &pixels) {
	int n = pixels.size();
	double m[3] = { 0.0, 0.0, 0.0 };
	for(Color3f &c: pixels) {
		m[0] += c[0];
		m[1] += c[1];
		m[2] += c[2];
	}
	return Vector3f(m[0]/n, m[1]/n, m[2]/n);
}


Vector3f extractMedian(Pixel &pixels) {
	int n = pixels.size();

	Vector3f m;
	std::vector<float> a(n);
	for(int k = 0; k < 3; k++) {
		for(int i = 0; i < n; i++)
			a[i] = pixels[i][k];

		auto first = a.begin();
		auto last = a.end();
		auto middle = first + 7*(last - first)/8;
		std::nth_element(first, middle, last); // can specify comparator as optional 4th arg
		m[k] = *middle;
	}

	return m;
}


Vector3f RtiBuilder::getNormalThreeLights(vector<float> &pri) {
	static bool init = true;

	Eigen::Matrix3f T;
	static std::vector<float> w0, w1, w2;

	if(init) {
		init = false;

		float a = M_PI/4.0f;
		float b = M_PI/6.0f;
		Vector3f l0(sin(a)*cos(1*b), sin(a)*sin(1*b), cos(a));
		Vector3f l1(sin(a)*cos(5*b), sin(a)*sin(5*b), cos(a));
		Vector3f l2(sin(a)*cos(9*b), sin(a)*sin(9*b), cos(a));

		T << l0[0], l0[1], l0[2],
			l1[0], l1[1], l1[2],
			l2[0], l2[1], l2[2];

		T = T.inverse().eval();

		w0 = lightWeights(l0[0], l0[1]);
		w1 = lightWeights(l1[0], l1[1]);
		w2 = lightWeights(l2[0], l2[1]);
	}

	Eigen::Vector3f bright(0, 0, 0);

	if(colorspace == RGB) {
		for(uint32_t p = 0; p < nplanes; p += 3) {
			bright[0] += w0[p/3]*pri[p] + w0[p/3]*pri[p+1] + w0[p/3]*pri[p+2];
			bright[1] += w1[p/3]*pri[p] + w1[p/3]*pri[p+1] + w1[p/3]*pri[p+2];
			bright[2] += w2[p/3]*pri[p] + w2[p/3]*pri[p+1] + w2[p/3]*pri[p+2];
		}
	}
	else if (colorspace == MRGB) { //seems like weights are multiplied by 255 in rbf!
		bright[0] = w0[0] + w0[1] + w0[2];
		bright[1] = w1[0] + w1[1] + w1[2];
		bright[2] = w2[0] + w2[1] + w2[2];

		for (uint32_t p = 0; p < nplanes; p++) {
			Material::Plane &plane = material.planes[p];
			float val = pri[p];
			bright[0] += val*(w0[3 * (p + 1) + 0] + w0[3 * (p + 1) + 1] + w0[3 * (p + 1) + 2] - 3 * 127) / plane.range;
			bright[1] += val*(w1[3 * (p + 1) + 0] + w1[3 * (p + 1) + 1] + w1[3 * (p + 1) + 2] - 3 * 127) / plane.range;
			bright[2] += val*(w2[3 * (p + 1) + 0] + w2[3 * (p + 1) + 1] + w2[3 * (p + 1) + 2] - 3 * 127) / plane.range;
		}
	}

	Eigen::Vector3f N = T*bright;
	Vector3f n(N[0], N[1], N[2]);


	n = n/n.norm();
	n[0] = (n[0] + 1.0f)/2.0f;
	n[1] = (n[1] + 1.0f)/2.0f;
	n[2] = (n[2] + 1.0f)/2.0f;

	return n;
}


class Worker {
public:
	RtiBuilder &b;
	cmsHTRANSFORM output_color_transform_float = nullptr;
	vector<vector<uint8_t>> line;
	vector<uchar> normals;
	vector<uchar> means;
	vector<uchar> medians;
	PixelArray sample;
	PixelArray resample;
	
	Worker(RtiBuilder &_builder): b(_builder) {
		uint32_t njpegs = (b.nplanes-1)/3 + 1;
		line.resize(njpegs);
		for(auto &p: line)
			p.resize(b.width*3, 0);
		normals.resize(b.width*3);
		means.resize(b.width*3);
		medians.resize(b.width*3);
		sample.resize(b.width, b.imageset.size());
		resample.resize(b.width, b.ndimensions);

		//setAutodelete(false);
	}

	void run() {
		b.processLine(sample, resample, line, normals, means, medians, output_color_transform_float);
	}
};

template <class C> std::ostringstream &join(std::vector<C> &v, std::ostringstream &stream, const char *separator = " ") {
	for(size_t i = 0; i < v.size(); i++) {
		stream << v[i];
		if(i != v.size()-1)
			stream << separator;
	}
	return stream;
}

size_t RtiBuilder::savePTM(const std::string &output) {
	//.ptm format requires min/max to be 1 per r, g and b;
	assert(commonMinMax == true);



	// Crop width to multiple of 8 for LRGB JPEG (RTIViewer requirement)
	uint32_t write_width = width;
	if(colorspace == LRGB) {
		write_width = 8 * (width / 8);
	}

	FILE *file = fopen(output.c_str(), "wb");
	if(!file) {
		cerr << "Could not open file: " << output << endl;
		return false;
	}

	assert(this->type == RtiBuilder::PTM);

	std::ostringstream stream;

	stream << "PTM_1.2\n";
	assert(colorspace == RGB || colorspace == LRGB);
	if(colorspace == RGB)
		stream << "PTM_FORMAT_RGB\n";
	else
		stream << "PTM_FORMAT_JPEG_LRGB\n";

	stream << write_width << "\n" << height << "\n";



	//.ptm coeff order is x*x, y*y, x*y, x, y, 1
	//while in relight it is: 1, x, y, xx, xy, yy,
	int	scale_order[6] = { 5,3,4, 0,2,1};

	//bias and scale are shared among rgb for the corresponding harmonic
	vector<int> gbias(6);
	vector<float> gscale(6);

	for(size_t i = 0; i < gbias.size(); i++) {
		if(colorspace == LRGB) {
			gbias[scale_order[i]] = std::max(0, std::min(255, (int)floor(material.planes[i+3].bias*255.0 + 0.5)));
			gscale[scale_order[i]] = material.planes[i+3].scale;
		} else {
			gbias[scale_order[i]] = std::max(0, std::min(255, (int)floor(material.planes[i*3].bias*255.0 + 0.5)));
			gscale[scale_order[i]] = material.planes[i*3].scale;
		}
	}

	join(gscale, stream) << "\n";
	join(gbias, stream) << "\n";

	if(colorspace == LRGB) {
		// JPEG compression parameters
		int quality = 95;
		stream << quality << "\n";
		stream << "0 0 0 0 0 0 0 0 0\n";  // compressed offset
		stream << "0 0 0 0 0 0 0 0 0\n";  // compressed side-information
		stream << "0 0 0 0 0 0 0 0 0\n";  // compressed order
		stream << "0 1 2 3 4 5 6 7 8\n";  // JPEG transforms
		stream << "-1 -1 -1 -1 -1 -1 -1 -1 -1\n";  // reference planes
		// JPEG sizes will be written after encoding
	}

	fwrite(stream.str().data(), 1, stream.str().size(), file);


	//second reading.
	imageset.restart();

	if(!nworkers)
		nworkers = QThread::idealThreadCount();

	vector<Worker *> workers(height, nullptr);
	for(size_t i = 0; i < nworkers; i++) {
		workers[i] = new Worker(*this);
	}
	vector<QFuture<void>> futures(height);

	QThreadPool pool;
	pool.setMaxThreadCount(nworkers);

	// RGB: create buffer for direct writing
	// LRGB: collect planes for JPEG encoding
	vector<uint8_t> buffer;
	vector<vector<uint8_t>> planes;
	
	if(colorspace == RGB) {
		// RGB buffer: 3 color channels * width * height * 6 coefficients
		buffer.resize(width * height * 6 * 3);
	} else {
		// LRGB: 9 planes (cropped width)
		planes.resize(9);
		for(auto &p: planes)
			p.resize(write_width * height);
	}

	size_t component_size = width*height*6;
	size_t line_size = width*6;

	for(uint32_t y = 0; y < height + nworkers; y++) {
		if(callback && y > 0) {
			bool keep_going = (*callback)("Saving:", 100*(y)/(height + nworkers-1));
			if(!keep_going) {
				break;
			}
		}
		if(y >= nworkers) {
			futures[y - nworkers].waitForFinished();

			Worker *doneworker = workers[y - nworkers];
			uint32_t row = y - nworkers;

			if(colorspace == RGB) {
				int invorder[18] = { 5,11,17,  3,9,15,  4,10,16,  0,6,12,  2,8,14, 1,7,13 };
				// RGB: write directly to buffer in correct order
				// Data is organized: Red plane (all pixels, 6 coeff each), Green plane, Blue plane

				int coeffRemap[6] = { 3, 5, 4, 1, 2, 0};
				for(int c = 0; c < 3; c++) {
					uint8_t *line = &buffer[component_size*c + line_size*(height - row-1)];

					for(uint32_t x = 0; x < width; x++) {
						for(uint32_t j = 0; j < doneworker->line.size(); j++) { //these are 6 rgb
							line[x*6 + j] = doneworker->line[coeffRemap[j]][x*3 + c];
						}
					}
				}
			} else {
				int invorder[9] = {6,7,8, 5,3,4, 0,2,1};

				// LRGB: 9 planes (RGB base + 6 luma coefficients) - crop to write_width
				for(uint32_t x = 0; x < write_width; x++) {
					uint32_t idx = x + (height - row - 1)*write_width;
					// RGB base
					for(int p = 0; p < 9; p++) {
						int k = invorder[p];
						int relight_jpeg = p/3;
						int relight_component = p%3;
						planes[k][idx] = doneworker->line[relight_jpeg][x*3 + relight_component];
					}
				}
			}

			if(y < height)
				workers[y] = doneworker;
			else
				delete doneworker;
		}

		if(y < height) {
			Worker *worker = workers[y];
			assert(worker != nullptr);
			imageset.readLine(worker->sample);

			futures[y] = QtConcurrent::run(&pool, [worker](){worker->run(); });
		}
	}

	// Write data to file
	if(colorspace == RGB) {
		// RGB: write buffer directly
		fwrite(buffer.data(), 1, buffer.size(), file);
	} else {
		// LRGB: encode as JPEG - 9 grayscale images (using cropped width)
		int quality = 95;
		vector<uint8_t*> buffers(9, nullptr);
		vector<int> sizes(9, 0);

		// Encode each plane as a grayscale JPEG
		for(int i = 0; i < 9; i++) {
			JpegEncoder enc;
			enc.setQuality(quality);
			enc.setColorSpace(JCS_GRAYSCALE, 1);
			enc.setJpegColorSpace(JCS_GRAYSCALE);
			enc.encode(planes[i].data(), write_width, height, buffers[i], sizes[i]);
		}

		// Write JPEG sizes to header
		std::ostringstream size_stream;
		for(int i = 0; i < 9; i++)
			size_stream << sizes[i] << (i < 8 ? " " : "\n");
		size_stream << "0 0 0 0 0 0 0 0 0\n";  // motion vector residuals
		fwrite(size_stream.str().data(), 1, size_stream.str().size(), file);

		// Write JPEG data
		for(int i = 0; i < 9; i++) {
			fwrite(buffers[i], 1, sizes[i], file);
			delete[] buffers[i];
		}
	}
	int64_t total = ftell(file);
	fclose(file);
	return total;
}



size_t RtiBuilder::saveUniversal(const std::string &output) {
	//Universal .rti format requires min/max to be 1 per r, g and b;
	assert(commonMinMax == true);

	//update scale bias and range in Rti structure
	scale.resize(nplanes);
	bias.resize(nplanes);

	for(uint32_t p = 0; p < nplanes; p++) {
		scale[p] = material.planes[p].scale;
		bias[p]  = material.planes[p].bias;
	}

	FILE *file = fopen(output.c_str(), "wb");
	if(!file) {
		cerr << "Could not open file: " << output << endl;
		return false;
	}

	assert(this->type == RtiBuilder::HSH);

	std::ostringstream stream;
	stream << "#HSH1.2\n";
	stream << "3\n"; //stands for HSH
	stream <<  width << " " << height << " 3\n";
	stream << nplanes/3 << " 2 1\n";

	fwrite(stream.str().data(), 1, stream.str().size(), file);

	//bias and scale are shared among rgb for the corresponding harmonic
	vector<float> gbias(nplanes/3);
	vector<float> gscale(nplanes/3);

	for(size_t i = 0; i < gbias.size(); i++) {
		gbias[i] = -bias[i*3]*scale[i*3];
		gscale[i] = scale[i*3];
	}
	fwrite(gscale.data(), sizeof(float), gscale.size(), file);
	fwrite(gbias.data(),  sizeof(float), gbias.size(),  file);


	//second reading.
	imageset.restart();

	if(!nworkers)
		nworkers = QThread::idealThreadCount();

	vector<Worker *> workers(height, nullptr);
	for(size_t i = 0; i < nworkers; i++) {
		workers[i] = new Worker(*this);
	}
	vector<QFuture<void>> futures(height);

	QThreadPool pool;
	pool.setMaxThreadCount(nworkers);

	vector<uint8_t> line(width*nplanes);

	for(uint32_t y = 0; y < height + nworkers; y++) {
		if(callback && y > 0) {
			bool keep_going = (*callback)("Saving:", 100*(y)/(height + nworkers-1));
			if(!keep_going) {
				cout << "TODO: clean up directory, we are already saving!" << endl;
				break;
			}
		}
		if(y >= nworkers) {
			futures[y - nworkers].waitForFinished();

			Worker *doneworker = workers[y - nworkers];

			//worker line is organized for jpeg saving (so plane 1, 2, 3 in line[0] as data rgbrgbrgb etc.
			for(size_t j = 0; j < doneworker->line.size(); j++) {
				for(uint32_t x = 0; x < width; x++) {
					line[x*nplanes + j + 0*nplanes/3] = doneworker->line[j][x*3+0];
					line[x*nplanes + j + 1*nplanes/3] = doneworker->line[j][x*3+1];
					line[x*nplanes + j + 2*nplanes/3] = doneworker->line[j][x*3+2];
				}
			}
			fwrite(line.data(), 1, line.size(), file);
			if(y < height)
				workers[y] = doneworker;
			else
				delete doneworker;
		}

		if(y < height) {
			Worker *worker = workers[y];
			assert(worker != nullptr);
			imageset.readLine(worker->sample);

			futures[y] = QtConcurrent::run(&pool, [worker](){worker->run(); });
		}
	}
	int64_t total = ftell(file);
	fclose(file);
	return total;
}


size_t RtiBuilder::save(const string &output, int quality) {
	uint32_t dim = ndimensions*3;
	
	QDir dir(output.c_str());
	if(!dir.exists()) {
		QDir here("./");
		if(!here.mkdir(output.c_str())) {
			error = "Could not create output dir.";
			return 0;
		}
	}
	
	//update scale bias and range in Rti structure
	scale.resize(nplanes);
	bias.resize(nplanes);
	range.resize(nplanes);
	
	for(uint32_t p = 0; p < nplanes; p++) {
		scale[p] = material.planes[p].scale;
		bias[p]  = material.planes[p].bias;
		if(colorspace == MRGB || colorspace == MYCC)
			range[p] = material.planes[p].range;
	}
	
	if(type == RBF || type == BILINEAR) {
		
		if(colorspace == MRGB || colorspace == MYCC) { //ycc should only store 1 component!

			for(uint32_t p = 0; p < ndimensions*3; p++)
				basis.push_back((int)(materialbuilder.mean[p]));



			for(uint32_t p = 0; p < nplanes; p++) {
				Material::Plane &plane = material.planes[p];
				float *eigen = materialbuilder.proj.data() + p*dim;
				for(uint32_t k = 0; k < ndimensions*3; k++) {
					basis.push_back((int)(127 + plane.range*eigen[k]));
				}
			}
		}
	}


	std::vector<uint8_t> output_icc_profile = imageset.getOutputICCProfile();
	QString color_profile;
	switch(imageset.color_profile_mode) {
	case COLOR_PROFILE_LINEAR_RGB: color_profile = "RGB"; break;
	case COLOR_PROFILE_SRGB: color_profile = "sRGB"; break;
	case COLOR_PROFILE_DISPLAY_P3: color_profile = "P3"; break;
	};

	//TODO error control
	if(!mask.isNull() && !mask.save(dir.filePath("mask.png"))) {
		error = "Could not save RTI mask.";
		return 0;
	}
	bool ok = saveJSON(dir, quality, color_profile);
	if(!ok) return 0;
	
	//save materials as a single png
	
	if(type == RBF || type == BILINEAR) {
		if(type == BILINEAR) {
			
			QImage img(resolution*(nplanes+1), resolution, QImage::Format_RGB32);

			for(uint32_t y = 0; y < resolution; y++) {
				for(uint32_t x = 0; x < resolution; x++) {
					uint32_t o = (x + y*resolution)*3;
					int r = (int)materialbuilder.mean[o+0];
					int g = (int)materialbuilder.mean[o+1];
					int b = (int)materialbuilder.mean[o+2];
					img.setPixel(x, y, qRgb(r, g, b));
				}
			}
			for(uint32_t p = 0; p < nplanes; p++) {
				Material::Plane &plane = material.planes[p];
				float *eigen = materialbuilder.proj.data() + p*dim;
				uint32_t X = (p+1)*resolution;
				for(uint32_t y = 0; y < resolution; y++) {
					for(uint32_t x = 0; x < resolution; x++) {
						uint32_t o = (x + y*resolution)*3;
						int r = (int)(127 + plane.range*eigen[o+0]);
						int g = (int)(127 + plane.range*eigen[o+1]);
						int b = (int)(127 + plane.range*eigen[o+2]);
						img.setPixel(X + x, y, qRgb(r, g, b));
					}
				}
			}

			img.save(dir.filePath("materials.png"));
			
		} else if(type == RBF) {
			
			int side = 32;
			QImage img(side*(nplanes+1), side, QImage::Format_RGB32);
			img.fill(qRgb(0, 0, 0));
			for(uint32_t i = 0; i < imageset.lights().size(); i++) {
				float dx, dy;
				toOcta(imageset.lights()[i], dx, dy, side);
				int x = dx;
				int y = dy;
				int r = (int)materialbuilder.mean[i*3+0];
				int g = (int)materialbuilder.mean[i*3+1];
				int b = (int)materialbuilder.mean[i*3+2];
				img.setPixel(0 + x, y, qRgb(r, g, b));
			}
			for(uint32_t p = 0; p < nplanes; p++) {
				Material::Plane &plane = material.planes[p];
				float *eigen = materialbuilder.proj.data() + p*dim;
				uint32_t X = (p+1)*side;
				for(size_t i = 0; i < imageset.lights().size(); i++) {
					float dx, dy;
					toOcta(imageset.lights()[i], dx, dy, side);
					uint32_t x = dx;
					int y = dy;
					int r = (int)(127 + plane.range*eigen[i*3+0]);
					int g = (int)(127 + plane.range*eigen[i*3+1]);
					int b = (int)(127 + plane.range*eigen[i*3+2]);
					img.setPixel(X + x, y, qRgb(r, g, b));
				}
			}

			img.save(dir.filePath("materials.png"));
		}
	}
	
	//the image is processed one row at a time
	uint32_t njpegs = (nplanes-1)/3 + 1;
	vector<vector<uint8_t>> line(njpegs); //row in the new base.
	for(auto &p: line)
		p.resize(width*3, 0);

	vector<JpegEncoder *> encoders(njpegs);
	
	for(uint32_t i = 0; i < encoders.size(); i++) {
		encoders[i] = new JpegEncoder();
		encoders[i]->setQuality(quality);
		encoders[i]->setColorSpace(JCS_RGB, 3);
		if (colorspace == RGB) {
			encoders[i]->setJpegColorSpace(JCS_YCbCr);
		} else {
			encoders[i]->setJpegColorSpace(JCS_RGB);
		}

		// Set spatial resolution if known. Convert to pixels/m as RtiBuilder stores this in mm/pixel
		if(imageset.pixel_size > 0) encoders[i]->setDotsPerMeter(1000.0/imageset.pixel_size);

		if(!chromasubsampling)
			encoders[i]->setChromaSubsampling(false);
		
		else {
			if(colorspace == MRGB)
				encoders[i]->setChromaSubsampling(false);
			
			else if(colorspace == YCC) {
				encoders[i]->setChromaSubsampling(i < yccplanes[0]);
				
			} else {
				encoders[i]->setChromaSubsampling(true);
			}
		}

		if(!output_icc_profile.empty())
			encoders[i]->setICCProfile(output_icc_profile);
		
		encoders[i]->init(dir.filePath("plane_%1.jpg").arg(i).toStdString().c_str(), width, height);
	}

	//second reading.
	imageset.restart();

	//TODO
	QImage normals(width, height, QImage::Format_RGB32);
	QImage means  (width, height, QImage::Format_RGB32);
	QImage medians(width, height, QImage::Format_RGB32);

	// Set spatial resolution if known. Convert to pixels/m as RtiBuilder stores this in mm/pixel
	if (imageset.pixel_size > 0) {
		int dotsPerMeter = round(1000.0/imageset.pixel_size);
		normals.setDotsPerMeterX(dotsPerMeter);
		normals.setDotsPerMeterY(dotsPerMeter);
		means.setDotsPerMeterX(dotsPerMeter);
		means.setDotsPerMeterY(dotsPerMeter);
		medians.setDotsPerMeterX(dotsPerMeter);
		medians.setDotsPerMeterY(dotsPerMeter);
	}

	//colorspace check
	if (savenormals) {
		//init matrix for light computation (bleargh, static in function)
		vector<float> dummy(nplanes, 0.0f);
		getNormalThreeLights(dummy);
		if (colorspace != RGB && colorspace != MRGB) {
			cerr << "NO NORMALS (unsupported colorspace: RGB and MRGB only supported!)" << endl;
			savenormals = false;
		}
	}

	if(!nworkers)
		nworkers = QThread::idealThreadCount();

	vector<Worker *> workers(height, nullptr);
	for(size_t i = 0; i < nworkers; i++) {
		workers[i] = new Worker(*this);
		workers[i]->output_color_transform_float = imageset.output_color_transform_float;
	}
	vector<QFuture<void>> futures(height);

	QThreadPool pool;
	pool.setMaxThreadCount(nworkers);

	//the planes are encoded in the background, in parallel, in batches of rows.
	const int batch_rows = 64;
	vector<vector<uint8_t>> batch(njpegs), encoding_batch(njpegs);
	vector<std::future<void>> encoding(njpegs);
	int batch_count = 0;
	auto encodeBatch = [&]() {
		for(size_t j = 0; j < njpegs; j++) {
			if(encoding[j].valid())
				encoding[j].get();
			swap(batch[j], encoding_batch[j]);
			batch[j].clear();
			encoding[j] = std::async(std::launch::async, [&, j, n = batch_count]() {
				encoders[j]->writeRows(encoding_batch[j].data(), n);
			});
		}
		batch_count = 0;
	};

	for(uint32_t y = 0; y < height + nworkers; y++) {
		if(callback && y > 0) {
			bool keep_going = (*callback)("Saving:", 100*(y)/(height + nworkers-1));
			if(!keep_going) {
				cout << "TODO: clean up directory, we are already saving!" << endl;
				break;
			}
		}
		if(y >= nworkers) {
			futures[y - nworkers].waitForFinished();

			Worker *doneworker = workers[y - nworkers];

			for(uint32_t x = 0; x < width; x++) {
				if (savenormals)
					normals.setPixel(x, y- nworkers, qRgb(doneworker->normals[x*3], doneworker->normals[x*3+1], doneworker->normals[x*3+2]));
				if(savemeans)
					means.setPixel(x, y- nworkers, qRgb(doneworker->means[x*3], doneworker->means[x*3+1], doneworker->means[x*3+2]));
				if(savemedians)
					medians.setPixel(x, y- nworkers, qRgb(doneworker->medians[x*3], doneworker->medians[x*3+1], doneworker->medians[x*3+2]));
			}
			for(size_t j = 0; j < njpegs; j++)
				batch[j].insert(batch[j].end(), doneworker->line[j].begin(), doneworker->line[j].end());
			if(++batch_count == batch_rows)
				encodeBatch();
			if(y < height)
				workers[y] = doneworker;
			else
				delete doneworker;
		}

		if(y < height) {
			Worker *worker = workers[y];
			assert(worker != nullptr);
			imageset.readLine(worker->sample);

			futures[y] = QtConcurrent::run(&pool, [worker](){worker->run(); });
		}
	}

	if(batch_count)
		encodeBatch();
	vector<std::future<size_t>> finishing(njpegs);
	for(size_t j = 0; j < njpegs; j++)
		finishing[j] = std::async(std::launch::async, [&, j]() {
			if(encoding[j].valid())
				encoding[j].get();
			return encoders[j]->finish();
		});
	size_t total = 0;
	for(auto &f: finishing)
		total += f.get();

	if(savenormals)
		normals.save(dir.filePath("normals.png"));

	if(savemeans)
		means.save(dir.filePath("means.png"));

	if(savemedians)
		medians.save(dir.filePath("medians.png"));

	QFileInfo infoinfo(dir.filePath("info.json"));
	total += infoinfo.size();
	
	return total;
}

void RtiBuilder::processLine(PixelArray &sample, PixelArray &resample, std::vector<std::vector<uint8_t>> &line,
							 std::vector<uchar> &normals, std::vector<uchar> &means, std::vector<uchar> &medians,
							 cmsHTRANSFORM output_color_transform_float) {

	//resamplePixel only copies the pixel unless bilinear or YCC.
	const uchar *row = mask.isNull() ? nullptr :
		mask.constScanLine(imageset.image_height - 1 - sample[0].y - imageset.top);
	bool resampled = type == BILINEAR || colorspace == MYCC;
	if(resampled)
		for(uint32_t x = 0; x < width; x++)
			if(!row || row[x])
				resamplePixel(sample[x], resample[x]);


	if (savenormals) {
		Eigen::MatrixXf A(sample.nlights, 1);
		Eigen::MatrixXf b(sample.nlights, 3);

		for(uint32_t x = 0; x < width; x++) {
			if(row && !row[x]) continue;
			for(uint32_t y = 0; y < sample.nlights; y++)
				A(y, 0) = sample[x][y].mean();

			for(uint32_t y = 0; y < imageset.lights().size(); y++) {
				Eigen::Vector3f &l = imageset.lights()[y];
				b(y, 0) = l[0];
				b(y, 1) = l[1];
				b(y, 2) = l[2];
			}

			Eigen::MatrixXf r = (A.transpose() * A).ldlt().solve(A.transpose() * b);
			Vector3f c(r(0, 0), r(0, 1), r(0, 2));
			c.normalize();
			for(uint32_t k = 0; k < 3; k++)
				normals[x*3+k] = floor(255*(c[k] + 1.0f)/2.0f);
		}
	}


	bool rbf = (type == RBF || type == BILINEAR) && !materialbuilder.useEigen && projT.size();
	vector<float> projected;
	if(rbf) { //project 4 pixels at a time
		projected.assign(size_t(width)*nplanes, 0.0f);
		for(uint32_t x = 0; x < width; x += 4) {
			int n = 0;
			Pixel *p[4];
			float *r[4];
			for(uint32_t j = x; j < std::min(x + 4, width); j++) {
				if(row && !row[j]) continue;
				p[n] = resampled ? &resample[j] : &sample[j];
				r[n++] = projected.data() + size_t(j)*nplanes;
			}
			if(n) projectRbf(p, r, n);
		}
	}
	vector<float> pri(nplanes);
	for(uint32_t x = 0; x < width; x++) {
		if(row && !row[x]) {
			// Workers reuse their buffers across scanlines.
			for(auto &plane: line)
				std::fill_n(plane.data() + x*3, 3, 0);
			if(savenormals) std::fill_n(normals.data() + x*3, 3, 0);
			if(savemeans) std::fill_n(means.data() + x*3, 3, 0);
			if(savemedians) std::fill_n(medians.data() + x*3, 3, 0);
			continue;
		}
		if(rbf)
			std::copy_n(projected.data() + size_t(x)*nplanes, nplanes, pri.begin());
		else
			pri = toPrincipal(resampled ? resample[x] : sample[x]);

		if(savemeans) {
			Vector3f n = extractMean(sample[x]);
			means[x*3+0] = std::min(255, std::max(0, (int)round(n[0])));
			means[x*3+1] = std::min(255, std::max(0, (int)round(n[1])));
			means[x*3+2] = std::min(255, std::max(0, (int)round(n[2])));
		}

		if(savemedians) {
			Vector3f n = extractMedian(sample[x]);
			medians[x*3+0] = std::min(255, std::max(0, (int)round(n[0])));
			medians[x*3+1] = std::min(255, std::max(0, (int)round(n[1])));
			medians[x*3+2] = std::min(255, std::max(0, (int)round(n[2])));
		}

		if(colorspace == LRGB){
			for(uint32_t j = 0; j < nplanes/3; j++) {
				if(output_color_transform_float) {
					float rgb[3];
					for(uint32_t c = 0; c < 3; c++) {
						uint32_t p = j*3 + c;
						Material::Plane &plane = material.planes[p];

						float norm = pri[p] / (255.0f * plane.scale) + plane.bias;
						rgb[c] = std::max(0.0f, std::min(1.0f, norm));
					}
					cmsDoTransform(output_color_transform_float, rgb, &line[j][x*3], 1);
				} else {
					for(uint32_t c = 0; c < 3; c++) {
						uint32_t p = j*3 + c;
						if(j >= 1)
							pri[p] = material.planes[p].quantize(pri[p]);
						line[j][x*3 + c] = pri[p];
					}
				}
			}

		} else {

			for(uint32_t j = 0; j < nplanes/3; j++) {
				if(output_color_transform_float) {
					float rgb[3];
					for(uint32_t c = 0; c < 3; c++) {
						uint32_t p = j*3 + c;
						Material::Plane &plane = material.planes[p];
						float norm = pri[p] / (255.0f * plane.scale) + plane.bias;
						rgb[c] = std::max(0.0f, std::min(1.0f, norm));
					}
					cmsDoTransform(output_color_transform_float, rgb, &line[j][x*3], 1);
				} else {
					for(uint32_t c = 0; c < 3; c++) {
						uint32_t p = j*3 + c;
						line[j][x*3 + c] = material.planes[p].quantize(pri[p]);
					}
				}
			}
		}
	}
}

/*
double RtiBuilder::evaluateError(const std::string &output) {

	Rti decoder;
	if(!decoder.load(output.c_str())) {
		error = decoder.error;
		return 0;
	}
	
	uint32_t size = width*height*3;
	vector<uint8_t> original(size);
	vector<uint8_t> buffer(size);
	
	vector<float> errors(width*height, 0.0f);
	double tot = 0.0;
	for(uint32_t nl = 0; nl < lights.size(); nl++) {
		Vector3f &light = lights[nl];
		decoder.render(light[0], light[1], buffer.data());
		
		imageset.decode(nl, original.data());
		
		double e = 0.0;
		for(uint32_t i = 0; i < width*height; i++) {
			//normalize by luma
			
			
			errors[i] += pow((float)original[i*3+0] - buffer[i*3+0], 2.0f);
			errors[i] += pow((float)original[i*3+1] - buffer[i*3+1], 2.0f);
			errors[i] += pow((float)original[i*3+2] - buffer[i*3+2], 2.0f);
		}
		for(uint32_t i = 0; i < size; i++) {
			double d = (double)original[i] - (double)buffer[i];
			e += d*d;
			//errors[i/3] += d*d;
			//errors[i/3] += d*d;
		}
		
		tot += e/size;
		//cout << "Light: " << nl << " mse: " << sqrt(e/size) << endl;
		
		if(nl == 0) {
			QImage test(buffer.data(), width, height, QImage::Format_RGB888);
			test.save("prova0.png");
			//errorimg.setPixel(x, y, ramp(sqrt(d/3), 0, 50));
		}
	}
	tot /= lights.size();
	double psnr = 20*log10(255.0) - 10*log10(tot);
	
	QImage errorimg(width, height, QImage::Format_RGB32);
	float min = 10.0f; //256.0f;
	float max = 30.0f;
	for(float &e: errors) {
		e = sqrt(e/(lights.size()*3));
		min = std::min(min, e);
		max = std::max(max, e);
	}
	for(uint32_t i = 0; i < width*height; i++)
		errorimg.setPixel(i%width, i/width, ramp(errors[i], min, max));
		
	QDir out(output.c_str());
	errorimg.save(out.filePath("error.png"));
	//cout << "Tot mse: " << sqrt(tot) << " PSNR: " << psnr << endl;
	return sqrt(tot);
} */


/*
PixelArray RtiBuilder::resamplePixels(PixelArray &sample) {

	PixelArray pixels(nsamples, ndimensions);
	
	for(uint32_t i = 0; i < nsamples; i++)
		resamplePixel(sample(i), pixels(i));

	return pixels;
}*/

void RtiBuilder::remapPixel(Pixel  &sample, Pixel &pixel, Resamplemap &resamplemap, float weight) {
	if(weight == 0) return;
	for(uint32_t i = 0; i < ndimensions; i++) {
		for(auto &w: resamplemap[i]) {
			pixel[i].r += sample[w.first].r*w.second * weight;
			pixel[i].g += sample[w.first].g*w.second * weight;
			pixel[i].b += sample[w.first].b*w.second * weight;
		}
	}
}

void RtiBuilder::resamplePixel(Pixel &sample, Pixel &pixel) { //pos in pixels.

	pixel.x = sample.x;
	pixel.y = sample.y;
	if(type == BILINEAR) {
		if(imageset.light3d) {
			//TODO move this somewhere else
			float X = (resample_width-1)*sample.x/float(imageset.image_width);
			float Y = (resample_height-1)*sample.y/float(imageset.image_height);

			for(uint32_t i = 0; i < ndimensions; i++)
				pixel[i].r = pixel[i].g = pixel[i].b = 0.0f;

			//find 4 resamplemaps and coefficients
			float ix, iy;
			float dx = modff(X, &ix);
			float dy = modff(Y, &iy);
			Resamplemap &A = resamplemaps[int(ix) + int(iy)*resample_width];
			float wA = (1 - dx)*(1 - dy);
			remapPixel(sample, pixel, A, wA);

			Resamplemap &B = resamplemaps[int(ix+1) + int(iy)*resample_width];
			float wB = dx*(1 - dy);
			remapPixel(sample, pixel, B, wB);

			Resamplemap &C = resamplemaps[int(ix) + int(iy+1)*resample_width];
			float wC = (1 - dx)*dy;
			remapPixel(sample, pixel, C, wC);

			Resamplemap &D = resamplemaps[int(ix+1) + int(iy+1)*resample_width];
			float wD = dx*dy;
			remapPixel(sample, pixel, D, wD);

		} else {

			for(uint32_t i = 0; i < ndimensions; i++) {
				pixel[i].r = pixel[i].g = pixel[i].b = 0.0f;
				for(auto &w: resamplemap[i]) {
					pixel[i].r += sample[w.first].r*w.second;
					pixel[i].g += sample[w.first].g*w.second;
					pixel[i].b += sample[w.first].b*w.second;
				}
			}
		}

	} else { //NOT BILINEAR
		for(uint32_t i = 0; i < ndimensions; i++)
			pixel[i] = sample[i];
	}

	if(colorspace == MYCC) {
		for(uint32_t i = 0; i < ndimensions; i++) {
			pixel[i] = pixel[i].toYcc();
		}
	}
}


//returno normalized light directions for a pixel
//notice how sample are already intensity corrected.
vector<Vector3f> RtiBuilder::relativeNormalizedLights(int x, int y) {

	vector<Vector3f> relights = imageset.lights();
	for(Vector3f &light: relights) {
		light = imageset.relativeLight(light, x, y);
		light.normalize();
	}
	return relights;
}

void RtiBuilder::buildResampleMaps() {
	if(!imageset.light3d) {
		buildResampleMap(imageset.lights(), resamplemap);
		return;
	}
	resamplemaps.resize(resample_height*resample_width);

	for(int y = 0; y < resample_height; y++) {
		for(int x = 0; x < resample_width; x++) {
			//TODO this should go into a class to avoid stupid onoff mistakes
			auto &resamplemap = resamplemaps[x + y*resample_width];
			int pixel_x = imageset.width*x/(resample_width-1);
			int pixel_y = imageset.height*y/(resample_height-1);

			auto relights = relativeNormalizedLights(pixel_x, pixel_y);
			buildResampleMap(relights, resamplemap);
		}
	}
}


void RtiBuilder::buildResampleMap(std::vector<Vector3f> &lights, std::vector<std::vector<std::pair<int, float>>> &remap) {
	/* every light is linear combination of 4 nearby points (x)
	b = w00x00 + w01x01
	solution is closed form matrix
	b = Ax //H is basically sparse 4 points per line. H is 64 col Time 116 rows.
	//we only want the least square sol.
	invert it:
	x = (At * A)^-1*At*b
	
	*/


	/* To regularize problem expressed above
	 * We want the solution to be close to the rbf approx (skipping cons
	 *
	 * Minimize |Ax - b|^2 + k*|x - x0|^2
	 *
	 * dove x0 = B*b and B is the resulting matrix from rbf.
	 *
	 * Closed form solution is:
	 *
	 * x = x0 + (AtA + kI)^-1 * (At(b - Ax0)
	 * x = B*b + (AtA + kI)^-1 * (At(b - AB*b)
	 * x = B*b + (AtA + kI)^-1 * (At(I - AB)*b)
	 * x = (B + (AtA + kI)^-1 * At*(I - AB))*b
	 */


	float radius = 1/(sigma*sigma);
	Eigen::MatrixXd B = Eigen::MatrixXd::Zero(ndimensions, lights.size());

	remap.resize(ndimensions);
	for(uint32_t y = 0; y < resolution; y++) {
		if(callback) {
			bool keep_going = (*callback)("Resampling light directions", 100*y/resolution);
			if(!keep_going) {
				throw QString("Cancelled.");
			}
		}

		for(uint32_t x = 0; x < resolution; x++) {
			Vector3f n = fromOcta(x, y, resolution);

			//compute rbf weights
			auto &weights = remap[x + y*resolution];
			weights.resize(lights.size());
			float totw = 0.0f;
			for(size_t i = 0; i < lights.size(); i++) {
				float d2 = (n - lights[i]).squaredNorm();
				float w = exp(-radius*d2);
				weights[i] = std::make_pair(i, w);
				totw += w;
			}
			//pick only most significant and renormalize
			float retotw = 0.0f;
			int count = 0;
			for(size_t i = 0; i < weights.size(); i++) {
				float &w = weights[i].second;

				w /= totw;
				if(w > 0.005) { //might fail for extreme smoothing.
					weights[count++] =  weights[i];
					retotw += w;
				}
			}
			weights.resize(count);
			for(auto &i: weights) {
				i.second /= retotw;
				B(x + y*resolution, i.first) = i.second;
			}
		}
	}


	Eigen::MatrixXd A = Eigen::MatrixXd::Zero(lights.size(), ndimensions);
	for(uint32_t l = 0; l < lights.size(); l++) {
		Vector3f &light = lights[l];
		float lx = light[0];
		float ly = light[1];
		float lz = sqrt(1.0f - lx*lx - ly*ly);
		float s = fabs(lx) + fabs(ly) + fabs(lz);

		//rotate 45 deg.
		float x = (lx + ly)/s;
		float y = (ly - lx)/s;

		x = (x + 1.0f)/2.0f;
		y = (y + 1.0f)/2.0f;

		x = x*(resolution - 1.0f);
		y = y*(resolution - 1.0f);

		int sx = std::min(int(resolution-2), std::max(0, int(floor(x))));
		int sy = std::min(int(resolution-2), std::max(0, int(floor(y))));
		float dx = x - float(sx);
		float dy = y - float(sy);

		float s00 = (1 - dx)*(1 - dy);
		float s10 =      dx *(1 - dy);
		float s01 = (1 - dx)* dy;
		float s11 =      dx * dy;

		A(l, ((sx+0) + (sy+0)*resolution)) = double(s00);
		A(l, ((sx+1) + (sy+0)*resolution)) = double(s10);
		A(l, ((sx+0) + (sy+1)*resolution)) = double(s01);
		A(l, ((sx+1) + (sy+1)*resolution)) = double(s11);

	}

	//	 x = (B + (AtA + kI)^-1 * At*(I - AB))*b]
	//  original regularization coefficient was 0.1

	Eigen::MatrixXd I = Eigen::MatrixXd::Identity(ndimensions, ndimensions);
	Eigen::MatrixXd iAtA = (A.transpose()*A  + regularization*I).inverse();
	Eigen::MatrixXd tI = Eigen::MatrixXd::Identity(lights.size(), lights.size());
	Eigen::MatrixXd iA = B + iAtA*(A.transpose() * (tI - A*B));

	remap.clear();
	remap.resize(ndimensions);
	//rows
	for(uint32_t i = 0; i < ndimensions; i++) {
		auto &weights = remap[i];

		//cols
		for(uint32_t c = 0; c < lights.size(); c++) {
			double w = iA(i, c);
			if(fabs(w) > 0.005)
				weights.push_back(std::make_pair(c, w));

		}
	}

	return;
}

void RtiBuilder::projectRbf(Pixel **pixels, float **res, int n) {
	//planes in the inner loop: same summation order for each plane as the plain loop, but vectorized.
	//Up to 4 pixels share the loads of projT.
	const float *v[4];
	float *r[4];
	std::vector<float> spare;
	for(int j = 0; j < 4; j++) {
		v[j] = (const float *)pixels[std::min(j, n - 1)]->data();
		r[j] = res[std::min(j, n - 1)];
	}
	if(n < 4) { //extra lanes write in a scratch buffer
		spare.assign(nplanes, 0.0f);
		for(int j = n; j < 4; j++)
			r[j] = spare.data();
	}
	const float *mean = materialbuilder.mean.data();
	uint32_t dim = ndimensions*3;
	for(size_t k = 0; k < dim; k++) {
		float c0 = v[0][k] - mean[k], c1 = v[1][k] - mean[k], c2 = v[2][k] - mean[k], c3 = v[3][k] - mean[k];
		const float *t = projT.data() + k*nplanes;
		float *r0 = r[0], *r1 = r[1], *r2 = r[2], *r3 = r[3];
		for(size_t p = 0; p < nplanes; p++) {
			float tp = t[p];
			r0[p] += c0*tp;
			r1[p] += c1*tp;
			r2[p] += c2*tp;
			r3[p] += c3*tp;
		}
	}
}

std::vector<float> RtiBuilder::toPrincipal(Pixel &pixel) {
	if(!imageset.light3d || type == RBF || type == BILINEAR)
		return toPrincipal(pixel, materialbuilder);

	float ix = (resample_width-1)*pixel.x/float(imageset.image_width);
	float iy = (resample_height-1)*pixel.y/float(imageset.image_height);


	//find 4 resamplemaps and coefficients
	float X, Y;
	float dx = modff(ix, &X);
	float dy = modff(iy, &Y);
	MaterialBuilder &A = materialbuilders[int(X) + int(Y)*resample_width];
	float wA = (1 - dx)*(1 - dy);
	vector<float> res = toPrincipal(pixel, A);


	MaterialBuilder &B = materialbuilders[int(X+1) + int(Y)*resample_width];
	float wB = dx*(1 - dy);
	vector<float> tmp = toPrincipal(pixel, B);
	for(size_t i = 0; i < res.size(); i++)
		res[i] = res[i]*wA + tmp[i]*wB;

	MaterialBuilder &C = materialbuilders[int(X) + int(Y+1)*resample_width];
	float wC = (1 - dx)*dy;
	tmp = toPrincipal(pixel, C);
	for(size_t i = 0; i < res.size(); i++)
		res[i] += tmp[i]*wC;

	MaterialBuilder &D = materialbuilders[int(X+1) + int(Y+1)*resample_width];
	float wD = dx*dy;
	tmp = toPrincipal(pixel, D);
	for(size_t i = 0; i < res.size(); i++)
		res[i] += tmp[i]*wD;
	return res;
}


std::vector<float> RtiBuilder::toPrincipal(Pixel &pixel, MaterialBuilder &materialbuilder) {
	float *v = (float *)pixel.data();
	uint32_t dim = ndimensions*3;

	vector<float> res(nplanes, 0.0f);

	if(colorspace == LRGB) {

		//get average color, but penalize top and raking lights.
		Color3f mean(0, 0, 0);
		float weight = 0;
		for(uint32_t i = 0; i < ndimensions; i++) {
			Color3f &c = pixel[i];
			Eigen::Vector3f light = imageset.lights()[i];
			light.normalize();
			float w = 0.25 - pow(asin(light[2])/(M_PI/2) - 0.5, 2);
			mean += c*w;
			weight += w;
		}
		mean /= weight;

		float luma = (mean[0] + mean[1] + mean[2])/255; //actually 3 times luma, but balances in the equation below.

		//fit luminosity.
		if(!materialbuilder.useEigen) {
			for(size_t p = 3; p < nplanes; p++)
				for(size_t k = 0; k < ndimensions; k++)
					res[p] += ((v[k*3] + v[k*3+1] + v[k*3+2])/luma)* materialbuilder.proj[k + (p-3)*ndimensions];
		} else {
			Eigen::VectorXf ev(ndimensions);
			for(size_t k = 0; k < ndimensions; k++)
				ev[k] = (v[k*3] + v[k*3+1] + v[k*3+2])/luma;

			Eigen::Map<Eigen::VectorXf> eres(&*res.begin() + 3, nplanes -3);

			eres = materialbuilder.svd.solve(ev);
		}
		res[0] = mean[0];
		res[1] = mean[1];
		res[2] = mean[2];

		

	} else { //RGB, YCC
		if(!materialbuilder.useEigen && projT.size() && &materialbuilder == &this->materialbuilder) {
			Pixel *p = &pixel;
			float *r = res.data();
			projectRbf(&p, &r, 1);
		} else if(!materialbuilder.useEigen) { //not rank deficient.
			vector<float> col(dim);

			for(size_t k = 0; k < dim; k++)
				col[k] = v[k] - materialbuilder.mean[k];

			if(type == RBF || type == BILINEAR) {
				for(size_t p = 0; p < nplanes; p++) {
					for(size_t k = 0; k < dim; k++) {
						res[p] += col[k] * materialbuilder.proj[k + p*dim];
					}
				}
			} else {
				//PTM, HSH: plane p only uses its own color channel, the other entries are zero.
				for(size_t p = 0; p < nplanes; p++) {
					for(size_t k = p%3; k < dim; k += 3) {
						res[p] += col[k] * materialbuilder.proj[k + p*dim];
					}
				}
			}
		} else {
			Eigen::Map<Eigen::VectorXf> ev(v, ndimensions*3);
			Eigen::Map<Eigen::VectorXf> eres(&*res.begin(), nplanes);

			eres = materialbuilder.svd.solve(ev);
		}
		if(colorspace == YCC) {
			int count = 0;
			float cb = 0.0f, cr = 0.0f;
			for(size_t p = 0; p < nplanes; p += 3) {
				Color3f &col = *(Color3f *)&res[p];
				col *= 1/255.0f;
				col = col.RgbToYCbCr();
				if(p < 9) {
					cb += col.g;
					cr += col.b;
					count++;
				}
				if(p > 0)
					col.g = col.b = 0.5f;
				col *= 255.0f;
			}
			res[1] = 255.0f * cb/count;
			res[2] = 255.0f * cr/count;
		}
	}
	return res;
}

