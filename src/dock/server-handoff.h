/*
 * Moves the Dock's com.apple.dock.server receive right to mkd-dockd and
 * back. Main thread of the Dock only. Requires stddef.h.
 */
int mkd_dock_server_handoff(const char *service, char *out, size_t size);
void mkd_dock_server_status(char *out, size_t size);
int mkd_dock_server_away(void);
void mkd_dock_server_on_return(void (*hook)(void));
void mkd_dock_server_release(void);
