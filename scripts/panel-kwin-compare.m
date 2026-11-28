/*
 * The live top panel against KWin drawing the same pixels.
 * Read-only; needs Screen Recording. Usage: panel-kwin-compare [WINDOW-ID]
 */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/panel-image.h"
#include "kawase.h"

static const int strength = 15;
static const double px = 8, py = 8, pw = 1424, ph = 48;

struct RGBA { int w, h; double *p; };

static const double *
rgba_at(const struct RGBA *img, int x, int y)
{
	return &img->p[((size_t)y * (size_t)img->w + (size_t)x) * 4];
}

static struct RGBA
rgba_read(CGImageRef image)
{
	struct RGBA out = {(int)CGImageGetWidth(image), (int)CGImageGetHeight(image), NULL};
	size_t n = (size_t)out.w * (size_t)out.h * 4, i;
	uint8_t *raw = malloc(n);
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef c;

	out.p = malloc(n * sizeof(double));
	if (!raw || !out.p)
		abort();
	c = CGBitmapContextCreate(raw, (size_t)out.w, (size_t)out.h, 8, (size_t)out.w * 4, cs,
	    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGContextDrawImage(c, CGRectMake(0, 0, out.w, out.h), image);
	CGContextRelease(c);
	CGColorSpaceRelease(cs);
	for (i = 0; i < n; i++)
		out.p[i] = raw[i];
	free(raw);
	return out;
}

static CGWindowID
panelWindow(void)
{
	NSArray *all = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionOnScreenOnly, kCGNullWindowID));

	for (NSDictionary *w in all)
		if ([w[(id)kCGWindowOwnerName] isEqual:@"panel-items"] &&
		    [w[(id)kCGWindowLayer] intValue] > 0)
			return [w[(id)kCGWindowNumber] unsignedIntValue];
	return 0;
}

static void
kwin_pixel(const struct kawase_color_matrix *M, const struct kawase_image blurred[3],
    const double *f, size_t idx, double want[3])
{
	int k, j;

	for (k = 0; k < 3; k++) {
		double v = M->m[k * 5 + 3];
		for (j = 0; j < 3; j++)
			v += M->m[k * 5 + j] * blurred[j].p[idx];
		want[k] = f[k] + (1 - f[3] / 255) * 255 * kawase_clampd(v, 0.0, 1.0);
	}
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		static const int xs_list[] = {100, 400, 700, 1000, 1300}, ys_list[] = {16, 40};
		CGWindowID panel = argc > 1 ? (CGWindowID)atoi(argv[1]) : panelWindow();
		CGImageRef (*captureImage)(CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption) =
		    (CGImageRef (*)(CGRect, CGWindowListOption, CGWindowID, CGWindowImageOption))
		    dlsym(RTLD_DEFAULT, "CGWindowListCreateImage");
		int scale, k, i, x, y, n = 0;
		CGRect rect = CGRectMake(px, py, pw, ph);
		CGImageRef live, below, frameImage;
		struct RGBA got, back, frame;
		char error[512] = "";
		const char *assets = getenv("MAK4_PANEL_ASSETS");
		struct kawase_color_matrix M;
		struct kawase_image blurred[3];
		double worst[3] = {0}, squares[3] = {0};
		size_t ix, iy;

		if (!panel || !captureImage) {
			fprintf(stderr, "no on-screen panel window\n");
			return 1;
		}
		scale = (int)NSScreen.mainScreen.backingScaleFactor;
		live = captureImage(rect, kCGWindowListOptionOnScreenOnly,
		    kCGNullWindowID, kCGWindowImageBestResolution);
		below = captureImage(rect, kCGWindowListOptionOnScreenBelowWindow,
		    panel, kCGWindowImageBestResolution);
		if (!live || !below) {
			CGImageRelease(live);
			CGImageRelease(below);
			fprintf(stderr, "capture failed (Screen Recording permission?)\n");
			return 1;
		}
		got = rgba_read(live);
		back = rgba_read(below);
		CGImageRelease(live);
		CGImageRelease(below);
		frameImage = mak4_panel_image(assets ? assets : "assets/panel",
		    "top", 15, pw, ph, scale, error, sizeof(error));
		if (!frameImage) {
			free(got.p);
			free(back.p);
			fprintf(stderr, "panel artwork: %s\n", error);
			return 1;
		}
		frame = rgba_read(frameImage);
		CGImageRelease(frameImage);
		M = kawase_saturation_matrix(1.5);
		for (k = 0; k < 3; k++) {
			struct kawase_image ch = kawase_image_new(back.w, back.h);
			for (i = 0; i < back.w * back.h; i++)
				ch.p[i] = back.p[(size_t)i * 4 + k] / 255.0;
			blurred[k] = kawase_kwin(&ch, scale, strength);
			kawase_image_free(&ch);
		}
		for (y = 0; y < got.h; y++)
			for (x = 0; x < got.w; x++, n++) {
				const double *f = rgba_at(&frame, x, y), *g = rgba_at(&got, x, y);
				double want[3];

				kwin_pixel(&M, blurred, f, (size_t)y * (size_t)got.w + (size_t)x, want);
				for (k = 0; k < 3; k++) {
					double d = fabs(g[k] - want[k]);
					if (d > worst[k])
						worst[k] = d;
					squares[k] += d * d;
				}
			}
		printf("live panel vs KWin of the same pixels (max/rms per channel, levels of 255):");
		for (k = 0; k < 3; k++)
			printf("  %5.1f/%5.1f", worst[k], sqrt(squares[k] / n));
		printf("\n x,y pt   below          live           KWin\n");
		for (ix = 0; ix < sizeof(xs_list) / sizeof(xs_list[0]); ix++)
			for (iy = 0; iy < sizeof(ys_list) / sizeof(ys_list[0]); iy++) {
				int xs = xs_list[ix], ys = ys_list[iy];
				const double *f, *g, *b;
				double want[3];

				x = xs * scale;
				y = ys * scale;
				f = rgba_at(&frame, x, y);
				g = rgba_at(&got, x, y);
				b = rgba_at(&back, x, y);
				kwin_pixel(&M, blurred, f, (size_t)y * (size_t)got.w + (size_t)x, want);
				printf("%4d,%-3d %3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f\n",
				    xs, ys, b[0], b[1], b[2], g[0], g[1], g[2], want[0], want[1], want[2]);
			}
		for (k = 0; k < 3; k++)
			kawase_image_free(&blurred[k]);
		free(frame.p);
		free(back.p);
		free(got.p);
	}
	return 0;
}
