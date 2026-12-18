/* Offscreen formal proof for src/dock/retire.c (zero live Dock/desktop touch).
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libproc.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "helpers.h"

/* Isolate external symbols before including src/dock/retire.c so this TU
 * links cleanly both standalone and inside MKD_DOCK_CONTRACTS_SUITE. */
static int dr_minimize_start(id bar, const char **err);
static int dr_minimize_stop(void);
static int dr_minimize_active(void);
static unsigned dr_minimize_pending(void);
static unsigned dr_minimize_service(void);
static void **dr_import_find_slot(void *target);
static kern_return_t dr_import_redirect(void **slot, void *rep,
                                        void **saved_out);
static kern_return_t dr_import_write(void **slot, void *val);
static void *dr_dlsym(void *handle, const char *sym);
static int dr_proc_listallpids(void *buf, int bufsize);
static void dr_dispatch_after_f(dispatch_time_t when, dispatch_queue_t q,
                                void *ctx, dispatch_function_t work);

#define mkd_minimize_start dr_minimize_start
#define mkd_minimize_stop dr_minimize_stop
#define mkd_minimize_active dr_minimize_active
#define mkd_minimize_pending dr_minimize_pending
#define mkd_minimize_service dr_minimize_service
#define import_page_find_slot dr_import_find_slot
#define import_page_redirect dr_import_redirect
#define import_page_write dr_import_write
#define dlsym dr_dlsym
#define proc_listallpids dr_proc_listallpids
#define dispatch_after_f dr_dispatch_after_f
#include "../src/dock/retire.c"
#undef mkd_minimize_start
#undef mkd_minimize_stop
#undef mkd_minimize_active
#undef mkd_minimize_pending
#undef mkd_minimize_service
#undef import_page_find_slot
#undef import_page_redirect
#undef import_page_write
#undef dlsym
#undef proc_listallpids
#undef dispatch_after_f

struct dr_ivspec {
	const char *n;
	size_t sz;
	uint8_t al;
	const char *e;
};
struct dr_mspec {
	const char *n;
	IMP imp;
	const char *e;
};

/* Mock state */
static int dr_min_act, dr_min_start_calls, dr_min_stop_calls;
static unsigned dr_min_pend_val, dr_min_svc_ret, dr_min_svc_calls;
static int dr_fail_newereg, dr_fail_imp_idx = -1, dr_fail_getm;
static int dr_fail_reg_call, dr_fail_pub_call;

static void *dr_import_slots[4];
static void *dr_import_origs[4];
static U32 dr_conn_id = 0x1357u;
static U32 dr_getm_val = 0x76543210u | SMASK;
static CGRect dr_dock_rect = { { 100.0, 900.0 }, { 800.0, 64.0 } };
static int dr_dock_rsn = 1, dr_dock_ori = 2;

static unsigned dr_reg_calls, dr_monly_calls, dr_pub_calls, dr_bcast_calls;
static unsigned dr_ord_calls, dr_ereg_allocs, dr_ereg_rels;
static U32 dr_last_reg_cid, dr_last_reg_mask, dr_last_monly_mask;
static void *dr_last_reg_ptr;
static CGRect dr_last_pub_rect;
static int dr_last_pub_rsn, dr_last_pub_ori;
static U32 dr_last_bcast_code, dr_last_bcast_sz;
static int dr_last_ord_op;
static U32 dr_last_ord_wid;

static const void *dr_ls_apptype_val = (const void *)0x1111;
static const void *dr_ls_fgtype_val = (const void *)0x2222;
static CFStringRef dr_ls_dname_val;
static CFStringRef dr_ls_bpath_val;

static id dr_bar, dr_win, dr_floor, dr_disp, dr_space, dr_bg, dr_q, dr_th;
static id dr_tiles_arr, dr_del_arr, dr_free_arr, dr_mini_arr, dr_wincopy;
static id dr_dragwin, dr_lbl, dr_tile0, dr_reg_obj, dr_reg_obj2;
static CFMutableSetRef dr_guids;
static U8 dr_q_empty = 1, dr_need_upd, dr_bar_shown;
static unsigned dr_q_perf_calls, dr_q_post_calls, dr_gc_calls;
static unsigned dr_orig_anim_upd_calls, dr_orig_svc_calls, dr_wakeup_calls;
static unsigned dr_bg_setmask_calls;
static U32 dr_bg_last_mask;

static int
dr_minimize_start(id bar UN, const char **err UN)
{
	dr_min_start_calls++;
	dr_min_act = 1;
	return 0;
}

static int
dr_minimize_stop(void)
{
	dr_min_stop_calls++;
	dr_min_act = 0;
	return 0;
}

static int
dr_minimize_active(void)
{
	return dr_min_act;
}

static unsigned
dr_minimize_pending(void)
{
	return dr_min_pend_val;
}

static unsigned
dr_minimize_service(void)
{
	dr_min_svc_calls++;
	return dr_min_svc_ret;
}

static U32
mock_cgs_conn(void)
{
	return dr_conn_id;
}

static int
mock_cgs_reg(U32 cid, U32 mask, void *reg)
{
	dr_reg_calls++;
	dr_last_reg_cid = cid;
	dr_last_reg_mask = mask;
	dr_last_reg_ptr = reg;
	if (dr_fail_reg_call && --dr_fail_reg_call == 0)
		return -1;
	return 0;
}

static int
mock_cgs_monly(U32 cid, U32 mask)
{
	(void)cid;
	dr_monly_calls++;
	dr_last_monly_mask = mask;
	return 0;
}

static int
mock_sls_pub(U32 cid, CGRect r, int rsn, int ori)
{
	(void)cid;
	dr_pub_calls++;
	dr_last_pub_rect = r;
	dr_last_pub_rsn = rsn;
	dr_last_pub_ori = ori;
	if (dr_fail_pub_call) {
		dr_fail_pub_call = 0;
		return -1;
	}
	return 0;
}

static int
mock_cgs_bcast(U32 code, const void *d, U32 sz)
{
	(void)d;
	dr_bcast_calls++;
	dr_last_bcast_code = code;
	dr_last_bcast_sz = sz;
	return 0;
}

static int
mock_cgs_ord(U32 cid UN, U32 wid, int op, U32 rel UN)
{
	dr_ord_calls++;
	dr_last_ord_wid = wid;
	dr_last_ord_op = op;
	return 0;
}

static int
mock_cgs_getm(U32 cid UN, U32 *out)
{
	if (dr_fail_getm)
		return -1;
	*out = dr_getm_val;
	return 0;
}

static int
mock_cgs_ordin(U32 cid UN, U32 wid UN, U8 *out)
{
	*out = 1;
	return 0;
}

static int
mock_cgs_newereg(void **out)
{
	if (dr_fail_newereg)
		return -1;
	*out = (void *)CFDataCreate(NULL, (const UInt8 *)"E", 1);
	CHECK(*out);
	dr_ereg_allocs++;
	return 0;
}

static int
mock_cgs_relreg(void *r)
{
	if (r) {
		CFRelease(r);
		dr_ereg_rels++;
	}
	return 0;
}

static CFArrayRef
mock_ls_runapps(int ses UN, CFIndex cnt UN, const void **ks UN,
                const void **vs UN)
{
	return CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
}

static U8
mock_ls_asnparts(CFTypeRef a UN, unsigned *hi, unsigned *lo)
{
	*hi = 0;
	*lo = 1;
	return 1;
}

static CFDictionaryRef
mock_ls_appinfo(int ses UN, CFTypeRef a UN, CFTypeRef ks UN)
{
	return NULL;
}

static void
mock_sls_trust(U32 wid UN, int t UN)
{
}

static int
mock_cgs_setwprop(U32 cid UN, U32 wid UN, CFStringRef k UN, CFTypeRef v UN)
{
	return 0;
}

static void
mock_sls_getdock(U32 cid UN, CGRect *r, int *rsn, int *ori)
{
	*r = dr_dock_rect;
	*rsn = dr_dock_rsn;
	*ori = dr_dock_ori;
}

static void **
dr_import_find_slot(void *target)
{
	unsigned i;

	for (i = 0; i < 4; i++)
		if (dr_import_origs[i] == target)
			return &dr_import_slots[i];
	return NULL;
}

static kern_return_t
dr_import_redirect(void **slot, void *rep, void **saved_out)
{
	ptrdiff_t idx = slot - dr_import_slots;

	CHECK(idx >= 0 && idx < 4);
	if (dr_fail_imp_idx == (int)idx)
		return KERN_PROTECTION_FAILURE;
	if (saved_out)
		*saved_out = *slot;
	*slot = rep;
	return KERN_SUCCESS;
}

static kern_return_t
dr_import_write(void **slot, void *val)
{
	ptrdiff_t idx = slot - dr_import_slots;

	CHECK(idx >= 0 && idx < 4);
	*slot = val;
	return KERN_SUCCESS;
}

static void *
dr_dlsym(void *handle UN, const char *sym)
{
	static const struct {
		const char *n;
		void *p;
	} tbl[] = {
		{ "CGSSetBackgroundEventMaskAndShape", (void *)mock_cgs_reg },
		{ "CGSSetBackgroundEventMask", (void *)mock_cgs_monly },
		{ "SLSSetDockRectWithOrientation", (void *)mock_sls_pub },
		{ "CGSPostBroadcastNotification", (void *)mock_cgs_bcast },
		{ "CGSMainConnectionID", (void *)mock_cgs_conn },
		{ "CGSOrderWindow", (void *)mock_cgs_ord },
		{ "CGSGetBackgroundEventMask", (void *)mock_cgs_getm },
		{ "CGSWindowIsOrderedIn", (void *)mock_cgs_ordin },
		{ "CGSNewEmptyRegion", (void *)mock_cgs_newereg },
		{ "CGSReleaseRegion", (void *)mock_cgs_relreg },
		{ "_LSCopyMatchingApplicationsWithItems",
		  (void *)mock_ls_runapps },
		{ "_LSASNExtractHighAndLowParts", (void *)mock_ls_asnparts },
		{ "_kLSApplicationTypeKey", (void *)&dr_ls_apptype_val },
		{ "_kLSApplicationForegroundTypeKey",
		  (void *)&dr_ls_fgtype_val },
		{ "_LSCopyApplicationInformation", (void *)mock_ls_appinfo },
		{ "_kLSDisplayNameKey", (void *)&dr_ls_dname_val },
		{ "_kLSBundlePathKey", (void *)&dr_ls_bpath_val },
		{ "SLSWindowSetTrustedForObscuring", (void *)mock_sls_trust },
		{ "CGSSetWindowProperty", (void *)mock_cgs_setwprop },
		{ "SLSGetDockRectWithOrientation", (void *)mock_sls_getdock }
	};
	size_t i;

	for (i = 0; i < TEST_LEN(tbl); i++)
		if (!strcmp(sym, tbl[i].n))
			return tbl[i].p;
	return NULL;
}

static int
dr_proc_listallpids(void *buf UN, int bufsize UN)
{
	return 0;
}

static void
dr_dispatch_after_f(dispatch_time_t when UN, dispatch_queue_t q UN,
                    void *ctx UN, dispatch_function_t work UN)
{
	dispatch_group_leave(mkd_calls());
}

/* Mock ObjC methods */
static void
m_noop(id s UN, SEL c UN)
{
}

static id
m_nil(id s UN, SEL c UN)
{
	return nil;
}

static id
m_self(id s, SEL c UN)
{
	return s;
}

static U8
m_u8_zero(id s UN, SEL c UN)
{
	return 0;
}

static int64_t
m_i64_zero(id s UN, SEL c UN)
{
	return 0;
}

static U64
m_u64_arg(id s UN, SEL c UN, U64 a)
{
	return a;
}

static CGRect
m_rect_zero(id s UN, SEL c UN)
{
	return CGRectZero;
}

static id
m_tile_dock(id s UN, SEL c UN)
{
	return dr_bar;
}

static id
m_tx_contents(id s UN, SEL c UN)
{
	id a = MID(CLS("NSMutableArray"), "array");
	id d = MID(CLS("NSMutableDictionary"), "dictionary");

	MV2(d, "setObject:forKey:", id, mkd_integer(1), id, STR("id"));
	MV1(a, "addObject:", id, d);
	return a;
}

static id
m_tx_tile_id(id s UN, SEL c UN, int ident)
{
	return ident == 1 ? dr_tile0 : nil;
}

static id
m_th_delegate(id s UN, SEL c UN)
{
	return dr_bar;
}

static void
m_th_wakeup(id s UN, SEL c UN)
{
	dr_wakeup_calls++;
}

static U8
m_q_empty(id s UN, SEL c UN)
{
	return dr_q_empty;
}

static void
m_q_perf(id s UN, SEL c UN, struct fctx *ctx UN)
{
	dr_q_perf_calls++;
}

static void
m_q_post(id s UN, SEL c UN)
{
	dr_q_post_calls++;
}

static U32
m_win_wid(id s UN, SEL c UN)
{
	return 42u;
}

static id
m_win_layer(id s UN, SEL c UN)
{
	return MID(CLS("CALayer"), "layer");
}

static id
m_win_init(id s, SEL c UN, CGRect f UN, U32 cn UN, U32 d UN, U64 t UN,
           int lv UN)
{
	return s;
}

static CGRect
m_disp_bounds(id s UN, SEL c UN)
{
	return CGRectMake(0, 0, 1512, 982);
}

static U32
m_disp_id(id s UN, SEL c UN)
{
	return 1u;
}

static void
m_bg_setmask(id s UN, SEL c UN, U32 mask)
{
	dr_bg_setmask_calls++;
	dr_bg_last_mask = mask;
	((reg_f)dr_import_slots[0])(dr_conn_id, mask, (void *)dr_reg_obj);
}

static id
m_bar_window(id s, SEL c UN)
{
	id w = nil;
	Ivar iv = class_getInstanceVariable(object_getClass(s), "window");

	memcpy(&w, (const char *)s + ivar_getOffset(iv), sizeof(w));
	return w;
}

static id
m_bar_wincopy(id s UN, SEL c UN)
{
	return dr_wincopy;
}

static void
m_bar_setwincopy(id s UN, SEL c UN, id v)
{
	dr_wincopy = v;
}

static id
m_bar_dragwin(id s UN, SEL c UN)
{
	return dr_dragwin;
}

static void
m_bar_setdragwin(id s UN, SEL c UN, id v)
{
	dr_dragwin = v;
}

static id
m_bar_disp(id s UN, SEL c UN)
{
	return dr_disp;
}

static id
m_bar_space(id s UN, SEL c UN)
{
	return dr_space;
}

static id
m_bar_bg(id s UN, SEL c UN)
{
	return dr_bg;
}

static id
m_bar_lbl(id s UN, SEL c UN)
{
	return dr_lbl;
}

static id
m_bar_tiles(id s UN, SEL c UN)
{
	return dr_tiles_arr;
}

static id
m_bar_del(id s UN, SEL c UN)
{
	return dr_del_arr;
}

static id
m_bar_free(id s UN, SEL c UN)
{
	return dr_free_arr;
}

static id
m_bar_mini(id s UN, SEL c UN)
{
	return dr_mini_arr;
}

static void
m_bar_rm_idx(id s UN, SEL c UN, id idxs UN, id rsn UN)
{
	MV(dr_tiles_arr, "removeAllObjects");
}

static id
m_bar_th(id s UN, SEL c UN)
{
	return dr_th;
}

static void
m_bar_evq(id s UN, SEL c UN, void (^blk)(id))
{
	blk(dr_q);
}

static void
m_bar_gc(id s UN, SEL c UN)
{
	dr_gc_calls++;
}

static void
m_bar_setneed(id s UN, SEL c UN, U8 v)
{
	dr_need_upd = v;
}

static void
m_bar_setshown(id s UN, SEL c UN, U8 v)
{
	dr_bar_shown = v;
}

static CFTypeRef
m_bar_guids(id s UN, SEL c UN)
{
	return dr_guids;
}

static U8
m_bar_anim_upd(id s UN, SEL c UN, double t UN, void *ctx UN)
{
	dr_orig_anim_upd_calls++;
	return 1;
}

static U8
m_bar_svc(id s UN, SEL c UN, void *ctx UN, U8 *sh UN, void *tx UN)
{
	dr_orig_svc_calls++;
	return 1;
}

static Class
dr_ensure_class(Class sup, const char *name, const struct dr_ivspec *ivs,
                size_t ni, const struct dr_mspec *ms, size_t nm)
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

static void
dr_add_methods(Class cls, const struct dr_mspec *ms, size_t nm)
{
	size_t i;

	for (i = 0; i < nm; i++)
		class_replaceMethod(cls, sel_registerName(ms[i].n), ms[i].imp,
		                    ms[i].e);
}

static void
dr_register_mocks(void)
{
	static const struct dr_ivspec bar_ivs[4] = {
		{ "floorLayer", sizeof(id), 3, "@" },
		{ "fLastBarRect", sizeof(CGRect), 3, ERECT },
		{ "barOrientation", sizeof(int64_t), 3, "q" },
		{ "window", sizeof(id), 3, "@" }
	};
	static const struct dr_ivspec tile_ivs[3] = {
		{ "_rect", sizeof(id), 3,
		  "@\"DockFloatRectAnimatedProperty\"" },
		{ "_globalBounds", sizeof(CGRect), 3, ERECT },
		{ "_layer", sizeof(id), 3, "@" }
	};
	static const struct dr_ivspec sw_ivs[1] = { { "_processes", sizeof(id),
	                                              3, "@" } };
	static const struct dr_mspec tile_ms[2] = {
		{ "dock", (IMP)m_tile_dock, EO },
		{ "setGlobalFrame:", (IMP)m_noop, "v32@0:8{FloatRect=ffff}16" }
	};
	static const struct dr_mspec tx_ms[2] = {
		{ "dockContents", (IMP)m_tx_contents, EO },
		{ "tileForIdentifer:", (IMP)m_tx_tile_id, "@20@0:8i16" }
	};
	static const struct dr_mspec th_ms[2] = {
		{ "delegate", (IMP)m_th_delegate, EO },
		{ "wakeup", (IMP)m_th_wakeup, EV }
	};
	static const struct dr_mspec q_ms[3] = {
		{ "isEmpty", (IMP)m_q_empty, "B16@0:8" },
		{ "performWithContext:", (IMP)m_q_perf, "v24@0:8^{?=BI}16" },
		{ "performPostUpdateBlocks", (IMP)m_q_post, EV }
	};
	static const struct dr_mspec win_ms[3] = {
		{ "wid", (IMP)m_win_wid, "I16@0:8" },
		{ "layer", (IMP)m_win_layer, EO },
		{ "initWithFrame:connection:display:tags:level:",
		  (IMP)m_win_init, "@68@0:8" ERECT "16I48I52Q56i64" }
	};
	static const struct dr_mspec disp_ms[2] = {
		{ "screenBoundsIncludingMenuBar", (IMP)m_disp_bounds,
		  ERECT "16@0:8" },
		{ "identifier", (IMP)m_disp_id, "I16@0:8" }
	};
	static const struct dr_mspec sp_ms[2] = {
		{ "addWindow:usingConnection:", (IMP)m_noop, "v24@0:8I16I20" },
		{ "show", (IMP)m_noop, EV }
	};
	static const struct dr_mspec bg_ms[1] = {
		{ "setMaskWithCachedShape:", (IMP)m_bg_setmask, "v20@0:8I16" }
	};
	static const struct dr_mspec sep_ms[1] = {
		{ "initWithDock:", (IMP)m_self, "@24@0:8@16" }
	};
	static const struct dr_mspec sw_ms_list[3] = {
		{ "show:", (IMP)m_noop, EVB },
		{ "bezelIconList:handleKeyboardEvent:", (IMP)m_noop, EVOO },
		{ "_performAction", (IMP)m_noop, EV }
	};
	static const struct {
		const char *cls, *sel, *enc;
	} ref_cls[9] = {
		{ "DOCKFileTile", "initWithDock:psn:url:bookmark:",
		  "@48@0:8@16" EPSN "24@32@40" },
		{ "DOCKProcessTile", "initWithDock:psn:url:bookmark:name:",
		  "@56@0:8@16" EPSN "24@32@40@48" },
		{ "DOCKFolderTile",
		  "initWithDock:plist:GUID:isStatic:differentLocalization:"
		  "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
		  "@56@0:8@16@24I32B36B40B44B48B52" },
		{ "DOCKURLTile",
		  "initWithDock:url:label:GUID:", "@44@0:8@16@24@32I40" },
		{ "DOCKSpacerTile", "initWithDock:", "@24@0:8@16" },
		{ "DOCKSmartFolderTile",
		  "initWithDock:plist:", "@32@0:8@16@24" },
		{ "DOCKScreenSharingTile",
		  "initWithDock:plist:", "@32@0:8@16@24" },
		{ "DockWindowCopy", "initWithDock:", "@24@0:8@16" },
		{ "TileDragWindow", "initWithFrame:tile:display:press:",
		  "@80@0:8" ERECT "16@48@56{DOCKTilePress=dd}64" }
	};
	static const struct dr_mspec bar_ms_list[] = {
		{ "makeDirty", (IMP)m_noop, EV },
		{ "setFloorFrame:", (IMP)m_noop, "v48@0:8" ERECT "16" },
		{ "setFloorOrientation:", (IMP)m_noop, "v24@0:8q16" },
		{ "appearanceDidChange:", (IMP)m_noop, EVO },
		{ "materialStyleChanged", (IMP)m_noop, EV },
		{ "borderStyleChanged", (IMP)m_noop, EV },
		{ "floorScaleFactorChanged", (IMP)m_noop, EV },
		{ "floorDisplayReconfigured", (IMP)m_noop, EV },
		{ "forceFloorLayout", (IMP)m_noop, EV },
		{ "activateFloor", (IMP)m_noop, EV },
		{ "maximumHDRHeadroomChanged", (IMP)m_noop, EV },
		{ "iconAppearanceDidChange:glassOnlyNeedsToChange:",
		  (IMP)m_noop, "v28@0:8@16B24" },
		{ "floorFrame", (IMP)m_rect_zero, ERECT "16@0:8" },
		{ "setFloorGlobalSeparatorPosition:recentPosition:",
		  (IMP)m_noop, "v32@0:8d16d24" },
		{ "addFloorRecentSeparator", (IMP)m_noop, EV },
		{ "removeFloorRecentSeparator", (IMP)m_noop, EV },
		{ "insertFloorIntoSuperlayer:atIndex:", (IMP)m_noop,
		  "v32@0:8@16q24" },
		{ "trashTile", (IMP)m_nil, EO },
		{ "desktopTile", (IMP)m_nil, EO },
		{ "separatorTile", (IMP)m_nil, EO },
		{ "continuityTile", (IMP)m_nil, EO },
		{ "dummyTile", (IMP)m_nil, EO },
		{ "addTile:forReason:", (IMP)m_noop, EVOO },
		{ "insertTile:atIndex:forReason:", (IMP)m_noop, EVOQO },
		{ "replaceTileAtIndex:withTile:forReason:", (IMP)m_noop,
		  "v40@0:8q16@24@32" },
		{ "moveTileIdenticalTo:toIndex:forReason:", (IMP)m_noop,
		  EVOQO },
		{ "removeTileAtIndex:forReason:", (IMP)m_noop,
		  "v32@0:8q16@24" },
		{ "removeTilesAtIndexes:forReason:", (IMP)m_bar_rm_idx, EVOO },
		{ "removeTilesIdenticalTo:forReason:", (IMP)m_noop, EVOO },
		{ "addRecentSeparatorAtIndexIfNecessary:", (IMP)m_u64_arg,
		  "Q24@0:8Q16" },
		{ "updateDigTrackingRects", (IMP)m_noop, EV },
		{ "updateDigTrackingRectsDeferred", (IMP)m_noop, EV },
		{ "showAllWindowsWithTransaction:", (IMP)m_noop, EVPTR },
		{ "showAllWindowsIfNecessaryWithTransaction:", (IMP)m_noop,
		  EVPTR },
		{ "handleDockEventShowContinuityTile:", (IMP)m_noop,
		  "v24@0:8^{?=BI}16" },
		{ "window", (IMP)m_bar_window, EO },
		{ "windowCopy", (IMP)m_bar_wincopy, EO },
		{ "tileDragWindow", (IMP)m_bar_dragwin, EO },
		{ "display", (IMP)m_bar_disp, EO },
		{ "space", (IMP)m_bar_space, EO },
		{ "backgroundEventsController", (IMP)m_bar_bg, EO },
		{ "labelLayer", (IMP)m_bar_lbl, EO },
		{ "writeTimer", (IMP)m_nil, EO },
		{ "tiles", (IMP)m_bar_tiles, EO },
		{ "tilesToDelete", (IMP)m_bar_del, EO },
		{ "freeTiles", (IMP)m_bar_free, EO },
		{ "miniWindowTiles", (IMP)m_bar_mini, EO },
		{ "recentSeparatorTile", (IMP)m_nil, EO },
		{ "setTrashTile:", (IMP)m_noop, EVO },
		{ "setDesktopTile:", (IMP)m_noop, EVO },
		{ "setSeparatorTile:", (IMP)m_noop, EVO },
		{ "setContinuityTile:", (IMP)m_noop, EVO },
		{ "setDummyTile:", (IMP)m_noop, EVO },
		{ "setRecentSeparatorTile:", (IMP)m_noop, EVO },
		{ "setMenuTile:", (IMP)m_noop, EVO },
		{ "setRollTile:", (IMP)m_noop, EVO },
		{ "setCurrentDraggedTile:", (IMP)m_noop, EVO },
		{ "setCurrentSprungTile:", (IMP)m_noop, EVO },
		{ "setCurrentOverTile:", (IMP)m_noop, EVO },
		{ "setPressScaleTile:", (IMP)m_noop, EVO },
		{ "setExternalFishTile:", (IMP)m_noop, EVO },
		{ "setAppsDockletTile:", (IMP)m_noop, EVO },
		{ "setWindowCopy:", (IMP)m_bar_setwincopy, EVO },
		{ "setTileDragWindow:", (IMP)m_bar_setdragwin, EVO },
		{ "setWriteTimer:", (IMP)m_noop, EVO },
		{ "fTileGUIDS", (IMP)m_bar_guids, "^{__CFSet=}16@0:8" },
		{ "setFBarWindowShown:", (IMP)m_bar_setshown, EVB },
		{ "setFBarWindowNeedsToBeShown:", (IMP)m_noop, EVB },
		{ "showRecents", (IMP)m_u8_zero, "B16@0:8" },
		{ "showRecentCount", (IMP)m_i64_zero, "q16@0:8" },
		{ "createAppTileFromPlist:isStatic:differentLocalization:"
		  "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
		  (IMP)m_nil, "@44@0:8@16B24B28B32B36B40" },
		{ "createOtherTileFromPlist:isStatic:differentLocalization:"
		  "anyStaticsEver:",
		  (IMP)m_nil, "@36@0:8@16B24B28B32" },
		{ "addProcessForASN:separatorIndex:updateDirect:atLaunch:"
		  "isLocked:",
		  (IMP)m_u64_arg, "Q44@0:8@16Q24B32B36B40" },
		{ "animationThread", (IMP)m_bar_th, EO },
		{ "accessingLockedEventQueue:", (IMP)m_bar_evq,
		  "v24@0:8@?16" },
		{ "garbageCollectTilesToDelete", (IMP)m_bar_gc, EV },
		{ "setNeedUpdate:", (IMP)m_bar_setneed, EVB },
		{ "animationThreadUpdateAtTime:withContext:",
		  (IMP)m_bar_anim_upd, "B32@0:8d16^{?=BI}24" },
		{ "updateWithContext:showDockWindow:transaction:",
		  (IMP)m_bar_svc, "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32" }
	};
	Class ns = GC("NSObject"), cal = GC("CALayer"), bc, tc, wc, fc, dc, sc,
	      bgc, qc, thc;
	size_t i;

	tc = dr_ensure_class(ns, "Tile", tile_ivs, 3, tile_ms, 2);
	dr_ensure_class(ns, "DOCKInstallTransaction", NULL, 0, tx_ms, 2);
	thc = dr_ensure_class(ns, "DockAnimationThread", NULL, 0, th_ms, 2);
	qc = dr_ensure_class(ns, "DockEventQueue", NULL, 0, q_ms, 3);
	wc = dr_ensure_class(ns, "WALayerKitWindow", NULL, 0, win_ms, 3);
	fc = dr_ensure_class(cal, "DOCKFloorLayer", NULL, 0, NULL, 0);
	dc = dr_ensure_class(ns, "MKDRetireDisplay", NULL, 0, disp_ms, 2);
	sc = dr_ensure_class(ns, "MKDRetireSpace", NULL, 0, sp_ms, 2);
	bgc = dr_ensure_class(ns, "BackgroundEventsController", NULL, 0, bg_ms,
	                      1);
	dr_ensure_class(ns, "DOCKSeparatorTile", NULL, 0, sep_ms, 1);
	dr_ensure_class(ns, "ASAppSwitcher", sw_ivs, 1, sw_ms_list, 3);
	for (i = 0; i < 9; i++) {
		struct dr_mspec m = { ref_cls[i].sel, (IMP)m_self,
		                      ref_cls[i].enc };

		dr_ensure_class(ns, ref_cls[i].cls, NULL, 0, &m, 1);
	}
	bc = dr_ensure_class(ns, "DockBar", bar_ivs, 4, NULL, 0);
	dr_add_methods(bc, bar_ms_list, TEST_LEN(bar_ms_list));

	dr_tile0 = MID((id)tc, "new");
	dr_th = MID((id)thc, "new");
	dr_q = MID((id)qc, "new");
	dr_win = MID((id)wc, "new");
	dr_floor = MID((id)fc, "new");
	dr_disp = MID((id)dc, "new");
	dr_space = MID((id)sc, "new");
	dr_bg = MID((id)bgc, "new");
	dr_tiles_arr = MID(CLS("NSMutableArray"), "new");
	dr_del_arr = MID(CLS("NSMutableArray"), "new");
	dr_free_arr = MID(CLS("NSMutableArray"), "new");
	dr_mini_arr = MID(CLS("NSMutableArray"), "new");
	dr_guids = CFSetCreateMutable(NULL, 0, NULL);
	dr_reg_obj = MID((id)ns, "new");
	dr_reg_obj2 = MID((id)ns, "new");
	dr_ls_dname_val = CFSTR("DisplayName");
	dr_ls_bpath_val = CFSTR("BundlePath");

	dr_bar = MID((id)bc, "new");
	{
		Ivar fiv = class_getInstanceVariable(bc, "floorLayer");
		Ivar wiv = class_getInstanceVariable(bc, "window");
		Ivar riv = class_getInstanceVariable(bc, "fLastBarRect");
		Ivar oiv = class_getInstanceVariable(bc, "barOrientation");
		int64_t ori = 2;

		CHECK(fiv && wiv && riv && oiv);
		memcpy((char *)dr_bar + ivar_getOffset(fiv), &dr_floor,
		       sizeof(id));
		memcpy((char *)dr_bar + ivar_getOffset(wiv), &dr_win,
		       sizeof(id));
		memcpy((char *)dr_bar + ivar_getOffset(riv), &dr_dock_rect,
		       sizeof(CGRect));
		memcpy((char *)dr_bar + ivar_getOffset(oiv), &ori,
		       sizeof(ori));
	}
	MV1(dr_tiles_arr, "addObject:", id, dr_tile0);
}

static void
dr_reset_imports(void)
{
	dr_import_origs[0] = (void *)mock_cgs_reg;
	dr_import_origs[1] = (void *)mock_cgs_monly;
	dr_import_origs[2] = (void *)mock_sls_pub;
	dr_import_origs[3] = (void *)mock_cgs_bcast;
	memcpy(dr_import_slots, dr_import_origs, sizeof(dr_import_slots));
}

static void
dr_check_clean_rollback(const char *err)
{
	unsigned i;

	CHECK(err && err[0]);
	CHECK(!dock_frames_retired());
	CHECK(!dr_min_act);
	CHECK(!objc_getClass("MKDSwitcherTile"));
	CHECK(!fh[0].method && !fh[1].method);
	for (i = 0; i < 4; i++)
		CHECK(dr_import_slots[i] == dr_import_origs[i]);
	CHECK(dr_ereg_allocs == dr_ereg_rels);
	CHECK(!act && !ret && !cmask && !nreg && !ereg);
}

int
test_dock_retire_contract(void)
{
	static const char *const refused_names[9] = {
		"DOCKFileTile",          "DOCKProcessTile",
		"DOCKFolderTile",        "DOCKURLTile",
		"DOCKSpacerTile",        "DOCKSmartFolderTile",
		"DOCKScreenSharingTile", "DockWindowCopy",
		"TileDragWindow"
	};
	void *pool = objc_autoreleasePoolPush();
	IMP orig_allocs[9];
	const char *err = NULL;
	unsigned i;
	CGRect new_rect = CGRectMake(120.0, 880.0, 760.0, 72.0), cached;
	Ivar riv;

	dr_register_mocks();
	dr_reset_imports();
	riv = class_getInstanceVariable(object_getClass(dr_bar),
	                                "fLastBarRect");
	for (i = 0; i < 9; i++) {
		Method m = class_getClassMethod(GC(refused_names[i]),
		                                SR("allocWithZone:"));

		CHECK(m);
		orig_allocs[i] = method_getImplementation(m);
	}

	/* (6) Rollback proofs: inject failure at every lc_retire step. */
	dr_fail_newereg = 1;
	CHECK(dock_frames_retire(&err) == -1);
	dr_fail_newereg = 0;
	dr_check_clean_rollback(err);

	err = NULL;
	dr_fail_imp_idx = 2;
	CHECK(dock_frames_retire(&err) == -1);
	dr_fail_imp_idx = -1;
	dr_check_clean_rollback(err);

	err = NULL;
	dr_fail_getm = 1;
	CHECK(dock_frames_retire(&err) == -1);
	dr_fail_getm = 0;
	dr_check_clean_rollback(err);

	err = NULL;
	dr_fail_reg_call = 2;
	CHECK(dock_frames_retire(&err) == -1);
	dr_fail_reg_call = 0;
	dr_check_clean_rollback(err);

	err = NULL;
	dr_fail_pub_call = 1;
	CHECK(dock_frames_retire(&err) == -1);
	dr_check_clean_rollback(err);

	/* Now perform a real retirement. */
	dr_reg_calls = dr_monly_calls = dr_pub_calls = dr_bcast_calls = 0;
	dr_ord_calls = dr_bg_setmask_calls = 0;
	err = NULL;
	CHECK(dock_frames_retire(&err) == 0);
	CHECK(dock_frames_retired());
	CHECK(dr_min_act);
	CHECK(objc_getClass("MKDSwitcherTile") != Nil);

	/* (1) Verify mcap/mreg/monly strip SMASK and preserve ~SMASK. */
	CHECK(dr_last_reg_cid == dr_conn_id);
	CHECK(dr_last_reg_mask == (dr_getm_val & ~SMASK));
	CHECK((dr_last_reg_mask & SMASK) == 0);
	CHECK(dr_last_reg_ptr == ereg && ereg != NULL);
	{
		U32 m2 = 0x5a001401u | SMASK;
		U32 m_nosmask = 0x10000000u;
		U32 m3 = 0x24000401u | SMASK;
		unsigned long r0 = dock_frames_regions();

		CHECK(((reg_f)dr_import_slots[0])(dr_conn_id, m2,
		                                  (void *)dr_reg_obj2) == 0);
		CHECK(dr_last_reg_mask == (m2 & ~SMASK));
		CHECK(dr_last_reg_ptr == ereg);
		CHECK(dock_frames_regions() == r0 + 1);
		CHECK(nmask == m2 && nreg == dr_reg_obj2);

		/* Non-SMASK monly must not overwrite captured nmask/nreg. */
		CHECK(((mon_f)dr_import_slots[1])(dr_conn_id, m_nosmask) == 0);
		CHECK(dr_last_monly_mask == m_nosmask);
		CHECK(nmask == m2 && nreg == dr_reg_obj2);

		/* SMASK monly strips SMASK and updates nmask while keeping
		 * captured nreg. */
		CHECK(((mon_f)dr_import_slots[1])(dr_conn_id, m3) == 0);
		CHECK(dr_last_monly_mask == (m3 & ~SMASK));
		CHECK(nmask == m3 && nreg == dr_reg_obj2);

		/* Different connection ID passes through untouched. */
		CHECK(((reg_f)dr_import_slots[0])(0x9999u, m2,
		                                  (void *)dr_reg_obj) == 0);
		CHECK(dr_last_reg_mask == m2 &&
		      dr_last_reg_ptr == (void *)dr_reg_obj);
		CHECK(((mon_f)dr_import_slots[1])(0x9999u, m2) == 0);
		CHECK(dr_last_monly_mask == m2);
	}

	/* (2) Verify pubrect suppresses geometry publication & caches zero. */
	CHECK(CGRectEqualToRect(dr_last_pub_rect, CGRectZero));
	{
		unsigned pub0 = dr_pub_calls;
		unsigned long rc0 = dock_frames_rectangles();

		CHECK(((rct_f)dr_import_slots[2])(dr_conn_id, new_rect, 3,
		                                  1) == 0);
		CHECK(dr_pub_calls == pub0);
		CHECK(dock_frames_rectangles() == rc0 + 1);
		memcpy(&cached, (const char *)dr_bar + ivar_getOffset(riv),
		       sizeof(CGRect));
		CHECK(CGRectEqualToRect(cached, CGRectZero));

		/* Foreign cid passes through. */
		CHECK(((rct_f)dr_import_slots[2])(0x9999u, new_rect, 7, 0) ==
		      0);
		CHECK(dr_pub_calls == pub0 + 1 &&
		      CGRectEqualToRect(dr_last_pub_rect, new_rect));
	}

	/* (3) Verify bcast suppresses 0x4b1 and passes through others. */
	{
		unsigned bc0 = dr_bcast_calls;
		int payload = 0x1234;

		CHECK(((bc_f)dr_import_slots[3])(0x4b1u, &payload, 4u) == 0);
		CHECK(dr_bcast_calls == bc0);
		CHECK(((bc_f)dr_import_slots[3])(0x4b2u, &payload, 4u) == 0);
		CHECK(dr_bcast_calls == bc0 + 1 &&
		      dr_last_bcast_code == 0x4b2u && dr_last_bcast_sz == 4u);
	}

	/* (4) Verify refusealloc blocks all 9 classes. */
	{
		unsigned long t0 = dock_frames_tiles();

		for (i = 0; i < 9; i++) {
			id obj = MSG1(id, (id)GC(refused_names[i]),
			              "allocWithZone:", void *, NULL);

			CHECK(obj == nil);
		}
		CHECK(dock_frames_tiles() == t0 + 9);
	}

	/* (5) Verify service/update gating and minimize pumping. */
	{
		struct fctx ctx = { 0, 0 };
		U8 sh = 1, res;

		dr_min_pend_val = 0;
		dr_q_empty = 1;
		dr_orig_anim_upd_calls = 0;
		dr_need_upd = 1;
		res = MSG2(U8, dr_bar,
		           "animationThreadUpdateAtTime:withContext:", double,
		           1.0, void *, &ctx);
		CHECK(res == 0 && dock_frames_held() == 1 &&
		      dr_orig_anim_upd_calls == 0 && dr_need_upd == 0);

		dr_min_pend_val = 1;
		res = MSG2(U8, dr_bar,
		           "animationThreadUpdateAtTime:withContext:", double,
		           1.0, void *, &ctx);
		CHECK(res == 1 && dock_frames_held() == 1 &&
		      dr_orig_anim_upd_calls == 1);

		dr_min_pend_val = 0;
		dr_q_empty = 0;
		res = MSG2(U8, dr_bar,
		           "animationThreadUpdateAtTime:withContext:", double,
		           1.0, void *, &ctx);
		CHECK(res == 1 && dock_frames_held() == 1 &&
		      dr_orig_anim_upd_calls == 2);

		dr_min_svc_calls = 0;
		dr_min_svc_ret = 1;
		dr_min_pend_val = 1;
		dr_q_empty = 1;
		dr_q_perf_calls = dr_q_post_calls = dr_gc_calls = 0;
		sh = 1;
		ctx = (struct fctx){ 0, 0 };
		res = MSG3(U8, dr_bar,
		           "updateWithContext:showDockWindow:transaction:",
		           struct fctx *, &ctx, U8 *, &sh, void *, NULL);
		CHECK(res == 1 && ctx.updated == 1 && sh == 0 &&
		      dr_min_svc_calls == 1 && dr_q_perf_calls == 1 &&
		      dr_q_post_calls == 1 && dr_gc_calls == 1 &&
		      dr_need_upd == 1);

		dr_min_svc_ret = 0;
		dr_min_pend_val = 0;
		dr_q_empty = 1;
		sh = 1;
		ctx = (struct fctx){ 0, 0 };
		res = MSG3(U8, dr_bar,
		           "updateWithContext:showDockWindow:transaction:",
		           struct fctx *, &ctx, U8 *, &sh, void *, NULL);
		CHECK(res == 0 && ctx.updated == 0 && sh == 0 &&
		      dr_need_upd == 0);

		dr_q_empty = 0;
		res = MSG3(U8, dr_bar,
		           "updateWithContext:showDockWindow:transaction:",
		           struct fctx *, &ctx, U8 *, &sh, void *, NULL);
		CHECK(res == 1 && dr_need_upd == 1);
	}

	/* Restore and verify exact state, IMPs, mask/reg, and geometry. */
	dr_reg_calls = 0;
	dr_pub_calls = 0;
	dr_bg_setmask_calls = 0;
	dr_wakeup_calls = 0;
	dock_frames_restore();
	CHECK(!dock_frames_retired());
	CHECK(!dr_min_act);
	CHECK(!objc_getClass("MKDSwitcherTile"));
	CHECK(dr_wakeup_calls == 1);
	CHECK(dr_ereg_allocs == dr_ereg_rels);
	for (i = 0; i < 4; i++)
		CHECK(dr_import_slots[i] == dr_import_origs[i]);
	/* Restore re-applied exact nmask & nreg byte-for-byte. */
	CHECK(dr_reg_calls >= 1);
	CHECK(dr_bg_setmask_calls == 1 &&
	      dr_bg_last_mask == (0x24000401u | SMASK));
	/* Restore republished exact captured geometry and fLastBarRect. */
	CHECK(dr_pub_calls == 1 &&
	      CGRectEqualToRect(dr_last_pub_rect, new_rect) &&
	      dr_last_pub_rsn == 3 && dr_last_pub_ori == 1);
	memcpy(&cached, (const char *)dr_bar + ivar_getOffset(riv),
	       sizeof(CGRect));
	CHECK(CGRectEqualToRect(cached, new_rect));
	/* All 9 allocator IMPs restored and functional. */
	for (i = 0; i < 9; i++) {
		Class c = GC(refused_names[i]);
		Method m = class_getClassMethod(c, SR("allocWithZone:"));
		id obj;

		CHECK(method_getImplementation(m) == orig_allocs[i]);
		obj = MSG1(id, (id)c, "allocWithZone:", void *, NULL);
		CHECK(obj != nil);
		MR(obj);
	}

	objc_autoreleasePoolPop(pool);
	puts("PASS: dock-retire-contract (SMASK, pubrect, bcast, refusealloc, "
	     "service/update, rollback)");
	return 0;
}

__attribute__((weak)) int
main(void)
{
	return test_dock_retire_contract();
}
