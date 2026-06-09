#ifndef MAK4_STATUS_LAUNCH_H
#define MAK4_STATUS_LAUNCH_H

/* Requires Foundation. Completion runs on the main run loop. */
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_status_launches;
struct mak4_status_launches *mak4_status_launches_create(void);
/* Cancels later stages; drains launched children on the main run loop. */
void mak4_status_launches_stop(struct mak4_status_launches *);
int mak4_status_launch(struct mak4_status_launches *,
    NSString *root, NSString *state, pid_t pid,
    void (^finished)(int success));
#ifdef __cplusplus
}
#endif
#endif
