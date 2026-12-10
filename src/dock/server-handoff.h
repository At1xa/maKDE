/*
 * Moves the Dock's com.apple.dock.server receive right to mak4-dockd and
 * back. Main thread of the Dock only. Requires stddef.h.
 */
int mak4_dock_server_handoff(const char *service, char *out, size_t size);
void mak4_dock_server_status(char *out, size_t size);
int mak4_dock_server_away(void);
void mak4_dock_server_on_return(void (*hook)(void));
void mak4_dock_server_release(void);
