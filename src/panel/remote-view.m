#import <QuartzCore/QuartzCore.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "../menubar/remote.h"
#include "remote-view.h"
#include "tray-applets.h"
#include "tray-expander.h"

@implementation MAK4RemoteSurfaceView {
	TrayCell *_cell;
}

@synthesize pixels = _pixels, pixelsScale = _pixelsScale, raster = _raster,
    applet = _applet;

- (void)dealloc
{
	tray_cell_free(_cell);
}

/* Whatever replaces the layer's contents makes the next applet draw full. */
- (void)forgetCell
{
	tray_cell_free(_cell);
	_cell = NULL;
	tray_expander_clear((__bridge void *)self.layer);
}

- (void)setPixels:(id)pixels
{
	if (_pixels == pixels)
		return;
	_pixels = pixels;
	[self forgetCell];
	if (pixels)
		self.wantsLayer = YES;
	self.layer.contents = pixels;
	/* Owners render the whole cell; an early frame stays unscaled. */
	self.layer.contentsGravity = kCAGravityCenter;
	self.layer.contentsScale = self.pixelsScale > 0 ? self.pixelsScale : 1;
}

- (void)setPixelsScale:(CGFloat)scale
{
	if (_pixelsScale == scale)
		return;
	_pixelsScale = scale;
	if (_pixels && !self.applet)
		self.layer.contentsScale = scale > 0 ? scale : 1;
}

- (void)setApplet:(NSString *)applet
{
	if (_applet == applet || [_applet isEqual:applet])
		return;
	_applet = [applet copy];
	[self forgetCell];
}

- (const char *)appletShown
{
	return _cell ? tray_cell_icon(_cell) :
	    self.appletIcon ? self.appletIcon.UTF8String : "";
}

/* Renders only when the cell would differ from the one shown. */
- (void)drawApplet
{
	CGFloat scale;
	CGImageRef image;

	if (!self.applet || NSIsEmptyRect(self.bounds))
		return;
	scale = self.window.backingScaleFactor ?: self.pixelsScale ?: 1;
	/* The expander animates its two arrows in sublayers. */
	if ([self.applet isEqual:@"controlcenter"]) {
		self.wantsLayer = YES;
		if (self.layer.contents)
			self.layer.contents = nil;
		tray_expander_show((__bridge void *)self.layer,
		    NSWidth(self.bounds), NSHeight(self.bounds), scale,
		    [self.appletIcon isEqual:@"arrow-up"], self.appletHovered);
		return;
	}
	if (!_cell && !(_cell = tray_cell_new()))
		return;
	image = tray_cell_draw(_cell, self.applet.UTF8String,
	    self.appletIcon.UTF8String, self.appletLabel.UTF8String,
	    NSWidth(self.bounds), NSHeight(self.bounds), scale,
	    self.appletHovered, self.appletColor.CGColor);
	if (!image)
		return;
	self.wantsLayer = YES;
	self.layer.contents = (__bridge id)image;
	self.layer.contentsGravity = kCAGravityResize;
	self.layer.contentsScale = scale;
	CGImageRelease(image);
}

- (void)setRaster:(BOOL)raster
{
	__weak MAK4RemoteSurfaceView *weak = self;

	if (_raster == raster)
		return;
	_raster = raster;
	[self updateTrackingAreas];
	if (raster) {
		self.trayPress = ^BOOL {
			MAK4RemoteSurfaceView *view = weak;

			return view && [view sendStatusCommand:"remote-ax"
			    argument:[@(view.sourceWindow) stringValue]];
		};
		self.trayControlRequest = ^BOOL(NSString *identity) {
			MAK4RemoteSurfaceView *view = weak;

			return view && [view sendStatusCommand:"remote-ax"
			    argument:mak4_tray_accessibility_command(
			    view.sourceWindow, identity)];
		};
	} else {
		self.trayPress = nil;
		self.trayControlRequest = nil;
	}
}

- (NSView *)hitTest:(NSPoint)point
{
	return self.raster && NSPointInRect(point, self.frame) ? self : nil;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
	(void)event;
	return YES;
}

- (void)updateTrackingAreas
{
	for (NSTrackingArea *area in self.trackingAreas)
		if (area.owner == self)
			[self removeTrackingArea:area];
	if (self.raster) {
		NSTrackingArea *area = [[NSTrackingArea alloc]
		    initWithRect:NSZeroRect
		    options:NSTrackingMouseEnteredAndExited |
		        NSTrackingMouseMoved | NSTrackingActiveAlways |
		        NSTrackingInVisibleRect
		    owner:self userInfo:nil];

		[self addTrackingArea:area];
	}
	[super updateTrackingAreas];
}

/*
 * Extended input packet:
 * "WINDOW TYPE X Y TIMESTAMP DELTAY DELTAX CLICKS BUTTON FLAGS KEYCODE CHARS"
 */
static NSString *
hex_characters(NSEvent *event)
{
	NSString *text;
	NSData *utf8;
	const unsigned char *bytes;
	char buffer[129];
	NSUInteger i, n;

	if (event.type != NSEventTypeKeyDown && event.type != NSEventTypeKeyUp)
		return @"-";
	text = event.characters;
	if (!text.length)
		return @"-";
	utf8 = [text dataUsingEncoding:NSUTF8StringEncoding];
	if (!utf8.length)
		return @"-";
	bytes = utf8.bytes;
	n = utf8.length > 64 ? 64 : utf8.length;
	for (i = 0; i < n; i++)
		snprintf(buffer + i * 2, 3, "%02x", bytes[i]);
	return @(buffer);
}

- (BOOL)acceptsFirstResponder
{
	return self.raster;
}

- (void)forward:(NSEvent *)event
{
	NSPoint point;
	double deltaY = 0, deltaX = 0;
	long clicks = 1, button = 0;
	unsigned long flags;
	unsigned keycode = 0;
	NSString *chars;

	if (!self.raster)
		return;
	point = [self convertPoint:event.locationInWindow fromView:nil];
	flags = (unsigned long)event.modifierFlags;
	switch (event.type) {
	case NSEventTypeScrollWheel:
		deltaY = event.hasPreciseScrollingDeltas ?
		    event.scrollingDeltaY : event.deltaY;
		deltaX = event.hasPreciseScrollingDeltas ?
		    event.scrollingDeltaX : event.deltaX;
		break;
	case NSEventTypeLeftMouseDown:
	case NSEventTypeLeftMouseUp:
	case NSEventTypeRightMouseDown:
	case NSEventTypeRightMouseUp:
	case NSEventTypeOtherMouseDown:
	case NSEventTypeOtherMouseUp:
		clicks = (long)event.clickCount;
		button = (long)event.buttonNumber;
		break;
	case NSEventTypeLeftMouseDragged:
	case NSEventTypeRightMouseDragged:
	case NSEventTypeOtherMouseDragged:
		button = (long)event.buttonNumber;
		break;
	case NSEventTypeKeyDown:
	case NSEventTypeKeyUp:
	case NSEventTypeFlagsChanged:
		keycode = (unsigned)event.keyCode;
		break;
	default:
		break;
	}
	chars = hex_characters(event);
	[self sendStatusCommand:"remote-input"
	    argument:[NSString stringWithFormat:
	    @"%ld %lu %.3f %.3f %.6f %.3f %.3f %ld %ld %lu %u %@",
	    (long)self.sourceWindow, (unsigned long)event.type, point.x,
	    point.y, event.timestamp, deltaY, deltaX, clicks, button, flags,
	    keycode, chars]];
}

- (BOOL)sendStatusCommand:(const char *)verb argument:(NSString *)argument
{
	return self.statusCommand ? self.statusCommand(verb, argument) :
	    mak4_remote_command(self.port, verb, argument) != 0;
}

- (void)mouseDown:(NSEvent *)event { [self forward:event]; }
- (void)mouseUp:(NSEvent *)event { [self forward:event]; }
- (void)mouseDragged:(NSEvent *)event { [self forward:event]; }
- (void)mouseMoved:(NSEvent *)event { [self forward:event]; }
- (void)rightMouseDown:(NSEvent *)event { [self forward:event]; }
- (void)rightMouseUp:(NSEvent *)event { [self forward:event]; }
- (void)rightMouseDragged:(NSEvent *)event { [self forward:event]; }
- (void)otherMouseDown:(NSEvent *)event { [self forward:event]; }
- (void)otherMouseUp:(NSEvent *)event { [self forward:event]; }
- (void)otherMouseDragged:(NSEvent *)event { [self forward:event]; }
- (void)scrollWheel:(NSEvent *)event { [self forward:event]; }
- (void)keyDown:(NSEvent *)event { [self forward:event]; }
- (void)keyUp:(NSEvent *)event { [self forward:event]; }
- (void)flagsChanged:(NSEvent *)event { [self forward:event]; }

- (void)mouseEntered:(NSEvent *)event
{
	if (self.applet) {
		self.appletHovered = YES;
		[self drawApplet];
	}
	[self forward:event];
}

- (void)mouseExited:(NSEvent *)event
{
	if (self.applet) {
		self.appletHovered = NO;
		[self drawApplet];
	}
	[self forward:event];
}

@end
