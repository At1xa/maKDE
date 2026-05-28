#include <stdint.h>

#include "update-schedule.h"

uint64_t
mak4_update_request(struct mak4_update_schedule *schedule, int kind,
    int coverage_changed)
{
	schedule->coverage_dirty |= coverage_changed != 0;
	if (schedule->pending[kind])
		return 0;
	if (!++schedule->serial)
		++schedule->serial;
	return schedule->pending[kind] = schedule->serial;
}

int
mak4_update_begin(struct mak4_update_schedule *schedule, int kind,
    uint64_t ticket)
{
	if (ticket && schedule->pending[kind] != ticket)
		return 0;
	schedule->pending[kind] = 0;
	return 1;
}

void
mak4_update_invalidate(struct mak4_update_schedule *schedule)
{
	schedule->coverage_dirty = 1;
}

int
mak4_update_coverage(struct mak4_update_schedule *schedule)
{
	int dirty = schedule->coverage_dirty;

	schedule->coverage_dirty = 0;
	return dirty;
}

void
mak4_update_cancel(struct mak4_update_schedule *schedule)
{
	int kind;

	for (kind = 0; kind < MAK4_UPDATE_COUNT; kind++)
		schedule->pending[kind] = 0;
	schedule->coverage_dirty = 0;
}
