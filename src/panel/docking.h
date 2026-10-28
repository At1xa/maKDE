#ifndef MAK4_PANEL_DOCKING_H
#define MAK4_PANEL_DOCKING_H

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_docking {
	struct mak4_docking_entry *entries;
	char *desktop;
	int docked;
};

int mak4_docking_adopt(struct mak4_docking *, const char *);
int mak4_docking_touch(struct mak4_docking *, int);
int mak4_docking_saved(const struct mak4_docking *, const char *);
int mak4_docking_current(const struct mak4_docking *, const char *);
void mak4_docking_clear(struct mak4_docking *);
void mak4_docking_prune(struct mak4_docking *,
    int (*keep)(const char *, void *), void *);

#ifdef __cplusplus
}
#endif

#endif
