/*
 * The live top panel against KWin drawing the same pixels: the screen below
 * the panel window, blurred as plugins/blur/blur.cpp does (panel rect only,
 * clamp-to-edge, logical-size copy, Saturation 150 in the last pass), with
 * mak4's Oxygen frame composited over it. The live panel also carries KWin's
 * noise, 0-4 levels. Prints max/rms per channel and sample pixels.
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

struct RGBA {
	int w, h;
	double *p;
};

static const double *
rgba_at(const struct RGBA *img, int x, int y)
{
	return &img->p[((size_t)y * (size_t)img->w + (size_t)x) * 4];
}

static struct RGBA
rgba_read(CGImageRef image)
{
	struct RGBA out;
	uint8_t *raw;
	CGColorSpaceRef cs;
	CGContextRef c;
	size_t n, i;

	out.w = (int)CGImageGetWidth(image);
	out.h = (int)CGImageGetHeight(image);
	n = (size_t)out.w * (size_t)out.h * 4;
	raw = malloc(n);
	out.p = malloc(n * sizeof(double));
	if (!raw || !out.p)
		abort();
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	c = CGBitmapContextCreate(raw, (size_t)out.w, (size_t)out.h, 8,
	    (size_t)out.w * 4, cs,
	    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGContextDrawImage(c, CGRectMake(0, 0, out.w, out.h), image);
	CGContextRelease(c);
	CGColorSpaceRelease(cs);
	for (i = 0; i < n; i++)
		out.p[i] = raw[i];
	free(raw);
	return out;
}

static void
rgba_free(struct RGBA *img)
{
	free(img->p);
	img->p = NULL;
}

static CGWindowID
panelWindow(void)
{
	NSArray *all = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionOnScreenOnly, kCGNullWindowID));
	NSDictionary *w;

	for (w in all)
		if ([w[(id)kCGWindowOwnerName] isEqual:@"panel-items"] &&
		    [w[(id)kCGWindowLayer] intValue] > 0)
			return [w[(id)kCGWindowNumber] unsignedIntValue];
	return 0;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		static const int xs_list[] = {100, 400, 700, 1000, 1300};
		static const int ys_list[] = {16, 40};
		CGWindowID panel = argc > 1 ? (CGWindowID)atoi(argv[1]) :
		    panelWindow();
		int scale;
		CGRect rect;
		CGImageRef live, below, frameImage;
		struct RGBA got, back, frame;
		char error[512] = "";
		const char *assets;
		struct kawase_color_matrix M;
		struct kawase_image blurred[3];
		double worst[3] = {0}, squares[3] = {0};
		int k, i, x, y, n = 0;
		size_t ix, iy;

		CGImageRef (*captureImage)(CGRect, CGWindowListOption,
		    CGWindowID, CGWindowImageOption) =
		    (CGImageRef (*)(CGRect, CGWindowListOption, CGWindowID,
		    CGWindowImageOption))dlsym(RTLD_DEFAULT,
		    "CGWindowListCreateImage");

		if (!panel || !captureImage) {
			fprintf(stderr, "no on-screen panel window\n");
			return 1;
		}
		scale = (int)NSScreen.mainScreen.backingScaleFactor;
		rect = CGRectMake(px, py, pw, ph);
		live = captureImage(rect, kCGWindowListOptionOnScreenOnly,
		    kCGNullWindowID, kCGWindowImageBestResolution);
		below = captureImage(rect,
		    kCGWindowListOptionOnScreenBelowWindow, panel,
		    kCGWindowImageBestResolution);
		if (!live || !below) {
			if (live)
				CGImageRelease(live);
			if (below)
				CGImageRelease(below);
			fprintf(stderr,
			    "capture failed (Screen Recording permission?)\n");
			return 1;
		}
		got = rgba_read(live);
		back = rgba_read(below);
		CGImageRelease(live);
		CGImageRelease(below);
		assets = getenv("MAK4_PANEL_ASSETS");
		frameImage = mak4_panel_image(assets ? assets : "assets/panel",
		    "top", 15, pw, ph, scale, error, sizeof(error));
		if (!frameImage) {
			rgba_free(&got);
			rgba_free(&back);
			fprintf(stderr, "panel artwork: %s\n", error);
			return 1;
		}
		frame = rgba_read(frameImage);
		CGImageRelease(frameImage);
		M = kawase_saturation_matrix(1.5);
		for (k = 0; k < 3; k++) {
			struct kawase_image channel = kawase_image_new(back.w,
			    back.h);

			for (i = 0; i < back.w * back.h; i++)
				channel.p[i] = back.p[(size_t)i * 4 + k] /
				    255.0;
			blurred[k] = kawase_kwin(&channel, scale, strength);
			kawase_image_free(&channel);
		}
		for (y = 0; y < got.h; y++)
			for (x = 0; x < got.w; x++) {
				const double *f = rgba_at(&frame, x, y);
				const double *g = rgba_at(&got, x, y);

				for (k = 0; k < 3; k++) {
					double v = M.m[k * 5 + 3];
					double want, d;
					int j;

					for (j = 0; j < 3; j++)
						v += M.m[k * 5 + j] *
						    blurred[j].p[(size_t)y *
						    (size_t)got.w + (size_t)x];
					want = f[k] + (1 - f[3] / 255) * 255 *
					    kawase_clampd(v, 0.0, 1.0);
					d = fabs(g[k] - want);
					if (d > worst[k])
						worst[k] = d;
					squares[k] += d * d;
				}
				n++;
			}
		printf("live panel vs KWin of the same pixels (max/rms per "
		    "channel, levels of 255):");
		for (k = 0; k < 3; k++)
			printf("  %5.1f/%5.1f", worst[k],
			    sqrt(squares[k] / n));
		printf("\n x,y pt   below          live           KWin\n");
		for (ix = 0; ix < sizeof(xs_list) / sizeof(xs_list[0]); ix++)
			for (iy = 0; iy < sizeof(ys_list) / sizeof(ys_list[0]);
			    iy++) {
				int xs = xs_list[ix], ys = ys_list[iy];
				const double *f, *g, *b;
				double want[3];

				x = xs * scale;
				y = ys * scale;
				f = rgba_at(&frame, x, y);
				g = rgba_at(&got, x, y);
				b = rgba_at(&back, x, y);
				for (k = 0; k < 3; k++) {
					double v = M.m[k * 5 + 3];
					int j;

					for (j = 0; j < 3; j++)
						v += M.m[k * 5 + j] *
						    blurred[j].p[(size_t)y *
						    (size_t)got.w + (size_t)x];
					want[k] = f[k] + (1 - f[3] / 255) *
					    255 * kawase_clampd(v, 0.0, 1.0);
				}
				printf("%4d,%-3d %3.0f/%3.0f/%3.0f    "
				    "%3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f\n",
				    xs, ys, b[0], b[1], b[2], g[0], g[1], g[2],
				    want[0], want[1], want[2]);
			}
		for (k = 0; k < 3; k++)
			kawase_image_free(&blurred[k]);
		rgba_free(&frame);
		rgba_free(&back);
		rgba_free(&got);
	}
	return 0;
}
