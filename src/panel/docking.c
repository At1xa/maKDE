#include <stdlib.h>
#include <string.h>
#include "docking.h"

struct mak4_docking_entry { struct mak4_docking_entry *next; char *key; int docked; };

int mak4_docking_saved(const struct mak4_docking *s, const char *key) {
	for (struct mak4_docking_entry *e = s->entries; e; e = e->next) if (!strcmp(e->key, key)) return e->docked;
	return 0;
}

int mak4_docking_current(const struct mak4_docking *s, const char *k) { return s && k && s->desktop && !strcmp(s->desktop, k); }

int mak4_docking_adopt(struct mak4_docking *s, const char *key) {
	char *copy;
	if (!s || !key || mak4_docking_current(s, key)) return 0;
	if (!(copy = strdup(key))) abort();
	free(s->desktop); s->desktop = copy; s->docked = mak4_docking_saved(s, key);
	return 1;
}

int mak4_docking_set(struct mak4_docking *s, const char *key, int touching) {
	struct mak4_docking_entry *e;
	int next = !!touching;
	if (!s || !key || !*key) return 0;
	for (e = s->entries; e && strcmp(e->key, key); e = e->next) ;
	if (!e) {
		if (!next) return 0;
		if (!(e = calloc(1, sizeof(*e))) || !(e->key = strdup(key))) abort();
		e->next = s->entries; s->entries = e;
	} else if (e->docked == next) {
		if (mak4_docking_current(s, key)) s->docked = next;
		return 0;
	}
	e->docked = next;
	if (mak4_docking_current(s, key)) s->docked = next;
	return 1;
}

int mak4_docking_touch(struct mak4_docking *s, int touching) { return mak4_docking_set(s, s ? s->desktop : NULL, touching); }

void mak4_docking_prune(struct mak4_docking *s, int (*keep)(const char *, void *), void *ctx) {
	struct mak4_docking_entry **link = &s->entries, *e;
	while ((e = *link)) {
		if (keep(e->key, ctx)) { link = &e->next; continue; }
		*link = e->next; free(e->key); free(e);
	}
	if (s->desktop && !keep(s->desktop, ctx)) { free(s->desktop); s->desktop = NULL; s->docked = 0; }
}

void mak4_docking_clear(struct mak4_docking *s) {
	for (struct mak4_docking_entry *e = s->entries, *next; e; e = next) { next = e->next; free(e->key); free(e); }
	free(s->desktop);
	memset(s, 0, sizeof(*s));
}
