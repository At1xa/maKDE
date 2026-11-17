#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "owner-set.h"

struct mak4_owner_member {
	int pid, present;
};

void
mak4_owner_set_begin(struct mak4_owner_set *set)
{
	size_t i;

	for (i = 0; i < set->count; i++)
		set->members[i].present = 0;
}

int
mak4_owner_set_seen(struct mak4_owner_set *set, int pid)
{
	struct mak4_owner_member *members;
	size_t i, capacity;

	for (i = 0; i < set->count; i++) {
		if (set->members[i].pid != pid)
			continue;
		set->members[i].present = 1;
		return 0;
	}
	if (set->count == set->capacity) {
		capacity = set->capacity ? set->capacity * 2 : 16;
		if (capacity < set->capacity ||
		    capacity > SIZE_MAX / sizeof(*members))
			return -1;
		members = realloc(set->members, capacity * sizeof(*members));
		if (!members)
			return -1;
		set->members = members;
		set->capacity = capacity;
	}
	set->members[set->count++] = (struct mak4_owner_member){pid, 1};
	return 1;
}

void
mak4_owner_set_end(struct mak4_owner_set *set, void (^exited)(int))
{
	size_t i, count = 0;

	for (i = 0; i < set->count; i++) {
		if (set->members[i].present)
			set->members[count++] = set->members[i];
		else if (exited)
			exited(set->members[i].pid);
	}
	set->count = count;
}

void
mak4_owner_set_clear(struct mak4_owner_set *set)
{
	free(set->members);
	*set = (struct mak4_owner_set){0};
}

int
mak4_owner_set_remove(struct mak4_owner_set *set, int pid)
{
	size_t i;

	for (i = 0; i < set->count; i++) {
		if (set->members[i].pid != pid)
			continue;
		set->members[i] = set->members[--set->count];
		return 1;
	}
	return 0;
}
