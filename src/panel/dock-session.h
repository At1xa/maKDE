struct mkd_dock_session;
struct mkd_dock_session *mkd_dock_session_start(const char *, const char *,
                                                pid_t, void (*)(int),
                                                void (^)(int));
void mkd_dock_session_stop(struct mkd_dock_session *);
