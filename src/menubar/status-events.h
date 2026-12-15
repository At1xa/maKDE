/* Requires objc/objc.h, objc/runtime.h, menubar/status-ax.h. */

id mkd_status_make_event(long window_number,
                         const struct mkd_status_input *in);
SEL mkd_status_event_sel(unsigned long type);
