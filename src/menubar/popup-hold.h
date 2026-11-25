#ifndef MAK4_POPUP_HOLD_H
#define MAK4_POPUP_HOLD_H

/* Requires objc/runtime.h.
 * All calls and intercepted methods run on the main thread. */
struct Mak4PopupHold {
	unsigned long switches, shown, early;
	unsigned long count;
	int holding;
};

int mak4_popup_hold_begin(Class popup);
void mak4_popup_hold_end(int early);
/* Zero means another wrapper still chains through this module. */
int mak4_popup_hold_remove(void);
struct Mak4PopupHold mak4_popup_hold_status(void);

#endif
