#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "raster-stretch.h"

CGImageRef
mak4_raster_stretch(CGImageRef image)
{
	CFDataRef data;
	CFMutableDataRef compact;
	CGDataProviderRef provider;
	CGImageRef result;
	const unsigned char *source, *scan;
	unsigned char *pixels;
	size_t width, height, row, middle, left, right, cap, narrow, y;
	size_t a, b;
	unsigned char value;

	if (!image)
		return NULL;
	if (!CGImageIsMask(image) || CGImageGetBitsPerComponent(image) != 8 ||
	    CGImageGetBitsPerPixel(image) != 8)
		return CGImageRetain(image);
	width = CGImageGetWidth(image);
	height = CGImageGetHeight(image);
	row = CGImageGetBytesPerRow(image);
	if (!width || !height || !row ||
	    height > SIZE_MAX / row || width > row)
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
	left = 0;
	right = width - 1;
	/* Intersect each row's constant span using contiguous byte reads. */
	for (y = 0; y < height; y++) {
		scan = source + y * row;
		value = scan[middle];
		a = b = middle;
		while (a > left && scan[a - 1] == value)
			a--;
		while (b < right && scan[b + 1] == value)
			b++;
		left = a;
		right = b;
	}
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
	compact = CFDataCreateMutable(NULL, narrow * height);
	if (!compact)
		goto unchanged;
	CFDataSetLength(compact, narrow * height);
	pixels = CFDataGetMutableBytePtr(compact);
	for (y = 0; y < height; ++y) {
		memcpy(pixels + y * narrow, source + y * row, cap + 2);
		memcpy(pixels + y * narrow + cap + 2,
		    source + y * row + width - cap, cap);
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
