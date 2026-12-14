#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreServices/CoreServices.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../dock/app-menu.h"
#include "../lru.h"
#include "../menubar/skylight-build.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "app-windows.h"
#include "dock-items.h"
#include "dock-options.h"
#include "exit-wait.h"
#include "window-spaces.h"

extern id NSHomeDirectory(void),
	NSFileTypeForHFSTypeCode(uint32_t), NSLocalizedDescriptionKey,
	NSWorkspaceApplicationKey, NSWorkspaceDidLaunchApplicationNotification,
	NSWorkspaceDidTerminateApplicationNotification,
	NSWorkspaceDidActivateApplicationNotification,
	NSWorkspaceDidDeactivateApplicationNotification,
	NSWorkspaceDidHideApplicationNotification,
	NSWorkspaceDidUnhideApplicationNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSApplicationDidChangeScreenParametersNotification;
extern const double NSFontWeightBold;

typedef void (^chg_blk)(id, unsigned long);
typedef void (^err_blk)(id);
struct di_state {
	id items, ws_obs, app_obs, pref_obs, ppath, pdir_path, subs, bms,
		cprefs, badges;
	CFArrayRef cached_spaces;
	dispatch_source_t pdir;
	int started, pending, pdirty, manual;
	size_t rev, gen;
	struct mak4_task_model_state ms;
	chg_blk changed;
	mak4_wbox weak;
};
static Class di_cls;
static ptrdiff_t di_off;
static void *sls[9];
static int sls_ok;

#define ST(o) ((struct di_state *)((char *)(o) + di_off))
#define IF(c, e) ((c) ? ((e), 0) : 0)
#define REL(x) IF((x), CFRelease(x))
#define IS(x, T) ((x) && CFGetTypeID(x) == CF##T##GetTypeID())
#define AT(a, i) CFArrayGetValueAtIndex((CFArrayRef)(a), (i))
#define CNT(a) CFArrayGetCount((CFArrayRef)(a))
#define GET(d, k) CFDictionaryGetValue((d), (k))
#define DG(d, k) GET((d), CFSTR(k))
#define SAME(a, b) ((a) && (b) && !CFStringCompare((a), (b), 1))
#define NGV(v, T, p)        \
        (IS((v), Number) && \
         CFNumberGetValue((void *)(v), kCFNumber##T##Type, (p)))
#define DN(d, k, T, p) ((d) && NGV(GET((d), (k)), T, (p)))
#define AXS(e, a) ax_get((e), (a), CFStringGetTypeID())
#define UTF(r, b)    \
        ((b)[0] = 0, \
         IS(r, String) && CFStringGetCString((r), (b), sizeof(b), 0x8000100))
#define A_M kAXMinimizedAttribute
#define CFB(v) (IS((v), Boolean) && CFBooleanGetValue(v))
#define G(d, k) mak4_get((d), k)
#define P(d, k, v) mak4_put((d), k, (v))
#define PB(d, k, v) P((d), k, mak4_boolean(v))
#define F(d, k) mak4_flag(G((d), k))
#define KD(v) mak4_kind((v), "NSDictionary")
#define KA(v) mak4_kind((v), "NSArray")
#define KS(v) mak4_kind((v), "NSString")
#define KN(v) mak4_kind((v), "NSNumber")
#define KDA(v) mak4_kind((v), "NSData")
#define C(a) mak4_count(a)
#define A(a, i) mak4_at((a), i)
#define L(s) mak4_length(s)
#define EQ(a, b) mak4_eq((a), (b))
#define AS(p, v) mak4_assign(&(p), v)
#define M1(o, s, a) MSG1(id, (o), s, id, (a))
#define M2(o, s, t1, a, t2, b) MSG2(id, (o), s, t1, (a), t2, (b))
#define M3(o, s, t1, a, t2, b, t3, c) \
        MSG3(id, (o), s, t1, (a), t2, (b), t3, (c))
#define B1(o, s, a) MSG1(BOOL, (o), s, id, (a))
#define S(o, s, v) MV1((o), s, id, (v))
#define SB(o, s, v) MV1((o), s, BOOL, (v))
#define SL(o, s, v) MV1((o), s, long, (v))
#define SU(o, s, v) MV1((o), s, size_t, (v))
#define SE(e, b) SB((e), "setEnabled:", (b))
#define SS(e, l) SL((e), "setState:", (l))
#define SM(e, m) SU((e), "setKeyEquivalentModifierMask:", (m))
#define OK(d, k) M1((d), "objectForKey:", (k))
#define MCY(x) MID((x), "mutableCopy")
#define I32(o) MSG(int, (o), "intValue")
#define U32(o) MSG(unsigned int, (o), "unsignedIntValue")
#define PID(a) MSG(pid_t, (a), "processIdentifier")
#define STD(u) MID((u), "URLByStandardizingPath")
#define NI(v) mak4_integer(v)
#define NU(v) mak4_num_u(v)
#define EA MC("NSArray", "array")
#define ARR1(x) M1(CLS("NSArray"), "arrayWithObject:", (x))
#define MDIC MC("NSMutableDictionary", "new")
#define SEP MC("NSMenuItem", "separatorItem")
#define FM MC("NSFileManager", "defaultManager")
#define MQ MC("NSOperationQueue", "mainQueue")
#define WS mak4_ws()
#define MT mak4_mainthread()
#define TMC mak4_task_model_changed
#define EQCF(a, s) ((a) && EQ((a), (id)CFSTR(s)))
#define ISF(b) EQCF((b), "com.apple.finder")
static inline id
arr_val(id v)
{
	return KA(v) ? v : EA;
}
static inline id
dict_val(id v)
{
	return KD(v) ? v : MC("NSDictionary", "dictionary");
}
static inline id
str_val(id v)
{
	return KS(v) ? mak4_ar(mak4_copy(v)) : nil;
}
static inline id
url_str(id s)
{
	return M1(CLS("NSURL"), "URLWithString:", s ? s : STR(""));
}
#define ARR arr_val
#define DICT dict_val
#define SVAL str_val
#define URLS url_str
#define ADD(m, x) S((m), "addItem:", (x))
#define AE(m, t, a, o, x) add_entry(self, (m), ident, (t), (a), (o), (x))
#define AEC(m, t, a, o, x) AE((m), STR(t), (a), (o), (x))
#define DQ dispatch_get_main_queue()
#define GQ dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0)
#define SRN sel_registerName
#define Q(x) sel_isEqual(c, SRN(x))
#define RBM(b)                                                       \
        (KDA(b) ? mak4_ar((id)CFURLCreateByResolvingBookmarkData(    \
                          0, (CFDataRef)(b), 0x300UL, 0, 0, 0, 0)) : \
                  0)
#define RAPP(p)                               \
        MSG1(id, CLS("NSRunningApplication"), \
             "runningApplicationWithProcessIdentifier:", pid_t, (p))
#define OCFG MC("NSWorkspaceOpenConfiguration", "configuration")
#define REPL(a, i, v)                                                        \
        (MV2((a), "replaceObjectAtIndex:withObject:", size_t, (i), id, (v)), \
         CFRelease(v))
#define DOCK CFSTR("com.apple.dock")
#define SPCS CFSTR("com.apple.spaces")
#define RPREF(a, k)                      \
        (CFPreferencesAppSynchronize(a), \
         mak4_ar((id)CFPreferencesCopyAppValue((k), (a))))
#define WPREF(a, k, v, n)                                            \
        (CFPreferencesSetAppValue((k), (CFPropertyListRef)(v), (a)), \
         CFPreferencesAppSynchronize(a),                             \
         IF((n), mak4_dnc_post(STR("com.apple.dock.prefchanged"), 0, 0)))
#define CFDM()                                                          \
        CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks, \
                                  &kCFTypeDictionaryValueCallBacks)
#define E(f, s) { (IMP)(f), s }
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }

static void do_publish(id self);
static void do_schedule(id self);
static void di_pa(id self, SEL cmd, MAK4DockAction act, id ident,
                  err_blk done);

static void
sls_load(void)
{
	const char *p =
		"SLSCopyWindowProperty\0SLSCopyManagedDisplaySpaces\0"
		"SLSManagedDisplaySetCurrentSpace\0"
		"_SLPSSetFrontProcessWithOptions\0"
		"SLPSPostEventRecordTo\0SLSEventIsAppUnresponsive\0"
		"SLSSessionSetCurrentSessionWorkspaceApplicationBindings\0"
		"SLSProcessAssignToSpace\0SLSProcessAssignToAllSpaces";
	int i;
	if (!sls_ok && (sls_ok = 1))
		for (i = 0; i < 9; i++, p += strlen(p) + 1)
			sls[i] = mak4_skylight_sym(p);
}
FN(static uint64_t, id64, (CFTypeRef d), int64_t v = 0;
   return IS(d, Dictionary) && DN(d, CFSTR("id64"), SInt64, &v) && v > 0 ?
                  (uint64_t)v :
                  0)
FN(static CFTypeRef, ax_get, (AXUIElementRef el, CFStringRef a, CFTypeID t),
   CFTypeRef v = 0;
   if (AXUIElementCopyAttributeValue(el, a, &v) || !v) return 0;
   return t && CFGetTypeID(v) != t ? (CFRelease(v), (CFTypeRef)0) : v)
FN(static int, ax_bool, (AXUIElementRef el, CFStringRef a),
   CFTypeRef r = ax_get(el, a, CFBooleanGetTypeID());
   int v = r && CFBooleanGetValue(r); return REL(r), v)
FN(static uint32_t, ax_wid, (AXUIElementRef w),
   static AXError (*fn)(AXUIElementRef, CGWindowID *);
   CGWindowID wid = 0;
   IF(!fn, fn = dlsym(RTLD_DEFAULT, "_AXUIElementGetWindow"));
   return fn && w && !fn(w, &wid) ? (uint32_t)wid : 0)
FN(static CFArrayRef, ax_wins, (pid_t pid, float to, AXUIElementRef *out),
   AXUIElementRef ax = AXUIElementCreateApplication(pid);
   CFArrayRef w; if (!ax) return 0;
   AXUIElementSetMessagingTimeout(ax, to),
   w = (CFArrayRef)ax_get(ax, kAXWindowsAttribute, CFArrayGetTypeID());
   return out ? (*out = ax, w) : (CFRelease(ax), w))
static int
cg_norm(CFDictionaryRef d, pid_t pid, double msz, uint32_t *wo, int *on)
{
	CFTypeRef br, r;
	CGRect b;
	double al = 1;
	int own = 0, lyr = -1, wid = 0;
	if (!IS(d, Dictionary) || !DN(d, kCGWindowOwnerPID, Int, &own) ||
	    own != (int)pid || !DN(d, kCGWindowLayer, Int, &lyr) || lyr ||
	    (DN(d, kCGWindowAlpha, Double, &al) && al <= 0) ||
	    !IS((br = GET(d, kCGWindowBounds)), Dictionary) ||
	    !CGRectMakeWithDictionaryRepresentation(br, &b) ||
	    b.size.width < msz || b.size.height < msz || b.size.width <= 0 ||
	    b.size.height <= 0 || !DN(d, kCGWindowNumber, Int, &wid) ||
	    wid <= 0)
		return 0;
	IF(wo, *wo = (uint32_t)wid);
	IF(on, (r = GET(d, kCGWindowIsOnscreen),
	        *on = IS(r, Boolean) && CFBooleanGetValue(r)));
	return 1;
}
FN(static uint64_t, win_sp, (uint32_t wid, void *ctx),
   CFArrayRef sp = ((void)ctx, wid ? mak4_window_spaces(wid) : 0);
   int64_t v = 0; uint64_t sid = 0; if (!sp) return 0;
   IF(CNT(sp) > 0 && NGV(AT(sp, 0), SInt64, &v) && v > 0, sid = (uint64_t)v);
   return CFRelease(sp), sid)
FN(static CFStringRef, sls_tit, (uint32_t wid, void *ctx),
   int cid = ctx ? *(int *)ctx : 0;
   int (*fn)(int, uint32_t, CFStringRef, CFTypeRef *) = (sls_load(), sls[0]);
   CFTypeRef r = 0;
   if (!fn || !cid || !wid || fn(cid, wid, CFSTR("kCGSWindowTitle"), &r) ||
       !r) return 0;
   return IS(r, String) ? r : (CFRelease(r), (CFStringRef)0))
static size_t
app_windows_from_cg_skip(pid_t pid, CFArrayRef cgw,
                         CFStringRef (*ct)(uint32_t, void *),
                         uint64_t (*sf)(uint32_t, void *), void *ctx,
                         struct mak4_app_window *out, size_t cap,
                         const uint32_t *skip, size_t nskip)
{
	CFIndex i;
	size_t n = 0, k;
	for (i = 0; pid > 0 && cgw && i < CNT(cgw); i++) {
		CFDictionaryRef d = (void *)AT(cgw, i);
		struct mak4_app_window e = { 0 };
		CFStringRef alt;
		int on = 0;
		if (!cg_norm(d, pid, 1, &e.wid, &on))
			continue;
		for (k = 0; k < nskip && skip[k] != e.wid; k++)
			;
		if (k < nskip)
			continue;
		UTF(GET(d, kCGWindowName), e.title);
		if (!e.title[0] && ct && (alt = ct(e.wid, ctx)))
			UTF(alt, e.title), CFRelease(alt);
		if (!e.title[0])
			continue;
		e.space_id = sf ? sf(e.wid, ctx) : 0;
		e.minimized = !on && !e.space_id, e.active = on;
		IF(n < cap, out[n] = e), n++;
	}
	return n;
}
size_t
mak4_app_windows_from_cg(pid_t pid, CFArrayRef cgw,
                         CFStringRef (*ct)(uint32_t, void *),
                         uint64_t (*sf)(uint32_t, void *), void *ctx,
                         struct mak4_app_window *out, size_t cap)
{
	return app_windows_from_cg_skip(pid, cgw, ct, sf, ctx, out, cap, 0, 0);
}
FN(static CFArrayRef, ax_win_attrs, (void), static CFArrayRef a;
   const void *k[5] = { kAXSubroleAttribute, kAXTitleAttribute, A_M,
                        kAXMainAttribute, kAXFocusedAttribute };
   IF(!a, a = CFArrayCreate(0, k, 5, &kCFTypeArrayCallBacks)); return a)
FN(static int, skip_subrole, (CFTypeRef s),
   return IS(s, String) && (CFEqual(s, CFSTR("AXDesktop")) ||
                            CFEqual(s, kAXSystemDialogSubrole) ||
                            CFEqual(s, kAXFloatingWindowSubrole)))
FN(static CFArrayRef, copy_cg_wins, (void),
   return CGWindowListCopyWindowInfo(
	   kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
	   kCGNullWindowID))
FN(static CFArrayRef, disp_spaces,
   (CFArrayRef ds, CFIndex i, CFDictionaryRef *dout),
   CFDictionaryRef d = (void *)AT(ds, i);
   CFTypeRef sps = IS(d, Dictionary) ? DG(d, "Spaces") : 0;
   IF(dout, *dout = d); return IS(sps, Array) ? (CFArrayRef)sps : 0)
static size_t
app_wlist(pid_t pid, struct mak4_app_window *out, size_t cap)
{
	int cid = mak4_skylight_conn(), act = 0;
	CFArrayRef wins, cg;
	struct mak4_app_window buf[64], cb[64];
	size_t n = 0, cn, i;
	CFIndex j;
	if (pid <= 0)
		return 0;
	if ((wins = ax_wins(pid, 0.25f, 0))) {
		for (j = 0; j < CNT(wins) && n < 64; j++) {
			AXUIElementRef w = (void *)AT(wins, j);
			CFArrayRef vals = 0;
			CFTypeRef s = 0, tr = 0;
			struct mak4_app_window e = { 0 };
			int sk = 0, batched = 0;
			if (!AXUIElementCopyMultipleAttributeValues(
				    w, ax_win_attrs(), 0, &vals) &&
			    vals && CNT(vals) == 5) {
				batched = 1, sk = skip_subrole(AT(vals, 0));
				if (!sk) {
					UTF(AT(vals, 1), e.title);
					e.minimized = CFB(AT(vals, 2));
					e.active = !e.minimized &&
					           (CFB(AT(vals, 3)) ||
					            CFB(AT(vals, 4)));
				}
				CFRelease(vals);
			} else {
				REL(vals);
				if ((s = AXS(w, kAXSubroleAttribute)))
					sk = skip_subrole(s), CFRelease(s);
				if (!sk && (tr = AXS(w, kAXTitleAttribute)))
					UTF(tr, e.title), CFRelease(tr);
			}
			if (sk)
				continue;
			e.wid = ax_wid(w);
			if (!e.title[0] && e.wid &&
			    (tr = sls_tit(e.wid, &cid)))
				UTF(tr, e.title), CFRelease(tr);
			if (!e.title[0] && !e.wid)
				continue;
			if (!batched)
				e.minimized = ax_bool(w, A_M),
				e.active = !e.minimized &&
				           (ax_bool(w, kAXMainAttribute) ||
				            ax_bool(w, kAXFocusedAttribute));
			act |= e.active,
				e.space_id = e.wid ? win_sp(e.wid, 0) : 0,
				buf[n++] = e;
		}
		CFRelease(wins);
	}
	if ((cg = copy_cg_wins())) {
		uint32_t seen[64];
		size_t nseen = 0;
		for (i = 0; i < n; i++)
			IF(buf[i].wid, seen[nseen++] = buf[i].wid);
		cn = app_windows_from_cg_skip(pid, cg, sls_tit, win_sp, &cid,
		                              cb, 64, seen, nseen);
		for (i = 0; i < (cn > 64 ? 64 : cn) && n < 64; i++)
			cb[i].active = !act && cb[i].active ? (act = 1) : 0,
			buf[n++] = cb[i];
		CFRelease(cg);
	}
	return IF(out && cap,
	          memcpy(out, buf, (n < cap ? n : cap) * sizeof(*out))),
	       n;
}
FN(static CFArrayRef, copy_ds, (void), int cid = mak4_skylight_conn();
   return sls_load(), sls[1] && cid ? ((CFArrayRef (*)(int))sls[1])(cid) : 0)
static void
sw_sp(int cid, uint64_t tgt)
{
	int (*s2)(int, CFStringRef, uint64_t) = (sls_load(), sls[2]);
	CFArrayRef ds = cid && tgt && s2 ? copy_ds() : 0, sps;
	CFDictionaryRef d;
	CFIndex i, j;
	for (i = 0; ds && i < CNT(ds); i++) {
		CFTypeRef did;
		int f = 0;
		if (!(sps = disp_spaces(ds, i, &d)))
			continue;
		for (j = 0; j < CNT(sps) && !f; j++)
			f = id64(AT(sps, j)) == tgt;
		if (f) {
			did = DG(d, "Display Identifier");
			if (id64(DG(d, "Current Space")) != tgt &&
			    IS(did, String))
				s2(cid, did, tgt);
			break;
		}
	}
	REL(ds);
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static void
act_win(pid_t pid, uint32_t wid)
{
	int (*s3)(const ProcessSerialNumber *, uint32_t, uint32_t) =
		(sls_load(), sls[3]);
	int (*s4)(const ProcessSerialNumber *, const uint8_t *) = sls[4];
	ProcessSerialNumber psn = { 0, 0 };
	uint8_t b[0xf8] = { 0 };
	if (GetProcessForPID(pid, &psn))
		return;
	IF(s3, s3(&psn, wid, 0x200u));
	if (s4 && wid)
		b[4] = 0xf8, b[0x3a] = 0x10, memcpy(b + 0x3c, &wid, 4),
		memset(b + 0x20, 0xff, 0x10), b[8] = 1, s4(&psn, b), b[8] = 2,
		s4(&psn, b);
}
FN(static int, app_unresp, (pid_t pid),
   int (*s5)(int, const ProcessSerialNumber *) = (sls_load(), sls[5]);
   ProcessSerialNumber psn = { 0, 0 }; int cid = mak4_skylight_conn();
   return pid > 0 && cid && s5 && !GetProcessForPID(pid, &psn) &&
          s5(cid, &psn))
#pragma clang diagnostic pop
static void
focus_win(pid_t pid, uint32_t wid)
{
	CFArrayRef wins;
	CFIndex i;
	uint64_t sid;
	int cid = mak4_skylight_conn();
	if (pid <= 0)
		return;
	IF(wid && (sid = win_sp(wid, 0)) && cid, sw_sp(cid, sid));
	if ((wins = ax_wins(pid, 0.35f, 0))) {
		for (i = 0; i < CNT(wins); i++) {
			AXUIElementRef w = (void *)AT(wins, i);
			if ((wid && ax_wid(w) != wid) || (!wid && i))
				continue;
			IF(ax_bool(w, A_M), AXUIElementSetAttributeValue(
						    w, A_M, kCFBooleanFalse));
			AXUIElementSetAttributeValue(w, kAXMainAttribute,
			                             kCFBooleanTrue),
				AXUIElementPerformAction(w, kAXRaiseAction);
			break;
		}
		CFRelease(wins);
	}
	act_win(pid, wid);
}
static void
expose_or_focus(pid_t pid)
{
	int (*en)(int) = dlsym(RTLD_DEFAULT, "CGSIsSymbolicHotKeyEnabled");
	int (*val)(int, uint16_t *, uint16_t *, uint32_t *) =
		dlsym(RTLD_DEFAULT, "CGSGetSymbolicHotKeyValue");
	uint16_t ch = 0, vk = 0;
	uint32_t mod = 0;
	CGEventSourceRef src;
	CGEventRef dn = 0, up = 0;
	if (en && val && en(33) && !val(33, &ch, &vk, &mod) && vk != 0xFFFF) {
		src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
		dn = CGEventCreateKeyboardEvent(src, (CGKeyCode)vk, 1);
		up = CGEventCreateKeyboardEvent(src, (CGKeyCode)vk, 0);
		if (dn && up)
			CGEventSetFlags(dn, mod), CGEventSetFlags(up, mod),
				CGEventPost(kCGHIDEventTap, dn),
				CGEventPost(kCGHIDEventTap, up);
		REL(dn), REL(up), REL(src);
	}
	IF(!dn || !up, focus_win(pid, 0));
}
static int
app_wstate(pid_t pid)
{
	CFArrayRef wins, sps;
	CFIndex i;
	uint32_t wid;
	int on, off = 0;
	if (pid <= 0 || !(wins = copy_cg_wins()))
		return 0;
	for (i = 0; i < CNT(wins); i++) {
		if (!cg_norm((void *)AT(wins, i), pid, 0, &wid, &on))
			continue;
		if (on)
			return CFRelease(wins), 1;
		if (!off && (sps = mak4_window_spaces(wid)))
			off = CNT(sps) > 0, CFRelease(sps);
	}
	return CFRelease(wins), off ? 2 : 0;
}
static int
cmd_n(AXUIElementRef el, int d)
{
	CFArrayRef ch;
	CFTypeRef c, m;
	CFIndex i;
	int ok = 0, mods = -1;
	if (!d) {
		if (!(c = AXS(el, kAXMenuItemCmdCharAttribute)))
			return 0;
		if (!CFStringCompare(c, CFSTR("N"), 0) &&
		    (m = ax_get(el, kAXMenuItemCmdModifiersAttribute,
		                CFNumberGetTypeID())))
			ok = NGV(m, Int, &mods) && !mods &&
			     ax_bool(el, kAXEnabledAttribute) &&
			     !AXUIElementPerformAction(el, kAXPressAction),
			CFRelease(m);
		return CFRelease(c), ok;
	}
	if (!(ch = (CFArrayRef)ax_get(el, kAXChildrenAttribute,
	                              CFArrayGetTypeID())))
		return 0;
	for (i = (d == 3); i < CNT(ch) && !ok; i++)
		ok = cmd_n((void *)AT(ch, i), d - 1);
	return CFRelease(ch), ok;
}
static void
present_win(pid_t pid)
{
	AXUIElementRef app = 0;
	CFArrayRef a;
	CFTypeRef bar;
	CFIndex i;
	int res = 0;
	if (pid <= 0 || app_wstate(pid) == 1)
		return;
	if ((a = ax_wins(pid, 0.5f, &app))) {
		for (i = 0; i < CNT(a) && !res; i++) {
			AXUIElementRef w = (void *)AT(a, i);
			if (ax_bool(w, A_M) &&
			    !AXUIElementSetAttributeValue(w, A_M,
			                                  kCFBooleanFalse))
				AXUIElementPerformAction(w, kAXRaiseAction),
					res = 1;
		}
		CFRelease(a);
	}
	if (app && !res && (bar = ax_get(app, kAXMenuBarAttribute, 0)))
		cmd_n((void *)bar, 3), CFRelease(bar);
	REL(app);
}
FN(static CFStringRef, user_uuid, (CFTypeRef d), int t = 0; CFTypeRef u;
   return IS(d, Dictionary) && !(DN(d, CFSTR("type"), Int, &t) && t) &&
                          IS((u = DG(d, "uuid")), String) ?
                  u :
                  0)
static uint64_t
sp_id(CFArrayRef ds, CFStringRef su)
{
	CFIndex i, j;
	CFArrayRef sps;
	for (i = 0; ds && su && CFStringGetLength(su) && i < CNT(ds); i++)
		if ((sps = disp_spaces(ds, i, 0)))
			for (j = 0; j < CNT(sps); j++) {
				CFDictionaryRef s = (void *)AT(sps, j);
				CFTypeRef u =
					IS(s, Dictionary) ? DG(s, "uuid") : 0;
				if (IS(u, String) && SAME(u, su))
					return id64(s);
			}
	return 0;
}
static void
push_ch(struct mak4_space_choice *out, size_t cap, size_t *cnt, int k, int chk,
        int dp, int dk, uint64_t sid, CFStringRef uuid)
{
	static const char *const f[6] = { "All Desktops",
	                                  "This Desktop",
	                                  "Desktop on Display %d",
	                                  "Desktop %d on Display %d",
	                                  "None",
	                                  "Desktop %d" };
	struct mak4_space_choice it = { k, chk, dp, dk, sid, "", "" };
	IF(uuid, UTF(uuid, it.space_uuid));
	snprintf(it.title, sizeof(it.title),
	         f[k == 4 && dp <= 0 ? 5 : (k >= 1 && k <= 5 ? k - 1 : 4)],
	         k == 3 ? dp : dk, dp);
	IF(*cnt < cap && out, out[*cnt] = it), (*cnt)++;
}
size_t
mak4_dock_space_menu_build(CFArrayRef ds, CFStringRef bu,
                           struct mak4_space_choice *out, size_t cap, int *vo)
{
	CFIndex i, j;
	size_t vd = 0, tu = 0, cnt = 0;
	int any = 0, base = 0, dn = 0;
	if (IF(vo, *vo = 0), !ds)
		return 0;
	for (i = 0; i < CNT(ds); i++) {
		CFArrayRef sps = disp_spaces(ds, i, 0);
		if (sps)
			for (vd++, j = 0; j < CNT(sps); j++)
				tu += user_uuid(AT(sps, j)) != 0;
	}
	if (!vd || (vd == 1 && tu <= 1))
		return 0;
	IF(vo, *vo = 1), any = SAME(bu, CFSTR("AllSpaces"));
	push_ch(out, cap, &cnt, 1, any, 0, 0, 0, CFSTR("AllSpaces"));
	for (i = 0; i < CNT(ds); i++) {
		CFDictionaryRef d;
		CFArrayRef sps = disp_spaces(ds, i, &d);
		CFTypeRef cur;
		CFStringRef cu, u;
		int idx = base, chk;
		if (!sps)
			continue;
		dn++, cur = DG(d, "Current Space");
		if ((cu = user_uuid(cur)))
			chk = SAME(bu, cu), any |= chk,
			push_ch(out, cap, &cnt, vd == 1 ? 2 : 3, chk, dn, 0,
			        id64(cur), cu);
		for (j = 0; j < CNT(sps); j++)
			if ((u = user_uuid(AT(sps, j))) &&
			    (++idx, bu && SAME(u, bu) && !SAME(u, cu)))
				push_ch(out, cap, &cnt, 4, 1, vd == 1 ? 0 : dn,
				        idx, id64(AT(sps, j)), u),
					any = 1, bu = 0;
		base = idx;
	}
	return push_ch(out, cap, &cnt, 5, !any, 0, 0, 0, 0), cnt;
}
CFDictionaryRef
mak4_dock_ws_bindings_build(CFDictionaryRef ab, CFArrayRef ds)
{
	CFMutableDictionaryRef out = CFDM();
	CFIndex n, i;
	const void **ks, **vs;
	int64_t rv;
	CFNumberRef num;
	if (!out || !IS(ab, Dictionary) || !ds ||
	    !(n = CFDictionaryGetCount(ab)) ||
	    !(ks = malloc((size_t)n * 2 * sizeof(*ks))))
		return out;
	for (vs = ks + n, CFDictionaryGetKeysAndValues(ab, ks, vs), i = 0;
	     i < n; i++)
		if (IS(ks[i], String) && IS(vs[i], String)) {
			if (SAME(vs[i], CFSTR("AllSpaces")))
				CFDictionarySetValue(out, ks[i],
				                     CFSTR("Sticky"));
			else if ((rv = (int64_t)sp_id(ds, vs[i])) > 0 &&
			         (num = CFNumberCreate(0, kCFNumberSInt64Type,
			                               &rv)))
				CFDictionarySetValue(out, ks[i], num),
					CFRelease(num);
		}
	return free(ks), out;
}
FN(static id, norm_url, (id u), id p; id f; if (!u) return 0;
   if (!MB(u, "isFileURL")) return MID(u, "absoluteString");
   p = MID(STD(u), "path"),
   f = p ? M2(CLS("NSURL"), "fileURLWithPath:isDirectory:", id, p, BOOL, NO) :
           0;
   return f ? MID(f, "absoluteString") : 0)
FN(static id, norm_s, (id v), id t = SVAL(v); id u;
   return L(t) && (u = URLS(t)) && L(MID(u, "scheme")) ? norm_url(u) : 0)
FN(void, mak4_task_model_changed, (struct mak4_task_model_state * s),
   s->generation++, s->structural = 1)
FN(void, mak4_task_model_notice, (struct mak4_task_model_state * s, id n),
   if (!n || (!EQ(n, NSWorkspaceDidActivateApplicationNotification) &&
              !EQ(n, NSWorkspaceDidDeactivateApplicationNotification))) TMC(s))
static int
prepare_model(struct mak4_task_model_state *s, id src, id prev, size_t rev,
              id *out)
{
	id app, next = 0, pid, it, cp, u, path;
	uint64_t gen;
	pid_t act = 0;
	size_t i, n = C(prev);
	int st, sel, known = 0;
	if (!s->structural && (app = MID(src, "activeApplication")) &&
	    ML(app, "activationPolicy") == 0) {
		act = PID(app), pid = NI(act), u = MID(app, "bundleURL");
		path = u ? MID(STD(u), "path") : 0;
		for (i = 0; path && i < n && !known; i++)
			if (mak4_has(G((it = A(prev, i)), "pids"), pid))
				u = URLS(G(it, "url")),
				known = u && EQ(MID(STD(u), "path"), path),
				i = n;
		IF(!known, TMC(s));
	}
	st = s->structural, gen = s->generation;
	if (st)
		next = MID(src, "snapshot");
	else {
		for (pid = NI(act), i = 0; i < n; i++)
			if ((it = A(prev, i)) &&
			    F(it, "active") !=
			            (sel = act > 0 &&
			                   mak4_has(G(it, "pids"), pid)))
				IF(!next, next = MCY(prev)),
					cp = MCY(it), PB(cp, "active", sel),
					REPL(next, i, cp);
		next = next ? (cp = mak4_copy(next), CFRelease(next),
		               mak4_ar(cp)) :
		              prev;
	}
	if (!next || MSG(size_t, src, "revision") != rev)
		return 0;
	IF(s->generation == gen, s->structural = 0);
	return next != prev && (!st || !EQ(next, prev)) ? (*out = next, 1) : 0;
}
FN(int, mak4_task_model_prepare,
   (struct mak4_task_model_state * s, id src, id *out),
   id prev = MID(src, "items");
   size_t rev = MSG(size_t, src, "revision"); __block int ok = 0;
   return mak4_try_block(
		  ^{
		    ok = prepare_model(s, src, prev, rev, out);
		  },
		  0) ?
                  (TMC(s), 0) :
                  ok)
static long
find_tile(id rows, id target, id bundle)
{
	static const CFStringRef ks[2] = { CFSTR("file-data"), CFSTR("url") };
	id want = norm_url(target), row, d, res, sub, s;
	size_t i, n = C(rows);
	int j;
	for (i = 0; i < n; i++) {
		if (!KD((row = A(rows, i))) || !KD((d = G(row, "tile-data"))))
			continue;
		if (L(bundle) && EQ(G(d, "bundle-identifier"), bundle))
			return (long)i;
		if (!want)
			continue;
		for (res = RBM(G(d, "book")), j = 0; j < 2 && !res; j++)
			if (KD((sub = mak4_get_key(d, ks[j]))) &&
			    KS((s = G(sub, "_CFURLString"))))
				res = URLS(s);
		if (EQ(norm_url(res), want))
			return (long)i;
	}
	return -1;
}
id
mak4_dock_update_other_rows(id rows, id target, id k, id val, int rem)
{
	id next, rc, td, dc, res;
	long found;
	if (!target || !KA(rows))
		return 0;
	next = MCY(rows);
	if ((found = find_tile(next, target, 0)) < 0 ||
	    (!rem && (!L(k) || !val)))
		return CFRelease(next), (id)0;
	if (rem)
		SU(next, "removeObjectAtIndex:", (size_t)found);
	else
		rc = MCY(A(next, (size_t)found)), td = G(rc, "tile-data"),
		dc = KD(td) ? MCY(td) : MDIC, mak4_set(dc, k, val),
		P(rc, "tile-data", dc), CFRelease(dc),
		REPL(next, (size_t)found, rc);
	return res = mak4_copy(next), CFRelease(next), mak4_ar(res);
}
FN(static void, on_main, (mak4_wbox w, void (^fn)(id)), dispatch_async(DQ, ^{
     id o = mak4_wbox_load(w);
     IF(o, (fn(o), CFRelease(o)));
   }))
FN(static void, obs_fire, (mak4_wbox w, const char *tag, void (^fn)(id)),
   id o = mak4_wbox_load(w);
   if (o) mak4_try_log(tag,
                       ^{
			 fn(o);
		       }),
   CFRelease(o))
static size_t
menu_source_best_index(CGImageSourceRef src, size_t want)
{
	size_t n = CGImageSourceGetCount(src), i, best = 0;
	size_t best_ge = SIZE_MAX, best_lt = 0, best_ge_i = 0, best_lt_i = 0;

	if (n <= 1)
		return 0;
	for (i = 0; i < n; i++) {
		CFDictionaryRef p =
			CGImageSourceCopyPropertiesAtIndex(src, i, 0);
		CFNumberRef nw, nh;
		int iw = 0, ih = 0;
		size_t side;

		if (!p)
			continue;
		nw = CFDictionaryGetValue(p, kCGImagePropertyPixelWidth);
		nh = CFDictionaryGetValue(p, kCGImagePropertyPixelHeight);
		if (nw)
			CFNumberGetValue(nw, kCFNumberIntType, &iw);
		if (nh)
			CFNumberGetValue(nh, kCFNumberIntType, &ih);
		CFRelease(p);
		if (iw <= 0 || ih <= 0)
			continue;
		side = (size_t)(iw > ih ? iw : ih);
		if (side >= want && side < best_ge)
			best_ge = side, best_ge_i = i;
		else if (side < want && side > best_lt)
			best_lt = side, best_lt_i = i;
	}
	if (best_ge != SIZE_MAX)
		best = best_ge_i;
	else if (best_lt > 0)
		best = best_lt_i;
	return best;
}
static CGImageRef
menu_thumb_from_source(CGImageSourceRef src, size_t max_px)
{
	CFNumberRef num;
	CFDictionaryRef opts;
	CGImageRef cg = 0;
	int px;
	const void *ks[4], *vs[4];

	if (!src || !max_px)
		return 0;
	px = max_px > INT_MAX ? INT_MAX : (int)max_px;
	if ((num = CFNumberCreate(0, kCFNumberIntType, &px))) {
		ks[0] = kCGImageSourceCreateThumbnailFromImageAlways;
		vs[0] = kCFBooleanTrue;
		ks[1] = kCGImageSourceThumbnailMaxPixelSize;
		vs[1] = num;
		ks[2] = kCGImageSourceShouldCache;
		vs[2] = kCFBooleanFalse;
		ks[3] = kCGImageSourceCreateThumbnailWithTransform;
		vs[3] = kCFBooleanTrue;
		opts = CFDictionaryCreate(0, ks, vs, 4,
		                          &kCFTypeDictionaryKeyCallBacks,
		                          &kCFTypeDictionaryValueCallBacks);
		CFRelease(num);
		if (opts) {
			cg = CGImageSourceCreateThumbnailAtIndex(
				src, menu_source_best_index(src, max_px),
				opts);
			CFRelease(opts);
		}
	}
	return cg;
}
static CGImageRef
menu_decode_thumb_path(id path, size_t max_px)
{
	const char *p = mak4_fsrep(path);
	CFURLRef url;
	CGImageSourceRef src;
	CGImageRef cg = 0;

	if (!p || !*p)
		return 0;
	url = CFURLCreateFromFileSystemRepresentation(0, (const UInt8 *)p,
	                                              (CFIndex)strlen(p), 0);
	if (!url)
		return 0;
	if ((src = CGImageSourceCreateWithURL(url, 0))) {
		cg = menu_thumb_from_source(src, max_px);
		CFRelease(src);
	}
	CFRelease(url);
	return cg;
}
static CGImageRef
menu_decode_thumb_data(id data, size_t max_px)
{
	CGImageSourceRef src;
	CGImageRef cg = 0;

	if (!data || !(src = CGImageSourceCreateWithData((CFDataRef)data, 0)))
		return 0;
	cg = menu_thumb_from_source(src, max_px);
	CFRelease(src);
	return cg;
}
static CGContextRef
menu_bitmap_ctx(size_t w, size_t h)
{
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx;

	if (!cs)
		return 0;
	ctx = CGBitmapContextCreate(
		0, w, h, 8, w * 4, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	return ctx;
}
static CGImageRef
menu_nsimage_cg(id src, double pt, double sc, int proposed)
{
	size_t pw = (size_t)lround(pt * sc), ph = pw;
	CGRect prop = CGRectMake(0, 0, pt, pt), dst = prop;
	CGContextRef ctx;
	CGImageRef raw = 0, out = 0;
	id gc, cur;

	if (!src || !pw || !(ctx = menu_bitmap_ctx(pw, ph)))
		return 0;
	CGContextScaleCTM(ctx, sc, sc);
	gc = CLS("NSGraphicsContext");
	cur = M2(gc, "graphicsContextWithCGContext:flipped:", CGContextRef,
	         ctx, BOOL, NO);
	MV(gc, "saveGraphicsState");
	S(gc, "setCurrentContext:", cur);
	if (proposed)
		raw = MSG3(CGImageRef, src,
		           "CGImageForProposedRect:context:hints:", CGRect *,
		           &prop, id, cur, id, 0);
	if (raw && CGImageGetWidth(raw) && CGImageGetHeight(raw)) {
		out = CGImageRetain(raw);
	} else {
		CGSize sz = MSG(CGSize, src, "size");
		if (sz.width > 0 && sz.height > 0) {
			double f = fmin(pt / sz.width, pt / sz.height);
			double dw = sz.width * f, dh = sz.height * f;
			dst = CGRectMake((pt - dw) / 2.0, (pt - dh) / 2.0, dw,
			                 dh);
		}
		CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
		MSG4(void, src,
		     "drawInRect:fromRect:operation:fraction:", CGRect, dst,
		     CGRect, CGRectZero, size_t, 1, CGFloat, 1.0);
		out = CGBitmapContextCreateImage(ctx);
	}
	MV(gc, "restoreGraphicsState");
	CGContextRelease(ctx);
	return out;
}
static CGImageRef
menu_isicon_cg(id icon, double pt, double sc)
{
	Class dc = objc_getClass("ISImageDescriptor");
	id alloc_dc, desc = 0, isimg;
	CGImageRef cg = 0;

	if (!icon || !dc)
		return 0;
	alloc_dc = MID((id)dc, "alloc");
	if (alloc_dc) {
		if (mak4_responds(alloc_dc, "initWithSize:scale:"))
			desc = M2(alloc_dc, "initWithSize:scale:", CGSize,
			          CGSizeMake(pt, pt), double, sc);
		else
			CFRelease(alloc_dc);
	}
	if (desc && mak4_responds(icon, "prepareImageForDescriptor:")) {
		isimg = M1(icon, "prepareImageForDescriptor:", desc);
		if (isimg && mak4_responds(isimg, "CGImage")) {
			CGImageRef raw = MSG(CGImageRef, isimg, "CGImage");
			if (raw && CGImageGetWidth(raw) &&
			    CGImageGetHeight(raw))
				cg = CGImageRetain(raw);
		}
	}
	if (desc)
		CFRelease(desc);
	return cg;
}
static CGImageRef
menu_fetch_file_cg(id path, double pt, double sc)
{
	Class ic_cls = objc_getClass("ISIcon");
	CGImageRef cg = 0;
	id u, ic;

	if (ic_cls && path &&
	    (u = M1(CLS("NSURL"), "fileURLWithPath:", path))) {
		id alloc_ic = MID((id)ic_cls, "alloc"), icon = 0;
		if (alloc_ic) {
			if (mak4_responds(alloc_ic, "initWithURL:"))
				icon = M1(alloc_ic, "initWithURL:", u);
			else
				CFRelease(alloc_ic);
		}
		if (icon) {
			cg = menu_isicon_cg(icon, pt, sc);
			CFRelease(icon);
		}
	}
	if (!cg && path && (ic = M1(WS, "iconForFile:", path)))
		cg = menu_nsimage_cg(ic, pt, sc, 1);
	return cg;
}
static CGImageRef
menu_fetch_hfs_cg(uint32_t hfs, double pt, double sc)
{
	Class ic_cls = objc_getClass("ISIcon");
	CGImageRef cg = 0;
	char tag[5];
	id ut, v, ic;

	int ascii = 1, k;

	tag[0] = (char)((hfs >> 24) & 0xff);
	tag[1] = (char)((hfs >> 16) & 0xff);
	tag[2] = (char)((hfs >> 8) & 0xff);
	tag[3] = (char)(hfs & 0xff);
	tag[4] = 0;
	for (k = 0; k < 4; k++)
		if ((unsigned char)tag[k] < 0x20 ||
		    (unsigned char)tag[k] >= 0x7f)
			ascii = 0;
	if (ic_cls && ascii && CLS("UTType") &&
	    (ut = M3(CLS("UTType"), "typeWithTag:tagClass:conformingToType:",
	             id, STR(tag), id, STR("com.apple.ostype"), id, 0)) &&
	    !MB(ut, "isDynamic")) {
		id tid = MID(ut, "identifier");
		id alloc_ic = tid ? MID((id)ic_cls, "alloc") : 0, icon = 0;
		if (alloc_ic) {
			if (mak4_responds(alloc_ic, "initWithType:"))
				icon = M1(alloc_ic, "initWithType:", tid);
			else
				CFRelease(alloc_ic);
		}
		if (icon) {
			cg = menu_isicon_cg(icon, pt, sc);
			CFRelease(icon);
		}
	}
	if (!cg && (v = NSFileTypeForHFSTypeCode(hfs)) &&
	    (ic = M1(WS, "iconForFileType:", v)))
		cg = menu_nsimage_cg(ic, pt, sc, 1);
	return cg;
}
static id
menu_wrap_cg(CGImageRef cg, size_t max_px)
{
	size_t sw, sh;
	CGImageRef fit = 0;
	id img = 0;

	if (!cg)
		return 0;
	sw = CGImageGetWidth(cg);
	sh = CGImageGetHeight(cg);
	if (!sw || !sh)
		return 0;
	if (sw <= max_px && sh <= max_px) {
		fit = CGImageRetain(cg);
	} else {
		double s = (double)max_px / (double)(sw > sh ? sw : sh);
		size_t dw = (size_t)lround((double)sw * s);
		size_t dh = (size_t)lround((double)sh * s);
		CGContextRef ctx;

		if (!dw)
			dw = 1;
		if (!dh)
			dh = 1;
		if ((ctx = menu_bitmap_ctx(dw, dh))) {
			CGContextSetInterpolationQuality(ctx,
			                                 kCGInterpolationHigh);
			CGContextDrawImage(
				ctx,
				CGRectMake(0, 0, (CGFloat)dw, (CGFloat)dh),
				cg);
			fit = CGBitmapContextCreateImage(ctx);
			CGContextRelease(ctx);
		}
	}
	if (fit) {
		img = M2(MID(CLS("NSImage"), "alloc"),
		         "initWithCGImage:size:", CGImageRef, fit, CGSize,
		         CGSizeMake(16, 16));
		CGImageRelease(fit);
	}
	return img;
}

static id
cached_icon(int kind, uint32_t hfs, id obj)
{
	enum {
		MENU_ICON_PX = 32
	};
	struct icon_lru_entry {
		int kind;
		uint32_t hfs;
		uint64_t hash;
		size_t len;
		id path, img;
	};
	static struct icon_lru_entry lru[64];
	static size_t cnt;
	struct icon_lru_entry tmp;
	uint64_t h = 14695981039346656037ULL;
	size_t len = 0, i;
	id img = 0, ic = 0;
	CGImageRef cg = 0;
	void *pool;

	if (kind == 3) {
		const unsigned char *b =
			MSG(const unsigned char *, obj, "bytes");
		if (!b || !(len = L(obj)))
			return 0;
		for (i = 0; i < len; i++)
			h = (h ^ b[i]) * 1099511628211ULL;
	} else if (kind < 2 && !obj)
		return 0;
	for (i = cnt; i-- > 0;)
		if (lru[i].kind == kind &&
		    (kind == 2 ? lru[i].hfs == hfs :
		     kind == 3 ? lru[i].hash == h && lru[i].len == len :
		                 EQ(lru[i].path, obj))) {
			img = lru[i].img;
			mak4_lru_promote(lru, sizeof(tmp), cnt, i, &tmp);
			return img;
		}
	pool = objc_autoreleasePoolPush();
	if (kind == 2)
		cg = menu_fetch_hfs_cg(hfs, 16.0, 2.0);
	else if (kind == 3) {
		cg = menu_decode_thumb_data(obj, MENU_ICON_PX);
		if (!cg && (ic = M1(MID(CLS("NSImage"), "alloc"),
		                    "initWithData:", obj)))
			cg = menu_nsimage_cg(ic, 16.0, 2.0, 0), CFRelease(ic);
	} else if (!kind) {
		cg = menu_decode_thumb_path(obj, MENU_ICON_PX);
		if (!cg && (ic = M1(MID(CLS("NSImage"), "alloc"),
		                    "initWithContentsOfFile:", obj)))
			cg = menu_nsimage_cg(ic, 16.0, 2.0, 0), CFRelease(ic);
		if (!cg && B1(FM, "fileExistsAtPath:", obj))
			cg = menu_fetch_file_cg(obj, 16.0, 2.0);
	} else
		cg = menu_fetch_file_cg(obj, 16.0, 2.0);
	img = menu_wrap_cg(cg, MENU_ICON_PX);
	if (cg)
		CGImageRelease(cg);
	objc_autoreleasePoolPop(pool);
	if (!img)
		return 0;
	if (cnt == 64)
		mak4_rel(lru[0].path), mak4_rel(lru[0].img),
			mak4_lru_shift(lru, sizeof(*lru), 64), cnt--;
	tmp = (struct icon_lru_entry){
		kind, hfs, h, len, kind < 2 ? mak4_copy(obj) : 0, img
	};
	return lru[cnt++] = tmp, img;
}
FN(static void, set_mi_img, (id e, id ic), static int chk, vis;
   if (!ic) return; S(e, "setImage:", ic);
   IF(!chk, (chk = 1, vis = mak4_responds(e, "setPreferredImageVisibility:")));
   IF(vis, SL(e, "setPreferredImageVisibility:", 1)))
FN(static void, rm_obs, (id nc, id *slot),
   IF(*slot, (S(nc, "removeObserver:", *slot), mak4_assign(slot, 0))))
FN(static void, add_submenu, (id menu, const char *title, id sub),
   S(M3(menu, "addItemWithTitle:action:keyEquivalent:", id, STR(title), SEL, 0,
        id, STR("")),
     "setSubmenu:", sub))
FN(static void, open_url_ws, (int is_app, id url, id cfg, void (^cb)(id, id)),
   MSG3(void, WS,
        is_app ? "openApplicationAtURL:configuration:completionHandler:" :
                 "openURL:configuration:completionHandler:",
        id, url, id, cfg, void (^)(id, id), cb))
static id
cached_mark_img(int w)
{
	static id c[2];
	id img, cfg, st;
	if (c[w])
		return c[w];
	img = M2(CLS("NSImage"),
	         "imageWithSystemSymbolName:accessibilityDescription:", id,
	         STR(w ? "circle.fill" : "diamond.fill"), id,
	         STR(w ? "Edited" : "Minimized"));
	if (img && w && CLS("NSImageSymbolConfiguration") &&
	    (cfg = M2(CLS("NSImageSymbolConfiguration"),
	              "configurationWithPointSize:weight:", double, 6.0,
	              double, NSFontWeightBold)) &&
	    (st = M1(img, "imageWithSymbolConfiguration:", cfg)))
		img = st;
	return img ? (AS(c[w], img), c[w]) : 0;
}
FN(static void, set_mixed, (id e, int w), SS(e, -1L),
   S(e, "setMixedStateImage:", cached_mark_img(w)))
FN(static id, new_mi, (id t, const char *sel),
   return mak4_ar(M3(MID(CLS("NSMenuItem"), "alloc"),
                     "initWithTitle:action:keyEquivalent:", id,
                     t ? t : STR(""), SEL, sel ? SRN(sel) : 0, id, STR(""))))
FN(static id, new_menu, (id t),
   id m = M1(MID(CLS("NSMenu"), "alloc"), "initWithTitle:", t ? t : STR(""));
   return SB(m, "setAutoenablesItems:", NO), mak4_ar(m))
FN(static id, sec_hdr, (id t), id s = t ? t : STR(""); id it;
   return mak4_responds(CLS("NSMenuItem"), "sectionHeaderWithTitle:") ?
                  M1(CLS("NSMenuItem"), "sectionHeaderWithTitle:", s) :
                  (it = new_mi(s, 0), SE(it, NO), it))
FN(static id, fmt_cf, (CFStringRef fmt, id a, id b),
   CFStringRef s = CFStringCreateWithFormat(0, 0, fmt, a, b);
   return s ? mak4_ar((id)s) : STR(""))
static id
merge_ins(id items, id by_url, id url, const char *role, id lbl, id bid,
          int pers, int rec, id fb)
{
	static const char *const bk[5] = { "running", "active", "hidden",
	                                   "persistent", "recent" };
	id it = url ? OK(by_url, url) : 0;
	int i;
	if (!it) {
		it = mak4_dict(), P(it, "id", url ? url : fb),
		P(it, "role", STR(role));
		P(it, "label", lbl ? lbl : STR("")), P(it, "pids", mak4_arr());
		for (i = 0; i < 5; i++)
			PB(it, bk[i], 0);
		IF(url, (P(it, "url", url), mak4_set(by_url, url, it)));
		IF(L(bid), P(it, "bundleIdentifier", bid)),
			mak4_add(items, it);
	}
	return IF(pers, PB(it, "persistent", 1)), IF(rec, PB(it, "recent", 1)),
	       it;
}
static void
merge_tiles(id items, id by_url, id bms, id src, int other, int pers, int rec,
            id pfx)
{
	static const char *const sk[4] = { "arrangement", "displayas",
	                                   "showas", "preferreditemsize" };
	size_t i, j, n = C(src);
	id row, d, ty, bk, u, bid, lbl, it, v;
	for (i = 0; i < n; i++) {
		row = DICT(A(src, i)), d = DICT(G(row, "tile-data"));
		if (EQCF((ty = SVAL(G(row, "tile-type"))), "trash-tile"))
			continue;
		bk = G(d, "book"), u = norm_url(RBM(bk));
		IF(u && bms && KDA(bk), mak4_set(bms, u, bk));
		IF(!u, u = norm_s(G(DICT(G(d, "file-data")), "_CFURLString")));
		IF(!u, u = norm_s(G(DICT(G(d, "url")), "_CFURLString")));
		if (EQCF(ty, "spacer-tile") || EQCF(ty, "small-spacer-tile"))
			v = G(row, "GUID"),
			merge_ins(items, by_url, 0, "spacer", STR(""), 0, pers,
			          0,
			          fmt_cf(CFSTR("%@:spacer:%@"), pfx,
			                 v ? v : NU(i)));
		else if (!other && ((bid = SVAL(G(d, "bundle-identifier"))),
		                    u || L(bid)))
			merge_ins(items, by_url, u, "application",
			          SVAL(G(d, "file-label")), bid, pers, rec,
			          fmt_cf(CFSTR("bundle:%@"),
			                 bid ? bid : STR(""), 0));
		else if (other && u) {
			lbl = SVAL(G(d, "file-label"));
			it = merge_ins(items, by_url, u,
			               EQCF(ty, "directory-tile") ?
			                       "directory" :
			               EQCF(ty, "url-tile") ? "url" :
			                                      "file",
			               lbl ? lbl : SVAL(G(d, "label")), 0, 1,
			               0, STR(""));
			for (j = 0; j < 4; j++)
				IF(KN((v = mak4_get_string(d, sk[j]))),
				   P(it, sk[j], v));
		}
	}
}
static id
di_rp(id s, SEL c)
{
	CFStringRef rk[4] = { CFSTR("persistent-apps"),
	                      CFSTR("persistent-others"), CFSTR("recent-apps"),
	                      CFSTR("show-recents") };
	CFArrayRef ks =
		CFArrayCreate(0, (const void **)rk, 4, &kCFTypeArrayCallBacks);
	CFDictionaryRef p;
	(void)s, (void)c,
		CFPreferencesSynchronize(DOCK, kCFPreferencesCurrentUser,
		                         kCFPreferencesAnyHost);
	p = ks ? CFPreferencesCopyMultiple(ks, DOCK, kCFPreferencesCurrentUser,
	                                   kCFPreferencesAnyHost) :
	         0;
	return REL(ks), p ? mak4_ar((id)p) : MC("NSDictionary", "dictionary");
}
FN(static long, cmp_pid, (id a, id b, void *ctx), return (void)ctx,
   (I32(G(a, "pid")) > I32(G(b, "pid"))) -
           (I32(G(a, "pid")) < I32(G(b, "pid"))))
static id
di_ra(id s, SEL c)
{
	id apps = mak4_arr(), fr = MID(WS, "frontmostApplication");
	id run = MID(WS, "runningApplications"), a, rec, nm, u, bid;
	pid_t act = fr ? PID(fr) : 0, pid;
	size_t i, n = C(run);
	for ((void)s, (void)c, i = 0; i < n; i++) {
		if (ML((a = A(run, i)), "activationPolicy") != 0 ||
		    MB(a, "isTerminated"))
			continue;
		pid = PID(a), nm = MID(a, "localizedName"), rec = mak4_dict();
		P(rec, "pid", NI(pid)), P(rec, "label", nm ? nm : STR(""));
		PB(rec, "active", pid == act),
			PB(rec, "hidden", MB(a, "isHidden"));
		IF((u = MID(a, "bundleURL")),
		   P(rec, "url", MID(u, "absoluteString")));
		IF((bid = MID(a, "bundleIdentifier")),
		   P(rec, "bundleIdentifier", bid));
		mak4_add(apps, rec);
	}
	return MV2(apps,
	           "sortUsingFunction:context:", long (*)(id, id, void *),
	           cmp_pid, void *, 0),
	       apps;
}
static id
item_by_id(id self, id ident)
{
	id items = ST(self)->items, c;
	size_t i, n = ident ? C(items) : 0;
	for (i = 0; i < n; i++)
		if (EQ(G((c = A(items, i)), "id"), ident))
			return c;
	return 0;
}
static void
do_publish(id self)
{
	struct di_state *s = ST(self);
	id next = 0;
	if (!MT) {
		on_main(s->weak, ^(id o) {
		  do_publish(o);
		});
		return;
	}
	if (!mak4_task_model_prepare(&s->ms, self, &next))
		return;
	AS(s->items, next), s->rev++;
	mak4_try_log("dock-items publish", ^{
	  id ks = mak4_copy(MID(s->subs, "allKeys"));
	  chg_blk cb;
	  size_t i, n;
	  IF(s->changed, s->changed(s->items, s->rev));
	  for (i = 0, n = C(ks); i < n; i++)
		  IF((cb = (chg_blk)OK(s->subs, A(ks, i))),
		     cb(s->items, s->rev));
	  CFRelease(ks);
	});
}
static void
do_schedule(id self)
{
	struct di_state *s = ST(self);
	size_t gen = s->gen;
	if (s->started && !s->pending && (s->pending = 1))
		on_main(s->weak, ^(id o) {
		  if (ST(o)->gen == gen)
			  ST(o)->pending = 0,
			  mak4_try_log("dock-items schedule", ^{
			    IF(ST(o)->started, do_publish(o));
			  });
		});
}
static void
watch_prefs_vnode(id self)
{
	struct di_state *s = ST(self);
	mak4_wbox w = s->weak;
	size_t gen = s->gen;
	const char *pp = mak4_fsrep(s->ppath), *dp = mak4_fsrep(s->pdir_path);
	int fd = -1, is_file = 0;
	unsigned long mask;
	dispatch_source_t src;
	mak4_cancel_source(&s->pdir);
	if (!s->started)
		return;
	if (pp && (fd = open(pp, O_EVTONLY | O_CLOEXEC)) >= 0)
		is_file = 1;
	else if (!dp || (fd = open(dp, O_EVTONLY | O_CLOEXEC)) < 0)
		return;
	mask = is_file ? (DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME |
	                  DISPATCH_VNODE_WRITE | DISPATCH_VNODE_ATTRIB) :
	                 DISPATCH_VNODE_WRITE;
	if (!(src = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE,
	                                   (uintptr_t)fd, mask, DQ))) {
		close(fd);
		return;
	}
	s->pdir = src;
	dispatch_source_set_event_handler(src, ^{
	  unsigned long fl = dispatch_source_get_data(src);
	  obs_fire(w, is_file ? "dock pref vnode" : "dock pref dir", ^(id o) {
	    struct di_state *os = ST(o);
	    const char *p = mak4_fsrep(os->ppath);
	    if (os->gen != gen || !os->started ||
		(!is_file && (!p || access(p, F_OK))))
		    return;
	    if (!is_file ||
		(fl & (DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME)))
		    watch_prefs_vnode(o);
	    os->pdirty = 1, TMC(&os->ms), do_schedule(o);
	  });
	});
	dispatch_source_set_cancel_handler(src, ^{
	  close(fd);
	});
	dispatch_resume(src);
}
static void login_refresh_async(void);
static void
stop_obs(id self, int full)
{
	struct di_state *s = ST(self);
	id nc;
	size_t i, n;
	if (full && !MT) {
		on_main(s->weak, ^(id o) {
		  stop_obs(o, 1);
		});
		return;
	}
	if (full)
		s->started = s->pending = 0, s->gen++, AS(s->cprefs, 0),
		AS(s->bms, 0);
	if (s->ws_obs) {
		for (nc = mak4_ws_nc(), i = 0, n = C(s->ws_obs); i < n; i++)
			S(nc, "removeObserver:", A(s->ws_obs, i));
		AS(s->ws_obs, 0);
	}
	rm_obs(mak4_nc(), &s->app_obs), rm_obs(mak4_dnc(), &s->pref_obs);
	REL(s->cached_spaces), s->cached_spaces = 0;
	mak4_cancel_source(&s->pdir);
}
static void
begin_obs(id self)
{
	struct di_state *s = ST(self);
	id nms[7] = { NSWorkspaceDidLaunchApplicationNotification,
	              NSWorkspaceDidTerminateApplicationNotification,
	              NSWorkspaceDidActivateApplicationNotification,
	              NSWorkspaceDidDeactivateApplicationNotification,
	              NSWorkspaceDidHideApplicationNotification,
	              NSWorkspaceDidUnhideApplicationNotification,
	              NSWorkspaceActiveSpaceDidChangeNotification };
	id mq = MQ, nc = mak4_ws_nc(), dir, t;
	mak4_wbox w = s->weak;
	int i;
	void (^wsb)(id) = ^(id note) {
	  id nm = note ? MID(note, "name") : 0;
	  obs_fire(w, "workspace observer", ^(id o) {
	    mak4_task_model_notice(&ST(o)->ms, nm), do_schedule(o);
	  });
	};
	void (^spb)(id) = ^(id note) {
	  (void)note;
	  obs_fire(w, "spaces cache invalidate", ^(id o) {
	    REL(ST(o)->cached_spaces), ST(o)->cached_spaces = 0;
	  });
	};
	if (!MT || s->started)
		return;
	for (s->started = 1, s->gen++, AS(s->ws_obs, mak4_arr()), i = 0; i < 7;
	     i++)
		IF((t = mak4_addobs(nc, nms[i], 0, mq, i < 6 ? wsb : spb)),
		   mak4_add(s->ws_obs, t));
	AS(s->app_obs,
	   mak4_addobs(mak4_nc(),
	               NSApplicationDidChangeScreenParametersNotification, 0,
	               mq, spb));
	AS(s->pref_obs,
	   mak4_addobs(mak4_dnc(), STR("com.apple.dock.prefchanged"), 0, mq,
	               ^(id note) {
			 (void)note;
			 obs_fire(w, "dock pref observer", ^(id o) {
			   ST(o)->pdirty = 1, TMC(&ST(o)->ms), do_schedule(o);
			 });
		       }));
	dir = mak4_path_join(NSHomeDirectory(), "Library/Preferences");
	AS(s->pdir_path, dir);
	AS(s->ppath, mak4_path_join(dir, "com.apple.dock.plist"));
	watch_prefs_vnode(self), login_refresh_async(), MV(self, "refresh");
}
FN(static id, di_init, (id self, SEL cmd), static int lk; struct di_state * s;
   if (!(self = MSUPER(id, self, objc_getClass("NSObject"), cmd))) return 0;
   s = ST(self), AS(s->items, EA), s->subs = MDIC,
   s->weak = mak4_wbox_new(self);
   if (!lk) lk = 1, login_refresh_async(); return self)
FN(static id, di_id0, (id s, SEL c),
   return Q("items") ? ST(s)->items : MID(WS, "frontmostApplication"))
FN(static size_t, di_ul0, (id s, SEL c),
   return Q("revision") ? ST(s)->rev :
                          MSG(size_t, CLS("NSEvent"), "modifierFlags"))
static void
di_v0(id s, SEL c)
{
	struct di_state *st = ST(s);
	if (Q("refresh"))
		st->pdirty = 1, TMC(&st->ms), do_publish(s);
	else if (Q("start"))
		st->manual = 1, begin_obs(s);
	else if (Q("stop"))
		st->manual = 0, IF(!C(st->subs), stop_obs(s, 1));
	else {
		id *p[7] = { &st->items, &st->ppath, &st->pdir_path,
		             &st->subs,  &st->bms,   &st->cprefs,
		             &st->badges };
		int i;
		for (stop_obs(s, 0), i = 0; i < 7; i++)
			mak4_assign(p[i], 0);
		REL(st->cached_spaces), st->cached_spaces = 0;
		mak4_assign_block(&st->changed, 0);
		IF(st->weak, (mak4_rel((id)st->weak), st->weak = 0));
		MSUPER(void, s, objc_getClass("NSObject"), c);
	}
}
static id
di_sn(id self, SEL cmd)
{
	struct di_state *s = ST(self);
	id apps, app, badge, items, by_url, pid, u, bid, it, cand, pids, v;
	size_t i, j, n, m;
	int wr;
	(void)cmd;
	if (s->pdirty || !s->cprefs)
		AS(s->cprefs, MID(self, "readPreferences")), s->pdirty = 0;
	IF(!s->bms, s->bms = MDIC), MV(s->bms, "removeAllObjects");
	apps = MID(self, "runningApplications"), items = mak4_arr(),
	by_url = mak4_dict();
	merge_ins(
		items, by_url,
		norm_s(STR("file:///System/Library/CoreServices/Finder.app/")),
		"application", STR("Finder"), STR("com.apple.finder"), 1, 0,
		STR("finder"));
	merge_tiles(items, by_url, s->bms,
	            ARR(G(s->cprefs, "persistent-apps")), 0, 1, 0,
	            STR("persistent-apps"));
	if (!KN((v = G(s->cprefs, "show-recents"))) || mak4_flag(v))
		merge_tiles(items, by_url, s->bms,
		            ARR(G(s->cprefs, "recent-apps")), 0, 0, 1,
		            STR("recent-apps"));
	for (i = 0, n = C(apps); i < n; i++) {
		app = DICT(A(apps, i)), u = norm_s(G(app, "url"));
		bid = SVAL(G(app, "bundleIdentifier")), pid = G(app, "pid");
		if (!KN(pid) || I32(pid) <= 0 || (!u && !L(bid)))
			continue;
		for (it = u ? OK(by_url, u) : 0, j = 0, m = u ? 0 : C(items);
		     j < m; j++)
			if (EQ(G((cand = A(items, j)), "bundleIdentifier"),
			       bid))
				it = it ? (j = m, (id)0) : cand;
		if (!it)
			it = merge_ins(items, by_url, u, "application",
			               SVAL(G(app, "label")), bid, 0, 0,
			               fmt_cf(CFSTR("bundle:%@"),
			                      bid ? bid : STR(""), 0));
		pids = G(it, "pids"),
		IF(!mak4_has(pids, pid), mak4_add(pids, pid));
		wr = F(it, "running"), PB(it, "running", 1);
		PB(it, "active", F(it, "active") || F(app, "active"));
		PB(it, "hidden", (!wr || F(it, "hidden")) && F(app, "hidden"));
		badge = s->badges ? OK(s->badges, pid) : 0;
		IF(!L(badge), badge = SVAL(G(app, "badge")));
		IF(L(badge) && !G(it, "badge"), P(it, "badge", badge));
	}
	merge_tiles(items, by_url, s->bms,
	            ARR(G(s->cprefs, "persistent-others")), 1, 1, 0,
	            STR("other"));
	return items;
}
FN(static id, di_su, (id self, SEL cmd, chg_blk cb),
   struct di_state *s = ST(self);
   id tok; chg_blk cp; if ((void)cmd, !MT) return 0;
   begin_obs(self), tok = MID(MC("NSUUID", "UUID"), "UUIDString");
   IF(cb, (cp = Block_copy(cb), mak4_set(s->subs, tok, (id)cp),
           Block_release(cp), cb(s->items, s->rev)));
   return tok)
FN(static id, di_ame, (id s, SEL c, pid_t pid),
   mach_port_t port = mak4_app_menu_port_for_pid(pid);
   CFAbsoluteTime t0; CFArrayRef own; if ((void)s, (void)c, !port) return 0;
   t0 = CFAbsoluteTimeGetCurrent(), own = mak4_app_menu_copy(port, 80);
   if (own || CFAbsoluteTimeGetCurrent() - t0 >= 0.05) return mak4_ar((id)own);
   mak4_app_menu_invalidate_pid(pid), port = mak4_app_menu_port_for_pid(pid);
   return mak4_ar((id)(port ? mak4_app_menu_copy(port, 80) : 0)))
static id
di_fbw(id s, SEL c, pid_t pid, BOOL active)
{
	struct mak4_app_window w[64];
	size_t n = app_wlist(pid, w, 64), i;
	id list = mak4_arr(), e;
	for ((void)s, (void)c, (void)active, i = 0; i < n && i < 64; i++)
		e = mak4_dict(), P(e, "wid", NU(w[i].wid)),
		P(e, "space", mak4_u64(w[i].space_id)),
		PB(e, "minimized", w[i].minimized),
		PB(e, "active", w[i].active), P(e, "title", STR(w[i].title)),
		mak4_add(list, e);
	return list;
}
#define RC_CACHE_CAP 32
struct rc_entry {
	id bundle;
	int ver;
	ino_t ino;
	off_t size;
	struct timespec mtime;
	id urls, names;
};
static struct rc_entry rc_cache[RC_CACHE_CAP];
static size_t rc_cache_count;

FN(static void, rc_drop, (size_t i), mak4_rel(rc_cache[i].bundle),
   mak4_rel(rc_cache[i].urls), mak4_rel(rc_cache[i].names),
   mak4_lru_shift(&rc_cache[i], sizeof(*rc_cache), rc_cache_count - i),
   rc_cache_count--)
FN(static id, rc_cached_names, (id rec), size_t i;
   for (i = rc_cache_count;
        i-- > 0;) if (rc_cache[i].urls == rec) return rc_cache[i]
           .names;
   return 0)
static id
di_rc(id s, SEL c, id bundle)
{
	static id cls;
	const char *cn =
		"NSDictionary\0NSArray\0NSString\0NSData\0NSNumber\0NSUUID";
	char p[PATH_MAX];
	id low, data, root, items, urls, names, fm, it, vis, u, dp;
	struct stat st;
	int ver = 0;
	size_t i, n;
	if ((void)s, (void)c, !L(bundle))
		return EA;
	low = MID(bundle, "lowercaseString");
	for (i = 0; i < 2 && !ver; i++)
		if (snprintf(p, sizeof(p),
		             "%s/Library/Application Support/"
		             "com.apple.sharedfilelist/"
		             "com.apple.LSSharedFileList."
		             "ApplicationRecentDocuments/%s.sfl%d",
		             mak4_fsrep(NSHomeDirectory()), mak4_utf8(low),
		             4 - (int)i) < (int)sizeof(p) &&
		    !stat(p, &st))
			ver = 4 - (int)i;
	if (!ver)
		return EA;
	for (i = rc_cache_count; i-- > 0;) {
		struct rc_entry *e = &rc_cache[i], tmp;
		if (e->ver == ver && e->ino == st.st_ino &&
		    e->size == st.st_size &&
		    e->mtime.tv_sec == st.st_mtimespec.tv_sec &&
		    e->mtime.tv_nsec == st.st_mtimespec.tv_nsec &&
		    EQ(e->bundle, low)) {
			id out = e->urls;
			mak4_lru_promote(rc_cache, sizeof(tmp), rc_cache_count,
			                 i, &tmp);
			return out;
		}
	}
	if (!(data = M1(CLS("NSData"), "dataWithContentsOfFile:", STR(p))))
		return EA;
	if (!cls)
		for (cls = MC("NSMutableSet", "new"), i = 0; i < 6;
		     i++, cn += strlen(cn) + 1)
			IF(CLS(cn), mak4_add(cls, CLS(cn)));
	root = M3(CLS("NSKeyedUnarchiver"),
	          "unarchivedObjectOfClasses:fromData:error:", id, cls, id,
	          data, id *, 0);
	if (!KD(root) || !KA((items = G(root, "items"))))
		return EA;
	for (urls = mak4_arr(), names = mak4_arr(), fm = FM, i = 0,
	    n = C(items);
	     i < n && C(urls) < 10; i++)
		if (KD((it = A(items, i))) &&
		    (!(vis = G(it, "visibility")) || !I32(vis)) &&
		    (u = RBM(G(it, "Bookmark"))) && MB(u, "isFileURL") &&
		    (dp = MID(u, "path")) && B1(fm, "fileExistsAtPath:", dp))
			mak4_add(urls, u),
				mak4_add(names,
				         M1(fm, "displayNameAtPath:", dp));
	for (i = 0; i < rc_cache_count; i++)
		if (EQ(rc_cache[i].bundle, low)) {
			rc_drop(i);
			break;
		}
	IF(rc_cache_count == RC_CACHE_CAP, rc_drop(0));
	rc_cache[rc_cache_count++] =
		(struct rc_entry){ mak4_copy(low),  ver,
		                   st.st_ino,       st.st_size,
		                   st.st_mtimespec, mak4_copy(urls),
		                   mak4_copy(names) };
	return rc_cache[rc_cache_count - 1].urls;
}
static void
load_plugin_items(CFMutableDictionaryRef plugins, id b, id app, id name,
                  id items)
{
	id path = MID(app, "path"), pl, base, u, cb, m, arr, cp;
	Class ty;
	Protocol *pr;
	size_t i, n;
	if (!path)
		return;
	if (!(pl = (id)GET(plugins, path))) {
		base = MID(b, "builtInPlugInsURL");
		u = base ? M1(base, "URLByAppendingPathComponent:", name) : 0;
		cb = u ? M1(CLS("NSBundle"), "bundleWithURL:", u) : 0;
		ty = cb && MB(cb, "load") ? MSG(Class, cb, "principalClass") :
		                            Nil;
		pr = objc_getProtocol("NSDockTilePlugIn");
		if (!ty ||
		    (pr ? !class_conformsToProtocol(ty, pr) :
		          !class_getInstanceMethod(ty, SRN("setDockTile:"))))
			return;
		pl = MID((id)ty, "new");
		S(pl, "setDockTile:",
		  MID(MC("NSApplication", "sharedApplication"), "dockTile"));
		CFDictionarySetValue(plugins, path, pl), CFRelease(pl);
	}
	m = mak4_responds(pl, "dockMenu") ? MID(pl, "dockMenu") : 0;
	for (arr = m ? MID(m, "itemArray") : 0, i = 0, n = C(arr); i < n; i++)
		cp = mak4_copy(A(arr, i)), mak4_add(items, cp), CFRelease(cp);
}
static id
di_pl(id s, SEL c, id app)
{
	static CFMutableDictionaryRef plugins;
	id b = app ? M1(CLS("NSBundle"), "bundleWithURL:", app) : 0;
	id info = b ? MID(b, "infoDictionary") : 0,
	   name = info ? G(info, "NSDockTilePlugIn") : 0, items;
	if ((void)s, (void)c, !KS(name) || !L(name))
		return EA;
	IF(!plugins, plugins = CFDM()), items = mak4_arr();
	return mak4_try_block(
		       ^{
			 load_plugin_items(plugins, b, app, name, items);
		       },
		       0) ?
	               EA :
	               items;
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static CFMutableSetRef login_urls;
static LSSharedFileListRef login_list;
static int login_ready, login_loading, login_dirty;

static void
login_obs_cb(LSSharedFileListRef list, void *ctx)
{
	(void)list, (void)ctx, login_ready = 0;
	if (login_loading)
		login_dirty = 1;
	else
		login_refresh_async();
}
FN(static LSSharedFileListRef, login_create, (void),
   return LSSharedFileListCreate(0, kLSSharedFileListSessionLoginItems, 0))
static void
login_ensure_list(void)
{
	if (!login_list && (login_list = login_create()))
		LSSharedFileListAddObserver(login_list, CFRunLoopGetMain(),
		                            kCFRunLoopCommonModes,
		                            login_obs_cb, 0);
}
static LSSharedFileListItemRef
login_scan(LSSharedFileListRef list, CFMutableSetRef dst, id want,
           CFArrayRef *keep)
{
	UInt32 seed = 0;
	CFArrayRef items =
		list ? LSSharedFileListCopySnapshot(list, &seed) : 0;
	CFIndex i, n = items ? CNT(items) : 0;
	LSSharedFileListItemRef found = 0, it;
	CFURLRef u;
	id su;
	for (i = 0; i < n && (!want || !found); i++)
		if ((u = LSSharedFileListItemCopyResolvedURL(
			     (it = (void *)AT(items, i)), 3, 0))) {
			su = STD((id)u);
			IF(dst && su, CFSetAddValue(dst, (const void *)su));
			IF(want && EQ(su, want), found = it);
			CFRelease(u);
		}
	return keep ? (void)(*keep = items) : (void)REL(items), found;
}
FN(static CFMutableSetRef, login_copy_urls_sync, (LSSharedFileListRef list),
   CFMutableSetRef set = list ? CFSetCreateMutable(0, 0,
                                                   &kCFTypeSetCallBacks) :
                                0;
   return IF(set, login_scan(list, set, 0, 0)), set)
static void
login_refresh_async(void)
{
	if (login_loading)
		return;
	login_loading = 1, login_dirty = 0;
	dispatch_async(GQ, ^{
	  void *pool = objc_autoreleasePoolPush();
	  LSSharedFileListRef tmp = login_create();
	  CFMutableSetRef set = login_copy_urls_sync(tmp);
	  REL(tmp), objc_autoreleasePoolPop(pool);
	  dispatch_async(DQ, ^{
	    login_loading = 0, login_ensure_list();
	    if (login_dirty)
		    return REL(set), login_dirty = login_ready = 0,
				     login_refresh_async();
	    IF(set, (REL(login_urls), login_urls = set, login_ready = 1));
	  });
	});
}
static int
login_op(id app, int set, int on)
{
	LSSharedFileListRef list;
	CFArrayRef items = 0;
	id want;
	LSSharedFileListItemRef found, add;
	CFMutableSetRef ns;
	if (!app)
		return 0;
	want = STD(app);
	if (!set && want) {
		login_ensure_list();
		if (!login_ready && login_list &&
		    (ns = login_copy_urls_sync(login_list)))
			REL(login_urls), login_urls = ns, login_ready = 1;
		if (login_ready && login_urls)
			return CFSetContainsValue(login_urls,
			                          (const void *)want) != 0;
	}
	if (!(list = login_create()))
		return 0;
	found = login_scan(list, 0, want, &items);
	if (set && on && !found &&
	    (add = LSSharedFileListInsertItemURL(list,
	                                         kLSSharedFileListItemLast, 0,
	                                         0, (CFURLRef)app, 0, 0)))
		CFRelease(add),
			IF(login_urls && want,
			   CFSetAddValue(login_urls, (const void *)want));
	else if (set && !on && found)
		LSSharedFileListItemRemove(list, found),
			IF(login_urls && want,
			   CFSetRemoveValue(login_urls, (const void *)want));
	return REL(items), CFRelease(list), found != 0;
}
#pragma clang diagnostic pop
FN(static BOOL, di_ur, (id s, SEL c, pid_t a), return (void)s, (void)c,
   app_unresp(a) != 0)
FN(static BOOL, di_ol, (id s, SEL c, id a), return (void)s, (void)c,
   login_op(a, 0, 0) != 0)
FN(static CFArrayRef, di_csp, (id self, SEL c), struct di_state *s = ST(self);
   if ((void)c, !s->started) return copy_ds();
   IF(!s->cached_spaces, s->cached_spaces = copy_ds());
   return s->cached_spaces ? (CFArrayRef)CFRetain(s->cached_spaces) : 0)
FN(static id, di_id1, (id s, SEL c, id a), id d; id v;
   if (Q("contextMenuForItem:")) return M2(s, "contextMenuForItem:displayID:",
                                           id, a, CGDirectDisplayID, 0);
   d = L(a) ? mak4_ar((id)CFPreferencesCopyAppValue(CFSTR("app-bindings"),
                                                    SPCS)) :
              0;
   v = KD(d) ? OK(d, MID(a, "lowercaseString")) : 0; return KS(v) ? v : 0)
static size_t
other_apps(id keep_pids, int hide)
{
	size_t nk = C(keep_pids), i, n;
	pid_t solo = nk == 1 ? I32(A(keep_pids, 0)) : 0, p;
	id keep = nk > 1 ? M1(CLS("NSSet"), "setWithArray:", keep_pids) : 0;
	id apps = MID(WS, "runningApplications"), a;
	for (i = 0, n = C(apps); i < n; i++) {
		if (ML((a = A(apps, i)), "activationPolicy") != 0 ||
		    MB(a, "isTerminated") || MB(a, "isHidden"))
			continue;
		p = PID(a);
		if ((nk == 1 && p == solo) || (keep && mak4_has(keep, NI(p))))
			continue;
		if (!hide)
			return 1;
		MB(a, "hide");
	}
	return 0;
}
FN(static size_t, di_vo, (id s, SEL c, id a), return (void)s, (void)c,
   other_apps(ARR(G(a, "pids")), 0))
static void
di_pam(id s, SEL cmd, pid_t pid, uint32_t c, uint64_t tag, uint32_t mods,
       int32_t disp, id title)
{
	mach_port_t port = mak4_app_menu_port_for_pid(pid);
	struct mak4_app_window l[64];
	const char *ts;
	size_t n, i;
	int t;
	for ((void)s, (void)cmd, t = 0; t < 2 && port; t++) {
		if (!mak4_app_menu_perform_with_display(port, c, tag, mods,
		                                        disp))
			break;
		if (!t)
			mak4_app_menu_invalidate_pid(pid),
				port = mak4_app_menu_port_for_pid(pid);
	}
	if (c == 1 && L(title) && (ts = mak4_utf8(title)) && *ts)
		for (n = app_wlist(pid, l, 64), i = 0; i < n && i < 64; i++)
			if (!strcmp(l[i].title, ts)) {
				IF(l[i].space_id,
				   sw_sp(mak4_skylight_conn(), l[i].space_id));
				act_win(pid, l[i].wid);
				break;
			}
}
FN(static void, mutate_other, (id t, id k, id v, int rem), id u;
   if (t && (rem || (L(k) && v)) &&
       (u = mak4_dock_update_other_rows(
		RPREF(DOCK, CFSTR("persistent-others")), t, k, v, rem)))
           WPREF(DOCK, CFSTR("persistent-others"), u, 1))
static void
di_ss(id s, SEL c, id val, id bundle, id pids)
{
	int (*s6)(int, CFDictionaryRef) = (sls_load(), sls[6]);
	int (*s7)(int, int32_t, uint64_t) = sls[7];
	int (*s8)(int, int32_t) = sls[8];
	id old, b, k;
	int cid, all;
	CFArrayRef ds;
	CFDictionaryRef ws;
	uint64_t sid;
	size_t i, cnt = C(pids);
	pid_t pid;
	if (Q("setOtherOption:value:forURL:"))
		return mutate_other(pids, val, bundle, 0);
	if ((void)s, !L(bundle))
		return;
	k = MID(bundle, "lowercaseString"),
	old = RPREF(SPCS, CFSTR("app-bindings"));
	b = KD(old) ? MCY(old) : MDIC,
	L(val) ? mak4_set(b, k, val) : mak4_del(b, k);
	WPREF(SPCS, CFSTR("app-bindings"), b, 0);
	if ((cid = mak4_skylight_conn()) && (ds = copy_ds())) {
		all = L(val) && SAME((CFStringRef)val, CFSTR("AllSpaces"));
		sid = !all && L(val) ? sp_id(ds, (CFStringRef)val) : 0;
		if (s6 &&
		    (ws = mak4_dock_ws_bindings_build((CFDictionaryRef)b, ds)))
			s6(cid, ws), CFRelease(ws);
		for (i = 0; i < cnt && i < 64; i++)
			if ((pid = I32(A(pids, i))) > 0)
				all &&s8 ? s8(cid, pid) :
				s7       ? s7(cid, pid, sid) :
					   0;
		CFRelease(ds);
	}
	CFRelease(b);
}
static void
di_sk(id s, SEL c, BOOL keep, id app, id bundle, id label)
{
	id old, rows, d, fd, e, lbl;
	CFDataRef bk;
	long found;
	if ((void)s, (void)c, !app)
		return;
	old = RPREF(DOCK, CFSTR("persistent-apps"));
	rows = KA(old) ? MCY(old) : MC("NSMutableArray", "new");
	found = find_tile(rows, app, bundle);
	if (keep && found < 0) {
		fd = mak4_dict(),
		P(fd, "_CFURLString", MID(app, "absoluteString"));
		P(fd, "_CFURLStringType", NI(15)), d = mak4_dict(),
						   P(d, "file-data", fd);
		lbl = label ? label :
		              MID(MID(app, "URLByDeletingPathExtension"),
		                  "lastPathComponent");
		P(d, "file-label", lbl ? lbl : STR("")),
			P(d, "file-type", NI(41));
		IF(L(bundle), P(d, "bundle-identifier", bundle));
		if ((bk = CFURLCreateBookmarkData(0, (CFURLRef)app, 0, 0, 0,
		                                  0)))
			P(d, "book", (id)bk), CFRelease(bk);
		e = mak4_dict(), P(e, "GUID", NU(arc4random())),
		P(e, "tile-data", d);
		P(e, "tile-type", STR("file-tile")), mak4_add(rows, e);
	} else if (!keep && found >= 0)
		SU(rows, "removeObjectAtIndex:", (size_t)found);
	else
		return CFRelease(rows);
	WPREF(DOCK, CFSTR("persistent-apps"), rows, 1), CFRelease(rows);
}
static void
di_rl(id s, SEL c, pid_t pid)
{
	id finder = RAPP(pid), u;
	pid_t fpid;
	if ((void)s, Q("forceQuitPID:"))
		return (void)IF(finder && !MB(finder, "forceTerminate"),
		                kill(pid, SIGKILL));
	u = finder ? MID(finder, "bundleURL") : 0;
	IF(!u, u = M1(CLS("NSURL"), "fileURLWithPath:",
	              STR("/System/Library/CoreServices/Finder.app")));
	if (!finder || MB(finder, "isTerminated"))
		return open_url_ws(1, u, OCFG, 0);
	fpid = PID(finder);
	MB(finder, app_unresp(fpid) ? "forceTerminate" : "terminate");
	CFRetain(finder), CFRetain(u);
	dispatch_async(GQ, ^{
	  if (!MB(finder, "isTerminated") && !mak4_exit_wait(fpid, 500) &&
	      !MB(finder, "isTerminated"))
		  MB(finder, "forceTerminate"), mak4_exit_wait(fpid, 500);
	  dispatch_async(DQ, ^{
	    open_url_ws(1, u, OCFG, 0), CFRelease(u), CFRelease(finder);
	  });
	});
}
static void
di_sa(id s, SEL c, id app)
{
	pid_t pid;
	id nc;
	__block id tok = 0;
	__block dispatch_source_t tmr = 0;
	__block int fired = 0;
	void (^clean)(void);
	if ((void)s, (void)c, !app || MB(app, "isTerminated"))
		return;
	if (((pid = PID(app)), MB(app, "isActive")))
		return expose_or_focus(pid);
	nc = (id)CFRetain(mak4_ws_nc());
	tmr = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, DQ);
	clean = ^{
	  fired = 1, rm_obs(nc, &tok), mak4_cancel_source(&tmr);
	};
	tok = mak4_addobs(
		nc, NSWorkspaceDidActivateApplicationNotification, 0, MQ,
		^(id note) {
		  id info = MID(note, "userInfo"),
		     act = info ? OK(info, NSWorkspaceApplicationKey) : 0;
		  if (!fired && act && PID(act) == pid)
			  clean(), expose_or_focus(pid);
		});
	IF(tok, CFRetain(tok));
	if (tmr) {
		dispatch_source_set_timer(
			tmr, dispatch_time(0, (int64_t)(1500 * NSEC_PER_MSEC)),
			DISPATCH_TIME_FOREVER, 50 * NSEC_PER_MSEC);
		dispatch_source_set_event_handler(tmr, ^{
		  IF(!fired, clean());
		});
		dispatch_source_set_cancel_handler(tmr, ^{
		  CFRelease(nc);
		});
		dispatch_resume(tmr);
	} else
		rm_obs(nc, &tok), CFRelease(nc);
	IF(MB(app, "isHidden"), MB(app, "unhide"));
	MSG1(BOOL, app, "activateWithOptions:", size_t, 2UL);
}
FN(static void, di_fw, (id s, SEL c, pid_t a, uint32_t b), (void)s, (void)c,
   focus_win(a, b))
FN(static void, di_sl, (id s, SEL c, BOOL a, id b), (void)s, (void)c,
   login_op(b, 1, a != 0))
FN(static id, item_url, (struct di_state * s, id item), id idt = G(item, "id"),
   bt = s->bms && idt ? norm_url(RBM(OK(s->bms, idt))) : 0;
   return URLS(bt ? bt : G(item, "url")))
FN(static void, add_label, (id menu, const char *s), id e = new_mi(STR(s), 0);
   SE(e, NO), ADD(menu, e))
FN(static void, set_indent, (id e, id it), id v = G(it, "indent"); long ind;
   IF(KN(v) && (ind = mak4_int(v)) > 0, SL(e, "setIndentationLevel:", ind)))
static id
add_entry(id self, id into, id ident, id title, int act, int on, id extra)
{
	id e = new_mi(title, "contextAction:"), rep = ident;
	if (extra) {
		id pair[2] = { ident ? ident : STR(""), extra };
		rep = M2(CLS("NSArray"), "arrayWithObjects:count:", id *, pair,
		         size_t, 2UL);
	}
	S(e, "setTarget:", self), SL(e, "setTag:", (long)act);
	return SS(e, on ? 1L : 0L), S(e, "setRepresentedObject:", rep),
	       ADD(into, e), e;
}
FN(static void, add_sep, (id into), id last;
   if (ML(into, "numberOfItems") &&
       (!(last = MID(MID(into, "itemArray"), "lastObject")) ||
        !MB(last, "isSeparatorItem"))) ADD(into, SEP))
FN(static void, add_alt,
   (id self, id menu, id ident, const char *t1, int a1, const char *t2, int a2,
    int en2),
   id e = AEC(menu, t1, a1, 0, 0);
   SM(e, 0UL), e = AEC(menu, t2, a2, 0, 0), SB(e, "setAlternate:", YES),
   SM(e, 1UL << 19), IF(!en2, SE(e, NO)))
static void
add_opts_tail(id self, id opts, id ident, id u)
{
	if (u && MB(u, "isFileURL"))
		AEC(opts, "Open at Login", 5,
		    B1(self, "opensAtLoginForURL:", u) != 0, 0);
	AEC(opts, "Show in Finder", 2, 0, 0);
}
static id
menu_for_other(id self, id item, id role)
{
	static const char *const gh[3] = { "Sort by", "Display as",
	                                   "View content as" };
	static const char *const gk[3] = { "arrangement", "displayas",
	                                   "showas" };
	const char
		*p = "1Name|2Date Added|3Date Modified|4Date Created|5Kind||"
		     "1Folder|0Stack||1Fan|2Grid|3List|0Automatic|",
		*q;
	char buf[32];
	id ident = G(item, "id"), lbl = SVAL(G(item, "label")),
	   menu = new_menu(lbl), opts, v, d;
	int g, isdir = EQCF(role, "directory");
	long cur, val;
	if (!isdir && !EQCF(role, "file"))
		return AEC(menu, "Remove from Dock", 8, 0, 0), add_sep(menu),
		       AEC(menu, "Open", 1, 0, 0), menu;
	if (isdir) {
		for (g = 0; g < 3; g++, p++) {
			v = mak4_get_string(item, gk[g]),
			cur = KN(v) ? mak4_int(v) : !g;
			IF(g, add_sep(menu)), ADD(menu, sec_hdr(STR(gh[g])));
			for (; *p && *p != '|'; p = q + 1)
				val = *p++ - '0', q = strchr(p, '|'),
				snprintf(buf, 32, "%.*s", (int)(q - p), p),
				d = mak4_dict(), P(d, "key", STR(gk[g])),
				P(d, "value", NI(val)),
				AEC(menu, buf, 7, val == cur, d);
		}
		add_sep(menu);
	}
	opts = new_menu(STR("Options")),
	AEC(opts, "Remove from Dock", 8, 0, 0);
	add_opts_tail(self, opts, ident, isdir ? 0 : URLS(G(item, "url")));
	add_submenu(menu, "Options", opts), add_sep(menu);
	AE(menu,
	   L(lbl) ? fmt_cf(CFSTR("Open \xe2\x80\x9c%@\xe2\x80\x9d"), lbl, 0) :
	            STR("Open"),
	   1, 0, 0);
	return menu;
}
static void
add_app_items(id self, id items, id menu, id pid, id ident,
              CGDirectDisplayID disp)
{
	int dyn = 0, sub, mk;
	size_t i, n = C(items);
	id it, nm, e, sa, sm, cn, rep, v, ic;
	uint32_t mask;
	for (i = 0; i < n; i++) {
		if (!KD((it = A(items, i))))
			continue;
		if (F(it, "separator")) {
			ADD(menu, SEP), dyn = 0;
			continue;
		}
		nm = SVAL(G(it, "name")), nm = nm ? nm : STR("");
		if (F(it, "header")) {
			e = sec_hdr(nm), dyn = 0;
			set_indent(e, it), ADD(menu, e);
			continue;
		}
		IF(F(it, "dynamic-break"), dyn = 0), e = new_mi(nm, 0);
		if ((sub = KA((sa = G(it, "sub")))))
			sm = new_menu(nm),
			add_app_items(self, sa, sm, pid, ident, disp),
			S(e, "setSubmenu:", sm);
		if (KN((cn = G(it, "command"))) &&
		    (!sub || F(it, "parent-selectable")))
			S(e, "setTarget:", self),
				MV1(e, "setAction:", SEL,
				    SRN("appMenuAction:")),
				rep = mak4_dict(),
				P(rep, "id", ident ? ident : STR("")),
				P(rep, "pid", pid),
				P(rep, "command", NU(U32(cn))),
				v = G(it, "tag"),
				P(rep, "tag", KN(v) ? v : NI(0)),
				P(rep, "display", NU(disp)),
				P(rep, "title", nm),
				S(e, "setRepresentedObject:", rep);
		v = G(it, "enabled"), SE(e, !v || mak4_flag(v));
		set_indent(e, it);
		if (KN((v = G(it, "mark"))))
			mk = I32(v),
			IF(mk == 1 || mk == 2, SS(e, mk == 2 ? 1L : -1L)),
			IF(mk == 3 || mk == 4, set_mixed(e, mk - 3));
		else if (KS(v) && L(v))
			SS(e, EQCF(v, "\xe2\x9c\x93") ? 1L : -1L);
		if (!(v = G(it, "icon-enabled")) || mak4_flag(v)) {
			ic = KS((v = G(it, "icon-path"))) && L(v) ?
			             cached_icon(0, 0, v) :
			     KN((v = G(it, "system-icon"))) ?
			             cached_icon(2, U32(v), 0) :
			     KDA((v = G(it, "flat-icon"))) ?
			             cached_icon(3, 0, v) :
			             0;
			set_mi_img(e, ic);
		}
		if (KN((v = G(it, "dynamic"))))
			mask = mak4_app_menu_decode_dynamic_modifiers(U32(v)),
			mask && dyn ? (SB(e, "setAlternate:", YES),
			               S(e, "setKeyEquivalent:", STR("")),
			               SM(e, mask)) :
				      (SM(e, 0UL), dyn = 1);
		else
			dyn = 0;
		ADD(menu, e);
	}
}
static id
build_context_menu(id self, id ident, CGDirectDisplayID disp)
{
	id item = item_by_id(self, ident), role, menu, app, bid, pids, pid;
	id own, e, opts, rec, rnames, fm, lbl, w, ex, fb, scrs, num, t;
	int run, finder, unresp = 0, vis = 0, has_w;
	struct mak4_space_choice ch[16];
	CFArrayRef sps;
	size_t i, j, n, m, cn;
	if (!item || EQCF(G(item, "role"), "spacer"))
		return 0;
	role = SVAL(G(item, "role")), role = role ? role : STR("application");
	if (EQCF(role, "directory") || EQCF(role, "file") || EQCF(role, "url"))
		return menu_for_other(self, item, role);
	lbl = G(item, "label"), menu = new_menu(lbl);
	app = URLS(G(item, "url")), IF(app && !MB(app, "isFileURL"), app = 0);
	bid = SVAL(G(item, "bundleIdentifier"));
	run = F(item, "running"), finder = ISF(bid);
	if (!disp) {
		CGPoint loc = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
		for (scrs = mak4_screens(), i = 0, n = C(scrs);
		     i <= n && !disp; i++)
			if ((w = i < n ? A(scrs, i) :
			                 MC("NSScreen", "mainScreen")) &&
			    (i == n ||
			     CGRectContainsPoint(mak4_frame(w), loc)) &&
			    (num = G(MID(w, "deviceDescription"),
			             "NSScreenNumber")))
				disp = U32(num);
	}
	if (run) {
		pids = ARR(G(item, "pids"));
		for (i = 0, n = C(pids); i < n && !unresp; i++)
			unresp = MSG1(BOOL, self, "isPIDUnresponsive:", pid_t,
			              I32(A(pids, i)));
		IF(unresp, add_label(menu, "Application Not Responding"));
		for (i = 0; !unresp && i < n; i++) {
			pid = A(pids, i),
			own = MSG1(id, self, "appMenuEntriesForPID:", pid_t,
			           I32(pid));
			for (j = has_w = 0, m = C(own); j < m && !has_w; j++)
				w = A(own, j),
				ex = KD(w) ? G(w, "command") : 0,
				has_w = KN(ex) && U32(ex) == 1;
			if (!has_w) {
				fb = M2(self,
				        "fallbackWindowsForPID:active:", pid_t,
				        I32(pid), BOOL, F(item, "active"));
				for (j = 0, m = C(fb); j < m; j++) {
					w = A(fb, j), t = SVAL(G(w, "title")),
					IF(!L(t), t = SVAL(lbl));
					ex = mak4_dict(), P(ex, "pid", pid),
					P(ex, "wid",
					  G(w, "wid") ? G(w, "wid") : NI(0));
					e = AE(menu, t ? t : STR("Window"), 9,
					       F(w, "active"), ex);
					set_mi_img(
						e,
						cached_icon(2, 0x6777696e, 0));
					IF(F(w, "minimized"), set_mixed(e, 0));
				}
				IF(m && C(own), add_sep(menu));
			}
			IF(C(own),
			   add_app_items(self, own, menu, pid, ident, disp));
		}
	} else
		for (own = M1(self, "pluginItemsForURL:", app), i = 0,
		    n = C(own);
		     i < n; i++)
			ADD(menu, A(own, i));
	rec = !finder && L(bid) ? M1(self, "recentDocumentsForBundle:", bid) :
	                          0;
	if ((n = C(rec)))
		for (add_sep(menu), rnames = rc_cached_names(rec), fm = FM,
		                    i = 0;
		     i < n; i++) {
			id doc = A(rec, i), dp = MID(doc, "path");
			if (L(dp))
				e = AE(menu,
				       rnames && i < C(rnames) ?
				               A(rnames, i) :
				               M1(fm,
				                  "displayNameAtPath:", dp),
				       10, 0, doc),
				set_mi_img(e, cached_icon(1, 0, dp));
		}
	opts = new_menu(STR("Options"));
	if (!finder && app) {
		int p = F(item, "persistent");
		AEC(opts, p ? "Remove from Dock" : "Keep in Panel", p ? 4 : 3,
		    0, 0);
		add_opts_tail(self, opts, ident, app);
	}
	if (L(bid)) {
		sps = MSG(CFArrayRef, self, "copyManagedDisplaySpaces");
		w = M1(self, "spaceBindingForBundle:", bid);
		cn = sps ? mak4_dock_space_menu_build(sps, (CFStringRef)w, ch,
		                                      16, &vis) :
		           0,
		REL(sps);
		if (vis && cn) {
			add_sep(opts), add_label(opts, "Assign To");
			for (i = 0; i < cn && i < 16; i++)
				SL(AEC(opts, ch[i].title, 6, ch[i].checked,
				       STR(ch[i].space_uuid)),
				   "setIndentationLevel:", 1L);
		}
	}
	IF(ML(opts, "numberOfItems"),
	   (add_sep(menu), add_submenu(menu, "Options", opts)));
	add_sep(menu);
	if (run) {
		AEC(menu, "Show All Windows", 11, 0, 0);
		if (F(item, "hidden"))
			AEC(menu, "Show", 12, 0, 0);
		else
			add_alt(self, menu, ident, "Hide", 13, "Hide Others",
			        14,
			        MSG1(size_t, self,
			             "visibleOtherApplicationCountForItem:",
			             id, item) > 0);
		if (finder)
			IF(unresp ||
			           (MSG(size_t, self, "currentModifierFlags") &
			            (1UL << 19)),
			   AEC(menu, "Relaunch", 15, 0, 0));
		else if (unresp)
			AEC(menu, "Force Quit", 17, 0, 0);
		else
			add_alt(self, menu, ident, "Quit", 16, "Force Quit",
			        17, 1);
	} else
		AEC(menu, "Open", 1, 0, 0);
	return menu;
}
FN(static id, di_cmd, (id self, SEL cmd, id ident, CGDirectDisplayID disp),
   __block id res = 0;
   (void)cmd, mak4_try_log("contextMenuForItem",
                           ^{
			     res = build_context_menu(self, ident, disp);
			   });
   return res)
static void
run_context_action(id self, id sender)
{
	struct di_state *s = ST(self);
	id rep = MID(sender, "representedObject"),
	   ident = KA(rep) ? A(rep, 0) : rep, extra = KA(rep) ? A(rep, 1) : 0;
	id item = item_by_id(self, ident), bid, tu, app, pids;
	long act = ML(sender, "tag");
	size_t i, n;
	int finder;
	if (!item)
		return;
	bid = G(item, "bundleIdentifier"), tu = item_url(s, item);
	app = tu && MB(tu, "isFileURL") ? tu : 0;
	if (act == 9)
		MV2(self, "focusWindowPID:wid:", pid_t, I32(G(extra, "pid")),
		    uint32_t, U32(G(extra, "wid")));
	else if (act == 10)
		IF(app && mak4_kind(extra, "NSURL"),
		   MSG4(void, WS,
		        "openURLs:withApplicationAtURL:configuration:"
		        "completionHandler:",
		        id, ARR1(extra), id, app, id, OCFG, id, 0));
	else if (act == 3 || act == 4)
		MSG4(void, self, "setKept:forURL:bundle:label:", BOOL,
		     act == 3, id, app, id, bid, id, G(item, "label"));
	else if (act == 5)
		MV2(self, "setOpensAtLogin:forURL:", BOOL,
		    ML(sender, "state") != 1L, id, app);
	else if (act == 6)
		MSG3(void, self, "setSpaceBinding:forBundle:pids:", id,
		     L(extra) ? extra : 0, id, bid, id, ARR(G(item, "pids")));
	else if (act == 7)
		MSG3(void, self, "setOtherOption:value:forURL:", id,
		     SVAL(G(extra, "key")), id, G(extra, "value"), id, tu);
	else if (act == 8)
		S(self, "removeOtherURL:", tu);
	else if (act == 14)
		S(self, "hideOthersKeepingPIDs:", ARR(G(item, "pids")));
	else if (act == 1 || act == 2)
		di_pa(self, 0, act == 2 ? 1UL : 0UL, G(item, "id"), 0);
	else
		for (finder = ISF(bid), pids = ARR(G(item, "pids")), i = 0,
		    n = C(pids);
		     i < n; i++) {
			pid_t pid = I32(A(pids, i));
			id proc = RAPP(pid);
			if (act == 15 && finder)
				MV1(self, "relaunchFinderPID:", pid_t, pid),
					i = n;
			else if (act == 17 && !finder)
				MV1(self, "forceQuitPID:", pid_t, pid);
			else if (!proc || MB(proc, "isTerminated") ||
			         (G(item, "url") &&
			          !EQ(norm_url(MID(proc, "bundleURL")),
			              norm_s(G(item, "url")))))
				continue;
			else if (act == 11)
				S(self, "showAllWindowsForApp:", proc), i = n;
			else if (act == 13)
				MB(proc, "hide");
			else if (act == 12)
				MB(proc, "unhide"),
					MSG1(BOOL, proc,
					     "activateWithOptions:", size_t,
					     2UL);
			else if (act == 16 &&
			         !ISF(MID(proc, "bundleIdentifier")))
				MB(proc, "terminate");
		}
}
static void
di_v1(id self, SEL c, id a)
{
	struct di_state *s = ST(self);
	if (Q("setChanged:"))
		mak4_assign_block(&s->changed, a);
	else if (Q("setBadges:")) {
		if (!MT) {
			mak4_wbox cp = (mak4_wbox)mak4_copy(a);
			on_main(s->weak, ^(id o) {
			  S(o, "setBadges:", (id)cp);
			});
			mak4_rel((id)cp);
		} else if (!a || !s->badges || !EQ(a, s->badges))
			mak4_assign_copy(&s->badges, a), TMC(&s->ms),
				do_schedule(self);
	} else if (Q("unsubscribe:")) {
		if (!MT) {
			mak4_wbox wt = (mak4_wbox)a;
			on_main(s->weak, ^(id o) {
			  S(o, "unsubscribe:", (id)wt);
			});
		} else
			IF(a, mak4_del(s->subs, a)),
				IF(!s->manual && !C(s->subs),
				   stop_obs(self, 1));
	} else if (Q("hideOthersKeepingPIDs:"))
		other_apps(a, 1);
	else if (Q("removeOtherURL:"))
		mutate_other(a, 0, 0, 1);
	else if (Q("revealURL:"))
		S(WS, "activateFileViewerSelectingURLs:", ARR1(a));
	else if (Q("contextAction:"))
		mak4_try_log("contextAction", ^{
		  run_context_action(self, a);
		});
	else
		mak4_try_log("appMenuAction", ^{
		  id p = MID(a, "representedObject"), idt = G(p, "id");
		  size_t f;
		  uint32_t m;
		  if (L(idt) && !item_by_id(self, idt))
			  return;
		  f = MSG(size_t, self, "currentModifierFlags");
		  m = ((f & (1UL << 20)) ? 0x100u : 0) |
		      ((f & (1UL << 17)) ? 0x200u : 0) |
		      ((f & (1UL << 19)) ? 0x800u : 0) |
		      ((f & (1UL << 18)) ? 0x1000u : 0);
		  MSG6(void, self,
		       "performAppMenuPID:command:tag:modifiers:display:"
		       "title:",
		       pid_t, I32(G(p, "pid")), uint32_t, U32(G(p, "command")),
		       uint64_t, mak4_u64v(G(p, "tag")), uint32_t, m, int32_t,
		       I32(G(p, "display")), id, SVAL(G(p, "title")));
		});
}
static void
di_pa(id self, SEL cmd, MAK4DockAction act, id ident, err_blk done)
{
	static const char *const ems[4] = {
		"Panel target is unavailable",
		"Panel target has no resolved URL", "Unsupported panel action",
		"Only file targets can be revealed in Finder"
	};
	struct di_state *s = ST(self);
	id item, role, u = 0, cfg, ein, eout, pids, info, keys, k;
	const char *ks;
	pid_t fb = 0, pid;
	int dock_on = 0, ec = 0, st;
	size_t i, n;
	err_blk dc;
	void (^fin)(id, id);
	(void)cmd;
	if (!MT) {
		id ic = mak4_copy(ident);
		err_blk dcp = done ? Block_copy(done) : 0;
		mak4_wbox w = s->weak;
		dispatch_async(DQ, ^{
		  id o = mak4_wbox_load(w);
		  o ? (di_pa(o, 0, act, ic, dcp), CFRelease(o)) :
		      IF(dcp, dcp(0));
		  IF(dcp, Block_release(dcp)), mak4_rel(ic);
		});
		return;
	}
	item = item_by_id(self, ident), role = item ? G(item, "role") : 0;
	ec = act != MAK4DockActionOpen && act != MAK4DockActionReveal ? 3 :
	     !item || EQCF(role, "spacer")                            ? 1 :
	     !(u = item_url(s, item))                                 ? 2 :
	     act == MAK4DockActionReveal && !MB(u, "isFileURL")       ? 4 :
	                                                                0;
	if (ec) {
		IF(done,
		   (info = mak4_dict(),
		    mak4_set(info, NSLocalizedDescriptionKey,
		             STR(ems[ec - 1])),
		    done(M3(CLS("NSError"),
		            "errorWithDomain:code:userInfo:", id,
		            STR("mak4.panel"), long, (long)ec, id, info))));
		return;
	}
	if (act == MAK4DockActionReveal)
		return S(self, "revealURL:", u), (void)IF(done, done(0));
	cfg = OCFG,
	ein = MID(MC("NSProcessInfo", "processInfo"), "environment");
	eout = ein ? MCY(ein) : MDIC;
	if ((keys = ein ? MID(eout, "allKeys") : 0))
		for (i = 0, n = C(keys); i < n; i++)
			if ((k = A(keys, i)) && (ks = mak4_cstr(k)) &&
			    !strncmp(ks, "MAK4_", 5))
				S(eout, "removeObjectForKey:", k);
	P(eout, "ELECTRON_RUN_AS_NODE", STR(""));
	S(cfg, "setEnvironment:", eout), CFRelease(eout);
	SB(cfg, "setCreatesNewApplicationInstance:", NO),
		dc = done ? Block_copy(done) : 0;
	if (EQCF(role, "application")) {
		SB(cfg, "setAllowsRunningApplicationSubstitution:", NO);
		if (F(item, "running") && !F(item, "hidden")) {
			dock_on = C(M1(CLS("NSRunningApplication"),
			               "runningApplicationsWithBundleIdentifie"
			               "r:",
			               STR("com.apple.dock"))) > 0;
			for (pids = ARR(G(item, "pids")), i = 0, n = C(pids);
			     i < n && !dock_on; i++)
				if ((pid = I32(A(pids, i))) > 0) {
					if ((st = app_wstate(pid)) == 1)
						fb = 0, i = n;
					else if (!fb && st == 2)
						fb = pid;
				}
		}
	}
	fin = ^(id app, id err) {
	  pid_t tp = app ? PID(app) : fb;
	  if (!err && fb > 0 && tp > 0)
		  dispatch_async(GQ, ^{
		    present_win(tp);
		  });
	  IF(err, CFRetain(err));
	  dispatch_async(DQ, ^{
	    IF(dc, (dc(err), Block_release(dc))), mak4_rel(err);
	  });
	};
	open_url_ws(EQCF(role, "application"), u, cfg, fin);
}
static Class
init_di_class(void *stub, uintptr_t arg)
{
	static const struct mak4_method_spec m[] = {
		E(di_init, "@@:|init"),
		E(di_id0, "@@:|items activeApplication"),
		E(di_ul0, "Q@:|revision currentModifierFlags"),
		E(di_rp, "@@:|readPreferences"),
		E(di_ra, "@@:|runningApplications"),
		E(di_sn, "@@:|snapshot"),
		E(di_v0, "v@:|dealloc refresh start stop"),
		E(di_su, "@@:@?|subscribe:"),
		E(di_ame, "@@:i|appMenuEntriesForPID:"),
		E(di_fbw, "@@:iB|fallbackWindowsForPID:active:"),
		E(di_ur, "B@:i|isPIDUnresponsive:"),
		E(di_rc, "@@:@|recentDocumentsForBundle:"),
		E(di_pl, "@@:@|pluginItemsForURL:"),
		E(di_ol, "B@:@|opensAtLoginForURL:"),
		E(di_csp, "^{__CFArray=}@:|copyManagedDisplaySpaces"),
		E(di_id1, "@@:@|spaceBindingForBundle: contextMenuForItem:"),
		E(di_vo, "Q@:@|visibleOtherApplicationCountForItem:"),
		E(di_pam,
		  "v@:iIQIi@|performAppMenuPID:command:tag:modifiers:display:"
		  "title:"),
		E(di_fw, "v@:iI|focusWindowPID:wid:"),
		E(di_ss, "v@:@@@|setOtherOption:value:forURL: "
		         "setSpaceBinding:forBundle:pids:"),
		E(di_sk, "v@:B@@@|setKept:forURL:bundle:label:"),
		E(di_sl, "v@:B@|setOpensAtLogin:forURL:"),
		E(di_v1, "v@:@?|setChanged:"),
		E(di_v1, "v@:@|setBadges: unsubscribe: removeOtherURL: "
		         "hideOthersKeepingPIDs: revealURL: appMenuAction: "
		         "contextAction:"),
		E(di_rl, "v@:i|relaunchFinderPID: forceQuitPID:"),
		E(di_sa, "v@:@|showAllWindowsForApp:"),
		E(di_cmd, "@@:@I|contextMenuForItem:displayID:"),
		E(di_pa, "v@:Q@@?|performAction:item:completion:")
	};
	(void)stub, (void)arg;
	if (!di_cls)
		di_cls = mak4_define_class_spec(
			"NSObject", "MAK4DockItems", sizeof(struct di_state),
			m, sizeof(m) / sizeof(*m), &di_off);
	return di_cls;
}
FN(Class, mak4_dock_items_class, (void), return init_di_class(0, 0))
MAK4_CLASS_STUB(mak4_dock_items_stub, "MAK4DockItems", init_di_class);
FN(id, mak4_dock_items_create, (void),
   return mak4_ar(MID(MID((id)mak4_dock_items_class(), "alloc"), "init")))
