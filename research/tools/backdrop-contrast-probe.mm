// Whether WindowServer's backdrop applies the panel's filter list (gaussianBlur, then
// KWin's backgroundcontrast colorMatrix) as KWin does. Coloured bands are read without
// the strip, blurred per channel with KWin's dual Kawase (backdrop-kwin-probe.mm's model),
// and the contrast matrix is applied on sRGB-encoded values as KWin's shader does
// (tex * colorMatrix, plugins/backgroundcontrast). The composite is compared with that,
// with the matrix in linear light, and with no matrix. Needs Screen Recording.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <cmath>
#include <cstdio>
#include <vector>
#include "kawase.hpp"

static const double blurSigma[16] = {0, 2.01, 2.61, 6.97, 8.23, 14.79, 18.09, 21.51, 24.64, 27.85, 43.65, 52.38, 61.63, 71.02, 80.08, 89.54};
static const int blurIterations[16] = {0, 1, 1, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4};
static const double stripW = 800, stripH = 48;

// Saturated and muted colours, 37 pt bands.
@interface ColourView : NSView
@end
@implementation ColourView
- (void)drawRect:(NSRect)rect
{
	for (int i = 0; i * 37 < NSWidth(self.bounds); i++) {
		[[NSColor colorWithSRGBRed:(i * 53 % 97) / 96.0 green:(i * 29 % 89) / 88.0 blue:(i * 71 % 83) / 82.0 alpha:1] setFill];
		NSRectFill(NSMakeRect(i * 37, 0, 37, NSHeight(self.bounds)));
	}
}
@end

static CALayer *findBackdrop(CALayer *layer)
{
	if ([NSStringFromClass(layer.class) isEqual:@"CABackdropLayer"])
		return layer;
	for (CALayer *child in layer.sublayers)
		if (CALayer *found = findBackdrop(child))
			return found;
	return nil;
}

static void pump(double seconds)
{
	NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];
	while ([until timeIntervalSinceNow] > 0)
		[NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:until];
}

static NSPanel *panel(NSRect frame, NSInteger level)
{
	NSPanel *p = [[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
	p.level = level;
	p.releasedWhenClosed = NO;
	p.hasShadow = NO;
	p.ignoresMouseEvents = YES;
	return p;
}

// R, G and B of a screen region, 0-255 sRGB, in device pixels.
static std::vector<kawase::Image> capture(CGRect region)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	CGImageRef image = CGWindowListCreateImage(region, kCGWindowListOptionOnScreenOnly, kCGNullWindowID, kCGWindowImageBestResolution);
#pragma clang diagnostic pop
	if (!image) {
		fprintf(stderr, "capture failed (Screen Recording permission?)\n");
		exit(1);
	}
	int w = (int)CGImageGetWidth(image), h = (int)CGImageGetHeight(image);
	std::vector<uint8_t> px((size_t)w * h * 4);
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef c = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedLast);
	CGContextDrawImage(c, CGRectMake(0, 0, w, h), image);
	CGContextRelease(c);
	CGColorSpaceRelease(cs);
	CGImageRelease(image);
	std::vector<kawase::Image> out(3, kawase::Image(w, h));
	for (size_t i = 0; i < (size_t)w * h; i++)
		for (int k = 0; k < 3; k++)
			out[k].p[i] = px[i * 4 + k];
	return out;
}

static kawase::Image pass(const kawase::Image &src, int w, int h, double offset, bool down)
{
	static const double taps[8][3] = {{-2, 0, 1}, {-1, 1, 2}, {0, 2, 1}, {1, 1, 2}, {2, 0, 1}, {1, -1, 2}, {0, -2, 1}, {-1, -1, 2}};
	kawase::Image out(w, h);
	double d = 0.5 * offset;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			double sx = (x + 0.5) * src.w / w, sy = (y + 0.5) * src.h / h, s = 0;
			if (down)
				s = (kawase::sample(src, sx, sy) * 4 + kawase::sample(src, sx - d, sy - d) + kawase::sample(src, sx + d, sy + d) +
				    kawase::sample(src, sx + d, sy - d) + kawase::sample(src, sx - d, sy + d)) / 8;
			else {
				for (auto &t : taps)
					s += kawase::sample(src, sx + t[0] * d, sy + t[1] * d) * t[2];
				s /= 12;
			}
			out.p[(size_t)y * w + x] = s;
		}
	return out;
}

static kawase::Image kwin(const kawase::Image &device, int scale, int strength)
{
	auto [iterations, offset] = kawase::strengths()[strength - 1];
	int lw = device.w / scale, lh = device.h / scale;
	kawase::Image logical(lw, lh);
	for (int y = 0; y < lh; y++)
		for (int x = 0; x < lw; x++) {
			double s = 0;
			for (int j = 0; j < scale; j++)
				for (int i = 0; i < scale; i++)
					s += device.at(x * scale + i, y * scale + j);
			logical.p[(size_t)y * lw + x] = s / (scale * scale);
		}
	std::vector<kawase::Image> levels{logical};
	for (int i = 1; i <= iterations; i++)
		levels.push_back(pass(levels.back(), (int)std::lround(lw / double(1 << i)), (int)std::lround(lh / double(1 << i)), offset, true));
	kawase::Image cur = levels[iterations];
	for (int i = iterations; i > 1; i--)
		cur = pass(cur, levels[i - 1].w, levels[i - 1].h, offset, false);
	return pass(cur, device.w, device.h, offset, false);
}

// panel-background.hpp contrastMatrix with Oxygen's plasmarc values, row-major 4x5.
struct ColorMatrix {float m[20];};
static ColorMatrix contrastMatrix(double contrast = 0.3, double intensity = 0.5, double saturation = 1.9)
{
	const double l[3] = {.2126, .7152, .0722}, t = (1 - contrast) / 2;
	ColorMatrix out{};
	for (int row = 0; row < 3; ++row) {
		for (int col = 0; col < 3; ++col)
			out.m[row * 5 + col] = float(intensity * contrast * ((1 - saturation) * l[col] + (row == col ? saturation : 0)));
		out.m[row * 5 + 3] = float(intensity * t);
	}
	out.m[18] = 1;
	return out;
}

static double toLinear(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
static double toSRGB(double v) { v = std::clamp(v, 0.0, 1.0); return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; }

int main()
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		NSScreen *screen = NSScreen.mainScreen;
		NSRect s = screen.frame;
		int scale = (int)screen.backingScaleFactor;
		NSRect backFrame = NSMakeRect(NSMidX(s) - 440, NSMidY(s) - 64, 880, 128);
		NSRect stripFrame = NSMakeRect(NSMidX(backFrame) - stripW / 2, NSMidY(backFrame) - stripH / 2, stripW, stripH);
		NSPanel *back = panel(backFrame, NSStatusWindowLevel + 10);
		back.contentView = [[ColourView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(backFrame), NSHeight(backFrame))];
		NSPanel *top = panel(NSInsetRect(stripFrame, -30, -30), NSStatusWindowLevel + 11);
		top.opaque = NO;
		top.backgroundColor = NSColor.clearColor;
		top.contentView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, stripW + 60, stripH + 60)];
		NSVisualEffectView *effect = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(30, 30, stripW, stripH)];
		effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		effect.state = NSVisualEffectStateActive;
		[top.contentView addSubview:effect];
		[back orderFrontRegardless];
		pump(1.0);
		CGRect region = CGRectMake(NSMinX(stripFrame), NSMaxY(s) - NSMaxY(stripFrame), stripW, stripH);
		std::vector<kawase::Image> background = capture(region);
		[top orderFrontRegardless];
		pump(0.5);
		CALayer *backdrop = findBackdrop(effect.layer);
		Class filterClass = NSClassFromString(@"CAFilter");
		SEL wrap = sel_registerName("valueWithCAColorMatrix:");
		if (!backdrop || !filterClass || ![NSValue respondsToSelector:wrap]) {
			fprintf(stderr, "no CABackdropLayer, CAFilter or CAColorMatrix\n");
			return 1;
		}
		auto filter = [&](NSString *type) { return ((id(*)(Class, SEL, NSString *))objc_msgSend)(filterClass, sel_registerName("filterWithType:"), type); };
		const ColorMatrix M = contrastMatrix();
		printf("max / rms difference, levels of 255, R G B, %g x %g pt strip at %dx\n", stripW, stripH, scale);
		for (int strength : {5, 15}) {
			id blur = filter(@"gaussianBlur"), matrix = filter(@"colorMatrix");
			[blur setValue:@(blurSigma[strength]) forKey:@"inputRadius"];
			[blur setValue:@YES forKey:@"inputNormalizeEdges"];
			[matrix setValue:((NSValue *(*)(Class, SEL, ColorMatrix))objc_msgSend)(NSValue.class, wrap, M) forKey:@"inputColorMatrix"];
			int iterations = blurIterations[strength];
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			backdrop.filters = @[blur, matrix];
			[backdrop setValue:@0 forKey:@"marginWidth"];
			[backdrop setValue:@(std::max(0.25, 1.0 / (1 << iterations))) forKey:@"scale"];
			for (CALayer *sibling in backdrop.superlayer.sublayers)
				if (sibling != backdrop)
					sibling.hidden = YES;
			[CATransaction commit];
			pump(1.0);
			std::vector<kawase::Image> got = capture(region), blurred;
			for (int k = 0; k < 3; k++)
				blurred.push_back(kwin(background[k], scale, strength));
			const char *names[3] = {"KWin (matrix on sRGB)", "matrix in linear light", "no matrix"};
			for (int model = 0; model < 3; model++) {
				double worst[3] = {}, squares[3] = {};
				size_t n = got[0].p.size();
				for (size_t i = 0; i < n; i++) {
					double in[3], lin[3];
					for (int k = 0; k < 3; k++) {
						in[k] = blurred[k].p[i] / 255;
						lin[k] = toLinear(in[k]);
					}
					for (int k = 0; k < 3; k++) {
						double v;
						if (model == 0)
							v = M.m[k * 5] * in[0] + M.m[k * 5 + 1] * in[1] + M.m[k * 5 + 2] * in[2] + M.m[k * 5 + 3];
						else if (model == 1)
							v = toSRGB(M.m[k * 5] * lin[0] + M.m[k * 5 + 1] * lin[1] + M.m[k * 5 + 2] * lin[2] + M.m[k * 5 + 3]);
						else
							v = in[k];
						double d = std::fabs(got[k].p[i] - 255 * std::clamp(v, 0.0, 1.0));
						worst[k] = std::max(worst[k], d);
						squares[k] += d * d;
					}
				}
				printf("strength %2d %-24s", strength, names[model]);
				for (int k = 0; k < 3; k++)
					printf("  %5.1f/%5.1f", worst[k], std::sqrt(squares[k] / n));
				printf("\n");
			}
		}
		[top close];
		[back close];
	}
	return 0;
}
