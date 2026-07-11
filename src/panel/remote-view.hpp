#pragma once
#include "../menubar/remote-surface.hpp"

// The panel's live copy of an owner's source window. WindowServer gives clicks to the
// source window itself at its slot (server-input.hpp), so this view takes none.
@interface MAK4RemoteSurfaceView : NSView
@property(nonatomic) pid_t owner;
@property(nonatomic) NSInteger sourceWindow;
@property(nonatomic) uint32_t contextId;
@property(nonatomic,copy) NSString *port;
@end
@implementation MAK4RemoteSurfaceView
- (NSView *)hitTest:(NSPoint)point {(void)point;return nil;}
- (void)setContextId:(uint32_t)value {
    if(_contextId==value)return;_contextId=value;
    self.wantsLayer=YES;
    CALayer *layer=[NSClassFromString(@"CALayerHost") layer];
    [layer setValue:@(value) forKey:@"contextId"];layer.frame=self.bounds;
    layer.autoresizingMask=kCALayerWidthSizable|kCALayerHeightSizable;
    self.layer.sublayers=@[layer];
}
@end
