#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../panel/tray-grid.h"
#include "command-reply.h"
#include "image-uuid.h"
#include "menu-control.h"
#include "native-events.h"
#include "panel-geometry.h"
#include "popup-anchor.h"
#include "popup-hold.h"
#include "popup-place.h"
#include "popup-session.h"
#include "remote.h"
#include "spaces.h"
#include "status-ax.h"
#include "status-events.h"
#include "status-lifecycle.h"
#include "status-model.h"
#include "status-order.h"
#include "status-pixels.h"
#include "status-render.h"
#include "status-transport.h"
#include "status-windows.h"
#include "surface.h"
#include "work-area.h"
#include "../util.h"
#ifndef MKD_STATUS_INTERNAL_H
#define MKD_STATUS_INTERNAL_H

#define MKD_ST_API __attribute__((visibility("hidden")))
#define EQ(a, b) (!strcmp((a), (b)))
#define IS(w, c) ((c) && (w) && MSG1(BOOL, (w), "isKindOfClass:", Class, (c)))
#define DRECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define SBW "NSStatusBarWindow"
#define SIT "NSStatusItem"
#define SSI "NSSceneStatusItem"
#define LSI "NSLocalStatusItem"
#define DWIN "MenuBarCore.DisplayItemAppKitWindow"
#define FTL "setFrameTopLeftPoint:"
#define MASK(t) (1ULL << (t))
#define ALGN(p) ((p) && !((uintptr_t)(p) & 7))
#define POD(o, k, T, c) ((T *)mkd_assoc_pod((o), (k), sizeof(T), (c)))
#define RM_OBS(c, t) (MV1((c), "removeObserver:", id, (t)), --mkd_st.nobs)
#define HK(c, s, e, m, f) { (c), (s), (e), (m), 0, (IMP)(f) }
#define DT(e) ((struct entry *)((char *)(e) + mkd_st.e_off))
#define CTRL(d) ((d)->btn ? (d)->btn : (d)->root)
#define IDV(e) (DT(e)->id ? DT(e)->id : (uint64_t)ewinnum(e))
#define ECELL(d) ((d)->cell.width > 0 ? (d)->cell : (d)->pslot.size)
#define POS(x) (isfinite(x) && (x) > 0)
#define ELIVE(e) ((e) && DT(e)->rast && DT(e)->svis && mkd_has(mkd_st.ents, (e)))
#define SCU(w) (mkd_status_scene_window(w) && !mkd_status_scene_retired(w))
#define INVPUB() (mkd_st.awid = -1, mkd_assign((&mkd_st.psurfs), 0), schedlay())
#define RETAG()                                                          \
        (mkd_status_banner_retire_guard(1), mkd_status_agent_retire(), \
         mkd_status_banner_retire_guard(0))
#define DS(p) (*(p) ? (CFRelease(*(p)), *(p) = NULL) : NULL)
#define DP(p)                                                               \
        (MACH_PORT_VALID(*(p)) ?                                            \
                 (mach_port_deallocate(mach_task_self(), *(p)), *(p) = 0) : \
                 (*(p) = 0))
#define LD EV_LEFT_DOWN
#define LU EV_LEFT_UP
#define RD EV_RIGHT_DOWN
#define RU EV_RIGHT_UP
#define MV_ EV_MOUSE_MOVED
#define LGR EV_LEFT_DRAG
#define RGR EV_RIGHT_DRAG
#define ENT EV_MOUSE_ENTERED
#define EXT EV_MOUSE_EXITED
#define KD_ EV_KEY_DOWN
#define KU_ EV_KEY_UP
#define FLG EV_FLAGS_CHANGED
#define APD EV_APPKIT_DEFINED
#define SCR EV_SCROLL_WHEEL
#define OD EV_OTHER_DOWN
#define OU EV_OTHER_UP
#define OGR EV_OTHER_DRAG
#define M_LR (MASK(LD) | MASK(RD))
#define M_DN (M_LR | MASK(OD))
#define M_EE (MASK(ENT) | MASK(EXT))
#define M_CLK (M_DN | MASK(LU) | MASK(RU) | MASK(OU))
#define M_KEY (MASK(KD_) | MASK(KU_) | MASK(FLG))
#define M_UP \
        (MASK(LU) | MASK(LGR) | MASK(RU) | MASK(RGR) | MASK(OU) | MASK(OGR))
#define EB_BTN 0
#define EB_RT 1
#define EB_IT 2
#define EB_WN 3
#define EB_ID 4
#define EB_CELL 5
#define SH_ND 0
#define SH_NDR 1
#define SH_LF 2
#define SH_UF 3
#define SH_POP 4
#define SH_MPOP 5
#define SH_IPOP 6
#define SH_BG 7
#define SH_CNT 8
#define VH_CNT 6
#define MH_TL 0
#define MH_ORD 1
#define MH_FRM 2
#define MH_ANM 3
#define MH_ORG 4
#define MH_KEY 5
#define MH_CLOSE 6
#define MH_CNT 7
#define BH_BND 0
#define BH_POS 1
#define BH_LAY 2
#define BH_CNT 3
typedef long (*sa_fn)(id, SEL, unsigned long long);

extern id NSApp, NSWindowWillCloseNotification,
	NSViewFrameDidChangeNotification, NSWindowDidMoveNotification,
	NSWindowDidResizeNotification, NSWindowDidChangeScreenNotification,
	NSWindowDidChangeOcclusionStateNotification,
	NSWindowDidExposeNotification, NSWindowDidUpdateNotification,
	NSApplicationDidChangeScreenParametersNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSPopoverDidCloseNotification, NSSystemClockDidChangeNotification;
extern size_t malloc_size(const void *);
id NSStringFromRect(CGRect);
CGRect NSRectFromString(id);
CGSize NSSizeFromString(id);
const char *mkd_menubar_status_call(const char *, const char *);

struct entry {
	id orig, root, scene, reps, np, ncs, btn, obs, bh, sap;
	id ax_dict, ax_view;
	int ax_menu;
	void *item;
	struct mkd_weak *wk;
	const char *ap;
	uint64_t id, seq;
	Class bcls, px, ccls, cpx;
	CGRect sfrm, pslot;
	unsigned long smsk, rnd, pub;
	unsigned long long amask;
	CGFloat pedge, psp, psc, ssc;
	CGSize rsz, cell;
	CGPoint dorg;
	IOSurfaceRef px_s, rel_s;
	struct MkdStatusCanvas cvs;
	struct PopupMargin mod_m;
	CGSize mod_msz;
	int has_mod_m;
	BOOL lc, str, spost, hov, open, svis, rast, dirty, pbd, ret, pdr, hl;
	unsigned popc;
	uint8_t pbtn, has_amask;
};
struct irec {
	id scene, wins, win, item;
	int clk;
};
struct cc_pad_meta {
	int ok;
	Class mc_cls, mpc_cls, bb_cls;
	ptrdiff_t win_owner, mc_pc, mc_mod, mpc_insets;
	void *(*weak_load)(void *);
	void (*swift_rel)(void *);
};
struct mod_top_pad {
	double orig_top, extra_top;
	int active;
};
struct bd_state {
	CGRect raw_bounds;
	CGPoint raw_pos;
	double applied_ext;
	int has_bounds, has_pos, applied_up;
};
struct rt_rec {
	id v, e;
};
struct mod_margin {
	struct PopupMargin m;
	uintptr_t tag;
};
struct mod_retry {
	int tries, armed;
};
struct mod_ptmr {
	struct mkd_weak *wk;
	dispatch_source_t tmr;
};
struct addhook_desc {
	const char *sel, *enc;
	IMP imp;
};
struct st_pop_target {
	id entry;
	id menu;
};
struct st_pop_replay {
	id entry;
	CGPoint pt;
	unsigned long btn, mods;
	double ts, captured_at;
	int pending;
};
struct st_replayed {
	id entry;
	unsigned long btn;
	double ts, at;
	int phase;
};
struct mkd_status_state {
	ptrdiff_t e_off;
	Class e_cls, a_cls;
	struct mkd_hook sths[SH_CNT], agent_monitor, timrh, timmh;
	struct mkd_addhook modhk[MH_CNT], bdhk[BH_CNT];
	CGContextRef sctx;
	int mod_in, bd_in, clk_susp, tim_dirty, tim_open, role, rndr, inst,
		lpend, laying, sdirty, hcust, hbtns, hrest, pend, pflt, ploc,
		mod_closing, has_text_color;
	double text_color[3];
	id ancs, ents, obs, sobs, prxs, cfg, rej, psurfs, ppop_msg, pobs,
		pentry, mods, bds, pops;
	struct irec *inerts;
	struct rt_rec *rts;
	size_t ninerts, nrt, crt;
	dispatch_source_t clk_tmr, mod_sw_tmr;
	CFRunLoopObserverRef scobs;
	struct mod_ptmr ph_tmrs[4];
	id mod_held, held_menus;
	uint64_t held_item;
	double ptime;
	struct cc_pad_meta cc_pad;
	unsigned idepth;
	unsigned long e_live, a_live, gen, nlay, nobs, kcls, pxr, pxp, pxf;
	kern_return_t pxlast;
	mach_port_t pxhost;
	struct mkd_status_owner *pxtr;
	struct mkd_status_retry pxret;
	CGFloat pright, py_, pht, awid;
	uint64_t pspc;
	const char *mst;
	CFMessagePortRef ctlp;
	struct mkd_popup_session st_sess;
	id st_cur_e, st_cur_m, st_pend_e, st_pend_m, st_closed_e, st_in_e;
	struct st_pop_replay st_replay;
	struct st_replayed st_replayed;
	unsigned long st_in_btn;
	double st_in_ts, st_in_at;
	char rkey, pmkey, phkey, wkey, tpkey, bdkey, pankey, pkkey, popkey;
};

extern struct mkd_status_state mkd_st MKD_ST_API;
extern const uint8_t cc_uuid[16] MKD_ST_API;

#define present(e, p) present_at((e), (p), -1.0)

/* Core (status.c) */
const char *mkd_status_class_name(void) MKD_ST_API;
int is_sub(Class, Class) MKD_ST_API;
int flag_or(id, const char *, int) MKD_ST_API;
id fmt(const char *, ...) MKD_ST_API;
int vec_grow(void **, size_t *, size_t, size_t) MKD_ST_API;
id sscr(id) MKD_ST_API;
struct mkd_popup_anchor entry_anchor(id) MKD_ST_API;
void send_popup_msg(id, int, int) MKD_ST_API;
void emit_popup_state(uint64_t, int) MKD_ST_API;
void mod_pop_close(id, int) MKD_ST_API;
void clear_pentry(id) MKD_ST_API;
void rl_run(void (^)(void)) MKD_ST_API;
Class mk_cls(Class *, const char *, const char *, size_t,
             const struct mkd_method_desc *, size_t, ptrdiff_t *) MKD_ST_API;
long ewinnum(id) MKD_ST_API;
uint64_t eseq(id) MKD_ST_API;
id eby(int, id, uint64_t) MKD_ST_API;
void setcev(id) MKD_ST_API;
CGRect dslot(id) MKD_ST_API;
id rowner(id) MKD_ST_API;
id v_ent(id) MKD_ST_API;
void vmark(id) MKD_ST_API;
int vscr(id) MKD_ST_API;
BOOL v_yes(id, SEL) MKD_ST_API;
BOOL v_no(id, SEL) MKD_ST_API;
void v_agone(id, SEL) MKD_ST_API;
void schedlay(void) MKD_ST_API;
int pubmsg(const char *, id, int) MKD_ST_API;
void unhost(id, int) MKD_ST_API;
int addhooks_op(struct mkd_addhook *, Class, const struct addhook_desc *,
                size_t, int) MKD_ST_API;

/* Replay & popups (status-replay.c) */
id pop_detach(id) MKD_ST_API;
CGRect vslot(id, CGRect, id *) MKD_ST_API;
id vstr(id, const char *) MKD_ST_API;
void close_pops(id) MKD_ST_API;
void v_pop(id, SEL, CGRect, id, unsigned long) MKD_ST_API;
BOOL v_mpop(id, SEL, id, CGPoint, id) MKD_ST_API;
void setact(id, int) MKD_ST_API;
void set_hov(id, int) MKD_ST_API;
void setpdr(id, BOOL) MKD_ST_API;
int inband(CGPoint) MKD_ST_API;
void clear_st_replay(void) MKD_ST_API;
void clear_st_replayed(void) MKD_ST_API;
int present_at(id, id, double) MKD_ST_API;
Class mkproxy(Class, int) MKD_ST_API;
void ibg(id, SEL, CGRect, BOOL) MKD_ST_API;
id natitem(id, id *, int) MKD_ST_API;
id custitem(id) MKD_ST_API;
void expopen(id, BOOL) MKD_ST_API;
void aplay(id) MKD_ST_API;
void deliv(id, struct mkd_status_input) MKD_ST_API;
void aslay(id) MKD_ST_API;
void rstpx(int) MKD_ST_API;
int prsc(id, int) MKD_ST_API;
const char *remax(const char *) MKD_ST_API;
const char *remin(const char *) MKD_ST_API;
void popmenu(id, SEL, id) MKD_ST_API;

/* ControlCenter modules & backdrops (status-cc.c) */
id pget(void) MKD_ST_API;
void mod_sync_top_pad(id, int) MKD_ST_API;
void mod_repin(id) MKD_ST_API;
void tray_switch_finish(id replacement) MKD_ST_API;
int tray_switch_timer(void) MKD_ST_API;
void mod_cancel_hold_tmr(id) MKD_ST_API;
void mod_reset(id) MKD_ST_API;
void close_mods(id replacement) MKD_ST_API;
int mod_sw_arm(id) MKD_ST_API;
void mod_shown(id) MKD_ST_API;
void mod_unhook_all(int) MKD_ST_API;
void set_module_hooks(void) MKD_ST_API;
void tim_recreate(id, SEL, id) MKD_ST_API;
void tim_needs(id, SEL, id) MKD_ST_API;

#endif
