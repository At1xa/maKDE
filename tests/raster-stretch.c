#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include "../src/menubar/raster-stretch.h"

static CGImageRef image(int changing) {
	CGContextRef ctx = CGBitmapContextCreate(NULL, 256, 8, 8, 272, NULL, kCGImageAlphaOnly);
	unsigned char *px;
	CGImageRef res;
	CHECK(ctx);
	px = CGBitmapContextGetData(ctx);
	for (size_t y = 0; y < 8; ++y) {
		size_t left = 3 + (changing == 2 ? y % 3 : 0), right = 250 - (changing == 2 ? y % 4 : 0);
		for (size_t x = 0; x < 256; ++x)
			px[y * 272 + x] = changing == 1 ? x : x < left ? x + y : x > right ? x - y : 127;
	}
	res = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	CHECK(res);
	return res;
}

int main(void) {
	CHECK(!mak4_raster_stretch(NULL));
	for (int mode = 0; mode <= 2; mode += 2) {
		CGImageRef source = image(mode), compact = mak4_raster_stretch(source);
		CHECK(compact && CGImageIsMask(compact));
		size_t width = CGImageGetWidth(compact), cap = width / 2 - 1, row = CGImageGetBytesPerRow(source);
		CHECK(width < 256 && width >= 4 && !(width & (width - 1)) && CGImageGetHeight(compact) == 8 &&
		    CGImageGetDecode(compact)[0] == CGImageGetDecode(source)[0] &&
		    CGImageGetDecode(compact)[1] == CGImageGetDecode(source)[1]);
		CFDataRef before = CGDataProviderCopyData(CGImageGetDataProvider(source));
		CFDataRef after = CGDataProviderCopyData(CGImageGetDataProvider(compact));
		CHECK(before && after);
		const unsigned char *a = CFDataGetBytePtr(before), *b = CFDataGetBytePtr(after);
		for (size_t y = 0; y < 8; ++y)
			for (size_t x = 0; x < 256; ++x)
				CHECK(a[y * row + x] == b[y * width + (x < cap ? x : x >= 256 - cap ? width - (256 - x) : cap)]);
		CGImageRelease(source);
		CHECK(CFDataGetBytePtr(after)[0] == 0);
		CGImageRelease(compact); CFRelease(before); CFRelease(after);
	}
	CGImageRef other = image(1), fallback = mak4_raster_stretch(other);
	CHECK(fallback == other);
	CGImageRelease(other); CGImageRelease(fallback);
	puts("PASS: exact cap reconstruction, asymmetric edges, padded rows, decode, retained lifetime and nonuniform fallback");
	return 0;
}
