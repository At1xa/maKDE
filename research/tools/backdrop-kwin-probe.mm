// How closely WindowServer's backdrop reproduces KWin 6.8's blur of the same background.
// KWin (plugins/blur/blur.cpp) blurs only the blur shape's bounding rect: the screen under
// it is copied at logical size, then downsampled and upsampled with GL_CLAMP_TO_EDGE
// textures; the last pass, at device size, multiplies the sRGB-encoded result by the
// saturation matrix (Saturation 150). A coloured, structured background window is read
// without the strip; the model (kawase.hpp) runs on its sRGB encoding, and the result,
// converted to the display's space, is compared with the screen's display-space pixels
// in R, G and B (the screen quantizes in display space, not in sRGB). Rows: QuartzCore's Gaussian in each edge mode, then the panel's own
// configuration (panel-background.hpp: filter named mak4-kawase-<strength>-<noise>, capture
// at device scale, saturation matrix), which WindowServer's Kawase hook (mak4 menubar
// kawase-on) blurs with KWin's passes, and the same without the saturation. KWin's noise is
// random, so these rows ask for NoiseStrength 0. Only the panel row decides the exit status. The strip sits inside a larger
// window, as the panel inside its shadow envelope. Shows two windows briefly; needs
// Screen Recording.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <cmath>
#include <cstdio>
#include <vector>
#include "kawase.hpp"

static const double blurSigma[16] = {0, 2.01, 2.61, 6.97, 8.23, 14.79, 18.09, 21.51, 24.64, 27.85, 43.65, 52.38, 61.63, 71.02, 80.08, 89.54};
static const double stripW = 800, stripH = 48;

// Colours that change across and along the strip, and a bright band above it.
@interface PatternView : NSView
@end
@implementation PatternView
- (void)drawRect:(NSRect)rect
{
	NSRect b = self.bounds;
	double midY = NSMidY(b);
	for (int i = 0; i * 37 < NSWidth(b); i++) {
		[[NSColor colorWithSRGBRed:(i * 53 % 97) / 96.0 green:(i * 29 % 89) / 88.0 blue:(i * 71 % 83) / 82.0 alpha:1] setFill];
		NSRectFill(NSMakeRect(i * 37, 0, 37, midY + 6));
		[[NSColor colorWithSRGBRed:(i * 29 % 89) / 88.0 green:(i * 71 % 83) / 82.0 blue:(i * 53 % 97) / 96.0 alpha:1] setFill];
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

// A screen region in device pixels: the display-space values on screen, 0-255, and the
// same pixels as sRGB at float precision (CoreGraphics' matching), the encoding KWin blends in.
struct Shot {
	std::vector<kawase::Image> display, srgb;
	CGColorSpaceRef space = nullptr;
};
static std::vector<kawase::Image> draw(CGImageRef image, CGColorSpaceRef space)
{
	int w = (int)CGImageGetWidth(image), h = (int)CGImageGetHeight(image);
	std::vector<float> px((size_t)w * h * 4);
	CGContextRef c = CGBitmapContextCreate(px.data(), w, h, 32, w * 16, space, kCGImageAlphaPremultipliedLast | kCGBitmapFloatComponents | kCGBitmapByteOrder32Little);
	CGContextDrawImage(c, CGRectMake(0, 0, w, h), image);
	CGContextRelease(c);
	std::vector<kawase::Image> out(3, kawase::Image(w, h));
	for (size_t i = 0; i < (size_t)w * h; i++)
		for (int k = 0; k < 3; k++)
			out[k].p[i] = 255 * px[i * 4 + k];
	return out;
}
static Shot capture(CGRect region)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	CGImageRef image = CGWindowListCreateImage(region, kCGWindowListOptionOnScreenOnly, kCGNullWindowID, kCGWindowImageBestResolution);
#pragma clang diagnostic pop
	if (!image) {
		fprintf(stderr, "capture failed (Screen Recording permission?)\n");
		exit(1);
	}
	Shot shot;
	shot.space = CGColorSpaceRetain(CGImageGetColorSpace(image));
	shot.display = draw(image, shot.space);
	CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
	shot.srgb = draw(image, srgb);
	CGColorSpaceRelease(srgb);
	CGImageRelease(image);
	return shot;
}
// sRGB values, 0-255, in the display's space at float precision.
static std::vector<kawase::Image> toDisplay(const std::vector<kawase::Image> &rgb, CGColorSpaceRef space)
{
	int w = rgb[0].w, h = rgb[0].h;
	std::vector<float> px((size_t)w * h * 4);
	for (size_t i = 0; i < (size_t)w * h; i++) {
		for (int k = 0; k < 3; k++)
			px[i * 4 + k] = float(rgb[k].p[i] / 255);
		px[i * 4 + 3] = 1;
	}
	CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
	CGContextRef c = CGBitmapContextCreate(px.data(), w, h, 32, w * 16, srgb, kCGImageAlphaPremultipliedLast | kCGBitmapFloatComponents | kCGBitmapByteOrder32Little);
	CGImageRef image = CGBitmapContextCreateImage(c);
	auto out = draw(image, space);
	CGImageRelease(image);
	CGContextRelease(c);
	CGColorSpaceRelease(srgb);
	return out;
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
		// An sRGB backing store: AppKit's default, the screen's space at 8 bits, would quantize the
		// bands in display space before WindowServer sees them.
		back.colorSpace = NSColorSpace.sRGBColorSpace;
		NSPanel *top = panel(NSInsetRect(stripFrame, -30, -30), NSStatusWindowLevel + 11);
		top.opaque = NO;
		top.backgroundColor = NSColor.clearColor;
		NSVisualEffectView *effect = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(30, 30, stripW, stripH)];
		top.contentView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, stripW + 60, stripH + 60)];
		effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		effect.state = NSVisualEffectStateActive;
		[top.contentView addSubview:effect];
		[back orderFrontRegardless];
		pump(0.5);
		// Screen coordinates for the capture have a top-left origin.
		CGRect region = CGRectMake(NSMinX(stripFrame), NSMaxY(s) - NSMaxY(stripFrame), stripW, stripH);
		Shot background = capture(region);
		[top orderFrontRegardless];
		pump(0.3);
		CALayer *backdrop = findBackdrop(effect.layer);
		Class filterClass = NSClassFromString(@"CAFilter");
		SEL wrap = sel_registerName("valueWithCAColorMatrix:");
		if (!backdrop || !filterClass || ![NSValue respondsToSelector:wrap]) {
			fprintf(stderr, "no CABackdropLayer, CAFilter or CAColorMatrix\n");
			return 1;
		}
		auto filter = [&](NSString *type) { return ((id(*)(Class, SEL, NSString *))objc_msgSend)(filterClass, sel_registerName("filterWithType:"), type); };
		const kawase::ColorMatrix M = kawase::saturationMatrix();
		const int strengths[] = {1, 5, 10, 15};
		struct Row {
			const char *label;
			NSString *edge;
			bool panel, saturated;
		} rows[] = {
		    {"gaussian, no edge key", @"", false, false},
		    {"gaussian, inputNormalizeEdges", @"inputNormalizeEdges", false, false},
		    {"gaussian, ...EdgesTransparent", @"inputNormalizeEdgesTransparent", false, false},
		    {"gaussian, inputHardEdges", @"inputHardEdges", false, false},
		    {"panel blur only", @"inputNormalizeEdges", true, false},
		    {"panel (blur + saturation)", @"inputNormalizeEdges", true, true},
		};
		bool accepted = true;
		printf("max / rms difference from KWin over R, G, B, levels of 255, %g x %g pt strip at %dx\n", stripW, stripH, scale);
		printf("%-30s", "configuration");
		for (int strength : strengths)
			printf("  strength %2d", strength);
		printf("\n");
		for (const Row &row : rows) {
			printf("%-30s", row.label);
			for (int strength : strengths) {
				id blur = filter(@"gaussianBlur");
				if (row.panel)
					[blur setValue:[NSString stringWithFormat:@"mak4-kawase-%d-0", strength] forKey:@"name"];
				[blur setValue:@(blurSigma[strength]) forKey:@"inputRadius"];
				if (row.edge.length)
					[blur setValue:@YES forKey:row.edge];
				NSMutableArray *filters = [NSMutableArray arrayWithObject:blur];
				if (row.saturated) {
					id matrix = filter(@"colorMatrix");
					[matrix setValue:((NSValue * (*)(Class, SEL, kawase::ColorMatrix)) objc_msgSend)(NSValue.class, wrap, M) forKey:@"inputColorMatrix"];
					[filters addObject:matrix];
				}
				[CATransaction begin];
				[CATransaction setDisableActions:YES];
				backdrop.filters = filters;
				[backdrop setValue:@0 forKey:@"marginWidth"];
				[backdrop setValue:@1 forKey:@"scale"];
				for (CALayer *sibling in backdrop.superlayer.sublayers)
					if (sibling != backdrop)
						sibling.hidden = YES;
				[CATransaction commit];
				pump(1.0);
				std::vector<kawase::Image> got = capture(region).display, blurred, want;
				for (int k = 0; k < 3; k++)
					blurred.push_back(kawase::kwin(background.srgb[k], scale, strength));
				want = blurred;
				size_t n = got[0].p.size();
				for (size_t i = 0; i < n; i++)
					for (int k = 0; k < 3; k++) {
						double v = blurred[k].p[i] / 255;
						if (row.saturated)
							v = M.m[k * 5] * blurred[0].p[i] / 255 + M.m[k * 5 + 1] * blurred[1].p[i] / 255 + M.m[k * 5 + 2] * blurred[2].p[i] / 255 + M.m[k * 5 + 3];
						want[k].p[i] = 255 * std::clamp(v, 0.0, 1.0);
					}
				want = toDisplay(want, background.space);
				double worst = 0, squares = 0;
				for (size_t i = 0; i < n; i++)
					for (int k = 0; k < 3; k++) {
						double d = std::fabs(got[k].p[i] - want[k].p[i]);
						worst = std::max(worst, d);
						squares += d * d;
					}
				double rms = std::sqrt(squares / (3 * n));
				if (row.panel && row.saturated)
					accepted &= worst <= 3 && rms <= 1;
				printf("  %5.1f/%5.2f", worst, rms);
			}
			printf("\n");
		}
		printf("the panel %s KWin (max <= 3, rms <= 1 at every strength)\n", accepted ? "matches" : "does not match");
		[top close];
		[back close];
		return accepted ? 0 : 1;
	}
}
