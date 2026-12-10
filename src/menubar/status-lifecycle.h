/* Requires CoreGraphics, objc/runtime.h, stdint.h and objc.h. */
const char *mak4_status_lifecycle_error(void);
int mak4_status_lifecycle_hook(void (*changed)(void), int custom);
int mak4_status_lifecycle_unhook(void);
void mak4_status_lifecycle_clear(void);
int mak4_status_lifecycle_retire(id item);
int mak4_status_lifecycle_retire_fallback(id item, id window, id root,
                                          int context, uint64_t *identity);
int mak4_status_lifecycle_restore_fallback(id item, id window, int removed);
void mak4_status_lifecycle_wake_fallback(id item);
int mak4_status_lifecycle_fallback_removed(id item);
int mak4_status_lifecycle_inert(id item);
int mak4_status_lifecycle_active(id item);
int mak4_status_requires_window(id view);
void mak4_status_lifecycle_place(id item, CGRect frame);
id mak4_status_lifecycle_items(void);
id mak4_status_lifecycle_state(id item);
int mak4_status_lifecycle_info(id item, id *root, id *view, uint64_t *identity,
                               uint64_t *sequence);
int mak4_status_registration_hook(void);
void mak4_status_registration_unhook(void);
int mak4_status_registration_retire(id item);
void mak4_status_registration_restore(id item);
void mak4_status_registration_closed(id window, id item);
uint64_t mak4_status_order_key(void *item, uint64_t window, uint64_t fallback);
