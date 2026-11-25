#include <stdlib.h>
#include <string.h>
#include "docking.h"

struct mak4_docking_entry {
	struct mak4_docking_entry *next;
	char *key;
	int docked;
};

int
mak4_docking_saved(const struct mak4_docking *state, const char *key)
{
	struct mak4_docking_entry *entry;
	for (entry = state->entries; entry; entry = entry->next)
		if (!strcmp(entry->key, key)) return entry->docked;
	return 0;
}

int mak4_docking_current(const struct mak4_docking *s, const char *k) {
	return s && k && s->desktop && !strcmp(s->desktop, k);
}

int
mak4_docking_adopt(struct mak4_docking *state, const char *key)
{
	char *copy;
	if (!state || !key || !*key || mak4_docking_current(state, key)) return 0;
	if (!(copy = strdup(key))) abort();
	free(state->desktop);
	state->desktop = copy;
	state->docked = mak4_docking_saved(state, key);
	return 1;
}

int
mak4_docking_set(struct mak4_docking *state, const char *key, int touching)
{
	struct mak4_docking_entry *entry;
	int next = !!touching;

	if (!state || !key || !*key)
		return 0;
	for (entry = state->entries; entry && strcmp(entry->key, key);
	     entry = entry->next)
		;
	if (!entry) {
		if (!next)
			return 0;
		if (!(entry = calloc(1, sizeof(*entry))) ||
		    !(entry->key = strdup(key)))
			abort();
		entry->next = state->entries;
		state->entries = entry;
	} else if (entry->docked == next) {
		if (mak4_docking_current(state, key))
			state->docked = next;
		return 0;
	}
	entry->docked = next;
	if (mak4_docking_current(state, key))
		state->docked = next;
	return 1;
}

int
mak4_docking_touch(struct mak4_docking *state, int touching)
{
	return mak4_docking_set(state, state ? state->desktop : NULL,
	                        touching);
}

void
mak4_docking_prune(struct mak4_docking *state,
                   int (*keep)(const char *, void *), void *context)
{
	struct mak4_docking_entry **link = &state->entries, *entry;
	while ((entry = *link)) {
		if (keep(entry->key, context)) { link = &entry->next; continue; }
		*link = entry->next;
		free(entry->key); free(entry);
	}
	if (state->desktop && !keep(state->desktop, context)) {
		free(state->desktop);
		state->desktop = NULL;
		state->docked = 0;
	}
}

void
mak4_docking_clear(struct mak4_docking *state)
{
	struct mak4_docking_entry *entry, *next;
	for (entry = state->entries; entry; entry = next) {
		next = entry->next;
		free(entry->key); free(entry);
	}
	free(state->desktop);
	memset(state, 0, sizeof(*state));
}
