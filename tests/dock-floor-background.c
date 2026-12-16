#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <copyfile.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "helpers.h"

#define UN __attribute__((unused))
#define K(s) objc_getClass(s)
#define NEW(c) MID((id)(c), "new")
#define Z0(R, fn)         \
        R fn(void)        \
        {                 \
                return 0; \
        }
#define V0(fn)        \
        void fn(void) \
        {             \
        }

struct mkd_floor_swift_ops;
static int test_gate_dock(char *, size_t);
static int test_ctrl_dispose(void *, void *,
                             const struct mkd_floor_swift_ops *, char *,
                             size_t);
static int test_ctrl_disposed(void *, void *,
                              const struct mkd_floor_swift_ops *, char *,
                              size_t);

static id mock_bar, mock_floor, mock_root, mock_gc, mock_view;
static id mock_hit, mock_sep, mock_tile;
static CGRect bar_frame = { { 100.0, 0.0 }, { 520.0, 64.0 } };
static int64_t bar_ori;
static unsigned sub_live, sub_deal, b_rels, o_rels, p_calls, lay_calls;
static unsigned app_calls, mat_calls, brd_calls, sc_calls, dsp_calls;
static unsigned hdr_calls, ic_calls;
static uint32_t empty_sent, *tramp;
static void (*tramp_fn)(id, uintptr_t);
static uintptr_t prod_tgt;

#define mkd_floor_producer_gate_dock test_gate_dock
#define mkd_floor_controller_dispose test_ctrl_dispose
#define mkd_floor_controller_disposed test_ctrl_disposed
#include "../src/dock/background.c"
#undef mkd_floor_producer_gate_dock
#undef mkd_floor_controller_dispose
#undef mkd_floor_controller_disposed

int mkd_floor_producer_gate_dock(char *, size_t);
int mkd_floor_controller_dispose(void *, void *,
                                  const struct mkd_floor_swift_ops *, char *,
                                  size_t);
int mkd_floor_controller_disposed(void *, void *,
                                   const struct mkd_floor_swift_ops *, char *,
                                   size_t);

static struct mkd_floor_swift_ops sw_ops;
struct ivspec {
	const char *n;
	size_t sz;
	uint8_t al;
	const char *e;
};
struct mspec {
	const char *n;
	IMP imp;
	const char *e;
};

static int
test_gate_dock(char *err, size_t sz)
{
	return mkd_floor_producer_gate_site(tramp + 2, 0x94000003u, err, sz);
}
static int
test_ctrl_dispose(void *c, void *rl, const struct mkd_floor_swift_ops *o UN,
                  char *err, size_t sz)
{
	return mkd_floor_controller_dispose(c, rl, &sw_ops, err, sz);
}
static int
test_ctrl_disposed(void *c, void *rl, const struct mkd_floor_swift_ops *o UN,
                   char *err, size_t sz)
{
	return mkd_floor_controller_disposed(c, rl, &sw_ops, err, sz);
}
static void
test_bridge_rel(void *o)
{
	if (!o || o == &empty_sent || (uintptr_t)o == 1)
		return;
	b_rels++;
	MV((id)o, "release");
}
static void
test_objc_rel(void *o)
{
	if (!o)
		return;
	o_rels++;
	MV((id)o, "release");
}
id
dock_bar_retain(void)
{
	return mock_bar ? MID(mock_bar, "retain") : nil;
}

Z0(int, dock_frames_retired)
Z0(unsigned long, dock_frames_held)
Z0(unsigned long, dock_frames_serviced)
Z0(unsigned long, dock_frames_tiles)
Z0(unsigned long, dock_frames_regions)
Z0(unsigned long, dock_frames_rectangles)
Z0(int, mkd_dock_server_away)
Z0(int, mkd_menubar_fade_active)
Z0(int, mkd_menubar_fade_install)
Z0(const char *, mkd_menubar_fade_error)
V0(dock_frames_restore)
V0(mkd_dock_server_release)
V0(mkd_menubar_fade_restore)
int
dock_frames_retire(const char **e UN)
{
	return 0;
}
void
mkd_dock_server_on_return(void (*h)(void) UN)
{
}
void
mkd_menubar_fade_stats(struct mkd_menubar_fade_stats *o)
{
	memset(o, 0, sizeof(*o));
}
int
mkd_dock_server_handoff(const char *s UN, char *o UN, size_t sz UN)
{
	return 0;
}
void
mkd_dock_server_status(char *o, size_t sz)
{
	if (o && sz)
		o[0] = '\0';
}

Z0(int, mkd_minimize_active)
const char *
mkd_minimize_status(void)
{
	return "inactive";
}
static size_t
iv_off(id o, const char *n)
{
	return (size_t)ivar_getOffset(
		class_getInstanceVariable(object_getClass(o), n));
}
static void
set_iv(id o, const char *n, id v)
{
	object_setIvar(o, class_getInstanceVariable(object_getClass(o), n), v);
}
static void
swap_slot(void **slot, void *val, void (*rel)(void *))
{
	if (*slot)
		rel(*slot);
	*slot = val;
}
static void
sublayer_dealloc(id self, SEL cmd)
{
	struct objc_super sup = { self, K("CALayer") };

	sub_deal++;
	if (sub_live > 0)
		sub_live--;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, cmd);
}

static void
native_glass_produce(id fl)
{
	static const char *const kinds[4] = { "material", "shadow", "rim",
	                                      "capture" };
	id varr, mobj, el, ch, darr = NEW(CLS("NSMutableArray"));
	char *gc = (char *)mock_gc;
	size_t i, luma = iv_off(mock_gc, "backdropLuma"),
		  lay = iv_off(mock_gc, "layoutConfiguration"),
		  env = iv_off(mock_gc, "environment");
	CGRect b = MSG(CGRect, fl, "bounds");
	int64_t ori = 0;
	float lv = 0.5f;

	p_calls++;
	memcpy(&ori, (const char *)fl + iv_off(fl, "orientation"),
	       sizeof(ori));
	if (!ori)
		b.origin.y -= 5.0;
	else
		b.origin.x += ori == 1 ? -5.0 : 5.0;
	MV1(mock_root, "setFrame:", CGRect, b);
	MV1(mock_root, "setSublayers:", id, nil);
	for (i = 0; i < 4; i++) {
		ch = NEW(CLS("MKDNativeFloorSublayer"));
		el = NEW(CLS("MKDNativeFloorSublayer"));
		sub_live += 2;
		MV1(ch, "setName:", id, STR(kinds[i]));
		MV1(ch, "setFrame:", CGRect, b);
		MV1(ch, "setDelegate:", id, mock_view);
		MV1(el, "setName:", id, STR("sdf-element"));
		MV1(ch, "addSublayer:", id, el);
		MV1(mock_root, "addSublayer:", id, ch);
		MV1(darr, "addObject:", id, ch);
		MV(el, "release");
		MV(ch, "release");
	}
	varr = MID(darr, "copy");
	MV(darr, "release");
	swap_slot((void **)((char *)mock_view + iv_off(mock_view, "subviews")),
	          (void *)varr, test_bridge_rel);
	mobj = NEW(CLS("MKDNativeFloorSublayer"));
	sub_live++;
	MV1(mobj, "setName:", id, STR("dlview-mask"));
	swap_slot((void **)((char *)mock_view + iv_off(mock_view, "mask")),
	          (void *)mobj, test_objc_rel);
	memcpy(gc + luma, &lv, sizeof(lv));
	gc[luma + 4] = 0;
	swap_slot((void **)(gc + lay + 0x28),
	          (void *)NEW(CLS("NSMutableArray")), test_bridge_rel);
	swap_slot((void **)(gc + env + 0x18),
	          (void *)NEW(CLS("NSMutableArray")), test_bridge_rel);
	swap_slot((void **)(gc + env + 0x28),
	          (void *)NEW(CLS("NSMutableArray")), test_objc_rel);
}

static void
floor_layout(id fl)
{
	int64_t o = 0;
	CGRect b;

	lay_calls++;
	tramp_fn(fl, prod_tgt);
	memcpy(&o, (const char *)fl + iv_off(fl, "orientation"), sizeof(o));
	b = MSG(CGRect, fl, "bounds");
	MV1(mock_hit, "setFrame:", CGRect, expected_hit_frame(b, (int)o));
	MV1(mock_sep, "setFrame:", CGRect,
	    !o ? CGRectMake(b.size.width * 0.5, 8.0, 1.0,
	                    b.size.height - 16.0) :
	         CGRectMake(8.0, b.size.height * 0.5, b.size.width - 16.0,
	                    1.0));
}

static id
tile_bid(id s UN, SEL c UN)
{
	return STR("com.apple.finder");
}
static id
tx_contents(id s UN, SEL c UN)
{
	id a = NEW(CLS("NSMutableArray")), d = NEW(CLS("NSMutableDictionary"));

	MV2(d, "setObject:forKey:", id, STR("finder"), id, STR("type"));
	MV2(d, "setObject:forKey:", id, mkd_integer(1), id, STR("id"));
	MV1(a, "addObject:", id, d);
	MV(d, "release");
	return MID(a, "autorelease");
}
static id
tx_tile_id(id s UN, SEL c UN, int idn)
{
	return idn == 1 ? mock_tile : nil;
}
static CGRect
bar_ff(id s UN, SEL c UN)
{
	return bar_frame;
}
static void
bar_sff(id s UN, SEL c UN, CGRect r)
{
	bar_frame = r;
	MV1(mock_floor, "setFrame:", CGRect, r);
	floor_layout(mock_floor);
}
static void
bar_sfo(id s UN, SEL c UN, long o)
{
	bar_ori = o;
	memcpy((char *)mock_floor + iv_off(mock_floor, "orientation"),
	       &bar_ori, sizeof(bar_ori));
	floor_layout(mock_floor);
}
static id
bar_empty_arr(id s UN, SEL c UN)
{
	return MID(CLS("NSArray"), "array");
}
static void
bar_set_need(id s UN, SEL c UN, U8 v UN)
{
}
static void
bar_trig(id s UN, SEL cmd)
{
	static const struct {
		const char *sel;
		unsigned *cnt;
	} map[7] = { { "appearanceDidChange:", &app_calls },
	             { "materialStyleChanged", &mat_calls },
	             { "borderStyleChanged", &brd_calls },
	             { "floorScaleFactorChanged", &sc_calls },
	             { "floorDisplayReconfigured", &dsp_calls },
	             { "maximumHDRHeadroomChanged", &hdr_calls },
	             { "iconAppearanceDidChange:glassOnlyNeedsToChange:",
		       &ic_calls } };
	const char *n = sel_getName(cmd);
	size_t i;

	for (i = 0; i < 7; i++)
		if (!strcmp(n, map[i].sel)) {
			(*map[i].cnt)++;
			break;
		}
	floor_layout(mock_floor);
}

static Class
reg_class(Class sup, const char *name, const struct ivspec *ivs, size_t ni,
          const struct mspec *ms, size_t nm)
{
	Class cls = objc_allocateClassPair(sup, name, 0);
	size_t i;

	CHECK(cls);
	for (i = 0; i < ni; i++)
		CHECK(class_addIvar(cls, ivs[i].n, ivs[i].sz, ivs[i].al,
		                    ivs[i].e));
	for (i = 0; i < nm; i++)
		CHECK(class_addMethod(cls, sel_registerName(ms[i].n),
		                      ms[i].imp, ms[i].e));
	objc_registerClassPair(cls);
	return cls;
}

static void
register_mock_classes(void)
{
	static const struct ivspec
		v_iv[2] = { { "subviews", sizeof(void *), 3, "" },
		            { "mask", sizeof(id), 3, "@" } },
		g_iv[5] = { { "rootLayer", sizeof(id), 3, "@" },
		            { "backdropLuma", 5, 0, "" },
		            { "layoutConfiguration", 0x30, 3, "" },
		            { "environment", 0x39, 3, "" },
		            { "rootView", sizeof(id), 3, "" } },
		f_iv[5] = { { "orientation", sizeof(int64_t), 3, "" },
		            { "glassController", sizeof(id), 3, "" },
		            { "hitTestLayer", sizeof(id), 3, "" },
		            { "separatorLayer", sizeof(id), 3, "" },
		            { "recentSeparatorLayer", sizeof(id), 3, "" } },
		t_iv[1] = { { "_layer", sizeof(id), 3, "@" } },
		b_iv[1] = { { "floorLayer", sizeof(id), 3, "@" } };
	static const struct mspec s_m
		[1] = { { "dealloc", (IMP)sublayer_dealloc, "v16@0:8" } },
	     t_m[1] = { { "bundleIdentifier", (IMP)tile_bid, "@16@0:8" } },
	     tx_m[2] = { { "dockContents", (IMP)tx_contents, "@16@0:8" },
	                 { "tileForIdentifer:", (IMP)tx_tile_id,
		           "@20@0:8i16" } },
	     b_m[15] = {
		     { "floorFrame", (IMP)bar_ff,
		       "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8" },
		     { "setFloorFrame:", (IMP)bar_sff,
		       "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16" },
		     { "setFloorOrientation:", (IMP)bar_sfo, "v24@0:8q16" },
		     { "appearanceDidChange:", (IMP)bar_trig, "v24@0:8@16" },
		     { "materialStyleChanged", (IMP)bar_trig, "v16@0:8" },
		     { "borderStyleChanged", (IMP)bar_trig, "v16@0:8" },
		     { "floorScaleFactorChanged", (IMP)bar_trig, "v16@0:8" },
		     { "floorDisplayReconfigured", (IMP)bar_trig, "v16@0:8" },
		     { "forceFloorLayout", (IMP)bar_trig, "v16@0:8" },
		     { "activateFloor", (IMP)bar_trig, "v16@0:8" },
		     { "maximumHDRHeadroomChanged", (IMP)bar_trig, "v16@0:8" },
		     { "iconAppearanceDidChange:glassOnlyNeedsToChange:",
		       (IMP)bar_trig, "v28@0:8@16B24" },
		     { "tiles", (IMP)bar_empty_arr, "@16@0:8" },
		     { "miniWindowTiles", (IMP)bar_empty_arr, "@16@0:8" },
		     { "setNeedUpdate:", (IMP)bar_set_need, "v20@0:8B16" }
	     };
	Class lc = K("CALayer"), ns = K("NSObject"), vc, gc, fc, tc, bc;
	id sr, tl;
	void *ep = &empty_sent;
	uintptr_t one = 1;

	reg_class(lc, "MKDNativeFloorSublayer", NULL, 0, s_m, 1);
	vc = reg_class(ns, "MKDTestDLView", v_iv, 2, NULL, 0);
	gc = reg_class(ns, "MKDTestGlassController", g_iv, 5, NULL, 0);
	fc = reg_class(lc, "_TtC8DockCore16ModernFloorLayer", f_iv, 5, NULL,
	               0);
	tc = reg_class(ns, "DOCKDesktopTile", t_iv, 1, t_m, 1);
	reg_class(ns, "DOCKInstallTransaction", NULL, 0, tx_m, 2);
	bc = reg_class(ns, "DockBar", b_iv, 1, b_m, 15);

	mock_root = NEW(lc);
	mock_view = NEW(vc);
	memcpy((char *)mock_view + iv_off(mock_view, "subviews"), &ep,
	       sizeof(ep));
	mock_gc = NEW(gc);
	set_iv(mock_gc, "rootLayer", mock_root);
	memcpy((char *)mock_gc + iv_off(mock_gc, "rootView"), &mock_view,
	       sizeof(mock_view));
	((char *)mock_gc)[iv_off(mock_gc, "backdropLuma") + 4] = 1;
	memcpy((char *)mock_gc + iv_off(mock_gc, "environment") + 0x18, &one,
	       sizeof(one));
	mock_hit = NEW(lc);
	mock_sep = NEW(lc);
	mock_floor = NEW(fc);
	set_iv(mock_floor, "glassController", mock_gc);
	set_iv(mock_floor, "hitTestLayer", mock_hit);
	set_iv(mock_floor, "separatorLayer", mock_sep);
	MV1(mock_floor, "addSublayer:", id, mock_hit);
	MV1(mock_floor, "addSublayer:", id, mock_root);
	MV1(mock_floor, "addSublayer:", id, mock_sep);
	sr = NEW(lc);
	MV1(sr, "addSublayer:", id, mock_floor);
	tl = NEW(lc);
	MV1(sr, "addSublayer:", id, tl);
	mock_tile = NEW(tc);
	set_iv(mock_tile, "_layer", tl);
	mock_bar = NEW(bc);
	set_iv(mock_bar, "floorLayer", mock_floor);
}

static void
run_ok(const char *cmd, const char *arg, const char *needle)
{
	struct mkd_port_buf buf = { NULL, 0, 0 };
	const char *av[2] = { cmd, arg };

	CHECK(!dispatch_cmd(arg ? 2 : 1, av, &buf));
	if (needle)
		CHECK(buf.data && strstr(buf.data, needle));
	free(buf.data);
}

static void
slot_reject(void **slot, void *bad, void *rest, int rel)
{
	*slot = bad;
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	*slot = rest;
	if (rel && bad)
		MV((id)bad, "release");
	CHECK(!verify_state());
}

static void
check_neg(void)
{
	char *gc = (char *)mock_gc;
	id stray = NEW(CLS("CALayer"));

	CHECK(!verify_state());
	MV1(mock_root, "addSublayer:", id, stray);
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	MV(stray, "removeFromSuperlayer");
	MV(stray, "release");
	CHECK(!verify_state());
	MV1(mock_root, "setFrame:", CGRect, CGRectMake(0, 0, 10, 10));
	CHECK(verify_state() != 0);
	last_error[0] = '\0';
	MV1(mock_root, "setFrame:", CGRect, CGRectZero);
	CHECK(!verify_state());
	slot_reject(
		(void **)((char *)mock_view + iv_off(mock_view, "subviews")),
		(void *)NEW(CLS("NSMutableArray")), &empty_sent, 1);
	slot_reject(
		(void **)(gc + iv_off(mock_gc, "layoutConfiguration") + 0x28),
		(void *)NEW(CLS("NSMutableArray")), NULL, 1);
	slot_reject((void **)(gc + iv_off(mock_gc, "environment") + 0x18),
	            NULL,
	            *(void **)(gc + iv_off(mock_gc, "environment") + 0x18), 0);
}

#define MT_EF "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}"
typedef struct {
	float left, top, right, bottom;
} FRect;
struct MockXform {
	float tileBuild;
	int64_t direction;
	U8 tinyWindow;
};
static int mt_reply_hit;
static struct MkdMinimizeTarget mt_reply_tgt;
static CFRunLoopRef mt_rl;
static pthread_mutex_t mt_lk = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mt_cv = PTHREAD_COND_INITIALIZER;
static int mt_ready;
static unsigned mt_wa_f_calls, mt_wa_ff_calls, mt_wa_g_calls, mt_wa_s_calls;
static unsigned mt_wa_ord_calls, mt_upd_calls, mt_end_calls;
static int mt_wa_ord_last;
static CGRect mt_wa_f_dst, mt_wa_ff_fr, mt_wa_g_dst, mt_wa_s_dst;
static U8 mt_wa_g_dir, mt_tile_anim, mt_tile_mm, mt_tile_beg_anim;
static U32 mt_tile_wid = 0x7ffffffeu;
static Psn mt_hit_psn = { 0u, 777u }, mt_miss_psn = { 0u, 778u },
	   mt_tile_psn = { 0u, 777u };
static CGRect mt_wa_frame = { { 120.0, 90.0 }, { 1000.0, 700.0 } };

static CFDataRef
mt_port_cb(CFMessagePortRef p UN, SInt32 mid, CFDataRef data UN, void *info UN)
{
	if (mid != 8 || !__atomic_load_n(&mt_reply_hit, __ATOMIC_ACQUIRE))
		return NULL;
	return CFDataCreate(NULL, (const UInt8 *)&mt_reply_tgt,
	                    (CFIndex)sizeof(mt_reply_tgt));
}
static void *
mt_srv_thread(void *arg)
{
	CFStringRef name = (CFStringRef)arg;
	CFMessagePortContext ctx = { 0 };
	CFMessagePortRef lp;
	CFRunLoopSourceRef src;

	lp = CFMessagePortCreateLocal(NULL, name, mt_port_cb, &ctx, NULL);
	CHECK(lp);
	src = CFMessagePortCreateRunLoopSource(NULL, lp, 0);
	CHECK(src);
	pthread_mutex_lock(&mt_lk);
	mt_rl = CFRunLoopGetCurrent();
	CFRetain(mt_rl);
	CFRunLoopAddSource(mt_rl, src, kCFRunLoopDefaultMode);
	mt_ready = 1;
	pthread_cond_signal(&mt_cv);
	pthread_mutex_unlock(&mt_lk);
	CFRunLoopRun();
	CFRunLoopRemoveSource(mt_rl, src, kCFRunLoopDefaultMode);
	CFRelease(src);
	CFMessagePortInvalidate(lp);
	CFRelease(lp);
	return NULL;
}
static void
mock_tile_sgf(id s UN, SEL c UN, FRect r UN)
{
}
static U32
mock_tile_wid(id s UN, SEL c UN)
{
	return mt_tile_wid;
}
static Psn
mock_tile_owner(id s UN, SEL c UN)
{
	return mt_tile_psn;
}
static U8
mock_tile_get_anim(id s UN, SEL c UN)
{
	return mt_tile_anim;
}
static void
mock_tile_set_anim(id s UN, SEL c UN, U8 v)
{
	mt_tile_anim = v;
}
static U8
mock_tile_mm(id s UN, SEL c UN)
{
	return mt_tile_mm;
}
static void
mock_tile_beg(id s UN, SEL c UN, double d UN, U8 min UN, U8 anim)
{
	mt_tile_beg_anim = anim;
}
static void
mock_tile_utrng(id s UN, SEL c UN)
{
}
static void
mock_tile_utrans(id s, SEL c UN)
{
	id rect;
	FRect now;

	mt_upd_calls++;
	if (!mt_tile_anim || !mt_tile_mm)
		return;
	rect = object_getIvar(
		s, class_getInstanceVariable(object_getClass(s), "_rect"));
	CHECK(rect);
	memcpy(&now, (const char *)rect + iv_off(rect, "_now"), sizeof(now));
	memcpy((char *)s + iv_off(s, "_imageRect"), &now, sizeof(now));
}
static void
mock_tile_end(id s UN, SEL c UN)
{
	mt_end_calls++;
}
static U32
mock_wa_wid(id s UN, SEL c UN)
{
	return mt_tile_wid;
}
static CGRect
mock_wa_frame(id s UN, SEL c UN)
{
	return mt_wa_frame;
}
static void
mock_wa_sf(id s UN, SEL c UN, CGRect r)
{
	mt_wa_f_calls++;
	mt_wa_f_dst = r;
}
static void
mock_wa_sff(id s UN, SEL c UN, CGRect to UN, CGRect fr)
{
	mt_wa_ff_calls++;
	mt_wa_ff_fr = fr;
}
static void
mock_wa_genie(id s UN, SEL c UN, CGRect r, U8 dir, U8 g UN)
{
	mt_wa_g_calls++;
	mt_wa_g_dst = r;
	mt_wa_g_dir = dir;
}
static void
mock_wa_suck(id s UN, SEL c UN, CGRect r, U8 sk UN)
{
	mt_wa_s_calls++;
	mt_wa_s_dst = r;
}
static void
mock_wa_order(id s UN, SEL c UN, int ord, U32 oth UN)
{
	mt_wa_ord_calls++;
	mt_wa_ord_last = ord;
}
static id
mock_ml_add(id s UN, SEL c UN, U32 w UN, Psn p UN)
{
	return NEW(K("WAWindow"));
}
static void
mock_ml_rm(id s UN, SEL c UN, U32 w UN, Psn p UN)
{
}
static void
check_minimize_target(void)
{
	static const struct ivspec
		r_iv[3] = { { "_from", sizeof(FRect), 2, MT_EF },
		            { "_now", sizeof(FRect), 2, MT_EF },
		            { "_to", sizeof(FRect), 2, MT_EF } },
		ti_iv[2] = { { "_rect", sizeof(id), 3,
		               "@\"DockFloatRectAnimatedProperty\"" },
		             { "_globalBounds", sizeof(CGRect), 3, ERECT } },
		wt_iv[3] = { { "_windowRect", sizeof(CGRect), 3, ERECT },
		             { "_imageRect", sizeof(FRect), 2, MT_EF },
		             { "_transformer", sizeof(struct MockXform), 3,
		               "{Transformer=\"tileBuild\"f\"direction\"q"
		               "\"tinyWindow\"B}" } };
	static const struct mspec
		ti_m[1] = { { "setGlobalFrame:", (IMP)mock_tile_sgf,
		              "v32@0:8{FloatRect=ffff}16" } },
		wt_m[9] = { { "beginMinMax:minimizing:animate:",
		              (IMP)mock_tile_beg, "v32@0:8d16B24B28" },
		            { "updateTransition", (IMP)mock_tile_utrans, EV },
		            { "endMinMax", (IMP)mock_tile_end, EV },
		            { "setAnimateWindow:", (IMP)mock_tile_set_anim,
		              EVB },
		            { "updateTransing", (IMP)mock_tile_utrng, EV },
		            { "wid", (IMP)mock_tile_wid, "I16@0:8" },
		            { "owner", (IMP)mock_tile_owner, EPSN "16@0:8" },
		            { "animateWindow", (IMP)mock_tile_get_anim,
		              "B16@0:8" },
		            { "minimizingOrMaximizing", (IMP)mock_tile_mm,
		              "B16@0:8" } },
		wa_m[7] = { { "wid", (IMP)mock_wa_wid, "I16@0:8" },
		            { "frame", (IMP)mock_wa_frame, ERECT "16@0:8" },
		            { "setSystemFrame:", (IMP)mock_wa_sf,
		              "v48@0:8" ERECT "16" },
		            { "setSystemFrame:from:", (IMP)mock_wa_sff,
		              "v80@0:8" ERECT "16" ERECT "48" },
		            { "genieTo:direction:genie:", (IMP)mock_wa_genie,
		              "v56@0:8" ERECT "16C48B52" },
		            { "suckTo:suck:", (IMP)mock_wa_suck,
		              "v52@0:8" ERECT "16B48" },
		            { "order:otherWindow:", (IMP)mock_wa_order,
		              "v24@0:8i16I20" } },
		ml_m[2] = { { "addWithWid:for:", (IMP)mock_ml_add,
		              "@28@0:8I16" EPSN "20" },
		            { "removeWithWid:for:", (IMP)mock_ml_rm,
		              "v28@0:8I16" EPSN "20" } };
	Class ns = K("NSObject"), rc, tic, wtc, wac, mlc;
	char dir[PATH_MAX], path[PATH_MAX], pname[64];
	void *dl;
	int (*min_start)(id, CFStringRef, const char **);
	int (*min_act)(void), (*min_stop)(void);
	unsigned (*min_pend)(void), (*min_svc)(void);
	const char *(*min_stat)(void);
	CFStringRef host;
	pthread_t th;
	const char *err = NULL;
	id ml, w, tile, nat;
	const char *status;
	CGRect icon = CGRectMake(380.0, 9.0, 32.0, 32.0);
	CGRect scr = CGRectMake(0.0, 0.0, 1512.0, 982.0);

	CHECKF(!access("build/dock-background.dylib", R_OK),
	       "build/dock-background.dylib missing");
	test_mkdtemp(dir, sizeof(dir), "mkd-min");
	CHECK(snprintf(path, sizeof(path), "%s/dock-background-min-%d.dylib",
	               dir, (int)getpid()) < (int)sizeof(path));
	CHECK(copyfile("build/dock-background.dylib", path, NULL,
	               COPYFILE_ALL) == 0);
	dl = dlopen(path, RTLD_LOCAL | RTLD_NOW);
	CHECK(dl);
	min_start = (int (*)(id, CFStringRef, const char **))dlsym(
		dl, "mkd_minimize_start_for");
	min_act = (int (*)(void))dlsym(dl, "mkd_minimize_active");
	min_pend = (unsigned (*)(void))dlsym(dl, "mkd_minimize_pending");
	min_svc = (unsigned (*)(void))dlsym(dl, "mkd_minimize_service");
	min_stat = (const char *(*)(void))dlsym(dl, "mkd_minimize_status");
	min_stop = (int (*)(void))dlsym(dl, "mkd_minimize_stop");
	CHECK(min_start && min_act && min_pend && min_svc && min_stat &&
	      min_stop);

	rc = reg_class(ns, "DockFloatRectAnimatedProperty", r_iv, 3, NULL, 0);
	tic = reg_class(ns, "Tile", ti_iv, 2, ti_m, 1);
	wtc = reg_class(tic, "DOCKWindowTile", wt_iv, 3, wt_m, 9);
	wac = reg_class(ns, "WAWindow", NULL, 0, wa_m, 7);
	mlc = reg_class(ns, "_TtC8DockCore19MinimizedWindowList", NULL, 0,
	                ml_m, 2);
	CHECK(rc && tic && wtc && wac && mlc);

	mt_tile_psn = mt_hit_psn;
	mt_reply_tgt = (struct MkdMinimizeTarget){
		{ mt_hit_psn.high, mt_hit_psn.low }, icon, scr
	};
	__atomic_store_n(&mt_reply_hit, 1, __ATOMIC_RELEASE);
	snprintf(pname, sizeof(pname), "org.makde.test.min.%d", (int)getpid());
	host = CFStringCreateWithCString(NULL, pname, kCFStringEncodingUTF8);
	CHECK(host);
	CHECK(!pthread_create(&th, NULL, mt_srv_thread, (void *)host));
	pthread_mutex_lock(&mt_lk);
	while (!mt_ready)
		pthread_cond_wait(&mt_cv, &mt_lk);
	pthread_mutex_unlock(&mt_lk);

	CHECK(!min_start(mock_bar, host, &err));
	CHECK(min_act());

	ml = NEW(mlc);
	/* MTA hit: scale minimize (CGRectNull from zeroed proxy bounds),
	 * completion pass-through, scale restore, genie, and suck. */
	w = MSG2(id, ml, "addWithWid:for:", U32, mt_tile_wid, Psn, mt_hit_psn);
	MV1(w, "setSystemFrame:", CGRect, CGRectInset(CGRectZero, 4.0, 4.0));
	CHECK(mt_wa_f_calls == 1 && CGRectEqualToRect(mt_wa_f_dst, icon) &&
	      mt_wa_ord_calls == 0);
	MV1(w, "setSystemFrame:", CGRect, mt_wa_frame);
	CHECK(mt_wa_f_calls == 2 &&
	      CGRectEqualToRect(mt_wa_f_dst, mt_wa_frame));
	MV2(ml, "removeWithWid:for:", U32, mt_tile_wid, Psn, mt_hit_psn);
	MV2(w, "setSystemFrame:from:", CGRect, mt_wa_frame, CGRect,
	    CGRectZero);
	CHECK(mt_wa_ff_calls == 1 && CGRectEqualToRect(mt_wa_ff_fr, icon));
	MV(w, "release");
	w = MSG2(id, ml, "addWithWid:for:", U32, mt_tile_wid, Psn, mt_hit_psn);
	MSG3(void, w, "genieTo:direction:genie:", CGRect, CGRectNull, U8, 2,
	     U8, 1);
	CHECK(mt_wa_g_calls == 1 && CGRectEqualToRect(mt_wa_g_dst, icon) &&
	      mt_wa_g_dir == 1);
	MV(w, "release");
	w = MSG2(id, ml, "addWithWid:for:", U32, mt_tile_wid, Psn, mt_hit_psn);
	MV2(w, "suckTo:suck:", CGRect, CGRectNull, U8, 1);
	CHECK(mt_wa_s_calls == 1 && CGRectEqualToRect(mt_wa_s_dst, icon));
	status = min_stat();
	CHECK(strstr(status, "mta=4 tile=0 missing=0"));

	/* MTA miss: never warp to CGRectZero; minimize orders out directly,
	 * scale restore starts at destination frame. */
	__atomic_store_n(&mt_reply_hit, 0, __ATOMIC_RELEASE);
	MV(w, "release");
	w = MSG2(id, ml, "addWithWid:for:", U32, mt_tile_wid, Psn,
	         mt_miss_psn);
	MV1(w, "setSystemFrame:", CGRect, CGRectNull);
	CHECK(mt_wa_f_calls == 2 && mt_wa_ord_calls == 1 &&
	      mt_wa_ord_last == 0);
	MV2(ml, "removeWithWid:for:", U32, mt_tile_wid, Psn, mt_miss_psn);
	MV2(w, "setSystemFrame:from:", CGRect, mt_wa_frame, CGRect,
	    CGRectZero);
	CHECK(mt_wa_ff_calls == 2 &&
	      CGRectEqualToRect(mt_wa_ff_fr, mt_wa_frame));
	MV(w, "release");
	w = MSG2(id, ml, "addWithWid:for:", U32, mt_tile_wid, Psn,
	         mt_miss_psn);
	MSG3(void, w, "genieTo:direction:genie:", CGRect, CGRectNull, U8, 2,
	     U8, 1);
	CHECK(mt_wa_g_calls == 1 && mt_wa_ord_calls == 2);
	MV(w, "release");
	w = MSG2(id, ml, "addWithWid:for:", U32, mt_tile_wid, Psn,
	         mt_miss_psn);
	MV2(w, "suckTo:suck:", CGRect, CGRectNull, U8, 1);
	CHECK(mt_wa_s_calls == 1 && mt_wa_ord_calls == 3);
	MV(w, "release");
	CHECK(strstr(min_stat(), "missing=4"));

	/* DOCKWindowTile hit: renders panel icon rect; animate=0 does not
	 * clobber rendered rect with 0,0,0,0 or inflate missing. */
	mt_tile_psn = mt_hit_psn;
	__atomic_store_n(&mt_reply_hit, 1, __ATOMIC_RELEASE);
	tile = NEW(wtc);
	nat = NEW(rc);
	set_iv(tile, "_rect", nat);
	memcpy((char *)tile + iv_off(tile, "_windowRect"), &mt_wa_frame,
	       sizeof(mt_wa_frame));
	mt_tile_anim = 1;
	mt_tile_mm = 1;
	MSG3(void, tile, "beginMinMax:minimizing:animate:", double, 0.25, U8,
	     1, U8, 1);
	MV1(tile, "setAnimateWindow:", U8, 1);
	CHECK(mt_tile_beg_anim == 1 && mt_tile_anim == 1 && min_pend() == 1);
	CHECK(min_svc() == 1 && mt_upd_calls == 1);
	status = min_stat();
	CHECK(strstr(status, "rendered=380,9,412,41") &&
	      strstr(status, "frames=1"));
	mt_tile_mm = 0;
	MV(tile, "endMinMax");
	CHECK(min_pend() == 0);

	mt_tile_anim = 0;
	mt_tile_mm = 1;
	MSG3(void, tile, "beginMinMax:minimizing:animate:", double, 0.0, U8, 1,
	     U8, 0);
	CHECK(mt_tile_beg_anim == 0 && min_pend() == 1);
	CHECK(min_svc() == 1 && mt_upd_calls == 1);
	CHECK(strstr(min_stat(), "missing=4") &&
	      strstr(min_stat(), "rendered=380,9,412,41"));
	mt_tile_mm = 0;
	MV(tile, "endMinMax");
	CHECK(min_pend() == 0);

	/* DOCKWindowTile minimize miss: subsequent setAnimateWindow:YES is
	 * clamped to 0, updateTransition is skipped, rendered stays intact. */
	mt_tile_psn = mt_miss_psn;
	__atomic_store_n(&mt_reply_hit, 0, __ATOMIC_RELEASE);
	mt_tile_anim = 1;
	mt_tile_mm = 1;
	MSG3(void, tile, "beginMinMax:minimizing:animate:", double, 0.25, U8,
	     1, U8, 1);
	MV1(tile, "setAnimateWindow:", U8, 1);
	CHECK(mt_tile_beg_anim == 0 && mt_tile_anim == 0 && min_pend() == 1);
	CHECK(min_svc() == 1 && mt_upd_calls == 1);
	CHECK(strstr(min_stat(), "rendered=380,9,412,41"));
	mt_tile_mm = 0;
	MV(tile, "endMinMax");
	CHECK(min_pend() == 0);

	/* DOCKWindowTile maximize miss: keeps animateWindow=1 for endMinMax,
	 * skips updateTransition, and mkd_minimize_service reaps pending
	 * even if endMinMax is skipped. */
	mt_tile_anim = 0;
	MV1(tile, "setAnimateWindow:", U8, 1);
	CHECK(mt_tile_anim == 1);
	mt_tile_mm = 1;
	MSG3(void, tile, "beginMinMax:minimizing:animate:", double, 0.25, U8,
	     0, U8, 1);
	CHECK(mt_tile_anim == 1 && mt_tile_beg_anim == 0 && min_pend() == 1);
	CHECK(min_svc() == 1 && mt_upd_calls == 1);
	CHECK(min_svc() == 1 && mt_upd_calls == 1);
	mt_tile_mm = 0;
	CHECK(min_svc() == 1 && min_pend() == 0);

	MV(tile, "release");
	MV(nat, "release");
	MV(ml, "release");
	CHECK(!min_stop());
	CHECK(!min_act());
	CHECK(dlclose(dl) == 0);
	test_rmtree(dir);

	CFRunLoopStop(mt_rl);
	pthread_join(th, NULL);
	CFRelease(mt_rl);
	CFRelease(host);
}

static void
test_background_detach_and_dispose(void)
{
	static const char *const names[4] = { "material", "shadow", "rim",
	                                      "capture" };
	id parent = MID(CLS("CALayer"), "layer"), rep, root, rdel, rm, cd;
	id layers[5];
	unsigned i;

	for (i = 0; i < 5; i++) {
		layers[i] = MID(CLS("CALayer"), "layer");
		MV1(layers[i], "setHidden:", BOOL, (BOOL)(i % 2));
		MV1(parent, "addSublayer:", id, layers[i]);
	}
	for (i = 0; i < 5; i++) {
		mkd_background_detach(i, (void *)layers[i]);
		mkd_background_detach(i, (void *)layers[i]);
	}
	CHECK(!mkd_count(MID(parent, "sublayers")) &&
	      mkd_background_detached());
	mkd_background_restore();
	CHECK(mkd_count(MID(parent, "sublayers")) == 5);
	for (i = 0; i < 5; i++)
		CHECK(mkd_at(MID(parent, "sublayers"), i) == layers[i] &&
		      MSG(BOOL, layers[i], "isHidden") == (BOOL)(i % 2));
	mkd_background_detach(0, (void *)layers[0]);
	rep = MID(CLS("CALayer"), "layer");
	MV2(parent, "insertSublayer:atIndex:", id, rep, unsigned, 0);
	mkd_background_detach(0, (void *)rep);
	mkd_background_restore();
	CHECK(mkd_at(MID(parent, "sublayers"), 0) == rep &&
	      !MID(layers[0], "superlayer"));
	mkd_background_restore();

	root = MID(CLS("CALayer"), "layer");
	rdel = MID(CLS("NSObject"), "new");
	rm = MID(CLS("CALayer"), "layer");
	cd = MID(CLS("NSObject"), "new");
	MV1(root, "setFrame:", CGRect, CGRectMake(0, 0, 320, 48));
	MV1(root, "setDelegate:", id, rdel);
	MV1(root, "setMask:", id, rm);
	CHECK(!mkd_background_sublayers_empty((void *)root));
	for (i = 0; i < 4; i++) {
		id c = MID(CLS("CALayer"), "layer");
		id n = MID(CLS("CALayer"), "layer");
		id m = MID(CLS("CALayer"), "layer");
		MV1(c, "setName:", id, STR(names[i]));
		MV1(c, "setDelegate:", id, cd);
		MV1(c, "setMask:", id, m);
		MV1(c, "addSublayer:", id, n);
		MV1(root, "addSublayer:", id, c);
	}
	CHECK(mkd_count(MID(root, "sublayers")) == 4);
	mkd_background_dispose_sublayers((void *)root);
	MV(CLS("CATransaction"), "flush");
	CHECK(mkd_background_sublayers_empty((void *)root) &&
	      MID(root, "delegate") == rdel && !MID(root, "mask"));
	MV(cd, "release");
	MV(rdel, "release");
}

int
main(void)
{
	static const uint32_t code[6] = { 0xa9bf7bfdu, 0x910003fdu,
	                                  0x94000003u, 0xa8c17bfdu,
	                                  0xd65f03c0u, 0xd61f0020u };
	static const struct {
		long ori;
		CGRect f, h;
	} oris[2] = { { 1L,
	                { { -5.0, 0.0 }, { 600.0, 64.0 } },
	                { { -10.0, 0.0 }, { 605.0, 64.0 } } },
	              { 2L,
		        { { 5.0, 0.0 }, { 600.0, 64.0 } },
		        { { 5.0, 0.0 }, { 605.0, 64.0 } } } };
	static const char *const trigs[7] = {
		"materialStyleChanged",     "borderStyleChanged",
		"floorScaleFactorChanged",  "floorDisplayReconfigured",
		"forceFloorLayout",         "activateFloor",
		"maximumHDRHeadroomChanged"
	};
	void *pool = objc_autoreleasePoolPush(), *in;
	char err[256] = "";
	id subs;
	size_t i;

	sw_ops = (struct mkd_floor_swift_ops){ &empty_sent, test_bridge_rel,
	                                        test_objc_rel };
	tramp = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	             MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(tramp != MAP_FAILED);
	memcpy(tramp, code, sizeof(code));
	CHECK(!mprotect(tramp, vm_page_size, PROT_READ | PROT_EXEC));
	sys_icache_invalidate(tramp, vm_page_size);
	tramp_fn = (void (*)(id, uintptr_t))ptrauth_sign_unauthenticated(
		(void *)tramp, ptrauth_key_function_pointer, 0);
	prod_tgt = (uintptr_t)ptrauth_strip((void *)native_glass_produce,
	                                    ptrauth_key_function_pointer);
	register_mock_classes();

	CHECK(mkd_floor_producer_gate_dock(err, sizeof(err)) && err[0] &&
	      !mkd_floor_producer_gated());
	in = objc_autoreleasePoolPush();
	MV1(mock_bar, "setFloorFrame:", CGRect, bar_frame);
	MV(CLS("CATransaction"), "flush");
	CHECK(p_calls == 1 && sub_live == 9 &&
	      mkd_count(MID(mock_root, "sublayers")) == 4 &&
	      CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
	                        CGRectMake(0.0, -10.0, 520.0, 69.0)));
	objc_autoreleasePoolPop(in);

	in = objc_autoreleasePoolPush();
	run_ok("set", "build/assets/panel", "native floor production retired");
	objc_autoreleasePoolPop(in);
	CHECK(mkd_floor_producer_gated() && tramp[2] == 0xd503201fu &&
	      p_calls == 1 && !sub_live && sub_deal == 9 && b_rels >= 2 &&
	      o_rels >= 2 && !mkd_count(MID(mock_root, "sublayers")) &&
	      !MID(mock_root, "superlayer"));
	subs = MID(mock_floor, "sublayers");
	CHECK(mkd_count(subs) == 3 && mkd_at(subs, 0) == state.layer &&
	      mkd_at(subs, 1) == mock_hit && mkd_at(subs, 2) == mock_sep);

	MV1(mock_bar, "setFloorFrame:", CGRect,
	    CGRectMake(80.0, 0.0, 600.0, 64.0));
	CHECK(CGRectEqualToRect(state.frame,
	                        CGRectMake(0.0, -5.0, 600.0, 64.0)) &&
	      CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
	                        CGRectMake(0.0, -10.0, 600.0, 69.0)));
	for (i = 0; i < 2; i++) {
		MV1(mock_bar, "setFloorOrientation:", long, oris[i].ori);
		CHECK(state.orientation == oris[i].ori &&
		      CGRectEqualToRect(state.frame, oris[i].f) &&
		      CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
		                        oris[i].h));
	}
	MV1(mock_bar, "setFloorOrientation:", long, 0L);
	MV1(mock_bar, "appearanceDidChange:", id, nil);
	for (i = 0; i < 7; i++)
		MSG_SEL(void, mock_bar, sel_registerName(trigs[i]));
	MV2(mock_bar, "iconAppearanceDidChange:glassOnlyNeedsToChange:", id,
	    nil, BOOL, YES);
	CHECK(p_calls == 1 && !sub_live && lay_calls >= 14 && app_calls == 1 &&
	      mat_calls == 1 && brd_calls == 1 && sc_calls == 1 &&
	      dsp_calls == 1 && hdr_calls == 1 && ic_calls == 1);

	run_ok("test-layout", "build/assets/panel",
	       "zero native floor production");
	CHECK(p_calls == 1 && !sub_live);
	check_neg();
	run_ok("verify", "build/assets/panel", NULL);
	run_ok("restore", "build/assets/panel",
	       "original Dock background restored");
	CHECK(!mkd_floor_producer_gated() && !hooks_active(0) &&
	      tramp[2] == 0x94000003u && p_calls == 2 && sub_live == 9);
	subs = MID(mock_floor, "sublayers");
	CHECK(mkd_count(subs) == 3 && mkd_at(subs, 0) == mock_hit &&
	      mkd_at(subs, 1) == mock_root && mkd_at(subs, 2) == mock_sep &&
	      mkd_count(MID(mock_root, "sublayers")) == 4);

	MV1(mock_bar, "setFloorFrame:", CGRect,
	    CGRectMake(60.0, 0.0, 540.0, 64.0));
	CHECK(p_calls == 3 && ready_to_unload() &&
	      !munmap(tramp, vm_page_size));
	check_minimize_target();
	test_background_detach_and_dispose();
	objc_autoreleasePoolPop(pool);
	puts("PASS: Dock floor production retired, native layers disposed, "
	     "geometry preserved and clean restore rebuilt stock glass");
	return 0;
}
