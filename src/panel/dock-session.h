#ifndef MAK4_DOCK_SESSION_H
#define MAK4_DOCK_SESSION_H

/* Requires <sys/types.h>. Call on the main queue. */
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_dock_session;
struct mak4_dock_session *mak4_dock_session_start(const char *root,
    const char *state, pid_t pid, void (^finished)(int));
void mak4_dock_session_stop(struct mak4_dock_session *);
/* After success: hands com.apple.dock.server to the mak4-dockd at service. */
void mak4_dock_session_handoff(struct mak4_dock_session *, const char *service);
#ifdef __cplusplus
}
#endif
#endif
