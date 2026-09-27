#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/update-schedule.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static void
frame_then_measure(int measure_first)
{
	struct mak4_update_schedule schedule = {0};
	uint64_t frame, measure, followup;
	int snapshots = 0;

	frame = mak4_update_request(&schedule, MAK4_UPDATE_FRAMES, 1);
	measure = mak4_update_request(&schedule, MAK4_UPDATE_MEASURE, 0);
	CHECK(frame && measure);
	if (measure_first) {
		CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE,
		    measure));
		snapshots += mak4_update_coverage(&schedule);
	}
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_FRAMES, frame));
	followup = mak4_update_request(&schedule, MAK4_UPDATE_MEASURE, 0);
	if (!measure_first) {
		CHECK(!followup);
		followup = measure;
	}
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE, followup));
	snapshots += mak4_update_coverage(&schedule);
	CHECK(snapshots == 1);
}

int
main(void)
{
	struct mak4_update_schedule schedule = {0};
	uint64_t frame, measure, replacement;

	frame_then_measure(0);
	frame_then_measure(1);
	/* A Space switch measures before native-frame discovery completes. */
	mak4_update_invalidate(&schedule);
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE, 0));
	CHECK(mak4_update_coverage(&schedule));
	frame = mak4_update_request(&schedule, MAK4_UPDATE_FRAMES, 0);
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_FRAMES, frame));
	measure = mak4_update_request(&schedule, MAK4_UPDATE_MEASURE, 0);
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE, measure));
	CHECK(!mak4_update_coverage(&schedule));
	/* A new window still invalidates an already queued frame refresh. */
	frame = mak4_update_request(&schedule, MAK4_UPDATE_FRAMES, 0);
	CHECK(!mak4_update_request(&schedule, MAK4_UPDATE_FRAMES, 1));
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_FRAMES, frame));
	CHECK(mak4_update_coverage(&schedule));
	measure = mak4_update_request(&schedule, MAK4_UPDATE_MEASURE, 1);
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE, 0));
	CHECK(mak4_update_coverage(&schedule));
	replacement = mak4_update_request(&schedule, MAK4_UPDATE_MEASURE, 0);
	CHECK(replacement && replacement != measure);
	CHECK(!mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE, measure));
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE, replacement));
	frame = mak4_update_request(&schedule, MAK4_UPDATE_FRAMES, 1);
	measure = mak4_update_request(&schedule, MAK4_UPDATE_MEASURE, 0);
	mak4_update_cancel(&schedule);
	CHECK(!mak4_update_coverage(&schedule));
	CHECK(!mak4_update_begin(&schedule, MAK4_UPDATE_FRAMES, frame));
	CHECK(!mak4_update_begin(&schedule, MAK4_UPDATE_MEASURE, measure));
	replacement = mak4_update_request(&schedule, MAK4_UPDATE_FRAMES, 1);
	CHECK(replacement && replacement != frame);
	CHECK(!mak4_update_begin(&schedule, MAK4_UPDATE_FRAMES, frame));
	CHECK(mak4_update_begin(&schedule, MAK4_UPDATE_FRAMES, replacement));
	CHECK(mak4_update_coverage(&schedule));
	puts("PASS: one coverage query per event batch, Space reuse, "
	    "new-window invalidation and callback rejection after restart");
	return 0;
}
