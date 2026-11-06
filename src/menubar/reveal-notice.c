#include <stdlib.h>

#include "reveal-notice.h"

struct mak4_reveal_notice_entry {
	struct mak4_reveal_notice_entry *next;
	void *space;
	double amount;
};

int
mak4_reveal_notice(struct mak4_reveal_notices *state, void *space,
    double amount, int (*post)(void))
{
	struct mak4_reveal_notice_entry *entry;

	if (!space || !(amount >= 0 && amount <= 1))
		return 0;
	for (entry = state->entries; entry; entry = entry->next)
		if (entry->space == space)
			break;
	if (entry && entry->amount == amount)
		return 0;
	if (post()) {
		++state->failures;
		return -1;
	}
	++state->posts;
	if (!entry) {
		/* Without storage, send uncached wake-ups. */
		entry = malloc(sizeof(*entry));
		if (!entry)
			return 1;
		entry->space = space;
		entry->next = state->entries;
		state->entries = entry;
	}
	entry->amount = amount;
	return 1;
}

void
mak4_reveal_step(struct mak4_reveal_notices *state, void *space,
    unsigned connection, double (*read)(void *),
    void (*place)(void *, unsigned, double), int (*post)(void))
{
	double amount;

	if (!space)
		return;
	amount = read(space);
	if (!(amount >= 0 && amount <= 1))
		return;
	place(space, connection, amount);
	mak4_reveal_notice(state, space, amount, post);
}

void
mak4_reveal_notices_clear(struct mak4_reveal_notices *state)
{
	struct mak4_reveal_notice_entry *entry;

	while ((entry = state->entries)) {
		state->entries = entry->next;
		free(entry);
	}
}
