#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include <stdio.h>
#include "../src/menubar/popup-material.h"

static int failed;
static void check(int ok, const char *what)
{
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	failed |= !ok;
}

static CALayer *
find_named(CALayer *root, NSString *name)
{
	for (CALayer *sub in root.sublayers)
		if ([sub.name isEqualToString:name])
			return sub;
	return nil;
}

static int
count_chameleon(CALayer *root)
{
	Class cls = NSClassFromString(@"CAChameleonLayer");
	int n = cls && [root isKindOfClass:cls] ? 1 : 0;

	for (CALayer *sub in root.sublayers)
		n += count_chameleon(sub);
	return n;
}

int
main(void)
{
	@autoreleasepool {
		CGColorRef panel = CGColorCreateSRGB(.25, .5, .75, 1);
		CGColorRef next = CGColorCreateSRGB(.1, .2, .3, 1);
		NSWindow *popup, *normal;
		NSVisualEffectView *pv, *nv;
		CALayer *bd, *fill;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		popup = [[NSWindow alloc]
		    initWithContentRect:NSMakeRect(0, 0, 120, 80)
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:NO];
		popup.releasedWhenClosed = NO;
		popup.level = NSStatusWindowLevel;
		pv = [[NSVisualEffectView alloc]
		    initWithFrame:NSMakeRect(0, 0, 120, 80)];
		pv.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		pv.state = NSVisualEffectStateActive;
		popup.contentView = pv;
		[popup displayIfNeeded];

		normal = [[NSWindow alloc]
		    initWithContentRect:NSMakeRect(0, 0, 120, 80)
		    styleMask:NSWindowStyleMaskTitled
		    backing:NSBackingStoreBuffered defer:NO];
		normal.releasedWhenClosed = NO;
		normal.level = NSNormalWindowLevel;
		nv = [[NSVisualEffectView alloc]
		    initWithFrame:NSMakeRect(0, 0, 120, 80)];
		nv.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		nv.state = NSVisualEffectStateActive;
		normal.contentView = nv;
		[normal displayIfNeeded];

		mak4_popup_material_install(.25, .5, .75, .7);
		[pv updateLayer];
		[nv updateLayer];
		bd = find_named(pv.layer, @"mak4.popup.backdrop");
		fill = find_named(pv.layer, @"mak4.popup.fill");
		check(bd && [bd isKindOfClass:NSClassFromString(@"CABackdropLayer")],
		    "popup window gets owned CABackdropLayer");
		check(fill && CGColorEqualToColor(fill.backgroundColor, panel) &&
		    fabsf(fill.opacity - .7f) < 1e-6f,
		    "popup window gets owned tinted fill CALayer");
		check(count_chameleon(pv.layer) == 0,
		    "popup layer tree introduces no CAChameleonLayer");
		check(!find_named(nv.layer, @"mak4.popup.backdrop") &&
		    !find_named(nv.layer, @"mak4.popup.fill"),
		    "normal window visual effect view is untouched");

		mak4_popup_material_install(.1, .2, .3, .5);
		check(CGColorEqualToColor(fill.backgroundColor, next) &&
		    fabsf(fill.opacity - .5f) < 1e-6f,
		    "re-install updates existing popup fill color and opacity");

		mak4_popup_material_remove();
		check(!find_named(pv.layer, @"mak4.popup.backdrop") &&
		    !find_named(pv.layer, @"mak4.popup.fill"),
		    "remove strips owned popup backdrop and fill layers");
		check(mak4_popup_material_clear() == 1,
		    "clear reports no remaining hooks or tracked popup state");
		[popup close];
		[normal close];
		CGColorRelease(panel);
		CGColorRelease(next);
	}
	return failed;
}
