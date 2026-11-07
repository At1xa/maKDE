#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <time.h>

#include "../src/menubar/raster-stretch.h"

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1000000000.0;
}

int
main(void)
{
	CGContextRef context;
	CGImageRef source, result;
	unsigned char *pixels;
	size_t x, y, row;
	unsigned i;
	double start;

	context = CGBitmapContextCreate(NULL, 6400, 120, 8, 6400, NULL,
	    kCGImageAlphaOnly);
	if (!context)
		return 1;
	pixels = CGBitmapContextGetData(context);
	row = CGBitmapContextGetBytesPerRow(context);
	for (y = 0; y < 120; y++)
		for (x = 0; x < 6400; x++)
			pixels[y * row + x] = x < 20 || x >= 6376 ?
			    (unsigned char)(x + y) : 255;
	source = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	if (!source)
		return 1;
	start = now();
	for (i = 0; i < 100; i++) {
		result = mak4_raster_stretch(source);
		if (!result)
			return 1;
		CGImageRelease(result);
	}
	printf("width=6400 height=120 samples=100 meanMs=%.3f\n",
	    (now() - start) * 10);
	CGImageRelease(source);
	return 0;
}
