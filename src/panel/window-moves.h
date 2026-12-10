struct mak4_window_moves;
struct mak4_window_moves *mak4_window_moves_create(void (^)(void));
void mak4_window_moves_watch(struct mak4_window_moves *, pid_t);
void mak4_window_moves_forget(struct mak4_window_moves *, pid_t);
size_t mak4_window_moves_count(const struct mak4_window_moves *);
void mak4_window_moves_destroy(struct mak4_window_moves *);
