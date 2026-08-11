#ifndef MAK4_POPUP_CONTENT_H
#define MAK4_POPUP_CONTENT_H

/* Requires AppKit/AppKit.h and popup-place.h. */
#ifdef __cplusplus
extern "C" {
#endif
struct PopupMargin mak4_popup_content(NSWindow *window, int *ready);
#ifdef __cplusplus
}
#endif
#endif
