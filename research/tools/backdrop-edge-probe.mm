// How far WindowServer's backdrop blur, configured as mak4's panel configures it
// (src/menubar/panel-background.hpp kwinFilters, without the contrast matrix), is
// from KWin's dual Kawase blur. An opaque window shows a black-to-white edge; a
// window above it holds the backdrop. The composited row through the middle is read
// back numerically and compared with the Kawase edge at the same width in points.
// Shows two windows for about a second per strength; needs Screen Recording.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <cstdio>
#include <vector>
#include "kawase.hpp"

static const double blurSigma[16] = {0, 2.01, 2.61, 6.97, 8.23, 14.79, 18.09, 21.51, 24.64, 27.85, 43.65, 52.38, 61.63, 71.02, 80.08, 89.54};
static const int blurIterations[16] = {0, 1, 1, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4};
static const double blurExpand[5] = {0, 10, 20, 50, 150};

@interface EdgeView : NSView
@end
@implementation EdgeView
- (void)drawRect:(NSRect)rect
{
	[NSColor.blackColor setFill];
	NSRectFill(NSMakeRect(0, 0, NSMidX(self.bounds), NSHeight(self.bounds)));
	[NSColor.whiteColor setFill];
	NSRectFill(NSMakeRect(NSMidX(self.bounds), 0, NSMidX(self.bounds), NSHeight(self.bounds)));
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

int main()
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		NSScreen *screen = NSScreen.mainScreen;
		NSRect s = screen.frame;
		// Wide enough for +-4 sigma at strength 15 plus the backdrop margin.
		NSRect edgeFrame = NSMakeRect(NSMinX(s) + 20, NSMinY(s) + 100, NSWidth(s) - 40, NSHeight(s) - 200);
		NSRect blurFrame = NSMakeRect(NSMidX(edgeFrame) - 200, NSMidY(edgeFrame) - 30, 400, 60);
		NSPanel *edge = panel(edgeFrame, NSStatusWindowLevel + 10);
		edge.contentView = [[EdgeView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(edgeFrame), NSHeight(edgeFrame))];
		NSPanel *top = panel(blurFrame, NSStatusWindowLevel + 11);
		top.opaque = NO;
		top.backgroundColor = NSColor.clearColor;
		NSVisualEffectView *effect = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0, 0, 400, 60)];
		effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		effect.state = NSVisualEffectStateActive;
		top.contentView = effect;
		[edge orderFrontRegardless];
		[top orderFrontRegardless];
		pump(0.3);
		CALayer *backdrop = findBackdrop(effect.layer);
		Class filterClass = NSClassFromString(@"CAFilter");
		if (!backdrop || !filterClass) {
			fprintf(stderr, "no CABackdropLayer or CAFilter\n");
			return 1;
		}
		printf("strength  sigma  edge-max  edge-rms  measured-sigma  (WindowServer vs KWin, levels of 255)\n");
		for (int strength : {3, 5, 10, 15}) {
			id blur = ((id(*)(Class, SEL, NSString *))objc_msgSend)(filterClass, sel_registerName("filterWithType:"), @"gaussianBlur");
			[blur setValue:@(blurSigma[strength]) forKey:@"inputRadius"];
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			backdrop.filters = @[blur];
			int iterations = blurIterations[strength];
			[backdrop setValue:@(blurExpand[iterations]) forKey:@"marginWidth"];
			[backdrop setValue:@(std::max(0.25, 1.0 / (1 << iterations))) forKey:@"scale"];
			for (CALayer *sibling in backdrop.superlayer.sublayers)
				if (sibling != backdrop)
					sibling.hidden = YES;
			[CATransaction commit];
			pump(0.6);
			// Screen coordinates for the capture have a top-left origin.
			CGRect region = CGRectMake(NSMinX(blurFrame), NSMaxY(s) - NSMaxY(blurFrame), 400, 60);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			CGImageRef image = CGWindowListCreateImage(region, kCGWindowListOptionOnScreenOnly, kCGNullWindowID, kCGWindowImageBestResolution);
#pragma clang diagnostic pop
			if (!image) {
				fprintf(stderr, "capture failed (Screen Recording permission?)\n");
				return 1;
			}
			size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
			std::vector<uint8_t> px(w * h * 4);
			CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
			CGContextRef c = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedLast);
			CGContextDrawImage(c, CGRectMake(0, 0, w, h), image);
			CGContextRelease(c);
			CGColorSpaceRelease(cs);
			CGImageRelease(image);
			kawase::Profile k = kawase::profile(strength);
			double ppp = w / 400.0, worst = 0, squares = 0, at16 = NAN, at84 = NAN;
			for (size_t x = 0; x < w; x++) {
				double v = px[((h / 2) * w + x) * 4 + 1] / 255.0, d = (x + 0.5) / ppp - 200;
				if (std::isnan(at16) && v >= 0.1587)
					at16 = d;
				if (std::isnan(at84) && v >= 0.8413)
					at84 = d;
			}
			int counted = 0;
			for (size_t x = 0; x < w; x++) {
				double d = (x + 0.5) / ppp - 200; // points from the edge
				if (std::fabs(d) > 4 * k.sigma)
					continue;
				const uint8_t *p = &px[((h / 2) * w + x) * 4];
				double measured = p[1], expected = 255 * k.left(k.centre + d);
				double diff = std::fabs(measured - expected);
				worst = std::max(worst, diff);
				squares += diff * diff;
				counted++;
			}
			printf("%8d %6.2f %9.2f %9.2f %15.2f\n", strength, blurSigma[strength], worst, std::sqrt(squares / counted), (at84 - at16) / 2);
		}
		[top close];
		[edge close];
	}
	return 0;
}
