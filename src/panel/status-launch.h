#ifndef MAK4_STATUS_LAUNCH_H
#define MAK4_STATUS_LAUNCH_H

/* Requires Foundation. Completion runs on the main queue. */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_status_launch(NSString *root, NSString *state, pid_t pid,
    void (^finished)(void));
#ifdef __cplusplus
}
#endif
#endif
