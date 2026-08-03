#include <CoreGraphics/CoreGraphics.h>
#include <mach/mach.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/menubar/raster-cache.h"
#include "../src/menubar/raster-policy.h"

CGImageRef panel_raster_render(const char *, unsigned, double, double,
    double, unsigned);
void panel_raster_usage(size_t out[5]);
void panel_raster_clear(void);
static volatile unsigned char sampled;

static double
now(void)
{
	struct timespec time;

	clock_gettime(CLOCK_MONOTONIC, &time);
	return time.tv_sec + time.tv_nsec / 1e9;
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

static void
pose(const char *directory, double width, double scale, int gap, int trim)
{
	struct mak4_raster_transition transition = {0};
	CGImageRef image;
	CFDataRef pixels;
	char solid[4096];
	unsigned kind;
	const unsigned char *data;
	size_t offset, length;

	if (snprintf(solid, sizeof(solid), "%s/solid", directory) >=
	    (int)sizeof(solid))
		exit(1);
	for (kind = 0; kind < 3; kind++) {
		image = panel_raster_render(kind == 1 ? solid : directory,
		    kind == 2, width - 2 * gap, 48, scale, gap ? 15 : 2);
		if (!image)
			exit(1);
		mak4_panel_raster_use(&transition, image, gap, 8);
		pixels = CGDataProviderCopyData(CGImageGetDataProvider(image));
		if (!pixels || !CFDataGetLength(pixels))
			exit(1);
		data = CFDataGetBytePtr(pixels);
		length = CFDataGetLength(pixels);
		for (offset = 0; offset < length; offset += 4096)
			sampled ^= data[offset];
		CFRelease(pixels);
		CGImageRelease(image);
	}
	if (trim)
		mak4_panel_raster_settle(&transition);
}

int
main(int argc, char **argv)
{
	double width, scale, start, before, elapsed, maximum;
	size_t usage[5];
	size_t peak = 0;
	int trim, pass, step;
	char *end;

	if (argc != 5) {
		fputs("usage: raster-settle ASSETS WIDTH SCALE 0|1\n", stderr);
		return 1;
	}
	width = strtod(argv[2], &end);
	if (end == argv[2] || *end)
		return 1;
	scale = strtod(argv[3], &end);
	if (end == argv[3] || *end)
		return 1;
	trim = !strcmp(argv[4], "1");
	if (!trim && strcmp(argv[4], "0"))
		return 1;
	if (!isfinite(width) || width < 64 || width > 16384 ||
	    (scale != 1 && scale != 2))
		return 1;
	pose(argv[1], width, scale, 0, trim);
	pose(argv[1], width, scale, 8, trim);
	for (pass = 0; pass < 3; pass++) {
		start = now();
		maximum = 0;
		for (step = 0; step < 17; step++) {
			before = now();
			pose(argv[1], width, scale,
			    step <= 8 ? step : 16 - step, trim);
			elapsed = now() - before;
			panel_raster_usage(usage);
			if (usage[0] > peak)
				peak = usage[0];
			if (elapsed > maximum)
				maximum = elapsed;
		}
		panel_raster_usage(usage);
		printf("peak=%zu ", peak);
		printf("pass=%d ms=%.3f maxPoseMs=%.3f bytes=%zu entries=%zu "
		    "hits=%zu misses=%zu evictions=%zu\n", pass,
		    (now() - start) * 1000, maximum * 1000, usage[0],
		    usage[1], usage[2], usage[3], usage[4]);
		memory();
	}
	panel_raster_clear();
	return 0;
}
