struct mkd_window_moves;
struct mkd_window_moves *mkd_window_moves_create(void (^)(void));
void mkd_window_moves_watch(struct mkd_window_moves *, pid_t);
void mkd_window_moves_forget(struct mkd_window_moves *, pid_t);
size_t mkd_window_moves_count(const struct mkd_window_moves *);
void mkd_window_moves_destroy(struct mkd_window_moves *);
