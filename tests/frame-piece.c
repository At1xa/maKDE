#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

#include "../src/dock/frame-piece.h"

static CGContextRef
canvas(size_t width, size_t height)
{
	CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef context = CGBitmapContextCreate(NULL, width, height, 8, width * 4,
	    space, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);

	CGColorSpaceRelease(space);
	CHECK(context);
	CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
	return context;
}

static void
equivalent(CGImageRef image, const double rgba[4])
{
	CGColorRef color = CGColorCreateSRGB(rgba[0], rgba[1], rgba[2], rgba[3]);

	for (int scale = 1; scale <= 2; scale++) {
		CGContextRef drawn = canvas(321 * scale, 47 * scale),
		    filled = canvas(321 * scale, 47 * scale);
		size_t row = CGBitmapContextGetBytesPerRow(drawn);
		const unsigned char *a, *b;

		CGContextDrawImage(drawn, CGRectMake(0, 0, 321 * scale, 47 * scale), image);
		CGContextSetFillColorWithColor(filled, color);
		CGContextFillRect(filled, CGRectMake(0, 0, 321 * scale, 47 * scale));
		a = CGBitmapContextGetData(drawn);
		b = CGBitmapContextGetData(filled);
		CHECK(row == CGBitmapContextGetBytesPerRow(filled));
		for (size_t y = 0; y < (size_t)(47 * scale); y++)
			CHECK(!memcmp(a + y * row, b + y * row, 321 * scale * 4));
		CGContextRelease(drawn); CGContextRelease(filled);
	}
	CGColorRelease(color);
}

int
main(int argc, char **argv)
{
	CGContextRef context = canvas(16, 16);
	CGImageRef image;
	double rgba[4];
	unsigned char *pixels;

	CHECK(mak4_frame_piece(NULL, rgba) < 0);
	for (int alpha = 0; alpha <= 255; alpha++) {
		CGContextClearRect(context, CGRectMake(0, 0, 16, 16));
		CGContextSetRGBFillColor(context, 0.2, 0.5, 0.8, alpha / 255.0);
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
	CGImageRelease(image); CGContextRelease(context);
	for (int i = 1; i < argc; i++) {
		CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL,
		    (const UInt8 *)argv[i], strlen(argv[i]), 0);
		CGImageSourceRef source = CGImageSourceCreateWithURL(url, NULL);
		int result;

		CFRelease(url); CHECK(source);
		image = CGImageSourceCreateImageAtIndex(source, 0, NULL);
		CFRelease(source); CHECK(image);
		result = mak4_frame_piece(image, rgba);
		CHECK(result >= 0);
		if (result) { equivalent(image, rgba); printf("uniform: %s\n", argv[i]); }
		CGImageRelease(image);
	}
	puts("PASS: uniform fills preserve image sampling at every alpha, 1x and 2x");
	return 0;
}
