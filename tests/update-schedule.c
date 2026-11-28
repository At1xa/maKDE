#include "helpers.h"
#include <stdint.h>
#include "../src/panel/update-schedule.h"

static void frame_then_measure(int measure_first) {
	struct mak4_update_schedule s = {0};
	uint64_t frame = mak4_update_request(&s, MAK4_UPDATE_FRAMES, 1);
	uint64_t measure = mak4_update_request(&s, MAK4_UPDATE_MEASURE, 0), followup;
	int snaps = 0;

	CHECK(frame && measure);
	if (measure_first) { CHECK(mak4_update_begin(&s, MAK4_UPDATE_MEASURE, measure)); snaps += mak4_update_coverage(&s); }
	CHECK(mak4_update_begin(&s, MAK4_UPDATE_FRAMES, frame));
	followup = mak4_update_request(&s, MAK4_UPDATE_MEASURE, 0);
	if (!measure_first) { CHECK(!followup); followup = measure; }
	CHECK(mak4_update_begin(&s, MAK4_UPDATE_MEASURE, followup));
	CHECK(snaps + mak4_update_coverage(&s) == 1);
}

int main(void) {
	struct mak4_update_schedule s = {0};
	uint64_t frame, measure, rep;

	frame_then_measure(0); frame_then_measure(1);
	mak4_update_invalidate(&s);
	CHECK(mak4_update_begin(&s, MAK4_UPDATE_MEASURE, 0) && mak4_update_coverage(&s));
	frame = mak4_update_request(&s, MAK4_UPDATE_FRAMES, 0);
	CHECK(mak4_update_begin(&s, MAK4_UPDATE_FRAMES, frame));
	measure = mak4_update_request(&s, MAK4_UPDATE_MEASURE, 0);
	CHECK(mak4_update_begin(&s, MAK4_UPDATE_MEASURE, measure) && !mak4_update_coverage(&s));

	frame = mak4_update_request(&s, MAK4_UPDATE_FRAMES, 0);
	CHECK(!mak4_update_request(&s, MAK4_UPDATE_FRAMES, 1) && mak4_update_begin(&s, MAK4_UPDATE_FRAMES, frame) && mak4_update_coverage(&s));
	measure = mak4_update_request(&s, MAK4_UPDATE_MEASURE, 1);
	CHECK(mak4_update_begin(&s, MAK4_UPDATE_MEASURE, 0) && mak4_update_coverage(&s));
	rep = mak4_update_request(&s, MAK4_UPDATE_MEASURE, 0);
	CHECK(rep && rep != measure && !mak4_update_begin(&s, MAK4_UPDATE_MEASURE, measure) && mak4_update_begin(&s, MAK4_UPDATE_MEASURE, rep));
	frame = mak4_update_request(&s, MAK4_UPDATE_FRAMES, 1);
	measure = mak4_update_request(&s, MAK4_UPDATE_MEASURE, 0);
	mak4_update_cancel(&s);
	CHECK(!mak4_update_coverage(&s) && !mak4_update_begin(&s, MAK4_UPDATE_FRAMES, frame) && !mak4_update_begin(&s, MAK4_UPDATE_MEASURE, measure));
	rep = mak4_update_request(&s, MAK4_UPDATE_FRAMES, 1);
	CHECK(rep && rep != frame && !mak4_update_begin(&s, MAK4_UPDATE_FRAMES, frame) &&
	    mak4_update_begin(&s, MAK4_UPDATE_FRAMES, rep) && mak4_update_coverage(&s));
	puts("PASS: one coverage query per event batch, Space reuse, new-window invalidation and callback rejection after restart");
	return 0;
}
