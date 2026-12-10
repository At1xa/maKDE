/* Requires objc/runtime.h. Main thread only. */
struct Mak4PopupHold {
	unsigned long switches, shown, early, count;
	int holding;
};

int mak4_popup_hold_begin(Class popup);
void mak4_popup_hold_end(int early);
int mak4_popup_hold_remove(void);
struct Mak4PopupHold mak4_popup_hold_status(void);
