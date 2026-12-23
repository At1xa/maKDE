/* Pure C/CF panel tests (no AppKit): tray-grid, window-subscriptions,
 * tiling-reserve, deterministic native-overview model-checker, and
 * status-order / tray-layout strict weak ordering proofs. */
#define TEST_FOUNDATION
#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "helpers.h"
#include "../src/menubar/image-uuid.h"
#include "../src/menubar/menubar-items.h"
#include "../src/menubar/status-order.h"
#include "../src/objc-hook.h"
#include "../src/overview/tiling-reserve.h"
#include "../src/panel/tray-grid.h"
#include "../src/panel/tray-layout.h"

/* =========================================================================
 * 1. Window subscriptions & status notices (in-process seam)
 * ========================================================================= */

#include "../src/panel/window-events.c"

static unsigned ws_requests, ws_deliveries, ws_changes;
static int ws_reject;
static uint32_t ws_last_window;
static uint32_t ws_last_ids[32];
static uint32_t ws_last_count;

static int
ws_subscribe(int connection, const uint32_t *ids, uint32_t count)
{
	uint32_t i;

	CHECK(connection == 1);
	CHECK(!count || (ids && ids[0]));
	for (i = 1; i < count; i++)
		CHECK(ids[i] > ids[i - 1]);
	CHECK(count <= TEST_LEN(ws_last_ids));
	ws_last_count = count;
	if (count)
		memcpy(ws_last_ids, ids, count * sizeof(*ids));
	ws_requests++;
	return ws_reject;
}

static int
ws_flag_done(void *ctx)
{
	return *(int *)ctx;
}

static void
ws_drain(void)
{
	__block int completed = 0;

	dispatch_async(dispatch_get_main_queue(), ^{
	  completed = 1;
	  test_runloop_signal();
	});
	CHECK(test_drain_runloop_until(ws_flag_done, &completed, 1.0));
}

static WindowEvents *
ws_new_events(void)
{
	WindowEvents *events = calloc(1, sizeof(*events));

	CHECK(events && !current_events);
	events->refs = 1;
	events->connection = 1;
	events->token = ++serial;
	events->callback = Block_copy(^(uint32_t type, uint32_t window) {
	  ws_deliveries++;
	  ws_last_window = window;
	  if (type == MKD_WIN_EVENT_REFRESH)
		  mkd_window_events_stop(current_events);
	});
	current_events = events;
	return events;
}

static void
ws_swap(uint32_t *a, uint32_t *b)
{
	uint32_t t = *a;

	*a = *b;
	*b = t;
}

static int
ws_next_perm(uint32_t *a, size_t n)
{
	size_t i, j;

	if (n < 2)
		return 0;
	i = n - 2;
	while (a[i] >= a[i + 1]) {
		if (i == 0)
			return 0;
		i--;
	}
	j = n - 1;
	while (a[j] <= a[i])
		j--;
	ws_swap(&a[i], &a[j]);
	for (i++, j = n - 1; i < j; i++, j--)
		ws_swap(&a[i], &a[j]);
	return 1;
}

static void
test_window_subscriptions(void)
{
	static const uint32_t canon[4] = { 2, 5, 9, 17 };
	static const uint32_t zeros[4] = { 0, 0, 0, 0 };
	uint32_t perm[4] = { 2, 5, 9, 17 };
	uint32_t snap[10], buf[10], other = 7;
	WindowEvents *events;
	void *token;
	unsigned req_before, perms = 0;
	size_t i;

	ws_requests = 0;
	ws_deliveries = 0;
	ws_changes = 0;
	ws_reject = 0;
	ws_last_window = 0;
	events = ws_new_events();
	token = (void *)events->token;
	sky.req = ws_subscribe;

	/* Invalid arguments fail closed without calling sky.req. */
	CHECK(mkd_window_events_watch(NULL, canon, 4) == -1);
	CHECK(mkd_window_events_watch(events, NULL, 1) == -1);
	CHECK(mkd_window_events_watch(events, canon,
	                              (size_t)UINT32_MAX + 1u) == -1);
	CHECK(ws_requests == 0);

	/* All-zero arrays normalize to empty and match watch(NULL, 0). */
	CHECK(mkd_window_events_watch(events, zeros, 1) == 0);
	CHECK(mkd_window_events_watch(events, zeros, 4) == 0);
	CHECK(mkd_window_events_watch(events, NULL, 0) == 0);
	CHECK(ws_requests == 0);

	/* All 24 permutations + zero/duplicate padding: first installs,
	 * rest are no-ops, input buffers stay immutable, subscribe() sees
	 * strictly ascending nonzero canon. */
	do {
		buf[0] = 0;
		buf[1] = perm[0];
		buf[2] = perm[1];
		buf[3] = perm[0];
		buf[4] = 0;
		buf[5] = perm[2];
		buf[6] = perm[3];
		buf[7] = perm[3];
		buf[8] = 0;
		buf[9] = perm[1];
		memcpy(snap, buf, sizeof(buf));
		if (perms == 0) {
			CHECK(mkd_window_events_watch(events, buf, 10) == 1);
			CHECK(ws_requests == 1 && ws_last_count == 4);
			for (i = 0; i < 4; i++)
				CHECK(ws_last_ids[i] == canon[i]);
		} else {
			req_before = ws_requests;
			CHECK(mkd_window_events_watch(events, buf, 10) == 0);
			CHECK(ws_requests == req_before);
		}
		CHECK(memcmp(buf, snap, sizeof(buf)) == 0);
		CHECK(mkd_window_events_watch(events, perm, 4) == 0);
		CHECK(ws_requests == 1);
		perms++;
	} while (ws_next_perm(perm, 4));
	CHECK(perms == 24);

	/* Failed sky.req leaves prior active set intact. */
	ws_reject = 1;
	CHECK(mkd_window_events_watch(events, &other, 1) == -1);
	CHECK(mkd_window_events_watch(events, &other, 1) == -1);
	CHECK(mkd_window_events_watch(events, canon, 4) == 0 &&
	      ws_requests == 3);

	/* Event coalescing and filtering against intact active set. */
	receive_event(MKD_WIN_EVENT_MOVED, (void *)&canon[0], 4, token);
	receive_event(MKD_WIN_EVENT_MOVED, (void *)&canon[2], 4, token);
	receive_event(MKD_WIN_EVENT_MOVED, &other, 4, token);
	ws_drain();
	CHECK(ws_deliveries == 1 && ws_last_window == 9);

	/* Withdrawal before main-queue delivery suppresses stale event. */
	ws_reject = 0;
	receive_event(MKD_WIN_EVENT_MOVED, (void *)&canon[0], 4, token);
	CHECK(mkd_window_events_watch(events, &other, 1) == 1);
	ws_drain();
	CHECK(ws_deliveries == 1);

	/* All-zero clears an active set once, then is a no-op. */
	CHECK(mkd_window_events_watch(events, zeros, 4) == 1 &&
	      ws_last_count == 0);
	CHECK(mkd_window_events_watch(events, NULL, 0) == 0);

	/* Stale tokens after stop/restart never deliver; active token does. */
	CHECK(mkd_window_events_watch(events, &other, 1) == 1);
	receive_event(MKD_WIN_EVENT_OFFSCREEN, &other, 4, token);
	mkd_window_events_stop(events);
	CHECK(mkd_window_events_watch(events, &other, 1) == -1);
	events = ws_new_events();
	receive_event(MKD_WIN_EVENT_REFRESH, &other, 4, token);
	ws_drain();
	CHECK(ws_deliveries == 1);
	receive_event(MKD_WIN_EVENT_REFRESH, &other, 4, (void *)events->token);
	receive_event(MKD_WIN_EVENT_REFRESH, &other, 4, (void *)events->token);
	ws_drain();
	CHECK(ws_deliveries == 2 && !current_events);

	/* StatusNotice coalescing, stale tokens, and callback shutdown. */
	{
		StatusNotice *n1 = calloc(1, sizeof(*n1));
		StatusNotice *n2;
		void *old_tok, *cur_tok;

		CHECK(n1 && !notices);
		n1->refs = 1;
		n1->token = ++serial;
		n1->callback = Block_copy(^{
		  ws_changes++;
		  if (ws_changes == 2)
			  mkd_status_notice_stop(notices);
		});
		notices = n1;
		old_tok = (void *)n1->token;

		receive_notice(STATUS_CHANGED, NULL, 0, old_tok);
		receive_notice(STATUS_CHANGED, NULL, 0, old_tok);
		ws_drain();
		CHECK(ws_changes == 1);

		receive_notice(STATUS_CHANGED, NULL, 0, old_tok);
		mkd_status_notice_stop(notices);

		n2 = calloc(1, sizeof(*n2));
		CHECK(n2 && !notices);
		n2->refs = 1;
		n2->token = ++serial;
		n2->callback = Block_copy(^{
		  ws_changes++;
		  if (ws_changes == 2)
			  mkd_status_notice_stop(notices);
		});
		notices = n2;
		cur_tok = (void *)n2->token;

		receive_notice(STATUS_CHANGED, NULL, 0, old_tok);
		ws_drain();
		CHECK(ws_changes == 1);
		receive_notice(STATUS_CHANGED, NULL, 0, cur_tok);
		ws_drain();
		CHECK(ws_changes == 2 && !notices);
	}
}

/* =========================================================================
 * 2. Tray grid golden + 6,800 geometric property cases
 * ========================================================================= */

#define TG_MAX_ITEMS 12

static int
tg_cell(const struct TrayGridItem *it, double x, double y, double w, double h)
{
	return it->x == x && it->y == y && it->width == w && it->height == h;
}

static int
tg_same_len(double a, double b)
{
	return isnan(a) ? isnan(b) : a == b;
}

static int
tg_overlap(const struct TrayGridItem *a, const struct TrayGridItem *b)
{
	return a->x < b->x + b->width && b->x < a->x + a->width &&
	       a->y < b->y + b->height && b->y < a->y + a->height;
}

static void
tg_fill(struct TrayGridItem *items, size_t count, size_t pat)
{
	static const double mix[] = { 0.0,  -5.0, NAN,  INFINITY, -INFINITY,
	                              22.0, 30.0, 42.0, 60.0 };
	static const double rev[] = { 60.0,     42.0, 30.0, 22.0,
	                              INFINITY, NAN,  -5.0, 0.0 };
	size_t i;

	for (i = 0; i < count; i++) {
		double len = 22.0;

		switch (pat) {
		case 0:
			len = 22.0;
			break;
		case 1:
			len = 0.0;
			break;
		case 2:
			len = -5.0;
			break;
		case 3:
			len = NAN;
			break;
		case 4:
			len = (i & 1) ? -INFINITY : INFINITY;
			break;
		case 5:
			len = mix[i % TEST_LEN(mix)];
			break;
		case 6:
			len = rev[i % TEST_LEN(rev)];
			break;
		default:
			len = (i == count / 2) ? 60.0 : ((i & 1) ? NAN : 22.0);
			break;
		}
		items[i] = (struct TrayGridItem){ len, 0, 0, 0, 0 };
	}
}

static void
tg_check_golden(void)
{
	struct TrayGridItem items[8], again[8];
	size_t i;

	for (i = 0; i < 8; ++i)
		items[i] = (struct TrayGridItem){ 22, 0, 0, 0, 0 };
	items[6].length = 30;
	CHECK(tray_grid(items, 8, 0, 48) == 236 &&
	      tg_cell(&items[0], -22, 0, 22, 48) &&
	      tg_cell(&items[1], -54, 0, 30, 48) &&
	      tg_cell(&items[7], -234, 0, 30, 48) &&
	      items[1].x + items[1].width + 2 == items[0].x);
	memcpy(again, items, sizeof(items));
	CHECK(tray_grid(again, 8, 0, 48) == 236);
	for (i = 0; i < 8; ++i)
		CHECK(tg_cell(&again[i], items[i].x, items[i].y,
		              items[i].width, items[i].height));

	items[0].length = items[1].length = 22;
	CHECK(tray_grid(items, 3, 2, 48) == 86 &&
	      tg_cell(&items[0], -54, 0, 30, 48) &&
	      tg_cell(&items[1], -84, 0, 30, 48) &&
	      tg_cell(&items[2], -22, 0, 22, 48));
	CHECK(tray_grid(items, 2, 0, 48) == 56 &&
	      tg_cell(&items[1], -55, 0, 30, 48) &&
	      tg_cell(&items[0], -23, 0, 22, 48));
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 94 &&
	      tg_cell(&items[0], -32, 0, 30, 48) &&
	      tg_cell(&items[2], -92, 0, 30, 48));

	for (i = 0; i < 7; ++i)
		items[i].length = 22;
	CHECK(tray_grid(items, 7, 0, 56) == 116 &&
	      tg_cell(&items[0], -22, 0, 22, 56) &&
	      tg_cell(&items[1], -54, 28, 30, 28) &&
	      tg_cell(&items[2], -54, 0, 30, 28) &&
	      tg_cell(&items[3], -84, 28, 30, 28) &&
	      tg_cell(&items[6], -114, 0, 30, 28));
	CHECK(tray_grid(items, 3, SIZE_MAX, 20) == 70 &&
	      tg_cell(&items[0], -24, 0, 22, 20));

	items[0].length = 60;
	items[1].length = NAN;
	items[2].length = -5;
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 124 &&
	      tg_cell(&items[0], -62, 0, 60, 48) &&
	      tg_cell(&items[1], -92, 0, 30, 48) &&
	      tg_cell(&items[2], -122, 0, 30, 48));
	items[0].length = items[1].length = items[2].length = 22;
	CHECK(tray_grid(items, 3, SIZE_MAX, 48) == 94 &&
	      tg_cell(&items[0], -32, 0, 30, 48));
	CHECK(tray_grid(items, 1, 0, 48) == 26 &&
	      tg_cell(&items[0], -24, 0, 22, 48));
	items[2].length = 42;
	CHECK(tray_grid(items, 5, 1, 57) == 98);
	CHECK(tg_cell(&items[0], -66, 29, 42, 28));
	CHECK(tg_cell(&items[1], -22, 0, 22, 57));
	CHECK(tg_cell(&items[2], -66, 1, 42, 28));
	CHECK(tg_cell(&items[4], -96, 1, 30, 28));
	CHECK(tray_grid(items, 0, SIZE_MAX, 48) == 0 &&
	      tray_grid(items, 3, SIZE_MAX, 0) == 0);
}

static void
tg_check_one(int thickness, size_t count, size_t expander, size_t pat)
{
	struct TrayGridItem items[TG_MAX_ITEMS + 1], again[TG_MAX_ITEMS + 1];
	struct TrayGridItem grown[TG_MAX_ITEMS + 1];
	double width, w2, w_grow;
	size_t i, j;

	tg_fill(items, count, pat);
	width = tray_grid(items, count, expander, thickness);

	if (thickness <= 0 || count == 0) {
		CHECK(width == 0.0);
		return;
	}
	CHECK(isfinite(width) && width > 0.0);

	for (i = 0; i < count; i++) {
		CHECK(isfinite(items[i].x) && isfinite(items[i].y) &&
		      isfinite(items[i].width) && isfinite(items[i].height));
		CHECK(items[i].width > 0.0 && items[i].height > 0.0);
		CHECK(items[i].x >= -width &&
		      items[i].x + items[i].width <= 0.0);
		CHECK(items[i].y >= 0.0 &&
		      items[i].y + items[i].height <= (double)thickness);
	}
	if (expander < count)
		CHECK(items[expander].y == 0.0 &&
		      items[expander].height == (double)thickness &&
		      items[expander].width == (double)TRAY_ICON);
	for (i = 0; i < count; i++)
		for (j = i + 1; j < count; j++)
			CHECK(!tg_overlap(&items[i], &items[j]));

	memcpy(again, items, count * sizeof(*items));
	w2 = tray_grid(again, count, expander, thickness);
	CHECK(w2 == width);
	for (i = 0; i < count; i++) {
		CHECK(tg_same_len(again[i].length, items[i].length));
		CHECK(tg_cell(&again[i], items[i].x, items[i].y,
		              items[i].width, items[i].height));
	}
	for (i = 0; i < count; i++) {
		double cur = items[i].length;
		double bumped =
			(isfinite(cur) && cur > 0.0) ? cur + 15.0 : 45.0;

		memcpy(grown, items, count * sizeof(*items));
		grown[i].length = bumped;
		w_grow = tray_grid(grown, count, expander, thickness);
		CHECK(w_grow >= width);
	}
	if (count < TG_MAX_ITEMS) {
		static const double extras[] = { 0.0, NAN, 22.0, 50.0 };
		size_t ei;

		for (ei = 0; ei < TEST_LEN(extras); ei++) {
			memcpy(grown, items, count * sizeof(*items));
			grown[count] = (struct TrayGridItem){ extras[ei], 0, 0,
			                                      0, 0 };
			w_grow = tray_grid(grown, count + 1, expander,
			                   thickness);
			CHECK(w_grow >= width);
		}
	}
}

static size_t
test_tray_grid(void)
{
	static const int thicknesses[] = { -5, 0,  1,  19, 20, 21, 22, 24, 26,
	                                   27, 28, 48, 55, 56, 57, 80, 112 };
	size_t ti, count, ei, pat, cases = 0;

	tg_check_golden();
	for (ti = 0; ti < TEST_LEN(thicknesses); ti++) {
		int th = thicknesses[ti];

		for (count = 0; count <= TG_MAX_ITEMS; count++) {
			size_t exps[4], nexp = 0;

			if (count == 0) {
				exps[nexp++] = 0;
				exps[nexp++] = SIZE_MAX;
			} else {
				exps[nexp++] = 0;
				exps[nexp++] = count / 2;
				exps[nexp++] = count - 1;
				exps[nexp++] = SIZE_MAX;
			}
			for (ei = 0; ei < nexp; ei++) {
				for (pat = 0; pat < 8; pat++) {
					tg_check_one(th, count, exps[ei], pat);
					cases++;
				}
			}
		}
	}
	CHECK(cases >= 6800);
	return cases;
}

/* =========================================================================
 * 3. Tiling reserve: 6-pattern + word-flip + boundary sweep + live WM check
 * ========================================================================= */

#define TR_PACIBSP 0xd503237fu

static const uint8_t tr_wm_uuid[16] = { 0xda, 0x71, 0x53, 0x08, 0xd7, 0x0a,
                                        0x37, 0xc0, 0xb0, 0x20, 0x14, 0x31,
                                        0xa9, 0x9e, 0x41, 0xa1 };
static const uint32_t tr_guard[] = { 0x12000008u, 0x3901a668u, 0x6b0802dfu,
                                     0x54000160u, 0xaa1303e0u, 0xaa1303e1u };
static const uint32_t tr_reconfig[] = {
	0x6d03ac0au, 0x6d04bc0du, 0x6d480be0u,
	0x6d05a802u, 0x6d06b800u, 0xfd403fe0u
};
static const uint32_t tr_reconfig_dock[] = { 0x6d410fe0u, 0x6d088c02u,
                                             0xfd004c00u, 0xb94037e8u,
                                             0x39028008u, 0x39028415u };
static const uint32_t tr_hiding[] = { 0x1e6029cdu, 0x1e603948u, 0x9100077bu,
                                      0xa941539au, 0xfd40278cu, 0x6d49278bu,
                                      0x39428397u, 0x39428796u, 0x39432398u };
static const uint32_t tr_setdock[] = { 0xa90c7bfdu, 0x910303fdu, 0x29058be1u,
                                       0x4ea11c28u, 0x4ea01c09u, 0xaa0003f3u,
                                       0xf9401815u, 0xaa1503e0u };
static const uint32_t tr_dsc[] = { 0xaa0003e2u, 0x120002a3u, 0xaa1403e0u,
                                   0xad4003e2u, 0x4ea81d01u, 0x4ea91d23u };

struct tr_spec {
	const uint32_t *words;
	size_t len, off, delta;
};

static const struct tr_spec tr_specs[6] = {
	{ tr_guard, TEST_LEN(tr_guard), 4, 3 },
	{ tr_reconfig, TEST_LEN(tr_reconfig), 16, 1 },
	{ tr_reconfig_dock, TEST_LEN(tr_reconfig_dock), 28, 1 },
	{ tr_hiding, TEST_LEN(tr_hiding), 40, 4 },
	{ tr_setdock, TEST_LEN(tr_setdock), 60, 2 },
	{ tr_dsc, TEST_LEN(tr_dsc), 74, 1 },
};

static uint32_t
tr_bswap32(uint32_t v)
{
	return ((v & 0xff000000u) >> 24) | ((v & 0x00ff0000u) >> 8) |
	       ((v & 0x0000ff00u) << 8) | ((v & 0x000000ffu) << 24);
}

static void
tr_build_buf(uint32_t *buf, size_t n)
{
	size_t i;

	memset(buf, 0, n * sizeof(*buf));
	for (i = 0; i < TEST_LEN(tr_specs); i++)
		memcpy(buf + tr_specs[i].off, tr_specs[i].words,
		       tr_specs[i].len * sizeof(uint32_t));
	buf[tr_specs[4].off + tr_specs[4].delta - 12u] = TR_PACIBSP;
}

static void
tr_build_at(uint32_t *buf, size_t n, size_t sd_start)
{
	memset(buf, 0, n * sizeof(*buf));
	memcpy(buf + sd_start, tr_setdock, sizeof(tr_setdock));
	memcpy(buf + 24, tr_guard, sizeof(tr_guard));
	memcpy(buf + 36, tr_reconfig, sizeof(tr_reconfig));
	memcpy(buf + 48, tr_reconfig_dock, sizeof(tr_reconfig_dock));
	memcpy(buf + 60, tr_hiding, sizeof(tr_hiding));
	memcpy(buf + 74, tr_dsc, sizeof(tr_dsc));
}

static int
tr_check_macho(const uint8_t *img, size_t len)
{
	const struct mach_header_64 *hdr;
	const uint8_t *p, *end;
	uint32_t i, j;

	if (len < sizeof(*hdr))
		return 0;
	hdr = (const struct mach_header_64 *)img;
	if (hdr->magic != MH_MAGIC_64 || !mkd_image_uuid(img, len, tr_wm_uuid))
		return 0;
	p = img + sizeof(*hdr);
	end = p + hdr->sizeofcmds;
	if (end > img + len)
		return 0;
	for (i = 0; i < hdr->ncmds && p + sizeof(struct load_command) <= end;
	     i++) {
		const struct load_command *lc = (const struct load_command *)p;

		if (lc->cmd == LC_SEGMENT_64 &&
		    lc->cmdsize >= sizeof(struct segment_command_64)) {
			const struct segment_command_64 *seg =
				(const struct segment_command_64 *)p;
			const struct section_64 *sec =
				(const struct section_64 *)(seg + 1);

			for (j = 0; j < seg->nsects; j++) {
				if (!strcmp(sec[j].segname, "__TEXT") &&
				    !strcmp(sec[j].sectname, "__text")) {
					struct mkd_tiling_sites sites;
					size_t off = sec[j].offset;
					size_t sz = sec[j].size;
					const uint32_t *words =
						(const uint32_t *)(img + off);

					CHECK(off + sz <= len);
					CHECK(mkd_tiling_reserve_admit(
						      words,
						      sz / sizeof(uint32_t),
						      &sites) == 1);
					CHECK(sites.guard && sites.reconfig &&
					      sites.reconfig_dock &&
					      sites.hiding &&
					      sites.setdock >= 12u &&
					      sites.dsc);
					CHECK(words[sites.guard] ==
					              tr_guard[3] &&
					      words[sites.dsc] == tr_dsc[1]);
					return 1;
				}
			}
		}
		if (lc->cmdsize < sizeof(struct load_command))
			break;
		p += lc->cmdsize;
	}
	CHECK(0);
	return 0;
}

static void
tr_check_real_wm(void)
{
	const char *path =
		"/System/Library/CoreServices/WindowManager.app/Contents/"
		"MacOS/WindowManager";
	FILE *fp = fopen(path, "rb");
	uint8_t *raw;
	long sz;
	uint32_t magic;
	int matched = 0;

	if (!fp)
		return;
	if (fseek(fp, 0, SEEK_END) != 0 || (sz = ftell(fp)) <= 0 ||
	    fseek(fp, 0, SEEK_SET) != 0) {
		fclose(fp);
		return;
	}
	raw = malloc((size_t)sz);
	CHECK(raw != NULL);
	if (fread(raw, 1, (size_t)sz, fp) == (size_t)sz && (size_t)sz >= 4) {
		memcpy(&magic, raw, 4);
		if (magic == FAT_CIGAM &&
		    (size_t)sz >= sizeof(struct fat_header)) {
			const struct fat_header *fh =
				(const struct fat_header *)raw;
			uint32_t n = tr_bswap32(fh->nfat_arch), k;
			const struct fat_arch *fa =
				(const struct fat_arch *)(fh + 1);

			for (k = 0; k < n; k++) {
				uint32_t o = tr_bswap32(fa[k].offset);
				uint32_t l = tr_bswap32(fa[k].size);

				if ((size_t)o + (size_t)l <= (size_t)sz)
					matched |= tr_check_macho(raw + o, l);
			}
		} else if (magic == MH_MAGIC_64) {
			matched |= tr_check_macho(raw, (size_t)sz);
		}
		if (!matched)
			puts("SKIP: live WindowManager UUID differs");
	}
	free(raw);
	fclose(fp);
}

static void
test_tiling_reserve(void)
{
	static const struct {
		const char *in;
		uint32_t top, bot;
		int nd;
	} valid[] = {
		{ "0 0", 0, 0, 0 },           { "0 0 0", 0, 0, 0 },
		{ "0 0 1", 0, 0, 1 },         { "1 0", 1, 0, 0 },
		{ "0 1", 0, 1, 0 },           { "1 1 1", 1, 1, 1 },
		{ "36 0 1", 36, 0, 1 },       { "0 48 0", 0, 48, 0 },
		{ "36 0", 36, 0, 0 },         { "255 255 0", 255, 255, 0 },
		{ "255 256 1", 255, 256, 1 }, { "256 255 0", 256, 255, 0 },
		{ "256 256 1", 256, 256, 1 }, { "00 00 0", 0, 0, 0 },
		{ "036 048 01", 36, 48, 1 },
	};
	static const char *const invalid[] = {
		NULL,
		"",
		" ",
		"36",
		"36 ",
		"36 0 2",
		"36 0 256",
		"257 0",
		"257 0 0",
		"0 257",
		"0 257 0",
		"256 257 1",
		"257 256 1",
		"4294967295 0",
		"0 4294967295",
		"4294967296 0",
		"99999999999999999999 0",
		"36 0 4294967295",
		"-1 0 0",
		"0 -1 0",
		"0 0 -1",
		"+1 0",
		"0 +1",
		"36  0",
		"36 0 ",
		" 36 0",
		"36\t0",
		"36 0\n",
		"36 0\r",
		"36 0\t1",
		"36 0 1 ",
		"36 0 1 0",
		"36 0 1x",
		"abc 0",
		"0 abc",
		"36 0 x",
		"36x 0",
	};
	uint32_t buf[128], top, bot;
	struct mkd_tiling_sites s;
	size_t i, p, w, start;
	char status[256];
	int nd;

	for (i = 0; i < TEST_LEN(valid); i++) {
		top = bot = 99u;
		nd = 99;
		CHECK(mkd_tiling_reserve_parse(valid[i].in, &top, &bot, &nd) ==
		      1);
		CHECK(top == valid[i].top && bot == valid[i].bot &&
		      nd == valid[i].nd);
	}
	for (i = 0; i < TEST_LEN(invalid); i++) {
		top = 77u;
		bot = 88u;
		nd = 99;
		CHECK(mkd_tiling_reserve_parse(invalid[i], &top, &bot, &nd) ==
		      0);
		CHECK(top == 77u && bot == 88u && nd == 99);
	}
	CHECK(mkd_tiling_reserve_parse("36 0 1", NULL, &bot, &nd) == 0);
	CHECK(mkd_tiling_reserve_parse("36 0 1", &top, NULL, &nd) == 0);
	CHECK(mkd_tiling_reserve_parse("36 0 1", &top, &bot, NULL) == 0);

	tr_build_buf(buf, TEST_LEN(buf));
	CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 1);
	CHECK(s.guard == 7u && s.reconfig == 17u && s.reconfig_dock == 29u &&
	      s.hiding == 44u && s.setdock == 62u && s.dsc == 75u);
	CHECK(mkd_tiling_reserve_admit(NULL, TEST_LEN(buf), &s) == 0);
	CHECK(mkd_tiling_reserve_admit(buf, 0, &s) == 0);
	CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), NULL) == 0);

	buf[50] = 0;
	CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 0);
	buf[50] = TR_PACIBSP ^ 1u;
	CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 0);

	for (p = 0; p < TEST_LEN(tr_specs); p++) {
		tr_build_buf(buf, TEST_LEN(buf));
		memset(buf + tr_specs[p].off, 0,
		       tr_specs[p].len * sizeof(uint32_t));
		CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 0);

		tr_build_buf(buf, TEST_LEN(buf));
		memcpy(buf + 96, tr_specs[p].words,
		       tr_specs[p].len * sizeof(uint32_t));
		CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 0);

		tr_build_buf(buf, TEST_LEN(buf));
		for (w = 0; w < tr_specs[p].len; w++) {
			uint32_t orig = buf[tr_specs[p].off + w];

			buf[tr_specs[p].off + w] = orig ^ 1u;
			CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf),
			                               &s) == 0);
			buf[tr_specs[p].off + w] = orig ^ 0x80000000u;
			CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf),
			                               &s) == 0);
			buf[tr_specs[p].off + w] = orig;
		}
		CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 1);
	}

	for (start = 0; start < 10; start++) {
		tr_build_at(buf, TEST_LEN(buf), start);
		buf[start > 0 ? 0 : 20] = TR_PACIBSP;
		CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 0);
	}
	tr_build_at(buf, TEST_LEN(buf), 10);
	CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 0);
	buf[0] = TR_PACIBSP;
	CHECK(mkd_tiling_reserve_admit(buf, TEST_LEN(buf), &s) == 1 &&
	      s.setdock == 12u);

	tr_check_real_wm();

	CHECK(mkd_tiling_reserve_apply(36, 0, 1) == 0);
	CHECK(mkd_tiling_reserve_active() == 0);
	CHECK(mkd_tiling_reserve_status(status, sizeof(status)) > 0 &&
	      strncmp(status, "tiling=0 ", 9) == 0);
	CHECK(mkd_tiling_reserve_apply(0, 0, 0) == 1 &&
	      mkd_tiling_reserve_active() == 0);
}

/* =========================================================================
 * 4. Native overview: deterministic <2ms interleaving model-checker
 * ========================================================================= */

static Class ov_fake_app_cls;
static pid_t ov_dock_pid;
static CFRunLoopSourceRef ov_fake_source;
static AXObserverCallback ov_last_cb;
static int ov_live_obs, ov_live_apps;
static unsigned ov_add_calls, ov_fail_add_at, ov_already_at;
static int ov_probe_result;

typedef void (^ov_work_t)(void);
static ov_work_t ov_queue[64];
static size_t ov_qhead, ov_qtail;

static void
ov_enqueue_probe(ov_work_t work)
{
	CHECK(ov_qtail - ov_qhead < TEST_LEN(ov_queue));
	ov_queue[ov_qtail++ % TEST_LEN(ov_queue)] = Block_copy(work);
}

static size_t
ov_qlen(void)
{
	return ov_qtail - ov_qhead;
}

static void
ov_step_oldest(int result)
{
	ov_work_t w;

	CHECK(ov_qhead < ov_qtail);
	w = ov_queue[ov_qhead++ % TEST_LEN(ov_queue)];
	ov_probe_result = result;
	w();
	Block_release(w);
}

static void
ov_drain_queue(int result)
{
	while (ov_qhead < ov_qtail)
		ov_step_oldest(result);
}

static void
ov_sync_dispatch(dispatch_queue_t q, dispatch_block_t block)
{
	(void)q;
	block();
}

static pid_t
ov_fake_pid(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return ov_dock_pid;
}

static Class
ov_get_class(const char *name)
{
	if (name && !strcmp(name, "NSRunningApplication"))
		return ov_fake_app_cls;
	return objc_getClass(name);
}

static CFTypeRef
ov_cf_retain(CFTypeRef obj)
{
	if (obj && CFGetTypeID(obj) == CFNumberGetTypeID())
		ov_live_apps++;
	return obj ? CFRetain(obj) : NULL;
}

static void
ov_cf_release(CFTypeRef obj)
{
	if (!obj)
		return;
	if (CFGetTypeID(obj) == CFStringGetTypeID() &&
	    CFStringHasPrefix((CFStringRef)obj, CFSTR("mkd.pure.obs.")))
		ov_live_obs--;
	else if (CFGetTypeID(obj) == CFNumberGetTypeID())
		ov_live_apps--;
	CFRelease(obj);
}

static AXError
ov_obs_create(pid_t pid, AXObserverCallback fn, AXObserverRef *out)
{
	ov_live_obs++;
	ov_last_cb = fn;
	*out = (AXObserverRef)CFStringCreateWithFormat(
		NULL, NULL, CFSTR("mkd.pure.obs.%d"), pid);
	return kAXErrorSuccess;
}

static AXUIElementRef
ov_app_create(pid_t pid)
{
	ov_live_apps++;
	return (AXUIElementRef)CFNumberCreate(NULL, kCFNumberIntType, &pid);
}

static AXError
ov_set_timeout(AXUIElementRef app, float timeout)
{
	CHECK(app && timeout == 0.2f);
	return kAXErrorSuccess;
}

static CFRunLoopSourceRef
ov_obs_source(AXObserverRef observer)
{
	CHECK(observer);
	return ov_fake_source;
}

static AXError
ov_add_notif(AXObserverRef observer, AXUIElementRef app, CFStringRef name,
             void *context)
{
	unsigned call;

	CHECK(observer && app && name && context);
	call = ++ov_add_calls;
	if (ov_fail_add_at && call == ov_fail_add_at)
		return kAXErrorCannotComplete;
	if (ov_already_at && call == ov_already_at)
		return kAXErrorNotificationAlreadyRegistered;
	return kAXErrorSuccess;
}

static AXError
ov_copy_attr(AXUIElementRef el, CFStringRef attr, CFTypeRef *out)
{
	CHECK(el && attr && out);
	if (CFEqual(attr, kAXChildrenAttribute)) {
		const void *kids[1];

		if (!ov_probe_result) {
			*out = NULL;
			return kAXErrorFailure;
		}
		kids[0] = CFSTR("mkd.pure.child");
		*out = CFArrayCreate(NULL, kids, 1, &kCFTypeArrayCallBacks);
		return kAXErrorSuccess;
	}
	if (CFEqual(attr, kAXSubroleAttribute)) {
		*out = CFRetain(CFSTR("AXMissionControlGroup"));
		return kAXErrorSuccess;
	}
	*out = NULL;
	return kAXErrorAttributeUnsupported;
}

#define objc_getClass ov_get_class
#define AXObserverCreate ov_obs_create
#define AXUIElementCreateApplication ov_app_create
#define AXUIElementSetMessagingTimeout ov_set_timeout
#define AXObserverGetRunLoopSource ov_obs_source
#define AXObserverAddNotification ov_add_notif
#define AXUIElementCopyAttributeValue ov_copy_attr
#define CFRetain ov_cf_retain
#define CFRelease ov_cf_release
#define dispatch_async ov_sync_dispatch
#include "../src/menubar/native-overview.c"
#undef dispatch_async
#undef CFRelease
#undef CFRetain
#undef AXUIElementCopyAttributeValue
#undef AXObserverAddNotification
#undef AXObserverGetRunLoopSource
#undef AXUIElementSetMessagingTimeout
#undef AXUIElementCreateApplication
#undef AXObserverCreate
#undef objc_getClass

static id
ov_fake_running_apps(id self, SEL cmd, id bundle)
{
	id app;

	(void)self;
	(void)cmd;
	if (!bundle ||
	    !CFEqual((CFStringRef)bundle, CFSTR("com.apple.dock")) ||
	    ov_dock_pid <= 0)
		return MSG(id, (id)objc_getClass("NSArray"), "array");
	app = MSG(id, MSG(id, (id)ov_fake_app_cls, "alloc"), "init");
	app = MSG(id, app, "autorelease");
	return MSG2(id, (id)objc_getClass("NSArray"),
	            "arrayWithObjects:count:", id *, &app, unsigned long, 1UL);
}

static size_t
ov_count_pend(void)
{
	struct ov_pend *p;
	size_t n = 0;

	for (p = pend; p; p = p->next)
		n++;
	return n;
}

static size_t
ov_count_pend_attach(void)
{
	struct ov_pend *p;
	size_t n = 0;

	for (p = pend; p; p = p->next)
		if (p->pid != 0)
			n++;
	return n;
}

static void
ov_check_invariants(const struct mkd_overview *ov, unsigned int prev_gen)
{
	size_t n_pend = ov_count_pend();
	size_t n_att = ov_count_pend_attach();

	CHECK(ov->generation >= prev_gen);
	CHECK(ov_qlen() == n_pend);
	CHECK(ov_live_obs == (ov->observer != NULL) + (int)n_att);
	CHECK(ov_live_apps == (ov->application != NULL) + (int)n_pend);
	CHECK((ov->observer != NULL) == (ov->application != NULL));
	CHECK((ov->observer != NULL) ==
	      !!CFRunLoopContainsSource(CFRunLoopGetMain(), ov_fake_source,
	                                kCFRunLoopCommonModes));
}

enum {
	OV_ACT_REF_0 = 0,
	OV_ACT_REF_100,
	OV_ACT_REF_101,
	OV_ACT_REATTACH,
	OV_ACT_SHOW,
	OV_ACT_EXIT,
	OV_ACT_DONE_0,
	OV_ACT_DONE_1,
	OV_ACT_STOP,
	OV_ACT_COUNT
};

static size_t
ov_run_sequence(const int *acts, size_t len)
{
	struct mkd_overview ov = { 0 };
	__block int cb_calls = 0, last_act = -1;
	unsigned int prev_gen = 0;
	size_t i;

	ov.probe_submit = ov_enqueue_probe;
	ov_dock_pid = 100;
	ov_fail_add_at = 0;
	ov_already_at = 0;
	ov_add_calls = 0;
	mkd_overview_start(&ov, 0, ^(int active) {
	  cb_calls++;
	  last_act = active;
	});
	ov_check_invariants(&ov, prev_gen);
	prev_gen = ov.generation;

	for (i = 0; i < len; i++) {
		int a = acts[i];
		unsigned int gen_before = ov.generation;
		int show_before = ov.showing;

		switch (a) {
		case OV_ACT_REF_0:
			ov_dock_pid = 0;
			mkd_overview_refresh(&ov, 0);
			break;
		case OV_ACT_REF_100:
			ov_dock_pid = 100;
			mkd_overview_refresh(&ov, 0);
			break;
		case OV_ACT_REF_101:
			ov_dock_pid = 101;
			mkd_overview_refresh(&ov, 0);
			break;
		case OV_ACT_REATTACH:
			mkd_overview_reattach(&ov, 0);
			break;
		case OV_ACT_SHOW:
			if (ov.observer)
				ov_last_cb(ov.observer, ov.application,
				           CFSTR("AXExposeShowAllWindows"),
				           &ov);
			break;
		case OV_ACT_EXIT:
			if (ov.observer)
				ov_last_cb(ov.observer, ov.application,
				           CFSTR("AXExposeExit"), &ov);
			break;
		case OV_ACT_DONE_0:
			if (ov_qlen() > 0) {
				ov_step_oldest(0);
				/* Negative probe never turns showing 0 -> 1.
				 */
				if (!show_before)
					CHECK(!ov.showing);
			}
			break;
		case OV_ACT_DONE_1:
			if (ov_qlen() > 0)
				ov_step_oldest(1);
			break;
		case OV_ACT_STOP:
			mkd_overview_stop(&ov);
			CHECK(!ov.showing && ov.observer == NULL);
			break;
		}
		ov_check_invariants(&ov, gen_before);
		prev_gen = ov.generation;
	}

	ov_drain_queue(1);
	ov_check_invariants(&ov, prev_gen);
	mkd_overview_stop(&ov);
	CHECK(ov_live_obs == 0 && ov_live_apps == 0 && pend == NULL &&
	      ov_qlen() == 0);
	CHECK(!CFRunLoopContainsSource(CFRunLoopGetMain(), ov_fake_source,
	                               kCFRunLoopCommonModes));
	(void)cb_calls;
	(void)last_act;
	return 1;
}

static size_t
test_native_overview(void)
{
	CFRunLoopSourceContext ctx = { 0 };
	struct mkd_overview ov = { 0 };
	__block int changed_calls = 0, last_active = -1, saw_one = 0;
	int seq[4];
	size_t traces = 0;
	Class meta;
	void *pool;

	ov_fake_app_cls =
		mkd_class_allocate(objc_getClass("NSObject"),
		                   "PureFakeRunApp_", &ov_fake_app_cls);
	CHECK(ov_fake_app_cls != Nil);
	meta = object_getClass((id)ov_fake_app_cls);
	CHECK(mkd_class_method(meta,
	                       "runningApplicationsWithBundleIdentifier:",
	                       (IMP)ov_fake_running_apps, "@@:@") &&
	      mkd_class_method(ov_fake_app_cls, "processIdentifier",
	                       (IMP)ov_fake_pid, "i@:"));
	objc_registerClassPair(ov_fake_app_cls);
	ov_fake_source = CFRunLoopSourceCreate(NULL, 0, &ctx);

	pool = objc_autoreleasePoolPush();
	/* Targeted deterministic regressions (matching former
	 * native-overview). */
	ov.probe_submit = ov_enqueue_probe;
	ov_dock_pid = 100;
	ov_fail_add_at = 3;
	ov_add_calls = 0;
	mkd_overview_start(&ov, 0, ^(int active) {
	  changed_calls++;
	  last_active = active;
	  if (active)
		  saw_one = 1;
	});
	ov_drain_queue(1);
	CHECK(ov.observer == NULL && ov.application == NULL && ov.pid == 0 &&
	      !mkd_overview_active(&ov) && !ov_live_obs && !ov_live_apps);

	ov_fail_add_at = 0;
	ov_add_calls = 0;
	ov_already_at = 2;
	mkd_overview_refresh(&ov, 0);
	ov_drain_queue(0);
	CHECK(ov.observer != NULL && ov.pid == 100 && ov_add_calls == 4);
	ov_already_at = 0;

	/* Stale probe cannot overwrite live AXExposeExit. */
	ov_dock_pid = 101;
	changed_calls = 0;
	saw_one = 0;
	mkd_overview_refresh(&ov, 0);
	ov_step_oldest(0); /* attach completes and enqueues probe */
	CHECK(ov.observer != NULL && ov_qlen() == 1);
	ov_last_cb(ov.observer, ov.application, CFSTR("AXExposeExit"), &ov);
	ov_step_oldest(1); /* stale positive probe completes */
	CHECK(!mkd_overview_active(&ov) && !saw_one && changed_calls == 0);

	/* Show then Exit while probe is in-flight stays at 0. */
	ov_dock_pid = 102;
	changed_calls = 0;
	mkd_overview_refresh(&ov, 0);
	ov_step_oldest(0);
	ov_last_cb(ov.observer, ov.application,
	           CFSTR("AXExposeShowAllWindows"), &ov);
	CHECK(mkd_overview_active(&ov) == 1);
	ov_last_cb(ov.observer, ov.application, CFSTR("AXExposeExit"), &ov);
	ov_step_oldest(1);
	CHECK(!mkd_overview_active(&ov) && last_active == 0 &&
	      changed_calls == 2);

	/* Uninterrupted probe seeds active; same-PID keeps; reattach clears.
	 */
	ov_dock_pid = 103;
	changed_calls = 0;
	mkd_overview_refresh(&ov, 0);
	ov_drain_queue(1);
	CHECK(mkd_overview_active(&ov) == 1 && changed_calls == 1);
	ov_add_calls = 0;
	changed_calls = 0;
	mkd_overview_refresh(&ov, 0);
	ov_drain_queue(0);
	CHECK(mkd_overview_active(&ov) == 1 && ov_add_calls == 0 &&
	      changed_calls == 0);
	mkd_overview_reattach(&ov, 0);
	ov_drain_queue(0);
	CHECK(!mkd_overview_active(&ov) && ov.observer != NULL &&
	      ov.pid == 103 && ov_add_calls == 4 && changed_calls == 1 &&
	      last_active == 0);
	ov_dock_pid = 0;
	mkd_overview_refresh(&ov, 0);
	CHECK(!mkd_overview_active(&ov) && ov.observer == NULL &&
	      ov.pid == 0 && !ov_live_obs && !ov_live_apps);

	/* Sync mode attach & teardown. */
	ov_dock_pid = 104;
	ov_probe_result = 1;
	mkd_overview_refresh(&ov, 1);
	CHECK(mkd_overview_active(&ov) == 1 && ov.pid == 104);
	mkd_overview_stop(&ov);
	CHECK(!ov_live_obs && !ov_live_apps && pend == NULL);
	objc_autoreleasePoolPop(pool);

	/* Exhaustive DFS over all action sequences of length 1..4. */
	for (seq[0] = 0; seq[0] < OV_ACT_COUNT; seq[0]++) {
		pool = objc_autoreleasePoolPush();
		traces += ov_run_sequence(seq, 1);
		for (seq[1] = 0; seq[1] < OV_ACT_COUNT; seq[1]++) {
			traces += ov_run_sequence(seq, 2);
			for (seq[2] = 0; seq[2] < OV_ACT_COUNT; seq[2]++) {
				traces += ov_run_sequence(seq, 3);
				for (seq[3] = 0; seq[3] < OV_ACT_COUNT;
				     seq[3]++)
					traces += ov_run_sequence(seq, 4);
			}
		}
		objc_autoreleasePoolPop(pool);
	}
	CFRelease(ov_fake_source);
	CHECK(traces == 9 + 81 + 729 + 6561);
	return traces;
}

/* =========================================================================
 * 5. Status order & tray-layout strict weak ordering proof
 * ========================================================================= */

static int
so_equiv(const struct MkdStatusOrder *a, const struct MkdStatusOrder *b)
{
	return !mkd_status_before(a, b) && !mkd_status_before(b, a);
}

static size_t
test_status_order_and_tray_layout(void)
{
	static const double positions[] = { -INFINITY, -10.0,    -0.0, 0.0,
	                                    1.5,       INFINITY, NAN };
	static const uint64_t seqs[] = { 0, 1, UINT64_MAX };
	static const size_t idxs[] = { 0, 1, 2 };
	struct MkdStatusOrder set[63], arr[5], orig[5];
	size_t n = 0, i, j, k, triples = 0;
	uint32_t perm[5] = { 0, 1, 2, 3, 4 };
	void *pool;

	for (i = 0; i < TEST_LEN(positions); i++)
		for (j = 0; j < TEST_LEN(seqs); j++)
			for (k = 0; k < TEST_LEN(idxs); k++) {
				set[n] = (struct MkdStatusOrder){
					.position = positions[i],
					.sequence = seqs[j],
					.index = idxs[k],
					.value = (void *)(uintptr_t)(n + 1)
				};
				n++;
			}
	CHECK(n == 63);

	/* Exhaustive strict weak ordering axioms on all 63^3 triples. */
	for (i = 0; i < n; i++) {
		CHECK(!mkd_status_before(&set[i], &set[i]));
		for (j = 0; j < n; j++) {
			int ij = mkd_status_before(&set[i], &set[j]);
			int ji = mkd_status_before(&set[j], &set[i]);

			if (ij)
				CHECK(!ji);
			for (k = 0; k < n; k++) {
				int jk = mkd_status_before(&set[j], &set[k]);
				int ik = mkd_status_before(&set[i], &set[k]);

				if (ij && jk)
					CHECK(ik);
				if (so_equiv(&set[i], &set[j]) &&
				    so_equiv(&set[j], &set[k]))
					CHECK(so_equiv(&set[i], &set[k]));
				triples++;
			}
		}
	}

	/* Sort correctness & idempotence across all 120 permutations. */
	orig[0] = (struct MkdStatusOrder){ -5.0, 2, 0, (void *)1 };
	orig[1] = (struct MkdStatusOrder){ 0.0, 1, 0, (void *)2 };
	orig[2] = (struct MkdStatusOrder){ 0.0, 1, 1, (void *)3 };
	orig[3] = (struct MkdStatusOrder){ INFINITY, 0, 0, (void *)4 };
	orig[4] = (struct MkdStatusOrder){ NAN, 1, 0, (void *)5 };
	do {
		for (i = 0; i < 5; i++)
			arr[i] = orig[perm[i]];
		mkd_status_order(arr, 5);
		for (i = 0; i < 5; i++)
			CHECK(arr[i].value == orig[i].value);
		mkd_status_order(arr, 5);
		for (i = 0; i < 5; i++)
			CHECK(arr[i].value == orig[i].value);
	} while (ws_next_perm(perm, 5));

	/* tray-layout ordering, expander placement, and keyboard idempotence.
	 */
	pool = objc_autoreleasePoolPush();
	{
		id groups = mkd_arr();
		id g1 = mkd_dict(), g2 = mkd_dict();
		id s1 = mkd_arr(), s2 = mkd_arr();
		id it1 = mkd_dict(), it2 = mkd_dict(), it3 = mkd_dict();
		id bad = mkd_dict(), out;
		double width = -1.0;

		/* Empty groups -> empty layout, width 0. */
		out = mkd_tray_layout(groups, 48, &width);
		CHECK(mkd_count(out) == 0 && width == 0.0);

		/* Keyboard applet injection is gated and idempotent. */
		mkd_tray_add_keyboard(groups, 0);
		CHECK(mkd_count(groups) == 0);
		mkd_tray_add_keyboard(groups, 1);
		CHECK(mkd_count(groups) == 1);
		mkd_tray_add_keyboard(groups, 1);
		CHECK(mkd_count(groups) == 1);

		/* Build unsorted groups with NAN/missing position + expander.
		 */
		MV2(it1, "setObject:forKey:", id, mkd_integer(10), id,
		    (id)CFSTR("window"));
		MV2(it1, "setObject:forKey:", id, mkd_number(22.0), id,
		    (id)CFSTR("length"));
		MV2(it1, "setObject:forKey:", id, mkd_number(50.0), id,
		    (id)CFSTR("position"));
		MV2(it2, "setObject:forKey:", id, mkd_integer(20), id,
		    (id)CFSTR("window"));
		MV2(it2, "setObject:forKey:", id, mkd_number(22.0), id,
		    (id)CFSTR("length"));
		MV2(it2, "setObject:forKey:", id, mkd_number(10.0), id,
		    (id)CFSTR("position"));
		MV2(it2, "setObject:forKey:", id, (id)CFSTR("controlcenter"),
		    id, (id)CFSTR("applet"));
		MV2(it3, "setObject:forKey:", id, mkd_integer(30), id,
		    (id)CFSTR("window"));
		MV2(it3, "setObject:forKey:", id, mkd_number(30.0), id,
		    (id)CFSTR("length"));
		MV2(it3, "setObject:forKey:", id, mkd_number(NAN), id,
		    (id)CFSTR("position"));
		/* Malformed entry missing length must be skipped. */
		MV2(bad, "setObject:forKey:", id, mkd_integer(99), id,
		    (id)CFSTR("window"));

		mkd_add(s1, it1);
		mkd_add(s1, bad);
		mkd_add(s2, it3);
		mkd_add(s2, it2);
		MV2(g1, "setObject:forKey:", id, mkd_integer(100), id,
		    (id)CFSTR("pid"));
		MV2(g1, "setObject:forKey:", id, s1, id,
		    (id)CFSTR("surfaces"));
		MV2(g2, "setObject:forKey:", id, mkd_integer(200), id,
		    (id)CFSTR("pid"));
		MV2(g2, "setObject:forKey:", id, s2, id,
		    (id)CFSTR("surfaces"));
		mkd_add(groups, g1);
		mkd_add(groups, g2);

		out = mkd_tray_layout(groups, 56, &width);
		CHECK(mkd_count(out) == 4 && width > 0.0);
		/* Expander (controlcenter) first, then Hardware (keyboard),
		 * then SNIs sorted by position (50 before NAN/HUGE). */
		CHECK(mkd_int(mkd_get(mkd_at(out, 0), "window")) == 20);
		CHECK(mkd_int(mkd_get(mkd_at(out, 1), "window")) == 0);
		CHECK(mkd_int(mkd_get(mkd_at(out, 2), "window")) == 10);
		CHECK(mkd_int(mkd_get(mkd_at(out, 3), "window")) == 30);
		CHECK(mkd_double(mkd_get(mkd_at(out, 0), "height")) == 56.0 &&
		      mkd_double(mkd_get(mkd_at(out, 0), "y")) == 0.0);
		for (i = 0; i < mkd_count(out); i++) {
			id it = mkd_at(out, i);
			double x = mkd_double(mkd_get(it, "x"));
			double y = mkd_double(mkd_get(it, "y"));
			double w = mkd_double(mkd_get(it, "width"));
			double h = mkd_double(mkd_get(it, "height"));

			CHECK(x >= -width && x + w <= 0.0 && w > 0.0);
			CHECK(y >= 0.0 && y + h <= 56.0 && h > 0.0);
			CHECK(mkd_kind(mkd_get(it, "key"), "NSString"));
		}
	}
	objc_autoreleasePoolPop(pool);
	return triples;
}

static void
test_menubar_items_catalog(void)
{
	size_t n = 0, nicons = 0, i, j;
	const struct mkd_menubar_item *items = mkd_menubar_items(&n);
	const char *const *icons = mkd_menubar_tray_icons(&nicons);
	const struct mkd_menubar_item *it;
	char ibuf[48], tbuf[32];

	CHECK(items && n >= 35 && icons && nicons >= 90);
	for (i = 0; i < n; i++) {
		int found = 0;

		CHECK(items[i].id && *items[i].id);
		CHECK(mkd_menubar_item_find(items[i].id) == &items[i]);
		for (j = i + 1; j < n; j++)
			CHECK(strcmp(items[i].id, items[j].id) != 0);
		if (items[i].placement == MKD_ITEM_CLOCK)
			continue;
		CHECK(items[i].default_icon && *items[i].default_icon);
		for (j = 0; j < nicons; j++)
			if (!strcmp(icons[j], items[i].default_icon)) {
				found = 1;
				break;
			}
		CHECK(found);
	}

	/* Status owner matching across Apple processes & 3rd-party SNIs. */
	{
		static const struct {
			const char *bid, *ident, *title, *desc, *exp_id;
			int placement, category;
		} st_tc[] = {
			{ "com.apple.campo", NULL, "Spotlight", "Search",
			  "spotlight", MKD_ITEM_TRAY_APPLET,
			  MKD_TRAY_CAT_SERVICES },
			{ "com.apple.weather.menu", "Item-0", "Weather",
			  "mostly cloudy", "weather", MKD_ITEM_TRAY_APPLET,
			  MKD_TRAY_CAT_SERVICES },
			{ "com.apple.TextInputMenuAgent", "Item-0", NULL,
			  "Text Input", "keyboard", -1,
			  MKD_TRAY_CAT_HARDWARE },
			{ "com.apple.Passwords.MenuBarExtra", NULL,
			  "Apple Passwords Key", NULL, "passwords", -1,
			  MKD_TRAY_CAT_SERVICES },
			{ "com.apple.ScriptMenuApp", NULL, NULL, NULL,
			  "scriptmenu", -1, -1 },
			{ "com.apple.ClockAngel", NULL, NULL, NULL, "timer",
			  MKD_ITEM_TRAY_APPLET, MKD_TRAY_CAT_SERVICES },
			{ "com.apple.systemuiserver",
			  "com.apple.menuextra.TimeMachine", NULL, NULL,
			  "timemachine", -1, MKD_TRAY_CAT_SERVICES },
			{ "com.apple.systemuiserver",
			  "com.apple.menuextra.vpn", NULL, NULL, "vpn", -1,
			  MKD_TRAY_CAT_HARDWARE },
			{ "com.apple.systemuiserver", "SIRI_MENU", "Siri",
			  NULL, "siri", MKD_ITEM_TRAY_APPLET,
			  MKD_TRAY_CAT_SERVICES },
			{ "com.apple.systemuiserver",
			  "com.apple.menuextra.SafeEjectGPU", NULL, NULL,
			  "eject", -1, -1 },
			{ "info.marcel-dierkes.KeepingYouAwake", "Item-0",
			  NULL, "KeepingYouAwake", NULL, -1, -1 },
		};
		static const struct {
			const char *(*fn)(const char *, const char *);
			const char *label, *exp;
		} dyn_tc[] = {
			{ mkd_menubar_focus_icon, "Focus",
			  "notification-inactive" },
			{ mkd_menubar_focus_icon, "Do Not Disturb",
			  "notification-disabled" },
			{ mkd_menubar_voice_icon, "Voice Control, Awake",
			  "mic-on" },
			{ mkd_menubar_voice_icon, "Voice Control, Sleeping",
			  "mic-off" },
			{ mkd_menubar_audiovideo_icon, "Screen Recording",
			  "media-record" },
			{ mkd_menubar_audiovideo_icon, "Camera in use",
			  "camera-on" },
			{ mkd_menubar_nightshift_icon, "Night Shift, Off",
			  "redshift-status-off" },
			{ mkd_menubar_nightshift_icon, "Night Shift, On",
			  "redshift-status-on" },
		};
		static const struct {
			const char *id;
			int tier;
		} evict_tc[] = {
			{ "controlcenter", -1 }, { "wifi", 0 },
			{ "battery", 0 },        { "sound", 0 },
			{ "airdrop", 0 },        { "focus", 0 },
			{ "timer", 0 },          { "weather", 1 },
			{ "spotlight", 1 },      { "timemachine", 1 },
			{ "vpn", 1 },            { "keyboard", 1 },
			{ "passwords", 1 },      { NULL, 2 },
			{ "", 2 },               { "thirdparty", 2 },
		};
		static const struct {
			const char *sym, *desc, *title, *exp_icon, *exp_temp;
		} w_tc[] = {
			{ NULL, "mostly cloudy",
			  "mostly cloudy, 10\xc2\xb0"
			  "C",
			  "weather-many-clouds",
			  "10\xc2\xb0"
			  "C" },
			{ "moon.stars.fill", "clear night",
			  "-3\xc2\xb0"
			  "C",
			  "weather-clear-night",
			  "-3\xc2\xb0"
			  "C" },
			{ "cloud.rain.fill", "rain",
			  "68\xc2\xb0"
			  "F",
			  "weather-showers-day",
			  "68\xc2\xb0"
			  "F" },
			{ NULL, "thunderstorm", "22\xc2\xb0",
			  "weather-storm-day", "22\xc2\xb0" },
			{ NULL, "snow", NULL, "weather-snow-day", "" },
			{ NULL, NULL, NULL, "weather-none-available", "" },
		};

		for (i = 0; i < TEST_LEN(st_tc); i++) {
			it = mkd_menubar_item_from_status(
				st_tc[i].bid, st_tc[i].ident, st_tc[i].title,
				st_tc[i].desc);
			if (!st_tc[i].exp_id) {
				CHECK(it == NULL);
				continue;
			}
			CHECK(it && !strcmp(it->id, st_tc[i].exp_id));
			if (st_tc[i].placement >= 0)
				CHECK((int)it->placement ==
				      st_tc[i].placement);
			if (st_tc[i].category >= 0)
				CHECK((int)it->category == st_tc[i].category);
		}
		for (i = 0; i < TEST_LEN(dyn_tc); i++)
			CHECK(!strcmp(dyn_tc[i].fn(dyn_tc[i].label, NULL),
			              dyn_tc[i].exp));
		CHECK(mkd_menubar_timer_label("Timer 04:32 remaining", NULL,
		                              tbuf, sizeof(tbuf)) &&
		      !strcmp(tbuf, "04:32"));
		CHECK(!mkd_menubar_timer_label("Timer", NULL, tbuf,
		                               sizeof(tbuf)));
		CHECK(mkd_menubar_timer_seconds("Timer", "0:00") == 0);
		CHECK(mkd_menubar_timer_seconds("Timer 04:32 remaining",
		                                NULL) == 272);
		CHECK(mkd_menubar_timer_seconds("Timer", "1:02:03") == 3723);
		CHECK(mkd_menubar_timer_seconds("Timer", NULL) == -1);
		CHECK(!strcmp(mkd_menubar_timer_icon(0, 0), "chronometer"));
		CHECK(!strcmp(mkd_menubar_timer_icon(0, 1), "chronometer"));
		CHECK(!strcmp(mkd_menubar_timer_icon(272, 1),
		              "chronometer-pause"));
		CHECK(!strcmp(mkd_menubar_timer_icon(272, 0),
		              "chronometer-start"));
		for (i = 0; i < TEST_LEN(evict_tc); i++)
			CHECK(mkd_menubar_item_evict_tier(evict_tc[i].id) ==
			      evict_tc[i].tier);
		for (i = 0; i < TEST_LEN(w_tc); i++) {
			mkd_menubar_weather_parse(w_tc[i].sym, w_tc[i].desc,
			                          w_tc[i].title, ibuf,
			                          sizeof(ibuf), tbuf,
			                          sizeof(tbuf));
			CHECK(!strcmp(ibuf, w_tc[i].exp_icon) &&
			      !strcmp(tbuf, w_tc[i].exp_temp));
		}
	}
}

struct layout_item_spec {
	long win;
	double len;
	const char *applet;
};

static id
make_layout_group(long pid, const struct layout_item_spec *specs, size_t n)
{
	id g = mkd_dict(), surfs = mkd_arr();
	size_t i;

	for (i = 0; i < n; i++) {
		id it = mkd_dict();

		MV2(it, "setObject:forKey:", id, mkd_integer(specs[i].win), id,
		    (id)CFSTR("window"));
		MV2(it, "setObject:forKey:", id, mkd_number(specs[i].len), id,
		    (id)CFSTR("length"));
		if (specs[i].applet)
			MV2(it, "setObject:forKey:", id, STR(specs[i].applet),
			    id, (id)CFSTR("applet"));
		mkd_add(surfs, it);
	}
	MV2(g, "setObject:forKey:", id, mkd_integer(pid), id,
	    (id)CFSTR("pid"));
	MV2(g, "setObject:forKey:", id, surfs, id, (id)CFSTR("surfaces"));
	return g;
}

static void
test_tray_kde_grouping(void)
{
	static const struct layout_item_spec specs[] = {
		{ 1, 22.0, NULL },           { 2, 22.0, "spotlight" },
		{ 3, 22.0, "timemachine" },  { 4, 22.0, "wifi" },
		{ 5, 64.0, "weather" },      { 6, 22.0, "controlcenter" },
		{ 7, 22.0, "focus" },        { 8, 22.0, "battery" },
		{ 9, 22.0, "siri" },         { 10, 22.0, "timer" },
		{ 11, 22.0, "userswitcher" }, { 12, 22.0, "stagemanager" },
		{ 13, 22.0, NULL },
	};
	void *pool = objc_autoreleasePoolPush();
	id groups = mkd_arr(), out;
	double width = 0.0, exp_x = 0.0;
	size_t i, n;
	static const long expected_order[] = {
		6,  /* controlcenter expander (rightmost) */
		4,  /* wifi (Hardware) */
		8,  /* battery (Hardware) */
		2,  /* spotlight (SystemServices) */
		3,  /* timemachine (SystemServices) */
		5,  /* weather (SystemServices, wide) */
		9,  /* siri (SystemServices) */
		10, /* timer (SystemServices) */
		11, /* userswitcher (SystemServices) */
		12, /* stagemanager (SystemServices) */
		7,  /* focus (SystemServices, notify-first leftmost) */
		1,  /* 3rd-party SNI (leftmost) */
		13, /* 3rd-party SNI (leftmost) */
	};

	mkd_add(groups, make_layout_group(500, specs, TEST_LEN(specs)));

	out = mkd_tray_layout(groups, 48, &width);
	n = mkd_count(out);
	CHECK(n == TEST_LEN(expected_order) && width > 0.0);

	/* Single System Tray grid: expander rightmost, every built-in item and
	 * 3rd-party SNI to its left in SortedSystemTrayModel order. */
	exp_x = mkd_double(mkd_get(mkd_at(out, 0), "x"));
	for (i = 0; i < n; i++) {
		id it = mkd_at(out, i);
		double x = mkd_double(mkd_get(it, "x"));
		double w = mkd_double(mkd_get(it, "width"));

		CHECK(mkd_int(mkd_get(it, "window")) == expected_order[i]);
		if (i > 0)
			CHECK(x + w <= exp_x + 0.5);
		if (expected_order[i] == 5)
			CHECK(w == 64.0);
	}
	objc_autoreleasePoolPop(pool);
}

static int
layout_has_win(id out, long win)
{
	size_t i, n = mkd_count(out);

	for (i = 0; i < n; i++)
		if (mkd_int(mkd_get(mkd_at(out, i), "window")) == win)
			return 1;
	return 0;
}

static void
test_tray_overflow_eviction(void)
{
	static const struct layout_item_spec specs[] = {
		{ 6, 22.0, "controlcenter" }, { 4, 22.0, "wifi" },
		{ 8, 22.0, "battery" },       { 3, 22.0, "timemachine" },
		{ 5, 64.0, "weather" },       { 7, 22.0, "focus" },
		{ 101, 22.0, NULL },          { 102, 22.0, NULL },
	};
	void *pool = objc_autoreleasePoolPush();
	id groups = mkd_arr(), out;
	double full_w = 0.0, w = 0.0;
	/* Eviction order: Tier 0 (CC items, leftmost first: focus=7,
	 * battery=8, wifi=4), then Tier 1 (non-CC extras, leftmost first:
	 * weather=5, timemachine=3), then Tier 2 (3rd-party SNIs, leftmost
	 * first: 102, 101). Control Center (6) is never evicted. */
	static const long evict_seq[] = { 7, 8, 4, 5, 3, 102, 101 };
	size_t step, i;

	mkd_add(groups, make_layout_group(501, specs, TEST_LEN(specs)));

	out = mkd_tray_layout_fit(groups, 48, HUGE_VAL, &full_w);
	CHECK(mkd_count(out) == 8 && full_w > 200.0);

	/* Trim budget 1 pt below current width at each step to force
	 * one-by-one eviction and verify exact tier & left-to-right priority.
	 */
	w = full_w;
	for (step = 0; step < TEST_LEN(evict_seq); step++) {
		double next_w = 0.0;

		out = mkd_tray_layout_fit(groups, 48, w - 1.0, &next_w);
		CHECK(next_w < w && next_w <= w - 1.0);
		CHECK(mkd_count(out) == 8 - (step + 1));
		CHECK(layout_has_win(out, 6));
		for (i = 0; i <= step; i++)
			CHECK(!layout_has_win(out, evict_seq[i]));
		for (i = step + 1; i < TEST_LEN(evict_seq); i++)
			CHECK(layout_has_win(out, evict_seq[i]));
		w = next_w;
	}

	/* Even at zero budget, Control Center remains visible. */
	out = mkd_tray_layout_fit(groups, 48, 0.0, &w);
	CHECK(mkd_count(out) == 1 && layout_has_win(out, 6) && w > 0.0);

	/* Two-row panel (56 pt): tier-0 CC items evict before SNIs and every
	 * remaining cell fits inside [-w, 0] x [0, 56]. */
	out = mkd_tray_layout_fit(groups, 56, 120.0, &w);
	CHECK(w <= 120.0 && layout_has_win(out, 6) &&
	      layout_has_win(out, 101) && layout_has_win(out, 102));
	for (i = 0; i < mkd_count(out); i++) {
		id it = mkd_at(out, i);
		double x = mkd_double(mkd_get(it, "x"));
		double y = mkd_double(mkd_get(it, "y"));
		double iw = mkd_double(mkd_get(it, "width"));
		double ih = mkd_double(mkd_get(it, "height"));

		CHECK(x >= -w - 0.5 && x + iw <= 0.5 && iw > 0.0);
		CHECK(y >= 0.0 && y + ih <= 56.0 && ih > 0.0);
	}
	/* KDE systemTray config options: iconSpacing, scaleIconsToFit,
	 * reverseIconOrder, hiddenItems, shownItems, showAllItems. */
	{
		struct TrayGridMetrics m0 = tray_grid_metrics_cfg(
			48, 4, (struct TrayGridConfig){ 0, 0 });
		struct TrayGridMetrics m1 = tray_grid_metrics_cfg(
			48, 4, (struct TrayGridConfig){ 1, 0 });
		struct TrayGridMetrics m2 = tray_grid_metrics_cfg(
			48, 4, (struct TrayGridConfig){ 2, 0 });
		struct TrayGridMetrics ms = tray_grid_metrics_cfg(
			56, 6, (struct TrayGridConfig){ 1, 1 });
		id hidden = mkd_arr(), shown = mkd_arr(), norm, rev;
		struct MkdTrayLayoutConfig lcfg;
		double w_sm = 0.0, w_lg = 0.0, w_sc = 0.0;

		CHECK(m0.cellWidth == 22 && m1.cellWidth == 26 &&
		      m2.cellWidth == 30 && m0.iconSize == 22);
		CHECK(ms.rows == 1 && ms.iconSize == 52 &&
		      ms.cellWidth == 56 && ms.cellHeight == 56);

		lcfg = (struct MkdTrayLayoutConfig){ 0, 0, 0, 0, nil, nil };
		out = mkd_tray_layout_fit_cfg(groups, 48, HUGE_VAL, &lcfg,
		                              &w_sm);
		lcfg.icon_spacing = 2;
		norm = mkd_tray_layout_fit_cfg(groups, 48, HUGE_VAL, &lcfg,
		                               &w_lg);
		CHECK(w_sm < w_lg && mkd_count(out) == 8 &&
		      mkd_count(norm) == 8);

		lcfg.scale_to_fit = 1;
		out = mkd_tray_layout_fit_cfg(groups, 56, HUGE_VAL, &lcfg,
		                              &w_sc);
		CHECK(mkd_count(out) == 8 &&
		      mkd_int(mkd_get(mkd_at(out, 0), "iconSize")) == 52 &&
		      mkd_double(mkd_get(mkd_at(out, 1), "height")) == 56.0);

		lcfg = (struct MkdTrayLayoutConfig){ 2, 0, 1, 0, nil, nil };
		rev = mkd_tray_layout_fit_cfg(groups, 48, HUGE_VAL, &lcfg, &w);
		CHECK(mkd_count(rev) == 8 &&
		      mkd_int(mkd_get(mkd_at(rev, 0), "window")) == 6 &&
		      mkd_int(mkd_get(mkd_at(rev, 1), "window")) ==
		              mkd_int(mkd_get(mkd_at(norm, 7), "window")));

		mkd_add(hidden, STR("weather"));
		mkd_add(hidden, STR("battery"));
		lcfg = (struct MkdTrayLayoutConfig){ 2, 0, 0, 0, hidden, nil };
		out = mkd_tray_layout_fit_cfg(groups, 48, HUGE_VAL, &lcfg, &w);
		CHECK(mkd_count(out) == 6 && !layout_has_win(out, 5) &&
		      !layout_has_win(out, 8) && layout_has_win(out, 6));

		lcfg.show_all = 1;
		out = mkd_tray_layout_fit_cfg(groups, 48, HUGE_VAL, &lcfg, &w);
		CHECK(mkd_count(out) == 8 && layout_has_win(out, 5) &&
		      layout_has_win(out, 8));

		mkd_add(shown, STR("focus"));
		lcfg = (struct MkdTrayLayoutConfig){ 2, 0, 0, 0, nil, shown };
		out = mkd_tray_layout_fit_cfg(groups, 48, 0.0, &lcfg, &w);
		CHECK(mkd_count(out) == 2 && layout_has_win(out, 6) &&
		      layout_has_win(out, 7));
	}
	objc_autoreleasePoolPop(pool);
}

static struct mkd_addhook test_ah;
static struct mkd_hook test_sup_h;
static int test_sup_hits, test_sub_hits;

static long
ah_base_ping(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return 1;
}

static long
ah_sup_hook(id self, SEL cmd)
{
	IMP orig = mkd_hook_orig(&test_sup_h);

	test_sup_hits++;
	return orig ? ((long (*)(id, SEL))orig)(self, cmd) + 10 : 10;
}

static long
ah_sub_hook(id self, SEL cmd)
{
	IMP nx = mkd_addhook_next(&test_ah, cmd);

	test_sub_hits++;
	return nx ? ((long (*)(id, SEL))nx)(self, cmd) + 100 : 100;
}

static void
test_addhook_rehook_after_finalize(void)
{
	Class base =
		objc_allocateClassPair(CLS("NSObject"), "MKDAddHookBase", 0);
	Class sub;
	id inst;
	long r1, r2;

	CHECK(base != Nil);
	CHECK(class_addMethod(base, MKD_SEL("ping"), (IMP)ah_base_ping,
	                      "q16@0:8"));
	objc_registerClassPair(base);
	sub = objc_allocateClassPair(base, "MKDAddHookSub", 0);
	CHECK(sub != Nil);
	objc_registerClassPair(sub);

	inst = MID(MID((id)sub, "alloc"), "init");
	CHECK(inst != nil);

	/* Cycle 1: addhook on sub, then superclass hook on base. */
	memset(&test_ah, 0, sizeof(test_ah));
	memset(&test_sup_h, 0, sizeof(test_sup_h));
	CHECK(mkd_addhook_set(&test_ah, sub, "ping", "q16@0:8",
	                      (IMP)ah_sub_hook));
	CHECK(mkd_hook_admit(&test_sup_h, "MKDAddHookBase", "ping", "q16@0:8",
	                     0, 1, (IMP)ah_sup_hook));
	test_sub_hits = test_sup_hits = 0;
	r1 = MSG(long, inst, "ping");
	CHECK(r1 == 111 && test_sub_hits == 1 && test_sup_hits == 1);

	/* Unhook super and finalize addhook (fin=1), simulating unload. */
	CHECK(mkd_hook_remove(&test_sup_h));
	CHECK(mkd_addhook_rm(&test_ah, "ping", (IMP)ah_sub_hook, 1));
	CHECK(MSG(long, inst, "ping") == 1);

	/* Cycle 2: fresh reload installs addhook before super hook again. */
	memset(&test_ah, 0, sizeof(test_ah));
	memset(&test_sup_h, 0, sizeof(test_sup_h));
	CHECK(mkd_addhook_set(&test_ah, sub, "ping", "q16@0:8",
	                      (IMP)ah_sub_hook));
	CHECK(mkd_hook_admit(&test_sup_h, "MKDAddHookBase", "ping", "q16@0:8",
	                     0, 1, (IMP)ah_sup_hook));
	test_sub_hits = test_sup_hits = 0;
	r2 = MSG(long, inst, "ping");
	CHECK(r2 == 111 && test_sub_hits == 1 && test_sup_hits == 1);

	CHECK(mkd_hook_remove(&test_sup_h));
	CHECK(mkd_addhook_rm(&test_ah, "ping", (IMP)ah_sub_hook, 1));
	CFRelease(inst);
}

extern int test_status_discovery(void);

int
main(void)
{
	size_t grid_cases, ov_traces, order_triples;

	test_addhook_rehook_after_finalize();
	grid_cases = test_tray_grid();
	test_window_subscriptions();
	test_tiling_reserve();
	ov_traces = test_native_overview();
	order_triples = test_status_order_and_tray_layout();
	test_menubar_items_catalog();
	test_tray_kde_grouping();
	test_tray_overflow_eviction();
	CHECK(test_status_discovery() == 0);

	printf("PASS: panel-pure (tray-grid=%zu, overview-traces=%zu, "
	       "status-order-triples=%zu)\n",
	       grid_cases, ov_traces, order_triples);
	return 0;
}
