/* Exercise queued delivery without registering a native connection. */
#define TEST_FOUNDATION
#include "../src/panel/window-events.c"
#include "helpers.h"

static unsigned requests, deliveries, changes;
static int reject;
static uint32_t last_window;

static int
subscribe(int connection, const uint32_t *ids, uint32_t count)
{
	uint32_t i;

	CHECK(connection == 1);
	CHECK(!count || (ids && ids[0]));
	for (i = 1; i < count; i++)
		CHECK(ids[i] > ids[i - 1]);
	requests++;
	return reject;
}

static int
done(void *context)
{
	return *(int *)context;
}

static void
drain(void)
{
	__block int completed = 0;

	dispatch_async(dispatch_get_main_queue(), ^{
	  completed = 1;
	});
	CHECK(test_pump_runloop_until(done, &completed, 1));
}

static WindowEvents *
new_events(void)
{
	WindowEvents *events = calloc(1, sizeof(*events));

	CHECK(events && !current_events);
	events->refs = 1;
	events->connection = 1;
	events->token = ++serial;
	events->callback = Block_copy(^(uint32_t type, uint32_t window) {
	  deliveries++;
	  last_window = window;
	  if (type == WINDOW_REFRESH)
		  mak4_window_events_stop(current_events);
	});
	current_events = events;
	return events;
}

static void
test_windows(void)
{
	uint32_t ids[] = { 9, 0, 2, 9 }, sorted[] = { 2, 9 }, other = 7;
	WindowEvents *events = new_events();
	void *token = (void *)events->token;

	sky.req = subscribe;
	CHECK(mak4_window_events_watch(events, NULL, 1) == -1);
	CHECK(mak4_window_events_watch(events, ids, 4) == 1);
	CHECK(ids[0] == 9 && ids[1] == 0 && ids[2] == 2 && ids[3] == 9);
	CHECK(mak4_window_events_watch(events, sorted, 2) == 0);
	CHECK(mak4_window_events_watch(events, ids, 4) == 0 && requests == 1);
	CHECK(mak4_window_events_watch(events, ids, 4) == 0 && requests == 1);
	reject = 1;
	CHECK(mak4_window_events_watch(events, &other, 1) == -1);
	CHECK(mak4_window_events_watch(events, &other, 1) == -1);
	CHECK(mak4_window_events_watch(events, sorted, 2) == 0 &&
	      requests == 3);
	receive_event(WINDOW_MOVED, &sorted[0], 4, token);
	receive_event(WINDOW_MOVED, &sorted[1], 4, token);
	receive_event(WINDOW_MOVED, &other, 4, token);
	drain();
	CHECK(deliveries == 1 && last_window == 9);
	reject = 0;
	receive_event(WINDOW_MOVED, &sorted[0], 4, token);
	CHECK(mak4_window_events_watch(events, &other, 1) == 1);
	drain();
	CHECK(deliveries == 1);
	CHECK(mak4_window_events_watch(events, sorted, 2) == 1);
	CHECK(mak4_window_events_watch(events, NULL, 0) == 1);
	CHECK(mak4_window_events_watch(events, NULL, 0) == 0);
	CHECK(mak4_window_events_watch(events, &other, 1) == 1);
	receive_event(WINDOW_OFFSCREEN, &other, 4, token);
	mak4_window_events_stop(events);
	events = new_events();
	receive_event(WINDOW_REFRESH, &other, 4, token);
	drain();
	CHECK(deliveries == 1);
	receive_event(WINDOW_REFRESH, &other, 4, (void *)events->token);
	drain();
	CHECK(deliveries == 2 && !current_events);
}

static void *
new_notice(void)
{
	StatusNotice *notice = calloc(1, sizeof(*notice));

	CHECK(notice && !notices);
	notice->refs = 1;
	notice->token = ++serial;
	notice->callback = Block_copy(^{
	  changes++;
	  if (changes == 2)
		  mak4_status_notice_stop(notices);
	});
	notices = notice;
	return (void *)notice->token;
}

static void
test_notices(void)
{
	void *old = new_notice(), *current;

	receive_notice(STATUS_CHANGED, NULL, 0, old);
	receive_notice(STATUS_CHANGED, NULL, 0, old);
	drain();
	CHECK(changes == 1);
	receive_notice(STATUS_CHANGED, NULL, 0, old);
	mak4_status_notice_stop(notices);
	current = new_notice();
	receive_notice(STATUS_CHANGED, NULL, 0, old);
	drain();
	CHECK(changes == 1);
	receive_notice(STATUS_CHANGED, NULL, 0, current);
	drain();
	CHECK(changes == 2 && !notices);
}

int
main(void)
{
	test_windows();
	test_notices();
	puts("PASS: subscription rollback, coalescing, withdrawal, stale "
	     "tokens and callback shutdown");
	return 0;
}
