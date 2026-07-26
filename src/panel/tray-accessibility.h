#ifndef MAK4_TRAY_ACCESSIBILITY_H
#define MAK4_TRAY_ACCESSIBILITY_H

/* Requires AppKit/AppKit.h. */
@interface MAK4TrayAccessibleView : NSView
@property(nonatomic, copy) BOOL (^trayPress)(void);
@end

#endif
