#define TEST_APPKIT
#include "helpers.h"
#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#import "../src/dock/frame.h"
#import "../src/menubar/status-pixels.h"
#import "../src/panel/ax-menu-view.h"
#import "../src/panel/dock-items.h"
#import "../src/panel/preview.h"
#import "../src/panel/remote-view.h"
#import "../src/panel/task-applet.h"
#include "check.h"

@interface GPUDockFixture : MAK4DockItems
@property(nonatomic, copy) NSArray<NSDictionary *> *fixture;
@end

@implementation GPUDockFixture
- (NSArray<NSDictionary *> *)snapshot
{
	return self.fixture;
}
@end

static NSWindow *
offscreenWindow(NSView *view)
{
	NSWindow *win = [[NSWindow alloc]
	    initWithContentRect:view.frame
	              styleMask:NSWindowStyleMaskBorderless
	                backing:NSBackingStoreBuffered
	                  defer:YES];
	win.releasedWhenClosed = NO;
	win.contentView = view;
	return win;
}

static void
displaySubtree(NSView *view)
{
	[view displayIfNeeded];
	[view.layer displayIfNeeded];
	for (NSView *sub in view.subviews)
		displaySubtree(sub);
}

static void
flushView(NSView *view)
{
	[view.window layoutIfNeeded];
	[view layoutSubtreeIfNeeded];
	displaySubtree(view);
	[CATransaction flush];
}

static int
hasOwnDrawRect(Class cls)
{
	unsigned int count = 0;
	Method *methods;
	int found = 0;
	Class sup;

	if (!cls)
		return 1;
	methods = class_copyMethodList(cls, &count);
	for (unsigned int i = 0; i < count; i++) {
		if (sel_isEqual(method_getName(methods[i]), @selector(drawRect:)))
			found = 1;
	}
	free(methods);
	sup = class_getSuperclass(cls);
	if (!found && sup) {
		IMP own = class_getMethodImplementation(cls, @selector(drawRect:));
		IMP parent = class_getMethodImplementation(sup, @selector(drawRect:));
		if (own != parent)
			found = 1;
	}
	return found;
}

static unsigned char *
renderLayerPixels(CALayer *layer, size_t pw, size_t ph, CGFloat scale,
    size_t *nonZeroAlpha)
{
	CGContextRef ctx = mak4_frame_context(pw, ph);
	unsigned char *copy = NULL;
	const unsigned char *src;
	size_t bytes = pw * ph * 4;
	size_t alphaCount = 0;

	if (!ctx)
		return NULL;
	if (layer.geometryFlipped) {
		CGContextTranslateCTM(ctx, 0.0, (CGFloat)ph);
		CGContextScaleCTM(ctx, scale, -scale);
	} else {
		CGContextScaleCTM(ctx, scale, scale);
	}
	[layer renderInContext:ctx];
	src = CGBitmapContextGetData(ctx);
	if (src && (copy = malloc(bytes))) {
		memcpy(copy, src, bytes);
		for (size_t i = 3; i < bytes; i += 4)
			alphaCount += (copy[i] != 0);
	}
	CGContextRelease(ctx);
	if (nonZeroAlpha)
		*nonZeroAlpha = alphaCount;
	return copy;
}

static NSImage *
splitRedBlueIcon(void)
{
	return [NSImage imageWithSize:NSMakeSize(16, 16)
	                      flipped:NO
	               drawingHandler:^BOOL(NSRect dst) {
		(void)dst;
		[[NSColor colorWithSRGBRed:180.0 / 255.0
		                     green:32.0 / 255.0
		                      blue:32.0 / 255.0
		                     alpha:1.0] setFill];
		NSRectFill(NSMakeRect(0, 8, 16, 8));
		[[NSColor colorWithSRGBRed:32.0 / 255.0
		                     green:32.0 / 255.0
		                      blue:180.0 / 255.0
		                     alpha:1.0] setFill];
		NSRectFill(NSMakeRect(0, 0, 16, 8));
		return YES;
	}];
}

static void
pixelAt(const unsigned char *buf, size_t stride, size_t x, size_t y,
    unsigned char out[4])
{
	memcpy(out, buf + y * stride + x * 4, 4);
}

static NSView *
findSubviewOfClass(NSView *root, Class cls)
{
	for (NSView *sub in root.subviews) {
		if ([sub isKindOfClass:cls])
			return sub;
		NSView *nested = findSubviewOfClass(sub, cls);
		if (nested)
			return nested;
	}
	return nil;
}

static NSDictionary *
taskItem(NSString *identity, BOOL running, BOOL active, NSString *badge,
    NSString *bundleId)
{
	NSMutableDictionary *d = [@{
		@"id": identity,
		@"url": identity,
		@"label": identity,
		@"role": @"application",
		@"running": @(running),
		@"active": @(active),
	} mutableCopy];

	if (badge)
		d[@"badge"] = badge;
	if (bundleId)
		d[@"bundleIdentifier"] = bundleId;
	return d;
}

int
main(int argc, char **argv)
{
	@autoreleasepool { @try {
		if (argc != 2)
			return 2;
		test_app_init(0);

		NSString *root = @(argv[1]);
		NSString *taskAssets = [root stringByAppendingPathComponent:@"assets/tasks"];
		Class taskButtonClass = NSClassFromString(@"MAK4TaskButton");
		Class clockViewClass = NSClassFromString(@"MAK4PanelClockView");

		check_section("GPU layer contracts (no -drawRect: overrides)");
		check_that(taskButtonClass != Nil && !hasOwnDrawRect(taskButtonClass),
		    "MAK4TaskButton has no -drawRect: override");
		check_that(!hasOwnDrawRect(MAK4TaskApplet.class),
		    "MAK4TaskApplet has no -drawRect: override");
		check_that(!hasOwnDrawRect(MAK4AXMenuView.class),
		    "MAK4AXMenuView has no -drawRect: override");
		check_that(clockViewClass != Nil && !hasOwnDrawRect(clockViewClass),
		    "MAK4PanelClockView has no -drawRect: override");
		check_that(!hasOwnDrawRect(MAK4PanelPreview.class),
		    "MAK4PanelPreview has no -drawRect: override");
		check_that(!hasOwnDrawRect(MAK4RemoteSurfaceView.class),
		    "MAK4RemoteSurfaceView has no -drawRect: override");

		check_section("MAK4TaskButton and MAK4TaskApplet GPU layers");
		GPUDockFixture *model = [GPUDockFixture new];
		model.fixture = @[
			taskItem(@"file:///System/Library/CoreServices/Finder.app",
			    YES, NO, nil, @"com.apple.finder"),
			taskItem(@"file:///Applications/AppOne.app",
			    YES, YES, @"3", nil),
		];
		[model refresh];

		MAK4TaskApplet *applet = [[MAK4TaskApplet alloc]
		    initWithAssets:taskAssets model:model];
		applet.renderingScale = 2;
		applet.frame = NSMakeRect(0, 0, 240, 48);
		applet.items = model.items;
		NSWindow *appletWin = offscreenWindow(applet);
		flushView(applet);

		check_that(applet.wantsLayer && applet.wantsUpdateLayer,
		    "MAK4TaskApplet opts into layer-backed updateLayer");
		check_that(applet.taskButtons.count == 2,
		    "MAK4TaskApplet creates task button subviews");

		NSButton *btn = applet.taskButtons[1];
		check_that(btn.wantsLayer && btn.wantsUpdateLayer,
		    "MAK4TaskButton opts into layer-backed updateLayer");
		check_that(btn.layer.sublayers.count >= 3,
		    "MAK4TaskButton builds frame, icon, and badge sublayers");

		size_t appletAlpha = 0;
		size_t aw = (size_t)lround(NSWidth(applet.bounds) * 2);
		size_t ah = (size_t)lround(NSHeight(applet.bounds) * 2);
		unsigned char *appletPixels = renderLayerPixels(applet.layer, aw, ah, 2.0,
		    &appletAlpha);
		check_that(appletPixels != NULL && appletAlpha > 0,
		    "MAK4TaskApplet CALayer tree renders non-empty pixels via renderInContext:");
		free(appletPixels);

		[btn setValue:splitRedBlueIcon() forKey:@"iconImage"];
		[btn setValue:nil forKey:@"badgeText"];
		flushView(applet);

		NSRect iconRect = [[btn valueForKey:@"iconRect"] rectValue];
		size_t bw = (size_t)lround(NSWidth(btn.bounds) * 2);
		size_t bh = (size_t)lround(NSHeight(btn.bounds) * 2);
		size_t btnAlpha = 0;
		unsigned char *normalPixels = renderLayerPixels(btn.layer, bw, bh, 2.0,
		    &btnAlpha);
		size_t appAlpha2 = 0;
		unsigned char *appletPixels2 = renderLayerPixels(applet.layer, aw, ah, 2.0,
		    &appAlpha2);
		unsigned char topPx[4] = {0}, botPx[4] = {0};
		unsigned char appTopPx[4] = {0}, appBotPx[4] = {0};
		size_t xMid = (size_t)lround(NSMidX(iconRect) * 2);
		size_t yTop = (size_t)lround((NSMinY(iconRect) + NSHeight(iconRect) * 0.25) * 2);
		size_t yBot = (size_t)lround((NSMinY(iconRect) + NSHeight(iconRect) * 0.75) * 2);
		if (normalPixels && xMid < bw && yTop < bh && yBot < bh) {
			pixelAt(normalPixels, bw * 4, xMid, yTop, topPx);
			pixelAt(normalPixels, bw * 4, xMid, yBot, botPx);
		}
		if (appletPixels2) {
			size_t axMid = (size_t)lround((NSMinX(btn.frame) + NSMidX(iconRect)) * 2);
			size_t ayTop = (size_t)lround((NSHeight(applet.bounds) - NSMaxY(btn.frame) + NSMinY(iconRect) + NSHeight(iconRect) * 0.25) * 2);
			size_t ayBot = (size_t)lround((NSHeight(applet.bounds) - NSMaxY(btn.frame) + NSMinY(iconRect) + NSHeight(iconRect) * 0.75) * 2);
			if (axMid < aw && ayTop < ah && ayBot < ah) {
				pixelAt(appletPixels2, aw * 4, axMid, ayTop, appTopPx);
				pixelAt(appletPixels2, aw * 4, axMid, ayBot, appBotPx);
			}
			free(appletPixels2);
		}
		check_that(btnAlpha > 0 && topPx[0] > topPx[2] + 60 &&
		    botPx[2] > botPx[0] + 60 &&
		    appTopPx[0] > appTopPx[2] + 60 &&
		    appBotPx[2] > appBotPx[0] + 60,
		    "MAK4TaskButton icon layer renders right-side-up (red top, blue bottom)");

		NSEvent *enterEv = [NSEvent enterExitEventWithType:NSEventTypeMouseEntered
		                                          location:NSZeroPoint
		                                     modifierFlags:0
		                                         timestamp:0
		                                      windowNumber:appletWin.windowNumber
		                                           context:nil
		                                       eventNumber:1
		                                    trackingNumber:0
		                                          userData:NULL];
		[btn mouseEntered:enterEv];
		flushView(applet);
		size_t hoverAlpha = 0;
		unsigned char *hoverPixels = renderLayerPixels(btn.layer, bw, bh, 2.0,
		    &hoverAlpha);
		unsigned char hoverTopPx[4] = {0};
		if (hoverPixels && xMid < bw && yTop < bh)
			pixelAt(hoverPixels, bw * 4, xMid, yTop, hoverTopPx);
		check_that(hoverAlpha > 0 && normalPixels != NULL && hoverPixels != NULL &&
		    hoverTopPx[0] > topPx[0] &&
		    memcmp(normalPixels, hoverPixels, bw * bh * 4) != 0,
		    "MAK4TaskButton hover swaps highlighted GPU layers cleanly");
		free(normalPixels);
		free(hoverPixels);

		[btn setValue:@"7" forKey:@"badgeText"];
		flushView(applet);
		CALayer *badgeLayer = btn.layer.sublayers.count >= 3 ? btn.layer.sublayers[2] : nil;
		size_t badgeW = badgeLayer ? (size_t)lround(fmax(1.0, NSWidth(badgeLayer.frame)) * 2) : 1;
		size_t badgeH = badgeLayer ? (size_t)lround(fmax(1.0, NSHeight(badgeLayer.frame)) * 2) : 1;
		size_t badgeAlpha = 0;
		unsigned char *badgePixels = badgeLayer ? renderLayerPixels(badgeLayer, badgeW, badgeH, 2.0,
		    &badgeAlpha) : NULL;
		check_that(badgeLayer != nil && !badgeLayer.hidden && badgeLayer.contents != nil &&
		    badgePixels != NULL && badgeAlpha > 0,
		    "MAK4TaskButton badge layer becomes visible with GPU texture contents");
		free(badgePixels);
		[appletWin close];

		check_section("MAK4AXMenuView GPU layers");
		MAK4AXMenuView *menuView = [[MAK4AXMenuView alloc]
		    initWithFrame:NSMakeRect(0, 0, 300, 32)];
		menuView.foreground = [NSColor colorWithSRGBRed:1.0 green:1.0 blue:1.0 alpha:1.0];
		menuView.highlightedText = [NSColor colorWithSRGBRed:0.1 green:0.5 blue:1.0 alpha:1.0];
		NSWindow *menuWin = offscreenWindow(menuView);
		NSArray *titles = @[
			@{@"x": @0, @"width": @60, @"title": @"File", @"enabled": @YES},
			@{@"x": @60, @"width": @60, @"title": @"Edit", @"enabled": @NO},
		];
		[menuView showOwnerTitles:titles port:@"test.port" window:1 open:-1 offset:0];
		flushView(menuView);

		check_that(menuView.wantsLayer && menuView.wantsUpdateLayer,
		    "MAK4AXMenuView opts into layer-backed updateLayer");
		check_that(menuView.layer.sublayers.count == 2,
		    "MAK4AXMenuView maintains one CALayer per menu item");
		CALayer *fileLayer = menuView.layer.sublayers.count >= 1 ?
		    menuView.layer.sublayers[0] : nil;
		CALayer *editLayer = menuView.layer.sublayers.count >= 2 ?
		    menuView.layer.sublayers[1] : nil;
		id normalMenuContents = fileLayer.contents;
		check_that(fileLayer && editLayer && fileLayer.opacity == 1.0f &&
		    fabsf(editLayer.opacity - 0.45f) < 0.01f && normalMenuContents != nil,
		    "MAK4AXMenuView sets disabled item opacity and builds normal glyph layer");

		size_t menuAlpha = 0;
		unsigned char *menuPixels = renderLayerPixels(menuView.layer, 600, 64, 2.0,
		    &menuAlpha);
		check_that(menuPixels != NULL && menuAlpha > 0,
		    "MAK4AXMenuView CALayer renders non-empty text pixels");

		[menuView showOwnerTitles:titles port:@"test.port" window:1 open:0 offset:0];
		flushView(menuView);
		size_t menuOpenAlpha = 0;
		unsigned char *menuOpenPixels = renderLayerPixels(menuView.layer, 600, 64, 2.0,
		    &menuOpenAlpha);
		check_that(fileLayer.contents != nil && fileLayer.contents != normalMenuContents &&
		    menuOpenPixels != NULL && menuPixels != NULL &&
		    memcmp(menuPixels, menuOpenPixels, 600 * 64 * 4) != 0,
		    "MAK4AXMenuView swaps highlighted glyph texture when menu item opens");
		free(menuPixels);
		free(menuOpenPixels);
		[menuWin close];

		check_section("MAK4PanelPreview and MAK4PanelClockView GPU layers");
		MAK4PanelPreview *preview = [[MAK4PanelPreview alloc]
		    initWithRoot:root model:model];
		preview.renderingScale = 2;
		preview.frame = NSMakeRect(0, 0, 800, 48);
		NSWindow *previewWin = offscreenWindow(preview);
		flushView(preview);

		NSView *clockView = findSubviewOfClass(preview, clockViewClass);
		check_that(clockView != nil && clockView.wantsLayer && clockView.wantsUpdateLayer,
		    "MAK4PanelClockView exists and opts into layer-backed updateLayer");
		check_that(clockView.layer.contents != nil,
		    "MAK4PanelClockView populates CALayer contents");
		size_t clockW = (size_t)lround(fmax(1.0, NSWidth(clockView.bounds)) * 2);
		size_t clockH = (size_t)lround(fmax(1.0, NSHeight(clockView.bounds)) * 2);
		size_t clockAlpha = 0;
		unsigned char *clockPixels = renderLayerPixels(clockView.layer, clockW, clockH, 2.0,
		    &clockAlpha);
		check_that(clockPixels != NULL && clockAlpha > 0,
		    "MAK4PanelClockView CALayer renders non-empty clock pixels");
		free(clockPixels);

		check_that(preview.wantsLayer && preview.wantsUpdateLayer &&
		    preview.layer.contents != nil,
		    "Attached MAK4PanelPreview populates root layer background texture");
		size_t attachedAlpha = 0;
		unsigned char *attachedPixels = renderLayerPixels(preview.layer, 1600, 96, 2.0,
		    &attachedAlpha);
		check_that(attachedPixels != NULL && attachedAlpha > 0,
		    "Attached MAK4PanelPreview CALayer renders non-empty pixels");
		free(attachedPixels);

		preview.surfaceConfiguration = @{@"floating": @YES, @"floatingness": @(1.0)};
		flushView(preview);
		CALayer *bgSub = preview.layer.sublayers.firstObject;
		size_t floatingAlpha = 0;
		unsigned char *floatingPixels = renderLayerPixels(preview.layer, 1600, 96, 2.0,
		    &floatingAlpha);
		check_that(preview.layer.contents == nil && bgSub != nil && !bgSub.hidden &&
		    bgSub.contents != nil && floatingPixels != NULL && floatingAlpha > 0,
		    "Floating MAK4PanelPreview uses inset background sublayer with GPU texture");
		free(floatingPixels);

		preview.drawsBackground = NO;
		flushView(preview);
		check_that(preview.layer.contents == nil && (bgSub == nil || bgSub.hidden) &&
		    clockView.layer.contents != nil,
		    "MAK4PanelPreview clears background layer when drawsBackground=NO while keeping clock");
		[previewWin close];

		check_section("MAK4RemoteSurfaceView GPU layers");
		IOSurfaceRef surf = mak4_status_pixels_create(44, 48);
		check_that(surf != NULL, "IOSurface allocation succeeds");
		if (surf) {
			IOSurfaceLock(surf, 0, NULL);
			memset(IOSurfaceGetBaseAddress(surf), 0xff,
			    IOSurfaceGetHeight(surf) * IOSurfaceGetBytesPerRow(surf));
			IOSurfaceUnlock(surf, 0, NULL);
		}
		MAK4RemoteSurfaceView *remote = [[MAK4RemoteSurfaceView alloc]
		    initWithFrame:NSMakeRect(0, 0, 22, 24)];
		[remote configureTrayItem:@{@"raster": @YES, @"scale": @2, @"pid": @1, @"window": @1}
		                   pixels:(__bridge id)surf];
		if (surf)
			CFRelease(surf);
		NSWindow *remoteWin = offscreenWindow(remote);
		flushView(remote);
		size_t remoteAlpha = 0;
		unsigned char *remotePixels = renderLayerPixels(remote.layer, 44, 48, 2.0,
		    &remoteAlpha);
		check_that(remote.wantsLayer && remote.wantsUpdateLayer &&
		    remote.layer.contents != nil && remotePixels != NULL && remoteAlpha > 0,
		    "MAK4RemoteSurfaceView renders IOSurface contents cleanly through CALayer");
		free(remotePixels);
		[remoteWin close];

		return check_finish("Panel GPU layers");
	} @catch (NSException *e) {
		fprintf(stderr, "Uncaught exception in panel-gpu-test (%s): %s\n",
		    e.name.UTF8String ?: "NSException", e.reason.UTF8String ?: "unknown");
		return 1;
	} }
}
