#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <math.h>
#include <stdint.h>

#include "../src/dock/frame-piece.h"
#include "helpers.h"

static CGContextRef
canvas(size_t width, size_t height)
{
	CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef context = CGBitmapContextCreate(
		NULL, width, height, 8, width * 4, space,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);

	CGColorSpaceRelease(space);
	CHECK(context);
	CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
	return context;
}

static CGContextRef
canvas16(size_t width, size_t height)
{
	CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef context = CGBitmapContextCreate(
		NULL, width, height, 16, width * 8, space,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast |
			kCGBitmapByteOrder16Host);

	CGColorSpaceRelease(space);
	CHECK(context);
	CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
	return context;
}

static void
equivalent(CGImageRef image, const double rgba[4])
{
	CGColorRef color =
		CGColorCreateSRGB(rgba[0], rgba[1], rgba[2], rgba[3]);
	int scale;
	size_t y;

	for (scale = 1; scale <= 2; scale++) {
		CGContextRef drawn = canvas(321 * scale, 47 * scale);
		CGContextRef filled = canvas(321 * scale, 47 * scale);
		size_t row = CGBitmapContextGetBytesPerRow(drawn);
		const unsigned char *a, *b;

		CGContextDrawImage(drawn,
		                   CGRectMake(0, 0, 321 * scale, 47 * scale),
		                   image);
		CGContextSetFillColorWithColor(filled, color);
		CGContextFillRect(filled,
		                  CGRectMake(0, 0, 321 * scale, 47 * scale));
		a = CGBitmapContextGetData(drawn);
		b = CGBitmapContextGetData(filled);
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
	CGContextRef context = canvas(16, 16), ctx16 = canvas16(16, 16);
	CGImageRef image;
	double rgba[4];
	unsigned char *pixels;
	uint16_t *p16;
	size_t stride16, x, y;
	int alpha, i;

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

	/* 16-bit uniform alpha=0.7 preserves exact 16-bit precision */
	CGContextClearRect(ctx16, CGRectMake(0, 0, 16, 16));
	CGContextSetRGBFillColor(ctx16, 0.2, 0.5, 0.8, 0.7);
	CGContextFillRect(ctx16, CGRectMake(0, 0, 16, 16));
	image = CGBitmapContextCreateImage(ctx16);
	CHECK(CGImageGetBitsPerComponent(image) == 16);
	CHECK(mak4_frame_piece(image, rgba) == 1);
	CHECK(fabs(rgba[0] - 0.2) < 1e-4 && fabs(rgba[1] - 0.5) < 1e-4 &&
	      fabs(rgba[2] - 0.8) < 1e-4 && fabs(rgba[3] - 0.7) < 1e-4);
	equivalent(image, rgba);
	CGImageRelease(image);

	/* Subtle 16-bit gradient (< 1/255 total span) is NOT solid */
	p16 = CGBitmapContextGetData(ctx16);
	stride16 = CGBitmapContextGetBytesPerRow(ctx16) / sizeof(uint16_t);
	for (y = 0; y < 16; y++) {
		uint16_t v = (uint16_t)(20000 + y * 12);

		for (x = 0; x < 16; x++) {
			p16[y * stride16 + x * 4 + 0] = v;
			p16[y * stride16 + x * 4 + 1] = v;
			p16[y * stride16 + x * 4 + 2] = v;
			p16[y * stride16 + x * 4 + 3] = 45875;
		}
	}
	image = CGBitmapContextCreateImage(ctx16);
	CHECK(CGImageGetBitsPerComponent(image) == 16);
	CHECK(mak4_frame_piece(image, rgba) == 0);
	CGImageRelease(image);
	CGContextRelease(ctx16);

	for (i = 1; i < argc; i++) {
		CFURLRef url = CFURLCreateFromFileSystemRepresentation(
			NULL, (const UInt8 *)argv[i], strlen(argv[i]), 0);
		CGImageSourceRef source =
			CGImageSourceCreateWithURL(url, NULL);
		int result;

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
	puts("PASS: uniform fills preserve image sampling at 8-bit and "
	     "16-bit, 1x and 2x");
	return 0;
}
