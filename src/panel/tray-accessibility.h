#ifndef MAK4_TRAY_ACCESSIBILITY_H
#define MAK4_TRAY_ACCESSIBILITY_H

/* Requires AppKit/AppKit.h. */
@interface MAK4TrayAccessibleView : NSView
@property(nonatomic, copy) BOOL (^trayPress)(void);
@property(nonatomic, copy) BOOL (^trayControlRequest)(NSString *identity);
@property(nonatomic, copy) NSArray *trayControls;
@end

#ifdef __cplusplus
extern "C" {
#endif
void mak4_tray_accessibility_metadata(MAK4TrayAccessibleView *view,
    NSDictionary *metadata);
NSString *mak4_tray_accessibility_command(NSInteger item, NSString *control);
#ifdef __cplusplus
}
#endif

#endif
