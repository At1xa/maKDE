/* Requires objc/runtime.h and objc.h. All calls run on the main thread. */
id mak4_popup_menu_create(id source, id snapshot);
id mak4_popup_menu_create_deferred(id source);
id mak4_popup_menu_display(OBJ(NSObject) popup);
int mak4_popup_menu_owns(OBJ(NSObject) popup, id source);
int mak4_popup_menu_clear(void);
