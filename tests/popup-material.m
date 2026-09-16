#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>

#include "../src/menubar/popup-material.h"

static int failed;

@interface MaterialWindow : NSWindow
@property BOOL fixtureVisible;
@end
@implementation MaterialWindow
- (BOOL)isVisible { return self.fixtureVisible; }
@end

static void
check(int ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	failed |= !ok;
}

int
main(void)
{
	@autoreleasepool {
		MaterialWindow *window;
		CALayer *root, *nested, *fill, *chameleon, *inner;
		CGColorRef grey = CGColorCreateSRGB(.157, .157, .157, 1);
		CGColorRef tile = CGColorCreateSRGB(1, 0, 0, 1);
		CGColorRef panel = CGColorCreateSRGB(.25, .5, .75, 1);

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		window = [[MaterialWindow alloc] initWithContentRect:NSMakeRect(0, 0, 80, 80)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
		window.releasedWhenClosed = NO;
		window.level = NSStatusWindowLevel;
		window.contentView.wantsLayer = YES;
		root = window.contentView.layer;
		/* The outermost material, and one nested inside a tile that keeps its tint. */
		nested = [CALayer layer];
		[root addSublayer:nested];
		[nested addSublayer:[NSClassFromString(@"CABackdropLayer") layer]];
		fill = [CALayer layer];
		fill.backgroundColor = grey;
		fill.opacity = .4f;
		[nested addSublayer:fill];
		chameleon = [NSClassFromString(@"CAChameleonLayer") layer];
		chameleon.opacity = .05f;
		[nested addSublayer:chameleon];
		inner = [CALayer layer];
		inner.backgroundColor = tile;
		[fill addSublayer:[CALayer layer]];
		[fill.sublayers.firstObject addSublayer:inner];
		[fill.sublayers.firstObject setHidden:YES];
		[fill.sublayers.firstObject removeFromSuperlayer];
		window.fixtureVisible = YES;
		mak4_popup_material_install(.25, .5, .75, .7);
		check(CGColorEqualToColor(fill.backgroundColor, panel),
		    "the material's fill takes the panel colour");
		check(fabsf(fill.opacity - .7f) < 1e-6, "the fill takes the panel opacity");
		check(chameleon.opacity == 0, "the chameleon layer is hidden");
		mak4_popup_material_remove();
		check(CGColorEqualToColor(fill.backgroundColor, grey) &&
		    fabsf(fill.opacity - .4f) < 1e-6, "removal restores the native fill");
		check(fabsf(chameleon.opacity - .05f) < 1e-6, "removal restores the chameleon");
		mak4_popup_material_install(.25, .5, .75, .7);
		window.fixtureVisible = NO;
		fill.opacity = .4f;
		[[NSNotificationCenter defaultCenter]
		    postNotificationName:NSWindowDidUpdateNotification object:window];
		check(fabsf(fill.opacity - .4f) < 1e-6, "hidden windows are left alone");
		window.fixtureVisible = YES;
		[[NSNotificationCenter defaultCenter]
		    postNotificationName:NSWindowDidUpdateNotification object:window];
		check(fabsf(fill.opacity - .7f) < 1e-6, "an update of a visible popup looks again");
		mak4_popup_material_remove();
		[[NSNotificationCenter defaultCenter]
		    postNotificationName:NSWindowDidUpdateNotification object:window];
		check(fabsf(fill.opacity - .4f) < 1e-6, "removal stops watching popups");
		[window close];
		CGColorRelease(grey);
		CGColorRelease(tile);
		CGColorRelease(panel);
	}
	return failed;
}
