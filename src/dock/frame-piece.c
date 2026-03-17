#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <string.h>

#include "frame-piece.h"

int
mak4_frame_piece(CGImageRef image, double rgba[4])
{
	CGColorSpaceRef space;
	CGContextRef context;
	const unsigned char *pixels, *row;
	size_t width, height, stride, x, y;
	int i, result = 0;

	if (!image)
		return -1;
	width = CGImageGetWidth(image);
	height = CGImageGetHeight(image);
	if (!width || !height || width > 8192 || height > 8192)
		return -1;
	space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	if (!space)
		return -1;
	context = CGBitmapContextCreate(NULL, width, height, 8, width * 4,
	    space, kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	if (!context)
		return -1;
	CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);
	pixels = CGBitmapContextGetData(context);
	stride = CGBitmapContextGetBytesPerRow(context);
	for (y = 0; y < height; y++) {
		row = pixels + y * stride;
		for (x = 0; x < width; x++)
			if (memcmp(pixels, row + x * 4, 4))
				goto done;
	}
	/* Bitmap samples are premultiplied; CGColor takes straight RGB. */
	for (i = 0; i < 3; i++)
		rgba[i] = pixels[3] ? (double)pixels[i] / pixels[3] : 0;
	rgba[3] = pixels[3] / 255.0;
	result = 1;
done:
	CGContextRelease(context);
	return result;
}
