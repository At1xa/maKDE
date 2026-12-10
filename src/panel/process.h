int mak4_panel_alive(const char *);
int mak4_panel_stop(const char *, int);
int mak4_mach_service_alive(const char *);
int mak4_panel_stop_matching(const char *, const char *, int);
pid_t mak4_panel_spawn(const char *, const char *, char *const[], int, int);
