#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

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

struct mak4_floor_swift_ops;
static int test_gate_dock(char *, size_t);
static int test_ctrl_dispose(void *, void *,
                             const struct mak4_floor_swift_ops *, char *,
                             size_t);
static int test_ctrl_disposed(void *, void *,
                              const struct mak4_floor_swift_ops *, char *,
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

#define mak4_floor_producer_gate_dock test_gate_dock
#define mak4_floor_controller_dispose test_ctrl_dispose
#define mak4_floor_controller_disposed test_ctrl_disposed
#include "../src/dock/background.c"
#undef mak4_floor_producer_gate_dock
#undef mak4_floor_controller_dispose
#undef mak4_floor_controller_disposed

int mak4_floor_producer_gate_dock(char *, size_t);
int mak4_floor_controller_dispose(void *, void *,
                                  const struct mak4_floor_swift_ops *, char *,
                                  size_t);
int mak4_floor_controller_disposed(void *, void *,
                                   const struct mak4_floor_swift_ops *, char *,
                                   size_t);

static struct mak4_floor_swift_ops sw_ops;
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
	return mak4_floor_producer_gate_site(tramp + 2, 0x94000003u, err, sz);
}
static int
test_ctrl_dispose(void *c, void *rl, const struct mak4_floor_swift_ops *o UN,
                  char *err, size_t sz)
{
	return mak4_floor_controller_dispose(c, rl, &sw_ops, err, sz);
}
static int
test_ctrl_disposed(void *c, void *rl, const struct mak4_floor_swift_ops *o UN,
                   char *err, size_t sz)
{
	return mak4_floor_controller_disposed(c, rl, &sw_ops, err, sz);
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
Method
dock_method(Class c, const char *n, const char *e)
{
	Method m = c ? class_getInstanceMethod(c, sel_registerName(n)) : NULL;

	return m && !strcmp(method_getTypeEncoding(m), e) ? m : NULL;
}
id
dock_bar_retain(void)
{
	return mock_bar ? MID(mock_bar, "retain") : nil;
}

Z0(int, dock_frames_retired)
Z0(unsigned long, dock_frames_held)
Z0(unsigned long, dock_frames_serviced)
Z0(unsigned long, dock_frames_refused)
Z0(unsigned long, dock_frames_tiles)
Z0(unsigned long, dock_frames_regions)
Z0(unsigned long, dock_frames_rectangles)
Z0(int, mak4_minimize_active)
Z0(int, mak4_dock_server_away)
Z0(int, mak4_menubar_fade_active)
Z0(int, mak4_menubar_fade_install)
Z0(const char *, mak4_menubar_fade_error)
V0(dock_frames_restore)
V0(mak4_dock_server_release)
V0(mak4_menubar_fade_restore)
int
dock_frames_retire(const char **e UN)
{
	return 0;
}
void
mak4_dock_server_on_return(void (*h)(void) UN)
{
}
void
mak4_menubar_fade_stats(struct mak4_menubar_fade_stats *o)
{
	memset(o, 0, sizeof(*o));
}
const char *
mak4_minimize_status(void)
{
	return "inactive";
}
int
mak4_dock_server_handoff(const char *s UN, char *o UN, size_t sz UN)
{
	return 0;
}
void
mak4_dock_server_status(char *o, size_t sz)
{
	if (o && sz)
		o[0] = '\0';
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
		ch = NEW(CLS("MAK4NativeFloorSublayer"));
		el = NEW(CLS("MAK4NativeFloorSublayer"));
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
	mobj = NEW(CLS("MAK4NativeFloorSublayer"));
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
	MV2(d, "setObject:forKey:", id, mak4_integer(1), id, STR("id"));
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
	     b_m[12] = {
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
		       (IMP)bar_trig, "v28@0:8@16B24" }
	     };
	Class lc = K("CALayer"), ns = K("NSObject"), vc, gc, fc, tc, bc;
	id sr, tl;
	void *ep = &empty_sent;
	uintptr_t one = 1;

	reg_class(lc, "MAK4NativeFloorSublayer", NULL, 0, s_m, 1);
	vc = reg_class(ns, "MAK4TestDLView", v_iv, 2, NULL, 0);
	gc = reg_class(ns, "MAK4TestGlassController", g_iv, 5, NULL, 0);
	fc = reg_class(lc, "_TtC8DockCore16ModernFloorLayer", f_iv, 5, NULL,
	               0);
	tc = reg_class(ns, "DOCKDesktopTile", t_iv, 1, t_m, 1);
	reg_class(ns, "DOCKInstallTransaction", NULL, 0, tx_m, 2);
	bc = reg_class(ns, "DockBar", b_iv, 1, b_m, 12);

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
	struct mak4_port_buf buf = { NULL, 0, 0 };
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

	sw_ops = (struct mak4_floor_swift_ops){ &empty_sent, test_bridge_rel,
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

	CHECK(mak4_floor_producer_gate_dock(err, sizeof(err)) && err[0] &&
	      !mak4_floor_producer_gated());
	in = objc_autoreleasePoolPush();
	MV1(mock_bar, "setFloorFrame:", CGRect, bar_frame);
	MV(CLS("CATransaction"), "flush");
	CHECK(p_calls == 1 && sub_live == 9 &&
	      mak4_count(MID(mock_root, "sublayers")) == 4 &&
	      CGRectEqualToRect(MSG(CGRect, mock_hit, "frame"),
	                        CGRectMake(0.0, -10.0, 520.0, 69.0)));
	objc_autoreleasePoolPop(in);

	in = objc_autoreleasePoolPush();
	run_ok("set", "assets/panel", "native floor production retired");
	objc_autoreleasePoolPop(in);
	CHECK(mak4_floor_producer_gated() && tramp[2] == 0xd503201fu &&
	      p_calls == 1 && !sub_live && sub_deal == 9 && b_rels >= 2 &&
	      o_rels >= 2 && !mak4_count(MID(mock_root, "sublayers")) &&
	      !MID(mock_root, "superlayer"));
	subs = MID(mock_floor, "sublayers");
	CHECK(mak4_count(subs) == 3 && mak4_at(subs, 0) == state.layer &&
	      mak4_at(subs, 1) == mock_hit && mak4_at(subs, 2) == mock_sep);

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
		MV(mock_bar, trigs[i]);
	MV2(mock_bar, "iconAppearanceDidChange:glassOnlyNeedsToChange:", id,
	    nil, BOOL, YES);
	CHECK(p_calls == 1 && !sub_live && lay_calls >= 14 && app_calls == 1 &&
	      mat_calls == 1 && brd_calls == 1 && sc_calls == 1 &&
	      dsp_calls == 1 && hdr_calls == 1 && ic_calls == 1);

	run_ok("test-layout", "assets/panel", "zero native floor production");
	CHECK(p_calls == 1 && !sub_live);
	check_neg();
	run_ok("verify", "assets/panel", NULL);
	run_ok("restore", "assets/panel", "original Dock background restored");
	CHECK(!mak4_floor_producer_gated() && !hooks_active(0) &&
	      tramp[2] == 0x94000003u && p_calls == 2 && sub_live == 9);
	subs = MID(mock_floor, "sublayers");
	CHECK(mak4_count(subs) == 3 && mak4_at(subs, 0) == mock_hit &&
	      mak4_at(subs, 1) == mock_root && mak4_at(subs, 2) == mock_sep &&
	      mak4_count(MID(mock_root, "sublayers")) == 4);

	MV1(mock_bar, "setFloorFrame:", CGRect,
	    CGRectMake(60.0, 0.0, 540.0, 64.0));
	CHECK(p_calls == 3 && ready_to_unload() &&
	      !munmap(tramp, vm_page_size));
	objc_autoreleasePoolPop(pool);
	puts("PASS: Dock floor production retired, native layers disposed, "
	     "geometry preserved and clean restore rebuilt stock glass");
	return 0;
}
