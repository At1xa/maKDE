/* Offscreen formal proof for src/dock/minimize-target.c and
 * src/panel/minimize-targets.c over an isolated CFMessagePort (no AppKit). */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "helpers.h"

static void *mt_dlsym(void *handle, const char *sym);
#define dlsym mt_dlsym
#include "../src/dock/minimize-target.c"
#undef dlsym
#include "../src/panel/minimize-targets.h"

struct mt_ivspec {
	const char *n;
	size_t sz;
	uint8_t al;
	const char *e;
};
struct mt_mspec {
	const char *n;
	IMP imp;
	const char *e;
};
struct mt_xform {
	float tileBuild;
	int64_t direction;
	U8 tinyWindow;
};

/* Mock CGS/CPS symbols resolved by minimize-target.c via mt_dlsym. */
static CGRect mt_cgs_bounds = { { 120.0, 90.0 }, { 1000.0, 700.0 } };
static Psn mt_cgs_owner = { 0u, 777u };
static unsigned mt_cgs_worder_calls;
static U32 mt_cgs_worder_wid;
static int mt_cgs_worder_op;

static U32
mt_mock_conn(void)
{
	return 0x4444u;
}

static int
mt_mock_wbounds(U32 cid UN, U32 wid UN, CGRect *out)
{
	*out = mt_cgs_bounds;
	return 0;
}

static int
mt_mock_wowner(U32 wid UN, Psn *out)
{
	*out = mt_cgs_owner;
	return 0;
}

static int
mt_mock_worder(U32 cid UN, U32 wid, int op, U32 rel UN)
{
	mt_cgs_worder_calls++;
	mt_cgs_worder_wid = wid;
	mt_cgs_worder_op = op;
	return 0;
}

static void *
mt_dlsym(void *handle UN, const char *sym)
{
	if (!strcmp(sym, "CGSMainConnectionID"))
		return (void *)mt_mock_conn;
	if (!strcmp(sym, "CGSGetScreenRectForWindow"))
		return (void *)mt_mock_wbounds;
	if (!strcmp(sym, "CPSGetWindowOwner"))
		return (void *)mt_mock_wowner;
	if (!strcmp(sym, "CGSOrderWindow"))
		return (void *)mt_mock_worder;
	return NULL;
}

/* Mock HIServices PID <-> PSN table exported for build/minimize-targets.o. */
struct mt_psn_ent {
	int pid;
	U32 hi, lo;
};
static struct mt_psn_ent mt_psn_tbl[8];
static size_t mt_psn_cnt;

int
GetProcessForPID(int pid, void *out)
{
	size_t i;

	for (i = 0; i < mt_psn_cnt; i++) {
		if (mt_psn_tbl[i].pid == pid) {
			U32 p[2] = { mt_psn_tbl[i].hi, mt_psn_tbl[i].lo };

			memcpy(out, p, sizeof(p));
			return 0;
		}
	}
	return -1;
}

int
GetProcessPID(const void *in, pid_t *out)
{
	U32 p[2];
	size_t i;

	memcpy(p, in, sizeof(p));
	for (i = 0; i < mt_psn_cnt; i++) {
		if (mt_psn_tbl[i].hi == p[0] && mt_psn_tbl[i].lo == p[1]) {
			*out = (pid_t)mt_psn_tbl[i].pid;
			return 0;
		}
	}
	return -1;
}

/* Isolated CFMessagePort server for minimize-target.c queries. */
enum {
	MT_SRV_NORMAL = 0,
	MT_SRV_MISS = 1,
	MT_SRV_BAD_PSN = 2,
	MT_SRV_BAD_LEN = 3,
	MT_SRV_OVERSIZE = 4,
	MT_SRV_BAD_RECT = 5
};

static pthread_mutex_t mt_srv_lk = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mt_srv_cv = PTHREAD_COND_INITIALIZER;
static CFRunLoopRef mt_srv_rl;
static CFMessagePortRef mt_srv_lp;
static CFRunLoopSourceRef mt_srv_src;
static CFStringRef mt_srv_name;
static int mt_srv_ready, mt_srv_mode;
static unsigned mt_srv_calls;
static struct MkdMinimizeTarget mt_srv_reply;

static CFDataRef
mt_srv_cb(CFMessagePortRef p UN, SInt32 mid, CFDataRef data UN, void *info UN)
{
	struct MkdMinimizeTarget tgt;
	int mode;

	if (mid != 8)
		return NULL;
	pthread_mutex_lock(&mt_srv_lk);
	mt_srv_calls++;
	mode = mt_srv_mode;
	tgt = mt_srv_reply;
	pthread_mutex_unlock(&mt_srv_lk);
	if (mode == MT_SRV_MISS)
		return NULL;
	if (mode == MT_SRV_BAD_LEN)
		return CFDataCreate(NULL, (const UInt8 *)&tgt,
		                    (CFIndex)(sizeof(tgt) - 1));
	if (mode == MT_SRV_OVERSIZE) {
		size_t sz = 1025 * sizeof(tgt);
		UInt8 *buf = calloc(1, sz);
		CFDataRef out = CFDataCreate(NULL, buf, (CFIndex)sz);

		free(buf);
		return out;
	}
	if (mode == MT_SRV_BAD_PSN)
		tgt.psn[1] ^= 0xdeadbeefu;
	if (mode == MT_SRV_BAD_RECT)
		tgt.icon = CGRectMake(NAN, 0.0, 32.0, 32.0);
	return CFDataCreate(NULL, (const UInt8 *)&tgt, (CFIndex)sizeof(tgt));
}

static void
mt_srv_rebind_on_rl(void)
{
	CFMessagePortContext ctx = { 0 };

	if (mt_srv_src) {
		CFRunLoopRemoveSource(mt_srv_rl, mt_srv_src,
		                      kCFRunLoopDefaultMode);
		CFRelease(mt_srv_src);
		mt_srv_src = NULL;
	}
	if (mt_srv_lp) {
		CFMessagePortInvalidate(mt_srv_lp);
		CFRelease(mt_srv_lp);
		mt_srv_lp = NULL;
	}
	mt_srv_lp = CFMessagePortCreateLocal(NULL, mt_srv_name, mt_srv_cb,
	                                     &ctx, NULL);
	CHECK(mt_srv_lp);
	mt_srv_src = CFMessagePortCreateRunLoopSource(NULL, mt_srv_lp, 0);
	CHECK(mt_srv_src);
	CFRunLoopAddSource(mt_srv_rl, mt_srv_src, kCFRunLoopDefaultMode);
}

static void *
mt_srv_thread(void *arg UN)
{
	pthread_mutex_lock(&mt_srv_lk);
	mt_srv_rl = CFRunLoopGetCurrent();
	CFRetain(mt_srv_rl);
	mt_srv_rebind_on_rl();
	mt_srv_ready = 1;
	pthread_cond_signal(&mt_srv_cv);
	pthread_mutex_unlock(&mt_srv_lk);
	CFRunLoopRun();
	pthread_mutex_lock(&mt_srv_lk);
	if (mt_srv_src) {
		CFRunLoopRemoveSource(mt_srv_rl, mt_srv_src,
		                      kCFRunLoopDefaultMode);
		CFRelease(mt_srv_src);
		mt_srv_src = NULL;
	}
	if (mt_srv_lp) {
		CFMessagePortInvalidate(mt_srv_lp);
		CFRelease(mt_srv_lp);
		mt_srv_lp = NULL;
	}
	pthread_mutex_unlock(&mt_srv_lk);
	return NULL;
}

static void
mt_srv_recreate_sync(void)
{
	static int rebind_done;
	CFRunLoopPerformBlock(mt_srv_rl, kCFRunLoopDefaultMode, ^{
	  pthread_mutex_lock(&mt_srv_lk);
	  mt_srv_rebind_on_rl();
	  rebind_done = 1;
	  pthread_cond_signal(&mt_srv_cv);
	  pthread_mutex_unlock(&mt_srv_lk);
	});
	pthread_mutex_lock(&mt_srv_lk);
	rebind_done = 0;
	CFRunLoopWakeUp(mt_srv_rl);
	while (!rebind_done)
		pthread_cond_wait(&mt_srv_cv, &mt_srv_lk);
	pthread_mutex_unlock(&mt_srv_lk);
}

/* Mock Dock classes for minimize-target.c */
static unsigned mt_wa_f_calls, mt_wa_ff_calls, mt_wa_g_calls, mt_wa_s_calls;
static unsigned mt_wa_ord_calls, mt_upd_calls, mt_end_calls, mt_bar_need;
static int mt_wa_ord_last;
static CGRect mt_wa_f_dst, mt_wa_ff_fr, mt_wa_g_dst, mt_wa_s_dst;
static U8 mt_wa_g_dir, mt_wa_g_flag, mt_wa_s_flag;
static U8 mt_tile_anim, mt_tile_mm, mt_tile_beg_anim;
static int64_t mt_tile_last_dir;
static U32 mt_tile_wid = 0x7ffffffeu;
static Psn mt_tile_psn = { 0u, 777u };
static CGRect mt_wa_frame = { { 120.0, 90.0 }, { 1000.0, 700.0 } };

static size_t
mt_iv_off(id o, const char *n)
{
	return (size_t)ivar_getOffset(
		class_getInstanceVariable(object_getClass(o), n));
}

static void
mt_tile_sgf(id s UN, SEL c UN, FRect r UN)
{
}

static U32
mt_tile_get_wid(id s, SEL c UN)
{
	id v = mkd_assoc(s, (const void *)0x101);

	return v ? (U32)MSG(unsigned int, v, "unsignedIntValue") : mt_tile_wid;
}

static Psn
mt_tile_get_owner(id s, SEL c UN)
{
	id v = mkd_assoc(s, (const void *)0x102);
	Psn p = mt_tile_psn;

	if (v)
		p.low = (U32)MSG(unsigned int, v, "unsignedIntValue");
	return p;
}

static U8
mt_tile_get_anim(id s UN, SEL c UN)
{
	return mt_tile_anim;
}

static void
mt_tile_set_anim(id s UN, SEL c UN, U8 v)
{
	mt_tile_anim = v;
}

static U8
mt_tile_get_mm(id s UN, SEL c UN)
{
	return mt_tile_mm;
}

static void
mt_tile_beg(id s UN, SEL c UN, double d UN, U8 min UN, U8 anim)
{
	mt_tile_beg_anim = anim;
}

static void
mt_tile_utrng(id s UN, SEL c UN)
{
}

static void
mt_tile_utrans(id s, SEL c UN)
{
	id rect;
	FRect now;
	struct mt_xform xf;

	mt_upd_calls++;
	if (!mt_tile_anim || !mt_tile_mm)
		return;
	memcpy(&xf, (const char *)s + mt_iv_off(s, "_transformer"),
	       sizeof(xf));
	mt_tile_last_dir = xf.direction;
	rect = object_getIvar(
		s, class_getInstanceVariable(object_getClass(s), "_rect"));
	CHECK(rect);
	memcpy(&now, (const char *)rect + mt_iv_off(rect, "_now"),
	       sizeof(now));
	memcpy((char *)s + mt_iv_off(s, "_imageRect"), &now, sizeof(now));
}

static void
mt_tile_end(id s UN, SEL c UN)
{
	mt_end_calls++;
}

static U32
mt_wa_wid(id s UN, SEL c UN)
{
	return mt_tile_wid;
}

static CGRect
mt_wa_get_frame(id s UN, SEL c UN)
{
	return mt_wa_frame;
}

static void
mt_wa_sf(id s UN, SEL c UN, CGRect r)
{
	mt_wa_f_calls++;
	mt_wa_f_dst = r;
}

static void
mt_wa_sff(id s UN, SEL c UN, CGRect to UN, CGRect fr)
{
	mt_wa_ff_calls++;
	mt_wa_ff_fr = fr;
}

static void
mt_wa_genie(id s UN, SEL c UN, CGRect r, U8 dir, U8 g)
{
	mt_wa_g_calls++;
	mt_wa_g_dst = r;
	mt_wa_g_dir = dir;
	mt_wa_g_flag = g;
}

static void
mt_wa_suck(id s UN, SEL c UN, CGRect r, U8 sk)
{
	mt_wa_s_calls++;
	mt_wa_s_dst = r;
	mt_wa_s_flag = sk;
}

static void
mt_wa_order(id s UN, SEL c UN, int ord, U32 oth UN)
{
	mt_wa_ord_calls++;
	mt_wa_ord_last = ord;
}

static id
mt_ml_add(id s UN, SEL c UN, U32 w UN, Psn p UN)
{
	return MID((id)GC("WAWindow"), "new");
}

static void
mt_ml_rm(id s UN, SEL c UN, U32 w UN, Psn p UN)
{
}

static id
mt_bar_empty(id s UN, SEL c UN)
{
	return MID(CLS("NSArray"), "array");
}

static void
mt_bar_setneed(id s UN, SEL c UN, U8 v)
{
	mt_bar_need = v;
}

/* Mock Panel / NSScreen classes for src/panel/minimize-targets.c */
static id mt_screens_arr;
static char mt_k_scr, mt_k_view, mt_k_mgr, mt_k_items, mt_k_btns;

static id
mt_scr_screens(id s UN, SEL c UN)
{
	return mt_screens_arr;
}

static CGRect
mt_scr_frame(id s, SEL c UN)
{
	CGRect r;

	memcpy(&r, (const char *)s + mt_iv_off(s, "_frame"), sizeof(r));
	return r;
}

static BOOL
mt_pwin_active(id s, SEL c UN)
{
	U8 v = 0;

	memcpy(&v, (const char *)s + mt_iv_off(s, "_active"), 1);
	return v != 0;
}

static BOOL
mt_pwin_vis(id s, SEL c UN)
{
	U8 v = 0;

	memcpy(&v, (const char *)s + mt_iv_off(s, "_vis"), 1);
	return v != 0;
}

static id
mt_pwin_scr(id s, SEL c UN)
{
	return mkd_assoc(s, &mt_k_scr);
}

static CGRect
mt_pwin_conv(id s, SEL c UN, CGRect r)
{
	CGRect wf = mt_scr_frame(s, c);

	return CGRectOffset(r, wf.origin.x, wf.origin.y);
}

static id
mt_host_view(id s UN, SEL c UN, id w)
{
	return mkd_assoc(w, &mt_k_view);
}

static id
mt_view_mgr(id s, SEL c UN)
{
	return mkd_assoc(s, &mt_k_mgr);
}

static BOOL
mt_mgr_needs_layout(id s, SEL c UN)
{
	U8 v = 0;

	memcpy(&v, (const char *)s + mt_iv_off(s, "_needs"), 1);
	return v != 0;
}

static void
mt_mgr_layout(id s, SEL c UN)
{
	U8 z = 0, one = 1;

	memcpy((char *)s + mt_iv_off(s, "_needs"), &z, 1);
	memcpy((char *)s + mt_iv_off(s, "_laid"), &one, 1);
}

static id
mt_mgr_items(id s, SEL c UN)
{
	return mkd_assoc(s, &mt_k_items);
}

static id
mt_mgr_btns(id s, SEL c UN)
{
	return mkd_assoc(s, &mt_k_btns);
}

static CGRect
mt_btn_iconrect(id s, SEL c UN)
{
	return mt_scr_frame(s, c);
}

static CGRect
mt_btn_conv(id s UN, SEL c UN, CGRect r, id v UN)
{
	return r;
}

static Class
mt_ensure_class(Class sup, const char *name, const struct mt_ivspec *ivs,
                size_t ni, const struct mt_mspec *ms, size_t nm)
{
	Class cls = objc_getClass(name);
	size_t i;

	if (!cls) {
		cls = objc_allocateClassPair(sup, name, 0);
		CHECK(cls);
		for (i = 0; i < ni; i++)
			CHECK(class_addIvar(cls, ivs[i].n, ivs[i].sz,
			                    ivs[i].al, ivs[i].e));
		for (i = 0; i < nm; i++)
			CHECK(class_addMethod(cls, sel_registerName(ms[i].n),
			                      ms[i].imp, ms[i].e));
		objc_registerClassPair(cls);
	} else {
		for (i = 0; i < nm; i++)
			class_replaceMethod(cls, sel_registerName(ms[i].n),
			                    ms[i].imp, ms[i].e);
	}
	return cls;
}

static id
make_screen(Class sc, CGRect f)
{
	id o = MID((id)sc, "new");

	memcpy((char *)o + mt_iv_off(o, "_frame"), &f, sizeof(f));
	return o;
}

static id
make_panel_win(Class wc, Class vc, Class mc, Class bc, id scr, CGRect wf,
               U8 active, U8 vis, U8 needs_layout, id items,
               const CGRect *btn_rects, size_t nbtns)
{
	id w = MID((id)wc, "new"), v = MID((id)vc, "new"),
	   m = MID((id)mc, "new"), btns = MID(CLS("NSMutableArray"), "new");
	size_t i;

	for (i = 0; i < nbtns; i++) {
		id b = MID((id)bc, "new");

		memcpy((char *)b + mt_iv_off(b, "_frame"), &btn_rects[i],
		       sizeof(CGRect));
		MV1(btns, "addObject:", id, b);
		MR(b);
	}
	mkd_setassoc(m, &mt_k_items, items);
	mkd_setassoc(m, &mt_k_btns, btns);
	memcpy((char *)m + mt_iv_off(m, "_needs"), &needs_layout, 1);
	mkd_setassoc(v, &mt_k_mgr, m);
	memcpy((char *)w + mt_iv_off(w, "_frame"), &wf, sizeof(wf));
	memcpy((char *)w + mt_iv_off(w, "_active"), &active, 1);
	memcpy((char *)w + mt_iv_off(w, "_vis"), &vis, 1);
	mkd_setassoc(w, &mt_k_scr, scr);
	mkd_setassoc(w, &mt_k_view, v);
	MR(btns);
	MR(m);
	MR(v);
	return w;
}

static id
make_task_item(const char *role, int pid)
{
	id d = MID(CLS("NSMutableDictionary"), "dictionary");
	id pids = MID(CLS("NSMutableArray"), "array");

	if (role)
		MV2(d, "setObject:forKey:", id, STR(role), id, STR("role"));
	if (pid > 0)
		MV1(pids, "addObject:", id, mkd_integer(pid));
	MV2(d, "setObject:forKey:", id, pids, id, STR("pids"));
	return d;
}

static void
test_tgt_dir_and_panel_targets(void)
{
	static const struct mt_ivspec f_iv[1] = { { "_frame", sizeof(CGRect),
	                                            3, ERECT } };
	static const struct mt_ivspec pw_iv[5] = {
		{ "_frame", sizeof(CGRect), 3, ERECT },
		{ "_active", 1, 0, "C" },
		{ "_vis", 1, 0, "C" },
		{ "_screen", sizeof(id), 3, "@" },
		{ "_view", sizeof(id), 3, "@" }
	};
	static const struct mt_ivspec pv_iv[1] = { { "_mgr", sizeof(id), 3,
	                                             "@" } };
	static const struct mt_ivspec pm_iv[4] = {
		{ "_items", sizeof(id), 3, "@" },
		{ "_btns", sizeof(id), 3, "@" },
		{ "_needs", 1, 0, "C" },
		{ "_laid", 1, 0, "C" }
	};
	static const struct mt_mspec sc_m[1] = { { "frame", (IMP)mt_scr_frame,
	                                           ERECT "16@0:8" } };
	static const struct mt_mspec pw_m[5] = {
		{ "frame", (IMP)mt_scr_frame, ERECT "16@0:8" },
		{ "isOnActiveSpace", (IMP)mt_pwin_active, "B16@0:8" },
		{ "isVisible", (IMP)mt_pwin_vis, "B16@0:8" },
		{ "screen", (IMP)mt_pwin_scr, EO },
		{ "convertRectToScreen:", (IMP)mt_pwin_conv,
		  ERECT "48@0:8" ERECT "16" }
	};
	static const struct mt_mspec ph_m[1] = {
		{ "viewIn:", (IMP)mt_host_view, "@24@0:8@16" }
	};
	static const struct mt_mspec pv_m[1] = { { "iconTaskManager",
	                                           (IMP)mt_view_mgr, EO } };
	static const struct mt_mspec pm_m[4] = {
		{ "needsLayout", (IMP)mt_mgr_needs_layout, "B16@0:8" },
		{ "layoutSubtreeIfNeeded", (IMP)mt_mgr_layout, EV },
		{ "items", (IMP)mt_mgr_items, EO },
		{ "taskButtons", (IMP)mt_mgr_btns, EO }
	};
	static const struct mt_mspec pb_m[2] = {
		{ "iconRect", (IMP)mt_btn_iconrect, ERECT "16@0:8" },
		{ "convertRect:toView:", (IMP)mt_btn_conv,
		  ERECT "56@0:8" ERECT "16@48" }
	};
	static const CGRect scrs[3] = {
		{ { 0.0, 0.0 }, { 1512.0, 982.0 } },
		{ { -1920.0, -100.0 }, { 1920.0, 1080.0 } },
		{ { 1512.0, 0.0 }, { 2560.0, 1440.0 } }
	};
	Class ns = GC("NSObject"), sc, wc, hc, vc, mc, bc;
	id s0, s1, s2, host, wins, items0, items1, w0, w1, mgr0;
	CGRect br0[2], br1[2], bases[2];
	struct MkdMinimizeQuery q;
	struct MkdMinimizeTarget got;
	CFDataRef req, rep;
	U8 laid = 0;
	size_t si;

	/* (1a) Exhaustive 4-edge + negative-origin tgt_dir proof. */
	for (si = 0; si < 3; si++) {
		CGRect s = scrs[si];
		double x = s.origin.x, y = s.origin.y;
		double w = s.size.width, h = s.size.height;

		CHECK(tgt_dir(CGRectMake(x + w * 0.5, y + 8, 32, 32), s) == 1);
		CHECK(tgt_dir(CGRectMake(x + w * 0.5, y + h - 40, 32, 32),
		              s) == 2);
		CHECK(tgt_dir(CGRectMake(x + w - 40, y + h * 0.5, 32, 32),
		              s) == 3);
		CHECK(tgt_dir(CGRectMake(x + 8, y + h * 0.5, 32, 32), s) == 4);
		/* Corner tie-break: vm <= 128 prefers top/bottom over L/R. */
		CHECK(tgt_dir(CGRectMake(x + 8, y + 60, 32, 32), s) == 1);
		CHECK(tgt_dir(CGRectMake(x + 8, y + h - 92, 32, 32), s) == 2);
		/* Landscape exact center: hm > vm -> bottom (cy == MidY). */
		CHECK(tgt_dir(CGRectMake(x + w * 0.5 - 16, y + h * 0.5 - 16,
		                         32, 32),
		              s) == 2);
	}
	/* Portrait negative-origin exact center: vm > 128, hm < vm, ld == rd
	 * -> left (4). */
	CHECK(tgt_dir(CGRectMake(-466.0, -736.0, 32.0, 32.0),
	              CGRectMake(-900.0, -1440.0, 900.0, 1440.0)) == 4);

	/* (1b) Multi-display + negative-origin + hidden base_frame offset +
	 * clamping + invalid-rect rejection via src/panel/minimize-targets.c.
	 */
	sc = mt_ensure_class(ns, "NSScreen", f_iv, 1, sc_m, 1);
	class_replaceMethod(object_getClass((id)sc), SR("screens"),
	                    (IMP)mt_scr_screens, EO);
	CHECK(class_getClassMethod(sc, SR("screens")) != NULL);
	wc = mt_ensure_class(ns, "MKDMinPanelWin", pw_iv, 5, pw_m, 5);
	hc = mt_ensure_class(ns, "MKDMinPanelHost", NULL, 0, ph_m, 1);
	vc = mt_ensure_class(ns, "MKDMinPanelView", pv_iv, 1, pv_m, 1);
	mc = mt_ensure_class(ns, "MKDMinTaskMgr", pm_iv, 4, pm_m, 4);
	bc = mt_ensure_class(ns, "MKDMinTaskBtn", f_iv, 1, pb_m, 2);

	s0 = make_screen(sc, scrs[0]);
	s1 = make_screen(sc, scrs[1]);
	s2 = make_screen(sc, scrs[2]);
	mt_screens_arr = MID(CLS("NSMutableArray"), "new");
	MV1(mt_screens_arr, "addObject:", id, s0);
	MV1(mt_screens_arr, "addObject:", id, s1);
	MV1(mt_screens_arr, "addObject:", id, s2);

	mt_psn_cnt = 2;
	mt_psn_tbl[0] = (struct mt_psn_ent){ 1001, 0u, 501u };
	mt_psn_tbl[1] = (struct mt_psn_ent){ 1002, 0u, 502u };

	items0 = MID(CLS("NSMutableArray"), "new");
	MV1(items0, "addObject:", id, make_task_item("spacer", 0));
	MV1(items0, "addObject:", id, make_task_item("app", 1001));
	MV1(items0, "addObject:", id, make_task_item("app", 1002));
	br0[0] = CGRectMake(200.0, 4.0, 40.0, 40.0);
	/* Out-of-bounds right/top button to prove clamping to screen. */
	br0[1] = CGRectMake(1600.0, -30.0, 40.0, 40.0);

	items1 = MID(CLS("NSMutableArray"), "new");
	MV1(items1, "addObject:", id, make_task_item("app", 1001));
	/* Invalid zero-width icon on pid 1002 -> must be rejected. */
	MV1(items1, "addObject:", id, make_task_item("app", 1002));
	br1[0] = CGRectMake(300.0, 6.0, 44.0, 44.0);
	br1[1] = CGRectMake(400.0, 6.0, 0.0, 44.0);

	/* w0: visible on primary display (y=0..48 AppKit -> bottom edge). */
	w0 = make_panel_win(wc, vc, mc, bc, s0, CGRectMake(0, 0, 1512, 48), 1,
	                    1, 1, items0, br0, 2);
	/* w1: hidden/fullscreen on negative-origin display: wf shifted
	 * offscreen by +200x, -60y relative to base_frames[1]. */
	bases[0] = CGRectMake(0, 0, 1512, 48);
	bases[1] = CGRectMake(-1920, -100, 1920, 56);
	w1 = make_panel_win(wc, vc, mc, bc, s1,
	                    CGRectMake(-1720, -160, 1920, 56), 1, 0, 0, items1,
	                    br1, 2);

	host = MID((id)hc, "new");
	wins = MID(CLS("NSMutableArray"), "new");
	MV1(wins, "addObject:", id, w0);
	MV1(wins, "addObject:", id, w1);

	/* Query pid 1001 with window on negative-origin display -> picks w1
	 * with base_frame - win_frame offset applied! */
	q = (struct MkdMinimizeQuery){ { 0u, 501u },
	                               CGRectMake(-1200, 100, 800, 600) };
	req = CFDataCreate(NULL, (const UInt8 *)&q, (CFIndex)sizeof(q));
	rep = mkd_minimize_targets_query(host, wins, bases, 2, nil, req);
	CHECK(rep && CFDataGetLength(rep) == (CFIndex)sizeof(got));
	memcpy(&got, CFDataGetBytePtr(rep), sizeof(got));
	/* w1 AppKit icon: x = -1720 + 300 + (-1920 - (-1720)) = -1620;
	 * maxY_appkit = -160 + 6 + 44 = -110; off.y = -100 - (-160) = +60;
	 * cg_y = top(982) - (-110) - 60 = 1032.
	 * screen_cg: x=-1920, y = 982 - (-100+1080) = 2, w=1920, h=1080. */
	CHECK(got.psn[0] == 0u && got.psn[1] == 501u);
	CHECK(CGRectEqualToRect(got.screen, CGRectMake(-1920, 2, 1920, 1080)));
	CHECK(CGRectEqualToRect(got.icon, CGRectMake(-1620, 1032, 44, 44)));
	CFRelease(rep);
	CFRelease(req);

	/* Verify needsLayout triggered layoutSubtreeIfNeeded on w0's mgr. */
	mgr0 = mt_view_mgr(mt_host_view(host, 0, w0), 0);
	memcpy(&laid, (const char *)mgr0 + mt_iv_off(mgr0, "_laid"), 1);
	CHECK(laid == 1);

	/* Query pid 1002: w1's zero-width icon rejected; w0's out-of-bounds
	 * icon is clamped inside s0 [0..1512-40] x [0..982-40]. */
	q = (struct MkdMinimizeQuery){ { 0u, 502u },
	                               CGRectMake(-1200, 100, 800, 600) };
	req = CFDataCreate(NULL, (const UInt8 *)&q, (CFIndex)sizeof(q));
	rep = mkd_minimize_targets_query(host, wins, bases, 2, nil, req);
	CHECK(rep && CFDataGetLength(rep) == (CFIndex)sizeof(got));
	memcpy(&got, CFDataGetBytePtr(rep), sizeof(got));
	CHECK(CGRectEqualToRect(got.icon, CGRectMake(1472, 942, 40, 40)));
	CFRelease(rep);
	CFRelease(req);

	/* Malformed request length -> empty reply. */
	req = CFDataCreate(NULL, (const UInt8 *)"bad", 3);
	rep = mkd_minimize_targets_query(host, wins, bases, 2, nil, req);
	CHECK(rep && CFDataGetLength(rep) == 0);
	CFRelease(rep);
	CFRelease(req);

	/* Empty request returns all valid targets (3 valid: w0[0], w0[1],
	 * w1[0]; w1[1] rejected). */
	rep = mkd_minimize_targets_query(host, wins, bases, 2, nil, NULL);
	CHECK(rep && CFDataGetLength(rep) == (CFIndex)(3 * sizeof(got)));
	CFRelease(rep);

	MR(wins);
	MR(host);
	MR(w0);
	MR(w1);
	MR(items0);
	MR(items1);
	MR(s0);
	MR(s1);
	MR(s2);
	MR(mt_screens_arr);
	mt_screens_arr = nil;
}

static unsigned long
mt_stat_ul(const char *s, const char *key)
{
	const char *p = strstr(s, key);

	CHECK(p != NULL);
	return strtoul(p + strlen(key), NULL, 10);
}

static void
mt_check_mta_case(id ml, Class wac, unsigned op, unsigned hit, unsigned anim,
                  U32 cwid, Psn cpsn, CGRect ic, int64_t dir)
{
	CGRect custom_fr = CGRectMake(25.0, 35.0, 40.0, 50.0);
	unsigned bf = mt_wa_f_calls, bff = mt_wa_ff_calls;
	unsigned bg = mt_wa_g_calls, bs = mt_wa_s_calls;
	unsigned bo = mt_wa_ord_calls;
	const char *st0 = mkd_minimize_status(), *st1;
	unsigned long mta0 = mt_stat_ul(st0, " mta=");
	unsigned long miss0 = mt_stat_ul(st0, " missing=");
	unsigned long mta1, miss1;
	id w;

	if (op == 0) {
		w = MSG2(id, ml, "addWithWid:for:", U32, cwid, Psn, cpsn);
		MV1(w, "setSystemFrame:", CGRect,
		    anim ? CGRectNull : mt_wa_frame);
		st1 = mkd_minimize_status();
		mta1 = mt_stat_ul(st1, " mta=");
		miss1 = mt_stat_ul(st1, " missing=");
		if (!anim) {
			CHECK(mt_wa_f_calls == bf + 1 &&
			      CGRectEqualToRect(mt_wa_f_dst, mt_wa_frame) &&
			      mt_wa_ord_calls == bo && mta1 == mta0 &&
			      miss1 == miss0);
		} else if (hit) {
			CHECK(mt_wa_f_calls == bf + 1 &&
			      CGRectEqualToRect(mt_wa_f_dst, ic) &&
			      mt_wa_ord_calls == bo && mta1 == mta0 + 1 &&
			      miss1 == miss0);
		} else {
			CHECK(mt_wa_f_calls == bf &&
			      mt_wa_ord_calls == bo + 1 &&
			      mt_wa_ord_last == 0 && mta1 == mta0 &&
			      miss1 == miss0 + 1);
		}
	} else if (op == 1) {
		if (anim) {
			w = MSG2(id, ml, "addWithWid:for:", U32, cwid, Psn,
			         cpsn);
		} else {
			w = MID((id)wac, "new");
			MV2(ml, "removeWithWid:for:", U32, cwid, Psn, cpsn);
		}
		MSG3(void, w, "genieTo:direction:genie:", CGRect, CGRectNull,
		     U8, 0, U8, (U8)anim);
		st1 = mkd_minimize_status();
		mta1 = mt_stat_ul(st1, " mta=");
		miss1 = mt_stat_ul(st1, " missing=");
		if (hit) {
			CHECK(mt_wa_g_calls == bg + 1 &&
			      CGRectEqualToRect(mt_wa_g_dst, ic) &&
			      mt_wa_g_dir == (U8)dir &&
			      mt_wa_g_flag == (U8)anim &&
			      mt_wa_ord_calls == bo && mta1 == mta0 + 1 &&
			      miss1 == miss0);
		} else {
			CHECK(mt_wa_g_calls == bg &&
			      mt_wa_ord_calls == bo + anim &&
			      (!anim || mt_wa_ord_last == 0) && mta1 == mta0 &&
			      miss1 == miss0 + 1);
		}
	} else if (op == 2) {
		if (anim) {
			w = MSG2(id, ml, "addWithWid:for:", U32, cwid, Psn,
			         cpsn);
		} else {
			w = MID((id)wac, "new");
			MV2(ml, "removeWithWid:for:", U32, cwid, Psn, cpsn);
		}
		MV2(w, "suckTo:suck:", CGRect, CGRectNull, U8, (U8)anim);
		st1 = mkd_minimize_status();
		mta1 = mt_stat_ul(st1, " mta=");
		miss1 = mt_stat_ul(st1, " missing=");
		if (hit) {
			CHECK(mt_wa_s_calls == bs + 1 &&
			      CGRectEqualToRect(mt_wa_s_dst, ic) &&
			      mt_wa_s_flag == (U8)anim &&
			      mt_wa_ord_calls == bo && mta1 == mta0 + 1 &&
			      miss1 == miss0);
		} else {
			CHECK(mt_wa_s_calls == bs &&
			      mt_wa_ord_calls == bo + anim &&
			      (!anim || mt_wa_ord_last == 0) && mta1 == mta0 &&
			      miss1 == miss0 + 1);
		}
	} else {
		w = MID((id)wac, "new");
		if (anim) {
			MV2(ml, "removeWithWid:for:", U32, cwid, Psn, cpsn);
			MV2(w, "setSystemFrame:from:", CGRect, mt_wa_frame,
			    CGRect, CGRectZero);
		} else {
			MV2(w, "setSystemFrame:from:", CGRect, mt_wa_frame,
			    CGRect, custom_fr);
		}
		st1 = mkd_minimize_status();
		mta1 = mt_stat_ul(st1, " mta=");
		miss1 = mt_stat_ul(st1, " missing=");
		if (!anim) {
			CHECK(mt_wa_ff_calls == bff + 1 &&
			      CGRectEqualToRect(mt_wa_ff_fr, custom_fr) &&
			      mta1 == mta0 && miss1 == miss0);
		} else if (hit) {
			CHECK(mt_wa_ff_calls == bff + 1 &&
			      CGRectEqualToRect(mt_wa_ff_fr, ic) &&
			      mta1 == mta0 + 1 && miss1 == miss0);
		} else {
			CHECK(mt_wa_ff_calls == bff + 1 &&
			      CGRectEqualToRect(mt_wa_ff_fr, mt_wa_frame) &&
			      mta1 == mta0 && miss1 == miss0 + 1);
		}
	}
	MR(w);
}

static void
mt_check_tile_case(id tile, id nat_rect, unsigned op, unsigned hit,
                   unsigned anim, CGRect ic, int64_t dir)
{
	U8 is_min = (U8)(op != 3);
	int routed = (int)(anim && hit);
	struct mt_xform xf = { 0.25f, 99, 1 };
	FRect im = { 0 };
	unsigned bu = mt_upd_calls, bw = mt_cgs_worder_calls;
	const char *st0 = mkd_minimize_status(), *st1;
	unsigned long tile0 = mt_stat_ul(st0, " tile=");
	unsigned long miss0 = mt_stat_ul(st0, " missing=");
	unsigned long frm0 = mt_stat_ul(st0, " frames=");
	unsigned long tile1, miss1, frm1;

	memcpy((char *)tile + mt_iv_off(tile, "_transformer"), &xf,
	       sizeof(xf));
	mt_tile_last_dir = -1;
	mt_tile_anim = (U8)anim;
	mt_tile_mm = 1;
	MSG3(void, tile, "beginMinMax:minimizing:animate:", double,
	     anim ? 0.25 : 0.0, U8, is_min, U8, (U8)anim);
	/* (4) anim=0 or miss on minimize forces setAnimateWindow:0 +
	 * immediate worder(..., 0, 0) hide. */
	if (!routed && is_min) {
		CHECK(mt_tile_anim == 0);
		CHECK(mt_cgs_worder_calls == bw + 1 && mt_cgs_worder_op == 0 &&
		      mt_cgs_worder_wid == mt_tile_wid);
	} else {
		CHECK(mt_cgs_worder_calls == bw);
	}
	MV1(tile, "setAnimateWindow:", U8, 1);
	CHECK(mt_tile_beg_anim == (U8)routed);
	CHECK(mt_tile_anim == (U8)(routed || !is_min));
	CHECK(mkd_minimize_pending() == 1);
	CHECK(mkd_minimize_service() == 1);
	/* (4) anim=0 or miss on maximize (ko set) invokes worder(..., 1, 0)
	 * once on first updateTransition and clears ko. */
	if (!routed && !is_min) {
		CHECK(mt_cgs_worder_calls == bw + 1 && mt_cgs_worder_op == 1 &&
		      mt_cgs_worder_wid == mt_tile_wid);
		CHECK(mkd_minimize_service() == 1);
		CHECK(mt_cgs_worder_calls == bw + 1);
	}
	/* (3) Native _rect and _transformer ivars restored untouched. */
	CHECK(object_getIvar(tile,
	                     class_getInstanceVariable(object_getClass(tile),
	                                               "_rect")) == nat_rect);
	memcpy(&xf, (const char *)tile + mt_iv_off(tile, "_transformer"),
	       sizeof(xf));
	CHECK(xf.direction == 99 && xf.tileBuild == 0.25f &&
	      xf.tinyWindow == 1);
	st1 = mkd_minimize_status();
	tile1 = mt_stat_ul(st1, " tile=");
	miss1 = mt_stat_ul(st1, " missing=");
	frm1 = mt_stat_ul(st1, " frames=");
	CHECK(mt_upd_calls == bu + (unsigned)routed);
	CHECK(tile1 == tile0 + (unsigned long)routed);
	CHECK(miss1 == miss0 + (unsigned long)(anim && !hit));
	CHECK(frm1 == frm0 + (unsigned long)routed);
	if (routed) {
		memcpy(&im, (const char *)tile + mt_iv_off(tile, "_imageRect"),
		       sizeof(im));
		CHECK(mt_tile_last_dir == dir &&
		      im.left == (float)ic.origin.x &&
		      im.top == (float)ic.origin.y &&
		      im.right == (float)CGRectGetMaxX(ic) &&
		      im.bottom == (float)CGRectGetMaxY(ic));
	}
	mt_tile_mm = 0;
	MV(tile, "endMinMax");
	CHECK(mkd_minimize_pending() == 0);
}

int
test_minimize_target(void)
{
	static const struct mt_ivspec
		r_iv[3] = { { "_from", sizeof(FRect), 2, EF },
		            { "_now", sizeof(FRect), 2, EF },
		            { "_to", sizeof(FRect), 2, EF } },
		ti_iv[3] = { { "_rect", sizeof(id), 3,
		               "@\"DockFloatRectAnimatedProperty\"" },
		             { "_globalBounds", sizeof(CGRect), 3, ERECT },
		             { "_layer", sizeof(id), 3, "@" } },
		wt_iv[3] = { { "_windowRect", sizeof(CGRect), 3, ERECT },
		             { "_imageRect", sizeof(FRect), 2, EF },
		             { "_transformer", sizeof(struct mt_xform), 3,
		               "{Transformer=\"tileBuild\"f\"direction\"q"
		               "\"tinyWindow\"B}" } };
	static const struct mt_mspec
		ti_m[1] = { { "setGlobalFrame:", (IMP)mt_tile_sgf,
		              "v32@0:8{FloatRect=ffff}16" } },
		wt_m[9] = { { "beginMinMax:minimizing:animate:",
		              (IMP)mt_tile_beg, "v32@0:8d16B24B28" },
		            { "updateTransition", (IMP)mt_tile_utrans, EV },
		            { "endMinMax", (IMP)mt_tile_end, EV },
		            { "setAnimateWindow:", (IMP)mt_tile_set_anim,
		              EVB },
		            { "updateTransing", (IMP)mt_tile_utrng, EV },
		            { "wid", (IMP)mt_tile_get_wid, "I16@0:8" },
		            { "owner", (IMP)mt_tile_get_owner, EPSN "16@0:8" },
		            { "animateWindow", (IMP)mt_tile_get_anim,
		              "B16@0:8" },
		            { "minimizingOrMaximizing", (IMP)mt_tile_get_mm,
		              "B16@0:8" } },
		wa_m[7] = { { "wid", (IMP)mt_wa_wid, "I16@0:8" },
		            { "frame", (IMP)mt_wa_get_frame, ERECT "16@0:8" },
		            { "setSystemFrame:", (IMP)mt_wa_sf,
		              "v48@0:8" ERECT "16" },
		            { "setSystemFrame:from:", (IMP)mt_wa_sff,
		              "v80@0:8" ERECT "16" ERECT "48" },
		            { "genieTo:direction:genie:", (IMP)mt_wa_genie,
		              "v56@0:8" ERECT "16C48B52" },
		            { "suckTo:suck:", (IMP)mt_wa_suck,
		              "v52@0:8" ERECT "16B48" },
		            { "order:otherWindow:", (IMP)mt_wa_order,
		              "v24@0:8i16I20" } },
		ml_m[2] = { { "addWithWid:for:", (IMP)mt_ml_add,
		              "@28@0:8I16" EPSN "20" },
		            { "removeWithWid:for:", (IMP)mt_ml_rm,
		              "v28@0:8I16" EPSN "20" } },
		mb_m[3] = { { "tiles", (IMP)mt_bar_empty, EO },
		            { "miniWindowTiles", (IMP)mt_bar_empty, EO },
		            { "setNeedUpdate:", (IMP)mt_bar_setneed, EVB } };
	static const struct {
		CGRect icon;
		int64_t dir;
	} pl[4] = { { { { 380.0, 9.0 }, { 32.0, 32.0 } }, 1 },
	            { { { 380.0, 940.0 }, { 32.0, 32.0 } }, 2 },
	            { { { 1470.0, 480.0 }, { 32.0, 32.0 } }, 3 },
	            { { { 10.0, 480.0 }, { 32.0, 32.0 } }, 4 } };
	void *pool = objc_autoreleasePoolPush();
	Class ns = GC("NSObject"), rc, tic, wtc, wac, mlc, mbc;
	Method hook_ms[11];
	IMP orig_imps[11];
	char pname[64];
	pthread_t th;
	const char *err = NULL;
	id bar, ml, tile, nat, ovf_tiles[12], ovf_rects[12];
	CGRect scr = CGRectMake(0.0, 0.0, 1512.0, 982.0);
	unsigned src, op, hit, anim, step = 0, i;

	test_tgt_dir_and_panel_targets();

	rc = mt_ensure_class(ns, "DockFloatRectAnimatedProperty", r_iv, 3,
	                     NULL, 0);
	tic = mt_ensure_class(ns, "Tile", ti_iv, 3, ti_m, 1);
	wtc = mt_ensure_class(tic, "DOCKWindowTile", wt_iv, 3, wt_m, 9);
	wac = mt_ensure_class(ns, "WAWindow", NULL, 0, wa_m, 7);
	mlc = mt_ensure_class(ns, "_TtC8DockCore19MinimizedWindowList", NULL,
	                      0, ml_m, 2);
	mbc = mt_ensure_class(ns, "MKDMinMockBar", NULL, 0, mb_m, 3);

	/* Capture original IMPs of all 11 hooked methods before start. */
	{
		struct {
			Class c;
			const char *s;
		} hlist[11] = { { wtc, "beginMinMax:minimizing:animate:" },
		                { wtc, "updateTransition" },
		                { wtc, "endMinMax" },
		                { tic, "setGlobalFrame:" },
		                { mlc, "addWithWid:for:" },
		                { mlc, "removeWithWid:for:" },
		                { wac, "setSystemFrame:" },
		                { wac, "setSystemFrame:from:" },
		                { wac, "genieTo:direction:genie:" },
		                { wac, "suckTo:suck:" },
		                { wtc, "setAnimateWindow:" } };

		for (i = 0; i < 11; i++) {
			hook_ms[i] = class_getInstanceMethod(hlist[i].c,
			                                     SR(hlist[i].s));
			CHECK(hook_ms[i]);
			orig_imps[i] = method_getImplementation(hook_ms[i]);
		}
	}

	snprintf(pname, sizeof(pname), "org.makde.test.min.%d", (int)getpid());
	mt_srv_name =
		CFStringCreateWithCString(NULL, pname, kCFStringEncodingUTF8);
	CHECK(mt_srv_name);
	mt_srv_ready = 0;
	mt_srv_calls = 0;
	mt_srv_mode = MT_SRV_NORMAL;
	CHECK(!pthread_create(&th, NULL, mt_srv_thread, NULL));
	pthread_mutex_lock(&mt_srv_lk);
	while (!mt_srv_ready)
		pthread_cond_wait(&mt_srv_cv, &mt_srv_lk);
	pthread_mutex_unlock(&mt_srv_lk);

	bar = MID((id)mbc, "new");
	CHECK(!mkd_minimize_start_for(bar, mt_srv_name, &err));
	CHECK(mkd_minimize_active());

	/* (2) 250ms tcache hit, expiration, stale-port recovery, bad PSN,
	 * bad reply length, oversize reply, bad rect rejection. */
	{
		Psn qp = { 0u, 801u };
		CGRect qb = CGRectMake(50, 50, 400, 300);
		struct MkdMinimizeTarget out;
		unsigned c0;

		pthread_mutex_lock(&mt_srv_lk);
		mt_srv_mode = MT_SRV_NORMAL;
		mt_srv_reply = (struct MkdMinimizeTarget){ { qp.high, qp.low },
		                                           pl[0].icon,
		                                           scr };
		c0 = mt_srv_calls;
		pthread_mutex_unlock(&mt_srv_lk);

		CHECK(query_tgt(qp, qb, &out) == 1);
		CHECK(CGRectEqualToRect(out.icon, pl[0].icon));
		CHECK(mt_srv_calls == c0 + 1);
		/* Immediate repeat -> 250ms tcache hit (zero RPC). */
		CHECK(query_tgt(qp, qb, &out) == 1);
		CHECK(mt_srv_calls == c0 + 1);
		/* Age cache entry past 250ms -> misses cache and queries. */
		tcache[(tcache_idx - 1) & 3].ts -= 300000000ULL;
		CHECK(query_tgt(qp, qb, &out) == 1);
		CHECK(mt_srv_calls == c0 + 2);

		/* Stale-port recovery: recreate server port while tport is
		 * cached; query_tgt must detect invalidation, reopen & pass.
		 */
		tcache[(tcache_idx - 1) & 3].ts = 0;
		mt_srv_recreate_sync();
		CHECK(query_tgt(qp, qb, &out) == 1);
		CHECK(mt_srv_calls == c0 + 3);

		/* Bad PSN, bad reply length, oversize reply, bad rect. */
		for (i = 0; i < 4; i++) {
			static const int modes[4] = { MT_SRV_BAD_PSN,
			                              MT_SRV_BAD_LEN,
			                              MT_SRV_OVERSIZE,
			                              MT_SRV_BAD_RECT };
			Psn bp = { 0u, 810u + i };

			pthread_mutex_lock(&mt_srv_lk);
			mt_srv_mode = modes[i];
			mt_srv_reply = (struct MkdMinimizeTarget){
				{ bp.high, bp.low }, pl[0].icon, scr
			};
			pthread_mutex_unlock(&mt_srv_lk);
			CHECK(query_tgt(bp, qb, &out) == 0);
		}
		pthread_mutex_lock(&mt_srv_lk);
		mt_srv_mode = MT_SRV_NORMAL;
		pthread_mutex_unlock(&mt_srv_lk);
	}

	/* (3) & (4) Exhaustive 2x4x2x2 MTA + WindowTile matrix. */
	ml = MID((id)mlc, "new");
	tile = MID((id)wtc, "new");
	nat = MID((id)rc, "new");
	object_setIvar(tile, class_getInstanceVariable(wtc, "_rect"), nat);
	memcpy((char *)tile + mt_iv_off(tile, "_windowRect"), &mt_wa_frame,
	       sizeof(mt_wa_frame));

	for (src = 0; src < 2; src++) {
		for (op = 0; op < 4; op++) {
			for (hit = 0; hit < 2; hit++) {
				for (anim = 0; anim < 2; anim++) {
					U32 cwid = 0x7fff0000u + (++step);
					Psn cpsn = { 0u, 900u + step };

					mt_tile_wid = cwid;
					mt_tile_psn = cpsn;
					pthread_mutex_lock(&mt_srv_lk);
					mt_srv_mode = hit ? MT_SRV_NORMAL :
					                    MT_SRV_MISS;
					mt_srv_reply =
						(struct MkdMinimizeTarget){
							{ cpsn.high,
							  cpsn.low },
							pl[op].icon,
							scr
						};
					pthread_mutex_unlock(&mt_srv_lk);
					if (src == 0)
						mt_check_mta_case(ml, wac, op,
						                  hit, anim,
						                  cwid, cpsn,
						                  pl[op].icon,
						                  pl[op].dir);
					else
						mt_check_tile_case(
							tile, nat, op, hit,
							anim, pl[op].icon,
							pl[op].dir);
				}
			}
		}
	}

	/* (3b) >8 concurrent tile overflow (12 active tiles -> at_ovf == 4).
	 */
	mt_tile_anim = 1;
	mt_tile_mm = 1;
	for (i = 0; i < 12; i++) {
		CGRect ic =
			CGRectMake(40.0 + (double)i * 50.0, 9.0, 32.0, 32.0);
		U32 cwid = 0x7ffe0000u + i;
		Psn cpsn = { 0u, 2000u + i };

		ovf_tiles[i] = MID((id)wtc, "new");
		ovf_rects[i] = MID((id)rc, "new");
		object_setIvar(ovf_tiles[i],
		               class_getInstanceVariable(wtc, "_rect"),
		               ovf_rects[i]);
		memcpy((char *)ovf_tiles[i] +
		               mt_iv_off(ovf_tiles[i], "_windowRect"),
		       &mt_wa_frame, sizeof(mt_wa_frame));
		mkd_setassoc(ovf_tiles[i], (const void *)0x101,
		             MSG1(id, CLS("NSNumber"),
		                  "numberWithUnsignedInt:", unsigned int,
		                  cwid));
		mkd_setassoc(ovf_tiles[i], (const void *)0x102,
		             MSG1(id, CLS("NSNumber"),
		                  "numberWithUnsignedInt:", unsigned int,
		                  cpsn.low));
		pthread_mutex_lock(&mt_srv_lk);
		mt_srv_mode = MT_SRV_NORMAL;
		mt_srv_reply = (struct MkdMinimizeTarget){
			{ cpsn.high, cpsn.low }, ic, scr
		};
		pthread_mutex_unlock(&mt_srv_lk);
		MSG3(void, ovf_tiles[i],
		     "beginMinMax:minimizing:animate:", double, 0.25, U8, 1,
		     U8, 1);
	}
	CHECK(mkd_minimize_pending() == 12);
	CHECK(LOAD(at_ovf) == 4);
	CHECK(mkd_minimize_service() == 12);
	for (i = 0; i < 12; i++) {
		FRect im = { 0 };
		float ex = (float)(40.0 + (double)i * 50.0);

		memcpy(&im,
		       (const char *)ovf_tiles[i] +
		               mt_iv_off(ovf_tiles[i], "_imageRect"),
		       sizeof(im));
		CHECK(im.left == ex && im.top == 9.0f &&
		      im.right == ex + 32.0f && im.bottom == 41.0f);
	}
	/* End 10 tiles cleanly; leave 2 active to prove mkd_minimize_stop()
	 * drains active + overflow state. */
	for (i = 0; i < 10; i++)
		MV(ovf_tiles[i], "endMinMax");
	CHECK(mkd_minimize_pending() == 2);
	CHECK(LOAD(at_ovf) == 2);

	/* (5) Clean mkd_minimize_stop() unhooks all 11 methods & drains. */
	mt_bar_need = 0;
	CHECK(!mkd_minimize_stop());
	CHECK(!mkd_minimize_active());
	CHECK(mkd_minimize_pending() == 0);
	CHECK(LOAD(at_ovf) == 0);
	CHECK(mt_bar_need == 1);
	for (i = 0; i < 11; i++)
		CHECK(method_getImplementation(hook_ms[i]) == orig_imps[i]);

	for (i = 0; i < 12; i++) {
		mkd_setassoc(ovf_tiles[i], (const void *)0x101, nil);
		mkd_setassoc(ovf_tiles[i], (const void *)0x102, nil);
		MR(ovf_tiles[i]);
		MR(ovf_rects[i]);
	}
	MR(tile);
	MR(nat);
	MR(ml);
	MR(bar);

	CFRunLoopStop(mt_srv_rl);
	pthread_join(th, NULL);
	CFRelease(mt_srv_rl);
	CFRelease(mt_srv_name);
	mt_srv_rl = NULL;
	mt_srv_name = NULL;
	objc_autoreleasePoolPop(pool);
	puts("PASS: minimize-target (4-edge/multi-display/base_frame, tcache, "
	     "stale-port, 2x4x2x2 matrix, >8 overflow, 11-hook stop)");
	return 0;
}

__attribute__((weak)) int
main(void)
{
	return test_minimize_target();
}
