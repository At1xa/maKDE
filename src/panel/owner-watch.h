/* Requires sys/types.h. Main queue only; callbacks receive the watch token. */
#ifndef MAK4_OWNER_WATCH_H
#define MAK4_OWNER_WATCH_H

struct mak4_owner_watch;

#ifdef __cplusplus
extern "C" {
#endif

/* Consumes the old watch unless its PID and nonzero birth time still match. */
/* Reuse keeps its callback; cancellation releases it asynchronously. */
struct mak4_owner_watch *mak4_owner_watch_update(struct mak4_owner_watch *old,
    pid_t pid, void (^exited)(const struct mak4_owner_watch *));
void mak4_owner_watch_stop(struct mak4_owner_watch *watch);

#ifdef __cplusplus
}
#endif
#endif
