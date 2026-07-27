#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "raster-stretch.h"

static int
same_column(const unsigned char *pixels, size_t row, size_t height,
    size_t pixel, size_t a, size_t b)
{
	size_t y;

	for (y = 0; y < height; ++y)
		if (memcmp(pixels + y * row + a * pixel,
		    pixels + y * row + b * pixel, pixel))
			return 0;
	return 1;
}

CGImageRef
mak4_raster_stretch(CGImageRef image)
{
	CFDataRef data;
	CFMutableDataRef compact;
	CGDataProviderRef provider;
	CGImageRef result;
	const unsigned char *source;
	unsigned char *pixels;
	size_t width, height, row, pixel, middle, left, right, cap, narrow, y;

	if (!image)
		return NULL;
	if (!CGImageIsMask(image) || CGImageGetBitsPerComponent(image) != 8 ||
	    CGImageGetBitsPerPixel(image) != 8)
		return CGImageRetain(image);
	width = CGImageGetWidth(image);
	height = CGImageGetHeight(image);
	row = CGImageGetBytesPerRow(image);
	pixel = CGImageGetBitsPerPixel(image) / 8;
	if (!width || !height || !row || !pixel ||
	    CGImageGetBitsPerPixel(image) % 8 ||
	    height > SIZE_MAX / row || width > row / pixel)
		return CGImageRetain(image);
	data = CGDataProviderCopyData(CGImageGetDataProvider(image));
	if (!data)
		return CGImageRetain(image);
	if ((size_t)CFDataGetLength(data) < height * row) {
		CFRelease(data);
		return CGImageRetain(image);
	}
	source = CFDataGetBytePtr(data);
	middle = width / 2;
	left = right = middle;
	while (left && same_column(source, row, height, pixel,
	    middle, left - 1))
		--left;
	while (right + 1 < width && same_column(source, row, height, pixel,
	    middle, right + 1))
		++right;
	cap = left > width - right - 1 ? left : width - right - 1;
	/* Keep the filter footprint inside constant pixels at each seam. */
	++cap;
	if (cap >= width / 2)
		goto unchanged;
	narrow = 4;
	while (narrow / 2 - 1 < cap) {
		if (narrow >= width / 2)
			goto unchanged;
		narrow *= 2;
	}
	if (narrow >= width)
		goto unchanged;
	cap = narrow / 2 - 1;
	compact = CFDataCreateMutable(NULL, narrow * pixel * height);
	if (!compact)
		goto unchanged;
	CFDataSetLength(compact, narrow * pixel * height);
	pixels = CFDataGetMutableBytePtr(compact);
	for (y = 0; y < height; ++y) {
		memcpy(pixels + y * narrow * pixel, source + y * row,
		    (cap + 2) * pixel);
		memcpy(pixels + (y * narrow + cap + 2) * pixel,
		    source + y * row + (width - cap) * pixel, cap * pixel);
	}
	CFRelease(data);
	provider = CGDataProviderCreateWithCFData(compact);
	CFRelease(compact);
	if (!provider)
		return CGImageRetain(image);
	result = CGImageMaskCreate(narrow, height, 8, 8, narrow, provider,
	    CGImageGetDecode(image), CGImageGetShouldInterpolate(image));
	CGDataProviderRelease(provider);
	return result ? result : CGImageRetain(image);

unchanged:
	CFRelease(data);
	return CGImageRetain(image);
}
