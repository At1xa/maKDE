struct mak4_dock_session;
struct mak4_dock_session *mak4_dock_session_start(const char *, const char *,
                                                  pid_t, void (^)(int));
void mak4_dock_session_stop(struct mak4_dock_session *);
