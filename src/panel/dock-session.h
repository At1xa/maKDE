#ifndef MAK4_DOCK_SESSION_H
#define MAK4_DOCK_SESSION_H

/* Requires <sys/types.h>. Call on the main queue. */
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_dock_session;
void mak4_dock_session_set_overview_color(double r, double g, double b);
struct mak4_dock_session *mak4_dock_session_start(const char *root,
    const char *state, pid_t pid, void (^finished)(int));
void mak4_dock_session_stop(struct mak4_dock_session *);
#ifdef __cplusplus
}
#endif
#endif
