#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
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
#define LEN(a) (sizeof(a) / sizeof(*(a)))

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

	for (i = 0; i < LEN(cs); i++) {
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
	};
	size_t i, bi, hi, mi;
	CGPoint pt, wp;

	for (i = 0; i < LEN(sc_in); i++)
		CHECK(NEAR(popup_spacing_clamp(sc_in[i]), sc_ex[i]));
	for (i = 0; i < LEN(et); i++)
		CHECK(NEAR(popup_edge_top(et[i][0], (int)et[i][1], et[i][2],
		                          et[i][3], et[i][4]),
		           et[i][5]));
	for (bi = 0; bi < LEN(bands); bi++)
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
	for (i = 0; i < LEN(pl); i++) {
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
log_push(struct session_ctx *c, int kind, int idv)
{
	CHECK(c->nlog < LEN(c->log));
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
	check_log(&c, exp0, LEN(exp0));
	run_mode(&s, &c, &ops, 1, 0);
	check_log(&c, exp1, LEN(exp1));
	CHECK(mkd_popup_session_ready(&s));
	run_mode(&s, &c, &ops, 2, 0), check_log(&c, exp0, LEN(exp0));
	run_mode(&s, &c, &ops, 3, 0), check_log(&c, exp0, LEN(exp0));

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
			for (i = 0; i < LEN(heights); i++) {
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

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	test_app_init(0);
	test_present_anchored();
	test_place_tables();
	test_panel_slots();
	test_global_slots();
	test_session_lifecycle();
	objc_autoreleasePoolPop(pool);
	puts("PASS: mkd_popup_place alignment, margins, clamping, and "
	     "MkdPopupSession lifecycle");
	return 0;
}
