#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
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

static BOOL
has_named_layer_deep(CALayer *layer, NSString *name)
{
	if (!layer)
		return NO;
	if ([layer.name isEqualToString:name])
		return YES;
	for (CALayer *sub in layer.sublayers)
		if (has_named_layer_deep(sub, name))
			return YES;
	return NO;
}

static BOOL
view_has_named_layer(NSView *view, NSString *name)
{
	if (!view)
		return NO;
	if (has_named_layer_deep(view.layer, name))
		return YES;
	for (NSView *sub in view.subviews)
		if (view_has_named_layer(sub, name))
			return YES;
	return NO;
}

static void
inspect_glass_views(NSView *view, Class glassCls, Ivar effIv,
    int *glassCount, int *effSeen, BOOL *effIntact)
{
	if (!view)
		return;
	if (glassCls && [view isKindOfClass:glassCls]) {
		(*glassCount)++;
		id eff = effIv ? object_getIvar(view, effIv) : nil;
		if (eff) {
			(*effSeen)++;
			if ([eff superview] != view)
				*effIntact = NO;
		}
	}
	for (NSView *sub in view.subviews)
		inspect_glass_views(sub, glassCls, effIv, glassCount,
		    effSeen, effIntact);
}

static NSArray<NSWindow *> *
collect_menu_windows(NSWindow *popup)
{
	NSMutableArray<NSWindow *> *wins = [NSMutableArray array];
	Class glassWinCls = NSClassFromString(@"AppKit._NSGlassEffectWindow");
	SEL proxiedSel = sel_registerName("_orderingProxiedWindow");

	if (!popup)
		return wins;
	[wins addObject:popup];
	for (NSWindow *child in popup.childWindows) {
		if (![wins containsObject:child])
			[wins addObject:child];
	}
	for (NSWindow *w in NSApp.windows) {
		if (glassWinCls && [w isKindOfClass:glassWinCls] &&
		    [w respondsToSelector:proxiedSel]) {
			id proxied = ((id (*)(id, SEL))objc_msgSend)(w, proxiedSel);
			if (proxied == popup && ![wins containsObject:w])
				[wins addObject:w];
		}
	}
	return wins;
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

		{
			NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Test"];
			Class popupWinCls = NSClassFromString(@"NSPopupMenuWindow");
			Class glassCls = NSClassFromString(@"NSGlassEffectView");
			Ivar glassEffIv = glassCls ?
			    class_getInstanceVariable(glassCls,
			        "_effectsViewIfExists") : NULL;
			NSScreen *screen = NSScreen.mainScreen ?:
			    NSScreen.screens.firstObject;
			NSPoint loc = screen ?
			    NSMakePoint(NSMidX(screen.frame),
			        NSMidY(screen.frame)) :
			    NSMakePoint(200, 200);
			CFAbsoluteTime started = CFAbsoluteTimeGetCurrent();
			__block BOOL sawMenuPopup = NO;
			__block BOOL menuHasOwnedLayer = NO;
			__block int glassCount = 0, effSeen = 0;
			__block BOOL effIntact = YES;
			NSTimer *timer;

			[menu addItemWithTitle:@"First" action:nil
			    keyEquivalent:@""];
			[menu addItemWithTitle:@"Second" action:nil
			    keyEquivalent:@""];
			timer = [NSTimer timerWithTimeInterval:0.02 repeats:YES
			    block:^(NSTimer *t) {
				if (!sawMenuPopup) {
					NSMutableArray<NSWindow *> *popups =
					    [NSMutableArray array];
					for (NSWindow *w in NSApp.windows) {
						if (w.visible && popupWinCls &&
						    [w isKindOfClass:popupWinCls])
							[popups addObject:w];
					}
					if (popups.count > 0) {
						mak4_popup_material_ensure();
						for (NSWindow *pw in popups) {
							for (NSWindow *mw in collect_menu_windows(pw)) {
								NSView *root =
								    mw.contentView.superview ?:
								    mw.contentView;
								if (view_has_named_layer(root,
								        @"mak4.popup.backdrop") ||
								    view_has_named_layer(root,
								        @"mak4.popup.fill"))
									menuHasOwnedLayer = YES;
								inspect_glass_views(root,
								    glassCls, glassEffIv,
								    &glassCount, &effSeen,
								    &effIntact);
							}
						}
						sawMenuPopup = YES;
					}
				}
				if (sawMenuPopup ||
				    CFAbsoluteTimeGetCurrent() - started > 1.5) {
					[menu cancelTrackingWithoutAnimation];
					[t invalidate];
				}
			}];
			[NSRunLoop.mainRunLoop addTimer:timer
			    forMode:NSRunLoopCommonModes];
			[menu popUpMenuPositioningItem:nil atLocation:loc
			    inView:nil];
			[timer invalidate];
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
			check(sawMenuPopup,
			    "real NSMenu popup opens a visible NSPopupMenuWindow");
			check(!menuHasOwnedLayer,
			    "NSPopupMenuWindow and proxied glass window have no owned popup material layers");
			check(glassCount > 0 && effSeen > 0 && effIntact,
			    "NSMenu popup NSGlassEffectView keeps _effectsViewIfExists superview intact");
		}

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
