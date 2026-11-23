#include "helpers.h"
#include "../src/menubar/wifi-level.h"
#include <dispatch/dispatch.h>
#include <pthread.h>

static void (*in_take_hook)(void *ctx);
static void *in_take_ctx;

#include "../src/menubar/wifi-channel.c"

static int failures;
#undef CHECK
#define CHECK(c, ...) do { if (!(c)) { failures++; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const int levels[] = {-1, 0, 25, 50, 75, 100};

static long
rssi_for(int level)
{
	return level < 0 ? 0 : level == 0 ? -95 : level == 25 ? -85 :
	    level == 50 ? -70 : level == 75 ? -60 : -50;
}

enum { QCAP = 1024 };

struct bar {
	struct mak4_wifi_channel *channel;
	int q_count, shown, drains;
	uint32_t session;
};

static void
bar_init(struct bar *b)
{
	b->channel = mak4_wifi_channel_create();
	b->q_count = b->drains = 0;
	b->shown = -3;
	b->session = 0;
}

static void
bar_start(struct bar *b, int live)
{
	b->session = mak4_wifi_channel_start(b->channel);
	mak4_wifi_channel_follow(b->channel, "en0");
	mak4_wifi_channel_clear(b->channel);
	b->shown = live;
}

static void
bar_report(struct bar *b, long rssi, uint32_t from, const char *name)
{
	if (mak4_wifi_channel_post(b->channel, from ? from : b->session, name,
	    mak4_wifi_level(rssi)) && b->q_count < QCAP)
		b->q_count++;
}

static void
bar_drain(struct bar *b)
{
	while (b->q_count > 0) {
		int lvl = 0;
		b->q_count--;
		b->drains++;
		mak4_wifi_channel_rearm(b->channel);
		if (in_take_hook) {
			void (*fn)(void *) = in_take_hook;
			void *ctx = in_take_ctx;
			in_take_hook = NULL;
			in_take_ctx = NULL;
			fn(ctx);
		}
		if (mak4_wifi_channel_take(b->channel, &lvl))
			b->shown = lvl;
	}
}

struct old_bar { int queue[QCAP], head, tail, shown; };
struct late_ctx { struct bar *bar; int late; };
struct thread_ctx {
	struct mak4_wifi_channel *channel;
	uint32_t session;
	dispatch_queue_t main_queue;
	int *shownp, *drainsp, *seq;
	size_t len;
};

static void
late_post_fn(void *raw)
{
	struct late_ctx *lc = raw;
	bar_report(lc->bar, rssi_for(lc->late), 0, "en0");
}

static void *
wlan_thread(void *raw)
{
	struct thread_ctx *tc = raw;

	for (size_t i = 0; i < tc->len; i++) {
		if (mak4_wifi_channel_post(tc->channel, tc->session, "en0",
		    mak4_wifi_level(rssi_for(tc->seq[i])))) {
			dispatch_async(tc->main_queue, ^{
				int t = 0;
				(*tc->drainsp)++;
				mak4_wifi_channel_rearm(tc->channel);
				if (mak4_wifi_channel_take(tc->channel, &t))
					*tc->shownp = t;
			});
		}
		if ((i & 3) == 0)
			sched_yield();
	}
	return NULL;
}

int
main(void)
{
	{
		struct mak4_wifi_channel *c = mak4_wifi_channel_create();
		uint32_t old, live;

		CHECK(!mak4_wifi_channel_request_read(c, 0), "unstarted read accepted");
		old = mak4_wifi_channel_start(c);
		CHECK(mak4_wifi_channel_request_read(c, old), "first read not queued");
		CHECK(!mak4_wifi_channel_request_read(c, old), "duplicate read queued");
		live = mak4_wifi_channel_start(c);
		CHECK(mak4_wifi_channel_request_read(c, live), "new session read not queued");
		CHECK(!mak4_wifi_channel_request_read(c, old), "stale read replaced live read");
		CHECK(!mak4_wifi_channel_begin_read(c, old), "stale read remained current");
		CHECK(!mak4_wifi_channel_request_read(c, live), "stale drain cleared live read");
		CHECK(mak4_wifi_channel_begin_read(c, live), "live read rejected");
		CHECK(mak4_wifi_channel_request_read(c, live), "read did not rearm before refresh");
		mak4_wifi_channel_stop(c);
		CHECK(!mak4_wifi_channel_begin_read(c, live), "stopped read remained current");
		CHECK(!mak4_wifi_channel_request_read(c, mak4_wifi_channel_session(c)), "stopped read queued");
		mak4_wifi_channel_destroy(c);
	}

	for (long rssi = -130; rssi <= 20; rssi++) {
		long s = 2 * (rssi + 100);
		int old = rssi >= 0 ? -1 : s <= 0 ? 0 : s >= 100 ? 100 :
		    s < 13 ? 0 : s < 38 ? 25 : s < 63 ? 50 : s < 88 ? 75 : 100;
		CHECK(mak4_wifi_level(rssi) == old, "rssi %ld: %d, was %d",
		    rssi, mak4_wifi_level(rssi), old);
	}
	{
		static const struct { long rssi; int level; } edges[] = {
			{-94, 0}, {-93, 25}, {-82, 25}, {-81, 50}, {-69, 50},
			{-70, 50}, {-68, 75}, {-57, 75}, {-56, 100}, {-1, 100}, {0, -1}
		};
		for (size_t i = 0; i < TEST_LEN(edges); i++)
			CHECK(mak4_wifi_level(edges[i].rssi) == edges[i].level,
			    "rssi %ld -> %d, want %d", edges[i].rssi,
			    mak4_wifi_level(edges[i].rssi), edges[i].level);
	}

	{
		int old_stale = 0;
		for (size_t fi = 0; fi < 6; fi++)
			for (size_t oi = 0; oi < 6; oi++) {
				int from = levels[fi], out = levels[oi];
				struct old_bar old = {{0}, 0, 0, from};
				struct bar bar;

				if (out == from) continue;
				for (int pass = 0; pass < 2; pass++) {
					int lvl = mak4_wifi_level(rssi_for(pass ? from : out));
					if (lvl != old.shown && old.tail < QCAP)
						old.queue[old.tail++] = lvl;
				}
				while (old.head < old.tail)
					old.shown = old.queue[old.head++];
				old_stale += (old.shown != from);

				bar_init(&bar);
				bar_start(&bar, from);
				bar_report(&bar, rssi_for(out), 0, "en0");
				bar_report(&bar, rssi_for(from), 0, "en0");
				bar_drain(&bar);
				CHECK(bar.shown == from, "%d -> %d -> %d shows %d", from, out, from, bar.shown);
				CHECK(bar.drains == 1, "%d -> %d -> %d: %d drains for one burst",
				    from, out, from, bar.drains);
				mak4_wifi_channel_destroy(bar.channel);
			}
		CHECK(old_stale == 30,
		    "the old code should go stale in all 30 out-and-back bursts, did in %d", old_stale);
	}

	for (size_t ai = 0; ai < 6; ai++)
	for (size_t bi = 0; bi < 6; bi++)
	for (size_t ci = 0; ci < 6; ci++)
	for (size_t si = 0; si < 6; si++) {
		int seq[3] = {levels[ai], levels[bi], levels[ci]}, start = levels[si];
		struct bar burst, steps;

		bar_init(&burst);
		bar_start(&burst, start);
		for (int k = 0; k < 3; k++)
			bar_report(&burst, rssi_for(seq[k]), 0, "en0");
		bar_drain(&burst);
		CHECK(burst.shown == seq[2], "burst %d %d %d from %d shows %d",
		    seq[0], seq[1], seq[2], start, burst.shown);
		CHECK(burst.drains == 1, "burst: %d drains", burst.drains);
		mak4_wifi_channel_destroy(burst.channel);

		bar_init(&steps);
		bar_start(&steps, start);
		for (int k = 0; k < 3; k++) {
			bar_report(&steps, rssi_for(seq[k]), 0, "en0");
			bar_drain(&steps);
			CHECK(steps.shown == seq[k], "step %d shows %d", seq[k], steps.shown);
		}
		mak4_wifi_channel_destroy(steps.channel);
	}

	for (size_t li = 0; li < 6; li++) {
		struct bar bar;
		struct late_ctx lc = {&bar, levels[li]};

		bar_init(&bar);
		bar_start(&bar, 50);
		bar_report(&bar, rssi_for(75), 0, "en0");
		in_take_hook = late_post_fn;
		in_take_ctx = &lc;
		bar_drain(&bar);
		CHECK(bar.shown == lc.late, "report during a drain: %d shows %d", lc.late, bar.shown);
		mak4_wifi_channel_destroy(bar.channel);
	}

	{
		struct bar bar;
		bar_init(&bar);
		bar_start(&bar, 50);
		bar_report(&bar, rssi_for(75), 0, "en0");
		mak4_wifi_channel_clear(bar.channel);
		bar.shown = 25;
		bar_drain(&bar);
		CHECK(bar.shown == 25, "stale report after re-read shows %d", bar.shown);
		mak4_wifi_channel_destroy(bar.channel);
	}

	for (size_t si = 0; si < 6; si++)
	for (size_t li = 0; li < 6; li++) {
		int stale = levels[si], live = levels[li];
		struct bar bar;
		uint32_t old, before;

		bar_init(&bar);
		bar_start(&bar, 50);
		old = bar.session;
		bar_report(&bar, rssi_for(stale), 0, "en0");
		mak4_wifi_channel_stop(bar.channel);
		bar_drain(&bar);
		CHECK(bar.shown == 50, "report drained after stop shows %d", bar.shown);
		bar_report(&bar, rssi_for(stale), old, "en0");
		CHECK(bar.q_count == 0, "report after stop was queued");
		bar_start(&bar, live);
		CHECK(bar.session != old, "restart reused session %u", old);
		bar_report(&bar, rssi_for(stale), old, "en0");
		bar_drain(&bar);
		CHECK(bar.shown == live, "old session's %d after restart shows %d, want %d",
		    stale, bar.shown, live);
		bar_report(&bar, rssi_for(stale), 0, "en0");
		bar_drain(&bar);
		CHECK(bar.shown == stale, "new session's %d shows %d", stale, bar.shown);
		bar_report(&bar, rssi_for(live == 100 ? 0 : 100), 0, "en0");
		before = bar.session;
		mak4_wifi_channel_stop(bar.channel);
		bar_start(&bar, live);
		bar_drain(&bar);
		CHECK(bar.shown == live && bar.session != before, "report across restart shows %d", bar.shown);
		mak4_wifi_channel_destroy(bar.channel);
	}

	{
		struct mak4_wifi_channel *c = mak4_wifi_channel_create();
		uint32_t a, b;
		int dummy = 0;

		mak4_wifi_channel_follow(c, "en0");
		CHECK(!mak4_wifi_channel_post(c, 0, "en0", 50), "unstarted session posted");
		a = mak4_wifi_channel_start(c);
		b = mak4_wifi_channel_start(c);
		CHECK(a && b && a != b, "sessions %u %u", a, b);
		mak4_wifi_channel_follow(c, "en0");
		CHECK(!mak4_wifi_channel_post(c, a, "en0", 50), "superseded session posted");
		mak4_wifi_channel_stop(c);
		CHECK(!mak4_wifi_channel_post(c, mak4_wifi_channel_session(c), "en0", 50),
		    "stopped session token posted");
		CHECK(!mak4_wifi_channel_post(c, b, "en0", 50) && !mak4_wifi_channel_take(c, &dummy),
		    "stopped session posted");
		mak4_wifi_channel_destroy(c);
	}

	{
		struct bar bar;
		bar_init(&bar);
		bar_start(&bar, 50);
		bar_report(&bar, rssi_for(100), 0, "en1");
		CHECK(bar.q_count == 0, "another interface's report was queued");
		bar_report(&bar, rssi_for(75), 0, NULL);
		bar_drain(&bar);
		CHECK(bar.shown == 75, "nameless report shows %d", bar.shown);
		mak4_wifi_channel_follow(bar.channel, "");
		bar_report(&bar, rssi_for(25), 0, "en0");
		CHECK(bar.q_count == 0, "report with no interface was queued");
		mak4_wifi_channel_follow(bar.channel, "en1");
		bar_report(&bar, rssi_for(25), 0, "en1");
		bar_drain(&bar);
		CHECK(bar.shown == 25, "report for the new interface shows %d", bar.shown);
		mak4_wifi_channel_destroy(bar.channel);

		bar_init(&bar);
		bar_start(&bar, 50);
		bar_report(&bar, -50, 0, "en0");
		mak4_wifi_channel_follow(bar.channel, "");
		bar.shown = -2;
		bar_report(&bar, -50, 0, "en0");
		bar_drain(&bar);
		CHECK(bar.shown == -2, "quality report overwrote radio-off state");
		mak4_wifi_channel_follow(bar.channel, "en1");
		bar.shown = 25;
		bar_report(&bar, -50, bar.session, "en0");
		bar_drain(&bar);
		CHECK(bar.shown == 25, "old interface overwrote fresh interface state");
		bar_report(&bar, -50, bar.session, "en1");
		bar_drain(&bar);
		CHECK(bar.shown == 100, "new interface reports did not resume");
		mak4_wifi_channel_destroy(bar.channel);
	}

	srand(7);
	for (int run = 0; run < 300; run++) {
		struct mak4_wifi_channel *channel = mak4_wifi_channel_create();
		uint32_t session = mak4_wifi_channel_start(channel);
		dispatch_queue_t main_queue = dispatch_queue_create("main", DISPATCH_QUEUE_SERIAL);
		int shown = -3, drains = 0, seq[200];
		size_t len = 1 + (size_t)(rand() % 200);
		struct thread_ctx tc = {channel, session, main_queue, &shown, &drains, seq, len};
		pthread_t wlan;

		mak4_wifi_channel_follow(channel, "en0");
		for (size_t i = 0; i < len; i++)
			seq[i] = levels[rand() % 6];
		pthread_create(&wlan, NULL, wlan_thread, &tc);
		pthread_join(wlan, NULL);
		dispatch_sync(main_queue, ^{});
		CHECK(shown == seq[len - 1], "run %d: shows %d, last report %d", run, shown, seq[len - 1]);
		CHECK(drains <= (int)len, "run %d: %d drains for %zu reports", run, drains, len);
		dispatch_release(main_queue);
		mak4_wifi_channel_destroy(channel);
	}

	if (failures) {
		printf("wifi-events: %d failures\n", failures);
		return 1;
	}
	printf("PASS: wifi events: mapping, out-and-back bursts, stale sessions, interfaces, threads\n");
	return 0;
}
