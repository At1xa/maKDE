#ifndef MAK4_PANEL_APP_ACTIVATE_H
#define MAK4_PANEL_APP_ACTIVATE_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

enum mak4_app_window_state {
	MAK4_APP_WINDOWS_NONE = 0,
	MAK4_APP_WINDOWS_ONSCREEN = 1,
	MAK4_APP_WINDOWS_OFFSCREEN = 2,
};

/*
 * Classifies a process's normal (layer-0, visible-alpha, non-empty) windows.
 * onscreen: CGWindowListCopyWindowInfo(OnScreenOnly | ExcludeDesktopElements).
 * all:      CGWindowListCopyWindowInfo(All | ExcludeDesktopElements).
 * in_space: optional predicate returning nonzero if wid belongs to a managed
 *           Space; when NULL, SkyLight SLSCopySpacesForWindows is queried.
 */
enum mak4_app_window_state mak4_app_window_state_from_lists(pid_t pid,
    CFArrayRef onscreen, CFArrayRef all,
    int (*in_space)(uint32_t wid, void *ctx), void *ctx);

/* Queries the live WindowServer for pid's normal window state. */
enum mak4_app_window_state mak4_app_window_state(pid_t pid);

/*
 * Returns nonzero when an application activation fallback should run:
 * native Dock is absent to auto-swoosh Spaces and the running application
 * has normal windows only off-screen (on another Space or minimized).
 */
int mak4_app_needs_window_fallback(int dock_running,
    enum mak4_app_window_state state);

/*
 * Ensures an already-running application presents a window on the current
 * Space when native Dock is absent. First re-checks whether a window is now
 * on-screen; next unminimizes a minimized AX window; finally presses the
 * application's enabled Cmd+N menu item in its AXMenuBar.
 * Runs synchronously; call off the main thread.
 * Returns 0 if already on-screen or no action taken, 1 if unminimized,
 * 2 if Cmd+N was pressed.
 */
int mak4_app_present_window(pid_t pid);

#ifdef __cplusplus
}
#endif

#endif
