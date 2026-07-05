// The WindowServer Kawase hook (src/menubar/server-kawase.mm) in this process: a CARenderer
// draws bands through gaussianBlur filters while the hook is off, passive and active, and the
// result is compared with QuartzCore's own output and with KWin's blur.cpp on the same
// pixels (kawase.hpp), at 1x and 2x. Only a filter named mak4-kawase-<strength> may change.
// No window, no WindowServer.
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <sstream>
#include "kawase.hpp"
#include "../../src/menubar/server-kawase.hpp"
#include "../../src/menubar/server-outputs.hpp"

static const int W = 512, H = 192;
static const double sigma15 = 89.54;
static id<MTLDevice> device;
static id<MTLCommandQueue> queue;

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

// The pattern as layer contents at the given scale, one filter, frames rendered.
// With a target space, the output is converted back to sRGB as a screen capture is, and
// saturated appends the panel's colorMatrix (KWin's blur Saturation 150).
static std::vector<uint8_t> render(const std::vector<uint8_t> &img, int scale, NSString *name, double radius, int frames, CGColorSpaceRef target = nullptr, bool saturated = false)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:target ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
	d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
	d.storageMode = MTLStorageModeShared;
	id<MTLTexture> t = [device newTextureWithDescriptor:d];
	NSMutableDictionary *options = [NSMutableDictionary dictionaryWithObject:queue forKey:kCARendererMetalCommandQueue];
	if (target)
		options[kCARendererColorSpace] = (__bridge id)target;
	CARenderer *r = [CARenderer rendererWithMTLTexture:t options:options];
	CALayer *root = [CALayer layer], *box = [CALayer layer], *l = [CALayer layer];
	root.frame = CGRectMake(0, 0, W, H);
	box.bounds = l.frame = CGRectMake(0, 0, W / scale, H / scale);
	box.anchorPoint = CGPointZero;
	box.transform = CATransform3DMakeScale(scale, scale, 1);
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef bc = CGBitmapContextCreate((void *)img.data(), W, H, 8, W * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CGImageRef ci = CGBitmapContextCreateImage(bc);
	l.contents = (__bridge id)ci;
	l.contentsScale = scale;
	if (radius > 0) {
		id blur = ((id(*)(Class, SEL, NSString *))objc_msgSend)(NSClassFromString(@"CAFilter"), sel_registerName("filterWithType:"), @"gaussianBlur");
		if (name)
			[blur setValue:name forKey:@"name"];
		[blur setValue:@(radius) forKey:@"inputRadius"];
		[blur setValue:@YES forKey:@"inputNormalizeEdges"];
		NSMutableArray *filters = [NSMutableArray arrayWithObject:blur];
		if (saturated) {
			id matrix = ((id(*)(Class, SEL, NSString *))objc_msgSend)(NSClassFromString(@"CAFilter"), sel_registerName("filterWithType:"), @"colorMatrix");
			[matrix setValue:((NSValue * (*)(Class, SEL, kawase::ColorMatrix)) objc_msgSend)(NSValue.class, sel_registerName("valueWithCAColorMatrix:"), kawase::saturationMatrix()) forKey:@"inputColorMatrix"];
			[filters addObject:matrix];
		}
		l.filters = filters;
	}
	[box addSublayer:l];
	[root addSublayer:box];
	r.layer = root;
	r.bounds = root.frame;
	[CATransaction flush];
	for (int f = 0; f < frames; f++) {
		[r beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL];
		[r addUpdateRect:r.bounds];
		[r render];
		[r endFrame];
	}
	id<MTLCommandBuffer> cb = [queue commandBuffer];
	[cb commit];
	[cb waitUntilCompleted];
	std::vector<uint8_t> out(W * H * 4);
	// A half-float target keeps quantization to the final 8-bit sRGB conversion.
	std::vector<uint16_t> wide(target ? W * H * 4 : 0);
	if (target)
		[t getBytes:wide.data() bytesPerRow:W * 8 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
	else
		[t getBytes:out.data() bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
	if (target) {
		CGContextRef tc = CGBitmapContextCreate(wide.data(), W, H, 16, W * 8, target, kCGImageAlphaPremultipliedLast | kCGBitmapFloatComponents | kCGBitmapByteOrder16Little);
		CGImageRef ti = CGBitmapContextCreateImage(tc);
		CGContextRef sc = CGBitmapContextCreate(out.data(), W, H, 8, W * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
		CGContextDrawImage(sc, CGRectMake(0, 0, W, H), ti);
		CGContextRelease(sc);
		CGImageRelease(ti);
		CGContextRelease(tc);
	}
	CGImageRelease(ci);
	CGContextRelease(bc);
	CGColorSpaceRelease(cs);
	return out;
}

static double worstOf(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
	double worst = 0;
	for (size_t i = 0; i < a.size(); i++)
		if (i % 4 != 3)
			worst = std::max(worst, std::fabs((double)a[i] - b[i]));
	return worst;
}

static bool compare(const char *tag, const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, double limit)
{
	double worst = 0, sq = 0;
	size_t at = 0;
	for (size_t i = 0; i < a.size(); i++) {
		if (i % 4 == 3)
			continue;
		double e = std::fabs((double)a[i] - b[i]);
		if (e > worst)
			at = i;
		worst = std::max(worst, e);
		sq += e * e;
	}
	bool ok = worst <= limit;
	printf("%-4s %-40s max %5.1f rms %5.2f\n", ok ? "ok" : "FAIL", tag, worst, std::sqrt(sq / (a.size() * 3 / 4)));
	if (!ok)
		printf("     worst at x %zu y %zu: BGR %d %d %d, want %d %d %d\n", at / 4 % W, at / 4 / W, a[at / 4 * 4], a[at / 4 * 4 + 1], a[at / 4 * 4 + 2], b[at / 4 * 4], b[at / 4 * 4 + 1], b[at / 4 * 4 + 2]);
	return ok;
}

// KWin of the rendered (vertically flipped) pattern, 8-bit, optionally with the blur's saturation.
static std::vector<uint8_t> model(const std::vector<uint8_t> &img, int scale, int strength, bool saturated = false)
{
	std::vector<uint8_t> out(img);
	std::vector<kawase::Image> blurred;
	for (int c = 0; c < 3; c++) {
		kawase::Image in(W, H);
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++)
				in.p[(size_t)y * W + x] = img[((H - 1 - y) * W + x) * 4 + c];
		blurred.push_back(kawase::kwin(in, scale, strength));
	}
	const kawase::ColorMatrix M = kawase::saturationMatrix();
	for (int i = 0; i < W * H; i++)
		for (int c = 0; c < 3; c++) {
			double v = blurred[c].p[i];
			if (saturated)
				{
				int k = 2 - c; // BGRA against the matrix's R, G, B rows
				v = 255 * (M.m[k * 5] * blurred[2].p[i] / 255 + M.m[k * 5 + 1] * blurred[1].p[i] / 255 + M.m[k * 5 + 2] * blurred[0].p[i] / 255 + M.m[k * 5 + 3]);
			}
			out[i * 4 + c] = (uint8_t)std::lround(std::clamp(v, 0.0, 255.0));
		}
	return out;
}

static NSString *mark(int strength, int noise = 0) { return [NSString stringWithFormat:@"mak4-kawase-%d-%d", strength, noise]; }

int main()
{
	@autoreleasepool {
		device = MTLCreateSystemDefaultDevice();
		queue = [device newCommandQueue];
		int frames = getenv("FRAMES") ? atoi(getenv("FRAMES")) : 30;
		auto img = pattern();
		bool ok = true;
		std::ostringstream out;
		for (int scale : {1, 2}) {
			auto stock = render(img, scale, nil, sigma15, 1), named = render(img, scale, mark(15), sigma15, 1);
			ok &= compare(scale == 1 ? "1x: named filter, hook off vs stock" : "2x: named filter, hook off vs stock", named, stock, 0);
		}
		serverKawase::install(serverOutputs::patch, serverKawase::Passive, out);
		ok &= compare("passive, named vs stock", render(img, 2, mark(15), sigma15, 1), render(img, 2, nil, sigma15, 1), 0);
		serverKawase::install(serverOutputs::patch, serverKawase::Active, out);
		auto stock = render(img, 2, nil, sigma15, 1);
		serverKawase::remove(serverOutputs::patch, out);
		ok &= compare("active, unnamed vs stock", stock, render(img, 2, nil, sigma15, 1), 0);
		serverKawase::install(serverOutputs::patch, serverKawase::Active, out);
		for (int scale : {1, 2})
			for (int s : {1, 5, 10, 15}) {
				char tag[64];
				snprintf(tag, sizeof tag, "%dx: strength %2d vs KWin", scale, s);
				ok &= compare(tag, render(img, scale, mark(s), sigma15, frames), model(img, scale, s), 2);
			}
		// WindowServer composites in the display's space; Display P3 has sRGB's transfer function.
		// Converting the source to P3 and back already differs by a few levels on saturated colours;
		// that round trip, unfiltered, is the limit for these rows.
		CGColorSpaceRef p3 = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
		auto flipped = img;
		for (int y = 0; y < H; y++)
			memcpy(&flipped[y * W * 4], &img[(H - 1 - y) * W * 4], W * 4);
		auto trip = render(img, 2, nil, 0, 1, p3);
		double limit = std::max(2.0, worstOf(trip, flipped));
		compare("2x P3: no filter vs source (round trip)", trip, flipped, limit);
		for (int s : {1, 15}) {
			char tag[64];
			snprintf(tag, sizeof tag, "2x P3: strength %2d vs KWin", s);
			ok &= compare(tag, render(img, 2, mark(s), sigma15, frames, p3), model(img, 2, s), limit);
			snprintf(tag, sizeof tag, "2x P3: strength %2d + saturation vs KWin", s);
			ok &= compare(tag, render(img, 2, mark(s), sigma15, frames, p3, true), model(img, 2, s, true), limit);
		}
		CGColorSpaceRelease(p3);
		// KWin's noise adds rand() % 5 levels (0-4) per pixel: the difference from the noiseless
		// render stays within that range, its mean (N - 1) / 2.
		{
			auto quiet = render(img, 1, mark(15), sigma15, 1), noisy = render(img, 1, mark(15, 5), sigma15, 1);
			double sum = 0;
			int lo = 255, hi = -255;
			for (size_t i = 0; i < quiet.size(); i++)
				if (i % 4 != 3) {
					int d = noisy[i] - quiet[i];
					sum += d;
					lo = std::min(lo, d);
					hi = std::max(hi, d);
				}
			double mean = sum / (quiet.size() * 3 / 4);
			bool fine = lo >= 0 && hi <= 4 && std::fabs(mean - 2) < 0.1;
			printf("%-4s %-40s range %d..%d mean %.2f\n", fine ? "ok" : "FAIL", "1x: noise 5 minus noise 0", lo, hi, mean);
			ok &= fine;
		}
		serverKawase::report(out);
		serverKawase::remove(serverOutputs::patch, out);
		ok &= compare("removed, named vs stock", render(img, 2, mark(15), sigma15, 1), render(img, 2, nil, sigma15, 1), 0);
		fputs(out.str().c_str(), stdout);
		return ok ? 0 : 1;
	}
}
