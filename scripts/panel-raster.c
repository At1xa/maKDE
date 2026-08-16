#include <CoreGraphics/CoreGraphics.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

CGImageRef panel_raster_render(const char *directory, unsigned mask,
    double width, double height, double scale, unsigned borders);
void panel_raster_usage(size_t out[5]);
void panel_raster_clear(void);

static int
same_column(CGImageRef image, const unsigned char *pixels, size_t a,
    size_t b)
{
	size_t y, row = CGImageGetBytesPerRow(image);
	size_t pixel = CGImageGetBitsPerPixel(image) / 8;

	if (!pixel)
		return 0;
	for (y = 0; y < CGImageGetHeight(image); ++y)
		if (memcmp(pixels + y * row + a * pixel,
		    pixels + y * row + b * pixel, pixel))
			return 0;
	return 1;
}

static size_t
repeat_columns(CGImageRef image, CFDataRef data)
{
	const unsigned char *pixels = CFDataGetBytePtr(data);
	size_t width = CGImageGetWidth(image), middle = width / 2;
	size_t left = middle, right = middle;

	while (left && same_column(image, pixels, middle, left - 1))
		--left;
	while (right + 1 < width &&
	    same_column(image, pixels, middle, right + 1))
		++right;
	return right - left + 1;
}

static double
now(void)
{
	struct timespec value;

	clock_gettime(CLOCK_MONOTONIC, &value);
	return value.tv_sec + value.tv_nsec / 1e9;
}

static void
memory(void)
{
	struct task_vm_info info;
	mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
	struct timespec delay = {0, 100000000};

	nanosleep(&delay, NULL);
	if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info,
	    &count) != KERN_SUCCESS)
		exit(1);
	printf("resident=%llu internal=%llu physical=%llu\n",
	    info.resident_size, info.internal, info.phys_footprint);
}

int
main(int argc, char **argv)
{
	CGImageRef image;
	CFDataRef pixels;
	FILE *output = NULL;
	size_t usage[5], bytes = 0;
	size_t repeats[3] = {(size_t)-1, (size_t)-1, (size_t)-1}, repeat;
	double start, scale, width;
	unsigned pass, gap, kind;

	if (argc != 4 && argc != 5) {
		fputs("usage: panel-raster ASSETS WIDTH SCALE [PIXELS]\n",
		    stderr);
		return 1;
	}
	if (argc == 5 && !(output = fopen(argv[4], "wb")))
		return 1;
	width = strtod(argv[2], NULL);
	scale = strtod(argv[3], NULL);
	memory();
	for (pass = 0; pass < 3; ++pass) {
		start = now();
		for (gap = 0; gap <= 8; ++gap) {
			for (kind = 0; kind < 3; ++kind) {
				char solid[4096];
				const char *directory = argv[1];

				if (kind == 1) {
					if (snprintf(solid, sizeof(solid),
					    "%s/solid", directory) >=
					    (int)sizeof(solid))
						return 1;
					directory = solid;
				}
				image = panel_raster_render(directory,
				    kind == 2, width - 2 * gap, 48, scale,
				    gap ? 15 : 2);
				if (!image)
					return 1;
				if (!pass)
					bytes += CGImageGetBytesPerRow(image) *
					    CGImageGetHeight(image);
				pixels = CGDataProviderCopyData(
				    CGImageGetDataProvider(image));
				if (!pixels)
					return 1;
				if (!pass) {
					repeat = repeat_columns(image, pixels);
					if (repeat < repeats[kind])
						repeats[kind] = repeat;
				}
				if (output && !pass && fwrite(
				    CFDataGetBytePtr(pixels), 1,
				    CFDataGetLength(pixels), output) !=
				    (size_t)CFDataGetLength(pixels))
					return 1;
				CFRelease(pixels);
				CGImageRelease(image);
			}
		}
		panel_raster_usage(usage);
		printf("pass=%u ms=%.3f requestedBytes=%zu cacheBytes=%zu "
		    "entries=%zu hits=%zu misses=%zu evictions=%zu\n", pass,
		    (now() - start) * 1000, bytes, usage[0], usage[1],
		    usage[2],
		    usage[3], usage[4]);
		memory();
	}
	panel_raster_clear();
	printf("minimum central identical columns: frame=%zu solid=%zu "
	    "mask=%zu\n", repeats[0], repeats[1], repeats[2]);
	memory();
	if (output && fclose(output))
		return 1;
	return 0;
}
