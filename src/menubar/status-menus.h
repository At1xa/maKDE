/* MenuBarAgent Global Menu XPC controller (zero per-app injection). */
int mkd_status_pubmsg(const char *verb, id message);
void mkd_status_menus_start(void);
void mkd_status_menus_stop(void);
int mkd_status_menus_ready(void);
void mkd_status_menus_republish(int pending_only);
const char *mkd_status_menus_open(const char *arg);
const char *mkd_status_menus_close(void);
int mkd_status_menus_count(void);
const char *mkd_status_menus_diag(void);
