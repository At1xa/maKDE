#import <Carbon/Carbon.h>
#import <QuartzCore/QuartzCore.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "../menubar/remote.h"
#include "../menubar/popup-anchor.h"
#include "remote-view.h"
#include "tray-applets.h"
#include "tray-expander.h"

@implementation MAK4RemoteSurfaceView {
	TrayCell *_cell;
}

@synthesize pixels = _pixels, pixelsScale = _pixelsScale, raster = _raster,
    interactive = _interactive, applet = _applet;

- (instancetype)initWithFrame:(NSRect)frame {
	if ((self = [super initWithFrame:frame])) {
		self.wantsLayer = YES;
		self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawOnSetNeedsDisplay;
	}
	return self;
}

- (BOOL)isOpaque { return NO; }
- (BOOL)wantsUpdateLayer { return YES; }
- (void)updateLayer {}

NSString *mak4_panel_tray_applet(NSDictionary *item) {
	NSString *applet = item[@"applet"];
	if (![applet isKindOfClass:NSString.class]) return nil;
	return tray_applets_known(applet.UTF8String) || [item[@"icon"] isKindOfClass:NSString.class] ? applet : nil;
}

static NSString *optStr(id v) { return [v isKindOfClass:NSString.class] ? v : nil; }

- (void)configureTrayItem:(NSDictionary *)item pixels:(id)pixels {
	self.owner = [item[@"pid"] intValue];
	self.sourceWindow = [item[@"window"] integerValue];
	self.port = optStr(item[@"port"]);
	self.pixelsScale = [item[@"scale"] doubleValue];
	self.raster = [item[@"raster"] boolValue];
	self.interactive = [item[@"interactive"] boolValue];
	self.applet = mak4_panel_tray_applet(item);
	self.appletIcon = self.applet ? optStr(item[@"icon"]) : nil;
	if (self.applet && tray_applets_known(self.applet.UTF8String) && ![self.applet isEqual:@"controlcenter"])
		self.appletIcon = nil;
	self.appletLabel = self.appletIcon ? optStr(item[@"label"]) : nil;
	self.pixels = self.raster && !self.applet ? pixels : nil;
	mak4_tray_accessibility_metadata(self, item);
}

- (void)dealloc { tray_cell_free(_cell); }

- (void)forgetCell {
	tray_cell_free(_cell); _cell = NULL;
	tray_expander_clear((__bridge void *)self.layer);
	if (!_pixels) self.layer.contents = nil;
}

- (void)setPixels:(id)pixels {
	if (_pixels == pixels) return;
	_pixels = pixels;
	[self forgetCell];
	if (pixels) self.wantsLayer = YES;
	self.layer.contents = pixels;
	self.layer.contentsGravity = kCAGravityCenter;
	self.layer.contentsScale = self.pixelsScale > 0 ? self.pixelsScale : 1;
}

- (void)setPixelsScale:(CGFloat)scale {
	if (_pixelsScale == scale) return;
	_pixelsScale = scale;
	if (_pixels && !self.applet) self.layer.contentsScale = scale > 0 ? scale : 1;
}

- (void)setApplet:(NSString *)applet {
	if (_applet == applet || [_applet isEqual:applet]) return;
	_applet = [applet copy];
	[self forgetCell];
}

- (const char *)appletShown {
	if ([self.applet isEqual:@"controlcenter"])
		return [self.appletIcon isEqual:@"arrow-up"] ? "arrow-up" : "arrow-down";
	return _cell ? tray_cell_icon(_cell) : (self.appletIcon ? self.appletIcon.UTF8String : "");
}

- (BOOL)hasAppletLayer {
	return self.applet && (self.layer.contents ||
	    ([self.applet isEqual:@"controlcenter"] && self.layer.sublayers.count));
}

- (void)drawApplet {
	CGFloat scale;
	CGImageRef image;
	if (!self.applet || NSIsEmptyRect(self.bounds)) return;
	scale = self.window.backingScaleFactor > 0 ? self.window.backingScaleFactor :
	    (self.pixelsScale > 0 ? self.pixelsScale : 1);
	if ([self.applet isEqual:@"controlcenter"]) {
		self.wantsLayer = YES;
		if (self.layer.contents) self.layer.contents = nil;
		tray_expander_show((__bridge void *)self.layer, NSWidth(self.bounds), NSHeight(self.bounds),
		    scale, [self.appletIcon isEqual:@"arrow-up"], self.appletHovered);
		return;
	}
	if (!_cell && !(_cell = tray_cell_new())) return;
	image = tray_cell_draw(_cell, self.applet.UTF8String, self.appletIcon.UTF8String,
	    self.appletLabel.UTF8String, NSWidth(self.bounds), NSHeight(self.bounds),
	    scale, self.appletHovered, self.appletColor.CGColor);
	if (!image) return;
	self.wantsLayer = YES;
	self.layer.contents = (__bridge id)image;
	self.layer.contentsGravity = kCAGravityResize;
	self.layer.contentsScale = scale;
	CGImageRelease(image);
}

- (BOOL)takesInput { return self.raster || self.interactive; }
- (BOOL)localKeyboard { return !self.port.length && [self.applet isEqual:@"keyboard"]; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)acceptsFirstResponder { return self.takesInput; }
- (NSView *)hitTest:(NSPoint)point { return self.takesInput && NSPointInRect(point, self.frame) ? self : nil; }

- (void)selectInputSource:(NSMenuItem *)item {
	TISSelectInputSource((__bridge TISInputSourceRef)item.representedObject);
}

- (BOOL)showInputSources {
	@try {
		NSDictionary *filter = @{
		    (__bridge NSString *)kTISPropertyInputSourceCategory: (__bridge NSString *)kTISCategoryKeyboardInputSource,
		    (__bridge NSString *)kTISPropertyInputSourceIsSelectCapable: @YES
		};
		NSArray *sources = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)filter, false));
		id current = CFBridgingRelease(TISCopyCurrentKeyboardInputSource());
		NSMenu *menu;
		NSRect slot;
		if (!sources.count || !self.window.screen || !self.popupEdge) return NO;
		menu = [NSMenu new];
		for (id source in sources) {
			NSString *title = (__bridge NSString *)TISGetInputSourceProperty(
			    (__bridge TISInputSourceRef)source, kTISPropertyLocalizedName);
			NSMenuItem *item;
			if (!title.length) continue;
			item = [menu addItemWithTitle:title action:@selector(selectInputSource:) keyEquivalent:@""];
			item.target = self;
			item.representedObject = source;
			item.state = [source isEqual:current] ? NSControlStateValueOn : NSControlStateValueOff;
		}
		if (!menu.numberOfItems) return NO;
		slot = [self.window convertRectToScreen:[self convertRect:self.bounds toView:nil]];
		mak4_popup_menu_prepare(menu);
		return mak4_popup_menu_present(menu,
		    NSMidX(slot) - menu.size.width / 2, self.popupEdge(),
		    NSMidY(slot) >= NSMidY(self.window.screen.frame)) != 0;
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (showInputSources): %s\n",
		    error.reason.UTF8String ?: "unknown");
		return NO;
	}
}

- (void)updateInput {
	__weak MAK4RemoteSurfaceView *weak = self;
	[self updateTrackingAreas];
	if (self.takesInput) {
		self.trayPress = ^BOOL {
			MAK4RemoteSurfaceView *v = weak;
			if (v.localKeyboard) return [v showInputSources];
			return v && [v sendStatusCommand:"remote-ax" argument:[@(v.sourceWindow) stringValue]];
		};
		self.trayControlRequest = ^BOOL(NSString *identity) {
			MAK4RemoteSurfaceView *v = weak;
			return v && [v sendStatusCommand:"remote-ax"
			    argument:mak4_tray_accessibility_command(v.sourceWindow, identity)];
		};
	} else { self.trayPress = nil; self.trayControlRequest = nil; }
}

- (void)setRaster:(BOOL)raster { if (_raster != raster) { _raster = raster; [self updateInput]; } }
- (void)setInteractive:(BOOL)interactive { if (_interactive != interactive) { _interactive = interactive; [self updateInput]; } }

- (void)updateTrackingAreas {
	for (NSTrackingArea *area in self.trackingAreas)
		if (area.owner == self) [self removeTrackingArea:area];
	if (self.takesInput)
		[self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
		    options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
		        NSTrackingActiveAlways | NSTrackingInVisibleRect owner:self userInfo:nil]];
	[super updateTrackingAreas];
}

static NSString *hex_characters(NSEvent *event) {
	NSData *utf8;
	const unsigned char *bytes;
	NSUInteger n;
	char buffer[129];
	if ((event.type != NSEventTypeKeyDown && event.type != NSEventTypeKeyUp) || !event.characters.length) return @"-";
	utf8 = [event.characters dataUsingEncoding:NSUTF8StringEncoding];
	if (!utf8.length) return @"-";
	bytes = utf8.bytes;
	n = utf8.length > 64 ? 64 : utf8.length;
	for (NSUInteger i = 0; i < n; i++) snprintf(buffer + i * 2, 3, "%02x", bytes[i]);
	return @(buffer);
}

- (void)forward:(NSEvent *)event {
	@try {
		NSPoint point;
		double deltaY = 0, deltaX = 0;
		long clicks = 1, button = 0;
		unsigned keycode = 0;
		if (!self.takesInput) return;
		point = [self convertPoint:event.locationInWindow fromView:nil];
		if (self.localKeyboard) {
			if (event.type == NSEventTypeLeftMouseUp && NSPointInRect(point, self.bounds)) [self showInputSources];
			return;
		}
		switch (event.type) {
		case NSEventTypeScrollWheel:
			deltaY = event.hasPreciseScrollingDeltas ? event.scrollingDeltaY : event.deltaY;
			deltaX = event.hasPreciseScrollingDeltas ? event.scrollingDeltaX : event.deltaX;
			break;
		case NSEventTypeLeftMouseDown: case NSEventTypeLeftMouseUp:
		case NSEventTypeRightMouseDown: case NSEventTypeRightMouseUp:
		case NSEventTypeOtherMouseDown: case NSEventTypeOtherMouseUp:
			clicks = (long)event.clickCount; button = (long)event.buttonNumber; break;
		case NSEventTypeLeftMouseDragged: case NSEventTypeRightMouseDragged: case NSEventTypeOtherMouseDragged:
			button = (long)event.buttonNumber; break;
		case NSEventTypeKeyDown: case NSEventTypeKeyUp: case NSEventTypeFlagsChanged:
			keycode = (unsigned)event.keyCode; break;
		default: break;
		}
		[self sendStatusCommand:"remote-input"
		    argument:[NSString stringWithFormat:@"%ld %lu %.3f %.3f %.6f %.3f %.3f %ld %ld %lu %u %@",
		        (long)self.sourceWindow, (unsigned long)event.type, point.x, point.y,
		        event.timestamp, deltaY, deltaX, clicks, button,
		        (unsigned long)event.modifierFlags, keycode, hex_characters(event)]];
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (remote forward): %s\n",
		    error.reason.UTF8String ?: "unknown");
	}
}

- (BOOL)sendStatusCommand:(const char *)verb argument:(NSString *)argument {
	return self.statusCommand ? self.statusCommand(verb, argument) :
	    mak4_remote_command(self.port, verb, argument) != 0;
}

#define FORWARD(sel) - (void)sel:(NSEvent *)event { [self forward:event]; }
FORWARD(mouseDown) FORWARD(mouseUp) FORWARD(mouseDragged) FORWARD(mouseMoved)
FORWARD(rightMouseDown) FORWARD(rightMouseUp) FORWARD(rightMouseDragged)
FORWARD(otherMouseDown) FORWARD(otherMouseUp) FORWARD(otherMouseDragged)
FORWARD(scrollWheel) FORWARD(keyDown) FORWARD(keyUp) FORWARD(flagsChanged)

- (void)hoverChanged:(BOOL)hovered event:(NSEvent *)event {
	if (self.applet) { self.appletHovered = hovered; [self drawApplet]; }
	[self forward:event];
}
- (void)mouseEntered:(NSEvent *)event { [self hoverChanged:YES event:event]; }
- (void)mouseExited:(NSEvent *)event { [self hoverChanged:NO event:event]; }
@end
