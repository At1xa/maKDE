#pragma once
#include "../menubar/remote-surface.hpp"
#include "tray-applets.h"
#include "tray-expander.h"
#include "tray-accessibility.h"

// A panel slot for an owner's item. A source window draws itself at the slot and
// takes its own clicks, so the view only holds the slot's geometry. A raster item
// has no window: the view shows its pixels and sends the slot's input to the owner,
// which delivers it to the item's own view (status.mm remote-input).
@interface MAK4RemoteSurfaceView : MAK4TrayAccessibleView
@property(nonatomic) pid_t owner;
@property(nonatomic) NSInteger sourceWindow;
@property(nonatomic,copy) NSString *port;
@property(nonatomic,copy) BOOL (^statusCommand)(const char *,NSString *);
- (BOOL)sendStatusCommand:(const char *)verb argument:(NSString *)argument;
@property(nonatomic,strong) id pixels;
@property(nonatomic) CGFloat pixelsScale;
@property(nonatomic) BOOL raster;
// A system applet the panel draws (tray-applets.c) instead of the owner's pixels:
// from the panel's own state, or from appletIcon and appletLabel the owner sends.
@property(nonatomic,copy) NSString *applet;
@property(nonatomic,copy) NSString *appletIcon;
@property(nonatomic,copy) NSString *appletLabel;
@property(nonatomic,strong) NSColor *appletColor;
@property(nonatomic) BOOL appletHovered;
@property(nonatomic,readonly) const char *appletShown;
- (void)drawApplet;
@end
@implementation MAK4RemoteSurfaceView {
 TrayCell *_cell;
}
@synthesize pixels=_pixels,pixelsScale=_pixelsScale,raster=_raster,applet=_applet;
- (void)dealloc {tray_cell_free(_cell);}
// Whatever replaces the layer's contents makes the next applet draw a full one.
- (void)forgetCell {tray_cell_free(_cell);_cell=NULL;tray_expander_clear((__bridge void *)self.layer);}
- (void)setPixels:(id)pixels {
 if(_pixels==pixels)return;
 _pixels=pixels;[self forgetCell];
 if(pixels)self.wantsLayer=YES;
 self.layer.contents=pixels;
 // Owners render the whole cell; one rendered before its cell arrived stays unscaled.
 self.layer.contentsGravity=kCAGravityCenter;
 self.layer.contentsScale=self.pixelsScale>0?self.pixelsScale:1;
}
- (void)setPixelsScale:(CGFloat)scale {
 if(_pixelsScale==scale)return;
 _pixelsScale=scale;
 if(_pixels && !self.applet)self.layer.contentsScale=scale>0?scale:1;
}
- (void)setApplet:(NSString *)applet {
 if(_applet==applet || [_applet isEqual:applet])return;
 _applet=[applet copy];[self forgetCell];
}
- (const char *)appletShown {return _cell?tray_cell_icon(_cell):self.appletIcon?self.appletIcon.UTF8String:"";}
// Renders only when the cell would differ from the one shown.
- (void)drawApplet {
 if(!self.applet || NSIsEmptyRect(self.bounds))return;
 CGFloat scale=self.window.backingScaleFactor ?: self.pixelsScale ?: 1;
 // The expander animates its two arrows in sublayers (tray-expander.m).
 if([self.applet isEqual:@"controlcenter"]){
  self.wantsLayer=YES;if(self.layer.contents)self.layer.contents=nil;
  tray_expander_show((__bridge void *)self.layer,NSWidth(self.bounds),NSHeight(self.bounds),scale,[self.appletIcon isEqual:@"arrow-up"],self.appletHovered);
  return;
 }
 if(!_cell && !(_cell=tray_cell_new()))return;
 CGImageRef image=tray_cell_draw(_cell,self.applet.UTF8String,self.appletIcon.UTF8String,self.appletLabel.UTF8String,
  NSWidth(self.bounds),NSHeight(self.bounds),scale,self.appletHovered,self.appletColor.CGColor);
 if(!image)return;
 self.wantsLayer=YES;
 self.layer.contents=(__bridge id)image;self.layer.contentsGravity=kCAGravityResize;self.layer.contentsScale=scale;
 CGImageRelease(image);
}
- (void)setRaster:(BOOL)raster {
 if(_raster==raster)return;
 _raster=raster;[self updateTrackingAreas];
 __weak MAK4RemoteSurfaceView *weak=self;
 if(raster)self.trayPress=^BOOL{MAK4RemoteSurfaceView *view=weak;return view && [view sendStatusCommand:"remote-ax" argument:[@(view.sourceWindow) stringValue]];};
 else self.trayPress=nil;
 if(raster)self.trayControlPress=^BOOL(NSString *identity){MAK4RemoteSurfaceView *view=weak;return view && [view sendStatusCommand:"remote-ax" argument:mak4_tray_accessibility_command(view.sourceWindow,identity)];};
 else self.trayControlPress=nil;
}
- (NSView *)hitTest:(NSPoint)point {return self.raster && NSPointInRect(point,self.frame)?self:nil;}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {(void)event;return YES;}
- (void)updateTrackingAreas {
 for(NSTrackingArea *area in self.trackingAreas)if(area.owner==self)[self removeTrackingArea:area];
 if(self.raster)[self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways|NSTrackingInVisibleRect owner:self userInfo:nil]];
 [super updateTrackingAreas];
}
// "WINDOW TYPE X Y TIMESTAMP DELTA": view points, the owner judges the event's own time.
- (void)forward:(NSEvent *)event {
 if(!self.raster)return;
 NSPoint point=[self convertPoint:event.locationInWindow fromView:nil];
 double delta=event.type==NSEventTypeScrollWheel?event.deltaY:0;
 [self sendStatusCommand:"remote-input" argument:[NSString stringWithFormat:@"%ld %lu %.3f %.3f %.6f %.3f",
  (long)self.sourceWindow,(unsigned long)event.type,point.x,point.y,event.timestamp,delta]];
}
- (BOOL)sendStatusCommand:(const char *)verb argument:(NSString *)argument {
 return self.statusCommand?self.statusCommand(verb,argument):remoteSurface::command(self.port,verb,argument);
}
- (void)mouseDown:(NSEvent *)event {[self forward:event];}
- (void)mouseUp:(NSEvent *)event {[self forward:event];}
- (void)rightMouseDown:(NSEvent *)event {[self forward:event];}
- (void)rightMouseUp:(NSEvent *)event {[self forward:event];}
- (void)scrollWheel:(NSEvent *)event {[self forward:event];}
- (void)mouseEntered:(NSEvent *)event {if(self.applet){self.appletHovered=YES;[self drawApplet];}[self forward:event];}
- (void)mouseExited:(NSEvent *)event {if(self.applet){self.appletHovered=NO;[self drawApplet];}[self forward:event];}
@end
