#ifndef MAK4_STATUS_NAVIGATION_H
#define MAK4_STATUS_NAVIGATION_H

/* Requires objc/runtime.h and objc.h. Main thread only. */
int mak4_status_navigate(id root, unsigned long type, unsigned keycode,
    unsigned long flags, long window, void (^set_event)(ARG(NSEvent)));

#endif
