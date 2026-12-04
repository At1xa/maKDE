#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "frame-piece.h"

int
mak4_frame_piece(CGImageRef image, double rgba[4])
{
	CGColorSpaceRef space;
	CGContextRef context;
	CGBitmapInfo info;
	const unsigned char *pixels;
	size_t width, height, stride, bpc, bpp, x, y;
	int i, result = 0;

	if (!image)
		return -1;
	width = CGImageGetWidth(image);
	height = CGImageGetHeight(image);
	if (!width || !height || width > 8192 || height > 8192 ||
	    !(space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)))
		return -1;
	bpc = CGImageGetBitsPerComponent(image) > 8 ? 16 : 8;
	bpp = bpc == 16 ? 8 : 4;
	info = (CGBitmapInfo)kCGImageAlphaPremultipliedLast |
	       (bpc == 16 ? kCGBitmapByteOrder16Host : 0);
	context = CGBitmapContextCreate(NULL, width, height, bpc, width * bpp,
	                                space, info);
	CGColorSpaceRelease(space);
	if (!context)
		return -1;
	CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);
	pixels = CGBitmapContextGetData(context);
	stride = CGBitmapContextGetBytesPerRow(context);
	for (y = 0; y < height; y++)
		for (x = 0; x < width; x++)
			if (memcmp(pixels, pixels + y * stride + x * bpp, bpp))
				goto done;
	if (bpc == 16) {
		uint16_t p16[4];

		memcpy(p16, pixels, sizeof(p16));
		for (i = 0; i < 3; i++)
			rgba[i] = p16[3] ? (double)p16[i] / p16[3] : 0.0;
		rgba[3] = p16[3] / 65535.0;
	} else {
		for (i = 0; i < 3; i++)
			rgba[i] = pixels[3] ? (double)pixels[i] / pixels[3] :
			                      0.0;
		rgba[3] = pixels[3] / 255.0;
	}
	result = 1;
done:
	CGContextRelease(context);
	return result;
}
