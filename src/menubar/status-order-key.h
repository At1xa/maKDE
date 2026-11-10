#ifndef MAK4_STATUS_ORDER_KEY_H
#define MAK4_STATUS_ORDER_KEY_H

/* Requires stdint.h. Main thread only; the item owns its retained order key. */
#ifdef __cplusplus
extern "C" {
#endif
uint64_t mak4_status_order_key(void *item, uint64_t window, uint64_t fallback);
#ifdef __cplusplus
}
#endif
#endif
