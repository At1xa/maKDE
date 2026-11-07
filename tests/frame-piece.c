#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/frame-piece.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", \
                    __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static CGContextRef
canvas(size_t width, size_t height)
{
	CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef context;

	context = CGBitmapContextCreate(NULL, width, height, 8, width * 4,
	    space, kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	CHECK(context);
	CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
	return context;
}

static void
equivalent(CGImageRef image, const double rgba[4])
{
	CGContextRef drawn, filled;
	CGColorRef color;
	CGFloat components[4];
	int i, scale;
	size_t row, y;
	const unsigned char *a, *b;

	for (i = 0; i < 4; i++)
		components[i] = rgba[i];
	color = CGColorCreateSRGB(components[0], components[1],
	    components[2], components[3]);
	for (scale = 1; scale <= 2; scale++) {
		drawn = canvas(321 * scale, 47 * scale);
		filled = canvas(321 * scale, 47 * scale);
		CGContextDrawImage(drawn, CGRectMake(0, 0, 321 * scale,
		    47 * scale), image);
		CGContextSetFillColorWithColor(filled, color);
		CGContextFillRect(filled, CGRectMake(0, 0, 321 * scale,
		    47 * scale));
		a = CGBitmapContextGetData(drawn);
		b = CGBitmapContextGetData(filled);
		row = CGBitmapContextGetBytesPerRow(drawn);
		CHECK(row == CGBitmapContextGetBytesPerRow(filled));
		for (y = 0; y < (size_t)(47 * scale); y++)
			CHECK(!memcmp(a + y * row, b + y * row,
			    321 * scale * 4));
		CGContextRelease(drawn);
		CGContextRelease(filled);
	}
	CGColorRelease(color);
}

int
main(int argc, char **argv)
{
	CGContextRef context = canvas(16, 16);
	CGImageRef image;
	CGImageSourceRef source;
	CFURLRef url;
	double rgba[4];
	unsigned char *pixels;
	int alpha, i, result;

	CHECK(mak4_frame_piece(NULL, rgba) < 0);
	for (alpha = 0; alpha <= 255; alpha++) {
		CGContextClearRect(context, CGRectMake(0, 0, 16, 16));
		CGContextSetRGBFillColor(context, 0.2, 0.5, 0.8,
		    alpha / 255.0);
		CGContextFillRect(context, CGRectMake(0, 0, 16, 16));
		image = CGBitmapContextCreateImage(context);
		CHECK(mak4_frame_piece(image, rgba) == 1);
		equivalent(image, rgba);
		CGImageRelease(image);
	}
	pixels = CGBitmapContextGetData(context);
	pixels[0] ^= 1;
	image = CGBitmapContextCreateImage(context);
	CHECK(!mak4_frame_piece(image, rgba));
	CGImageRelease(image);
	CGContextRelease(context);
	for (i = 1; i < argc; i++) {
		url = CFURLCreateFromFileSystemRepresentation(NULL,
		    (const UInt8 *)argv[i], strlen(argv[i]), 0);
		source = CGImageSourceCreateWithURL(url, NULL);
		CFRelease(url);
		CHECK(source);
		image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
		CFRelease(source);
		CHECK(image);
		result = mak4_frame_piece(image, rgba);
		CHECK(result >= 0);
		if (result) {
			equivalent(image, rgba);
			printf("uniform: %s\n", argv[i]);
		}
		CGImageRelease(image);
	}
	puts("PASS: uniform fills preserve image sampling "
	    "at every alpha, 1x and 2x");
	return 0;
}
