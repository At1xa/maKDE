struct mkd_space_entry;
struct mkd_space_target;
struct mkd_docking {
	struct mkd_space_entry *entries;
	char *desktop;
	int docked;
};
int mkd_docking_adopt(struct mkd_docking *, const char *);
int mkd_docking_set(struct mkd_docking *, const char *, int);
int mkd_docking_saved(const struct mkd_docking *, const char *);
int mkd_docking_current(const struct mkd_docking *, const char *);
void mkd_docking_clear(struct mkd_docking *);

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

void mkd_space_seed_fronts(struct mkd_space_state *, id,
                           const struct mkd_space_target *, size_t);
pid_t mkd_space_window_owner(id, const struct mkd_space_target *, pid_t,
                             int *);

struct mkd_reveal_events;
struct mkd_reveal_events *mkd_reveal_events_start(const char *,
                                                  void (^)(void));
void mkd_reveal_events_stop(struct mkd_reveal_events *);
