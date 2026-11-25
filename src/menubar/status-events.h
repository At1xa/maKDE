/* Requires objc/objc.h, objc/runtime.h, menubar/status-ax.h. */

enum mkd_event_type {
	EV_LEFT_DOWN = 1,
	EV_LEFT_UP = 2,
	EV_RIGHT_DOWN = 3,
	EV_RIGHT_UP = 4,
	EV_MOUSE_MOVED = 5,
	EV_LEFT_DRAG = 6,
	EV_RIGHT_DRAG = 7,
	EV_MOUSE_ENTERED = 8,
	EV_MOUSE_EXITED = 9,
	EV_KEY_DOWN = 10,
	EV_KEY_UP = 11,
	EV_FLAGS_CHANGED = 12,
	EV_APPKIT_DEFINED = 15,
	EV_SCROLL_WHEEL = 22,
	EV_OTHER_DOWN = 25,
	EV_OTHER_UP = 26,
	EV_OTHER_DRAG = 27
};

id mkd_status_make_event(long window_number,
                         const struct mkd_status_input *in);
SEL mkd_status_event_sel(unsigned long type);
