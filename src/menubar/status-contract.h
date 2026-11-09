#ifndef MAK4_STATUS_CONTRACT_H
#define MAK4_STATUS_CONTRACT_H

#ifdef __cplusplus
extern "C" {
#endif
int mak4_status_contract(void);
/* Autoreleased native item snapshot, including unbacked logical models. */
void *mak4_status_native_items(void);
/* Main thread: 1 disposed, 0 retry, -1 unsupported item or content. */
int mak4_status_dispose_backings(void *item, void *retired_window);
/*
 * Main thread: terminates the WindowServer window behind a closed status
 * window that still names ITEM (1 done, 0 not admitted or failed).
 */
int mak4_status_window_term(void *item, void *window);
/* Saved position from the trailing edge; HUGE_VAL if none. */
double mak4_status_preferred_position(void *item);
#ifdef __cplusplus
}
#endif
#endif
