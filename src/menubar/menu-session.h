#ifndef MAK4_MENU_SESSION_H
#define MAK4_MENU_SESSION_H

/* Requires AppKit. Session state and calls run on the main thread. */
struct Mak4MenuSessionCalls {
	void (*track)(NSView *view, NSInteger index);
	void (*publish)(void);
	void (*cancel)(NSMenu *menu);
};

struct Mak4MenuSession {
	__strong NSView *view, *pendingView;
	__strong NSMenu *menu, *sourceMenu;
	__strong NSObject *popup;
	__strong id tracker;
	__strong NSWindow *closing;
	NSInteger index, pending;
	double openedAt;
	__weak NSView *closedView;
	NSInteger closedIndex;
	double closedAt;
	int woken;
	const struct Mak4MenuSessionCalls *calls;
};

#ifdef __cplusplus
extern "C" {
#endif

extern struct Mak4MenuSession mak4_menu_session;
void mak4_menu_session_open(NSView *view, NSInteger index,
    const struct Mak4MenuSessionCalls *calls);
void mak4_menu_session_press(NSView *view, NSInteger index, double timestamp,
    const struct Mak4MenuSessionCalls *calls);
void mak4_menu_session_cancel(int withdraw);
int mak4_menu_session_selected(NSView *view, NSInteger index);
int mak4_menu_session_closed(NSView *view, NSInteger index, double timestamp);
void mak4_menu_session_presentation_end(void);
/* Defer closing the tracked panel until its tracking callback returns. */
void mak4_menu_session_dispose(NSView *view, NSWindow *panel);

#ifdef __cplusplus
}
#endif
#endif
