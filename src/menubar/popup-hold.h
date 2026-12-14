/* Requires objc/runtime.h. Main thread only. */
struct MkdPopupHold {
	unsigned long switches, shown, early, count;
	int holding;
};

int mkd_popup_hold_begin(Class popup);
void mkd_popup_hold_end(int early);
int mkd_popup_hold_remove(void);
struct MkdPopupHold mkd_popup_hold_status(void);
