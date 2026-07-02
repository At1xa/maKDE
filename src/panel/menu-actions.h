#ifndef MAK4_MENU_ACTIONS_H
#define MAK4_MENU_ACTIONS_H

/* Requires ApplicationServices and dispatch. Calls are serialized by owner. */
struct mak4_menu_actions;

#ifdef __cplusplus
extern "C" {
#endif
/* NULL selects the global interactive queue. */
struct mak4_menu_actions *mak4_menu_actions_create(dispatch_queue_t queue);
void mak4_menu_actions_press(struct mak4_menu_actions *, AXUIElementRef);
void mak4_menu_actions_cancel(struct mak4_menu_actions *);
/* Returns nonzero after all pending work has completed. */
int mak4_menu_actions_wait(struct mak4_menu_actions *, dispatch_time_t);
/* Cancels queued presses; storage lives until in-flight AX calls finish. */
void mak4_menu_actions_free(struct mak4_menu_actions *);
#ifdef __cplusplus
}
#endif

#endif
