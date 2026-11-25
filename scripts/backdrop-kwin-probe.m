/*
 * How closely WindowServer's backdrops reproduce KWin 6.8's blur of the same
 * background, with WindowServer's Kawase hook on (scripts/windowserver
 * kawase-on STRENGTH SATURATION 0; KWin's noise is random, so NoiseStrength
 * is 0 here). Usage: backdrop-kwin-probe STRENGTH SATURATION
 */
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "kawase.h"

static const double stripW = 800, stripH = 48;

@interface PatternView : NSView
@end

@implementation PatternView
- (void)drawRect:(NSRect)rect
{
	NSRect b = self.bounds;
	double midY = NSMidY(b);
	int i;

	(void)rect;
	for (i = 0; i * 37 < NSWidth(b); i++) {
		[[NSColor colorWithSRGBRed:(i * 53 % 97) / 96.0
		    green:(i * 29 % 89) / 88.0 blue:(i * 71 % 83) / 82.0
		    alpha:1] setFill];
		NSRectFill(NSMakeRect(i * 37, 0, 37, midY + 6));
		[[NSColor colorWithSRGBRed:(i * 29 % 89) / 88.0
		    green:(i * 71 % 83) / 82.0 blue:(i * 53 % 97) / 96.0
		    alpha:1] setFill];
		NSRectFill(NSMakeRect(i * 37, midY + 6, 37, NSHeight(b)));
	}
	[NSColor.whiteColor setFill];
	NSRectFill(NSMakeRect(0, midY + stripH / 2 + 4, NSWidth(b), 30));
}
@end

static CALayer *
findBackdrop(CALayer *layer)
{
	CALayer *child;

	if ([NSStringFromClass(layer.class) isEqual:@"CABackdropLayer"])
		return layer;
	for (child in layer.sublayers) {
		CALayer *found = findBackdrop(child);

		if (found)
			return found;
	}
	return nil;
}

static void
pump(double seconds)
{
	NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];

	while ([until timeIntervalSinceNow] > 0)
		[NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode
		    beforeDate:until];
}

static NSPanel *
panel(NSRect frame, NSInteger level)
{
	NSPanel *p = [[NSPanel alloc] initWithContentRect:frame
	    styleMask:NSWindowStyleMaskBorderless |
	    NSWindowStyleMaskNonactivatingPanel
	    backing:NSBackingStoreBuffered defer:NO];

	p.level = level;
	p.releasedWhenClosed = NO;
	p.hasShadow = NO;
	p.ignoresMouseEvents = YES;
	return p;
}

struct Shot {
	struct kawase_image display[3];
	CGColorSpaceRef space;
};

static void
shot_free(struct Shot *s)
{
	int k;

	for (k = 0; k < 3; k++)
		kawase_image_free(&s->display[k]);
	if (s->space) {
		CGColorSpaceRelease(s->space);
		s->space = NULL;
	}
}

static void
draw_channels(CGImageRef image, CGColorSpaceRef space,
    struct kawase_image out[3])
{
	int w = (int)CGImageGetWidth(image);
	int h = (int)CGImageGetHeight(image);
	float *px = malloc((size_t)w * (size_t)h * 4 * sizeof(float));
	CGContextRef c;
	size_t i;
	int k;

	if (!px)
		abort();
	c = CGBitmapContextCreate(px, (size_t)w, (size_t)h, 32,
	    (size_t)w * 16, space, kCGImageAlphaPremultipliedLast |
	    kCGBitmapFloatComponents | kCGBitmapByteOrder32Little);
	CGContextDrawImage(c, CGRectMake(0, 0, w, h), image);
	CGContextRelease(c);
	for (k = 0; k < 3; k++)
		out[k] = kawase_image_new(w, h);
	for (i = 0; i < (size_t)w * (size_t)h; i++)
		for (k = 0; k < 3; k++)
			out[k].p[i] = 255 * px[i * 4 + k];
	free(px);
}

static struct Shot
capture(CGRect region)
{
	CGImageRef (*captureImage)(CGRect, CGWindowListOption, CGWindowID,
	    CGWindowImageOption) = (CGImageRef (*)(CGRect, CGWindowListOption,
	    CGWindowID, CGWindowImageOption))dlsym(RTLD_DEFAULT,
	    "CGWindowListCreateImage");
	CGImageRef image;
	struct Shot shot = {0};

	image = captureImage ? captureImage(region,
	    kCGWindowListOptionOnScreenOnly, kCGNullWindowID,
	    kCGWindowImageBestResolution) : NULL;
	if (!image) {
		fprintf(stderr,
		    "capture failed (Screen Recording permission?)\n");
		exit(1);
	}
	shot.space = CGColorSpaceRetain(CGImageGetColorSpace(image));
	draw_channels(image, shot.space, shot.display);
	CGImageRelease(image);
	return shot;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		int strength, scale, k, material;
		double saturation;
		NSScreen *screen;
		NSRect s, backFrame, stripFrame;
		NSPanel *back;
		CGRect region;
		struct Shot background;
		struct kawase_image blurred[3], want[3];
		struct kawase_color_matrix M;
		size_t n, i;
		int accepted = 1;

		if (argc != 3) {
			fprintf(stderr,
			    "usage: backdrop-kwin-probe STRENGTH SATURATION\n");
			return 2;
		}
		strength = atoi(argv[1]);
		saturation = atoi(argv[2]) / 100.0;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyAccessory];
		screen = NSScreen.mainScreen;
		s = screen.frame;
		scale = (int)screen.backingScaleFactor;
		backFrame = NSMakeRect(NSMidX(s) - 440, NSMidY(s) - 64, 880,
		    128);
		stripFrame = NSMakeRect(NSMidX(backFrame) - stripW / 2,
		    NSMidY(backFrame) - stripH / 2, stripW, stripH);
		back = panel(backFrame, NSStatusWindowLevel + 10);
		back.contentView = [[PatternView alloc] initWithFrame:
		    NSMakeRect(0, 0, NSWidth(backFrame), NSHeight(backFrame))];
		/*
		 * An sRGB backing store: AppKit's default, the screen's space
		 * at 8 bits, would quantize the bands in display space before
		 * WindowServer sees them.
		 */
		back.colorSpace = NSColorSpace.sRGBColorSpace;
		[back orderFrontRegardless];
		pump(0.15);
		region = CGRectMake(NSMinX(stripFrame),
		    NSMaxY(s) - NSMaxY(stripFrame), stripW, stripH);
		background = capture(region);
		for (k = 0; k < 3; k++) {
			blurred[k] = kawase_kwin(&background.display[k], scale,
			    strength);
			want[k] = kawase_image_new(blurred[k].w, blurred[k].h);
		}
		M = kawase_saturation_matrix(saturation);
		n = (size_t)want[0].w * (size_t)want[0].h;
		for (i = 0; i < n; i++)
			for (k = 0; k < 3; k++)
				want[k].p[i] = 255 * kawase_clampd(
				    M.m[k * 5] * blurred[0].p[i] / 255 +
				    M.m[k * 5 + 1] * blurred[1].p[i] / 255 +
				    M.m[k * 5 + 2] * blurred[2].p[i] / 255,
				    0.0, 1.0);
		printf("strength %2d, saturation %.2f:", strength, saturation);
		for (material = 0; material < 2; material++) {
			NSPanel *top = panel(NSInsetRect(stripFrame, -30, -30),
			    NSStatusWindowLevel + 11);
			NSVisualEffectView *effect;
			CALayer *backdrop, *sibling;
			struct Shot got;
			double worst = 0, squares = 0, rms;

			top.opaque = NO;
			top.backgroundColor = NSColor.clearColor;
			effect = [[NSVisualEffectView alloc]
			    initWithFrame:NSMakeRect(30, 30, stripW, stripH)];
			top.contentView = [[NSView alloc]
			    initWithFrame:NSMakeRect(0, 0, stripW + 60,
			    stripH + 60)];
			effect.blendingMode =
			    NSVisualEffectBlendingModeBehindWindow;
			effect.state = NSVisualEffectStateActive;
			effect.material = NSVisualEffectMaterialMenu;
			[top.contentView addSubview:effect];
			[top orderFrontRegardless];
			pump(0.1);
			backdrop = findBackdrop(effect.layer);
			if (!backdrop) {
				fprintf(stderr, "no CABackdropLayer\n");
				[top close];
				[back close];
				return 1;
			}
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			if (!material) {
				id blur = ((id (*)(Class, SEL, NSString *))
				    objc_msgSend)(NSClassFromString(@"CAFilter"),
				    sel_registerName("filterWithType:"),
				    @"gaussianBlur");

				[blur setValue:@30 forKey:@"inputRadius"];
				backdrop.filters = @[blur];
				[backdrop setValue:@0 forKey:@"marginWidth"];
			}
			for (sibling in backdrop.superlayer.sublayers)
				if (sibling != backdrop)
					sibling.hidden = YES;
			[CATransaction commit];
			pump(0.25);
			got = capture(region);
			for (i = 0; i < n; i++)
				for (k = 0; k < 3; k++) {
					double d = fabs(got.display[k].p[i] -
					    want[k].p[i]);

					if (d > worst)
						worst = d;
					squares += d * d;
				}
			rms = sqrt(squares / (3 * n));
			accepted &= worst <= 3 && rms <= 1;
			printf("  %s %5.1f/%5.2f",
			    material ? "Apple Menu material" :
			    "gaussianBlur backdrop", worst, rms);
			shot_free(&got);
			[top close];
		}
		printf("  %s\n", accepted ? "matches KWin" :
		    "does not match KWin (max <= 3, rms <= 1)");
		[back close];
		shot_free(&background);
		for (k = 0; k < 3; k++) {
			kawase_image_free(&blurred[k]);
			kawase_image_free(&want[k]);
		}
		return accepted ? 0 : 1;
	}
}
