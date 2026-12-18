#define TEST_APPKIT
#define TEST_OBJC_CLASS
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include "helpers.h"
#include "../src/objc-hook.h"
#include "../src/objc.h"
#include "../src/menubar/native-events.h"
#include "../src/menubar/popup-anchor.h"
#include "../src/menubar/popup-hold.h"
#include "../src/menubar/popup-place.h"
#include "../src/menubar/popup-session.h"
#include "../src/menubar/popup-anchor-shm.h"
#include "../src/menubar/server-popup-place.h"

#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

struct test_target {
	int id;
	long extra;
};
struct log_entry {
	int kind, id, active;
};
struct session_ctx {
	struct mkd_popup_session *sess;
	int mode;
	struct log_entry log[32];
	size_t nlog;
	id menu;
	int hit_calls, key_calls, repost_calls;
	CGPoint last_pt, repost_pt;
	int last_down;
	unsigned long last_btn, repost_btn, repost_mods;
	double last_ts, repost_ts;
	int next_hit_ret, next_hit_target, next_key_ret, next_key_target;
};

static Class mock_tracker_cls;
static ptrdiff_t mock_root_off;
static struct {
	int prepared, popped;
	CGSize pre_sz, post_sz;
	CGPoint loc;
} mock_menu_st;

static void
mock_menu_update(id s, SEL c)
{
	(void)s, (void)c, mock_menu_st.prepared++;
}
static CGSize
mock_menu_size(id s, SEL c)
{
	(void)s, (void)c;
	return mock_menu_st.prepared ? mock_menu_st.post_sz :
	                               mock_menu_st.pre_sz;
}
static BOOL
mock_menu_pop(id s, SEL c, id it, CGPoint loc, id v)
{
	(void)s, (void)c, (void)it, (void)v;
	mock_menu_st.popped++, mock_menu_st.loc = loc;
	return YES;
}

static void
test_present_anchored(void)
{
	/* sx, sy, sw, sh, edge, sp, pw, ph, ex, ey, top, align, check_x */
	static const double cs[][13] = {
		{ 1400, 844, 32, 48, 844, 8, 220, 140, 1212, 836, 1, 1, 1 },
		{ 120, 844, 50, 48, 844, 8, 220, 140, 120, 836, 1, 0, 1 },
		{ 120, 852, 50, 48, 852, 0, 220, 140, 120, 852, 1, 0, 1 },
		{ 200, 844, 40, 48, 844, 8, 220, 1200, 0, 836, 1, 1, 0 },
		{ 1410, 8, 28, 48, 56, 8, 240, 160, 1192, 224, 0, 1, 1 },
		{ 1410, 0, 28, 48, 48, 0, 240, 160, 1200, 208, 0, 1, 1 },
		{ 300, 844, 40, 48, NAN, 8, 200, 120, 220, 836, 1, 1, 1 },
	};
	CGRect scr = CGRectMake(0, 0, 1440, 900);
	struct mkd_popup_anchor a = { 0 };
	Class mcls;
	id m;
	CGFloat pad;
	size_t i;

	mcls = objc_allocateClassPair(objc_getClass("NSMenu"),
	                              "MKDPopupPlaceMockMenu", 0);
	CHECK(mcls != Nil &&
	      mkd_class_method(mcls, "update", (IMP)mock_menu_update, NULL) &&
	      mkd_class_method(mcls, "size", (IMP)mock_menu_size, NULL) &&
	      mkd_class_method(mcls,
	                        "popUpMenuPositioningItem:atLocation:inView:",
	                        (IMP)mock_menu_pop, NULL));
	objc_registerClassPair(mcls);
	m = MID((id)mcls, "new");
	CHECK(m != 0);
	MSG3(id, m, "addItemWithTitle:action:keyEquivalent:", id, STR("Item"),
	     SEL, NULL, id, STR(""));
	pad = mkd_popup_menu_top_padding(m);

	for (i = 0; i < TEST_LEN(cs); i++) {
		const double *r = cs[i];
		memset(&mock_menu_st, 0, sizeof(mock_menu_st));
		mock_menu_st.pre_sz = CGSizeMake(10, 10);
		mock_menu_st.post_sz = CGSizeMake(r[6], r[7]);
		a = (struct mkd_popup_anchor){
			CGRectMake(r[0], r[1], r[2], r[3]),
			scr,
			r[4],
			r[5],
			(int)r[10],
			(int)r[11]
		};
		CHECK(mkd_popup_menu_present_anchored(m, &a) == 1 &&
		      mock_menu_st.prepared == 1 && mock_menu_st.popped == 1 &&
		      (!r[12] || NEAR(mock_menu_st.loc.x, r[8])) &&
		      NEAR(mock_menu_st.loc.y, r[9] - pad));
	}
	memset(&mock_menu_st, 0, sizeof(mock_menu_st));
	mock_menu_st.post_sz = CGSizeMake(200, 100);
	CHECK(mkd_popup_menu_present(m, 300.0, 852.0, 1) == 1 &&
	      mock_menu_st.prepared == 1 && mock_menu_st.popped == 1 &&
	      NEAR(mock_menu_st.loc.x, 300.0) &&
	      NEAR(mock_menu_st.loc.y, 852.0 - pad));
	CHECK(mkd_popup_menu_present_anchored(0, &a) == 0 &&
	      mkd_popup_menu_present_anchored(m, NULL) == 0);
	CFRelease(m), objc_disposeClassPair(mcls);
	CHECK(mkd_popup_anchor_clear());
}

static void
test_place_tables(void)
{
	static const double sc_in[5] = { 8, 0, -8, NAN, INFINITY },
			    sc_ex[5] = { 8, 0, 0, 0, 0 },
			    heights[4] = { 80, 180, 400, 650 },
			    xs[3] = { 80, 520, 1320 };
	static const double et[][6] = {
		{ 844, 1, 200, 20, 8, 856 }, { 852, 1, 200, 20, 0, 872 },
		{ 56, 0, 200, 40, 8, 224 },  { 48, 0, 200, 40, 0, 208 },
		{ 844, 1, 200, 0, -5, 844 }, { 56, 0, 200, 0, NAN, 256 },
	};
	static const double bands[][5] = {
		{ 844, 844, 8, 836, 1 },
		{ 852, 852, 0, 852, 1 },
		{ 8, 56, 8, 64, 0 },
		{ 0, 48, 0, 48, 0 },
	};
	static const struct PopupMargin ms[4] = {
		{ 0, 0, 0, 0 },
		{ 9.5, 30.5, 75.5, 30.5 },
		{ 20, 16, 40, 24 },
		{ 20, 20, 75.5, 20 },
	};
	const CGRect scrs[4] = {
		CGRectMake(0, 0, 1440, 900),
		CGRectMake(0, 0, 160, 900),
		CGRectMake(-1920, 100, 1920, 1080),
		CGRectZero,
	};
	/* sx, sy, sw, sh, si, ed, sp, top, align, w, h, mi, ex, ey, cx, wrap
	 */
	static const double pl[][16] = {
		{ 520, 844, 44, 48, 0, 844, 4, 1, 1, 220, 140, 0, 0, 840, 0,
		  0 },
		{ 520, 844, 44, 48, 0, 844, 12, 1, 1, 220, 140, 0, 0, 832, 0,
		  0 },
		{ 520, 844, 44, 48, 0, 844, -8, 1, 1, 220, 140, 0, 0, 844, 0,
		  0 },
		{ 520, 844, 44, 48, 0, 844, NAN, 1, 1, 220, 140, 0, 0, 844, 0,
		  0 },
		{ 520, 844, 44, 48, 0, 844, INFINITY, 1, 1, 220, 140, 0, 0,
		  844, 0, 0 },
		{ 520, 844, 44, 48, 0, NAN, 8, 1, 1, 220, 140, 0, 0, 836, 0,
		  0 },
		{ 520, 8, 44, 48, 0, NAN, 8, 0, 1, 220, 140, 0, 0, 204, 0, 0 },
		{ 120.4, 844, 48, 48, 0, 844, 8, 1, 0, 200, 150, 0, 120, 836,
		  1, 0 },
		{ 500, 844, 33, 48, 0, 844, 8, 1, 1, 200, 150, 0, 417, 836, 1,
		  0 },
		{ 500, 844, 40, 48, 0, 844, 8, 1, 1, 200, 300, 2, 424, 856, 1,
		  0 },
		{ 500, 844, 40, 48, 0, 844, 8, 1, 0, 200, 300, 2, 484, 856, 1,
		  0 },
		{ 700, 844, 32, 48, 0, 844, 8, 1, 1, 240, 180, 0, 596, 836, 1,
		  1 },
		{ 700, 844, 32, 48, 0, 844, 8, 1, 1, 360, 400, 3, 536, 856, 1,
		  1 },
		{ 700, 8, 32, 48, 0, 56, 8, 0, 1, 240, 180, 0, 596, 244, 1,
		  1 },
		{ 700, 8, 32, 48, 0, 56, 8, 0, 1, 360, 400, 3, 536, 388.5, 1,
		  1 },
		{ 4, 844, 24, 48, 0, 844, 8, 1, 1, 240, 160, 0, 8, 836, 1, 0 },
		{ 4, 844, 24, 48, 0, 852, 0, 1, 1, 240, 160, 0, 0, 852, 1, 0 },
		{ 1410, 844, 30, 48, 0, 844, 8, 1, 1, 240, 160, 0, 1192, 836,
		  1, 0 },
		{ 1410, 844, 30, 48, 0, 852, 0, 1, 1, 240, 160, 0, 1200, 852,
		  1, 0 },
		{ 1350, 844, 60, 48, 0, 844, 8, 1, 0, 240, 160, 0, 1192, 836,
		  1, 0 },
		{ 1350, 844, 60, 48, 0, 852, 0, 1, 0, 240, 160, 0, 1200, 852,
		  1, 0 },
		{ 60, 844, 32, 48, 1, 844, 8, 1, 1, 240, 160, 0, 8, 836, 1,
		  0 },
		{ 60, 844, 32, 48, 1, 852, 0, 1, 1, 240, 160, 0, 0, 852, 1,
		  0 },
		{ 400, 100, 32, 32, 0, 100, 8, 1, 1, 200, 250, 0, 0, 258, 0,
		  0 },
		{ 400, 100, 32, 32, 0, 100, 0, 1, 1, 200, 250, 0, 0, 250, 0,
		  0 },
		{ 1200, 8, 32, 48, 0, 56, 8, 0, 1, 360, 1200, 3, 0, 912, 0,
		  0 },
		{ 1200, 8, 32, 48, 0, 48, 0, 0, 1, 360, 1200, 3, 0, 920, 0,
		  0 },
		{ -1918, 1124, 20, 48, 2, 1124, 8, 1, 1, 200, 150, 0, -1912,
		  1116, 1, 0 },
		{ -10, 1124, 20, 48, 2, 1124, 8, 1, 1, 200, 150, 0, -208, 1116,
		  1, 0 },
		{ -50, 844, 20, 48, 3, 844, 8, 1, 1, 200, 150, 0, -140, 836, 1,
		  0 },
		/* MKD_POPUP_ALIGN_RIGHT (align=2): KDE System Tray right-edge
		 * alignment on attached/floating top/bottom/multi-monitor. */
		{ 0, 852, 1440, 48, 0, 852, 0, 1, 2, 300, 240, 0, 1140, 852, 1,
		  0 },
		{ 0, 844, 1440, 48, 0, 844, 8, 1, 2, 300, 240, 0, 1132, 836, 1,
		  0 },
		{ 0, 852, 1440, 48, 0, 852, 0, 1, 2, 340, 240, 2, 1124, 872, 1,
		  0 },
		{ 0, 8, 1440, 48, 0, 56, 8, 0, 2, 300, 240, 2, 1156, 264, 1,
		  0 },
		{ 500, 844, 400, 48, 0, 844, 8, 1, 2, 200, 150, 0, 700, 836, 1,
		  0 },
		{ -1920, 1124, 1920, 48, 2, 1124, 8, 1, 2, 240, 160, 0, -248,
		  1116, 1, 0 },
	};
	size_t i, bi, hi, mi;
	CGPoint pt, wp;

	for (i = 0; i < TEST_LEN(sc_in); i++)
		CHECK(NEAR(popup_spacing_clamp(sc_in[i]), sc_ex[i]));
	for (i = 0; i < TEST_LEN(et); i++)
		CHECK(NEAR(popup_edge_top(et[i][0], (int)et[i][1], et[i][2],
		                          et[i][3], et[i][4]),
		           et[i][5]));
	for (bi = 0; bi < TEST_LEN(bands); bi++)
		for (i = 0; i < 3; i++)
			for (hi = 0; hi < 4; hi++)
				for (mi = 0; mi < 3; mi++) {
					int top = (int)bands[bi][4];
					struct mkd_popup_anchor a = {
						CGRectMake(xs[i], bands[bi][0],
						           40, 48),
						scrs[0],
						bands[bi][1],
						bands[bi][2],
						top,
						i ? MKD_POPUP_ALIGN_CENTER :
						    MKD_POPUP_ALIGN_LEFT
					};
					double vis;
					pt = mkd_popup_place(
						&a,
						CGSizeMake(260, heights[hi]),
						ms[mi]);
					vis = top ? pt.y - ms[mi].top :
					            pt.y - heights[hi] +
					                      ms[mi].bottom;
					CHECK(NEAR(vis, bands[bi][3]));
				}
	for (i = 0; i < TEST_LEN(pl); i++) {
		const double *r = pl[i];
		CGRect sl = CGRectMake(r[0], r[1], r[2], r[3]),
		       sc = scrs[(int)r[4]];
		CGSize sz = CGSizeMake(r[9], r[10]);
		struct PopupMargin m = ms[(int)r[11]];
		struct mkd_popup_anchor a = { sl,   sc,        r[5],
		                               r[6], (int)r[7], (int)r[8] };
		pt = mkd_popup_place(&a, sz, m);
		CHECK((!r[14] || NEAR(pt.x, r[12])) && NEAR(pt.y, r[13]));
		if (r[15]) {
			wp = popup_place(sl, r[5], sc, sz, m, r[6]);
			CHECK(NEAR(pt.x, wp.x) && NEAR(pt.y, wp.y));
		}
	}
	pt = mkd_popup_place(NULL, CGSizeMake(100, 100), ms[0]);
	CHECK(NEAR(pt.x, 0.0) && NEAR(pt.y, 0.0));
}

static void
check_place_case(CGRect scr, int top, int align, double raw_sp,
                 struct PopupMargin m, CGSize sz, double sx, double edge,
                 size_t *dual_cases)
{
	const double primary_h = 900.0;
	const double panel_h = 48.0;
	double sp = popup_spacing_clamp(raw_sp);
	double slot_y = top ? edge : scr.origin.y;
	double vis_w = fmax(0.0, sz.width - m.left - m.right);
	double vis_h = sz.height - m.top - m.bottom;
	CGRect sl = CGRectMake(sx, slot_y, 36.0, panel_h);
	struct mkd_popup_anchor a = { sl, scr, edge, raw_sp, top, align };
	CGPoint pt = mkd_popup_place(&a, sz, m);

	CHECK(isfinite(pt.x) && isfinite(pt.y));

	/* Horizontal containment. */
	if (vis_w <= scr.size.width - 2.0 * sp) {
		double min_x = scr.origin.x + sp;
		double max_x = scr.origin.x + scr.size.width - sp;

		CHECK(pt.x + m.left >= min_x - 1e-9);
		CHECK(pt.x + m.left + vis_w <= max_x + 1e-9);
		if (sz.width >= m.left + m.right)
			CHECK(pt.x + sz.width - m.right <= max_x + 1e-9);
	} else {
		CHECK(fabs((pt.x + m.left) - (scr.origin.x + sp)) < 1e-9);
	}

	/* Vertical containment. */
	if (vis_h <= scr.size.height - 2.0 * sp) {
		double min_y = scr.origin.y + sp;
		double max_y = scr.origin.y + scr.size.height - sp;

		CHECK(pt.y - m.top <= max_y + 1e-9);
		CHECK(pt.y - sz.height + m.bottom >= min_y - 1e-9);
	} else {
		double max_y = scr.origin.y + scr.size.height - sp;

		CHECK(fabs((pt.y - m.top) - max_y) < 1e-9);
	}

	/* Exact edge contact when fitting between panel and opposite edge. */
	if (top && vis_h <= edge - scr.origin.y - 2.0 * sp)
		CHECK(fabs((pt.y - m.top) - (edge - sp)) < 1e-9);
	if (!top &&
	    vis_h <= scr.origin.y + scr.size.height - edge - 2.0 * sp)
		CHECK(fabs((pt.y - sz.height + m.bottom) - (edge + sp)) <
		      1e-9);

	/* Universal AppKit <-> WS CG duality with asymmetric margins. */
	if (align == MKD_POPUP_ALIGN_LEFT) {
		struct mkd_ws_popup_anchor ws_a = { 0 };
		CGPoint ws;

		ws_a.top_panel = top;
		ws_a.slot_x = sx;
		ws_a.edge_cg = primary_h - edge;
		ws_a.spacing = raw_sp;
		ws_a.scr_x = scr.origin.x;
		ws_a.scr_y = primary_h - (scr.origin.y + scr.size.height);
		ws_a.scr_w = scr.size.width;
		ws_a.scr_h = scr.size.height;
		ws = mkd_ws_popup_place(&ws_a, sz, m);
		CHECK(fabs(ws.x - pt.x) < 1e-9);
		CHECK(fabs(ws.y - (primary_h - pt.y)) < 1e-9);
		(*dual_cases)++;
	}
}

static void
check_place_grid(CGRect scr, int top, int align, double edge, size_t *cases,
                 size_t *dual_cases)
{
	static const double spacings[] = { -8.0, 0.0, 4.0, 8.0, NAN,
		                           INFINITY };
	static const struct PopupMargin margins[] = {
		{ 0.0, 0.0, 0.0, 0.0 },
		{ 9.5, 30.5, 75.5, 18.5 },
		{ 20.0, 16.0, 40.0, 24.0 },
		{ 12.0, 8.0, 96.0, 36.0 },
	};
	static const double sizes[][2] = {
		{ 80.0, 60.0 },    { 240.0, 160.0 }, { 420.0, 280.0 },
		{ 220.0, 1200.0 }, { 2000.0, 150.0 },
	};
	static const double xfracs[] = { -0.05, 0.01, 0.5, 0.99, 1.05 };
	size_t spi, mi, szi, xi;

	for (spi = 0; spi < TEST_LEN(spacings); spi++) {
		for (mi = 0; mi < TEST_LEN(margins); mi++) {
			for (szi = 0; szi < TEST_LEN(sizes); szi++) {
				CGSize sz = CGSizeMake(sizes[szi][0],
				                       sizes[szi][1]);

				for (xi = 0; xi < TEST_LEN(xfracs); xi++) {
					double sx = scr.origin.x +
					            scr.size.width *
					                    xfracs[xi];

					check_place_case(scr, top, align,
					                 spacings[spi],
					                 margins[mi], sz, sx,
					                 edge, dual_cases);
					(*cases)++;
				}
			}
		}
	}
}

static void
test_place_invariants(void)
{
	const CGRect screens[3] = {
		CGRectMake(0.0, 0.0, 1440.0, 900.0),
		CGRectMake(-1920.0, 100.0, 1920.0, 1080.0),
		CGRectMake(0.0, 0.0, 160.0, 900.0),
	};
	const double panel_h = 48.0;
	size_t si, cases = 0, dual_cases = 0;
	int top, align;

	for (si = 0; si < TEST_LEN(screens); si++) {
		CGRect scr = screens[si];

		for (top = 0; top < 2; top++) {
			double edge = top ? scr.origin.y + scr.size.height -
			                            panel_h :
			                    scr.origin.y + panel_h;

			for (align = MKD_POPUP_ALIGN_LEFT;
			     align <= MKD_POPUP_ALIGN_RIGHT; align++)
				check_place_grid(scr, top, align, edge, &cases,
				                 &dual_cases);
		}
	}
	CHECK(cases == 10800 && dual_cases == 3600);
}

static void
log_push(struct session_ctx *c, int kind, int idv)
{
	CHECK(c->nlog < TEST_LEN(c->log));
	c->log[c->nlog++] =
		(struct log_entry){ kind, idv,
		                    mkd_popup_session_active(c->sess) };
}
static void
sess_on_state(int open, const void *target, void *ctx)
{
	log_push(ctx, open ? 1 : 0, ((const struct test_target *)target)->id);
}
static id
sess_active_menu(const void *target, void *ctx)
{
	(void)target;
	return ((struct session_ctx *)ctx)->menu;
}
static int
sess_hit_panel(CGPoint pt, int down, unsigned long btn, double ts,
               void *next_out, void *ctx)
{
	struct session_ctx *c = ctx;
	struct test_target *nx = next_out;
	c->hit_calls++, c->last_pt = pt, c->last_down = down,
			c->last_btn = btn, c->last_ts = ts;
	if (c->next_hit_ret == MKD_POPUP_HIT_SWITCH)
		*nx = (struct test_target){ c->next_hit_target, 99 };
	return c->next_hit_ret;
}
static int
sess_key_event(id ev, void *next_out, void *ctx)
{
	struct session_ctx *c = ctx;
	struct test_target *nx = next_out;
	(void)ev, c->key_calls++;
	if (c->next_key_ret == MKD_POPUP_HIT_SWITCH)
		*nx = (struct test_target){ c->next_key_target, 77 };
	return c->next_key_ret;
}
static void
sess_repost(CGPoint pt, unsigned long btn, unsigned long mods, double ts,
            void *ctx)
{
	struct session_ctx *c = ctx;
	CHECK(!mkd_popup_session_active(c->sess));
	c->repost_calls++, c->repost_pt = pt, c->repost_btn = btn,
			   c->repost_mods = mods, c->repost_ts = ts;
}
static id
make_mouse_ev(unsigned long type, CGPoint loc, unsigned long mods, double ts,
              long winnum)
{
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	                long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName("mouseEventWithType:location:modifierFlags:"
		                 "timestamp:windowNumber:context:eventNumber:"
		                 "clickCount:pressure:"),
		type, loc, mods, ts, winnum, (id)0, 1L, 1L, 1.0f);
}
static id
make_key_ev(unsigned short code)
{
	id s = STR("");
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	                long, id, id, id, BOOL, unsigned short))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName("keyEventWithType:location:modifierFlags:"
		                 "timestamp:windowNumber:context:characters:"
		                 "charactersIgnoringModifiers:isARepeat:"
		                 "keyCode:"),
		10UL, CGPointZero, 0UL, 0.0, 0L, (id)0, s, s, NO, code);
}
static id
next_ev(id app, unsigned long long mask)
{
	return MSG4(id, app, "nextEventMatchingMask:untilDate:inMode:dequeue:",
	            unsigned long long, mask, id, 0, id,
	            (id)kCFRunLoopDefaultMode, BOOL, YES);
}
static BOOL
send_track_mouse(Method m, id tr, unsigned long type, CGPoint loc,
                 unsigned long mods, double ts, long wn)
{
	id ev = make_mouse_ev(type, loc, mods, ts, wn);
	id tev = MSG1(id, MID(CLS("_NSMenuTrackingEvent"), "alloc"),
	              "initWithEvent:", id, ev);
	BOOL r = ((BOOL (*)(id, SEL, id))method_getImplementation(m))(
		tr, method_getName(m), tev);
	return CFRelease(tev), r;
}
static BOOL
send_track_key(Method m, id tr, unsigned short code)
{
	return ((BOOL (*)(id, SEL, id))method_getImplementation(m))(
		tr, method_getName(m), make_key_ev(code));
}

static void
dispatch_native_session_events(struct session_ctx *c)
{
	Class ts_cls = objc_getClass("NSMenuTrackingSession");
	Method m_dn = class_getInstanceMethod(
		ts_cls, sel_registerName("_trackDownEventHandler:"));
	Method m_mv = class_getInstanceMethod(
		ts_cls, sel_registerName("_trackMovedDraggedEventHandler:"));
	Method m_key = class_getInstanceMethod(
		ts_cls, sel_registerName("_keyDownEventHandler:"));
	id win, tr;
	long wn;

	CHECK(m_dn && m_mv && m_key);
	win = MSG4(id, MID(CLS("NSWindow"), "alloc"),
	           "initWithContentRect:styleMask:backing:defer:", CGRect,
	           CGRectMake(100, 200, 300, 40), unsigned long, 0UL,
	           unsigned long, 2UL, BOOL, NO);
	MV1(win, "setReleasedWhenClosed:", BOOL, NO);
	wn = mkd_winnum(win), tr = MID((id)mock_tracker_cls, "new");
	*(id *)((char *)tr + mock_root_off) = c->menu;

	if (c->mode == 5) {
		c->next_hit_ret = MKD_POPUP_HIT_CANCEL_REPOST;
		CHECK(send_track_mouse(m_dn, tr, 1UL, CGPointMake(12, 8), 0UL,
		                       200.5, wn) == YES &&
		      c->sess->has_repost == 1 && c->sess->repost_ev != 0);
	} else if (c->mode == 6) {
		c->next_hit_ret = MKD_POPUP_HIT_CANCEL_REPOST;
		CHECK(send_track_mouse(m_dn, tr, 3UL, CGPointMake(320, 880),
		                       0x40000UL, 222.5, 0L) == YES &&
		      c->sess->has_repost == 1 && !c->sess->repost_ev);
	} else {
		c->next_hit_ret = MKD_POPUP_HIT_CONSUME;
		CHECK(send_track_mouse(m_dn, tr, 1UL, CGPointMake(15, 10), 0UL,
		                       123.5, wn) == YES &&
		      c->hit_calls == 1 && c->last_down == 1 &&
		      c->last_btn == 0UL && NEAR(c->last_ts, 123.5) &&
		      NEAR(c->last_pt.x, 115.0) && NEAR(c->last_pt.y, 210.0));
		CHECK(send_track_mouse(m_mv, tr, 5UL, CGPointMake(20, 12), 0UL,
		                       124.0, wn) == YES &&
		      c->hit_calls == 2 && c->last_down == 0 &&
		      c->last_btn == 0UL && NEAR(c->last_pt.x, 120.0));
		c->next_hit_ret = MKD_POPUP_HIT_SWITCH,
		c->next_hit_target = 2;
		CHECK(send_track_mouse(m_dn, tr, 3UL, CGPointMake(25, 14), 0UL,
		                       125.0, wn) == YES &&
		      c->hit_calls == 3 && c->last_down == 1 &&
		      c->last_btn == 1UL && c->sess->has_pend == 1 &&
		      c->sess->woken == 1);
		c->next_key_ret = MKD_POPUP_HIT_CONSUME;
		CHECK(send_track_key(m_key, tr, 124) == YES &&
		      c->key_calls == 1);
		c->next_key_ret = MKD_POPUP_HIT_CANCEL;
		CHECK(send_track_key(m_key, tr, 124) == YES &&
		      c->key_calls == 2 && c->sess->has_pend == 0);
		c->next_hit_ret = MKD_POPUP_HIT_SWITCH,
		c->next_hit_target = 2;
		CHECK(send_track_mouse(m_dn, tr, 1UL, CGPointMake(30, 14), 0UL,
		                       126.0, wn) == YES &&
		      c->sess->has_pend == 1);
	}
	MV(win, "close"), CFRelease(win), CFRelease(tr);
}

static void
sess_present(const void *target, void *ctx)
{
	struct session_ctx *c = ctx;
	const struct test_target *t = target,
				 *cur = mkd_popup_session_current(c->sess);
	struct test_target nx;
	CHECK(mkd_popup_session_active(c->sess) && cur && cur->id == t->id &&
	      mkd_popup_session_opened_at(c->sess) > 0.0);
	log_push(c, 2, t->id);
	if (c->mode == 1 && t->id < 3)
		nx = (struct test_target){ t->id + 1, (t->id + 1) * 10L },
		mkd_popup_session_open(c->sess, &nx);
	else if (c->mode == 2)
		mkd_popup_session_open(c->sess, t);
	else if (c->mode == 3)
		nx = (struct test_target){ 2, 20 },
		mkd_popup_session_open(c->sess, &nx),
		mkd_popup_session_cancel(c->sess, 1);
	else if ((c->mode >= 4 && c->mode <= 6) && t->id == 1)
		dispatch_native_session_events(c);
}

static void
run_mode(struct mkd_popup_session *s, struct session_ctx *c,
         const struct mkd_popup_session_ops *ops, int mode, id menu)
{
	struct test_target t1 = { 1, 10 };
	memset(c, 0, sizeof(*c)), c->sess = s, c->mode = mode, c->menu = menu;
	mkd_popup_session_init(s, ops, sizeof(t1), c);
	mkd_popup_session_open(s, &t1);
	CHECK(!mkd_popup_session_active(s) && !mkd_popup_session_current(s));
}
static void
check_log(const struct session_ctx *c, const struct log_entry *exp, size_t n)
{
	size_t i;
	CHECK(c->nlog == n);
	for (i = 0; i < n; i++)
		CHECK(c->log[i].kind == exp[i].kind &&
		      c->log[i].id == exp[i].id &&
		      (exp[i].active < 0 ||
		       c->log[i].active == exp[i].active));
}

static void
test_session_lifecycle(void)
{
	static const struct mkd_popup_session_ops ops = {
		sess_present,   sess_active_menu, sess_hit_panel,
		sess_key_event, sess_on_state,    NULL,
		sess_repost
	};
	static const struct log_entry exp0[3] = { { 1, 1, 1 },
	                                          { 2, 1, 1 },
	                                          { 0, 1, 0 } };
	static const struct log_entry exp1[9] = {
		{ 1, 1, 1 }, { 2, 1, -1 }, { 0, 1, 1 },
		{ 1, 2, 1 }, { 2, 2, -1 }, { 0, 2, 1 },
		{ 1, 3, 1 }, { 2, 3, -1 }, { 0, 3, 0 },
	};
	struct mkd_popup_session zero = { 0 }, s;
	struct session_ctx c;
	struct test_target t1 = { 1, 10 };
	id app, menu, keep_ev, got_ev;
	int saw_keep = 0, saw_wake = 0;

	CHECK(!mkd_popup_session_active(&zero) &&
	      !mkd_popup_session_current(&zero) &&
	      mkd_popup_session_ready(&zero));
	mkd_popup_session_teardown(&zero);
	CHECK(mkd_popup_session_ready(&zero));
	mkd_popup_session_init(&s, &ops, 0, NULL);
	mkd_popup_session_open(&s, &t1);
	CHECK(!mkd_popup_session_active(&s) && mkd_popup_session_ready(&s));
	mkd_popup_session_init(&s, &ops, MKD_POPUP_SESSION_TARGET_MAX + 1,
	                        NULL);
	mkd_popup_session_open(&s, &t1);
	CHECK(!mkd_popup_session_active(&s) && mkd_popup_session_ready(&s));

	mkd_popup_session_init(&s, &ops, sizeof(t1), &c);
	CHECK(mkd_popup_session_opened_at(&s) < 0.0 &&
	      mkd_popup_session_closed_at(&s) < 0.0 &&
	      mkd_popup_session_ready(&s));
	run_mode(&s, &c, &ops, 0, 0);
	CHECK(mkd_popup_session_closed_at(&s) >=
	              mkd_popup_session_opened_at(&s) &&
	      mkd_popup_session_ready(&s));
	check_log(&c, exp0, TEST_LEN(exp0));
	run_mode(&s, &c, &ops, 1, 0);
	check_log(&c, exp1, TEST_LEN(exp1));
	CHECK(mkd_popup_session_ready(&s));
	run_mode(&s, &c, &ops, 2, 0), check_log(&c, exp0, TEST_LEN(exp0));
	run_mode(&s, &c, &ops, 3, 0), check_log(&c, exp0, TEST_LEN(exp0));

	mock_tracker_cls = objc_allocateClassPair(
		objc_getClass("NSObject"), "MKDPopupSessionTestTracker", 0);
	CHECK(mock_tracker_cls != Nil &&
	      class_addIvar(mock_tracker_cls, "_rootMenu", sizeof(id), 3,
	                    "@"));
	objc_registerClassPair(mock_tracker_cls);
	mock_root_off = ivar_getOffset(
		class_getInstanceVariable(mock_tracker_cls, "_rootMenu"));
	menu = MC("NSMenu", "new");
	app = MC("NSApplication", "sharedApplication");
	keep_ev = ((id (*)(id, SEL, size_t, CGPoint, size_t, double, long, id,
	                   short, long, long))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName("otherEventWithType:location:modifierFlags:"
		                 "timestamp:windowNumber:context:subtype:"
		                 "data1:data2:"),
		(size_t)15, CGPointZero, (size_t)0, 0.0, 0L, (id)0, (short)123,
		456L, 0L);
	MV2(app, "postEvent:atStart:", id, keep_ev, BOOL, YES);

	run_mode(&s, &c, &ops, 4, menu);
	CHECK(c.nlog == 6 && c.log[1].id == 1 && c.log[4].id == 2 &&
	      c.hit_calls == 4 && c.key_calls == 2);
	while ((got_ev = next_ev(app, 1ULL << 15))) {
		short st = MSG(short, got_ev, "subtype");
		long d1 = ML(got_ev, "data1");
		saw_keep |= (st == 123 && d1 == 456L);
		saw_wake |= (st == 0x4d35 && d1 == (long)(uintptr_t)&s);
	}
	CHECK(saw_keep && !saw_wake);

	/* Mode 5: windowed HIT_CANCEL_REPOST posts back to NSApp queue. */
	run_mode(&s, &c, &ops, 5, menu);
	CHECK(c.repost_calls == 0);
	got_ev = next_ev(app, 1ULL << 1);
	CHECK(got_ev && NEAR(MD(got_ev, "timestamp"), 200.5));

	/* Mode 6: windowless foreign HIT_CANCEL_REPOST invokes ops->repost. */
	run_mode(&s, &c, &ops, 6, menu);
	CHECK(c.repost_calls == 1 && c.repost_btn == 1UL &&
	      c.repost_mods == 0x40000UL && NEAR(c.repost_ts, 222.5) &&
	      NEAR(c.repost_pt.x, 320.0) && NEAR(c.repost_pt.y, 880.0));

	CFRelease(menu), objc_disposeClassPair(mock_tracker_cls),
		mock_tracker_cls = Nil;
	mkd_popup_session_teardown(&s);
	CHECK(mkd_popup_session_ready(&s));
}

static void
test_global_slots(void)
{
	const CGRect screen = { { -1440, 100 }, { 1440, 900 } };
	const double primary = 900;
	const double heights[] = { 40, 250, 700, 250, 40 };
	struct mkd_ws_popup_anchor shared = { 0 }, readback;
	struct mkd_popup_anchor a;
	struct PopupMargin none = { 0 };
	CGPoint app, global;
	CGSize size;
	double edge, pad;
	int top, gap;
	size_t i;

	for (top = 0; top < 2; top++) {
		edge = top ? 952 : 148;
		for (gap = 0; gap <= 8; gap += 8) {
			for (i = 0; i < TEST_LEN(heights); i++) {
				CGRect slot =
					CGRectMake(-550.0 + 100 * i,
					           top ? 952 : 100, 50, 48);

				a = mkd_popup_slot(slot, screen, edge, gap);
				mkd_ws_popup_anchor_arm(
					&shared, 42, top, slot.origin.x,
					primary - edge, gap, -1440, -100, 1440,
					900, -1440, top ? 0 : 852, 1440, 48, 0,
					1000000, 0);
				CHECK(mkd_ws_popup_anchor_read(&shared,
				                               &readback));
				size = CGSizeMake(250, heights[i]);
				app = mkd_popup_place(&a, size, none);
				for (pad = 0; pad <= 75; pad += 75) {
					struct PopupMargin gm = { pad, pad,
						                  pad, pad };

					global = mkd_ws_popup_place(
						&readback,
						CGSizeMake(
							size.width + pad * 2,
							size.height + pad * 2),
						gm);
					CHECK(NEAR(global.x + pad, app.x));
					CHECK(NEAR(global.y + pad,
					           primary - app.y));
				}
			}
		}
	}
	mkd_ws_popup_anchor_disarm(&shared);
	CHECK(mkd_ws_popup_anchor_read(&shared, &readback) && !readback.pid);
	{
		/* Asymmetric shadow margins and screen clamping in CG coords.
		 */
		const struct PopupMargin asym = { 12, 8, 18, 26 };
		const struct PopupMargin child_m = { 75.0, 75.0, 75.0, 75.0 };
		const CGSize root_sz = CGSizeMake(240, 160);
		const CGSize child_sz = CGSizeMake(390, 310);

		/* Top panel normal + left clamp */
		mkd_ws_popup_anchor_arm(&shared, 42, 1, 200.0, 48.0, 8.0, 0.0,
		                        0.0, 1440.0, 900.0, 0.0, 0.0, 1440.0,
		                        48.0, 0, 1000000, 0);
		CHECK(mkd_ws_popup_anchor_read(&shared, &readback));
		global = mkd_ws_popup_place(&readback, root_sz, asym);
		CHECK(NEAR(global.x + asym.left, 200.0) &&
		      NEAR(global.y + asym.top, 48.0 + 8.0));

		/* Top panel right-edge clamp */
		mkd_ws_popup_anchor_arm(&shared, 42, 1, 1380.0, 48.0, 8.0, 0.0,
		                        0.0, 1440.0, 900.0, 0.0, 0.0, 1440.0,
		                        48.0, 0, 1000000, 0);
		CHECK(mkd_ws_popup_anchor_read(&shared, &readback));
		global = mkd_ws_popup_place(&readback, root_sz, asym);
		CHECK(NEAR(global.x + root_sz.width - asym.right,
		           1440.0 - 8.0) &&
		      NEAR(global.y + asym.top, 48.0 + 8.0));

		/* Bottom panel normal + left-edge clamp */
		mkd_ws_popup_anchor_arm(&shared, 42, 0, 2.0, 852.0, 8.0, 0.0,
		                        0.0, 1440.0, 900.0, 0.0, 852.0, 1440.0,
		                        48.0, 0, 1000000, 0);
		CHECK(mkd_ws_popup_anchor_read(&shared, &readback));
		global = mkd_ws_popup_place(&readback, root_sz, asym);
		CHECK(NEAR(global.x + asym.left, 8.0) &&
		      NEAR(global.y + root_sz.height - asym.bottom,
		           852.0 - 8.0));

		/* Movement-group backdrop child keeps visible alignment */
		global = mkd_ws_popup_place(&readback, child_sz, child_m);
		CHECK(NEAR(global.x + child_m.left, 8.0) &&
		      NEAR(global.y + child_sz.height - child_m.bottom,
		           852.0 - 8.0));
	}
}

static void
test_panel_slots(void)
{
	CGRect screen = CGRectMake(-1440, 100, 1440, 900);
	CGRect task = CGRectMake(-526, 944, 52, 48);
	CGRect tray = CGRectMake(-526, 952, 30, 32);
	struct mkd_popup_anchor a = mkd_popup_slot(task, screen, 944, 8);
	struct mkd_popup_anchor b = mkd_popup_slot(tray, screen, 944, 8);
	struct PopupMargin none = { 0 }, inset = { 16, 32, 80, 10 };
	CGPoint app, card;

	app = mkd_popup_place(&a, CGSizeMake(260, 200), none);
	card = mkd_popup_place(&b, CGSizeMake(302, 296), inset);
	CHECK(a.top && b.top && NEAR(app.x, -526) && NEAR(app.y, 936));
	CHECK(NEAR(card.x + inset.left, app.x) &&
	      NEAR(card.y - inset.top, app.y));
	tray.origin.y = 112;
	b = mkd_popup_slot(tray, screen, NAN, INFINITY);
	CHECK(!b.top && NEAR(b.edge, 144) && !b.spacing);
	card = mkd_popup_place(&b, CGSizeMake(302, 296), inset);
	CHECK(NEAR(card.y - 296 + inset.bottom, 144));
	tray = CGRectMake(-194, 944, 30, 48);
	b = mkd_popup_slot(tray, screen, 944, 8);
	card = mkd_popup_place(&b, CGSizeMake(350, 296), inset);
	CHECK(NEAR(card.x + 350 - inset.right, -8));
	CHECK(NEAR(card.y - inset.top, 936));
	{
		CGRect out_b;
		CGPoint out_p;
		popup_backdrop_extend(CGRectMake(0, 0, 300, 300),
		                      CGPointMake(150, 150),
		                      CGPointMake(0.5, 0.5), 30.0, 1, &out_b,
		                      &out_p);
		CHECK(fabs(out_b.size.height - 330.0) < 0.01 &&
		      fabs(out_p.y - 165.0) < 0.01);
		CHECK(fabs(popup_top_pad_target(1, 33.5) - 182.0) < 0.01 &&
		      fabs(popup_top_pad_target(0, 1.0) - 32.0) < 0.01 &&
		      fabs(popup_top_pad_target(1, 200.0) - 200.0) < 0.01);
	}
}

/* --- Absorbed popup-hold pure-C exhaustive FSM (0ms sleep) --- */

struct hold_rec {
	id obj;
	unsigned closes, shows, displays;
};
static struct hold_rec hold_recs[16];
static size_t hold_nrec;
static IMP hold_foreign_prev;
static unsigned hold_foreign_calls, hold_shown_cb_calls;
static id hold_shown_last;

static struct hold_rec *
hold_rec_of(id o)
{
	size_t i;

	for (i = 0; i < hold_nrec; i++)
		if (hold_recs[i].obj == o)
			return &hold_recs[i];
	CHECK(hold_nrec < TEST_LEN(hold_recs));
	hold_recs[hold_nrec] = (struct hold_rec){ o, 0, 0, 0 };
	return &hold_recs[hold_nrec++];
}

static void
hold_imp_close(id s, SEL c)
{
	(void)c;
	hold_rec_of(s)->closes++;
}

static void
hold_imp_vis(id s, SEL c, BOOL v)
{
	(void)c;
	if (v)
		hold_rec_of(s)->shows++;
}

static void
hold_imp_vis_wrong(id s, SEL c, int v)
{
	(void)s, (void)c, (void)v;
}

static void
hold_imp_disp(id s, SEL c)
{
	(void)c;
	hold_rec_of(s)->displays++;
}

static void
hold_foreign_close(id s, SEL c)
{
	hold_foreign_calls++;
	((void (*)(id, SEL))hold_foreign_prev)(s, c);
}

static void
hold_on_show_cb(id w)
{
	struct hold_rec *r = hold_rec_of(w);

	CHECK(r->shows > 0 && r->displays > 0);
	hold_shown_cb_calls++;
	hold_shown_last = w;
}

static void
test_popup_hold_fsm(void)
{
	Class base_cls, pop_cls, wrong_cls, alt_cls;
	Method m_close, m_vis;
	IMP nat_close, nat_vis;
	id old1, old2, next, other, pending, weak_ref = nil;
	struct MkdPopupHold st0, st;

	hold_nrec = 0;
	hold_foreign_calls = 0;
	hold_shown_cb_calls = 0;
	hold_shown_last = nil;

	{
		static const struct test_meth_spec
			bm[1] = { { "close", (IMP)hold_imp_close,
			            "v16@0:8" } },
			pm[2] = { { "_setVisible:", (IMP)hold_imp_vis,
			            "v20@0:8B16" },
			          { "displayIfNeeded", (IMP)hold_imp_disp,
			            "v16@0:8" } },
			wm[1] = { { "_setVisible:", (IMP)hold_imp_vis_wrong,
			            "v20@0:8i16" } },
			am[1] = { { "_setVisible:", (IMP)hold_imp_vis,
			            "v20@0:8B16" } };

		base_cls = test_objc_ensure_class(objc_getClass("NSObject"),
		                                  "MKDPlaceHoldBase", NULL, 0,
		                                  bm, 1);
		pop_cls = test_objc_ensure_class(base_cls, "MKDPlaceHoldPopup",
		                                 NULL, 0, pm, 2);
		wrong_cls = test_objc_ensure_class(
			base_cls, "MKDPlaceHoldWrong", NULL, 0, wm, 1);
		alt_cls = test_objc_ensure_class(base_cls, "MKDPlaceHoldAlt",
		                                 NULL, 0, am, 1);
	}

	m_close = class_getInstanceMethod(pop_cls, MKD_SEL("close"));
	m_vis = class_getInstanceMethod(pop_cls, MKD_SEL("_setVisible:"));
	nat_close = method_getImplementation(m_close);
	nat_vis = method_getImplementation(m_vis);

	old1 = MID((id)pop_cls, "new");
	old2 = MID((id)pop_cls, "new");
	next = MID((id)pop_cls, "new");
	other = MID((id)base_cls, "new");

	/* State IDLE: invalid classes rejected, no-op end/take/release/remove.
	 */
	CHECK(!mkd_popup_hold_begin(wrong_cls) && !mkd_popup_hold_begin(Nil));
	CHECK(!mkd_popup_on_show(wrong_cls, hold_on_show_cb) &&
	      !mkd_popup_on_show(Nil, hold_on_show_cb));
	st0 = mkd_popup_hold_status();
	CHECK(!st0.holding && st0.count == 0);
	mkd_popup_hold_end(1);
	mkd_popup_hold_end(0);
	CHECK(mkd_popup_hold_take() == nil);
	mkd_popup_hold_release(nil);
	CHECK(mkd_popup_hold_status().early == st0.early);
	CHECK(mkd_popup_hold_remove());

	/* State HOLDING(0) -> HOLDING(1) -> HOLDING(2) -> next visible ->
	 * IDLE. */
	CHECK(mkd_popup_hold_begin(pop_cls) && mkd_popup_hold_begin(pop_cls));
	CHECK(!mkd_popup_hold_begin(alt_cls));
	st = mkd_popup_hold_status();
	CHECK(st.holding && st.count == 0 && st.switches == st0.switches + 1);
	/* Base class close unaffected; visible with 0 held does not end hold.
	 */
	MV(other, "close");
	CHECK(hold_rec_of(other)->closes == 1);
	MV1(next, "_setVisible:", BOOL, YES);
	CHECK(mkd_popup_hold_status().holding &&
	      hold_rec_of(next)->shows == 1);
	/* Hold two windows; self-visible & NO-visible keep both held. */
	MV(old1, "close");
	MV(old2, "close");
	CHECK(hold_rec_of(old1)->closes == 0 &&
	      hold_rec_of(old2)->closes == 0 &&
	      mkd_popup_hold_status().count == 2);
	MV1(old1, "_setVisible:", BOOL, YES);
	MV1(next, "_setVisible:", BOOL, NO);
	CHECK(hold_rec_of(old1)->closes == 0 &&
	      hold_rec_of(old2)->closes == 0 &&
	      mkd_popup_hold_status().holding);
	MV1(next, "_setVisible:", BOOL, YES);
	st = mkd_popup_hold_status();
	CHECK(!st.holding && st.count == 0 && st.shown == st0.shown + 1 &&
	      hold_rec_of(old1)->closes == 1 &&
	      hold_rec_of(old2)->closes == 1 &&
	      hold_rec_of(next)->displays == 1);

	/* State HOLDING -> end(1) early & end(0) non-early. */
	CHECK(mkd_popup_hold_begin(pop_cls));
	MV(old1, "close");
	mkd_popup_hold_end(1);
	CHECK(hold_rec_of(old1)->closes == 2 &&
	      !mkd_popup_hold_status().holding &&
	      mkd_popup_hold_status().early == st0.early + 1);
	mkd_popup_hold_end(1);
	CHECK(mkd_popup_hold_status().early == st0.early + 1);

	CHECK(mkd_popup_hold_begin(pop_cls));
	MV(old1, "close");
	mkd_popup_hold_end(0);
	CHECK(hold_rec_of(old1)->closes == 3 &&
	      mkd_popup_hold_status().early == st0.early + 1);

	/* State HOLDING -> TAKEN -> on_show -> release -> IDLE. */
	CHECK(mkd_popup_hold_begin(pop_cls));
	MV(old1, "close");
	pending = mkd_popup_hold_take();
	CHECK(pending != nil && !mkd_popup_hold_status().holding &&
	      mkd_popup_hold_status().count == 0);
	mkd_popup_hold_end(1);
	CHECK(hold_rec_of(old1)->closes == 3 &&
	      mkd_popup_hold_status().early == st0.early + 1);
	CHECK(mkd_popup_on_show(pop_cls, hold_on_show_cb));
	MV1(next, "_setVisible:", BOOL, NO);
	CHECK(hold_shown_cb_calls == 0);
	MV1(next, "_setVisible:", BOOL, YES);
	MV1(next, "_setVisible:", BOOL, YES);
	CHECK(hold_shown_cb_calls == 1 && hold_shown_last == next &&
	      hold_rec_of(next)->displays == 2 &&
	      hold_rec_of(old1)->closes == 3);
	mkd_popup_hold_release(pending);
	CHECK(hold_rec_of(old1)->closes == 4);
	CHECK(mkd_popup_on_show(pop_cls, hold_on_show_cb) &&
	      mkd_popup_on_show(Nil, NULL));
	MV1(next, "_setVisible:", BOOL, YES);
	CHECK(hold_shown_cb_calls == 1);

	/* Retained temporary window cleanup & exact IMP restore on remove. */
	CHECK(mkd_popup_hold_begin(pop_cls));
	{
		void *sub = objc_autoreleasePoolPush();
		id tmp = MID((id)pop_cls, "new");

		objc_initWeak(&weak_ref, tmp);
		MV(tmp, "close");
		CFRelease(tmp);
		objc_autoreleasePoolPop(sub);
	}
	{
		id alive = objc_loadWeakRetained(&weak_ref);
		CHECK(alive != nil);
		CFRelease(alive);
	}
	CHECK(mkd_popup_hold_remove());
	CHECK(!mkd_popup_hold_status().holding);
	{
		id dead = objc_loadWeakRetained(&weak_ref);
		CHECK(dead == nil);
	}
	objc_destroyWeak(&weak_ref);
	CHECK(method_getImplementation(class_getInstanceMethod(
		      pop_cls, MKD_SEL("close"))) == nat_close &&
	      method_getImplementation(m_vis) == nat_vis);

	/* State FOREIGN_WRAPPED: refuse remove until unwrapped, rehook works.
	 */
	CHECK(mkd_popup_hold_begin(pop_cls));
	m_close = class_getInstanceMethod(pop_cls, MKD_SEL("close"));
	hold_foreign_prev =
		method_setImplementation(m_close, (IMP)hold_foreign_close);
	CHECK(!mkd_popup_hold_remove() &&
	      method_getImplementation(m_close) == (IMP)hold_foreign_close);
	MV(old1, "close");
	CHECK(hold_rec_of(old1)->closes == 5 && hold_foreign_calls == 1);
	CHECK(mkd_popup_hold_begin(pop_cls));
	MV(old1, "close");
	CHECK(hold_rec_of(old1)->closes == 5 && hold_foreign_calls == 2);
	MV1(next, "_setVisible:", BOOL, YES);
	CHECK(hold_rec_of(old1)->closes == 6 && !mkd_popup_hold_remove());
	method_setImplementation(m_close, hold_foreign_prev);
	CHECK(mkd_popup_hold_remove() &&
	      method_getImplementation(m_close) == nat_close &&
	      mkd_popup_hold_remove());

	CFRelease(old1);
	CFRelease(old2);
	CFRelease(next);
	CFRelease(other);
	objc_disposeClassPair(alt_cls);
	objc_disposeClassPair(wrong_cls);
	objc_disposeClassPair(pop_cls);
	objc_disposeClassPair(base_cls);
}

/* --- Absorbed menubar-events hook-chain FSM across all 4 methods --- */

static unsigned ne_mice, ne_keys, ne_origs, ne_cancels, ne_stock_cancels;
static long ne_begun_mode;
static id ne_begun_owner, ne_fwd_owner, ne_fwd_ev;
static SEL ne_fwd_sel;
static int ne_consume, ne_retire, ne_cancel_consume, ne_cancel_recurse;
static BOOL ne_orig_res = YES;
static IMP ne_foreign_prev;

static int
ne_mouse_cb(id owner, id ev)
{
	(void)owner;
	if (ev && MSG(long, ev, "eventNumber") == 17317)
		ne_mice++;
	if (ne_retire)
		CHECK(mkd_native_events_remove());
	return ne_consume;
}

static int
ne_key_cb(id owner, id ev)
{
	(void)owner;
	if (ev && MSG(unsigned short, ev, "keyCode") == 126)
		ne_keys++;
	if (ne_retire)
		CHECK(mkd_native_events_remove());
	return ne_consume;
}

static void
ne_begin_cb(id owner)
{
	CHECK(ne_begun_mode == 3);
	ne_begun_owner = owner;
}

static int
ne_cancel_cb(id owner)
{
	ne_cancels++;
	if (ne_cancel_recurse)
		MV(owner, "cancelTracking");
	return ne_cancel_consume;
}

static const struct MkdNativeEventCalls ne_calls = {
	.mouse = ne_mouse_cb,
	.key = ne_key_cb,
	.begin = ne_begin_cb,
	.cancel = ne_cancel_cb,
	.down = ne_mouse_cb,
};

static BOOL
ne_stock_ev(id owner, SEL sel, id ev)
{
	ne_fwd_owner = owner;
	ne_fwd_sel = sel;
	ne_fwd_ev = ev;
	ne_origs++;
	return ne_orig_res;
}

static void
ne_stock_begin(id owner, SEL sel, long mode)
{
	(void)owner, (void)sel;
	ne_begun_mode = mode;
}

static void
ne_stock_cancel(id owner, SEL sel)
{
	(void)owner, (void)sel;
	ne_stock_cancels++;
}

static BOOL
ne_foreign_ev(id owner, SEL sel, id ev)
{
	return ((BOOL (*)(id, SEL, id))ne_foreign_prev)(owner, sel, ev);
}

static void
ne_foreign_begin(id owner, SEL sel, long mode)
{
	((void (*)(id, SEL, long))ne_foreign_prev)(owner, sel, mode);
}

static void
ne_check_ev_method_fsm(Method method)
{
	id app = MC("NSApplication", "sharedApplication");
	IMP saved = method_setImplementation(method, (IMP)ne_stock_ev);
	SEL sel = method_getName(method);
	unsigned before;

	ne_consume = 0;
	ne_retire = 0;
	ne_orig_res = YES;
	CHECK(mkd_native_events_install(&ne_calls));
	/* FOREIGN_WRAPPED: remove fails, inactive passes through, re-install
	 * intercepts through foreign wrapper, unwrap lets remove restore. */
	ne_foreign_prev = method_setImplementation(method, (IMP)ne_foreign_ev);
	CHECK(!mkd_native_events_remove() &&
	      method_getImplementation(method) == (IMP)ne_foreign_ev);
	before = ne_origs;
	CHECK(ne_foreign_ev(app, sel, nil) == YES && ne_origs == before + 1);
	CHECK(mkd_native_events_install(&ne_calls));
	ne_consume = 1;
	before = ne_origs;
	CHECK(ne_foreign_ev(app, sel, nil) == YES && ne_origs == before &&
	      !mkd_native_events_remove());
	method_setImplementation(method, ne_foreign_prev);
	CHECK(mkd_native_events_remove() &&
	      method_getImplementation(method) == (IMP)ne_stock_ev);

	/* REENTRANT_RETIRE: removing inside callback restores stock IMP while
	 * still forwarding current event to original IMP. */
	ne_consume = 0;
	ne_retire = 1;
	before = ne_origs;
	CHECK(mkd_native_events_install(&ne_calls));
	CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(method))(
		      app, sel, nil) == YES);
	CHECK(ne_origs == before + 1 &&
	      method_getImplementation(method) == (IMP)ne_stock_ev);
	ne_retire = 0;
	method_setImplementation(method, saved);
}

static void
ne_check_begin_fsm(Method beginm)
{
	id owner = MC("NSObject", "new");
	IMP saved = method_setImplementation(beginm, (IMP)ne_stock_begin);
	SEL sel = method_getName(beginm);

	CHECK(mkd_native_events_install(&ne_calls));
	ne_foreign_prev =
		method_setImplementation(beginm, (IMP)ne_foreign_begin);
	CHECK(!mkd_native_events_remove() &&
	      method_getImplementation(beginm) == (IMP)ne_foreign_begin);
	ne_begun_mode = 0;
	ne_begun_owner = nil;
	ne_foreign_begin(owner, sel, 3L);
	CHECK(ne_begun_mode == 3 && ne_begun_owner == nil);
	CHECK(mkd_native_events_install(&ne_calls));
	ne_foreign_begin(owner, sel, 3L);
	CHECK(ne_begun_owner == owner && !mkd_native_events_remove());
	method_setImplementation(beginm, ne_foreign_prev);
	CHECK(mkd_native_events_remove() &&
	      method_getImplementation(beginm) == (IMP)ne_stock_begin);
	method_setImplementation(beginm, saved);
	CFRelease(owner);
}

static void
ne_check_dispatch(id owner, Method m, id arg, unsigned exp_orig)
{
	CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(m))(
		      owner, method_getName(m), arg) == ne_consume);
	if (!ne_consume)
		CHECK(ne_origs == exp_orig && ne_fwd_owner == owner &&
		      ne_fwd_sel == method_getName(m) && ne_fwd_ev == arg);
}

static void
test_native_events_fsm(void)
{
	Class ts_cls = objc_getClass("NSMenuTrackingSession");
	Class m_cls = objc_getClass("NSMenu");
	struct {
		Method m;
		IMP stock, orig;
	} slots[6] = {
		{ class_getInstanceMethod(ts_cls,
		                          MKD_SEL("_keyDownEventHandler:")),
		  (IMP)ne_stock_ev, NULL },
		{ class_getInstanceMethod(
			  ts_cls, MKD_SEL("_trackMovedDraggedEventHandler:")),
		  (IMP)ne_stock_ev, NULL },
		{ class_getInstanceMethod(ts_cls,
		                          MKD_SEL("_trackDownEventHandler:")),
		  (IMP)ne_stock_ev, NULL },
		{ class_getInstanceMethod(ts_cls,
		                          MKD_SEL("beginTrackingSession:")),
		  (IMP)ne_stock_begin, NULL },
		{ class_getInstanceMethod(m_cls, MKD_SEL("cancelTracking")),
		  (IMP)ne_stock_cancel, NULL },
		{ class_getInstanceMethod(
			  m_cls, MKD_SEL("cancelTrackingWithoutAnimation")),
		  (IMP)ne_stock_cancel, NULL },
	};
	id owner, menu, key, mouse, tev;
	struct MkdNativeEventCounts c0, c1;
	unsigned round, before, bm, bk, si;

	for (si = 0; si < TEST_LEN(slots); si++)
		CHECK(slots[si].m != NULL);
	CHECK(!mkd_native_events_install(NULL) && mkd_native_events_remove());

	/* Foreign-wrapper + reentrant-retire FSM across all 4 methods. */
	ne_check_ev_method_fsm(slots[1].m);
	ne_check_ev_method_fsm(slots[0].m);
	ne_check_ev_method_fsm(slots[2].m);
	ne_check_begin_fsm(slots[3].m);

	/* Dispatch, active toggle, cancel re-entrancy, counts & exact restore.
	 */
	for (si = 0; si < TEST_LEN(slots); si++)
		slots[si].orig =
			method_setImplementation(slots[si].m, slots[si].stock);

	owner = MC("NSObject", "new");
	menu = MC("NSMenu", "new");
	key = make_key_ev(126);
	mouse = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	                 double, long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		MKD_SEL("mouseEventWithType:location:modifierFlags:"
		        "timestamp:windowNumber:context:eventNumber:"
		        "clickCount:pressure:"),
		5UL, CGPointMake(400, 400), 0UL, 0.0, 0L, nil, 17317L, 0L,
		0.0f);
	tev = MSG1(id, MID(CLS("_NSMenuTrackingEvent"), "alloc"),
	           "initWithEvent:", id, mouse);
	CHECK(tev != nil);

	ne_orig_res = NO;
	for (round = 0; round < 2; round++) {
		ne_consume = round != 0;
		before = ne_origs;
		bk = ne_keys;
		bm = ne_mice;
		c0 = mkd_native_events_counts();
		CHECK(mkd_native_events_install(&ne_calls));
		ne_begun_mode = 0;
		ne_begun_owner = nil;
		((void (*)(id, SEL, long))method_getImplementation(
			slots[3].m))(owner, method_getName(slots[3].m), 3L);
		CHECK(ne_begun_owner == owner);
		ne_check_dispatch(owner, slots[0].m, key, before + 1);
		ne_check_dispatch(owner, slots[1].m, tev, before + 2);
		ne_check_dispatch(owner, slots[2].m, tev, before + 3);
		c1 = mkd_native_events_counts();
		CHECK(c1.key == c0.key + 1 && c1.mouse == c0.mouse + 1);
		CHECK(ne_keys == bk + 1 && ne_mice == bm + 2);
		CHECK(ne_origs == (ne_consume ? before : before + 3));

		/* HOOKED_INACTIVE: callbacks suppressed, stock called. */
		mkd_native_events_set_active(0);
		before = ne_origs;
		CHECK(((BOOL (*)(id, SEL, id))method_getImplementation(
			      slots[1].m))(owner, method_getName(slots[1].m),
			                   tev) == NO);
		CHECK(ne_origs == before + 1 && ne_mice == bm + 2);
		mkd_native_events_set_active(1);

		/* Cancel hook: consume, pass-through, re-entrancy & bypass. */
		ne_cancels = ne_stock_cancels = 0;
		ne_cancel_consume = 1;
		ne_cancel_recurse = 0;
		MV(menu, "cancelTracking");
		CHECK(ne_cancels == 1 && ne_stock_cancels == 0);
		ne_cancel_consume = 0;
		ne_cancel_recurse = 1;
		MV(menu, "cancelTrackingWithoutAnimation");
		CHECK(ne_cancels == 2 && ne_stock_cancels == 2);
		ne_cancel_recurse = 0;
		mkd_native_events_cancel(menu);
		CHECK(ne_cancels == 2 && ne_stock_cancels == 3);

		CHECK(mkd_native_events_remove());
		for (si = 0; si < TEST_LEN(slots); si++)
			CHECK(method_getImplementation(slots[si].m) ==
			      slots[si].stock);
	}

	for (si = 0; si < TEST_LEN(slots); si++)
		method_setImplementation(slots[si].m, slots[si].orig);
	CFRelease(tev);
	CFRelease(menu);
	CFRelease(owner);
	ne_consume = 0;
	ne_orig_res = YES;
}

/* --- Absorbed popup-menu bottom presentation (strict C99, offscreen) --- */

extern id NSMenuDidBeginTrackingNotification;
extern id NSMenuDidEndTrackingNotification;

static IMP bp_orig_pop, bp_orig_safe, bp_orig_frame, bp_orig_upd;
static id bp_win, bp_impl, bp_cur_menu;
static CGRect bp_shown;
static void (*bp_while_open)(id);
static unsigned bp_needs_updates;

static id
bp_impl_menu(id self, SEL cmd)
{
	(void)self, (void)cmd;
	return bp_cur_menu;
}

static void
bp_dyn_will_open(id self, SEL cmd, id menu)
{
	char buf[32];
	int i;

	(void)self, (void)cmd;
	for (i = 0; i < 6; i++) {
		snprintf(buf, sizeof(buf), "Dynamic %d", i);
		MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
		     STR(buf), SEL, NULL, id, STR(""));
	}
}

static void
bp_live_needs_update(id self, SEL cmd, id menu)
{
	(void)self, (void)cmd, (void)menu;
	bp_needs_updates++;
}

static CGRect
bp_hook_safe(id self, SEL cmd, id scr)
{
	if (self == bp_win && scr)
		return mkd_frame(scr);
	return ((CGRect (*)(id, SEL, id))bp_orig_safe)(self, cmd, scr);
}

static void
bp_hook_frame(id self, SEL cmd, CGRect r, BOOL disp, BOOL anim)
{
	if (self == bp_win) {
		bp_shown = r;
		return;
	}
	((void (*)(id, SEL, CGRect, BOOL, BOOL))bp_orig_frame)(self, cmd, r,
	                                                       disp, anim);
}

static void
bp_hook_upd(id self, SEL cmd, CGRect r, CGPoint off, BOOL anim, id cb)
{
	if (self == bp_win) {
		bp_shown = r;
		return;
	}
	((void (*)(id, SEL, CGRect, CGPoint, BOOL, id))bp_orig_upd)(
		self, cmd, r, off, anim, cb);
}

static BOOL
bp_hook_pop(id self, SEL cmd, id item, CGPoint loc, id view)
{
	id del, scr;
	CGSize sz, sz2;
	CGFloat pad;
	CGRect safe, cand;

	(void)cmd, (void)item, (void)view;
	bp_cur_menu = self;
	bp_shown = CGRectZero;
	del = MID(self, "delegate");
	if (del && mkd_responds(del, "menuWillOpen:"))
		MV1(del, "menuWillOpen:", id, self);
	sz = MSG(CGSize, self, "size");
	pad = mkd_popup_menu_top_padding(self);
	scr = MC("NSScreen", "mainScreen");
	safe = MSG1(CGRect, bp_win, "_safePositioningRectForScreen:", id, scr);
	cand = CGRectMake(loc.x, loc.y + pad - sz.height, sz.width, sz.height);
	if (safe.size.height > 0 && cand.size.height > safe.size.height)
		cand.size.height = safe.size.height;
	MSG3(void, bp_win, "setFrame:display:animate:", CGRect, cand, BOOL, NO,
	     BOOL, NO);
	if (bp_while_open) {
		bp_while_open(self);
		mkd_popup_menu_prepare(self);
		sz2 = MSG(CGSize, self, "size");
		cand = CGRectMake(bp_shown.origin.x, bp_shown.origin.y,
		                  sz2.width, sz2.height);
		MSG4(void, bp_win,
		     "updateWindowFrameTo:offset:animated:completion:", CGRect,
		     cand, CGPoint, CGPointZero, BOOL, NO, id, nil);
	}
	bp_cur_menu = nil;
	return YES;
}

static id
bp_make_menu(const char *title, int count)
{
	id m = MSG1(id, MID(CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            STR(title));
	char buf[32];
	int i;

	CHECK(m != nil);
	for (i = 0; i < count; i++) {
		snprintf(buf, sizeof(buf), "Item %d", i + 1);
		MSG3(id, m, "addItemWithTitle:action:keyEquivalent:", id,
		     STR(buf), SEL, NULL, id, STR(""));
	}
	return m;
}

static void
bp_add_live_items(id open)
{
	MSG3(id, open, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("Added 1"), SEL, NULL, id, STR(""));
	MSG3(id, open, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("Added 2"), SEL, NULL, id, STR(""));
	MSG3(id, open, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("Added 3"), SEL, NULL, id, STR(""));
}

static void
test_bottom_present_offscreen(void)
{
	Class pm_cls = objc_getClass("NSPopupMenuWindow");
	Class m_cls = objc_getClass("NSMenu");
	Class impl_cls, dyn_cls, live_cls;
	Method m_pop, m_safe, m_frame, m_upd;
	Ivar iv_impl, iv_par;
	CGRect scr, f1, f, ctx_f;
	CGFloat e48, x;
	void *sub;
	id app, m1, malt, alt, mdyn, dyn_del, mtall, mlive, live_del, ctx;
	void *h;
	void (*fn)(void);

	CHECK(pm_cls && m_cls);
	iv_impl = class_getInstanceVariable(pm_cls, "_impl");
	iv_par = class_getInstanceVariable(pm_cls, "_parentItem");
	m_pop = class_getInstanceMethod(
		m_cls, MKD_SEL("popUpMenuPositioningItem:atLocation:inView:"));
	m_safe = class_getInstanceMethod(
		pm_cls, MKD_SEL("_safePositioningRectForScreen:"));
	m_frame = class_getInstanceMethod(
		pm_cls, MKD_SEL("setFrame:display:animate:"));
	m_upd = class_getInstanceMethod(
		pm_cls,
		MKD_SEL("updateWindowFrameTo:offset:animated:completion:"));
	CHECK(iv_impl && iv_par && m_pop && m_safe && m_frame && m_upd);

	{
		static const struct test_meth_spec
			im[1] = { { "menu", (IMP)bp_impl_menu, "@16@0:8" } },
			dm[1] = { { "menuWillOpen:", (IMP)bp_dyn_will_open,
			            "v24@0:8@16" } },
			lm[1] = { { "menuNeedsUpdate:",
			            (IMP)bp_live_needs_update,
			            "v24@0:8@16" } };
		Class ns = objc_getClass("NSObject");

		impl_cls = test_objc_ensure_class(ns, "MKDPlaceMockMenuImpl",
		                                  NULL, 0, im, 1);
		dyn_cls = test_objc_ensure_class(
			ns, "MKDPlaceDynamicMenuDelegate", NULL, 0, dm, 1);
		live_cls = test_objc_ensure_class(
			ns, "MKDPlaceNeedsUpdateDelegate", NULL, 0, lm, 1);
	}

	bp_impl = MID((id)impl_cls, "new");
	bp_win = class_createInstance(pm_cls, 0);
	CHECK(bp_impl && bp_win);
	object_setIvar(bp_win, iv_impl, bp_impl);
	object_setIvar(bp_win, iv_par, nil);

	bp_orig_safe = method_setImplementation(m_safe, (IMP)bp_hook_safe);
	bp_orig_frame = method_setImplementation(m_frame, (IMP)bp_hook_frame);
	bp_orig_upd = method_setImplementation(m_upd, (IMP)bp_hook_upd);
	bp_orig_pop = method_setImplementation(m_pop, (IMP)bp_hook_pop);
	sub = objc_autoreleasePoolPush();

	scr = mkd_frame(MC("NSScreen", "mainScreen"));
	e48 = CGRectGetMinY(scr) + 48.0;
	x = CGRectGetMinX(scr) + 120.0;
	bp_while_open = NULL;

	/* 1. Single-item bottom menu (e60 dropped; proved in 7200-pt grid). */
	m1 = bp_make_menu("One", 1);
	CHECK(mkd_popup_menu_present(m1, x, e48, 0));
	f1 = bp_shown;
	CHECK(!CGRectIsEmpty(f1) && fabs(CGRectGetMinY(f1) - e48) < 0.5);

	/* 2. Alternate items with Option and Option+Command modifiers. */
	malt = bp_make_menu("Alt", 2);
	alt = MSG3(id, malt, "addItemWithTitle:action:keyEquivalent:", id,
	           STR("Alt Item"), SEL, NULL, id, STR(""));
	MV1(alt, "setAlternate:", BOOL, YES);
	MV1(alt, "setKeyEquivalentModifierMask:", unsigned long, 1UL << 19);
	MSG3(id, malt, "addItemWithTitle:action:keyEquivalent:", id,
	     STR("Quit"), SEL, NULL, id, STR("q"));
	alt = MSG3(id, malt, "addItemWithTitle:action:keyEquivalent:", id,
	           STR("Quit and Keep Windows"), SEL, NULL, id, STR("q"));
	MV1(alt, "setAlternate:", BOOL, YES);
	MV1(alt, "setKeyEquivalentModifierMask:", unsigned long,
	    (1UL << 19) | (1UL << 20));
	CHECK(mkd_popup_menu_present(malt, x, e48, 0));
	f = bp_shown;
	CHECK(!CGRectIsEmpty(f) && fabs(CGRectGetMinY(f) - e48) < 0.5);

	/* 3. Dynamic menu resize in menuWillOpen: via DynamicMenuDelegate. */
	mdyn = bp_make_menu("Dyn", 1);
	dyn_del = MID((id)dyn_cls, "new");
	MV1(mdyn, "setDelegate:", id, dyn_del);
	CHECK(mkd_popup_menu_present(mdyn, x, e48, 0));
	f = bp_shown;
	CHECK(!CGRectIsEmpty(f) && fabs(CGRectGetMinY(f) - e48) < 0.5 &&
	      f.size.height > f1.size.height);

	/* 4. Tall 45-item menu scroll clamp within screen above e48. */
	mtall = bp_make_menu("Tall", 45);
	CHECK(mkd_popup_menu_present(mtall, x, e48, 0));
	f = bp_shown;
	CHECK(!CGRectIsEmpty(f) && CGRectGetMinY(f) >= e48 - 0.5 &&
	      CGRectGetMaxY(f) <= CGRectGetMaxY(scr) + 0.5);

	/* 5. Live resize while open + menuNeedsUpdate:. */
	mlive = bp_make_menu("Live", 2);
	live_del = MID((id)live_cls, "new");
	bp_needs_updates = 0;
	MV1(mlive, "setDelegate:", id, live_del);
	bp_while_open = bp_add_live_items;
	CHECK(mkd_popup_menu_present(mlive, x, e48, 0));
	bp_while_open = NULL;
	f = bp_shown;
	CHECK(!CGRectIsEmpty(f) && fabs(CGRectGetMinY(f) - e48) < 0.5 &&
	      f.size.height > 80.0 && bp_needs_updates >= 2);

	/* 6. Help / Shortcut menu (_previousMenu) when Shortcut loads. */
	app = MC("NSApplication", "sharedApplication");
	h = dlopen("/System/Library/PrivateFrameworks/"
	           "Shortcut.framework/Shortcut",
	           RTLD_LAZY);
	fn = h ? (void (*)(void))dlsym(h, "SCTInitShortcut") : NULL;
	if (fn) {
		id hm = bp_make_menu("Help", 2), prev = nil;

		fn();
		MV1(app, "setHelpMenu:", id, hm);
		MSG2(void, mkd_nc(), "postNotificationName:object:", id,
		     NSMenuDidBeginTrackingNotification, id, hm);
		if (mkd_responds(hm, "_previousMenu"))
			prev = MID(hm, "_previousMenu");
		if (prev && prev != hm) {
			mkd_popup_menu_prepare(hm);
			CHECK(mkd_popup_menu_present(prev, x + 80.0, e48, 0));
			f = bp_shown;
			CHECK(!CGRectIsEmpty(f) &&
			      fabs(CGRectGetMinY(f) - e48) < 0.5);
		}
		MSG2(void, mkd_nc(), "postNotificationName:object:", id,
		     NSMenuDidEndTrackingNotification, id, hm);
		MV1(app, "setHelpMenu:", id, nil);
		CFRelease(hm);
	}

	/* 7. Context menu (non-anchored) stays at requested height. */
	ctx = bp_make_menu("Context", 2);
	CHECK(MSG3(BOOL, ctx,
	           "popUpMenuPositioningItem:atLocation:inView:", id, nil,
	           CGPoint, CGPointMake(x + 120.0, CGRectGetMinY(scr) + 500.0),
	           id, nil));
	ctx_f = bp_shown;
	CHECK(!CGRectIsEmpty(ctx_f) &&
	      CGRectGetMinY(ctx_f) > CGRectGetMinY(scr) + 300.0);

	/* Unhook popup anchor before restoring test swizzles. */
	CHECK(mkd_popup_anchor_clear() && mkd_popup_anchor_clear());
	MV1(mlive, "setDelegate:", id, nil);
	MV1(mdyn, "setDelegate:", id, nil);
	objc_autoreleasePoolPop(sub);
	method_setImplementation(m_pop, bp_orig_pop);
	method_setImplementation(m_upd, bp_orig_upd);
	method_setImplementation(m_frame, bp_orig_frame);
	method_setImplementation(m_safe, bp_orig_safe);

	CFRelease(ctx);
	CFRelease(mlive);
	CFRelease(live_del);
	CFRelease(mtall);
	CFRelease(mdyn);
	CFRelease(dyn_del);
	CFRelease(malt);
	CFRelease(m1);
	object_setIvar(bp_win, iv_impl, nil);
	object_dispose(bp_win);
	bp_win = nil;
	CFRelease(bp_impl);
	bp_impl = nil;
	objc_disposeClassPair(live_cls);
	objc_disposeClassPair(dyn_cls);
	objc_disposeClassPair(impl_cls);
}

static void
test_tray_frame_decode(void)
{
	id dict = mkd_dict(), dict2 = mkd_dict();
	struct mkd_popup_layout pl, pl2;
	struct mkd_popup_anchor a1, a2;
	CGRect scr = CGRectMake(0, 0, 1440, 900);
	CGPoint p1, p2;
	struct PopupMargin m = { 4, 4, 4, 4 };

	mkd_put(dict, "frame", STR("{{900, 852}, {30, 48}}"));
	mkd_put(dict, "trayFrame", STR("{{880, 852}, {440, 48}}"));
	mkd_put(dict, "popup", mkd_number(852.0));
	mkd_put(dict, "popupSpacing", mkd_number(8.0));
	mkd_popup_layout_decode(dict, &pl);
	CHECK(pl.has_frame && pl.has_tray_frame);
	CHECK(CGRectEqualToRect(pl.frame, CGRectMake(900, 852, 30, 48)));
	CHECK(CGRectEqualToRect(pl.tray_frame, CGRectMake(880, 852, 440, 48)));
	CHECK(pl.edge == 852.0 && pl.spacing == 8.0);

	/* Distinct tray items sharing one trayFrame open at the exact same
	 * centered KDE System Tray popup coordinate. */
	mkd_put(dict2, "frame", STR("{{1200, 852}, {26, 48}}"));
	mkd_put(dict2, "trayFrame", STR("{{880, 852}, {440, 48}}"));
	mkd_put(dict2, "popup", mkd_number(852.0));
	mkd_put(dict2, "popupSpacing", mkd_number(8.0));
	mkd_popup_layout_decode(dict2, &pl2);
	CHECK(pl2.has_frame && pl2.has_tray_frame &&
	      !CGRectEqualToRect(pl.frame, pl2.frame) &&
	      CGRectEqualToRect(pl.tray_frame, pl2.tray_frame));
	a1 = mkd_popup_slot(pl.tray_frame, scr, pl.edge, pl.spacing);
	a1.align = MKD_POPUP_ALIGN_CENTER;
	a2 = mkd_popup_slot(pl2.tray_frame, scr, pl2.edge, pl2.spacing);
	a2.align = MKD_POPUP_ALIGN_CENTER;
	p1 = mkd_popup_place(&a1, CGSizeMake(320, 400), m);
	p2 = mkd_popup_place(&a2, CGSizeMake(320, 400), m);
	CHECK(CGPointEqualToPoint(p1, p2));
	CHECK(fabs(p1.x - (944.0 - m.left)) < 1e-6);
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	test_app_init(0);
	test_present_anchored();
	test_place_tables();
	test_place_invariants();
	test_panel_slots();
	test_global_slots();
	test_tray_frame_decode();
	test_popup_hold_fsm();
	test_native_events_fsm();
	test_session_lifecycle();
	test_bottom_present_offscreen();
	objc_autoreleasePoolPop(pool);
	puts("PASS: mkd_popup_place invariants, offscreen bottom menus, "
	     "popup-hold FSM, native-events hook FSM and MkdPopupSession");
	return 0;
}
