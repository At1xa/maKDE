#ifndef MAK4_STATUS_LAUNCH_H
#define MAK4_STATUS_LAUNCH_H

/* Requires Foundation in Objective-C, or sys/types.h (+ objc/runtime.h with
 * -fblocks) in C. Completion runs on the main run loop. */
struct mak4_status_launches;
struct mak4_status_launches *mak4_status_launches_create(void);
/* Cancels later stages; drains launched children on the main run loop. */
void mak4_status_launches_stop(struct mak4_status_launches *);
int mak4_status_launch_c(struct mak4_status_launches *, const char *root,
    const char *state, pid_t pid, void (*finished)(int success, void *ctx),
    void *ctx);
#if defined(__OBJC__)
int mak4_status_launch(struct mak4_status_launches *, NSString *root,
    NSString *state, pid_t pid, void (^finished)(int success));
#elif defined(__BLOCKS__)
int mak4_status_launch(struct mak4_status_launches *, id root, id state,
    pid_t pid, void (^finished)(int success));
#endif
#endif
