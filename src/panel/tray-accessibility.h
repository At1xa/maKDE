/* Requires AppKit/AppKit.h in Objective-C, or objc/runtime.h in C. */
#ifdef __OBJC__
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MAK4TrayAccessibleView : NSView
@property(nonatomic, copy) BOOL (^trayPress)(void);
@property(nonatomic, copy) BOOL (^trayControlRequest)(NSString *identity);
@property(nonatomic, copy) NSArray *trayControls;
@end

void mak4_tray_accessibility_metadata(MAK4TrayAccessibleView *view,
                                      NSDictionary *metadata);
NSString *mak4_tray_accessibility_command(NSInteger item, NSString *control);
#else
Class mak4_tray_accessible_view_class(void);
void mak4_tray_accessibility_metadata(id view, id metadata);
id mak4_tray_accessibility_command(long item, id control);
#endif
