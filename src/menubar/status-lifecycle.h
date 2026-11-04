#ifndef MAK4_STATUS_LIFECYCLE_H
#define MAK4_STATUS_LIFECYCLE_H

/* Requires AppKit/AppKit.h. */
struct Mak4StatusEntry;
#ifdef __cplusplus
extern "C" {
#endif
struct Mak4StatusLifecycleCalls {
	Class (*buttonproxy)(Class type);
	Class (*cellproxy)(Class type);
	void (*add)(id entry);
	void (*remove)(id entry);
	NSObject *(*create)(void);
	struct Mak4StatusEntry *(*data)(__unsafe_unretained NSObject *entry);
};
int mak4_status_lifecycle_hook(void (*changed)(void), int custom);
int mak4_status_lifecycle_unhook(void);
int mak4_status_lifecycle_retire(NSStatusItem *item);
/*
 * An inert item has no replicas, metrics updates or WindowServer window;
 * active gives it a fresh, registered window (0 on failure).
 */
void mak4_status_lifecycle_inert(NSStatusItem *item);
int mak4_status_lifecycle_active(NSStatusItem *item);
int mak4_status_requires_window(NSView *view);
void mak4_status_lifecycle_place(NSStatusItem *item, NSRect frame);
NSArray *mak4_status_lifecycle_items(void);
NSDictionary *mak4_status_lifecycle_state(NSStatusItem *item);
void mak4_status_lifecycle_sync(NSArray *entries,
    const struct Mak4StatusLifecycleCalls *calls);
#ifdef __cplusplus
}
#endif
#endif
