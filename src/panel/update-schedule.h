/* Requires stdint.h. Main thread only; zero-initialize the scheduler. */
#ifndef MKD_UPDATE_SCHEDULE_H
#define MKD_UPDATE_SCHEDULE_H

enum { MKD_UPDATE_MEASURE, MKD_UPDATE_FRAMES, MKD_UPDATE_COUNT };
struct mkd_update_schedule {
	uint64_t serial, pending[MKD_UPDATE_COUNT];
	int coverage_dirty;
};

uint64_t mkd_update_request(struct mkd_update_schedule *schedule, int kind,
    int coverage_changed);
/* A zero ticket consumes synchronous work and invalidates its callback. */
int mkd_update_begin(struct mkd_update_schedule *schedule, int kind,
    uint64_t ticket);
void mkd_update_invalidate(struct mkd_update_schedule *schedule);
int mkd_update_coverage(struct mkd_update_schedule *schedule);
void mkd_update_cancel(struct mkd_update_schedule *schedule);

#endif
