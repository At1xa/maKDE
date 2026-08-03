/*
 * Whether a rendered panel frame is caps around an exactly periodic centre:
 * for each period P up to MAXPERIOD, the narrowest left and right caps such
 * that every centre column equals the column P to its right, byte for byte.
 * usage: frame-period ASSETDIR WIDTH HEIGHT SCALE BORDERS
 */
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXPERIOD 512

CGImageRef panel_raster_render(const char *directory, unsigned mask,
    double width, double height, double scale, unsigned borders);

static unsigned char *
pixels(CGImageRef image, size_t *w, size_t *h)
{
	CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
	CGContextRef context;
	unsigned char *data;

	*w = CGImageGetWidth(image);
	*h = CGImageGetHeight(image);
	data = calloc(*w * *h, 4);
	context = CGBitmapContextCreate(data, *w, *h, 8, *w * 4, space,
	    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CGColorSpaceRelease(space);
	CGContextDrawImage(context, CGRectMake(0, 0, *w, *h), image);
	CGContextRelease(context);
	return data;
}

static int
same(const unsigned char *p, size_t w, size_t h, size_t a, size_t b)
{
	size_t y;

	for (y = 0; y < h; y++)
		if (memcmp(p + (y * w + a) * 4, p + (y * w + b) * 4, 4))
			return 0;
	return 1;
}

int
main(int argc, char **argv)
{
	CGImageRef image;
	unsigned char *p;
	size_t w, h, period, x, left, right, best = 0, bestp = 0, bl = 0, br = 0;

	if (argc != 6)
		return 2;
	image = panel_raster_render(argv[1], 0, atof(argv[2]), atof(argv[3]),
	    atof(argv[4]), (unsigned)atoi(argv[5]));
	if (!image)
		return 1;
	p = pixels(image, &w, &h);
	for (period = 1; period <= MAXPERIOD && 2 * period < w; period++) {
		/* The longest run where column x equals column x + period,
		 * around the middle. */
		x = w / 2;
		if (!same(p, w, h, x - period / 2, x - period / 2 + period))
			continue;
		left = x - period / 2;
		while (left > 0 && same(p, w, h, left - 1, left - 1 + period))
			left--;
		right = x - period / 2;
		while (right + period + 1 < w && same(p, w, h, right + 1,
		    right + 1 + period))
			right++;
		/* Columns [left, right + period] repeat with this period. */
		if (!best || left + period + (w - right - period - 1) < best) {
			best = left + period + (w - right - period - 1);
			bestp = period;
			bl = left;
			br = w - right - period - 1;
		}
	}
	printf("width %zu height %zu period %zu left %zu right %zu kept %zu "
	    "(%.2f%%)\n", w, h, bestp, bl, br, best, best ? 100.0 * best / w :
	    100.0);
	return 0;
}
