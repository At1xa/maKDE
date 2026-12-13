/* Requires objc/runtime.h and objc.h. Main thread only. */
struct Mak4NativeEventCalls {
	int (*mouse)(id owner, ARG(NSEvent) event);
	int (*key)(id owner, ARG(NSEvent) event);
	void (*begin)(id owner);
	int (*cancel)(id owner);
	int (*down)(id owner, ARG(NSEvent) event);
};
struct Mak4NativeEventCounts {
	unsigned long mouse, key;
};
extern struct Mak4NativeEventCounts mak4_ne_cnt;
int mak4_native_events_install(const struct Mak4NativeEventCalls *calls);
void mak4_native_events_set_active(int on);
int mak4_native_events_remove(void);
void mak4_native_events_cancel(ARG(NSMenu) menu);
#define mak4_native_events_counts() (mak4_ne_cnt)
