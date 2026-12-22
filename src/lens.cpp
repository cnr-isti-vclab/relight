#include "lens.h"
#include "../src/exif.h"
#include "../src/sphere.h"

#include <Eigen/Dense>
#include <QJsonObject>
#include <cmath>

using namespace Eigen;

void Lens::estimateFocal(const std::vector<Sphere *> &spheres) {
	if(width <= 0 || height <= 0)
		throw QString("Cannot estimate focal length without valid image dimensions.");

	if(!(pixelSizeX > 0.0) || !std::isfinite(pixelSizeX) ||
	   !(pixelSizeY > 0.0) || !std::isfinite(pixelSizeY)) {
		double imageDiagonal = std::hypot(double(width), double(height));
		pixelSizeX = pixelSizeY = 43.27 / imageDiagonal;
	}

	double focalSum = 0.0;
	size_t estimates = 0;
	for(Sphere *sphere: spheres) {
		if(sphere && sphere->estimateFocal(*this)) {
			focalSum += sphere->eFocal;
			estimates++;
		}
	}

	if(estimates == 0)
		throw QString("Could not estimate focal length from the reflective spheres. "
					  "Mark at least five boundary points on an off-center sphere that appears elliptical, "
					  "or enter the focal length manually in the Lens section.");

	focalLength = focalSum / estimates;
	focal35equivalent = true;
	focalEstimated = true;
}

double Lens::focal35() {
	if(focal35equivalent) return focalLength;
	else {
		assert("Unused focal not 35 equivalent" && 0); //this path should never happen!
		double w = pixelSizeX * width;
		double h = pixelSizeY * height;
		double diag = sqrt(w*w + h*h);
		return focalLength * w / 36.0;
	}
}

float Lens::viewAngle(float x, float y) {
	double cx = (width - 1.0) / 2.0;
	double cy = (height - 1.0) / 2.0;

	double dx = (x - cx) * pixelSizeX;
	double dy = (y - cy) * pixelSizeY;
	double r = std::sqrt(dx * dx + dy * dy);

	return std::atan2(r, focalLength);
}
Vector3f Lens::viewPosition() {
	if(!(focalLength > 0.0) || !std::isfinite(focalLength))
		throw QString("Focal length is not set.");
	if(!(pixelSizeX > 0.0) || !std::isfinite(pixelSizeX))
		throw QString("Pixel size is not set.");
	float focal = focalLength;
	if(focal35equivalent) { //focal length assume a diagonal of 43.27
		double w = pixelSizeX * width;
		double h = pixelSizeY * height;
#ifdef USING_DIAGONAL
		double diag = sqrt(w*w + h*h);
		focal  = focalLength * diag / 43.27;
#else
		focal = focalLength * w / 36.0;
#endif
	}
	return Vector3f(0, 0, focal/pixelSizeX);
}
//return vector from eye to pixel (z < 0)
Vector3f Lens::viewDirection(float x, float y) {
	if(!focalLength)
		return Vector3f(0, 0, -1);
	float focal = focalLength;
	if(focal35equivalent) { //focal length assume a diagonal of 43.27
		double w = pixelSizeX * width;
		double h = pixelSizeY * height;
#ifdef USING_DIAGONAL
		double diag = sqrt(w*w + h*h);
		focal  = focalLength * diag / 43.27;
#else
		focal = focalLength * w / 36.0;
#endif
	}
	x -= width/2;
	y -= height/2;
	return Vector3f(x*pixelSizeX, -y*pixelSizeY, -focal);
}
Vector3f Lens::rotateNormal(Vector3f n, float x, float y) {
	Vector3f view = viewDirection(x, y);
	Vector3f center(0.0f, 0.0f, -1.0f);
	Vector3f axis = center.cross(view);

	if (axis.norm() < 0.00001)
		return n;

	Vector3f unit_axis = axis.normalized();

	float cos_theta = view.dot(center) / (view.norm() * center.norm());
	cos_theta = std::min(std::max(cos_theta, -1.0f), 1.0f);
	float theta = acos(cos_theta);

	AngleAxisf rotation(theta, unit_axis);
	return rotation * n;
}


QJsonObject Lens::toJson() {
	QJsonObject lens;
	lens.insert("focal35equivalent", focal35equivalent);
	lens.insert("focalLength", focalLength);
	lens.insert("focalEstimated", focalEstimated);
	lens.insert("pixelSizeX", pixelSizeX);
	lens.insert("pixelSizeY", pixelSizeY);
	lens.insert("principalOffsetX", principalOffsetX);
	lens.insert("principalOffsetY", principalOffsetY);
	lens.insert("k1", k1);
	lens.insert("k2", k2);
	lens.insert("p1", p1);
	lens.insert("p2", p2);
	return lens;
}

void Lens::fromJson(const QJsonObject &obj) {
	focal35equivalent  = obj["focal35equivalent"].toBool();
	focalLength    = obj["focalLength"].toDouble();
	focalEstimated = obj["focalEstimated"].toBool(false);
	pixelSizeX  = obj["pixelSizeX"].toDouble();
	pixelSizeY = obj["pixelSizeY"].toDouble();
	principalOffsetX = obj["principalOffsetX"].toDouble();
	principalOffsetY = obj["principalOffsetY"].toDouble();
	k1 = obj["k1"].toDouble();
	k2 = obj["k2"].toDouble();
	p1 = obj["p1"].toDouble();
	p2 = obj["p2"].toDouble();
}

//when computing the focal we could use the width or the diagonal of the sensor,
//the diagonal is more robust to image rotations and messing with the orientation tag.
#define USING_DIAGONAL

void Lens::readExif(Exif &exif) {
	focal35equivalent = true;
	focalEstimated = false;


	focalLength = exif.getValue("Exif.Photo.FocalLength", 0.0).toDouble();

	// 1. Get original dimensions from EXIF, not the current image size (it might have been scaled)
	//
	double originalWidth = exif.getValue("Exif.Photo.PixelXDimension", 0.0).toDouble();
	double originalHeight = exif.getValue("Exif.Photo.PixelYDimension", 0.0).toDouble();

	if(!originalWidth) {
		originalWidth = width;
		originalHeight = height;
	}

	// 2. Get Focal Plane details
	double focalPlaneXRes = exif.getValue("Exif.Photo.FocalPlaneXResolution", 0.0).toDouble();
	double focalPlaneYRes = exif.getValue("Exif.Photo.FocalPlaneYResolution", 0.0).toDouble();
	double focalPlaneResUnit = exif.getValue("Exif.Photo.FocalPlaneResolutionUnit", 0.0).toDouble();


	double unitToMm = (focalPlaneResUnit == 3) ? 10.0 : 25.4;

	if(focalPlaneXRes > 0 && originalWidth > 0) {
		// Calculate the TRUE physical size of the sensor hardware
		double sensorWidth = (originalWidth / focalPlaneXRes) * unitToMm;
		double sensorHeight = (originalHeight / focalPlaneYRes) * unitToMm;
		double sensorDiag = sqrt(sensorWidth * sensorWidth + sensorHeight * sensorHeight);

		// 3. Calculate 35mm Equivalent Focal Length
		// This is a property of the lens/sensor combo and does NOT change with resizing
		//Exif.Image.FocalLength
		focalLength = exif.getValue("Exif.Photo.FocalLength", 0.0).toDouble();
#ifdef USING_DIAGONAL
		double cropFactor = 43.27 / sensorDiag;
#else
		double cropFactor = 36.0 / sensorWidth;
#endif
		focalLength *= cropFactor;

#ifdef USING_DIAGONAL
		// 4. Calculate Pixel Size for the CURRENT (resized) image
		// We use the current 'width' and 'height' of your resized buffer
		// and map them to the virtual 35mm sensor (43.27mm diagonal)
		double currentDiag = sqrt((double)width * width + (double)height * height);
		pixelSizeX = pixelSizeY = 43.27 / currentDiag;
#else
		pixelSizeY = pixelSizeX = 36.0 / (double)width;
#endif

	} else {
#ifdef USING_DIAGONAL
		// Fallback: If EXIF resolution is missing, assume Full Frame
		focalLength = exif.getValue("Exif.Photo.FocalLength", 0.0).toDouble();
		double currentDiag = sqrt((double)width * width + (double)height * height);
		pixelSizeX = pixelSizeY = 43.27 / currentDiag;
#else
		focalLength = exif.getValue("Exif.Photo.FocalLengthIn35mmFilm", 0.0).toDouble();
		pixelSizeY = pixelSizeX = 36.0 / (double)width;
#endif
	}
}
#undef USING_DIAGONAL
