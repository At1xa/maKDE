#ifndef MAK4_NATIVE_EVENTS_H
#define MAK4_NATIVE_EVENTS_H

/* Requires AppKit. Calls and callbacks run on the main thread. */
struct Mak4NativeEventCalls {
	int (*mouse)(id owner, NSEvent *event);
	int (*key)(id owner, NSEvent *event);
	void (*begin)(id owner);
	int (*cancel)(id owner);
	int (*down)(id owner, NSEvent *event);
};
struct Mak4NativeEventCounts {
	unsigned long mouse, key;
};

#ifdef __cplusplus
extern "C" {
#endif

int mak4_native_events_install(const struct Mak4NativeEventCalls *calls);
/* Zero means a later wrapper still chains through this module. */
int mak4_native_events_remove(void);
void mak4_native_events_cancel(NSMenu *menu);
struct Mak4NativeEventCounts mak4_native_events_counts(void);

#ifdef __cplusplus
}
#endif
#endif
