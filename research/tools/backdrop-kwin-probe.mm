// How closely WindowServer's backdrop, in each edge mode, reproduces KWin's blur of the
// same background. KWin (plugins/blur/blur.cpp) blurs only the blur shape's bounding
// rect: the screen under it is copied at logical size, then downsampled and upsampled
// with GL_CLAMP_TO_EDGE textures, the last pass at device size. A structured background
// window is read without the strip, run through that model, and compared with the
// composited backdrop. The strip sits inside a larger window, as the panel inside its
// shadow envelope. Shows two windows briefly; needs Screen Recording.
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

// Greys that change across and along the strip, and a bright band above it.
@interface PatternView : NSView
@end
@implementation PatternView
- (void)drawRect:(NSRect)rect
{
	NSRect b = self.bounds;
	double midY = NSMidY(b);
	for (int i = 0; i * 37 < NSWidth(b); i++) {
		[[NSColor colorWithWhite:(i * 53 % 97) / 96.0 alpha:1] setFill];
		NSRectFill(NSMakeRect(i * 37, 0, 37, midY + 6));
		[[NSColor colorWithWhite:(i * 29 % 89) / 88.0 alpha:1] setFill];
		NSRectFill(NSMakeRect(i * 37, midY + 6, 37, NSHeight(b)));
	}
	[NSColor.whiteColor setFill];
	NSRectFill(NSMakeRect(0, midY + stripH / 2 + 4, NSWidth(b), 30));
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

// The green channel of a screen region, 0-255, in device pixels.
static kawase::Image capture(CGRect region)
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
	kawase::Image out(w, h);
	for (size_t i = 0; i < out.p.size(); i++)
		out.p[i] = px[i * 4 + 1];
	return out;
}

// One KWin pass into a w x h target; uv spans the source, halfpixel is the source's.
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

// blur.cpp on a device-pixel background at the given scale.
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
		back.contentView = [[PatternView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(backFrame), NSHeight(backFrame))];
		NSPanel *top = panel(NSInsetRect(stripFrame, -30, -30), NSStatusWindowLevel + 11);
		top.opaque = NO;
		top.backgroundColor = NSColor.clearColor;
		NSVisualEffectView *effect = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(30, 30, stripW, stripH)];
		top.contentView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, stripW + 60, stripH + 60)];
		effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		effect.state = NSVisualEffectStateActive;
		[top.contentView addSubview:effect];
		[back orderFrontRegardless];
		pump(0.3);
		// Screen coordinates for the capture have a top-left origin.
		CGRect region = CGRectMake(NSMinX(stripFrame), NSMaxY(s) - NSMaxY(stripFrame), stripW, stripH);
		kawase::Image background = capture(region);
		[top orderFrontRegardless];
		pump(0.3);
		CALayer *backdrop = findBackdrop(effect.layer);
		Class filterClass = NSClassFromString(@"CAFilter");
		if (!backdrop || !filterClass) {
			fprintf(stderr, "no CABackdropLayer or CAFilter\n");
			return 1;
		}
		printf("max / rms difference from KWin, levels of 255, %g x %g pt strip at %dx\n", stripW, stripH, scale);
		printf("%-32s %13s %13s %13s\n", "edge mode", "strength 5", "strength 10", "strength 15");
		for (NSString *key in @[@"", @"inputNormalizeEdges", @"inputNormalizeEdgesTransparent", @"inputHardEdges"]) {
			printf("%-32s", key.length ? key.UTF8String : "(none)");
			for (int strength : {5, 10, 15}) {
				id blur = ((id(*)(Class, SEL, NSString *))objc_msgSend)(filterClass, sel_registerName("filterWithType:"), @"gaussianBlur");
				[blur setValue:@(blurSigma[strength]) forKey:@"inputRadius"];
				if (key.length)
					[blur setValue:@YES forKey:key];
				int iterations = blurIterations[strength];
				[CATransaction begin];
				[CATransaction setDisableActions:YES];
				backdrop.filters = @[blur];
				[backdrop setValue:@0 forKey:@"marginWidth"];
				[backdrop setValue:@(std::max(0.25, 1.0 / (1 << iterations))) forKey:@"scale"];
				for (CALayer *sibling in backdrop.superlayer.sublayers)
					if (sibling != backdrop)
						sibling.hidden = YES;
				[CATransaction commit];
				pump(1.0);
				kawase::Image got = capture(region), want = kwin(background, scale, strength);
				double worst = 0, squares = 0;
				for (size_t i = 0; i < got.p.size(); i++) {
					double d = std::fabs(got.p[i] - want.p[i]);
					worst = std::max(worst, d);
					squares += d * d;
				}
				printf(" %6.1f/%5.1f", worst, std::sqrt(squares / got.p.size()));
			}
			printf("\n");
		}
		[top close];
		[back close];
	}
	return 0;
}
