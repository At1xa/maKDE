struct mak4_space_state;
struct mak4_space_target;
void mak4_space_seed_fronts(struct mak4_space_state *, id, const struct mak4_space_target *, size_t);
pid_t mak4_space_window_owner(id, const struct mak4_space_target *, pid_t,
                              int *);
