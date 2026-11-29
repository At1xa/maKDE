/* Requires CoreGraphics, objc/runtime.h, stdint.h and objc.h. */
struct Mak4StatusEntry;
struct Mak4StatusLifecycleCalls {
	Class (*buttonproxy)(Class type);
	Class (*cellproxy)(Class type);
	void (*add)(id entry);
	void (*remove)(id entry);
	id (*create)(void);
	struct Mak4StatusEntry *(*data)(id entry);
};
const char *mak4_status_lifecycle_error(void);
int mak4_status_lifecycle_hook(void (*changed)(void), int custom);
int mak4_status_lifecycle_unhook(void);
/* After unhooking: releases the tables the image owns. */
void mak4_status_lifecycle_clear(void);
int mak4_status_lifecycle_retire(id item);
int mak4_status_lifecycle_retire_fallback(id item, id window, id root,
                                          int context, uint64_t *identity);
int mak4_status_lifecycle_restore_fallback(id item, id window, int removed);
void mak4_status_lifecycle_wake_fallback(id item);
int mak4_status_lifecycle_fallback_removed(id item);
/*
 * An inert item has no replicas, metrics updates or WindowServer window;
 * active gives it a fresh, registered window (0 on failure).
 */
int mak4_status_lifecycle_inert(id item);
int mak4_status_lifecycle_active(id item);
int mak4_status_requires_window(id view);
void mak4_status_lifecycle_place(id item, CGRect frame);
/* Autoreleased. */
id mak4_status_lifecycle_items(void);
id mak4_status_lifecycle_state(id item);
void mak4_status_lifecycle_sync(id entries,
                                const struct Mak4StatusLifecycleCalls *calls);
