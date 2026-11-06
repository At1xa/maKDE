#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/status-canvas.h"

static unsigned contexts, surfaces;
static int fail_context, fail_surface, fail_lock;

static CGContextRef
create_context(void *data, size_t width, size_t height, size_t bits,
    size_t row, CGColorSpaceRef space, uint32_t info)
{
	contexts++;
	return fail_context ? NULL : CGBitmapContextCreate(data, width,
	    height, bits, row, space, info);
}

static IOSurfaceRef
create_surface(size_t width, size_t height)
{
	surfaces++;
	return fail_surface ? NULL : mak4_status_pixels_create(width, height);
}

static kern_return_t
lock_surface(IOSurfaceRef surface, uint32_t options, uint32_t *seed)
{
	return fail_lock ? kIOReturnError :
	    IOSurfaceLock(surface, options, seed);
}

#define CGBitmapContextCreate create_context
#define mak4_status_pixels_create create_surface
#define IOSurfaceLock lock_surface
#include "../src/menubar/status-canvas.c"
#undef CGBitmapContextCreate
#undef mak4_status_pixels_create
#undef IOSurfaceLock

#define CHECK(value) do { \
    if (!(value)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #value); \
        exit(1); \
    } \
} while (0)

static void
paint(CGContextRef context, int alternate)
{
	CGContextSetRGBFillColor(context, alternate ? 1 : 0, 0.5, 0.25, 1);
	CGContextFillRect(context, CGRectMake(1, 2, 12, 15));
}

static IOSurfaceRef
frame(struct Mak4StatusCanvas *canvas, size_t width, IOSurfaceRef current,
    int alternate)
{
	CGContextRef context;

	context = mak4_status_canvas_begin(canvas, width, 44);
	CHECK(context);
	paint(context, alternate);
	return mak4_status_canvas_finish(canvas, current);
}

static void
verify(void)
{
	struct Mak4StatusCanvas canvas = {0};
	IOSurfaceRef first, same, changed, reference;
	CGContextRef context, saved;
	CGImageRef snapshot;
	unsigned i;
	size_t bytes;
	void *copy;

	CHECK(!mak4_status_canvas_begin(&canvas, 0, 44));
	CHECK(!mak4_status_canvas_begin(&canvas, SIZE_MAX, 44));
	first = frame(&canvas, 44, NULL, 0);
	CHECK(first && contexts == 1 && surfaces == 1);
	reference = mak4_status_pixels_create(44, 44);
	CHECK(reference);
	context = mak4_status_pixels_lock(reference);
	CHECK(context);
	paint(context, 0);
	CHECK(mak4_status_pixels_unlock(reference, context));
	CHECK(mak4_status_pixels_equal(first, reference) == 1);
	snapshot = CGBitmapContextCreateImage(canvas.context);
	CHECK(snapshot);
	bytes = IOSurfaceGetBytesPerRow(first) * IOSurfaceGetHeight(first);
	copy = malloc(bytes);
	CHECK(copy);
	CHECK(IOSurfaceLock(first, kIOSurfaceLockReadOnly, NULL) == 0);
	memcpy(copy, IOSurfaceGetBaseAddress(first), bytes);
	CHECK(IOSurfaceUnlock(first, kIOSurfaceLockReadOnly, NULL) == 0);
	for (i = 0; i < 1000; i++) {
		same = frame(&canvas, 44, first, 0);
		CHECK(same == first);
		CFRelease(same);
	}
	CHECK(contexts == 1 && surfaces == 1);
	changed = frame(&canvas, 44, first, 1);
	CHECK(changed && changed != first && contexts == 1 && surfaces == 2);
	CHECK(mak4_status_pixels_equal(first, changed) == 0);
	context = mak4_status_pixels_lock(reference);
	CHECK(context);
	CGContextDrawImage(context, CGRectMake(0, 0, 44, 44), snapshot);
	CHECK(mak4_status_pixels_unlock(reference, context));
	CHECK(mak4_status_pixels_equal(first, reference) == 1);
	CGImageRelease(snapshot);
	CHECK(IOSurfaceLock(first, kIOSurfaceLockReadOnly, NULL) == 0);
	CHECK(!memcmp(copy, IOSurfaceGetBaseAddress(first), bytes));
	CHECK(IOSurfaceUnlock(first, kIOSurfaceLockReadOnly, NULL) == 0);
	free(copy);
	context = mak4_status_canvas_begin(&canvas, 44, 44);
	CHECK(context);
	CHECK(!mak4_status_canvas_begin(&canvas, 44, 44));
	CGContextTranslateCTM(context, 20, 10);
	CGContextClipToRect(context, CGRectMake(0, 0, 1, 1));
	CGContextSetTextMatrix(context, CGAffineTransformMakeScale(2, 3));
	CGContextMoveToPoint(context, 12, 13);
	same = mak4_status_canvas_finish(&canvas, NULL);
	CHECK(same);
	CFRelease(same);
	context = mak4_status_canvas_begin(&canvas, 44, 44);
	CHECK(CGAffineTransformIsIdentity(CGContextGetCTM(context)));
	CHECK(CGAffineTransformIsIdentity(CGContextGetTextMatrix(context)));
	CHECK(CGContextIsPathEmpty(context));
	paint(context, 0);
	same = mak4_status_canvas_finish(&canvas, first);
	CHECK(same == first);
	CFRelease(same);
	fail_lock = 1;
	CHECK(!frame(&canvas, 44, first, 0));
	fail_lock = 0;
	fail_surface = 1;
	CHECK(!frame(&canvas, 44, first, 1));
	fail_surface = 0;
	same = frame(&canvas, 44, first, 0);
	CHECK(same == first);
	CFRelease(same);
	saved = canvas.context;
	fail_context = 1;
	CHECK(!mak4_status_canvas_begin(&canvas, 88, 44));
	CHECK(canvas.context == saved);
	CHECK(!canvas.drawing);
	fail_context = 0;
	same = frame(&canvas, 88, first, 0);
	CHECK(same && IOSurfaceGetWidth(same) == 88);
	CFRelease(same);
	mak4_status_canvas_clear(&canvas);
	CHECK(!canvas.context && !canvas.drawing);
	CHECK(mak4_status_pixels_equal(first, reference) == 1);
	CFRelease(first);
	CFRelease(changed);
	CFRelease(reference);
	puts("status canvas: pixels, reuse, immutability, recovery passed");
}

static void
clear_padding(void)
{
	struct Mak4StatusCanvas canvas = {0};
	CGContextRef context;
	IOSurfaceRef surface;
	size_t width, row, height = 7, i, y;
	unsigned char *pixels;

	for (width = 1; width <= 80; width++) {
		context = mak4_status_canvas_begin(&canvas, width, height);
		CHECK(context);
		row = CGBitmapContextGetBytesPerRow(context);
		pixels = CGBitmapContextGetData(context);
		for (i = 0; i < row * height; i++)
			CHECK(!pixels[i]);
		/* Writers stay within each row's width * 4 bytes. */
		for (y = 0; y < height; y++)
			memset(pixels + y * row, 0xff, width * 4);
		surface = mak4_status_canvas_finish(&canvas, NULL);
		CHECK(surface);
		CFRelease(surface);
		context = mak4_status_canvas_begin(&canvas, width, height);
		CHECK(context);
		pixels = CGBitmapContextGetData(context);
		for (i = 0; i < row * height; i++)
			CHECK(!pixels[i]);
		surface = mak4_status_canvas_finish(&canvas, NULL);
		CHECK(surface);
		CFRelease(surface);
	}
	mak4_status_canvas_clear(&canvas);
}

static void
benchmark(int cached, int changing)
{
	struct Mak4StatusCanvas canvas = {0};
	mach_timebase_info_data_t timebase;
	IOSurfaceRef current = NULL, candidate;
	CGContextRef context;
	uint64_t start, elapsed;
	unsigned i;

	start = mach_absolute_time();
	for (i = 0; i < 10000; i++) {
		if (cached) {
			candidate = frame(&canvas, 44, current,
			    changing && (i & 1));
		} else {
			candidate = mak4_status_pixels_create(44, 44);
			CHECK(candidate);
			context = mak4_status_pixels_lock(candidate);
			CHECK(context);
			paint(context, changing && (i & 1));
			CHECK(mak4_status_pixels_unlock(candidate, context));
		}
		CHECK(candidate);
		CHECK(mak4_status_pixels_equal(candidate, current) >= 0);
		if (current)
			CFRelease(current);
		current = candidate;
	}
	elapsed = mach_absolute_time() - start;
	mach_timebase_info(&timebase);
	printf("%s %s: %.2f us/frame\n", cached ? "canvas" : "direct",
	    changing ? "changing" : "unchanged",
	    (double)elapsed * timebase.numer / timebase.denom / 1e7);
	CFRelease(current);
	mak4_status_canvas_clear(&canvas);
}

int
main(void)
{
	verify();
	clear_padding();
	benchmark(0, 0);
	benchmark(1, 0);
	benchmark(0, 1);
	benchmark(1, 1);
	return 0;
}
