#ifndef PIXELMASK_H
#define PIXELMASK_H

#include <QImage>

// Masks use the output grid, with the origin in the top left.
inline QImage loadPixelMask(const QString &path, int width, int height) {
	QImage mask(path);
	if(mask.isNull())
		throw QString("Could not read mask: ") + path;
	if(mask.size() != QSize(width, height))
		throw QString("Expected a %1 x %2 mask").arg(width).arg(height);
	mask = mask.convertToFormat(QImage::Format_Grayscale8);
	bool any = false;
	for(int y = 0; y < height; y++) {
		uchar *row = mask.scanLine(y);
		for(int x = 0; x < width; x++) {
			row[x] = row[x] >= 128 ? 255 : 0;
			any |= row[x] != 0;
		}
	}
	if(!any)
		throw QString("Mask has no foreground pixels");
	return mask;
}

#endif
