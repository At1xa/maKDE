int mkd_panel_alive(const char *);
pid_t mkd_panel_pid(const char *);
int mkd_panel_stop(const char *, int);
int mkd_panel_stop_grace(const char *, int, int);
int mkd_mach_service_alive(const char *);
int mkd_panel_stop_matching(const char *, const char *, int);
pid_t mkd_panel_spawn(const char *, const char *, char *const[], int, int);
