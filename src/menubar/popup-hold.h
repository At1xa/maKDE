/* Requires objc/runtime.h. Main thread only. */
struct MkdPopupHold {
	unsigned long switches, shown, early, count;
	int holding;
};

int mkd_popup_hold_begin(Class popup);
/* Transfer held windows to an asynchronous switch. Release them once. */
id mkd_popup_hold_take(void);
void mkd_popup_hold_release(id windows);
int mkd_popup_on_show(Class popup, void (*shown)(id window));
void mkd_popup_display(id window);
void mkd_popup_hold_end(int early);
int mkd_popup_hold_remove(void);
struct MkdPopupHold mkd_popup_hold_status(void);
