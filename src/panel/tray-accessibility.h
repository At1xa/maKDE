/* Requires AppKit/AppKit.h in Objective-C, or objc/runtime.h in C. */
#ifdef __OBJC__
__attribute__((objc_subclassing_restricted, objc_class_stub))
@interface MKDTrayAccessibleView : NSView
@property(nonatomic, copy) BOOL (^trayPress)(void);
@property(nonatomic, copy) BOOL (^trayControlRequest)(NSString *identity);
@property(nonatomic, copy) NSArray *trayControls;
@end

void mkd_tray_accessibility_metadata(MKDTrayAccessibleView *view,
                                      NSDictionary *metadata);
NSString *mkd_tray_accessibility_command(NSInteger item, NSString *control);
#else
Class mkd_tray_accessible_view_class(void);
void mkd_tray_accessibility_metadata(id view, id metadata);
id mkd_tray_accessibility_command(long item, id control);
#endif
