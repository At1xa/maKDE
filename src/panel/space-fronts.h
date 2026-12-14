struct mkd_space_state;
struct mkd_space_target;
void mkd_space_seed_fronts(struct mkd_space_state *, id, const struct mkd_space_target *, size_t);
pid_t mkd_space_window_owner(id, const struct mkd_space_target *, pid_t,
                              int *);
