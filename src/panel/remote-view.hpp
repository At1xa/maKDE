#pragma once
#include "../menubar/remote-surface.hpp"

// A panel slot for an owner's source window. The source draws itself at the slot and
// takes its own clicks, so this view only holds the slot's geometry.
@interface MAK4RemoteSurfaceView : NSView
@property(nonatomic) pid_t owner;
@property(nonatomic) NSInteger sourceWindow;
@property(nonatomic) uint32_t contextId;
@property(nonatomic,copy) NSString *port;
@end
@implementation MAK4RemoteSurfaceView
- (NSView *)hitTest:(NSPoint)point {(void)point;return nil;}
@end
