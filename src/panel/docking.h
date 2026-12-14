struct mkd_space_entry;
struct mkd_docking {
	struct mkd_space_entry *entries;
	char *desktop;
	int docked;
};
int mkd_docking_adopt(struct mkd_docking *, const char *);
int mkd_docking_set(struct mkd_docking *, const char *, int);
int mkd_docking_touch(struct mkd_docking *, int);
int mkd_docking_saved(const struct mkd_docking *, const char *);
int mkd_docking_current(const struct mkd_docking *, const char *);
void mkd_docking_clear(struct mkd_docking *);
