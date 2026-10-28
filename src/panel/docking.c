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
		if (!strcmp(entry->key, key))
			return entry->docked;
	return 0;
}

int
mak4_docking_current(const struct mak4_docking *state, const char *key)
{
	return state->desktop && !strcmp(state->desktop, key);
}

int
mak4_docking_adopt(struct mak4_docking *state, const char *key)
{
	char *copy;

	if (mak4_docking_current(state, key))
		return 0;
	if (!(copy = strdup(key)))
		abort();
	free(state->desktop);
	state->desktop = copy;
	state->docked = mak4_docking_saved(state, key);
	return 1;
}

int
mak4_docking_touch(struct mak4_docking *state, int touching)
{
	struct mak4_docking_entry *entry;

	if (!state->desktop || !*state->desktop ||
	    state->docked == !!touching)
		return 0;
	for (entry = state->entries; entry; entry = entry->next)
		if (!strcmp(entry->key, state->desktop))
			break;
	if (!entry) {
		if (!(entry = calloc(1, sizeof(*entry))) ||
		    !(entry->key = strdup(state->desktop)))
			abort();
		entry->next = state->entries;
		state->entries = entry;
	}
	entry->docked = state->docked = !!touching;
	return 1;
}

void
mak4_docking_prune(struct mak4_docking *state,
    int (*keep)(const char *, void *), void *context)
{
	struct mak4_docking_entry **link = &state->entries, *entry;

	while ((entry = *link)) {
		if (keep(entry->key, context)) {
			link = &entry->next;
			continue;
		}
		*link = entry->next;
		free(entry->key);
		free(entry);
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
		free(entry->key);
		free(entry);
	}
	free(state->desktop);
	memset(state, 0, sizeof(*state));
}
