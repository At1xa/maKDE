/*
 * A changed status frame reuses the surface its receiver released, never the
 * frame it still shows; an unchanged frame is still the current one.
 */
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-render.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static IOSurfaceRef
frame(struct Mak4StatusCanvas *canvas, size_t width, double red,
    IOSurfaceRef current)
{
	CGContextRef context = mak4_status_canvas_begin(canvas, width, 8);

	CHECK(context);
	CGContextSetRGBFillColor(context, red, 0, 0, 1);
	CGContextFillRect(context, CGRectMake(0, 0, width, 8));
	return mak4_status_canvas_finish(canvas, current);
}

static unsigned
pixel(IOSurfaceRef surface)
{
	unsigned value;

	CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == 0);
	value = *(unsigned *)IOSurfaceGetBaseAddress(surface);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == 0);
	return value;
}

int
main(void)
{
	struct Mak4StatusCanvas canvas = {0};
	IOSurfaceRef first, second, same, third, fourth, small;

	first = frame(&canvas, 16, 1, NULL);
	CHECK(first);
	/* Unchanged pixels: the current frame itself. */
	same = frame(&canvas, 16, 1, first);
	CHECK(same == first);
	CFRelease(same);
	/* Changed, nothing released: a new frame; the shown one is intact. */
	second = frame(&canvas, 16, .5, first);
	CHECK(second && second != first && pixel(first) != pixel(second));
	/* The receiver let go of first: the next change is written into it. */
	mak4_status_canvas_recycle(&canvas, first);
	third = frame(&canvas, 16, .25, second);
	CHECK(third == first && pixel(third) != pixel(second));
	/* A released frame of another size is not reused. */
	small = frame(&canvas, 8, 1, NULL);
	CHECK(small);
	mak4_status_canvas_recycle(&canvas, small);
	fourth = frame(&canvas, 16, .75, third);
	CHECK(fourth && fourth != small && fourth != third && fourth != second);
	CHECK(!canvas.spare);
	CFRelease(fourth);
	CFRelease(small);
	CFRelease(third);
	CFRelease(second);
	CFRelease(first);
	mak4_status_canvas_clear(&canvas);
	printf("PASS: status frames reuse released surfaces, never a shown one\n");
	return 0;
}
