// How closely WindowServer's backdrops reproduce KWin 6.8's blur of the same background,
// with WindowServer's Kawase hook on (research/tools/windowserver kawase-on STRENGTH SATURATION 0; KWin's
// noise is random, so NoiseStrength is 0 here). KWin (plugins/blur/blur.cpp) blurs only the
// blur shape's bounding rect: the screen under it is copied at logical size, downsampled
// and upsampled with GL_CLAMP_TO_EDGE textures, and the last pass, at device size,
// multiplies the sRGB-encoded result by the saturation matrix. A coloured, structured
// background window is read without the strip; the model (kawase.hpp) runs on its sRGB
// encoding, and the result, converted to the display's space, is compared with the screen's
// display-space pixels in R, G and B (the screen quantizes in display space, not in sRGB).
// Two backdrops: a plain gaussianBlur, and AppKit's own Menu material with Apple's filters
// and capture scale (its tint sublayers hidden), which the hook makes KWin's as well.
// The strip sits inside a larger window, as the panel inside its shadow envelope. Shows two
// windows briefly; needs Screen Recording. Usage: backdrop-kwin-probe STRENGTH SATURATION
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <cmath>
#include <cstdio>
#include <vector>
#include "kawase.hpp"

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

int main(int argc, char **argv)
{
	@autoreleasepool {
		if (argc != 3) {
			fprintf(stderr, "usage: backdrop-kwin-probe STRENGTH SATURATION\n");
			return 2;
		}
		int strength = atoi(argv[1]);
		double saturation = atoi(argv[2]) / 100.0;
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
		[back orderFrontRegardless];
		pump(0.5);
		// Screen coordinates for the capture have a top-left origin.
		CGRect region = CGRectMake(NSMinX(stripFrame), NSMaxY(s) - NSMaxY(stripFrame), stripW, stripH);
		Shot background = capture(region);
		std::vector<kawase::Image> blurred, want;
		for (int k = 0; k < 3; k++)
			blurred.push_back(kawase::kwin(background.srgb[k], scale, strength));
		const kawase::ColorMatrix M = kawase::saturationMatrix(saturation);
		want = blurred;
		size_t n = want[0].p.size();
		for (size_t i = 0; i < n; i++)
			for (int k = 0; k < 3; k++)
				want[k].p[i] = 255 * std::clamp(M.m[k * 5] * blurred[0].p[i] / 255 + M.m[k * 5 + 1] * blurred[1].p[i] / 255 + M.m[k * 5 + 2] * blurred[2].p[i] / 255, 0.0, 1.0);
		want = toDisplay(want, background.space);
		bool accepted = true;
		printf("strength %2d, saturation %.2f:", strength, saturation);
		for (int material = 0; material < 2; material++) {
			NSPanel *top = panel(NSInsetRect(stripFrame, -30, -30), NSStatusWindowLevel + 11);
			top.opaque = NO;
			top.backgroundColor = NSColor.clearColor;
			NSVisualEffectView *effect = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(30, 30, stripW, stripH)];
			top.contentView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, stripW + 60, stripH + 60)];
			effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
			effect.state = NSVisualEffectStateActive;
			effect.material = NSVisualEffectMaterialMenu;
			[top.contentView addSubview:effect];
			[top orderFrontRegardless];
			pump(0.3);
			CALayer *backdrop = findBackdrop(effect.layer);
			if (!backdrop) {
				fprintf(stderr, "no CABackdropLayer\n");
				return 1;
			}
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			if (!material) {
				id blur = ((id(*)(Class, SEL, NSString *))objc_msgSend)(NSClassFromString(@"CAFilter"), sel_registerName("filterWithType:"), @"gaussianBlur");
				[blur setValue:@30 forKey:@"inputRadius"];
				backdrop.filters = @[blur];
				[backdrop setValue:@0 forKey:@"marginWidth"];
			}
			for (CALayer *sibling in backdrop.superlayer.sublayers)
				if (sibling != backdrop)
					sibling.hidden = YES;
			[CATransaction commit];
			pump(1.0);
			std::vector<kawase::Image> got = capture(region).display;
			double worst = 0, squares = 0;
			for (size_t i = 0; i < n; i++)
				for (int k = 0; k < 3; k++) {
					double d = std::fabs(got[k].p[i] - want[k].p[i]);
					worst = std::max(worst, d);
					squares += d * d;
				}
			double rms = std::sqrt(squares / (3 * n));
			accepted &= worst <= 3 && rms <= 1;
			printf("  %s %5.1f/%5.2f", material ? "Apple Menu material" : "gaussianBlur backdrop", worst, rms);
			[top close];
		}
		printf("  %s\n", accepted ? "matches KWin" : "does not match KWin (max <= 3, rms <= 1)");
		[back close];
		return accepted ? 0 : 1;
	}
}
