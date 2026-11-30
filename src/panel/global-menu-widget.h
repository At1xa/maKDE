Class mkd_global_menu_widget_class(void);
void mkd_global_menu_widget_trim_caches(void);
void mkd_global_menu_anchor_disarm(pid_t pid);
void mkd_global_menu_navigate(pid_t pid, uint64_t serial, long direction);
void mkd_global_menu_ack(pid_t pid, uint64_t serial, uint64_t gen, int ok);
void mkd_global_menu_set_send_hook_for_test(int (*fn)(id, const char *,
                                                      const char *, void *),
                                            void *ctx);
void mkd_global_menu_open_for_test(id view, long index, int source);
void mkd_global_menu_watchdog_for_test(void);
int mkd_global_menu_state_for_test(id view, long *open_out, long *inflight_out,
                                   long *pending_out, long *confirmed_out);
