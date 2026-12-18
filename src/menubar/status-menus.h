/* MenuBarAgent Global Menu XPC controller (zero per-app injection). */
void mkd_status_menus_start(void);
void mkd_status_menus_stop(void);
void mkd_status_menus_republish(void);
const char *mkd_status_menus_open(const char *arg);
const char *mkd_status_menus_close(void);
int mkd_status_menus_count(void);
const char *mkd_status_menus_diag(void);
