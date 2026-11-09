// The WindowServer Kawase hook (src/menubar/kawase.c) in this process: a CARenderer
// draws coloured bands under a CABackdropLayer while the hook is off, passive and active,
// and the backdrop is compared with QuartzCore's own output and with KWin 6.8's blur
// (kawase.hpp) of the pixels under it, at 1x and 2x. A content blur must stay QuartzCore's.
// No window, no WindowServer.
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <sstream>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <unistd.h>
#include "kawase.hpp"
#include "../src/menubar/code-page.h"
#include "../src/menubar/kawase.h"

#ifndef MAK4_KAWASE_DYNAMIC
static void patchCodePage(uint32_t *target, const uint32_t *words, size_t count)
{
	int code = 0;
	if (const char *error = mak4_code_page_patch(target, words, count, &code))
		throw std::runtime_error(std::string(error) + (code ? ": " + std::to_string(code) : ""));
}
#endif

static const int W = 512, H = 192, BX = 64, BY = 48, BW = 384, BH = 96; // backdrop, device px
static id<MTLDevice> device;
static id<MTLCommandQueue> queue;
#ifdef MAK4_KAWASE_DYNAMIC
static int (*request)(const char *, const char *, const char *);
static char runtimePath[PATH_MAX], reportPath[PATH_MAX];

static void runtimeCommand(const char *command)
{
	int result = request(command, ".", reportPath);
	FILE *file = fopen(reportPath, "r");
	char line[1024];
	if (file) {
		while (fgets(line, sizeof(line), file))
			fputs(line, stdout);
		fclose(file);
	}
	if (result)
		throw std::runtime_error("runtime command failed");
}

static bool runtimeMapped()
{
	for (uint32_t i = 0; i < _dyld_image_count(); i++)
		if (!strcmp(_dyld_get_image_name(i), runtimePath))
			return true;
	return false;
}
#endif

// Bands that vary across and along, BGRA, opaque.
static std::vector<uint8_t> pattern()
{
	std::vector<uint8_t> img(W * H * 4);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			uint8_t *p = &img[(y * W + x) * 4];
			int i = x / 23, j = y / 17;
			p[2] = (i * 53 + j * 31) % 97 * 255 / 96;
			p[1] = (i * 29 + j * 17) % 89 * 255 / 88;
			p[0] = (i * 71 + j * 7) % 83 * 255 / 82;
			p[3] = 255;
		}
	return img;
}

static id filter(NSString *type) { return ((id(*)(Class, SEL, NSString *))objc_msgSend)(NSClassFromString(@"CAFilter"), sel_registerName("filterWithType:"), type); }

struct Scene {
	int scale = 2;
	bool backdrop = true, appleMatrix = false, contentBlur = false;
	bool leadingMatrix = false; // the matrix before the Gaussian, as Mission Control's materials
	double captureScale = 1;
	CGColorSpaceRef target = nullptr;
	int frames = 3;
	bool partial = false, mover = false; // see the mover below
	bool bar = false, damaged = false; // a full-height mover; redraw only QuartzCore's damage
	double radius = 30; // Apple's inputRadius, which also dilates the damage QuartzCore recaptures
	double stretch = 1;
	int height = BH; // device px, from BY
};

// The pattern at the given scale under a backdrop with a gaussianBlur (and optionally an
// Apple-style colour matrix after it). With a target space, the output is converted back
// to sRGB as a screen capture is, and the target's own values are kept in targetValues.
static std::vector<float> targetValues; // RGBA
static std::vector<uint8_t> render(const std::vector<uint8_t> &img, const Scene &s)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:s.target ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
	d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
	d.storageMode = MTLStorageModeShared;
	id<MTLTexture> t = [device newTextureWithDescriptor:d];
	NSMutableDictionary *options = [NSMutableDictionary dictionaryWithObject:queue forKey:kCARendererMetalCommandQueue];
	if (s.target)
		options[kCARendererColorSpace] = (__bridge id)s.target;
	CARenderer *r = [CARenderer rendererWithMTLTexture:t options:options];
	CALayer *root = [CALayer layer], *box = [CALayer layer], *content = [CALayer layer];
	root.frame = CGRectMake(0, 0, W, H);
	box.bounds = content.frame = CGRectMake(0, 0, W / s.scale, H / s.scale);
	box.anchorPoint = CGPointZero;
	box.transform = CATransform3DMakeScale(s.scale * s.stretch, s.scale, 1);
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef bc = CGBitmapContextCreate((void *)img.data(), W, H, 8, W * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CGImageRef ci = CGBitmapContextCreateImage(bc);
	content.contents = (__bridge id)ci;
	content.contentsScale = s.scale;
	if (s.contentBlur) {
		id blur = filter(@"gaussianBlur");
		[blur setValue:@20 forKey:@"inputRadius"];
		content.filters = @[blur];
	}
	[box addSublayer:content];
	// A small layer under the backdrop, inside the redrawn strip: at its final place from the
	// start (mover), or moved there after the first frame as a dragged window is (partial).
	CALayer *mover = nil;
	if (s.mover || s.partial) {
		mover = [CALayer layer];
		mover.backgroundColor = CGColorGetConstantColor(kCGColorWhite);
		mover.frame = CGRectMake(s.partial ? 97 : 103, s.bar ? 0 : 40, 4, s.bar ? H / s.scale : 4);
		[box addSublayer:mover];
	}
	if (s.backdrop) {
		CALayer *b = [NSClassFromString(@"CABackdropLayer") layer];
		b.frame = CGRectMake(BX / s.scale, BY / s.scale, BW / s.scale, s.height / s.scale);
		id blur = filter(@"gaussianBlur");
		[blur setValue:@(s.radius) forKey:@"inputRadius"];
		NSMutableArray *filters = [NSMutableArray arrayWithObject:blur];
		if (s.appleMatrix) {
			id matrix = filter(@"colorMatrix");
			kawase::ColorMatrix m{};
			for (int k = 0; k < 3; k++)
				m.m[k * 5 + k] = 0.6f, m.m[k * 5 + 4] = 0.3f; // a material's tint: dimmed, lifted
			m.m[18] = 1;
			[matrix setValue:((NSValue * (*)(Class, SEL, kawase::ColorMatrix)) objc_msgSend)(NSValue.class, sel_registerName("valueWithCAColorMatrix:"), m) forKey:@"inputColorMatrix"];
			if (s.leadingMatrix)
				[filters insertObject:matrix atIndex:0];
			else
				[filters addObject:matrix];
		}
		b.filters = filters;
		[b setValue:@(s.captureScale) forKey:@"scale"];
		[box addSublayer:b];
	}
	[root addSublayer:box];
	r.layer = root;
	r.bounds = root.frame;
	[CATransaction flush];
	for (int f = 0; f < s.frames; f++) {
		if (s.partial && f == 1) {
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			mover.frame = CGRectMake(103, s.bar ? 0 : 40, 4, s.bar ? H / s.scale : 4);
			[CATransaction commit];
			[CATransaction flush];
		}
		[r beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL];
		[r addUpdateRect:s.partial && f ? s.damaged ? r.updateBounds : CGRectMake(BX + BW / 3, 0, 24, H) : r.bounds];
		[r render];
		[r endFrame];
	}
	id<MTLCommandBuffer> cb = [queue commandBuffer];
	[cb commit];
	[cb waitUntilCompleted];
	std::vector<uint8_t> out(W * H * 4);
	// A half-float target keeps quantization to the final 8-bit sRGB conversion.
	std::vector<uint16_t> wide(s.target ? W * H * 4 : 0);
	if (s.target) {
		[t getBytes:wide.data() bytesPerRow:W * 8 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
		targetValues.assign(reinterpret_cast<const __fp16 *>(wide.data()), reinterpret_cast<const __fp16 *>(wide.data()) + wide.size());
		CGContextRef tc = CGBitmapContextCreate(wide.data(), W, H, 16, W * 8, s.target, kCGImageAlphaPremultipliedLast | kCGBitmapFloatComponents | kCGBitmapByteOrder16Little);
		CGImageRef ti = CGBitmapContextCreateImage(tc);
		CGContextRef sc = CGBitmapContextCreate(out.data(), W, H, 8, W * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
		CGContextDrawImage(sc, CGRectMake(0, 0, W, H), ti);
		CGContextRelease(sc);
		CGImageRelease(ti);
		CGContextRelease(tc);
	} else
		[t getBytes:out.data() bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
	CGImageRelease(ci);
	CGContextRelease(bc);
	CGColorSpaceRelease(cs);
	return out;
}

// The rows of the output that hold the backdrop (the renderer's output is flipped).
static bool inside(int x, int y) { return x >= BX && x < BX + BW && H - 1 - y >= BY && H - 1 - y < BY + BH; }

static bool compare(const char *tag, const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, double limit, bool backdropOnly = false)
{
	double worst = 0, sq = 0;
	size_t n = 0, at = 0;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			if (backdropOnly && !inside(x, y))
				continue;
			for (int c = 0; c < 3; c++) {
				size_t i = (size_t)(y * W + x) * 4 + c;
				double e = std::fabs((double)a[i] - b[i]);
				if (e > worst)
					at = i;
				worst = std::max(worst, e);
				sq += e * e;
				n++;
			}
		}
	bool ok = worst <= limit;
	printf("%-4s %-46s max %5.1f rms %5.2f\n", ok ? "ok" : "FAIL", tag, worst, std::sqrt(sq / n));
	if (!ok)
		printf("     worst at x %zu y %zu: BGR %d %d %d, want %d %d %d\n", at / 4 % W, at / 4 / W, a[at / 4 * 4], a[at / 4 * 4 + 1], a[at / 4 * 4 + 2], b[at / 4 * 4], b[at / 4 * 4 + 1], b[at / 4 * 4 + 2]);
	return ok;
}

// KWin of the backdrop's pixels in the unblurred output, 8-bit, saturation as given.
static std::vector<uint8_t> model(const std::vector<uint8_t> &plain, int scale, int strength, double saturation)
{
	std::vector<uint8_t> out(plain);
	std::vector<kawase::Image> blurred;
	for (int c = 0; c < 3; c++) {
		kawase::Image in(BW, BH);
		for (int y = 0; y < BH; y++)
			for (int x = 0; x < BW; x++)
				in.p[(size_t)y * BW + x] = plain[((H - 1 - (BY + y)) * W + BX + x) * 4 + c];
		blurred.push_back(kawase::kwin(in, scale, strength));
	}
	const kawase::ColorMatrix M = kawase::saturationMatrix(saturation);
	for (int y = 0; y < BH; y++)
		for (int x = 0; x < BW; x++) {
			size_t i = (size_t)y * BW + x, o = (size_t)((H - 1 - (BY + y)) * W + BX + x) * 4;
			for (int c = 0; c < 3; c++) {
				int k = 2 - c; // BGRA against the matrix's R, G, B rows
				double v = 255 * (M.m[k * 5] * blurred[2].p[i] / 255 + M.m[k * 5 + 1] * blurred[1].p[i] / 255 + M.m[k * 5 + 2] * blurred[0].p[i] / 255);
				out[o + c] = (uint8_t)std::lround(std::clamp(v, 0.0, 255.0));
			}
		}
	return out;
}

static void install(int mode, int strength, int saturation, int noise, FILE *out)
{
#ifdef MAK4_KAWASE_DYNAMIC
	(void)out;
	char command[128];
	snprintf(command, sizeof(command), "%s %d %d %d", mode == MAK4_KAWASE_ACTIVE ? "kawase-on" : "kawase-passive", strength, saturation, noise);
	runtimeCommand(command);
#else
	Mak4KawaseSettings settings{strength, saturation, noise};
	if (const char *error = mak4_kawase_install(patchCodePage, mode, &settings, out))
		throw std::runtime_error(error);
#endif
}

int main(int argc, char **argv)
{
	@autoreleasepool {
#ifdef MAK4_KAWASE_DYNAMIC
		if (argc != 2 || !realpath(argv[1], runtimePath))return 2;
		void *runtime = dlopen(runtimePath, RTLD_NOW | RTLD_LOCAL);
		request = runtime ? (int (*)(const char *, const char *, const char *))dlsym(runtime, "menubar_run") : nullptr;
		if (!request){fprintf(stderr,"%s\n",dlerror());return 2;}
		snprintf(reportPath,sizeof(reportPath),"/private/tmp/mak4-kawase-unload-%d",getpid());
#else
		(void)argc;(void)argv;
#endif
		device = MTLCreateSystemDefaultDevice();
		queue = [device newCommandQueue];
		auto img = pattern();
		bool ok = true;
		FILE *out = stdout;
		Scene plain2, plain1, scene2, scene1, content;
		plain2.backdrop = plain1.backdrop = false;
		plain1.scale = scene1.scale = 1;
		content.backdrop = false;
		content.contentBlur = true;
		auto stock = render(img, scene2), stockContent = render(img, content);
		Scene refused = scene2;
		refused.stretch = 1.125;
		refused.appleMatrix = true;
		auto stockRefused = render(img, refused);
		Scene refusedLeading = refused;
		refusedLeading.leadingMatrix = true;
		auto stockRefusedLeading = render(img, refusedLeading);
		auto under2 = render(img, plain2), under1 = render(img, plain1);
		install(MAK4_KAWASE_PASSIVE, 15, 150, 0, out);
		ok &= compare("passive backdrop vs stock", render(img, scene2), stock, 0);
		install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out);
		ok &= compare("active: content blur vs stock", render(img, content), stockContent, 0);
		ok &= compare("refused blur retains Apple colour chain", render(img, refused), stockRefused, 0);
		ok &= compare("refused blur retains a leading colour node", render(img, refusedLeading), stockRefusedLeading, 0);
		for (int scale : {1, 2})
			for (int s : {1, 5, 10, 15}) {
				install(MAK4_KAWASE_ACTIVE, s, 100, 0, out);
				char tag[64];
				snprintf(tag, sizeof tag, "%dx backdrop: strength %2d vs KWin", scale, s);
				ok &= compare(tag, render(img, scale == 1 ? scene1 : scene2), model(scale == 1 ? under1 : under2, scale, s, 1), 1);
			}
		install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out);
		Scene apple = scene2;
		apple.appleMatrix = true;
		ok &= compare("2x Apple matrix dropped, Saturation 150", render(img, apple), model(under2, 2, 15, 1.5), 1);
		Scene leading = apple;
		leading.leadingMatrix = true;
		ok &= compare("2x leading Apple matrix dropped, Saturation 150", render(img, leading), model(under2, 2, 15, 1.5), 1);
		// QuartzCore keeps a backdrop's capture and recaptures only the damaged part, as when a
		// window moves under a blur: a partial redraw must equal the full one, up to the blur
		// reaching past the damage QuartzCore dilates by Apple's radius (2 here).
		Scene partial = scene2;
		partial.partial = true;
		partial.radius = 2;
		Scene full = scene2;
		full.radius = 2;
		full.mover = true;
		ok &= compare("2x partial redraws vs full redraw", render(img, partial), render(img, full), 1);
		// A full-height bar moving under the backdrop, redrawn over only the damage QuartzCore
		// derives: KWin's blur reaches past Apple's radius-2 dilation, so that damage must grow
		// to KWin's expandSize, as KWin grows its repaints below a blur.
		Scene barPartial = partial, barFull = full;
		barPartial.bar = barFull.bar = true;
		barPartial.damaged = true;
		ok &= compare("2x moving bar, QuartzCore's damage vs full", render(img, barPartial), render(img, barFull), 1);
		// At strength 1 KWin's expandSize is 10 points: the grown damage must still cover the
		// blur's reach.
		install(MAK4_KAWASE_ACTIVE, 1, 150, 0, out);
		ok &= compare("2x moving bar at strength 1, damage vs full", render(img, barPartial), render(img, barFull), 1);
#ifndef MAK4_KAWASE_DYNAMIC
		{
			const int dirty[] = {190, BY, 36, BH};
			unsigned before = mak4_kawase_probe_partial();
			mak4_kawase_probe_dirty(dirty);
			auto changed = render(img, barPartial);
			mak4_kawase_probe_dirty(nullptr);
			ok &= compare("2x retained capture, dirty copy vs full", changed, render(img, barFull), 1);
			bool copied = mak4_kawase_probe_partial() > before;
			printf("%-4s dirty-copy path executed\n", copied ? "ok" : "FAIL");
			ok &= copied;
		}
#endif
		install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out);
#ifndef MAK4_KAWASE_DYNAMIC
		{
			const int dirty[] = {190, BY, 36, BH};
			mak4_kawase_probe_dirty(dirty);
			auto changed = render(img, barPartial);
			mak4_kawase_probe_dirty(nullptr);
			ok &= compare("2x retained capture at strength 15 vs full", changed, render(img, barFull), 1);
		}
#endif
		Scene low = scene2;
		low.captureScale = 0.25;
		ok &= compare("2x capture scale 0.25 -> device scale", render(img, low), model(under2, 2, 15, 1.5), 1);
		// A backdrop 8 px tall at 2x, as Mission Control's Spaces strip starts and ends its
		// animation: KWin's levels of 4 / 16 logical px round to none, kept at one texel instead,
		// so it is blurred as every other frame is, not left sharp.
		{
			Scene thin = scene2;
			thin.height = 8;
			auto blurred = render(img, thin);
			double worst = 0;
			for (int y = BY; y < BY + 8; y++)
				for (int x = BX; x < BX + BW; x++)
					for (int c = 0; c < 3; c++) {
						size_t i = (size_t)(y * W + x) * 4 + c;
						worst = std::max(worst, std::fabs((double)blurred[i] - under2[i]));
					}
			bool fine = worst > 16;
			printf("%-4s %-46s max %5.1f from unblurred\n", fine ? "ok" : "FAIL", "2x 8 px backdrop is blurred", worst);
			ok &= fine;
		}
		// Mission Control's Spaces strip grows and shrinks a few pixels a frame from one
		// edge. KWin's blur of the exact region changes smoothly with its height, so the
		// backdrop must equal KWin at every height it passes through, through one reused set
		// of level textures, or its brightness pulses as it animates.
		{
			const kawase::ColorMatrix M = kawase::saturationMatrix(1.5);
			double worst = 0;
			int at = 0;
			for (int h = 4; h <= 96; h += 4) {
				Scene grow = scene2;
				grow.height = h;
				auto o = render(img, grow);
				std::vector<kawase::Image> blurred;
				for (int c = 0; c < 3; c++) {
					kawase::Image in(BW, h);
					for (int y = 0; y < h; y++)
						for (int x = 0; x < BW; x++)
							in.p[(size_t)y * BW + x] = under2[((BY + y) * W + BX + x) * 4 + c];
					blurred.push_back(kawase::kwin(in, 2, 15));
				}
				for (int y = 0; y < h; y++)
					for (int x = 0; x < BW; x++)
						for (int c = 0; c < 3; c++) {
							int k = 2 - c;
							size_t i = (size_t)y * BW + x;
							double v = 255 * (M.m[k * 5] * blurred[2].p[i] / 255 + M.m[k * 5 + 1] * blurred[1].p[i] / 255 + M.m[k * 5 + 2] * blurred[0].p[i] / 255);
							double e = std::fabs(std::clamp(v, 0.0, 255.0) - o[((BY + y) * W + BX + x) * 4 + c]);
							if (e > worst)
								worst = e, at = h;
						}
			}
			// Unrounded: the 8-bit levels of this target each lose up to half a level.
			bool fine = worst < 2;
			printf("%-4s %-46s max %5.1f (at %d px)\n", fine ? "ok" : "FAIL", "2x growing backdrop vs KWin, 4-96 px", worst, at);
			ok &= fine;
		}
		// WindowServer composites in the display's space and KWin blurs in its output's encoding:
		// on a Display P3 half-float target, KWin of the target's own values, in levels of 255.
		{
			CGColorSpaceRef p3 = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
			Scene plainP3 = plain2, sceneP3 = scene2;
			plainP3.target = sceneP3.target = p3;
			render(img, plainP3);
			std::vector<float> under = targetValues;
			render(img, sceneP3);
			std::vector<kawase::Image> blurred;
			for (int c = 0; c < 3; c++) {
				kawase::Image in(BW, BH);
				for (int y = 0; y < BH; y++)
					for (int x = 0; x < BW; x++)
						in.p[(size_t)y * BW + x] = 255 * under[((H - 1 - (BY + y)) * W + BX + x) * 4 + c];
				blurred.push_back(kawase::kwin(in, 2, 15));
			}
			const kawase::ColorMatrix M = kawase::saturationMatrix(1.5);
			double worst = 0, sq = 0;
			for (int y = 0; y < BH; y++)
				for (int x = 0; x < BW; x++)
					for (int k = 0; k < 3; k++) {
						size_t i = (size_t)y * BW + x;
						double want = M.m[k * 5] * blurred[0].p[i] + M.m[k * 5 + 1] * blurred[1].p[i] + M.m[k * 5 + 2] * blurred[2].p[i];
						double e = std::fabs(255 * targetValues[((H - 1 - (BY + y)) * W + BX + x) * 4 + k] - want);
						worst = std::max(worst, e);
						sq += e * e;
					}
			bool fine = worst <= 1;
			printf("%-4s %-46s max %5.1f rms %5.2f\n", fine ? "ok" : "FAIL", "2x P3 backdrop: Saturation 150 vs KWin in P3", worst, std::sqrt(sq / (BW * BH * 3)));
			ok &= fine;
			CGColorSpaceRelease(p3);
		}
		// KWin's noise adds rand() % 5 levels (0-4) per pixel inside the backdrop, nothing outside.
		{
			install(MAK4_KAWASE_ACTIVE, 15, 150, 0, out);
			auto quiet = render(img, scene2);
			install(MAK4_KAWASE_ACTIVE, 15, 150, 5, out);
			auto noisy = render(img, scene2);
			double sum = 0;
			int lo = 255, hi = -255, outside = 0;
			size_t n = 0;
			for (int y = 0; y < H; y++)
				for (int x = 0; x < W; x++)
					for (int c = 0; c < 3; c++) {
						int d = noisy[(y * W + x) * 4 + c] - quiet[(y * W + x) * 4 + c];
						if (!inside(x, y)) {
							outside = std::max(outside, std::abs(d));
							continue;
						}
						sum += d;
						n++;
						lo = std::min(lo, d);
						hi = std::max(hi, d);
					}
			double mean = sum / n;
			bool fine = lo >= 0 && hi <= 4 && std::fabs(mean - 2) < 0.1 && outside == 0;
			printf("%-4s %-46s range %d..%d mean %.2f, outside %d\n", fine ? "ok" : "FAIL", "noise 5 minus noise 0", lo, hi, mean, outside);
			ok &= fine;
		}
#ifdef MAK4_KAWASE_DYNAMIC
		runtimeCommand("retire");
		double deadline = CACurrentMediaTime() + 4;
		while (runtimeMapped() && CACurrentMediaTime() < deadline)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
		bool unloaded = !runtimeMapped();
		printf("%-4s active renderer drains GPU work and unloads\n", unloaded ? "ok" : "FAIL");
		ok &= unloaded;
		unlink(reportPath);
#else
		mak4_kawase_report(out);
		if (const char *error = mak4_kawase_remove(patchCodePage, out))
			throw std::runtime_error(error);
#endif
		ok &= compare("removed backdrop vs stock", render(img, scene2), stock, 0);
		return ok ? 0 : 1;
	}
}
