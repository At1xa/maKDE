/*
 * Requires AppKit/AppKit.h (and dock-items.h) in Objective-C, or
 * objc/runtime.h in C.
 * Reusable horizontal icons-only task applet. The surrounding panel supplies
 * its frame/placement and allocation; this view never creates desktop windows.
 */
#ifdef __OBJC__
#import "dock-items.h"
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4TaskApplet : NSView
- (instancetype)initWithAssets:(NSString *)directory
                         model:(MAK4DockItems *)model;
/* Zero follows the window; 1/2 force deterministic offscreen artwork. */
@property(nonatomic) CGFloat renderingScale;
@property(nonatomic) BOOL topEdge;
@property(nonatomic, copy) NSString *assetsDirectory;
/* Plasma theme colours for badges (assets/tray/colors); Oxygen by default. */
@property(nonatomic, copy) NSString *colorsFile;
/* Containment inset across the panel for applets without CanFillArea. */
@property(nonatomic) CGFloat launcherInset;
@property(nonatomic, copy) NSArray<NSDictionary *> *items;
/* Nil follows Workspace; zero explicitly clears the Space's active task. */
@property(nonatomic, copy) NSNumber *activePID;
@property(nonatomic, copy) void (^activateItem)(NSString *identity);
@property(nonatomic, copy) void (^activationFailed)(NSError *error);
@property(nonatomic, strong) NSImage *finderIcon;
/* Screen y where context menus meet the panel; NaN opens at the pointer. */
@property(nonatomic) CGFloat popupEdge;
@property(nonatomic, readonly) NSArray<NSButton *> *taskButtons;
@property(nonatomic, readonly) CGFloat minimumContentWidth;
- (void)start;
- (void)stop;
@end
#else
Class mak4_task_applet_class(void);
Class mak4_task_button_class(void);
#endif
