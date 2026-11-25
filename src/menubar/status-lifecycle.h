/* Requires CoreGraphics, objc/runtime.h, stdint.h and objc.h. */
const char *mkd_status_lifecycle_error(void);
int mkd_status_lifecycle_hook(void (*changed)(void), int custom);
int mkd_status_lifecycle_unhook(void);
int mkd_status_lifecycle_ready(void);
void mkd_status_lifecycle_clear(void);
int mkd_status_lifecycle_retire(id item);
int mkd_status_lifecycle_retire_fallback(id item, id window, id root,
                                          int context, uint64_t *identity);
int mkd_status_lifecycle_restore_fallback(id item, id window, int removed);
void mkd_status_lifecycle_wake_fallback(id item);
int mkd_status_lifecycle_fallback_removed(id item);
int mkd_status_lifecycle_inert(id item);
int mkd_status_lifecycle_active(id item);
int mkd_status_requires_window(id view);
int mkd_status_item_has_expanded(id item);
void mkd_status_lifecycle_place(id item, CGRect frame);
id mkd_status_lifecycle_items(void);
id mkd_status_lifecycle_state(id item);
int mkd_status_lifecycle_info(id item, id *root, id *view, uint64_t *identity,
                               uint64_t *sequence);
int mkd_status_registration_hook(void);
void mkd_status_registration_unhook(void);
int mkd_status_registration_ready(void);
int mkd_status_registration_retire(id item);
void mkd_status_registration_restore(id item);
void mkd_status_registration_closed(id window, id item);
uint64_t mkd_status_order_key(void *item, uint64_t window, uint64_t fallback);
