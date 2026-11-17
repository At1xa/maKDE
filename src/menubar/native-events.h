/* Requires objc/runtime.h and objc.h. Main thread only. */
struct MkdNativeEventCalls {
	int (*mouse)(id owner, ARG(NSEvent) event);
	int (*key)(id owner, ARG(NSEvent) event);
	void (*begin)(id owner);
	int (*cancel)(id owner);
	int (*down)(id owner, ARG(NSEvent) event);
};
struct MkdNativeEventCounts {
	unsigned long mouse, key;
};
extern struct MkdNativeEventCounts mkd_ne_cnt;
int mkd_native_events_install(const struct MkdNativeEventCalls *calls);
void mkd_native_events_set_active(int on);
int mkd_native_events_remove(void);
void mkd_native_events_cancel(ARG(NSMenu) menu);
#define mkd_native_events_counts() (mkd_ne_cnt)
