#ifndef MAK4_POPUP_MENU_H
#define MAK4_POPUP_MENU_H

/* Requires objc/runtime.h and objc.h. All calls run on the main thread. */
#ifdef __cplusplus
extern "C" {
#endif

/* Autoreleased. */
id mak4_popup_menu_create(id source, id snapshot);
id mak4_popup_menu_display(OBJ(NSObject) popup);
int mak4_popup_menu_owns(OBJ(NSObject) popup, id source);
/* Call after callbacks and autorelease pools drain.
 * Zero means objects remain. */
int mak4_popup_menu_clear(void);

#ifdef __cplusplus
}
#endif
#endif
