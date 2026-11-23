#pragma once
#import "task-applet.h"
// Interactive test host for the real task and clock components. Native desktop
// surfaces and services remain intact. The host owns no persistent settings.
@interface MAK4PanelPreview : NSView
- (instancetype)initWithRoot:(NSString *)root model:(MAK4DockItems *)model;
@property(nonatomic,readonly) MAK4TaskApplet *taskApplet;
@property(nonatomic) CGFloat renderingScale; // 0 follows display; 1/2 force artwork resolution.
@property(nonatomic,readonly) BOOL contentFits;
// Integrated panel: the clock is inert text; native status slots stay interactive. Thin hosts reuse
// the native panel background; thick hosts enable drawsBackground independently
// of the clock. menuEnd/statusStart are panel-local edges from the other owners.
@property(nonatomic) BOOL drawsChrome; // default YES: background + clock
// Independent background for thick integrated hosts; drawsChrome sets both.
@property(nonatomic) BOOL drawsBackground;
@property(nonatomic,copy) NSDictionary *surfaceConfiguration; // resolved floating/attached geometry
@property(nonatomic) CGFloat menuEnd;
@property(nonatomic,readonly) CGFloat menuStart;
@property(nonatomic) CGFloat statusStart; // 0: no status area
// Packed width of hosted status items (KDE panel); takes precedence over statusStart.
@property(nonatomic) CGFloat statusWidth;
// Panel-local x where the status area must end: left of the clock and its spacing.
@property(nonatomic,readonly) CGFloat trayRight;
@property(nonatomic,copy) void (^trayChanged)(void); // trayRight moved (clock width, size)
@property(nonatomic,readonly) NSRect tasksFrame;
- (void)start;
- (void)stop;
@end
#ifdef __cplusplus
extern "C" {
#endif
int runPanelPreview(NSString *root,int height,double duration);
int runIntegratedPanel(NSString *root,double duration,int thickness);
int runMenuBarPanel(NSString *root,double duration,int thickness);
int panelHostStatus(int message,NSString *argument);
// AppKit loop until SIGINT/SIGTERM/SIGHUP or optional one-shot expiry (0: none).
void runUntilStopped(double duration);
#ifdef __cplusplus
}
#endif
