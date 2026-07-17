#pragma once
#include "../menubar/remote-surface.hpp"

// A panel slot for an owner's item. A source window draws itself at the slot and
// takes its own clicks, so the view only holds the slot's geometry. A raster item
// has no window: the view shows its pixels and sends the slot's input to the owner,
// which delivers it to the item's own view (status.mm remote-input).
@interface MAK4RemoteSurfaceView : NSView
@property(nonatomic) pid_t owner;
@property(nonatomic) NSInteger sourceWindow;
@property(nonatomic,copy) NSString *port;
@property(nonatomic,strong) id pixels;
@property(nonatomic) CGFloat pixelsScale;
@property(nonatomic) BOOL raster;
@end
@implementation MAK4RemoteSurfaceView
@synthesize pixels=_pixels,raster=_raster;
- (void)setPixels:(id)pixels {
 if(_pixels==pixels)return;
 _pixels=pixels;
 if(pixels)self.wantsLayer=YES;
 self.layer.contents=pixels;
 self.layer.contentsGravity=kCAGravityResize;
 self.layer.contentsScale=self.pixelsScale>0?self.pixelsScale:1;
}
- (void)setRaster:(BOOL)raster {
 if(_raster==raster)return;
 _raster=raster;[self updateTrackingAreas];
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
 remoteSurface::command(self.port,"remote-input",[NSString stringWithFormat:@"%ld %lu %.3f %.3f %.6f %.3f",
  (long)self.sourceWindow,(unsigned long)event.type,point.x,point.y,event.timestamp,delta]);
}
- (void)mouseDown:(NSEvent *)event {[self forward:event];}
- (void)mouseUp:(NSEvent *)event {[self forward:event];}
- (void)rightMouseDown:(NSEvent *)event {[self forward:event];}
- (void)rightMouseUp:(NSEvent *)event {[self forward:event];}
- (void)scrollWheel:(NSEvent *)event {[self forward:event];}
- (void)mouseEntered:(NSEvent *)event {[self forward:event];}
- (void)mouseExited:(NSEvent *)event {[self forward:event];}
@end
