#ifndef MAK4_POPUP_CONTENT_H
#define MAK4_POPUP_CONTENT_H

/* Requires objc/objc.h and popup-place.h. WINDOW is an NSWindow. */
#ifdef __cplusplus
extern "C" {
#endif
struct PopupMargin mak4_popup_content(id window, int *ready);
#ifdef __cplusplus
}
#endif
#endif
