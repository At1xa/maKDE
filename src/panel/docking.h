struct mak4_space_entry;
struct mak4_docking {
	struct mak4_space_entry *entries;
	char *desktop;
	int docked;
};
int mak4_docking_adopt(struct mak4_docking *, const char *);
int mak4_docking_set(struct mak4_docking *, const char *, int);
int mak4_docking_touch(struct mak4_docking *, int);
int mak4_docking_saved(const struct mak4_docking *, const char *);
int mak4_docking_current(const struct mak4_docking *, const char *);
void mak4_docking_clear(struct mak4_docking *);
