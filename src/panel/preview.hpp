#pragma once
#import "task-applet.hpp"
// Interactive test host for the real task and clock components. Native desktop
// surfaces and services remain intact. The host owns no persistent settings.
@interface MAK4PanelPreview : NSView
- (instancetype)initWithRoot:(NSString *)root model:(MAK4DockItems *)model;
@property(nonatomic,readonly) MAK4TaskApplet *taskApplet;
@property(nonatomic) CGFloat renderingScale; // 0 follows display; 1/2 force artwork resolution.
@property(nonatomic,readonly) BOOL contentFits;
- (void)start;
- (void)stop;
@end
int runPanelPreview(NSString *root,int height,double duration=0);
