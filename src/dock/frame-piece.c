#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <string.h>
#include "frame-piece.h"

int mak4_frame_piece(CGImageRef image, double rgba[4]) {
	CGColorSpaceRef space;
	CGContextRef context;
	const unsigned char *pixels;
	size_t width, height, stride;
	int result = 0;

	if (!image) return -1;
	width = CGImageGetWidth(image); height = CGImageGetHeight(image);
	if (!width || !height || width > 8192 || height > 8192 || !(space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB))) return -1;
	context = CGBitmapContextCreate(NULL, width, height, 8, width * 4, space, kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	if (!context) return -1;
	CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);
	pixels = CGBitmapContextGetData(context); stride = CGBitmapContextGetBytesPerRow(context);
	for (size_t y = 0; y < height; y++)
		for (size_t x = 0; x < width; x++)
			if (memcmp(pixels, pixels + y * stride + x * 4, 4)) goto done;
	for (int i = 0; i < 3; i++) rgba[i] = pixels[3] ? (double)pixels[i] / pixels[3] : 0;
	rgba[3] = pixels[3] / 255.0; result = 1;
done:
	CGContextRelease(context);
	return result;
}
