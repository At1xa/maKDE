#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "docking.h"
#include "space-state.h"
#include "space-reveal.h"

struct mak4_space_entry {
	struct mak4_space_entry *next;
	char *key;
	pid_t front, owner;
	uint64_t reveal_space;
	double reveal;
	int reveal_valid;
};

static struct mak4_space_entry *
find(const struct mak4_space_state *state, const char *key)
{
	struct mak4_space_entry *entry;

	for (entry = state->entries; entry; entry = entry->next)
		if (!strcmp(entry->key, key))
			return entry;
	return NULL;
}

static struct mak4_space_entry *
insert(struct mak4_space_state *state, const char *key)
{
	struct mak4_space_entry **link = &state->entries, *entry;

	while (*link && strcmp((*link)->key, key) < 0)
		link = &(*link)->next;
	if (*link && !strcmp((*link)->key, key))
		return *link;
	if (!(entry = calloc(1, sizeof(*entry))) ||
	    !(entry->key = strdup(key)))
		abort();
	entry->next = *link;
	*link = entry;
	return entry;
}

double
mak4_space_reveal(struct mak4_space_state *state, const char *key,
    uint64_t space, int refresh)
{
	struct mak4_space_entry *entry = insert(state, key);
	double value;

	if (entry->reveal_space != space) {
		entry->reveal_space = space;
		entry->reveal = 0;
		entry->reveal_valid = 0;
	}
	if (refresh || !entry->reveal_valid) {
		value = mak4_space_reveal_read(space);
		if (value >= 0 && value <= 1) {
			entry->reveal = value;
			entry->reveal_valid = 1;
		}
	}
	return entry->reveal;
}

void
mak4_space_reveals_invalidate(struct mak4_space_state *state)
{
	struct mak4_space_entry *entry;

	for (entry = state->entries; entry; entry = entry->next)
		entry->reveal_valid = 0;
}

void
mak4_space_reveals_reset(struct mak4_space_state *state)
{
	struct mak4_space_entry *entry;

	for (entry = state->entries; entry; entry = entry->next) {
		entry->reveal = 0;
		entry->reveal_valid = 0;
	}
}

pid_t
mak4_space_front(const struct mak4_space_state *state, const char *key)
{
	struct mak4_space_entry *entry = find(state, key);

	return entry ? entry->front : 0;
}

pid_t
mak4_space_owner(const struct mak4_space_state *state, const char *key)
{
	struct mak4_space_entry *entry = find(state, key);

	return entry ? entry->owner : 0;
}

size_t
mak4_space_count(const struct mak4_space_state *state)
{
	struct mak4_space_entry *entry;
	size_t count = 0;

	for (entry = state->entries; entry; entry = entry->next)
		count++;
	return count;
}

void
mak4_space_set_front(struct mak4_space_state *state, const char *key,
    pid_t pid)
{
	insert(state, key)->front = pid;
}

pid_t
mak4_space_select_owner(struct mak4_space_state *state, const char *key,
    pid_t fallback)
{
	struct mak4_space_entry *entry = insert(state, key);

	entry->owner = entry->front > 0 ? entry->front : fallback;
	return entry->owner;
}

void
mak4_space_forget_pid(struct mak4_space_state *state, pid_t pid)
{
	struct mak4_space_entry *entry;

	for (entry = state->entries; entry; entry = entry->next) {
		if (entry->front == pid)
			entry->front = 0;
		if (entry->owner == pid)
			entry->owner = 0;
	}
}

static int
keep(const char *key, void *context)
{
	CFStringRef string = CFStringCreateWithCString(NULL, key,
	    kCFStringEncodingUTF8);
	int present;

	if (!string)
		abort();
	present = CFSetContainsValue(context, string);
	CFRelease(string);
	return present;
}

void
mak4_space_retain(struct mak4_space_state *state, struct mak4_docking *docking,
    CFSetRef keys)
{
	struct mak4_space_entry **link = &state->entries, *entry;

	if (!keys || !CFSetGetCount(keys))
		return;
	while ((entry = *link)) {
		if (keep(entry->key, (void *)keys)) {
			link = &entry->next;
			continue;
		}
		*link = entry->next;
		free(entry->key);
		free(entry);
	}
	mak4_docking_prune(docking, keep, (void *)keys);
}

CFStringRef
mak4_space_fronts(const struct mak4_space_state *state)
{
	CFMutableStringRef message = CFStringCreateMutable(NULL, 0);
	struct mak4_space_entry *entry;
	CFStringRef key;

	if (!message)
		abort();
	for (entry = state->entries; entry; entry = entry->next) {
		if (entry->front <= 0)
			continue;
		key = CFStringCreateWithCString(NULL, entry->key,
		    kCFStringEncodingUTF8);
		if (!key)
			abort();
		CFStringAppendFormat(message, NULL, CFSTR("%@%@=%d"),
		    CFStringGetLength(message) ? CFSTR(" ") : CFSTR(""),
		    key, entry->front);
		CFRelease(key);
	}
	return message;
}

void
mak4_space_clear(struct mak4_space_state *state)
{
	struct mak4_space_entry *entry, *next;

	for (entry = state->entries; entry; entry = next) {
		next = entry->next;
		free(entry->key);
		free(entry);
	}
	state->entries = NULL;
}

int
mak4_space_merge_fronts(struct mak4_space_state *dst,
    const struct mak4_space_state *src)
{
	struct mak4_space_entry *entry;
	int changed = 0;

	for (entry = src->entries; entry; entry = entry->next) {
		if (entry->front > 0 && !mak4_space_front(dst, entry->key)) {
			mak4_space_set_front(dst, entry->key, entry->front);
			changed = 1;
		}
	}
	return changed;
}
