/*
 * The WindowServer Kawase hook (src/menubar/kawase.c) in this process: a
 * CARenderer draws coloured bands under a CABackdropLayer while the hook is
 * off, passive and active, and the backdrop is compared with QuartzCore's
 * own output and with KWin 6.8's blur (kawase.h) of the pixels under it.
 */
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/code-page.h"
#include "../src/menubar/kawase.h"
#include "kawase.h"
#include "probe-helpers.h"

#ifndef MAK4_KAWASE_DYNAMIC
static void patchCodePage(uint32_t *target, const uint32_t *words, size_t count) {
	int code = 0;
	const char *err = mak4_code_page_patch(target, words, count, &code);
	if (err) {
		if (code) fprintf(stderr, "%s: %d\n", err, code);
		else fprintf(stderr, "%s\n", err);
		exit(1);
	}
}
#endif

enum { W = 512, H = 192, BX = 64, BY = 48, BW = 384, BH = 96 };
static id<MTLDevice> device;
static id<MTLCommandQueue> queue;
static float *targetValues;

#ifdef MAK4_KAWASE_DYNAMIC
static int (*request)(const char *, const char *, const char *);
static char runtimePath[PATH_MAX], reportPath[PATH_MAX];

static void runtimeCommand(const char *command) {
	int result = request(command, ".", reportPath);
	FILE *file = fopen(reportPath, "r");
	char line[1024];
	if (file) { while (fgets(line, sizeof(line), file)) fputs(line, stdout); fclose(file); }
	if (result) { fputs("runtime command failed\n", stderr); exit(1); }
}
#endif

static uint8_t *pattern(void) {
	uint8_t *img = malloc((size_t)W * H * 4);
	int x, y;
	if (!img) abort();
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			uint8_t *p = &img[(y * W + x) * 4];
			int i = x / 23, j = y / 17;
			p[2] = (uint8_t)((i * 53 + j * 31) % 97 * 255 / 96);
			p[1] = (uint8_t)((i * 29 + j * 17) % 89 * 255 / 88);
			p[0] = (uint8_t)((i * 71 + j * 7) % 83 * 255 / 82);
			p[3] = 255;
		}
	return img;
}

static id filter(NSString *type) { return msg_id1((id)NSClassFromString(@"CAFilter"), "filterWithType:", type); }

static id matrix_filter(void) {
	id matrix = filter(@"colorMatrix");
	struct kawase_color_matrix m = {{0}};
	int k;
	for (k = 0; k < 3; k++) { m.m[k * 5 + k] = 0.6f; m.m[k * 5 + 4] = 0.3f; }
	m.m[18] = 1;
	[matrix setValue:((NSValue *(*)(Class, SEL, struct kawase_color_matrix))objc_msgSend)(
	    NSValue.class, sel_registerName("valueWithCAColorMatrix:"), m) forKey:@"inputColorMatrix"];
	return matrix;
}

struct ReportCounts {
	unsigned marked, blurred, dropped, grown;
};

static void read_counts(struct ReportCounts *c) {
	char buf[4096];
	size_t n = 0;
	const char *p;
	int found_main = 0, found_drop = 0;
	memset(c, 0, sizeof(*c));
#ifdef MAK4_KAWASE_DYNAMIC
	FILE *f;
	if (request("kawase-status", ".", reportPath)) {
		fputs("kawase-status failed\n", stderr);
		exit(1);
	}
	f = fopen(reportPath, "r");
#else
	FILE *f = tmpfile();
	if (f) {
		mak4_kawase_report(f);
		rewind(f);
	}
#endif
	if (f) {
		n = fread(buf, 1, sizeof(buf) - 1, f);
		fclose(f);
	}
	buf[n] = '\0';
	p = buf;
	while ((p = strstr(p, "; "))) {
		unsigned m, b, g, d;
		if (sscanf(p, "; %*u gaussianBlur render(s), %*u blur_surface call(s), %u marked, %u with KWin's passes, %*u left to QuartzCore, %*u blur pyramid(s) allocated, %u damage rect(s) grown", &m, &b, &g) == 3) {
			c->marked = m; c->blurred = b; c->grown = g;
			found_main = 1;
		} else if (sscanf(p, "; %u panel backdrop filter(s) dropped", &d) == 1) {
			c->dropped = d;
			found_drop = 1;
		}
		p += 2;
	}
	if (!found_main || !found_drop) {
		fprintf(stderr, "unexpected report format:\n%s\n", buf);
		exit(1);
	}
}

static int check_unchanged(const char *tag, const struct ReportCounts *before, const struct ReportCounts *after) {
	int ok = before->marked == after->marked && before->blurred == after->blurred &&
	    before->dropped == after->dropped && before->grown == after->grown;
	printf("%-4s %-46s marked %+d kwin %+d drop %+d dod %+d\n",
	    ok ? "ok" : "FAIL", tag,
	    (int)after->marked - (int)before->marked,
	    (int)after->blurred - (int)before->blurred,
	    (int)after->dropped - (int)before->dropped,
	    (int)after->grown - (int)before->grown);
	return ok;
}

struct Scene {
	int scale, backdrop, appleMatrix, contentBlur, leadingMatrix, extraMatrix, extraVibrant, unmarked;
	double captureScale, radius, stretch;
	CGColorSpaceRef target;
	int frames, partial, mover, bar, damaged, height;
};

static struct Scene default_scene(void) {
	struct Scene s = { .scale = 2, .backdrop = 1, .captureScale = 1, .radius = 30, .stretch = 1, .frames = 3, .height = BH };
	return s;
}

static uint8_t *render(const uint8_t *img, const struct Scene *s) {
	MTLTextureDescriptor *d = [MTLTextureDescriptor
	    texture2DDescriptorWithPixelFormat:s->target ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm
	    width:W height:H mipmapped:NO];
	id<MTLTexture> t;
	NSMutableDictionary *options;
	CARenderer *r;
	CALayer *root = [CALayer layer], *box = [CALayer layer], *content = [CALayer layer], *mover = nil;
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef bc = CGBitmapContextCreate((void *)img, W, H, 8, W * 4, cs,
	    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CGImageRef ci = CGBitmapContextCreateImage(bc);
	id<MTLCommandBuffer> cb;
	uint8_t *out;
	int f;

	d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
	d.storageMode = MTLStorageModeShared;
	t = [device newTextureWithDescriptor:d];
	options = [NSMutableDictionary dictionaryWithObject:queue forKey:kCARendererMetalCommandQueue];
	if (s->target) options[kCARendererColorSpace] = (__bridge id)s->target;
	r = [CARenderer rendererWithMTLTexture:t options:options];
	root.frame = CGRectMake(0, 0, W, H);
	box.bounds = content.frame = CGRectMake(0, 0, (double)W / s->scale, (double)H / s->scale);
	box.anchorPoint = CGPointZero;
	box.transform = CATransform3DMakeScale(s->scale * s->stretch, s->scale, 1);
	content.contents = (__bridge id)ci;
	content.contentsScale = s->scale;
	if (s->contentBlur) { id blur = filter(@"gaussianBlur"); [blur setValue:@20 forKey:@"inputRadius"]; content.filters = @[blur]; }
	[box addSublayer:content];
	if (s->mover || s->partial) {
		mover = [CALayer layer];
		mover.backgroundColor = CGColorGetConstantColor(kCGColorWhite);
		mover.frame = CGRectMake(s->partial ? 97 : 103, s->bar ? 0 : 40, 4, s->bar ? (double)H / s->scale : 4);
		[box addSublayer:mover];
	}
	if (s->backdrop) {
		CALayer *b = [NSClassFromString(@"CABackdropLayer") layer];
		id blur = filter(@"gaussianBlur");
		NSMutableArray *filters;
		b.frame = CGRectMake((double)BX / s->scale, (double)BY / s->scale, (double)BW / s->scale, (double)s->height / s->scale);
		if (!s->unmarked) msg_void1(blur, "setName:", @"mak4.panel.kawase");
		[blur setValue:@(s->radius) forKey:@"inputRadius"];
		filters = [NSMutableArray arrayWithObject:blur];
		if (s->leadingMatrix) [filters insertObject:matrix_filter() atIndex:0];
		if (s->appleMatrix) [filters addObject:matrix_filter()];
		if (s->extraMatrix) [filters addObject:matrix_filter()];
		if (s->extraVibrant) [filters addObject:filter(@"vibrantDark")];
		b.filters = filters;
		[b setValue:@(s->captureScale) forKey:@"scale"];
		[box addSublayer:b];
	}
	[root addSublayer:box];
	r.layer = root; r.bounds = root.frame;
	[CATransaction flush];
	for (f = 0; f < s->frames; f++) {
		if (s->partial && f == 1) {
			[CATransaction begin]; [CATransaction setDisableActions:YES];
			mover.frame = CGRectMake(103, s->bar ? 0 : 40, 4, s->bar ? (double)H / s->scale : 4);
			[CATransaction commit]; [CATransaction flush];
		}
		[r beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL];
		[r addUpdateRect:s->partial && f ?
		    (s->damaged ? r.updateBounds : CGRectMake(BX + BW / 3, 0, 24, H)) : r.bounds];
		[r render]; [r endFrame];
	}
	cb = [queue commandBuffer]; [cb commit]; [cb waitUntilCompleted];
	out = malloc((size_t)W * H * 4);
	if (!out) abort();
	if (s->target) {
		size_t n = (size_t)W * H * 4, i;
		uint16_t *wide = malloc(n * sizeof(uint16_t));
		const __fp16 *fp;
		CGContextRef tc, sc;
		CGImageRef ti;
		if (!wide || (!targetValues && !(targetValues = calloc(n, sizeof(float))))) abort();
		[t getBytes:wide bytesPerRow:W * 8 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
		fp = (const __fp16 *)wide;
		for (i = 0; i < n; i++) targetValues[i] = (float)fp[i];
		tc = CGBitmapContextCreate(wide, W, H, 16, W * 8, s->target,
		    kCGImageAlphaPremultipliedLast | kCGBitmapFloatComponents | kCGBitmapByteOrder16Little);
		ti = CGBitmapContextCreateImage(tc);
		sc = CGBitmapContextCreate(out, W, H, 8, W * 4, cs,
		    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
		CGContextDrawImage(sc, CGRectMake(0, 0, W, H), ti);
		CGContextRelease(sc); CGImageRelease(ti); CGContextRelease(tc); free(wide);
	} else [t getBytes:out bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
	CGImageRelease(ci); CGContextRelease(bc); CGColorSpaceRelease(cs);
	return out;
}

static int inside(int x, int y) { return x >= BX && x < BX + BW && H - 1 - y >= BY && H - 1 - y < BY + BH; }

static int compare(const char *tag, const uint8_t *a, const uint8_t *b, double limit, int backdropOnly) {
	double worst = 0, sq = 0;
	size_t n = 0, at = 0;
	int x, y, c, ok;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			if (backdropOnly && !inside(x, y)) continue;
			for (c = 0; c < 3; c++) {
				size_t i = (size_t)(y * W + x) * 4 + (size_t)c;
				double e = fabs((double)a[i] - b[i]);
				if (e > worst) { worst = e; at = i; }
				sq += e * e; n++;
			}
		}
	ok = worst <= limit;
	printf("%-4s %-46s max %5.1f rms %5.2f\n", ok ? "ok" : "FAIL", tag, worst, sqrt(sq / n));
	if (!ok)
		printf("     worst at x %zu y %zu: BGR %d %d %d, want %d %d %d\n", at / 4 % W, at / 4 / W,
		    a[at / 4 * 4], a[at / 4 * 4 + 1], a[at / 4 * 4 + 2], b[at / 4 * 4], b[at / 4 * 4 + 1], b[at / 4 * 4 + 2]);
	return ok;
}

static int compare_render(const char *tag, const uint8_t *img, const struct Scene *s, const uint8_t *want, double limit) {
	uint8_t *got = render(img, s);
	int ok = compare(tag, got, want, limit, 0);
	free(got);
	return ok;
}

static void blur_channels(struct kawase_image blurred[3], const uint8_t *plain, int h, int flip, int scale, int strength) {
	int c, x, y;
	for (c = 0; c < 3; c++) {
		struct kawase_image in = kawase_image_new(BW, h);
		for (y = 0; y < h; y++)
			for (x = 0; x < BW; x++)
				in.p[(size_t)y * BW + x] = plain[((flip ? H - 1 - (BY + y) : BY + y) * W + BX + x) * 4 + c];
		blurred[c] = kawase_kwin(&in, scale, strength);
		kawase_image_free(&in);
	}
}

static uint8_t *model(const uint8_t *plain, int scale, int strength, double saturation) {
	uint8_t *out = malloc((size_t)W * H * 4);
	struct kawase_image blurred[3];
	struct kawase_color_matrix M = kawase_saturation_matrix(saturation);
	int c, x, y;
	if (!out) abort();
	memcpy(out, plain, (size_t)W * H * 4);
	blur_channels(blurred, plain, BH, 1, scale, strength);
	for (y = 0; y < BH; y++)
		for (x = 0; x < BW; x++) {
			size_t i = (size_t)y * BW + x, o = (size_t)((H - 1 - (BY + y)) * W + BX + x) * 4;
			for (c = 0; c < 3; c++) {
				int k = 2 - c;
				double v = M.m[k * 5] * blurred[2].p[i] + M.m[k * 5 + 1] * blurred[1].p[i] + M.m[k * 5 + 2] * blurred[0].p[i];
				out[o + c] = (uint8_t)lround(kawase_clampd(v, 0.0, 255.0));
			}
		}
	for (c = 0; c < 3; c++) kawase_image_free(&blurred[c]);
	return out;
}

static void install(int mode, int strength, int saturation, int noise, FILE *out) {
#ifdef MAK4_KAWASE_DYNAMIC
	char command[128]; (void)out;
	snprintf(command, sizeof(command), "%s %d %d %d",
	    mode == MAK4_KAWASE_ACTIVE ? "kawase-on" : "kawase-passive", strength, saturation, noise);
	runtimeCommand(command);
#else
	struct Mak4KawaseSettings settings = {
		strength, saturation * 10, noise, 1000, 1000
	};
	const char *err = mak4_kawase_install(patchCodePage, mode, &settings, out);
	if (err) { fprintf(stderr, "%s\n", err); exit(1); }
#endif
}

int main(int argc, char **argv) {
	@autoreleasepool {
		static const int scales[] = {1, 2}, strengths[] = {1, 5, 10, 15};
		uint8_t *img, *stock, *stockContent, *stockRefused, *stockRefusedLeading, *stockUnmarked, *stockGlass, *stockLow, *stockUnmarkedLow, *stockLeading, *under2, *under1, *want;
		int ok = 1;
		FILE *out = stdout;
		struct Scene plain2 = default_scene(), plain1 = default_scene();
		struct Scene scene2 = default_scene(), scene1 = default_scene(), content = default_scene();
		struct Scene refused, refusedLeading, unmarked, glass, unmarkedLow, apple, appleDouble, leading, partial, full, barPartial, barFull, low, thin;
		struct ReportCounts before, after;
		size_t isc, ist;

#ifdef MAK4_KAWASE_DYNAMIC
		void *runtime;
		if (argc != 2 || !realpath(argv[1], runtimePath)) return 2;
		runtime = dlopen(runtimePath, RTLD_NOW | RTLD_LOCAL);
		request = runtime ? (int (*)(const char *, const char *, const char *))dlsym(runtime, "menubar_run") : NULL;
		if (!request) { fprintf(stderr, "%s\n", dlerror()); return 2; }
		snprintf(reportPath, sizeof(reportPath), "/private/tmp/mak4-kawase-unload-%d", getpid());
#else
		(void)argc; (void)argv;
#endif
		device = MTLCreateSystemDefaultDevice(); queue = [device newCommandQueue];
		img = pattern();
		plain2.backdrop = plain1.backdrop = 0; plain1.scale = scene1.scale = 1;
		content.backdrop = 0; content.contentBlur = 1;
		stock = render(img, &scene2); stockContent = render(img, &content);
		refused = scene2; refused.stretch = 1.125; refused.appleMatrix = 1;
		stockRefused = render(img, &refused);
		refusedLeading = refused; refusedLeading.appleMatrix = 0; refusedLeading.leadingMatrix = 1;
		stockRefusedLeading = render(img, &refusedLeading);
		unmarked = scene2; unmarked.unmarked = 1;
		stockUnmarked = render(img, &unmarked);
		glass = unmarked; glass.leadingMatrix = 1; glass.appleMatrix = 1; glass.extraVibrant = 1;
		stockGlass = render(img, &glass);
		unmarkedLow = unmarked; unmarkedLow.captureScale = 0.25;
		stockUnmarkedLow = render(img, &unmarkedLow);
		low = scene2; low.captureScale = 0.25;
		stockLow = render(img, &low);
		leading = scene2; leading.leadingMatrix = 1;
		stockLeading = render(img, &leading);
		under2 = render(img, &plain2); under1 = render(img, &plain1);

		install(MAK4_KAWASE_PASSIVE, 15, 150, 0, out);
		read_counts(&before);
		ok &= compare_render("passive: unmarked backdrop vs stock", img, &unmarked, stockUnmarked, 0);
		read_counts(&after);
		ok &= check_unchanged("passive: unmarked ignored", &before, &after);
		ok &= compare_render("passive backdrop vs stock", img, &scene2, stock, 0);
		read_counts(&after);
		{
			int counted = after.marked > before.marked && after.blurred == before.blurred && after.dropped == before.dropped;
			printf("%-4s %-46s marked +%u\n", counted ? "ok" : "FAIL", "passive: marked backdrop counted", after.marked - before.marked);
			ok &= counted;
		}

		install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out);
		read_counts(&before);
		ok &= compare_render("active: content blur vs stock", img, &content, stockContent, 0);
		ok &= compare_render("active: unmarked gaussian vs stock", img, &unmarked, stockUnmarked, 0);
		ok &= compare_render("active: unmarked Liquid Glass vs stock", img, &glass, stockGlass, 0);
		ok &= compare_render("active: unmarked 0.25 scale vs stock", img, &unmarkedLow, stockUnmarkedLow, 0);
		ok &= compare_render("active: marked 0.25 scale vs stock", img, &low, stockLow, 0);
		ok &= compare_render("active: leading matrix chain vs stock", img, &leading, stockLeading, 0);
		read_counts(&after);
		ok &= check_unchanged("active: unmarked/native chains untouched", &before, &after);
		ok &= compare_render("refused blur retains Apple colour chain", img, &refused, stockRefused, 0);
		ok &= compare_render("refused blur retains a leading colour node", img, &refusedLeading, stockRefusedLeading, 0);

		for (isc = 0; isc < 2; isc++)
			for (ist = 0; ist < 4; ist++) {
				int scale = scales[isc], s = strengths[ist];
				char tag[64];
				install(MAK4_KAWASE_ACTIVE, s, 100, 0, out);
				snprintf(tag, sizeof(tag), "%dx backdrop: strength %2d vs KWin", scale, s);
				want = model(scale == 1 ? under1 : under2, scale, s, 1);
				ok &= compare_render(tag, img, scale == 1 ? &scene1 : &scene2, want, 1);
				free(want);
			}

		install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out);
		apple = scene2; apple.appleMatrix = 1;
		appleDouble = apple; appleDouble.extraMatrix = 1;
		want = model(under2, 2, 15, 1.5);
		ok &= compare_render("2x Apple matrix dropped, Saturation 150", img, &apple, want, 1);
		read_counts(&before);
		ok &= compare_render("2x chained matrix dropped, Sat 150", img, &appleDouble, want, 1);
		read_counts(&after);
		{
			int kwin_ok = after.blurred > before.blurred;
			printf("%-4s %-46s kwin +%u drop +%u\n", kwin_ok ? "ok" : "FAIL",
			    "active: marked chained matrix KWin pass", after.blurred - before.blurred, after.dropped - before.dropped);
			ok &= kwin_ok;
		}
		free(want);
		read_counts(&before);
		ok &= compare_render("active after drop: unmarked plain vs stock", img, &unmarked, stockUnmarked, 0);
		ok &= compare_render("active after drop: unmarked Glass vs stock", img, &glass, stockGlass, 0);
		read_counts(&after);
		ok &= check_unchanged("active after drop: unmarked untouched", &before, &after);

		partial = scene2; partial.partial = 1; partial.radius = 2;
		full = scene2; full.radius = 2; full.mover = 1;
		want = render(img, &full); ok &= compare_render("2x partial redraws vs full redraw", img, &partial, want, 1); free(want);

		barPartial = partial; barFull = full; barPartial.bar = barFull.bar = 1; barPartial.damaged = 1;
		want = render(img, &barFull); ok &= compare_render("2x moving bar, QuartzCore's damage vs full", img, &barPartial, want, 1); free(want);

		install(MAK4_KAWASE_ACTIVE, 1, 150, 0, out);
		want = render(img, &barFull); ok &= compare_render("2x moving bar at strength 1, damage vs full", img, &barPartial, want, 1); free(want);

#ifndef MAK4_KAWASE_DYNAMIC
		{
			const int dirty[] = {190, BY, 36, BH};
			unsigned before = mak4_kawase_probe_partial();
			int copied;
			mak4_kawase_probe_dirty(dirty);
			want = render(img, &barFull);
			ok &= compare_render("2x retained capture, dirty copy vs full", img, &barPartial, want, 1);
			mak4_kawase_probe_dirty(NULL); free(want);
			copied = mak4_kawase_probe_partial() > before;
			printf("%-4s dirty-copy path executed\n", copied ? "ok" : "FAIL");
			ok &= copied;
		}
#endif
		install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out);
#ifndef MAK4_KAWASE_DYNAMIC
		{
			const int dirty[] = {190, BY, 36, BH};
			mak4_kawase_probe_dirty(dirty);
			want = render(img, &barFull);
			ok &= compare_render("2x retained capture at strength 15 vs full", img, &barPartial, want, 1);
			mak4_kawase_probe_dirty(NULL); free(want);
		}
#endif
		{
			double worst = 0; int x, y, c, fine; uint8_t *blurred8;
			thin = scene2; thin.height = 8; blurred8 = render(img, &thin);
			for (y = BY; y < BY + 8; y++)
				for (x = BX; x < BX + BW; x++)
					for (c = 0; c < 3; c++) {
						size_t i = (size_t)(y * W + x) * 4 + (size_t)c;
						double d = fabs((double)blurred8[i] - under2[i]);
						if (d > worst) worst = d;
					}
			free(blurred8); fine = worst > 16;
			printf("%-4s %-46s max %5.1f from unblurred\n", fine ? "ok" : "FAIL", "2x 8 px backdrop is blurred", worst);
			ok &= fine;
		}

		{
			struct kawase_color_matrix M = kawase_saturation_matrix(1.5);
			double worst = 0; int at = 0, h, c, x, y, fine;
			for (h = 4; h <= 96; h += 4) {
				struct Scene grow = scene2; uint8_t *o; struct kawase_image blurred[3];
				grow.height = h; o = render(img, &grow);
				blur_channels(blurred, under2, h, 0, 2, 15);
				for (y = 0; y < h; y++)
					for (x = 0; x < BW; x++)
						for (c = 0; c < 3; c++) {
							int k = 2 - c; size_t i = (size_t)y * BW + x;
							double v = M.m[k * 5] * blurred[2].p[i] + M.m[k * 5 + 1] * blurred[1].p[i] + M.m[k * 5 + 2] * blurred[0].p[i];
							double e = fabs(kawase_clampd(v, 0.0, 255.0) - o[((BY + y) * W + BX + x) * 4 + c]);
							if (e > worst) { worst = e; at = h; }
						}
				for (c = 0; c < 3; c++) kawase_image_free(&blurred[c]);
				free(o);
			}
			fine = worst < 2;
			printf("%-4s %-46s max %5.1f (at %d px)\n", fine ? "ok" : "FAIL", "2x growing backdrop vs KWin, 4-96 px", worst, at);
			ok &= fine;
		}

		{
			CGColorSpaceRef p3 = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
			struct Scene plainP3 = plain2, sceneP3 = scene2;
			float *under = malloc((size_t)W * H * 4 * sizeof(float));
			struct kawase_image blurred[3];
			struct kawase_color_matrix M = kawase_saturation_matrix(1.5);
			double worst = 0, sq = 0; int c, x, y, k, fine;
			if (!under) abort();
			plainP3.target = sceneP3.target = p3;
			free(render(img, &plainP3)); memcpy(under, targetValues, (size_t)W * H * 4 * sizeof(float));
			free(render(img, &sceneP3));
			for (c = 0; c < 3; c++) {
				struct kawase_image in = kawase_image_new(BW, BH);
				for (y = 0; y < BH; y++)
					for (x = 0; x < BW; x++)
						in.p[(size_t)y * BW + x] = 255 * under[((H - 1 - (BY + y)) * W + BX + x) * 4 + c];
				blurred[c] = kawase_kwin(&in, 2, 15); kawase_image_free(&in);
			}
			for (y = 0; y < BH; y++)
				for (x = 0; x < BW; x++)
					for (k = 0; k < 3; k++) {
						size_t i = (size_t)y * BW + x;
						double wv = M.m[k * 5] * blurred[0].p[i] + M.m[k * 5 + 1] * blurred[1].p[i] + M.m[k * 5 + 2] * blurred[2].p[i];
						double e = fabs(255 * targetValues[((H - 1 - (BY + y)) * W + BX + x) * 4 + k] - wv);
						if (e > worst) worst = e; sq += e * e;
					}
			fine = worst <= 1;
			printf("%-4s %-46s max %5.1f rms %5.2f\n", fine ? "ok" : "FAIL",
			    "2x P3 backdrop: Saturation 150 vs KWin in P3", worst, sqrt(sq / (BW * BH * 3)));
			ok &= fine;
			for (c = 0; c < 3; c++) kawase_image_free(&blurred[c]);
			free(under); CGColorSpaceRelease(p3);
		}

		{
			uint8_t *quiet, *noisy; double sum = 0, mean;
			int lo = 255, hi = -255, outside = 0, x, y, c, fine; size_t n = 0;
			install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out); quiet = render(img, &scene2);
			install(MAK4_KAWASE_ACTIVE, 15, 150, 5, out); noisy = render(img, &scene2);
			for (y = 0; y < H; y++)
				for (x = 0; x < W; x++)
					for (c = 0; c < 3; c++) {
						int d = noisy[(y * W + x) * 4 + c] - quiet[(y * W + x) * 4 + c];
						if (!inside(x, y)) { if (abs(d) > outside) outside = abs(d); continue; }
						sum += d; n++; if (d < lo) lo = d; if (d > hi) hi = d;
					}
			free(quiet); free(noisy); mean = sum / n;
			fine = lo >= 0 && hi <= 4 && fabs(mean - 2) < 0.1 && outside == 0;
			printf("%-4s %-46s range %d..%d mean %.2f, outside %d\n", fine ? "ok" : "FAIL", "noise 5 minus noise 0", lo, hi, mean, outside);
			ok &= fine;
		}
#ifdef MAK4_KAWASE_DYNAMIC
		{
			double deadline = CACurrentMediaTime() + 4; int unloaded;
			runtimeCommand("retire");
			while (probe_dyld_mapped(runtimePath) && CACurrentMediaTime() < deadline)
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
			unloaded = !probe_dyld_mapped(runtimePath);
			printf("%-4s active renderer drains GPU work and unloads\n", unloaded ? "ok" : "FAIL");
			ok &= unloaded; unlink(reportPath);
		}
#else
		{
			const char *err;
			mak4_kawase_report(out);
			if ((err = mak4_kawase_remove(patchCodePage, out))) { fprintf(stderr, "%s\n", err); return 1; }
		}
#endif
		ok &= compare_render("removed backdrop vs stock", img, &scene2, stock, 0);
		free(under1); free(under2); free(stockLeading); free(stockLow); free(stockUnmarkedLow);
		free(stockGlass); free(stockUnmarked); free(stockRefusedLeading); free(stockRefused);
		free(stockContent); free(stock); free(img); free(targetValues);
		return ok ? 0 : 1;
	}
}
