#ifndef MAK4_MENU_SESSION_H
#define MAK4_MENU_SESSION_H

/* Requires objc/runtime.h and objc.h. Session state and calls run on the
 * main thread. */
struct Mak4MenuSessionCalls {
	void (*track)(ARG(NSView) view, long index);
	void (*publish)(void);
	void (*cancel)(ARG(NSMenu) menu);
};

/* Read-only outside menu-session.c, which owns the objects. */
struct Mak4MenuSession {
	OBJ(NSView) view;
	OBJ(NSView) pendingView;
	OBJ(NSMenu) menu;
	OBJ(NSMenu) sourceMenu;
	OBJ(NSObject) popup;
	OBJ(NSObject) tracker;
	OBJ(NSWindow) closing;
	long index, pending;
	double openedAt;
	void *closedView; /* weak */
	long closedIndex;
	double closedAt;
	int woken;
	const struct Mak4MenuSessionCalls *calls;
};

#ifdef __cplusplus
extern "C" {
#endif

extern struct Mak4MenuSession mak4_menu_session;
void mak4_menu_session_open(id view, long index,
    const struct Mak4MenuSessionCalls *calls);
void mak4_menu_session_press(id view, long index, double timestamp,
    const struct Mak4MenuSessionCalls *calls);
void mak4_menu_session_cancel(int withdraw);
int mak4_menu_session_selected(id view, long index);
int mak4_menu_session_closed(id view, long index, double timestamp);
/* The open popup, the menu it shows and the menu that menu stands in for. */
void mak4_menu_session_present(id popup, id source, id menu);
void mak4_menu_session_track(id tracker);
void mak4_menu_session_presentation_end(void);
/* Defer closing the tracked panel until its tracking callback returns. */
void mak4_menu_session_dispose(id view, id panel);

#ifdef __cplusplus
}
#endif
#endif
