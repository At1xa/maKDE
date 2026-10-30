#ifndef MAK4_STATUS_ACCESSIBILITY_H
#define MAK4_STATUS_ACCESSIBILITY_H

/* Requires AppKit/AppKit.h. Main thread only. */
#ifdef __cplusplus
extern "C" {
#endif
NSDictionary *mak4_status_accessibility(NSView *view, int menu);
int mak4_status_accessibility_press(NSView *view);
int mak4_status_accessibility_activate(NSView *view, int menu,
    BOOL (^present)(void));
int mak4_status_accessibility_activate_context(NSView *view, int menu,
    NSInteger window, void (^set_event)(NSEvent *), BOOL (^present)(void));
int mak4_status_accessibility_control_context(NSView *view, NSString *identity,
    NSInteger window, void (^set_event)(NSEvent *));
NSArray *mak4_status_accessibility_request(const char *request);
int mak4_status_accessibility_request_context(NSView *view, int menu,
    NSArray *request, NSInteger window, void (^set_event)(NSEvent *),
    BOOL (^present)(void));
#ifdef __cplusplus
}
#endif
#endif
