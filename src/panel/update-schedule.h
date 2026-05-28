/* Requires stdint.h. Main thread only; zero-initialize the scheduler. */
#ifndef MAK4_UPDATE_SCHEDULE_H
#define MAK4_UPDATE_SCHEDULE_H

enum { MAK4_UPDATE_MEASURE, MAK4_UPDATE_FRAMES, MAK4_UPDATE_COUNT };
struct mak4_update_schedule {
	uint64_t serial, pending[MAK4_UPDATE_COUNT];
	int coverage_dirty;
};

#ifdef __cplusplus
extern "C" {
#endif

uint64_t mak4_update_request(struct mak4_update_schedule *schedule, int kind,
    int coverage_changed);
/* A zero ticket consumes synchronous work and invalidates its callback. */
int mak4_update_begin(struct mak4_update_schedule *schedule, int kind,
    uint64_t ticket);
void mak4_update_invalidate(struct mak4_update_schedule *schedule);
int mak4_update_coverage(struct mak4_update_schedule *schedule);
void mak4_update_cancel(struct mak4_update_schedule *schedule);

#ifdef __cplusplus
}
#endif
#endif
