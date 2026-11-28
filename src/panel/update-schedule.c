#include <stdint.h>
#include "update-schedule.h"

uint64_t mak4_update_request(struct mak4_update_schedule *s, int kind, int coverage_changed) {
	s->coverage_dirty |= coverage_changed != 0;
	if (s->pending[kind]) return 0;
	if (!++s->serial) ++s->serial;
	return s->pending[kind] = s->serial;
}

int mak4_update_begin(struct mak4_update_schedule *s, int kind, uint64_t ticket) {
	if (ticket && s->pending[kind] != ticket) return 0;
	s->pending[kind] = 0;
	return 1;
}

void mak4_update_invalidate(struct mak4_update_schedule *s) { s->coverage_dirty = 1; }
int mak4_update_coverage(struct mak4_update_schedule *s) { int d = s->coverage_dirty; s->coverage_dirty = 0; return d; }

void mak4_update_cancel(struct mak4_update_schedule *s) {
	for (int k = 0; k < MAK4_UPDATE_COUNT; k++) s->pending[k] = 0;
	s->coverage_dirty = 0;
}
