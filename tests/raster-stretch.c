#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/raster-stretch.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static CGImageRef
image(int changing)
{
	CGContextRef context;
	CGImageRef result;
	unsigned char *pixels;
	size_t x, y, left, right;

	context = CGBitmapContextCreate(NULL, 256, 8, 8, 272, NULL,
	    kCGImageAlphaOnly);
	CHECK(context);
	pixels = CGBitmapContextGetData(context);
	for (y = 0; y < 8; ++y) {
		left = 3 + (changing == 2 ? y % 3 : 0);
		right = 250 - (changing == 2 ? y % 4 : 0);
		for (x = 0; x < 256; ++x)
			pixels[y * 272 + x] = changing == 1 ? x :
			    x < left ? x + y : x > right ? x - y : 127;
	}
	result = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	CHECK(result);
	return result;
}

int
main(void)
{
	CGImageRef source, compact, other, fallback;
	CFDataRef before, after;
	const unsigned char *a, *b;
	size_t width, cap, row, x, y, offset;
	int mode;

	CHECK(!mak4_raster_stretch(NULL));
	for (mode = 0; mode <= 2; mode += 2) {
		source = image(mode);
		compact = mak4_raster_stretch(source);
		CHECK(compact && CGImageIsMask(compact));
		width = CGImageGetWidth(compact);
		CHECK(width < 256 && width >= 4);
		CHECK(!(width & (width - 1)));
		CHECK(CGImageGetHeight(compact) == 8);
		CHECK(CGImageGetDecode(compact)[0] ==
		    CGImageGetDecode(source)[0]);
		CHECK(CGImageGetDecode(compact)[1] ==
		    CGImageGetDecode(source)[1]);
		cap = width / 2 - 1;
		row = CGImageGetBytesPerRow(source);
		before = CGDataProviderCopyData(
		    CGImageGetDataProvider(source));
		after = CGDataProviderCopyData(
		    CGImageGetDataProvider(compact));
		CHECK(before && after);
		a = CFDataGetBytePtr(before);
		b = CFDataGetBytePtr(after);
		for (y = 0; y < 8; ++y) {
			for (x = 0; x < 256; ++x) {
				offset = x < cap ? x :
				    x >= 256 - cap ? width - (256 - x) : cap;
				CHECK(a[y * row + x] == b[y * width + offset]);
			}
		}
		CGImageRelease(source);
		CHECK(CFDataGetBytePtr(after)[0] == 0);
		CGImageRelease(compact);
		CFRelease(before);
		CFRelease(after);
	}
	other = image(1);
	fallback = mak4_raster_stretch(other);
	CHECK(fallback == other);
	CGImageRelease(other);
	CGImageRelease(fallback);
	puts("PASS: exact cap reconstruction, asymmetric edges, padded rows,"
	    " decode, retained lifetime and nonuniform fallback");
	return 0;
}
