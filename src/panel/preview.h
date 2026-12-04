/*
 * Requires AppKit/AppKit.h (and task-applet.h) in Objective-C, or
 * objc/runtime.h in C.
 * Interactive test host for the real task and clock components. Native desktop
 * surfaces and services remain intact. The host owns no persistent settings.
 */
#ifdef __OBJC__
#import "task-applet.h"
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4PanelPreview : NSView
- (instancetype)initWithRoot:(NSString *)root model:(MAK4DockItems *)model;
@property(nonatomic, readonly) MAK4TaskApplet *taskApplet;
/* 0 follows display; 1/2 force artwork resolution. */
@property(nonatomic) CGFloat renderingScale;
@property(nonatomic, readonly) BOOL contentFits;
/*
 * Integrated panel: the clock is inert text; native status slots stay
 * interactive. Thin hosts reuse the native panel background; thick hosts
 * enable drawsBackground independently of the clock.
 */
@property(nonatomic) BOOL drawsChrome;
@property(nonatomic) BOOL drawsBackground;
@property(nonatomic, copy) NSDictionary *surfaceConfiguration;
@property(nonatomic) CGFloat menuEnd;
@property(nonatomic, readonly) CGFloat menuStart;
@property(nonatomic) CGFloat statusStart;
/* Packed width of hosted status items; takes precedence over statusStart. */
@property(nonatomic) CGFloat statusWidth;
/* Panel-local x where the status area must end: left of the clock. */
@property(nonatomic, readonly) CGFloat trayRight;
@property(nonatomic, copy) void (^trayChanged)(void);
@property(nonatomic, readonly) NSRect tasksFrame;
- (void)start;
- (void)stop;
@end

int runPanelPreview(NSString *root, int height, double duration);
int runIntegratedPanel(NSString *root, double duration, int thickness);
int runMenuBarPanel(NSString *root, double duration, int thickness);
int panelHostStatus(int message, NSString *argument);
void runUntilStopped(double duration);
#else
Class mak4_panel_preview_class(void);
Class mak4_panel_clock_view_class(void);
int runPanelPreview(id root, int height, double duration);
int runIntegratedPanel(id root, double duration, int thickness);
int runMenuBarPanel(id root, double duration, int thickness);
int panelHostStatus(int message, id argument);
void runUntilStopped(double duration);
#endif
