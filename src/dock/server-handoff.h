#ifndef MAK4_DOCK_SERVER_HANDOFF_H
#define MAK4_DOCK_SERVER_HANDOFF_H

/*
 * Moves the Dock's com.apple.dock.server receive right to mak4-dockd and
 * back. Main thread of the Dock only. Writes one report line into out and
 * returns 0 on success.
 */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_dock_server_handoff(const char *service, char *out, size_t size);
void mak4_dock_server_status(char *out, size_t size);
/* Nonzero while the right is away: the image must stay for its return. */
int mak4_dock_server_away(void);
/* Called on the main thread after the right returns. */
void mak4_dock_server_on_return(void (*hook)(void));
/* Drops the forward source and return watch; no-op while away. */
void mak4_dock_server_release(void);
#ifdef __cplusplus
}
#endif
#endif
