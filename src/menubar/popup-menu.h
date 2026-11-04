#ifndef MAK4_POPUP_MENU_H
#define MAK4_POPUP_MENU_H

/* Requires AppKit. All calls run on the main thread. */
#ifdef __cplusplus
extern "C" {
#endif

NSObject *mak4_popup_menu_create(NSMenu *source, NSMenu *snapshot);
NSMenu *mak4_popup_menu_display(NSObject *popup);
int mak4_popup_menu_owns(NSObject *popup, NSMenu *source);
/* Call after callbacks and autorelease pools drain.
 * Zero means objects remain. */
int mak4_popup_menu_clear(void);

#ifdef __cplusplus
}
#endif
#endif
