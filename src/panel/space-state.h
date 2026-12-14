struct mkd_docking;
struct mkd_space_state {
	struct mkd_space_entry *entries;
};
double mkd_space_reveal_default(struct mkd_space_state *, const char *,
                                 uint64_t, int, double);
void mkd_space_reveals_invalidate(struct mkd_space_state *);
void mkd_space_reveals_reset(struct mkd_space_state *);
pid_t mkd_space_owner(const struct mkd_space_state *, const char *);
pid_t mkd_space_front(const struct mkd_space_state *, const char *);
void mkd_space_set_front(struct mkd_space_state *, const char *, pid_t);
int mkd_space_merge_fronts(struct mkd_space_state *,
                            const struct mkd_space_state *);
pid_t mkd_space_select_owner(struct mkd_space_state *, const char *, pid_t);
void mkd_space_forget_pid(struct mkd_space_state *, pid_t);
void mkd_space_retain(struct mkd_space_state *, struct mkd_docking *,
                       CFSetRef);
void mkd_space_clear(struct mkd_space_state *);
