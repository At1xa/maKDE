#ifndef MAK4_STATUS_ACCESSIBILITY_H
#define MAK4_STATUS_ACCESSIBILITY_H

/* Requires objc/runtime.h and objc.h. Main thread only. Returned objects
 * are autoreleased. */
#ifdef __cplusplus
extern "C" {
#endif
id mak4_status_accessibility(id view, int menu);
int mak4_status_accessibility_press(id view);
int mak4_status_accessibility_activate(id view, int menu,
    BOOL (^present)(void));
int mak4_status_accessibility_activate_context(id view, int menu,
    long window, void (^set_event)(ARG(NSEvent)), BOOL (^present)(void));
int mak4_status_accessibility_control_context(id view, id identity,
    long window, void (^set_event)(ARG(NSEvent)));
id mak4_status_accessibility_request(const char *request);
int mak4_status_accessibility_request_context(id view, int menu,
    id request, long window, void (^set_event)(ARG(NSEvent)),
    BOOL (^present)(void));
#ifdef __cplusplus
}
#endif
#endif
