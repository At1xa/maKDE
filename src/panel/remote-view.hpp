#pragma once
#include "../menubar/remote-surface.hpp"

@interface MAK4RemoteSurfaceView : NSView
@property(nonatomic) pid_t owner;
@property(nonatomic) NSInteger sourceWindow;
@property(nonatomic) uint32_t contextId;
@property(nonatomic,copy) NSString *port;
@property(nonatomic) NSRect hitRegion;
@property(nonatomic) BOOL limitsHitRegion;
@property(nonatomic) BOOL nativeInput;
@end
@implementation MAK4RemoteSurfaceView {
    NSTrackingArea *_tracking;
}
- (NSView *)hitTest:(NSPoint)point {
    if(self.hidden || self.nativeInput)return nil;
    NSPoint local=[self convertPoint:point fromView:self.superview];
    NSRect region=self.limitsHitRegion?self.hitRegion:self.bounds;
    return NSPointInRect(local,region)?self:nil;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {(void)event;return YES;}
- (void)setContextId:(uint32_t)value {
    if(_contextId==value)return;_contextId=value;
    self.wantsLayer=YES;
    CALayer *layer=[NSClassFromString(@"CALayerHost") layer];
    [layer setValue:@(value) forKey:@"contextId"];layer.frame=self.bounds;
    layer.autoresizingMask=kCALayerWidthSizable|kCALayerHeightSizable;
    self.layer.sublayers=@[layer];
}
- (void)forward:(NSEvent *)event {
    NSPoint point=[self convertPoint:event.locationInWindow fromView:nil];
    NSEventType type=event.type;
    BOOL boundary=type==NSEventTypeMouseEntered || type==NSEventTypeMouseExited;
    if(type==NSEventTypeMouseEntered)type=NSEventTypeMouseMoved;
    if(type==NSEventTypeMouseExited){type=NSEventTypeMouseMoved;point=NSMakePoint(-1,-1);}
    NSRect screen=[self.window convertRectToScreen:[self convertRect:self.bounds toView:nil]];
    remoteSurface::send(self.port,@{@"window":@(self.sourceWindow),@"type":@(type),
        @"x":@(point.x),@"y":@(point.y),@"flags":@(event.modifierFlags),@"time":@(event.timestamp),
        @"number":@(boundary?0:event.eventNumber),@"clicks":@(boundary?0:event.clickCount),@"pressure":@(boundary?0:event.pressure),
        @"frame":NSStringFromRect(screen)});
}
- (void)updateTrackingAreas {
    if(!_tracking){
        _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingInVisibleRect|NSTrackingActiveAlways|NSTrackingMouseEnteredAndExited|NSTrackingMouseMoved owner:self userInfo:nil];
        [self addTrackingArea:_tracking];
    }
    [super updateTrackingAreas];
}
- (void)mouseEntered:(NSEvent *)event {[self forward:event];}
- (void)mouseExited:(NSEvent *)event {[self forward:event];}
- (void)mouseMoved:(NSEvent *)event {[self forward:event];}
- (void)mouseDown:(NSEvent *)event {[self forward:event];}
- (void)mouseUp:(NSEvent *)event {[self forward:event];}
- (void)mouseDragged:(NSEvent *)event {[self forward:event];}
- (void)rightMouseDown:(NSEvent *)event {[self forward:event];}
- (void)rightMouseUp:(NSEvent *)event {[self forward:event];}
- (void)rightMouseDragged:(NSEvent *)event {[self forward:event];}
@end
