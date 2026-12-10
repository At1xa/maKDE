struct mak4_docking;
struct mak4_space_state {
	struct mak4_space_entry *entries;
};
double mak4_space_reveal(struct mak4_space_state *, const char *, uint64_t,
                         int);
double mak4_space_reveal_default(struct mak4_space_state *, const char *,
                                 uint64_t, int, double);
void mak4_space_reveals_invalidate(struct mak4_space_state *);
void mak4_space_reveals_reset(struct mak4_space_state *);
pid_t mak4_space_owner(const struct mak4_space_state *, const char *);
pid_t mak4_space_front(const struct mak4_space_state *, const char *);
void mak4_space_set_front(struct mak4_space_state *, const char *, pid_t);
int mak4_space_merge_fronts(struct mak4_space_state *,
                            const struct mak4_space_state *);
pid_t mak4_space_select_owner(struct mak4_space_state *, const char *, pid_t);
void mak4_space_forget_pid(struct mak4_space_state *, pid_t);
void mak4_space_retain(struct mak4_space_state *, struct mak4_docking *,
                       CFSetRef);
CFStringRef
mak4_space_fronts(const struct mak4_space_state *) CF_RETURNS_RETAINED;
void mak4_space_clear(struct mak4_space_state *);
