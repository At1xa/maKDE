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

/* Context-menu item tags, read back by run_context_action. */
enum {
	ACTION_OPEN = 1,
	ACTION_SHOW_IN_FINDER = 2,
	ACTION_KEEP_IN_PANEL = 3,
	ACTION_REMOVE_FROM_DOCK = 4,
	ACTION_OPEN_AT_LOGIN = 5,
	ACTION_ASSIGN_SPACE = 6,
	ACTION_SET_OTHER_OPTION = 7,
	ACTION_REMOVE_OTHER = 8,
	ACTION_FOCUS_WINDOW = 9,
	ACTION_OPEN_RECENT = 10,
	ACTION_SHOW_ALL_WINDOWS = 11,
	ACTION_SHOW = 12,
	ACTION_HIDE = 13,
	ACTION_HIDE_OTHERS = 14,
	ACTION_RELAUNCH = 15,
	ACTION_QUIT = 16,
	ACTION_FORCE_QUIT = 17
};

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

static inline struct di_state *
dock_items_data(id items)
{
	return mak4_class_data(items, di_off);
}

static inline int
cf_is(CFTypeRef v, CFTypeID (*type_id)(void))
{
	return v && CFGetTypeID(v) == type_id();
}

/* Case-insensitive, as Spaces compares its UUIDs and binding names. */
static inline int
same_string(CFStringRef a, CFStringRef b)
{
	return a && b && !CFStringCompare(a, b, 1);
}

static inline int
cf_number(CFTypeRef v, CFNumberType type, void *out)
{
	return cf_is(v, CFNumberGetTypeID) &&
	       CFNumberGetValue((void *)v, type, out);
}

static inline int
dict_number(CFTypeRef d, const void *key, CFNumberType type, void *out)
{
	return d && cf_number(CFDictionaryGetValue(d, key), type, out);
}

static inline int
cf_utf8(CFTypeRef s, char *buf, size_t size)
{
	buf[0] = 0;
	return cf_is(s, CFStringGetTypeID) &&
	       CFStringGetCString(s, buf, (CFIndex)size, 0x8000100);
}

static inline int
cf_true(CFTypeRef v)
{
	return cf_is(v, CFBooleanGetTypeID) && CFBooleanGetValue(v);
}

static inline int
string_is(id a, CFStringRef s)
{
	return a && mak4_eq(a, (id)s);
}
static inline id
arr_val(id v)
{
	return mak4_kind(v, "NSArray") ? v : MC("NSArray", "array");
}
static inline id
dict_val(id v)
{
	return mak4_kind(v, "NSDictionary") ? v :
	                                      MC("NSDictionary", "dictionary");
}
static inline id
str_val(id v)
{
	return mak4_kind(v, "NSString") ? mak4_ar(mak4_copy(v)) : nil;
}
static inline id
url_str(id s)
{
	return MSG1(id, CLS("NSURL"), "URLWithString:", id, (s ? s : STR("")));
}
#define MENU_ICON_PT 16
static inline id
resolve_bookmark(id data)
{
	if (!mak4_kind(data, "NSData"))
		return 0;
	return mak4_ar((id)CFURLCreateByResolvingBookmarkData(
		0, (CFDataRef)data, 0x300UL, 0, 0, 0, 0));
}

/* Replace array[i] with value and drop the caller's reference to it. */
static inline void
replace_owned(id array, size_t i, id value)
{
	MV2(array, "replaceObjectAtIndex:withObject:", size_t, i, id, value);
	CFRelease(value);
}

static inline id
read_pref(CFStringRef app, CFStringRef key)
{
	CFPreferencesAppSynchronize(app);
	return mak4_ar((id)CFPreferencesCopyAppValue(key, app));
}

static inline void
write_pref(CFStringRef app, CFStringRef key, id value, int notify)
{
	CFPreferencesSetAppValue(key, (CFPropertyListRef)value, app);
	CFPreferencesAppSynchronize(app);
	if (notify)
		mak4_dnc_post(STR("com.apple.dock.prefchanged"), 0, 0);
}

static void do_publish(id self);
static void do_schedule(id self);
static void items_perform_action(id self, SEL cmd, MAK4DockAction act,
                                 id ident, err_blk done);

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

static uint64_t
id64(CFTypeRef d)
{
	int64_t v = 0;
	return cf_is(d, CFDictionaryGetTypeID) &&
	                       dict_number(d, CFSTR("id64"),
	                                   kCFNumberSInt64Type, &v) &&
	                       v > 0 ?
	               (uint64_t)v :
	               0;
}

static CFTypeRef
ax_get(AXUIElementRef el, CFStringRef a, CFTypeID t)
{
	CFTypeRef v = 0;
	if (AXUIElementCopyAttributeValue(el, a, &v) || !v)
		return 0;
	return t && CFGetTypeID(v) != t ? (CFRelease(v), (CFTypeRef)0) : v;
}

static int
ax_bool(AXUIElementRef el, CFStringRef a)
{
	CFTypeRef r = ax_get(el, a, CFBooleanGetTypeID());
	int v = r && CFBooleanGetValue(r);
	if (r)
		CFRelease(r);
	return v;
}

static uint32_t
ax_wid(AXUIElementRef w)
{
	static AXError (*fn)(AXUIElementRef, CGWindowID *);
	CGWindowID wid = 0;
	if (!fn)
		fn = dlsym(RTLD_DEFAULT, "_AXUIElementGetWindow");
	return fn && w && !fn(w, &wid) ? (uint32_t)wid : 0;
}

static CFArrayRef
ax_wins(pid_t pid, float to, AXUIElementRef *out)
{
	AXUIElementRef ax = AXUIElementCreateApplication(pid);
	CFArrayRef w;
	if (!ax)
		return 0;
	AXUIElementSetMessagingTimeout(ax, to);
	w = (CFArrayRef)ax_get(ax, kAXWindowsAttribute, CFArrayGetTypeID());
	return out ? (*out = ax, w) : (CFRelease(ax), w);
}
static int
cg_norm(CFDictionaryRef d, pid_t pid, double msz, uint32_t *wo, int *on)
{
	CFTypeRef br, r;
	CGRect b;
	double al = 1;
	int own = 0, lyr = -1, wid = 0;
	if (!cf_is(d, CFDictionaryGetTypeID) ||
	    !dict_number(d, kCGWindowOwnerPID, kCFNumberIntType, &own) ||
	    own != (int)pid ||
	    !dict_number(d, kCGWindowLayer, kCFNumberIntType, &lyr) || lyr ||
	    (dict_number(d, kCGWindowAlpha, kCFNumberDoubleType, &al) &&
	     al <= 0) ||
	    !cf_is(br = CFDictionaryGetValue(d, kCGWindowBounds),
	           CFDictionaryGetTypeID) ||
	    !CGRectMakeWithDictionaryRepresentation(br, &b) ||
	    b.size.width < msz || b.size.height < msz || b.size.width <= 0 ||
	    b.size.height <= 0 ||
	    !dict_number(d, kCGWindowNumber, kCFNumberIntType, &wid) ||
	    wid <= 0)
		return 0;
	if (wo)
		*wo = (uint32_t)wid;
	if (on) {
		r = CFDictionaryGetValue(d, kCGWindowIsOnscreen);
		*on = cf_is(r, CFBooleanGetTypeID) && CFBooleanGetValue(r);
	}
	return 1;
}

static uint64_t
win_sp(uint32_t wid, void *ctx)
{
	CFArrayRef sp = ((void)ctx, wid ? mak4_window_spaces(wid) : 0);
	int64_t v = 0;
	uint64_t sid = 0;
	if (!sp)
		return 0;
	if (CFArrayGetCount((CFArrayRef)sp) > 0 &&
	    cf_number(CFArrayGetValueAtIndex((CFArrayRef)sp, 0),
	              kCFNumberSInt64Type, &v) &&
	    v > 0)
		sid = (uint64_t)v;
	CFRelease(sp);
	return sid;
}

static CFStringRef
sls_tit(uint32_t wid, void *ctx)
{
	int cid = ctx ? *(int *)ctx : 0;
	int (*fn)(int, uint32_t, CFStringRef, CFTypeRef *) =
		(sls_load(), sls[0]);
	CFTypeRef r = 0;
	if (!fn || !cid || !wid ||
	    fn(cid, wid, CFSTR("kCGSWindowTitle"), &r) || !r)
		return 0;
	return cf_is(r, CFStringGetTypeID) ? r :
	                                     (CFRelease(r), (CFStringRef)0);
}
static size_t
app_windows_from_cg_skip(pid_t pid, CFArrayRef cgw,
                         CFStringRef (*ct)(uint32_t, void *),
                         uint64_t (*sf)(uint32_t, void *), void *ctx,
                         struct mak4_app_window *out, size_t cap,
                         const uint32_t *skip, size_t nskip)
{
	CFIndex i;
	size_t n = 0, k;
	for (i = 0; pid > 0 && cgw && i < CFArrayGetCount((CFArrayRef)cgw);
	     i++) {
		CFDictionaryRef d =
			(void *)CFArrayGetValueAtIndex((CFArrayRef)cgw, i);
		struct mak4_app_window e = { 0 };
		CFStringRef alt;
		int on = 0;
		if (!cg_norm(d, pid, 1, &e.wid, &on))
			continue;
		for (k = 0; k < nskip && skip[k] != e.wid; k++)
			;
		if (k < nskip)
			continue;
		cf_utf8(CFDictionaryGetValue(d, kCGWindowName), e.title,
		        sizeof(e.title));
		if (!e.title[0] && ct && (alt = ct(e.wid, ctx))) {
			cf_utf8(alt, e.title, sizeof(e.title));
			CFRelease(alt);
		}
		if (!e.title[0])
			continue;
		e.space_id = sf ? sf(e.wid, ctx) : 0;
		e.minimized = !on && !e.space_id;
		e.active = on;
		if (n < cap)
			out[n] = e;
		n++;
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

static CFArrayRef
ax_win_attrs(void)
{
	static CFArrayRef a;
	const void *k[5] = { kAXSubroleAttribute, kAXTitleAttribute,
	                     kAXMinimizedAttribute, kAXMainAttribute,
	                     kAXFocusedAttribute };
	if (!a)
		a = CFArrayCreate(0, k, 5, &kCFTypeArrayCallBacks);
	return a;
}

static int
skip_subrole(CFTypeRef s)
{
	return cf_is(s, CFStringGetTypeID) &&
	       (CFEqual(s, CFSTR("AXDesktop")) ||
	        CFEqual(s, kAXSystemDialogSubrole) ||
	        CFEqual(s, kAXFloatingWindowSubrole));
}

static CFArrayRef
copy_cg_wins(void)
{
	return CGWindowListCopyWindowInfo(
		kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
		kCGNullWindowID);
}

static CFArrayRef
disp_spaces(CFArrayRef ds, CFIndex i, CFDictionaryRef *dout)
{
	CFDictionaryRef d = (void *)CFArrayGetValueAtIndex((CFArrayRef)ds, i);
	CFTypeRef sps = cf_is(d, CFDictionaryGetTypeID) ?
	                        CFDictionaryGetValue(d, CFSTR("Spaces")) :
	                        0;
	if (dout)
		*dout = d;
	return cf_is(sps, CFArrayGetTypeID) ? (CFArrayRef)sps : 0;
}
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
		for (j = 0; j < CFArrayGetCount((CFArrayRef)wins) && n < 64;
		     j++) {
			AXUIElementRef w = (void *)CFArrayGetValueAtIndex(
				(CFArrayRef)wins, j);
			CFArrayRef vals = 0;
			CFTypeRef s = 0, tr = 0;
			struct mak4_app_window e = { 0 };
			int sk = 0, batched = 0;
			if (!AXUIElementCopyMultipleAttributeValues(
				    w, ax_win_attrs(), 0, &vals) &&
			    vals && CFArrayGetCount((CFArrayRef)vals) == 5) {
				batched = 1;
				sk = skip_subrole(CFArrayGetValueAtIndex(
					(CFArrayRef)vals, 0));
				if (!sk) {
					cf_utf8(CFArrayGetValueAtIndex(
							(CFArrayRef)vals, 1),
					        e.title, sizeof(e.title));
					e.minimized =
						cf_true(CFArrayGetValueAtIndex(
							(CFArrayRef)vals, 2));
					e.active =
						!e.minimized &&
						(cf_true(CFArrayGetValueAtIndex(
							 (CFArrayRef)vals,
							 3)) ||
						 cf_true(CFArrayGetValueAtIndex(
							 (CFArrayRef)vals,
							 4)));
				}
				CFRelease(vals);
			} else {
				if (vals)
					CFRelease(vals);
				if ((s = ax_get(w, kAXSubroleAttribute,
				                CFStringGetTypeID()))) {
					sk = skip_subrole(s);
					CFRelease(s);
				}
				if (!sk &&
				    (tr = ax_get(w, kAXTitleAttribute,
				                 CFStringGetTypeID()))) {
					cf_utf8(tr, e.title, sizeof(e.title));
					CFRelease(tr);
				}
			}
			if (sk)
				continue;
			e.wid = ax_wid(w);
			if (!e.title[0] && e.wid &&
			    (tr = sls_tit(e.wid, &cid))) {
				cf_utf8(tr, e.title, sizeof(e.title));
				CFRelease(tr);
			}
			if (!e.title[0] && !e.wid)
				continue;
			if (!batched) {
				e.minimized =
					ax_bool(w, kAXMinimizedAttribute);
				e.active = !e.minimized &&
				           (ax_bool(w, kAXMainAttribute) ||
				            ax_bool(w, kAXFocusedAttribute));
			}
			act |= e.active,
				e.space_id = e.wid ? win_sp(e.wid, 0) : 0,
				buf[n++] = e;
		}
		CFRelease(wins);
	}
	if ((cg = copy_cg_wins())) {
		uint32_t seen[64];
		size_t nseen = 0;
		for (i = 0; i < n; i++) {
			if (buf[i].wid)
				seen[nseen++] = buf[i].wid;
		}
		cn = app_windows_from_cg_skip(pid, cg, sls_tit, win_sp, &cid,
		                              cb, 64, seen, nseen);
		for (i = 0; i < (cn > 64 ? 64 : cn) && n < 64; i++)
			cb[i].active = !act && cb[i].active ? (act = 1) : 0,
			buf[n++] = cb[i];
		CFRelease(cg);
	}
	if (out && cap)
		memcpy(out, buf, (n < cap ? n : cap) * sizeof(*out));
	return n;
}

static CFArrayRef
copy_ds(void)
{
	int cid = mak4_skylight_conn();
	return sls_load(),
	       sls[1] && cid ? ((CFArrayRef (*)(int))sls[1])(cid) : 0;
}
static void
sw_sp(int cid, uint64_t tgt)
{
	int (*s2)(int, CFStringRef, uint64_t) = (sls_load(), sls[2]);
	CFArrayRef ds = cid && tgt && s2 ? copy_ds() : 0, sps;
	CFDictionaryRef d;
	CFIndex i, j;
	for (i = 0; ds && i < CFArrayGetCount((CFArrayRef)ds); i++) {
		CFTypeRef did;
		int f = 0;
		if (!(sps = disp_spaces(ds, i, &d)))
			continue;
		for (j = 0; j < CFArrayGetCount((CFArrayRef)sps) && !f; j++)
			f = id64(CFArrayGetValueAtIndex((CFArrayRef)sps, j)) ==
			    tgt;
		if (f) {
			did = CFDictionaryGetValue(
				d, CFSTR("Display Identifier"));
			if (id64(CFDictionaryGetValue(
				    d, CFSTR("Current Space"))) != tgt &&
			    cf_is(did, CFStringGetTypeID))
				s2(cid, did, tgt);
			break;
		}
	}
	if (ds)
		CFRelease(ds);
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
	if (s3)
		s3(&psn, wid, 0x200u);
	if (s4 && wid) {
		b[4] = 0xf8;
		b[0x3a] = 0x10;
		memcpy(b + 0x3c, &wid, 4);
		memset(b + 0x20, 0xff, 0x10);
		b[8] = 1;
		s4(&psn, b);
		b[8] = 2;
		s4(&psn, b);
	}
}

static int
app_unresp(pid_t pid)
{
	int (*s5)(int, const ProcessSerialNumber *) = (sls_load(), sls[5]);
	ProcessSerialNumber psn = { 0, 0 };
	int cid = mak4_skylight_conn();
	return pid > 0 && cid && s5 && !GetProcessForPID(pid, &psn) &&
	       s5(cid, &psn);
}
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
	if (wid && (sid = win_sp(wid, 0)) && cid)
		sw_sp(cid, sid);
	if ((wins = ax_wins(pid, 0.35f, 0))) {
		for (i = 0; i < CFArrayGetCount((CFArrayRef)wins); i++) {
			AXUIElementRef w = (void *)CFArrayGetValueAtIndex(
				(CFArrayRef)wins, i);
			if ((wid && ax_wid(w) != wid) || (!wid && i))
				continue;
			if (ax_bool(w, kAXMinimizedAttribute))
				AXUIElementSetAttributeValue(
					w, kAXMinimizedAttribute,
					kCFBooleanFalse);
			AXUIElementSetAttributeValue(w, kAXMainAttribute,
			                             kCFBooleanTrue);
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
		if (dn && up) {
			CGEventSetFlags(dn, mod);
			CGEventSetFlags(up, mod);
			CGEventPost(kCGHIDEventTap, dn);
			CGEventPost(kCGHIDEventTap, up);
		}
		if (dn)
			CFRelease(dn);
		if (up)
			CFRelease(up);
		if (src)
			CFRelease(src);
	}
	if (!dn || !up)
		focus_win(pid, 0);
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
	for (i = 0; i < CFArrayGetCount((CFArrayRef)wins); i++) {
		if (!cg_norm((void *)CFArrayGetValueAtIndex((CFArrayRef)wins,
		                                            i),
		             pid, 0, &wid, &on))
			continue;
		if (on) {
			CFRelease(wins);
			return 1;
		}
		if (!off && (sps = mak4_window_spaces(wid))) {
			off = CFArrayGetCount((CFArrayRef)sps) > 0;
			CFRelease(sps);
		}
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
		if (!(c = ax_get(el, kAXMenuItemCmdCharAttribute,
		                 CFStringGetTypeID())))
			return 0;
		if (!CFStringCompare(c, CFSTR("N"), 0) &&
		    (m = ax_get(el, kAXMenuItemCmdModifiersAttribute,
		                CFNumberGetTypeID()))) {
			ok = cf_number(m, kCFNumberIntType, &mods) && !mods &&
			     ax_bool(el, kAXEnabledAttribute) &&
			     !AXUIElementPerformAction(el, kAXPressAction);
			CFRelease(m);
		}
		CFRelease(c);
		return ok;
	}
	if (!(ch = (CFArrayRef)ax_get(el, kAXChildrenAttribute,
	                              CFArrayGetTypeID())))
		return 0;
	for (i = (d == 3); i < CFArrayGetCount((CFArrayRef)ch) && !ok; i++)
		ok = cmd_n((void *)CFArrayGetValueAtIndex((CFArrayRef)ch, i),
		           d - 1);
	CFRelease(ch);
	return ok;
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
		for (i = 0; i < CFArrayGetCount((CFArrayRef)a) && !res; i++) {
			AXUIElementRef w = (void *)CFArrayGetValueAtIndex(
				(CFArrayRef)a, i);
			if (ax_bool(w, kAXMinimizedAttribute) &&
			    !AXUIElementSetAttributeValue(
				    w, kAXMinimizedAttribute,
				    kCFBooleanFalse)) {
				AXUIElementPerformAction(w, kAXRaiseAction);
				res = 1;
			}
		}
		CFRelease(a);
	}
	if (app && !res && (bar = ax_get(app, kAXMenuBarAttribute, 0))) {
		cmd_n((void *)bar, 3);
		CFRelease(bar);
	}
	if (app)
		CFRelease(app);
}

static CFStringRef
user_uuid(CFTypeRef d)
{
	int t = 0;
	CFTypeRef u;
	return cf_is(d, CFDictionaryGetTypeID) &&
	                       !(dict_number(d, CFSTR("type"),
	                                     kCFNumberIntType, &t) &&
	                         t) &&
	                       cf_is(u = CFDictionaryGetValue(d,
	                                                      CFSTR("uuid")),
	                             CFStringGetTypeID) ?
	               u :
	               0;
}
static uint64_t
sp_id(CFArrayRef ds, CFStringRef su)
{
	CFIndex i, j;
	CFArrayRef sps;
	for (i = 0; ds && su && CFStringGetLength(su) &&
	            i < CFArrayGetCount((CFArrayRef)ds);
	     i++)
		if ((sps = disp_spaces(ds, i, 0)))
			for (j = 0; j < CFArrayGetCount((CFArrayRef)sps);
			     j++) {
				CFDictionaryRef s =
					(void *)CFArrayGetValueAtIndex(
						(CFArrayRef)sps, j);
				CFTypeRef u =
					cf_is(s, CFDictionaryGetTypeID) ?
						CFDictionaryGetValue(
							s, CFSTR("uuid")) :
						0;
				if (cf_is(u, CFStringGetTypeID) &&
				    same_string(u, su))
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
	if (uuid)
		cf_utf8(uuid, it.space_uuid, sizeof(it.space_uuid));
	snprintf(it.title, sizeof(it.title),
	         f[k == 4 && dp <= 0 ? 5 : (k >= 1 && k <= 5 ? k - 1 : 4)],
	         k == 3 ? dp : dk, dp);
	if (*cnt < cap && out)
		out[*cnt] = it;
	(*cnt)++;
}
size_t
mak4_dock_space_menu_build(CFArrayRef ds, CFStringRef bu,
                           struct mak4_space_choice *out, size_t cap, int *vo)
{
	CFIndex i, j;
	size_t vd = 0, tu = 0, cnt = 0;
	int any = 0, base = 0, dn = 0;
	if (vo)
		*vo = 0;
	if (!ds)
		return 0;
	for (i = 0; i < CFArrayGetCount((CFArrayRef)ds); i++) {
		CFArrayRef sps = disp_spaces(ds, i, 0);
		if (sps)
			for (vd++, j = 0; j < CFArrayGetCount((CFArrayRef)sps);
			     j++)
				tu += user_uuid(CFArrayGetValueAtIndex(
					      (CFArrayRef)sps, j)) != 0;
	}
	if (!vd || (vd == 1 && tu <= 1))
		return 0;
	if (vo)
		*vo = 1;
	any = same_string(bu, CFSTR("AllSpaces"));
	push_ch(out, cap, &cnt, 1, any, 0, 0, 0, CFSTR("AllSpaces"));
	for (i = 0; i < CFArrayGetCount((CFArrayRef)ds); i++) {
		CFDictionaryRef d;
		CFArrayRef sps = disp_spaces(ds, i, &d);
		CFTypeRef cur;
		CFStringRef cu, u;
		int idx = base, chk;
		if (!sps)
			continue;
		dn++;
		cur = CFDictionaryGetValue(d, CFSTR("Current Space"));
		if ((cu = user_uuid(cur))) {
			chk = same_string(bu, cu);
			any |= chk;
			push_ch(out, cap, &cnt, vd == 1 ? 2 : 3, chk, dn, 0,
			        id64(cur), cu);
		}
		for (j = 0; j < CFArrayGetCount((CFArrayRef)sps); j++)
			if ((u = user_uuid(CFArrayGetValueAtIndex(
				     (CFArrayRef)sps, j))) &&
			    (++idx, bu && same_string(u, bu) &&
			                    !same_string(u, cu))) {
				push_ch(out, cap, &cnt, 4, 1, vd == 1 ? 0 : dn,
				        idx,
				        id64(CFArrayGetValueAtIndex(
						(CFArrayRef)sps, j)),
				        u);
				any = 1;
				bu = 0;
			}
		base = idx;
	}
	push_ch(out, cap, &cnt, 5, !any, 0, 0, 0, 0);
	return cnt;
}
CFDictionaryRef
mak4_dock_ws_bindings_build(CFDictionaryRef ab, CFArrayRef ds)
{
	CFMutableDictionaryRef out =
		CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks,
		                          &kCFTypeDictionaryValueCallBacks);
	CFIndex n, i;
	const void **ks, **vs;
	int64_t rv;
	CFNumberRef num;
	if (!out || !cf_is(ab, CFDictionaryGetTypeID) || !ds ||
	    !(n = CFDictionaryGetCount(ab)) ||
	    !(ks = malloc((size_t)n * 2 * sizeof(*ks))))
		return out;
	for (vs = ks + n, CFDictionaryGetKeysAndValues(ab, ks, vs), i = 0;
	     i < n; i++)
		if (cf_is(ks[i], CFStringGetTypeID) &&
		    cf_is(vs[i], CFStringGetTypeID)) {
			if (same_string(vs[i], CFSTR("AllSpaces")))
				CFDictionarySetValue(out, ks[i],
				                     CFSTR("Sticky"));
			else if ((rv = (int64_t)sp_id(ds, vs[i])) > 0 &&
			         (num = CFNumberCreate(0, kCFNumberSInt64Type,
			                               &rv))) {
				CFDictionarySetValue(out, ks[i], num);
				CFRelease(num);
			}
		}
	free(ks);
	return out;
}

static id
norm_url(id u)
{
	id p;
	id f;
	if (!u)
		return 0;
	if (!MB(u, "isFileURL"))
		return MID(u, "absoluteString");
	p = MID(MID(u, "URLByStandardizingPath"), "path"),
	f = p ? MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id, p,
	             BOOL, NO) :
	        0;
	return f ? MID(f, "absoluteString") : 0;
}

static id
norm_s(id v)
{
	id t = str_val(v);
	id u;
	return mak4_length(t) && (u = url_str(t)) &&
	                       mak4_length(MID(u, "scheme")) ?
	               norm_url(u) :
	               0;
}

void
mak4_task_model_changed(struct mak4_task_model_state *s)
{
	s->generation++;
	s->structural = 1;
}

void
mak4_task_model_notice(struct mak4_task_model_state *s, id n)
{
	if (!n ||
	    (!mak4_eq(n, NSWorkspaceDidActivateApplicationNotification) &&
	     !mak4_eq(n, NSWorkspaceDidDeactivateApplicationNotification)))
		mak4_task_model_changed(s);
}
static int
prepare_model(struct mak4_task_model_state *s, id src, id prev, size_t rev,
              id *out)
{
	id app, next = 0, pid, it, cp, u, path;
	uint64_t gen;
	pid_t act = 0;
	size_t i, n = mak4_count(prev);
	int st, sel, known = 0;
	if (!s->structural && (app = MID(src, "activeApplication")) &&
	    ML(app, "activationPolicy") == 0) {
		act = MSG(pid_t, app, "processIdentifier");
		pid = mak4_integer(act);
		u = MID(app, "bundleURL");
		path = u ? MID(MID(u, "URLByStandardizingPath"), "path") : 0;
		for (i = 0; path && i < n && !known; i++)
			if (mak4_has(mak4_get(((it = mak4_at(prev, i))),
			                      "pids"),
			             pid)) {
				u = url_str(mak4_get(it, "url"));
				known = u && mak4_eq(MID(MID(u, "URLByStandard"
				                                "izingPath"),
				                         "path"),
				                     path);
				i = n;
			}
		if (!known)
			mak4_task_model_changed(s);
	}
	st = s->structural;
	gen = s->generation;
	if (st)
		next = MID(src, "snapshot");
	else {
		for (pid = mak4_integer(act), i = 0; i < n; i++)
			if ((it = mak4_at(prev, i)) &&
			    mak4_flag(mak4_get(it, "active")) !=
			            (sel = act > 0 &&
			                   mak4_has(mak4_get(it, "pids"),
			                            pid))) {
				if (!next)
					next = MID(prev, "mutableCopy");
				cp = MID(it, "mutableCopy");
				mak4_put(cp, "active", mak4_boolean(sel));
				replace_owned(next, i, cp);
			}
		next = next ? (cp = mak4_copy(next), CFRelease(next),
		               mak4_ar(cp)) :
		              prev;
	}
	if (!next || MSG(size_t, src, "revision") != rev)
		return 0;
	if (s->generation == gen)
		s->structural = 0;
	return next != prev && (!st || !mak4_eq(next, prev)) ?
	               (*out = next, 1) :
	               0;
}

int
mak4_task_model_prepare(struct mak4_task_model_state *s, id src, id *out)
{
	id prev = MID(src, "items");
	size_t rev = MSG(size_t, src, "revision");
	__block int ok = 0;
	return mak4_try_block(
		       ^{
			 ok = prepare_model(s, src, prev, rev, out);
		       },
		       0) ?
	               (mak4_task_model_changed(s), 0) :
	               ok;
}
static long
find_tile(id rows, id target, id bundle)
{
	static const CFStringRef ks[2] = { CFSTR("file-data"), CFSTR("url") };
	id want = norm_url(target), row, d, res, sub, s;
	size_t i, n = mak4_count(rows);
	int j;
	for (i = 0; i < n; i++) {
		if (!mak4_kind(((row = mak4_at(rows, i))), "NSDictionary") ||
		    !mak4_kind(((d = mak4_get(row, "tile-data"))),
		               "NSDictionary"))
			continue;
		if (mak4_length(bundle) &&
		    mak4_eq(mak4_get(d, "bundle-identifier"), bundle))
			return (long)i;
		if (!want)
			continue;
		for (res = resolve_bookmark(mak4_get(d, "book")), j = 0;
		     j < 2 && !res; j++)
			if (mak4_kind(((sub = mak4_get_key(d, ks[j]))),
			              "NSDictionary") &&
			    mak4_kind(((s = mak4_get(sub, "_CFURLString"))),
			              "NSString"))
				res = url_str(s);
		if (mak4_eq(norm_url(res), want))
			return (long)i;
	}
	return -1;
}
id
mak4_dock_update_other_rows(id rows, id target, id k, id val, int rem)
{
	id next, rc, td, dc, res;
	long found;
	if (!target || !mak4_kind(rows, "NSArray"))
		return 0;
	next = MID(rows, "mutableCopy");
	if ((found = find_tile(next, target, 0)) < 0 ||
	    (!rem && (!mak4_length(k) || !val))) {
		CFRelease(next);
		return (id)0;
	}
	if (rem)
		MV1(next, "removeObjectAtIndex:", size_t, ((size_t)found));
	else
		rc = MID(mak4_at(next, (size_t)found), "mutableCopy"),
		td = mak4_get(rc, "tile-data"),
		dc = mak4_kind(td, "NSDictionary") ?
		             MID(td, "mutableCopy") :
		             MC("NSMutableDictionary", "new"),
		mak4_set(dc, k, val), mak4_put(rc, "tile-data", dc),
		CFRelease(dc), replace_owned(next, (size_t)found, rc);
	res = mak4_copy(next);
	CFRelease(next);
	return mak4_ar(res);
}

static void
on_main(mak4_wbox w, void (^fn)(id))
{
	dispatch_async(dispatch_get_main_queue(), ^{
	  id o = mak4_wbox_load(w);
	  if (o)
		  fn(o), CFRelease(o);
	});
}

static void
obs_fire(mak4_wbox w, const char *tag, void (^fn)(id))
{
	id o = mak4_wbox_load(w);
	if (o)
		mak4_try_log(tag,
		             ^{
			       fn(o);
			     }),
			CFRelease(o);
}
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
		if (side >= want && side < best_ge) {
			best_ge = side;
			best_ge_i = i;
		} else if (side < want && side > best_lt) {
			best_lt = side;
			best_lt_i = i;
		}
	}
	if (best_ge != SIZE_MAX)
		best = best_ge_i;
	else if (best_lt > 0)
		best = best_lt_i;
	return best;
}
/* The smallest representation covering a 16 pt icon at 2x, decoded whole
 * rather than through ImageIO's subsampling thumbnail path. */
static CGImageRef
menu_source_image(CGImageSourceRef src)
{
	CGImageRef cg;

	if (!src)
		return 0;
	cg = CGImageSourceCreateImageAtIndex(
		src, menu_source_best_index(src, MENU_ICON_PT * 2), 0);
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
/* Dock sub_10003dfc8: set size and scale on a descriptor, prepare it,
 * take imageForImageDescriptor:'s CGImage, and skip placeholders. */
static CGImageRef
menu_isicon_cg(id icon, double pt, double sc)
{
	Class dc = objc_getClass("ISImageDescriptor");
	id desc, img;
	CGImageRef raw, cg = 0;

	if (!icon || !dc || !(desc = MID(MID((id)dc, "alloc"), "init")))
		return 0;
	MV1(desc, "setSize:", CGSize, CGSizeMake(pt, pt));
	MV1(desc, "setScale:", CGFloat, sc);
	MV1(icon, "prepareImagesForImageDescriptors:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, desc));
	img = MSG1(id, icon, "imageForImageDescriptor:", id, desc);
	if (img && !MB(img, "placeholder") &&
	    (raw = MSG(CGImageRef, img, "CGImage")))
		cg = CGImageRetain(raw);
	CFRelease(desc);
	return cg;
}
/* Dock block 0x10000da48 on a (pt * sc)-pixel square bitmap: copy
 * compositing, CTM scaled by sc, the image drawn into {0, 0, pt, pt}.
 * Images that are not square keep their aspect centred in that square. */
static CGImageRef
menu_render(CGImageRef cg, id ns, double pt, double sc)
{
	size_t px = (size_t)(pt * sc);
	CGRect r = CGRectMake(0, 0, pt, pt);
	CGContextRef ctx;
	CGImageRef out;
	CGSize sz;
	double f;
	id gc;

	if ((!cg && !ns) || !px || !(ctx = menu_bitmap_ctx(px, px)))
		return 0;
	sz = cg ? CGSizeMake(CGImageGetWidth(cg), CGImageGetHeight(cg)) :
	          MSG(CGSize, ns, "size");
	if (sz.width > 0 && sz.height > 0 && sz.width != sz.height) {
		f = pt / fmax(sz.width, sz.height);
		r = CGRectMake((pt - sz.width * f) / 2,
		               (pt - sz.height * f) / 2, sz.width * f,
		               sz.height * f);
	}
	CGContextSetBlendMode(ctx, kCGBlendModeCopy);
	CGContextScaleCTM(ctx, sc, sc);
	if (cg)
		CGContextDrawImage(ctx, r, cg);
	else {
		gc = CLS("NSGraphicsContext");
		MV(gc, "saveGraphicsState");
		MV1(gc, "setCurrentContext:", id,
		    MSG2(id, gc, "graphicsContextWithCGContext:flipped:",
		         CGContextRef, ctx, BOOL, NO));
		MSG4(void, ns,
		     "drawInRect:fromRect:operation:fraction:", CGRect, r,
		     CGRect, CGRectZero, size_t, 1, CGFloat, 1.0);
		MV(gc, "restoreGraphicsState");
	}
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return out;
}
/* A 16 pt NSImage holding one exact bitmap per scale, 1x and 2x, the way
 * ECSizedIconImageCache keeps one render per size and scale factor. */
static id
menu_image(id icon, CGImageRef cg, id ns)
{
	static const double scs[2] = { 1, 2 };
	CGSize sz = CGSizeMake(MENU_ICON_PT, MENU_ICON_PT);
	CGImageRef src, out;
	id img = 0, rep;
	size_t i;

	for (i = 0; i < 2; i++) {
		src = icon ? menu_isicon_cg(icon, MENU_ICON_PT, scs[i]) :
		      cg   ? CGImageRetain(cg) :
		             0;
		out = menu_render(src, src ? 0 : ns, MENU_ICON_PT, scs[i]);
		if (src)
			CGImageRelease(src);
		if (!out)
			continue;
		if (!img)
			img = MSG1(id, MID(CLS("NSImage"), "alloc"),
			           "initWithSize:", CGSize, sz);
		rep = MSG1(id, MID(CLS("NSBitmapImageRep"), "alloc"),
		           "initWithCGImage:", CGImageRef, out);
		CGImageRelease(out);
		MV1(rep, "setSize:", CGSize, sz);
		MV1(img, "addRepresentation:", id, rep);
		CFRelease(rep);
	}
	return img;
}
static id
menu_file_image(id path)
{
	Class ic = objc_getClass("ISIcon");
	id u = path ? MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, path) : 0;
	id icon = ic && u ? MSG1(id, MID((id)ic, "alloc"), "initWithURL:", id,
	                         u) :
	                    0;
	id img = menu_image(
		icon, 0,
		icon || !path ? 0 :
				MSG1(id, mak4_ws(), "iconForFile:", id, path));

	if (icon)
		CFRelease(icon);
	return img;
}
static id
menu_hfs_image(uint32_t hfs)
{
	Class ic = objc_getClass("ISIcon");
	char tag[5];
	id ut, tid, icon = 0, v, img;
	int k;

	for (k = 0; k < 4; k++)
		tag[k] = (char)((hfs >> (24 - 8 * k)) & 0xff);
	tag[4] = 0;
	for (k = 0; k < 4; k++)
		if ((unsigned char)tag[k] < 0x20 ||
		    (unsigned char)tag[k] >= 0x7f)
			break;
	if (ic && k == 4 && CLS("UTType") &&
	    (ut = MSG3(id, CLS("UTType"),
	               "typeWithTag:tagClass:conformingToType:", id, STR(tag),
	               id, STR("com.apple.ostype"), id, 0)) &&
	    !MB(ut, "isDynamic") && (tid = MID(ut, "identifier")))
		icon = MSG1(id, MID((id)ic, "alloc"), "initWithType:", id,
		            tid);
	img = menu_image(
		icon, 0,
		icon || !(v = NSFileTypeForHFSTypeCode(hfs)) ?
			0 :
			MSG1(id, mak4_ws(), "iconForFileType:", id, v));
	if (icon)
		CFRelease(icon);
	return img;
}
/* Image data or file: decoded whole, else drawn by NSImage (ns is +1). */
static id
menu_decoded_image(CGImageSourceRef src, id ns)
{
	CGImageRef cg = menu_source_image(src);
	id img;

	if (cg) {
		img = menu_image(0, cg, 0);
		CGImageRelease(cg);
		if (ns)
			CFRelease(ns);
		return img;
	}
	if (!ns)
		return 0;
	img = menu_image(0, 0, ns);
	CFRelease(ns);
	return img;
}
static id
menu_data_image(id data)
{
	return menu_decoded_image(
		CGImageSourceCreateWithData((CFDataRef)data, 0),
		MSG1(id, MID(CLS("NSImage"), "alloc"), "initWithData:", id,
		     data));
}
static id
menu_path_image(id path)
{
	const char *p = mak4_fsrep(path);
	CFURLRef url =
		p && *p ? CFURLCreateFromFileSystemRepresentation(
				  0, (const UInt8 *)p, (CFIndex)strlen(p), 0) :
			  0;
	CGImageSourceRef src = url ? CGImageSourceCreateWithURL(url, 0) : 0;
	id img;

	if (url)
		CFRelease(url);
	if ((img = menu_decoded_image(
		     src, MSG1(id, MID(CLS("NSImage"), "alloc"),
		               "initWithContentsOfFile:", id, path))))
		return img;
	return MSG1(BOOL, MC("NSFileManager", "defaultManager"),
	            "fileExistsAtPath:", id, path) ?
	               menu_file_image(path) :
	               0;
}

static id
cached_icon(int kind, uint32_t hfs, id obj)
{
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
	id img = 0;
	void *pool;

	if (kind == 3) {
		const unsigned char *b =
			MSG(const unsigned char *, obj, "bytes");
		if (!b || !(len = mak4_length(obj)))
			return 0;
		for (i = 0; i < len; i++)
			h = (h ^ b[i]) * 1099511628211ULL;
	} else if (kind < 2 && !obj)
		return 0;
	for (i = cnt; i-- > 0;)
		if (lru[i].kind == kind &&
		    (kind == 2 ? lru[i].hfs == hfs :
		     kind == 3 ? lru[i].hash == h && lru[i].len == len :
		                 mak4_eq(lru[i].path, obj))) {
			img = lru[i].img;
			mak4_lru_promote(lru, sizeof(tmp), cnt, i, &tmp);
			return img;
		}
	pool = objc_autoreleasePoolPush();
	img = kind == 2 ? menu_hfs_image(hfs) :
	      kind == 3 ? menu_data_image(obj) :
	      kind == 0 ? menu_path_image(obj) :
	                  menu_file_image(obj);
	objc_autoreleasePoolPop(pool);
	if (!img)
		return 0;
	if (cnt == 64) {
		mak4_rel(lru[0].path);
		mak4_rel(lru[0].img);
		mak4_lru_shift(lru, sizeof(*lru), 64);
		cnt--;
	}
	tmp = (struct icon_lru_entry){
		kind, hfs, h, len, kind < 2 ? mak4_copy(obj) : 0, img
	};
	lru[cnt++] = tmp;
	return img;
}

static void
set_mi_img(id e, id ic)
{
	static int chk, vis;
	if (!ic)
		return;
	MV1(e, "setImage:", id, ic);
	if (!chk) {
		chk = 1;
		vis = mak4_responds(e, "setPreferredImageVisibility:");
	}
	if (vis)
		MV1(e, "setPreferredImageVisibility:", long, 1);
}

static void
rm_obs(id nc, id *slot)
{
	if (*slot) {
		MV1(nc, "removeObserver:", id, (*slot));
		mak4_assign(slot, 0);
	}
}

static void
add_submenu(id menu, const char *title, id sub)
{
	MV1(MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	         STR(title), SEL, 0, id, STR("")),
	    "setSubmenu:", id, sub);
}

static void
open_url_ws(int is_app, id url, id cfg, void (^cb)(id, id))
{
	MSG3(void, mak4_ws(),
	     is_app ? "openApplicationAtURL:configuration:completionHandler:" :
	              "openURL:configuration:completionHandler:",
	     id, url, id, cfg, void (^)(id, id), cb);
}
static id
cached_mark_img(int w)
{
	static id c[2];
	id img, cfg, st;
	if (c[w])
		return c[w];
	img = MSG2(id, CLS("NSImage"),
	           "imageWithSystemSymbolName:accessibilityDescription:", id,
	           STR(w ? "circle.fill" : "diamond.fill"), id,
	           STR(w ? "Edited" : "Minimized"));
	if (img && w && CLS("NSImageSymbolConfiguration") &&
	    (cfg = MSG2(id, CLS("NSImageSymbolConfiguration"),
	                "configurationWithPointSize:weight:", double, 6.0,
	                double, NSFontWeightBold)) &&
	    (st = MSG1(id, img, "imageWithSymbolConfiguration:", id, cfg)))
		img = st;
	return img ? (mak4_assign(&c[w], img), c[w]) : 0;
}

static void
set_mixed(id e, int w)
{
	MV1(e, "setState:", long, ((-1L)));
	MV1(e, "setMixedStateImage:", id, cached_mark_img(w));
}

static id
new_mi(id t, const char *sel)
{
	return mak4_ar(MSG3(id, MID(CLS("NSMenuItem"), "alloc"),
	                    "initWithTitle:action:keyEquivalent:", id,
	                    (t ? t : STR("")), SEL,
	                    (sel ? sel_registerName(sel) : 0), id, STR("")));
}

static id
new_menu(id t)
{
	id m = MSG1(id, MID(CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            (t ? t : STR("")));
	MV1(m, "setAutoenablesItems:", BOOL, NO);
	return mak4_ar(m);
}

static id
sec_hdr(id t)
{
	id s = t ? t : STR("");
	id it;
	return mak4_responds(CLS("NSMenuItem"), "sectionHeaderWithTitle:") ?
	               MSG1(id, CLS("NSMenuItem"),
	                    "sectionHeaderWithTitle:", id, s) :
	               (it = new_mi(s, 0), MV1(it, "setEnabled:", BOOL, NO),
	                it);
}

static id
fmt_cf(CFStringRef fmt, id a, id b)
{
	CFStringRef s = CFStringCreateWithFormat(0, 0, fmt, a, b);
	return s ? mak4_ar((id)s) : STR("");
}
static id
merge_ins(id items, id by_url, id url, const char *role, id lbl, id bid,
          int pers, int rec, id fb)
{
	static const char *const bk[5] = { "running", "active", "hidden",
	                                   "persistent", "recent" };
	id it = url ? MSG1(id, by_url, "objectForKey:", id, url) : 0;
	int i;
	if (!it) {
		it = mak4_dict();
		mak4_put(it, "id", (url ? url : fb));
		mak4_put(it, "role", STR(role));
		mak4_put(it, "label", (lbl ? lbl : STR("")));
		mak4_put(it, "pids", mak4_arr());
		for (i = 0; i < 5; i++)
			mak4_put(it, bk[i], mak4_boolean(0));
		if (url) {
			mak4_put(it, "url", url);
			mak4_set(by_url, url, it);
		}
		if (mak4_length(bid))
			mak4_put(it, "bundleIdentifier", bid);
		mak4_add(items, it);
	}
	if (pers)
		mak4_put(it, "persistent", mak4_boolean(1));
	if (rec)
		mak4_put(it, "recent", mak4_boolean(1));
	return it;
}
static void
merge_tiles(id items, id by_url, id bms, id src, int other, int pers, int rec,
            id pfx)
{
	static const char *const sk[4] = { "arrangement", "displayas",
	                                   "showas", "preferreditemsize" };
	size_t i, j, n = mak4_count(src);
	id row, d, ty, bk, u, bid, lbl, it, v;
	for (i = 0; i < n; i++) {
		row = dict_val(mak4_at(src, i));
		d = dict_val(mak4_get(row, "tile-data"));
		if (string_is(ty = str_val(mak4_get(row, "tile-type")),
		              CFSTR("trash-tile")))
			continue;
		bk = mak4_get(d, "book");
		u = norm_url(resolve_bookmark(bk));
		if (u && bms && mak4_kind(bk, "NSData"))
			mak4_set(bms, u, bk);
		if (!u)
			u = norm_s(mak4_get(dict_val(mak4_get(d, "file-data")),
			                    "_CFURLString"));
		if (!u)
			u = norm_s(mak4_get(dict_val(mak4_get(d, "url")),
			                    "_CFURLString"));
		if (string_is(ty, CFSTR("spacer-tile")) ||
		    string_is(ty, CFSTR("small-spacer-tile"))) {
			v = mak4_get(row, "GUID");
			merge_ins(items, by_url, 0, "spacer", STR(""), 0, pers,
			          0,
			          fmt_cf(CFSTR("%@:spacer:%@"), pfx,
			                 v ? v : mak4_num_u(i)));
		} else if (!other &&
		           ((bid = str_val(mak4_get(d, "bundle-identifier"))),
		            u || mak4_length(bid)))
			merge_ins(items, by_url, u, "application",
			          str_val(mak4_get(d, "file-label")), bid,
			          pers, rec,
			          fmt_cf(CFSTR("bundle:%@"),
			                 bid ? bid : STR(""), 0));
		else if (other && u) {
			lbl = str_val(mak4_get(d, "file-label"));
			it = merge_ins(
				items, by_url, u,
				string_is(ty, CFSTR("directory-tile")) ?
					"directory" :
				string_is(ty, CFSTR("url-tile")) ? "url" :
								   "file",
				lbl ? lbl : str_val(mak4_get(d, "label")), 0,
				1, 0, STR(""));
			for (j = 0; j < 4; j++) {
				if (mak4_kind(
					    ((v = mak4_get_string(d, sk[j]))),
					    "NSNumber"))
					mak4_put(it, sk[j], v);
			}
		}
	}
}
static id
items_read_preferences(id s, SEL c)
{
	CFStringRef rk[4] = { CFSTR("persistent-apps"),
	                      CFSTR("persistent-others"), CFSTR("recent-apps"),
	                      CFSTR("show-recents") };
	CFArrayRef ks =
		CFArrayCreate(0, (const void **)rk, 4, &kCFTypeArrayCallBacks);
	CFDictionaryRef p;
	(void)s, (void)c,
		CFPreferencesSynchronize(CFSTR("com.apple.dock"),
		                         kCFPreferencesCurrentUser,
		                         kCFPreferencesAnyHost);
	p = ks ? CFPreferencesCopyMultiple(ks, CFSTR("com.apple.dock"),
	                                   kCFPreferencesCurrentUser,
	                                   kCFPreferencesAnyHost) :
	         0;
	if (ks)
		CFRelease(ks);
	return p ? mak4_ar((id)p) : MC("NSDictionary", "dictionary");
}

static long
cmp_pid(id a, id b, void *ctx)
{
	(void)ctx;
	return (MSG(int, mak4_get(a, "pid"), "intValue") >
	        MSG(int, mak4_get(b, "pid"), "intValue")) -
	       (MSG(int, mak4_get(a, "pid"), "intValue") <
	        MSG(int, mak4_get(b, "pid"), "intValue"));
}
static id
items_running_applications(id s, SEL c)
{
	id apps = mak4_arr(), fr = MID(mak4_ws(), "frontmostApplication");
	id run = MID(mak4_ws(), "runningApplications"), a, rec, nm, u, bid;
	pid_t act = fr ? MSG(pid_t, fr, "processIdentifier") : 0, pid;
	size_t i, n = mak4_count(run);
	for ((void)s, (void)c, i = 0; i < n; i++) {
		if (ML((a = mak4_at(run, i)), "activationPolicy") != 0 ||
		    MB(a, "isTerminated"))
			continue;
		pid = MSG(pid_t, a, "processIdentifier");
		nm = MID(a, "localizedName");
		rec = mak4_dict();
		mak4_put(rec, "pid", mak4_integer(pid));
		mak4_put(rec, "label", (nm ? nm : STR("")));
		mak4_put(rec, "active", mak4_boolean(pid == act));
		mak4_put(rec, "hidden", mak4_boolean(MB(a, "isHidden")));
		if ((u = MID(a, "bundleURL")))
			mak4_put(rec, "url", MID(u, "absoluteString"));
		if ((bid = MID(a, "bundleIdentifier")))
			mak4_put(rec, "bundleIdentifier", bid);
		mak4_add(apps, rec);
	}
	MV2(apps, "sortUsingFunction:context:", long (*)(id, id, void *),
	    cmp_pid, void *, 0);
	return apps;
}
static id
item_by_id(id self, id ident)
{
	id items = dock_items_data(self)->items, c;
	size_t i, n = ident ? mak4_count(items) : 0;
	for (i = 0; i < n; i++)
		if (mak4_eq(mak4_get(((c = mak4_at(items, i))), "id"), ident))
			return c;
	return 0;
}
static void
do_publish(id self)
{
	struct di_state *s = dock_items_data(self);
	id next = 0;
	if (!mak4_mainthread()) {
		on_main(s->weak, ^(id o) {
		  do_publish(o);
		});
		return;
	}
	if (!mak4_task_model_prepare(&s->ms, self, &next))
		return;
	mak4_assign(&s->items, next);
	s->rev++;
	mak4_try_log("dock-items publish", ^{
	  id ks = mak4_copy(MID(s->subs, "allKeys"));
	  chg_blk cb;
	  size_t i, n;
	  if (s->changed)
		  s->changed(s->items, s->rev);
	  for (i = 0, n = mak4_count(ks); i < n; i++) {
		  if ((cb = (chg_blk)MSG1(id, s->subs, "objectForKey:", id,
			                  mak4_at(ks, i))))
			  cb(s->items, s->rev);
	  }
	  CFRelease(ks);
	});
}
static void
do_schedule(id self)
{
	struct di_state *s = dock_items_data(self);
	size_t gen = s->gen;
	if (s->started && !s->pending && (s->pending = 1))
		on_main(s->weak, ^(id o) {
		  if (dock_items_data(o)->gen == gen)
			  dock_items_data(o)->pending = 0,
			  mak4_try_log("dock-items schedule", ^{
			    if (dock_items_data(o)->started)
				    do_publish(o);
			  });
		});
}
static void
watch_prefs_vnode(id self)
{
	struct di_state *s = dock_items_data(self);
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
	                                   (uintptr_t)fd, mask,
	                                   dispatch_get_main_queue()))) {
		close(fd);
		return;
	}
	s->pdir = src;
	dispatch_source_set_event_handler(src, ^{
	  unsigned long fl = dispatch_source_get_data(src);
	  obs_fire(w, is_file ? "dock pref vnode" : "dock pref dir", ^(id o) {
	    struct di_state *os = dock_items_data(o);
	    const char *p = mak4_fsrep(os->ppath);
	    if (os->gen != gen || !os->started ||
		(!is_file && (!p || access(p, F_OK))))
		    return;
	    if (!is_file ||
		(fl & (DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME)))
		    watch_prefs_vnode(o);
	    os->pdirty = 1, mak4_task_model_changed(&os->ms), do_schedule(o);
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
	struct di_state *s = dock_items_data(self);
	id nc;
	size_t i, n;
	if (full && !mak4_mainthread()) {
		on_main(s->weak, ^(id o) {
		  stop_obs(o, 1);
		});
		return;
	}
	if (full) {
		s->started = s->pending = 0;
		s->gen++;
		mak4_assign(&s->cprefs, 0);
		mak4_assign(&s->bms, 0);
	}
	if (s->ws_obs) {
		for (nc = mak4_ws_nc(), i = 0, n = mak4_count(s->ws_obs);
		     i < n; i++)
			MV1(nc, "removeObserver:", id, mak4_at(s->ws_obs, i));
		mak4_assign(&s->ws_obs, 0);
	}
	rm_obs(mak4_nc(), &s->app_obs);
	rm_obs(mak4_dnc(), &s->pref_obs);
	if (s->cached_spaces)
		CFRelease(s->cached_spaces);
	s->cached_spaces = 0;
	mak4_cancel_source(&s->pdir);
}
static void
begin_obs(id self)
{
	struct di_state *s = dock_items_data(self);
	id nms[7] = { NSWorkspaceDidLaunchApplicationNotification,
	              NSWorkspaceDidTerminateApplicationNotification,
	              NSWorkspaceDidActivateApplicationNotification,
	              NSWorkspaceDidDeactivateApplicationNotification,
	              NSWorkspaceDidHideApplicationNotification,
	              NSWorkspaceDidUnhideApplicationNotification,
	              NSWorkspaceActiveSpaceDidChangeNotification };
	id mq = MC("NSOperationQueue", "mainQueue"), nc = mak4_ws_nc(), dir, t;
	mak4_wbox w = s->weak;
	int i;
	void (^wsb)(id) = ^(id note) {
	  id nm = note ? MID(note, "name") : 0;
	  obs_fire(w, "workspace observer", ^(id o) {
	    mak4_task_model_notice(&dock_items_data(o)->ms, nm),
		    do_schedule(o);
	  });
	};
	void (^spb)(id) = ^(id note) {
	  (void)note;
	  obs_fire(w, "spaces cache invalidate", ^(id o) {
	    if (dock_items_data(o)->cached_spaces)
		    CFRelease(dock_items_data(o)->cached_spaces);
	    dock_items_data(o)->cached_spaces = 0;
	  });
	};
	if (!mak4_mainthread() || s->started)
		return;
	for (s->started = 1, s->gen++, mak4_assign(&s->ws_obs, mak4_arr()),
	    i = 0;
	     i < 7; i++) {
		if ((t = mak4_addobs(nc, nms[i], 0, mq, i < 6 ? wsb : spb)))
			mak4_add(s->ws_obs, t);
	}
	mak4_assign(
		&s->app_obs,
		mak4_addobs(mak4_nc(),
		            NSApplicationDidChangeScreenParametersNotification,
		            0, mq, spb));
	mak4_assign(&s->pref_obs,
	            mak4_addobs(mak4_dnc(), STR("com.apple.dock.prefchanged"),
	                        0, mq, ^(id note) {
				  (void)note;
				  obs_fire(w, "dock pref observer", ^(id o) {
				    dock_items_data(o)->pdirty = 1,
				    mak4_task_model_changed(
					    &dock_items_data(o)->ms),
				    do_schedule(o);
				  });
				}));
	dir = mak4_path_join(NSHomeDirectory(), "Library/Preferences");
	mak4_assign(&s->pdir_path, dir);
	mak4_assign(&s->ppath, mak4_path_join(dir, "com.apple.dock.plist"));
	watch_prefs_vnode(self);
	login_refresh_async();
	MV(self, "refresh");
}

static id
items_init(id self, SEL cmd)
{
	static int lk;
	struct di_state *s;
	if (!(self = MSUPER(id, self, objc_getClass("NSObject"), cmd)))
		return 0;
	s = dock_items_data(self);
	mak4_assign(&s->items, MC("NSArray", "array"));
	s->subs = MC("NSMutableDictionary", "new");
	s->weak = mak4_wbox_new(self);
	if (!lk) {
		lk = 1;
		login_refresh_async();
	}
	return self;
}

static id
items_items(id self, SEL cmd)
{
	(void)cmd;
	return dock_items_data(self)->items;
}

static id
items_active_application(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MID(mak4_ws(), "frontmostApplication");
}

static size_t
items_revision(id self, SEL cmd)
{
	(void)cmd;
	return dock_items_data(self)->rev;
}

static size_t
items_current_modifier_flags(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MSG(size_t, CLS("NSEvent"), "modifierFlags");
}

static void
items_refresh(id self, SEL cmd)
{
	struct di_state *st = dock_items_data(self);

	(void)cmd;
	st->pdirty = 1;
	mak4_task_model_changed(&st->ms);
	do_publish(self);
}

static void
items_start(id self, SEL cmd)
{
	struct di_state *st = dock_items_data(self);

	(void)cmd;
	st->manual = 1;
	begin_obs(self);
}

static void
items_stop(id self, SEL cmd)
{
	struct di_state *st = dock_items_data(self);

	(void)cmd;
	st->manual = 0;
	if (!mak4_count(st->subs))
		stop_obs(self, 1);
}

static void
items_dealloc(id self, SEL cmd)
{
	struct di_state *st = dock_items_data(self);
	id *p[7] = { &st->items, &st->ppath,  &st->pdir_path, &st->subs,
	             &st->bms,   &st->cprefs, &st->badges };
	int i;

	for (stop_obs(self, 0), i = 0; i < 7; i++)
		mak4_assign(p[i], 0);
	if (st->cached_spaces)
		CFRelease(st->cached_spaces);
	st->cached_spaces = 0;
	mak4_assign_block(&st->changed, 0);
	if (st->weak) {
		mak4_rel((id)st->weak);
		st->weak = 0;
	}
	MSUPER(void, self, objc_getClass("NSObject"), cmd);
}
static id
items_snapshot(id self, SEL cmd)
{
	struct di_state *s = dock_items_data(self);
	id apps, app, badge, items, by_url, pid, u, bid, it, cand, pids, v;
	size_t i, j, n, m;
	int wr;
	(void)cmd;
	if (s->pdirty || !s->cprefs) {
		mak4_assign(&s->cprefs, MID(self, "readPreferences"));
		s->pdirty = 0;
	}
	if (!s->bms)
		s->bms = MC("NSMutableDictionary", "new");
	MV(s->bms, "removeAllObjects");
	apps = MID(self, "runningApplications");
	items = mak4_arr();
	by_url = mak4_dict();
	merge_ins(
		items, by_url,
		norm_s(STR("file:///System/Library/CoreServices/Finder.app/")),
		"application", STR("Finder"), STR("com.apple.finder"), 1, 0,
		STR("finder"));
	merge_tiles(items, by_url, s->bms,
	            arr_val(mak4_get(s->cprefs, "persistent-apps")), 0, 1, 0,
	            STR("persistent-apps"));
	if (!mak4_kind(((v = mak4_get(s->cprefs, "show-recents"))),
	               "NSNumber") ||
	    mak4_flag(v))
		merge_tiles(items, by_url, s->bms,
		            arr_val(mak4_get(s->cprefs, "recent-apps")), 0, 0,
		            1, STR("recent-apps"));
	for (i = 0, n = mak4_count(apps); i < n; i++) {
		app = dict_val(mak4_at(apps, i));
		u = norm_s(mak4_get(app, "url"));
		bid = str_val(mak4_get(app, "bundleIdentifier"));
		pid = mak4_get(app, "pid");
		if (!mak4_kind(pid, "NSNumber") ||
		    MSG(int, pid, "intValue") <= 0 ||
		    (!u && !mak4_length(bid)))
			continue;
		for (it = u ? MSG1(id, by_url, "objectForKey:", id, u) : 0,
		    j = 0, m = u ? 0 : mak4_count(items);
		     j < m; j++)
			if (mak4_eq(mak4_get(((cand = mak4_at(items, j))),
			                     "bundleIdentifier"),
			            bid))
				it = it ? (j = m, (id)0) : cand;
		if (!it)
			it = merge_ins(items, by_url, u, "application",
			               str_val(mak4_get(app, "label")), bid, 0,
			               0,
			               fmt_cf(CFSTR("bundle:%@"),
			                      bid ? bid : STR(""), 0));
		pids = mak4_get(it, "pids");
		if (!mak4_has(pids, pid))
			mak4_add(pids, pid);
		wr = mak4_flag(mak4_get(it, "running"));
		mak4_put(it, "running", mak4_boolean(1));
		mak4_put(it, "active",
		         mak4_boolean(mak4_flag(mak4_get(it, "active")) ||
		                      mak4_flag(mak4_get(app, "active"))));
		mak4_put(it, "hidden",
		         mak4_boolean(
				 (!wr || mak4_flag(mak4_get(it, "hidden"))) &&
				 mak4_flag(mak4_get(app, "hidden"))));
		badge = s->badges ?
		                MSG1(id, s->badges, "objectForKey:", id, pid) :
		                0;
		if (!mak4_length(badge))
			badge = str_val(mak4_get(app, "badge"));
		if (mak4_length(badge) && !mak4_get(it, "badge"))
			mak4_put(it, "badge", badge);
	}
	merge_tiles(items, by_url, s->bms,
	            arr_val(mak4_get(s->cprefs, "persistent-others")), 1, 1, 0,
	            STR("other"));
	return items;
}

static id
items_subscribe(id self, SEL cmd, chg_blk cb)
{
	struct di_state *s = dock_items_data(self);
	id tok;
	chg_blk cp;
	if ((void)cmd, !mak4_mainthread())
		return 0;
	begin_obs(self);
	tok = MID(MC("NSUUID", "UUID"), "UUIDString");
	if (cb) {
		cp = Block_copy(cb);
		mak4_set(s->subs, tok, (id)cp);
		Block_release(cp);
		cb(s->items, s->rev);
	}
	return tok;
}

static id
items_app_menu_entries(id s, SEL c, pid_t pid)
{
	mach_port_t port = mak4_app_menu_port_for_pid(pid);
	CFAbsoluteTime t0;
	CFArrayRef own;
	if ((void)s, (void)c, !port)
		return 0;
	t0 = CFAbsoluteTimeGetCurrent();
	own = mak4_app_menu_copy(port, 80);
	if (own || CFAbsoluteTimeGetCurrent() - t0 >= 0.05)
		return mak4_ar((id)own);
	mak4_app_menu_invalidate_pid(pid);
	port = mak4_app_menu_port_for_pid(pid);
	return mak4_ar((id)(port ? mak4_app_menu_copy(port, 80) : 0));
}
static id
items_fallback_windows(id s, SEL c, pid_t pid, BOOL active)
{
	struct mak4_app_window w[64];
	size_t n = app_wlist(pid, w, 64), i;
	id list = mak4_arr(), e;
	for ((void)s, (void)c, (void)active, i = 0; i < n && i < 64; i++) {
		e = mak4_dict();
		mak4_put(e, "wid", mak4_num_u(w[i].wid));
		mak4_put(e, "space", mak4_u64(w[i].space_id));
		mak4_put(e, "minimized", mak4_boolean(w[i].minimized));
		mak4_put(e, "active", mak4_boolean(w[i].active));
		mak4_put(e, "title", STR(w[i].title));
		mak4_add(list, e);
	}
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

static void
rc_drop(size_t i)
{
	mak4_rel(rc_cache[i].bundle);
	mak4_rel(rc_cache[i].urls);
	mak4_rel(rc_cache[i].names);
	mak4_lru_shift(&rc_cache[i], sizeof(*rc_cache), rc_cache_count - i);
	rc_cache_count--;
}

static id
rc_cached_names(id rec)
{
	size_t i;
	for (i = rc_cache_count; i-- > 0;)
		if (rc_cache[i].urls == rec)
			return rc_cache[i].names;
	return 0;
}
static id
items_recent_documents(id s, SEL c, id bundle)
{
	static id cls;
	const char *cn =
		"NSDictionary\0NSArray\0NSString\0NSData\0NSNumber\0NSUUID";
	char p[PATH_MAX];
	id low, data, root, items, urls, names, fm, it, vis, u, dp;
	struct stat st;
	int ver = 0;
	size_t i, n;
	if ((void)s, (void)c, !mak4_length(bundle))
		return MC("NSArray", "array");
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
		return MC("NSArray", "array");
	for (i = rc_cache_count; i-- > 0;) {
		struct rc_entry *e = &rc_cache[i], tmp;
		if (e->ver == ver && e->ino == st.st_ino &&
		    e->size == st.st_size &&
		    e->mtime.tv_sec == st.st_mtimespec.tv_sec &&
		    e->mtime.tv_nsec == st.st_mtimespec.tv_nsec &&
		    mak4_eq(e->bundle, low)) {
			id out = e->urls;
			mak4_lru_promote(rc_cache, sizeof(tmp), rc_cache_count,
			                 i, &tmp);
			return out;
		}
	}
	if (!(data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	                  STR(p))))
		return MC("NSArray", "array");
	if (!cls)
		for (cls = MC("NSMutableSet", "new"), i = 0; i < 6;
		     i++, cn += strlen(cn) + 1) {
			if (CLS(cn))
				mak4_add(cls, CLS(cn));
		}
	root = MSG3(id, CLS("NSKeyedUnarchiver"),
	            "unarchivedObjectOfClasses:fromData:error:", id, cls, id,
	            data, id *, 0);
	if (!mak4_kind(root, "NSDictionary") ||
	    !mak4_kind(((items = mak4_get(root, "items"))), "NSArray"))
		return MC("NSArray", "array");
	for (urls = mak4_arr(), names = mak4_arr(),
	    fm = MC("NSFileManager", "defaultManager"), i = 0,
	    n = mak4_count(items);
	     i < n && mak4_count(urls) < 10; i++)
		if (mak4_kind(((it = mak4_at(items, i))), "NSDictionary") &&
		    (!(vis = mak4_get(it, "visibility")) ||
		     !MSG(int, vis, "intValue")) &&
		    (u = resolve_bookmark(mak4_get(it, "Bookmark"))) &&
		    MB(u, "isFileURL") && (dp = MID(u, "path")) &&
		    MSG1(BOOL, fm, "fileExistsAtPath:", id, dp)) {
			mak4_add(urls, u);
			mak4_add(names,
			         MSG1(id, fm, "displayNameAtPath:", id, dp));
		}
	for (i = 0; i < rc_cache_count; i++)
		if (mak4_eq(rc_cache[i].bundle, low)) {
			rc_drop(i);
			break;
		}
	if (rc_cache_count == RC_CACHE_CAP)
		rc_drop(0);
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
	if (!(pl = (id)CFDictionaryGetValue(plugins, path))) {
		base = MID(b, "builtInPlugInsURL");
		u = base ? MSG1(id, base, "URLByAppendingPathComponent:", id,
		                name) :
		           0;
		cb = u ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, u) :
		         0;
		ty = cb && MB(cb, "load") ? MSG(Class, cb, "principalClass") :
		                            Nil;
		pr = objc_getProtocol("NSDockTilePlugIn");
		if (!ty ||
		    (pr ? !class_conformsToProtocol(ty, pr) :
		          !class_getInstanceMethod(
				  ty, sel_registerName("setDockTile:"))))
			return;
		pl = MID((id)ty, "new");
		MV1(pl, "setDockTile:", id,
		    MID(MC("NSApplication", "sharedApplication"), "dockTile"));
		CFDictionarySetValue(plugins, path, pl);
		CFRelease(pl);
	}
	m = mak4_responds(pl, "dockMenu") ? MID(pl, "dockMenu") : 0;
	for (arr = m ? MID(m, "itemArray") : 0, i = 0, n = mak4_count(arr);
	     i < n; i++) {
		cp = mak4_copy(mak4_at(arr, i));
		mak4_add(items, cp);
		CFRelease(cp);
	}
}
static id
items_plugin_items(id s, SEL c, id app)
{
	static CFMutableDictionaryRef plugins;
	id b = app ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, app) : 0;
	id info = b ? MID(b, "infoDictionary") : 0,
	   name = info ? mak4_get(info, "NSDockTilePlugIn") : 0, items;
	if ((void)s, (void)c,
	    !mak4_kind(name, "NSString") || !mak4_length(name))
		return MC("NSArray", "array");
	if (!plugins)
		plugins = CFDictionaryCreateMutable(
			0, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
	items = mak4_arr();
	return mak4_try_block(
		       ^{
			 load_plugin_items(plugins, b, app, name, items);
		       },
		       0) ?
	               MC("NSArray", "array") :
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

static LSSharedFileListRef
login_create(void)
{
	return LSSharedFileListCreate(0, kLSSharedFileListSessionLoginItems,
	                              0);
}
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
	CFIndex i, n = items ? CFArrayGetCount((CFArrayRef)items) : 0;
	LSSharedFileListItemRef found = 0, it;
	CFURLRef u;
	id su;
	for (i = 0; i < n && (!want || !found); i++)
		if ((u = LSSharedFileListItemCopyResolvedURL(
			     (it = (void *)CFArrayGetValueAtIndex(
				      (CFArrayRef)items, i)),
			     3, 0))) {
			su = MID(((id)u), "URLByStandardizingPath");
			if (dst && su)
				CFSetAddValue(dst, (const void *)su);
			if (want && mak4_eq(su, want))
				found = it;
			CFRelease(u);
		}
	if (keep)
		*keep = items;
	else if (items)
		CFRelease(items);
	return found;
}

static CFMutableSetRef
login_copy_urls_sync(LSSharedFileListRef list)
{
	CFMutableSetRef set =
		list ? CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks) : 0;
	if (set)
		login_scan(list, set, 0, 0);
	return set;
}
static void
login_refresh_async(void)
{
	if (login_loading)
		return;
	login_loading = 1;
	login_dirty = 0;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 void *pool = objc_autoreleasePoolPush();
			 LSSharedFileListRef tmp = login_create();
			 CFMutableSetRef set = login_copy_urls_sync(tmp);
			 if (tmp)
				 CFRelease(tmp);
			 objc_autoreleasePoolPop(pool);
			 dispatch_async(dispatch_get_main_queue(), ^{
			   login_loading = 0;
			   login_ensure_list();
			   if (login_dirty) {
				   if (set)
					   CFRelease(set);
				   login_dirty = login_ready = 0;
				   login_refresh_async();
				   return;
			   }
			   if (set) {
				   if (login_urls)
					   CFRelease(login_urls);
				   login_urls = set;
				   login_ready = 1;
			   }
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
	want = MID(app, "URLByStandardizingPath");
	if (!set && want) {
		login_ensure_list();
		if (!login_ready && login_list &&
		    (ns = login_copy_urls_sync(login_list))) {
			if (login_urls)
				CFRelease(login_urls);
			login_urls = ns;
			login_ready = 1;
		}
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
	                                         0, (CFURLRef)app, 0, 0))) {
		CFRelease(add);
		if (login_urls && want)
			CFSetAddValue(login_urls, (const void *)want);
	} else if (set && !on && found) {
		LSSharedFileListItemRemove(list, found);
		if (login_urls && want)
			CFSetRemoveValue(login_urls, (const void *)want);
	}
	if (items)
		CFRelease(items);
	CFRelease(list);
	return found != 0;
}
#pragma clang diagnostic pop

static BOOL
items_is_pid_unresponsive(id s, SEL c, pid_t a)
{
	(void)s;
	(void)c;
	return app_unresp(a) != 0;
}

static BOOL
items_opens_at_login(id s, SEL c, id a)
{
	(void)s;
	(void)c;
	return login_op(a, 0, 0) != 0;
}

static CFArrayRef
items_copy_managed_display_spaces(id self, SEL c)
{
	struct di_state *s = dock_items_data(self);
	if ((void)c, !s->started)
		return copy_ds();
	if (!s->cached_spaces)
		s->cached_spaces = copy_ds();
	return s->cached_spaces ? (CFArrayRef)CFRetain(s->cached_spaces) : 0;
}

static id
items_context_menu_for_item(id self, SEL cmd, id ident)
{
	(void)cmd;
	return MSG2(id, self, "contextMenuForItem:displayID:", id, ident,
	            CGDirectDisplayID, 0);
}

static id
items_space_binding(id self, SEL cmd, id a)
{
	id d;
	id v;

	(void)self;
	(void)cmd;
	d = mak4_length(a) ? mak4_ar((id)CFPreferencesCopyAppValue(
				     CFSTR("app-bindings"),
				     CFSTR("com.apple.spaces"))) :
	                     0;
	v = mak4_kind(d, "NSDictionary") ? MSG1(id, d, "objectForKey:", id,
	                                        MID(a, "lowercaseString")) :
	                                   0;
	return mak4_kind(v, "NSString") ? v : 0;
}
static size_t
other_apps(id keep_pids, int hide)
{
	size_t nk = mak4_count(keep_pids), i, n;
	pid_t solo = nk == 1 ? MSG(int, mak4_at(keep_pids, 0), "intValue") : 0,
	      p;
	id keep = nk > 1 ? MSG1(id, CLS("NSSet"), "setWithArray:", id,
	                        keep_pids) :
	                   0;
	id apps = MID(mak4_ws(), "runningApplications"), a;
	for (i = 0, n = mak4_count(apps); i < n; i++) {
		if (ML((a = mak4_at(apps, i)), "activationPolicy") != 0 ||
		    MB(a, "isTerminated") || MB(a, "isHidden"))
			continue;
		p = MSG(pid_t, a, "processIdentifier");
		if ((nk == 1 && p == solo) ||
		    (keep && mak4_has(keep, mak4_integer(p))))
			continue;
		if (!hide)
			return 1;
		MB(a, "hide");
	}
	return 0;
}

static size_t
items_visible_other_count(id s, SEL c, id a)
{
	(void)s;
	(void)c;
	return other_apps(arr_val(mak4_get(a, "pids")), 0);
}
static void
items_perform_app_menu(id s, SEL cmd, pid_t pid, uint32_t c, uint64_t tag,
                       uint32_t mods, int32_t disp, id title)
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
		if (!t) {
			mak4_app_menu_invalidate_pid(pid);
			port = mak4_app_menu_port_for_pid(pid);
		}
	}
	if (c == 1 && mak4_length(title) && (ts = mak4_utf8(title)) && *ts)
		for (n = app_wlist(pid, l, 64), i = 0; i < n && i < 64; i++)
			if (!strcmp(l[i].title, ts)) {
				if (l[i].space_id)
					sw_sp(mak4_skylight_conn(),
					      l[i].space_id);
				act_win(pid, l[i].wid);
				break;
			}
}

static void
mutate_other(id t, id k, id v, int rem)
{
	id u;
	if (t && (rem || (mak4_length(k) && v)) &&
	    (u = mak4_dock_update_other_rows(
		     read_pref(CFSTR("com.apple.dock"),
		               CFSTR("persistent-others")),
		     t, k, v, rem)))
		write_pref(CFSTR("com.apple.dock"), CFSTR("persistent-others"),
		           u, 1);
}
static void
items_set_other_option(id self, SEL cmd, id key, id value, id url)
{
	(void)self;
	(void)cmd;
	sls_load();
	/* Kept from the implementation shared with setSpaceBinding:, which
	 * counted its third argument first; NSURL does not answer count. */
	mak4_count(url);
	mutate_other(url, key, value, 0);
}

static void
items_set_space_binding(id s, SEL c, id val, id bundle, id pids)
{
	int (*s6)(int, CFDictionaryRef) = (sls_load(), sls[6]);
	int (*s7)(int, int32_t, uint64_t) = sls[7];
	int (*s8)(int, int32_t) = sls[8];
	id old, b, k;
	int cid, all;
	CFArrayRef ds;
	CFDictionaryRef ws;
	uint64_t sid;
	size_t i, cnt = mak4_count(pids);
	pid_t pid;
	if ((void)s, (void)c, !mak4_length(bundle))
		return;
	k = MID(bundle, "lowercaseString");
	old = read_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	b = mak4_kind(old, "NSDictionary") ? MID(old, "mutableCopy") :
	                                     MC("NSMutableDictionary", "new"),
	mak4_length(val) ? mak4_set(b, k, val) : mak4_del(b, k);
	write_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"), b, 0);
	if ((cid = mak4_skylight_conn()) && (ds = copy_ds())) {
		all = mak4_length(val) &&
		      same_string((CFStringRef)val, CFSTR("AllSpaces"));
		sid = !all && mak4_length(val) ? sp_id(ds, (CFStringRef)val) :
		                                 0;
		if (s6 && (ws = mak4_dock_ws_bindings_build((CFDictionaryRef)b,
		                                            ds))) {
			s6(cid, ws);
			CFRelease(ws);
		}
		for (i = 0; i < cnt && i < 64; i++)
			if ((pid = MSG(int, mak4_at(pids, i), "intValue")) > 0)
				all &&s8 ? s8(cid, pid) :
				s7       ? s7(cid, pid, sid) :
					   0;
		CFRelease(ds);
	}
	CFRelease(b);
}
static void
items_set_kept(id s, SEL c, BOOL keep, id app, id bundle, id label)
{
	id old, rows, d, fd, e, lbl;
	CFDataRef bk;
	long found;
	if ((void)s, (void)c, !app)
		return;
	old = read_pref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"));
	rows = mak4_kind(old, "NSArray") ? MID(old, "mutableCopy") :
	                                   MC("NSMutableArray", "new");
	found = find_tile(rows, app, bundle);
	if (keep && found < 0) {
		fd = mak4_dict();
		mak4_put(fd, "_CFURLString", MID(app, "absoluteString"));
		mak4_put(fd, "_CFURLStringType", mak4_integer(15));
		d = mak4_dict();
		mak4_put(d, "file-data", fd);
		lbl = label ? label :
		              MID(MID(app, "URLByDeletingPathExtension"),
		                  "lastPathComponent");
		mak4_put(d, "file-label", (lbl ? lbl : STR("")));
		mak4_put(d, "file-type", mak4_integer(41));
		if (mak4_length(bundle))
			mak4_put(d, "bundle-identifier", bundle);
		if ((bk = CFURLCreateBookmarkData(0, (CFURLRef)app, 0, 0, 0,
		                                  0))) {
			mak4_put(d, "book", ((id)bk));
			CFRelease(bk);
		}
		e = mak4_dict();
		mak4_put(e, "GUID", mak4_num_u(arc4random()));
		mak4_put(e, "tile-data", d);
		mak4_put(e, "tile-type", STR("file-tile"));
		mak4_add(rows, e);
	} else if (!keep && found >= 0)
		MV1(rows, "removeObjectAtIndex:", size_t, ((size_t)found));
	else
		return CFRelease(rows);
	write_pref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"), rows, 1);
	CFRelease(rows);
}
static void
items_force_quit(id self, SEL cmd, pid_t pid)
{
	id app = MSG1(id, CLS("NSRunningApplication"),
	              "runningApplicationWithProcessIdentifier:", pid_t, pid);

	(void)self;
	(void)cmd;
	if (app && !MB(app, "forceTerminate"))
		kill(pid, SIGKILL);
}

static void
items_relaunch_finder(id s, SEL c, pid_t pid)
{
	id finder = MSG1(id, CLS("NSRunningApplication"),
	                 "runningApplicationWithProcessIdentifier:", pid_t,
	                 pid),
	   u;
	pid_t fpid;
	(void)s;
	(void)c;
	u = finder ? MID(finder, "bundleURL") : 0;
	if (!u)
		u = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
		         STR("/System/Library/CoreServices/Finder.app"));
	if (!finder || MB(finder, "isTerminated"))
		return open_url_ws(
			1, u,
			MC("NSWorkspaceOpenConfiguration", "configuration"),
			0);
	fpid = MSG(pid_t, finder, "processIdentifier");
	MB(finder, app_unresp(fpid) ? "forceTerminate" : "terminate");
	CFRetain(finder);
	CFRetain(u);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 if (!MB(finder, "isTerminated") &&
			     !mak4_exit_wait(fpid, 500) &&
			     !MB(finder, "isTerminated"))
				 MB(finder, "forceTerminate"),
					 mak4_exit_wait(fpid, 500);
			 dispatch_async(dispatch_get_main_queue(), ^{
			   open_url_ws(1, u,
			               MC("NSWorkspaceOpenConfiguration",
			                  "configuration"),
			               0),
				   CFRelease(u), CFRelease(finder);
			 });
		       });
}
static void
items_show_all_windows(id s, SEL c, id app)
{
	pid_t pid;
	id nc;
	__block id tok = 0;
	__block dispatch_source_t tmr = 0;
	__block int fired = 0;
	void (^clean)(void);
	if ((void)s, (void)c, !app || MB(app, "isTerminated"))
		return;
	if (((pid = MSG(pid_t, app, "processIdentifier")),
	     MB(app, "isActive")))
		return expose_or_focus(pid);
	nc = (id)CFRetain(mak4_ws_nc());
	tmr = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                             dispatch_get_main_queue());
	clean = ^{
	  fired = 1, rm_obs(nc, &tok), mak4_cancel_source(&tmr);
	};
	tok = mak4_addobs(nc, NSWorkspaceDidActivateApplicationNotification, 0,
	                  MC("NSOperationQueue", "mainQueue"), ^(id note) {
			    id info = MID(note, "userInfo"),
			       act = info ? MSG1(id, info, "objectForKey:", id,
			                         NSWorkspaceApplicationKey) :
			                    0;
			    if (!fired && act &&
			        MSG(pid_t, act, "processIdentifier") == pid)
				    clean(), expose_or_focus(pid);
			  });
	if (tok)
		CFRetain(tok);
	if (tmr) {
		dispatch_source_set_timer(
			tmr, dispatch_time(0, (int64_t)(1500 * NSEC_PER_MSEC)),
			DISPATCH_TIME_FOREVER, 50 * NSEC_PER_MSEC);
		dispatch_source_set_event_handler(tmr, ^{
		  if (!fired)
			  clean();
		});
		dispatch_source_set_cancel_handler(tmr, ^{
		  CFRelease(nc);
		});
		dispatch_resume(tmr);
	} else {
		rm_obs(nc, &tok);
		CFRelease(nc);
	}
	if (MB(app, "isHidden"))
		MB(app, "unhide");
	MSG1(BOOL, app, "activateWithOptions:", size_t, 2UL);
}

static void
items_focus_window(id s, SEL c, pid_t a, uint32_t b)
{
	(void)s, (void)c, focus_win(a, b);
}

static void
items_set_opens_at_login(id s, SEL c, BOOL a, id b)
{
	(void)s, (void)c, login_op(b, 1, a != 0);
}

static id
item_url(struct di_state *s, id item)
{
	id idt = mak4_get(item, "id"),
	   bt = s->bms && idt ?
	                norm_url(resolve_bookmark(
				MSG1(id, s->bms, "objectForKey:", id, idt))) :
	                0;
	return url_str(bt ? bt : mak4_get(item, "url"));
}

static void
add_label(id menu, const char *s)
{
	id e = new_mi(STR(s), 0);
	MV1(e, "setEnabled:", BOOL, NO);
	MV1(menu, "addItem:", id, e);
}

static void
set_indent(id e, id it)
{
	id v = mak4_get(it, "indent");
	long ind;
	if (mak4_kind(v, "NSNumber") && (ind = mak4_int(v)) > 0)
		MV1(e, "setIndentationLevel:", long, ind);
}
static id
add_entry(id self, id into, id ident, id title, int act, int on, id extra)
{
	id e = new_mi(title, "contextAction:"), rep = ident;
	if (extra) {
		id pair[2] = { ident ? ident : STR(""), extra };
		rep = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		           pair, size_t, 2UL);
	}
	MV1(e, "setTarget:", id, self);
	MV1(e, "setTag:", long, ((long)act));
	MV1(e, "setState:", long, ((on ? 1L : 0L)));
	MV1(e, "setRepresentedObject:", id, rep);
	MV1(into, "addItem:", id, e);
	return e;
}

static void
add_sep(id into)
{
	id last;
	if (ML(into, "numberOfItems") &&
	    (!(last = MID(MID(into, "itemArray"), "lastObject")) ||
	     !MB(last, "isSeparatorItem")))
		MV1(into, "addItem:", id, MC("NSMenuItem", "separatorItem"));
}

static void
add_alt(id self, id menu, id ident, const char *t1, int a1, const char *t2,
        int a2, int en2)
{
	id e = add_entry(self, menu, ident, STR(t1), a1, 0, 0);
	MV1(e, "setKeyEquivalentModifierMask:", size_t, 0UL);
	e = add_entry(self, menu, ident, STR(t2), a2, 0, 0);
	MV1(e, "setAlternate:", BOOL, YES);
	MV1(e, "setKeyEquivalentModifierMask:", size_t, ((1UL << 19)));
	if (!en2)
		MV1(e, "setEnabled:", BOOL, NO);
}
static void
add_opts_tail(id self, id opts, id ident, id u)
{
	if (u && MB(u, "isFileURL"))
		add_entry(self, opts, ident, STR("Open at Login"),
		          ACTION_OPEN_AT_LOGIN,
		          ((MSG1(BOOL, self, "opensAtLoginForURL:", id, u) !=
		            0)),
		          0);
	add_entry(self, opts, ident, STR("Show in Finder"),
	          ACTION_SHOW_IN_FINDER, 0, 0);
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
	id ident = mak4_get(item, "id"),
	   lbl = str_val(mak4_get(item, "label")), menu = new_menu(lbl), opts,
	   v, d;
	int g, isdir = string_is(role, CFSTR("directory"));
	long cur, val;
	if (!isdir && !string_is(role, CFSTR("file"))) {
		add_entry(self, menu, ident, STR("Remove from Dock"),
		          ACTION_REMOVE_OTHER, 0, 0);
		add_sep(menu);
		add_entry(self, menu, ident, STR("Open"), ACTION_OPEN, 0, 0);
		return menu;
	}
	if (isdir) {
		for (g = 0; g < 3; g++, p++) {
			v = mak4_get_string(item, gk[g]),
			cur = mak4_kind(v, "NSNumber") ? mak4_int(v) : !g;
			if (g)
				add_sep(menu);
			MV1(menu, "addItem:", id, sec_hdr(STR(gh[g])));
			for (; *p && *p != '|'; p = q + 1) {
				val = *p++ - '0';
				q = strchr(p, '|');
				snprintf(buf, 32, "%.*s", (int)(q - p), p);
				d = mak4_dict();
				mak4_put(d, "key", STR(gk[g]));
				mak4_put(d, "value", mak4_integer(val));
				add_entry(self, menu, ident, STR(buf),
				          ACTION_SET_OTHER_OPTION,
				          ((val == cur)), d);
			}
		}
		add_sep(menu);
	}
	opts = new_menu(STR("Options"));
	add_entry(self, opts, ident, STR("Remove from Dock"),
	          ACTION_REMOVE_OTHER, 0, 0);
	add_opts_tail(self, opts, ident,
	              isdir ? 0 : url_str(mak4_get(item, "url")));
	add_submenu(menu, "Options", opts);
	add_sep(menu);
	add_entry(self, menu, ident,
	          (mak4_length(lbl) ?
	                   fmt_cf(CFSTR("Open \xe2\x80\x9c%@\xe2\x80\x9d"),
	                          lbl, 0) :
	                   STR("Open")),
	          ACTION_OPEN, 0, 0);
	return menu;
}
static void
add_app_items(id self, id items, id menu, id pid, id ident,
              CGDirectDisplayID disp)
{
	int dyn = 0, sub, mk;
	size_t i, n = mak4_count(items);
	id it, nm, e, sa, sm, cn, rep, v, ic;
	uint32_t mask;
	for (i = 0; i < n; i++) {
		if (!mak4_kind(((it = mak4_at(items, i))), "NSDictionary"))
			continue;
		if (mak4_flag(mak4_get(it, "separator"))) {
			MV1(menu, "addItem:", id,
			    MC("NSMenuItem", "separatorItem"));
			dyn = 0;
			continue;
		}
		nm = str_val(mak4_get(it, "name")), nm = nm ? nm : STR("");
		if (mak4_flag(mak4_get(it, "header"))) {
			e = sec_hdr(nm);
			dyn = 0;
			set_indent(e, it);
			MV1(menu, "addItem:", id, e);
			continue;
		}
		if (mak4_flag(mak4_get(it, "dynamic-break")))
			dyn = 0;
		e = new_mi(nm, 0);
		if ((sub = mak4_kind(((sa = mak4_get(it, "sub"))),
		                     "NSArray"))) {
			sm = new_menu(nm);
			add_app_items(self, sa, sm, pid, ident, disp);
			MV1(e, "setSubmenu:", id, sm);
		}
		if (mak4_kind(((cn = mak4_get(it, "command"))), "NSNumber") &&
		    (!sub || mak4_flag(mak4_get(it, "parent-selectable")))) {
			MV1(e, "setTarget:", id, self);
			MV1(e, "setAction:", SEL,
			    sel_registerName("appMenuAction:"));
			rep = mak4_dict();
			mak4_put(rep, "id", (ident ? ident : STR("")));
			mak4_put(rep, "pid", pid);
			mak4_put(rep, "command",
			         mak4_num_u(MSG(unsigned int, cn,
			                        "unsignedIntValue")));
			v = mak4_get(it, "tag");
			mak4_put(rep, "tag",
			         (mak4_kind(v, "NSNumber") ? v :
			                                     mak4_integer(0)));
			mak4_put(rep, "display", mak4_num_u(disp));
			mak4_put(rep, "title", nm);
			MV1(e, "setRepresentedObject:", id, rep);
		}
		v = mak4_get(it, "enabled");
		MV1(e, "setEnabled:", BOOL, ((!v || mak4_flag(v))));
		set_indent(e, it);
		if (mak4_kind(((v = mak4_get(it, "mark"))), "NSNumber")) {
			mk = MSG(int, v, "intValue");
			if (mk == 1 || mk == 2)
				MV1(e, "setState:", long,
				    ((mk == 2 ? 1L : -1L)));
			if (mk == 3 || mk == 4)
				set_mixed(e, mk - 3);
		} else if (mak4_kind(v, "NSString") && mak4_length(v))
			MV1(e, "setState:", long,
			    ((string_is(v, CFSTR("\xe2\x9c\x93")) ? 1L :
			                                            -1L)));
		if (!(v = mak4_get(it, "icon-enabled")) || mak4_flag(v)) {
			ic = mak4_kind(((v = mak4_get(it, "icon-path"))),
			               "NSString") &&
			                     mak4_length(v) ?
			             cached_icon(0, 0, v) :
			     mak4_kind(((v = mak4_get(it, "system-icon"))),
			               "NSNumber") ?
			             cached_icon(2,
			                         MSG(unsigned int, v,
			                             "unsignedIntValue"),
			                         0) :
			     mak4_kind(((v = mak4_get(it, "flat-icon"))),
			               "NSData") ?
			             cached_icon(3, 0, v) :
			             0;
			set_mi_img(e, ic);
		}
		if (mak4_kind(((v = mak4_get(it, "dynamic"))), "NSNumber"))
			mask = mak4_app_menu_decode_dynamic_modifiers(
				MSG(unsigned int, v, "unsignedIntValue")),
			mask && dyn ?
				(MV1(e, "setAlternate:", BOOL, YES),
				 MV1(e, "setKeyEquivalent:", id, STR("")),
				 MV1(e, "setKeyEquivalentModifierMask:",
				     size_t, mask)) :
				(MV1(e, "setKeyEquivalentModifierMask:",
				     size_t, 0UL),
				 dyn = 1);
		else
			dyn = 0;
		MV1(menu, "addItem:", id, e);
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
	if (!item || string_is(mak4_get(item, "role"), CFSTR("spacer")))
		return 0;
	role = str_val(mak4_get(item, "role")),
	role = role ? role : STR("application");
	if (string_is(role, CFSTR("directory")) ||
	    string_is(role, CFSTR("file")) || string_is(role, CFSTR("url")))
		return menu_for_other(self, item, role);
	lbl = mak4_get(item, "label");
	menu = new_menu(lbl);
	app = url_str(mak4_get(item, "url"));
	if (app && !MB(app, "isFileURL"))
		app = 0;
	bid = str_val(mak4_get(item, "bundleIdentifier"));
	run = mak4_flag(mak4_get(item, "running"));
	finder = string_is(bid, CFSTR("com.apple.finder"));
	if (!disp) {
		CGPoint loc = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
		for (scrs = mak4_screens(), i = 0, n = mak4_count(scrs);
		     i <= n && !disp; i++)
			if ((w = i < n ? mak4_at(scrs, i) :
			                 MC("NSScreen", "mainScreen")) &&
			    (i == n ||
			     CGRectContainsPoint(mak4_frame(w), loc)) &&
			    (num = mak4_get(MID(w, "deviceDescription"),
			                    "NSScreenNumber")))
				disp = MSG(unsigned int, num,
				           "unsignedIntValue");
	}
	if (run) {
		pids = arr_val(mak4_get(item, "pids"));
		for (i = 0, n = mak4_count(pids); i < n && !unresp; i++)
			unresp = MSG1(BOOL, self, "isPIDUnresponsive:", pid_t,
			              MSG(int, mak4_at(pids, i), "intValue"));
		if (unresp)
			add_label(menu, "Application Not Responding");
		for (i = 0; !unresp && i < n; i++) {
			pid = mak4_at(pids, i);
			own = MSG1(id, self, "appMenuEntriesForPID:", pid_t,
			           MSG(int, pid, "intValue"));
			for (j = has_w = 0, m = mak4_count(own);
			     j < m && !has_w; j++)
				w = mak4_at(own, j),
				ex = mak4_kind(w, "NSDictionary") ?
				             mak4_get(w, "command") :
				             0,
				has_w = mak4_kind(ex, "NSNumber") &&
				        MSG(unsigned int, ex,
				            "unsignedIntValue") == 1;
			if (!has_w) {
				fb = MSG2(
					id, self,
					"fallbackWindowsForPID:active:", pid_t,
					MSG(int, pid, "intValue"), BOOL,
					mak4_flag(mak4_get(item, "active")));
				for (j = 0, m = mak4_count(fb); j < m; j++) {
					w = mak4_at(fb, j);
					t = str_val(mak4_get(w, "title"));
					if (!mak4_length(t))
						t = str_val(lbl);
					ex = mak4_dict();
					mak4_put(ex, "pid", pid);
					mak4_put(ex, "wid",
					         (mak4_get(w, "wid") ?
					                  mak4_get(w, "wid") :
					                  mak4_integer(0)));
					e = add_entry(self, menu, ident,
					              (t ? t : STR("Window")),
					              ACTION_FOCUS_WINDOW,
					              mak4_flag(mak4_get(
							      w, "active")),
					              ex);
					set_mi_img(
						e,
						cached_icon(2, 0x6777696e, 0));
					if (mak4_flag(
						    mak4_get(w, "minimized")))
						set_mixed(e, 0);
				}
				if (m && mak4_count(own))
					add_sep(menu);
			}
			if (mak4_count(own))
				add_app_items(self, own, menu, pid, ident,
				              disp);
		}
	} else
		for (own = MSG1(id, self, "pluginItemsForURL:", id, app),
		    i = 0, n = mak4_count(own);
		     i < n; i++)
			MV1(menu, "addItem:", id, mak4_at(own, i));
	rec = !finder && mak4_length(bid) ?
	              MSG1(id, self, "recentDocumentsForBundle:", id, bid) :
	              0;
	if ((n = mak4_count(rec)))
		for (add_sep(menu), rnames = rc_cached_names(rec),
		                    fm = MC("NSFileManager", "defaultManager"),
		                    i = 0;
		     i < n; i++) {
			id doc = mak4_at(rec, i), dp = MID(doc, "path");
			if (mak4_length(dp)) {
				e = add_entry(
					self, menu, ident,
					(rnames && i < mak4_count(rnames) ?
					         mak4_at(rnames, i) :
					         MSG1(id, fm,
					              "displayNameAtPath:", id,
					              dp)),
					ACTION_OPEN_RECENT, 0, doc);
				set_mi_img(e, cached_icon(1, 0, dp));
			}
		}
	opts = new_menu(STR("Options"));
	if (!finder && app) {
		int p = mak4_flag(mak4_get(item, "persistent"));
		add_entry(self, opts, ident,
		          STR(p ? "Remove from Dock" : "Keep in Panel"),
		          p ? ACTION_REMOVE_FROM_DOCK : ACTION_KEEP_IN_PANEL,
		          0, 0);
		add_opts_tail(self, opts, ident, app);
	}
	if (mak4_length(bid)) {
		sps = MSG(CFArrayRef, self, "copyManagedDisplaySpaces");
		w = MSG1(id, self, "spaceBindingForBundle:", id, bid);
		cn = sps ? mak4_dock_space_menu_build(sps, (CFStringRef)w, ch,
		                                      16, &vis) :
		           0;
		if (sps)
			CFRelease(sps);
		if (vis && cn) {
			add_sep(opts);
			add_label(opts, "Assign To");
			for (i = 0; i < cn && i < 16; i++)
				MV1(add_entry(self, opts, ident,
				              STR(ch[i].title),
				              ACTION_ASSIGN_SPACE,
				              ch[i].checked,
				              STR(ch[i].space_uuid)),
				    "setIndentationLevel:", long, 1L);
		}
	}
	if (ML(opts, "numberOfItems")) {
		add_sep(menu);
		add_submenu(menu, "Options", opts);
	}
	add_sep(menu);
	if (run) {
		add_entry(self, menu, ident, STR("Show All Windows"),
		          ACTION_SHOW_ALL_WINDOWS, 0, 0);
		if (mak4_flag(mak4_get(item, "hidden")))
			add_entry(self, menu, ident, STR("Show"), ACTION_SHOW,
			          0, 0);
		else
			add_alt(self, menu, ident, "Hide", ACTION_HIDE,
			        "Hide Others", ACTION_HIDE_OTHERS,
			        MSG1(size_t, self,
			             "visibleOtherApplicationCountForItem:",
			             id, item) > 0);
		if (finder) {
			if (unresp ||
			    (MSG(size_t, self, "currentModifierFlags") &
			     (1UL << 19)))
				add_entry(self, menu, ident, STR("Relaunch"),
				          ACTION_RELAUNCH, 0, 0);
		} else if (unresp)
			add_entry(self, menu, ident, STR("Force Quit"),
			          ACTION_FORCE_QUIT, 0, 0);
		else
			add_alt(self, menu, ident, "Quit", ACTION_QUIT,
			        "Force Quit", ACTION_FORCE_QUIT, 1);
	} else
		add_entry(self, menu, ident, STR("Open"), ACTION_OPEN, 0, 0);
	return menu;
}

static id
items_context_menu(id self, SEL cmd, id ident, CGDirectDisplayID disp)
{
	__block id res = 0;
	(void)cmd, mak4_try_log("contextMenuForItem", ^{
	  res = build_context_menu(self, ident, disp);
	});
	return res;
}
static void
run_context_action(id self, id sender)
{
	struct di_state *s = dock_items_data(self);
	id rep = MID(sender, "representedObject"),
	   ident = mak4_kind(rep, "NSArray") ? mak4_at(rep, 0) : rep,
	   extra = mak4_kind(rep, "NSArray") ? mak4_at(rep, 1) : 0;
	id item = item_by_id(self, ident), bid, tu, app, pids;
	long act = ML(sender, "tag");
	size_t i, n;
	int finder;
	if (!item)
		return;
	bid = mak4_get(item, "bundleIdentifier");
	tu = item_url(s, item);
	app = tu && MB(tu, "isFileURL") ? tu : 0;
	if (act == ACTION_FOCUS_WINDOW)
		MV2(self, "focusWindowPID:wid:", pid_t,
		    MSG(int, mak4_get(extra, "pid"), "intValue"), uint32_t,
		    MSG(unsigned int, mak4_get(extra, "wid"),
		        "unsignedIntValue"));
	else if (act == ACTION_OPEN_RECENT) {
		if (app && mak4_kind(extra, "NSURL"))
			MSG4(void, mak4_ws(),
			     "openURLs:withApplicationAtURL:configuration:"
			     "completionHandler:",
			     id,
			     MSG1(id, CLS("NSArray"), "arrayWithObject:", id,
			          extra),
			     id, app, id,
			     MC("NSWorkspaceOpenConfiguration",
			        "configuration"),
			     id, 0);
	} else if (act == ACTION_KEEP_IN_PANEL ||
	           act == ACTION_REMOVE_FROM_DOCK)
		MSG4(void, self, "setKept:forURL:bundle:label:", BOOL,
		     act == ACTION_KEEP_IN_PANEL, id, app, id, bid, id,
		     mak4_get(item, "label"));
	else if (act == ACTION_OPEN_AT_LOGIN)
		MV2(self, "setOpensAtLogin:forURL:", BOOL,
		    ML(sender, "state") != 1L, id, app);
	else if (act == ACTION_ASSIGN_SPACE)
		MSG3(void, self, "setSpaceBinding:forBundle:pids:", id,
		     mak4_length(extra) ? extra : 0, id, bid, id,
		     arr_val(mak4_get(item, "pids")));
	else if (act == ACTION_SET_OTHER_OPTION)
		MSG3(void, self, "setOtherOption:value:forURL:", id,
		     str_val(mak4_get(extra, "key")), id,
		     mak4_get(extra, "value"), id, tu);
	else if (act == ACTION_REMOVE_OTHER)
		MV1(self, "removeOtherURL:", id, tu);
	else if (act == ACTION_HIDE_OTHERS)
		MV1(self, "hideOthersKeepingPIDs:", id,
		    arr_val(mak4_get(item, "pids")));
	else if (act == ACTION_OPEN || act == ACTION_SHOW_IN_FINDER)
		items_perform_action(self, 0,
		                     act == ACTION_SHOW_IN_FINDER ? 1UL : 0UL,
		                     mak4_get(item, "id"), 0);
	else
		for (finder = string_is(bid, CFSTR("com.apple.finder")),
		    pids = arr_val(mak4_get(item, "pids")), i = 0,
		    n = mak4_count(pids);
		     i < n; i++) {
			pid_t pid = MSG(int, mak4_at(pids, i), "intValue");
			id proc = MSG1(
				id, CLS("NSRunningApplication"),
				"runningApplicationWithProcessIdentifier:",
				pid_t, pid);
			if (act == ACTION_RELAUNCH && finder) {
				MV1(self, "relaunchFinderPID:", pid_t, pid);
				i = n;
			} else if (act == ACTION_FORCE_QUIT && !finder)
				MV1(self, "forceQuitPID:", pid_t, pid);
			else if (!proc || MB(proc, "isTerminated") ||
			         (mak4_get(item, "url") &&
			          !mak4_eq(norm_url(MID(proc, "bundleURL")),
			                   norm_s(mak4_get(item, "url")))))
				continue;
			else if (act == ACTION_SHOW_ALL_WINDOWS) {
				MV1(self, "showAllWindowsForApp:", id, proc);
				i = n;
			} else if (act == ACTION_HIDE)
				MB(proc, "hide");
			else if (act == ACTION_SHOW) {
				MB(proc, "unhide");
				MSG1(BOOL, proc,
				     "activateWithOptions:", size_t, 2UL);
			} else if (act == ACTION_QUIT &&
			           !string_is(MID(proc, "bundleIdentifier"),
			                      CFSTR("com.apple.finder")))
				MB(proc, "terminate");
		}
}
static void
items_set_changed(id self, SEL cmd, id block)
{
	struct di_state *s = dock_items_data(self);

	(void)cmd;
	mak4_assign_block(&s->changed, block);
}

static void
items_set_badges(id self, SEL cmd, id a)
{
	struct di_state *s = dock_items_data(self);

	(void)cmd;
	if (!mak4_mainthread()) {
		mak4_wbox cp = (mak4_wbox)mak4_copy(a);
		on_main(s->weak, ^(id o) {
		  MV1(o, "setBadges:", id, ((id)cp));
		});
		mak4_rel((id)cp);
	} else if (!a || !s->badges || !mak4_eq(a, s->badges)) {
		mak4_assign_copy(&s->badges, a);
		mak4_task_model_changed(&s->ms);
		do_schedule(self);
	}
}

static void
items_unsubscribe(id self, SEL cmd, id a)
{
	struct di_state *s = dock_items_data(self);

	(void)cmd;
	if (!mak4_mainthread()) {
		mak4_wbox wt = (mak4_wbox)a;
		on_main(s->weak, ^(id o) {
		  MV1(o, "unsubscribe:", id, ((id)wt));
		});
	} else {
		if (a)
			mak4_del(s->subs, a);
		if (!s->manual && !mak4_count(s->subs))
			stop_obs(self, 1);
	}
}

static void
items_hide_others(id self, SEL cmd, id keep_pids)
{
	(void)self;
	(void)cmd;
	other_apps(keep_pids, 1);
}

static void
items_remove_other_url(id self, SEL cmd, id url)
{
	(void)self;
	(void)cmd;
	mutate_other(url, 0, 0, 1);
}

static void
items_reveal_url(id self, SEL cmd, id url)
{
	(void)self;
	(void)cmd;
	MV1(mak4_ws(), "activateFileViewerSelectingURLs:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, url));
}

static void
items_context_action(id self, SEL cmd, id sender)
{
	(void)cmd;
	mak4_try_log("contextAction", ^{
	  run_context_action(self, sender);
	});
}

static void
items_app_menu_action(id self, SEL cmd, id a)
{
	(void)cmd;
	mak4_try_log("appMenuAction", ^{
	  id p = MID(a, "representedObject"), idt = mak4_get(p, "id");
	  size_t f;
	  uint32_t m;
	  if (mak4_length(idt) && !item_by_id(self, idt))
		  return;
	  f = MSG(size_t, self, "currentModifierFlags");
	  m = ((f & (1UL << 20)) ? 0x100u : 0) |
	      ((f & (1UL << 17)) ? 0x200u : 0) |
	      ((f & (1UL << 19)) ? 0x800u : 0) |
	      ((f & (1UL << 18)) ? 0x1000u : 0);
	  MSG6(void, self,
	       "performAppMenuPID:command:tag:modifiers:display:"
	       "title:",
	       pid_t, MSG(int, mak4_get(p, "pid"), "intValue"), uint32_t,
	       MSG(unsigned int, mak4_get(p, "command"), "unsignedIntValue"),
	       uint64_t, mak4_u64v(mak4_get(p, "tag")), uint32_t, m, int32_t,
	       MSG(int, mak4_get(p, "display"), "intValue"), id,
	       str_val(mak4_get(p, "title")));
	});
}
static void
items_perform_action(id self, SEL cmd, MAK4DockAction act, id ident,
                     err_blk done)
{
	static const char *const ems[4] = {
		"Panel target is unavailable",
		"Panel target has no resolved URL", "Unsupported panel action",
		"Only file targets can be revealed in Finder"
	};
	struct di_state *s = dock_items_data(self);
	id item, role, u = 0, cfg, ein, eout, pids, info, keys, k;
	const char *ks;
	pid_t fb = 0, pid;
	int dock_on = 0, ec = 0, st;
	size_t i, n;
	err_blk dc;
	void (^fin)(id, id);
	(void)cmd;
	if (!mak4_mainthread()) {
		id ic = mak4_copy(ident);
		err_blk dcp = done ? Block_copy(done) : 0;
		mak4_wbox w = s->weak;
		dispatch_async(dispatch_get_main_queue(), ^{
		  id o = mak4_wbox_load(w);
		  if (o) {
			  items_perform_action(o, 0, act, ic, dcp);
			  CFRelease(o);
		  } else if (dcp) {
			  dcp(0);
		  }
		  if (dcp)
			  Block_release(dcp);
		  mak4_rel(ic);
		});
		return;
	}
	item = item_by_id(self, ident),
	role = item ? mak4_get(item, "role") : 0;
	ec = act != MAK4DockActionOpen && act != MAK4DockActionReveal ? 3 :
	     !item || string_is(role, CFSTR("spacer"))                ? 1 :
	     !(u = item_url(s, item))                                 ? 2 :
	     act == MAK4DockActionReveal && !MB(u, "isFileURL")       ? 4 :
	                                                                0;
	if (ec) {
		if (done) {
			info = mak4_dict();
			mak4_set(info, NSLocalizedDescriptionKey,
			         STR(ems[ec - 1]));
			done(MSG3(id, CLS("NSError"),
			          "errorWithDomain:code:userInfo:", id,
			          STR("mak4.panel"), long, ((long)ec), id,
			          info));
		}
		return;
	}
	if (act == MAK4DockActionReveal) {
		MV1(self, "revealURL:", id, u);
		if (done)
			done(0);
		return;
	}
	cfg = MC("NSWorkspaceOpenConfiguration", "configuration");
	ein = MID(MC("NSProcessInfo", "processInfo"), "environment");
	eout = ein ? MID(ein, "mutableCopy") :
	             MC("NSMutableDictionary", "new");
	if ((keys = ein ? MID(eout, "allKeys") : 0))
		for (i = 0, n = mak4_count(keys); i < n; i++)
			if ((k = mak4_at(keys, i)) && (ks = mak4_cstr(k)) &&
			    !strncmp(ks, "MAK4_", 5))
				MV1(eout, "removeObjectForKey:", id, k);
	mak4_put(eout, "ELECTRON_RUN_AS_NODE", STR(""));
	MV1(cfg, "setEnvironment:", id, eout);
	CFRelease(eout);
	MV1(cfg, "setCreatesNewApplicationInstance:", BOOL, NO),
		dc = done ? Block_copy(done) : 0;
	if (string_is(role, CFSTR("application"))) {
		MV1(cfg, "setAllowsRunningApplicationSubstitution:", BOOL, NO);
		if (mak4_flag(mak4_get(item, "running")) &&
		    !mak4_flag(mak4_get(item, "hidden"))) {
			dock_on = mak4_count(
					  MSG1(id, CLS("NSRunningApplication"),
					       "runningApplicationsWithBundleI"
					       "dentifie"
					       "r:",
					       id, STR("com.apple.dock"))) > 0;
			for (pids = arr_val(mak4_get(item, "pids")), i = 0,
			    n = mak4_count(pids);
			     i < n && !dock_on; i++)
				if ((pid = MSG(int, mak4_at(pids, i),
				               "intValue")) > 0) {
					if ((st = app_wstate(pid)) == 1) {
						fb = 0;
						i = n;
					} else if (!fb && st == 2)
						fb = pid;
				}
		}
	}
	fin = ^(id app, id err) {
	  pid_t tp = app ? MSG(pid_t, app, "processIdentifier") : fb;
	  if (!err && fb > 0 && tp > 0)
		  dispatch_async(dispatch_get_global_queue(
					 QOS_CLASS_USER_INITIATED, 0),
			         ^{
				   present_win(tp);
				 });
	  if (err)
		  CFRetain(err);
	  dispatch_async(dispatch_get_main_queue(), ^{
	    if (dc) {
		    dc(err);
		    Block_release(dc);
	    }
	    mak4_rel(err);
	  });
	};
	open_url_ws(string_is(role, CFSTR("application")), u, cfg, fin);
}
Class
mak4_dock_items_class(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "init", (IMP)items_init, "@@:" },
		{ "items", (IMP)items_items, "@@:" },
		{ "activeApplication", (IMP)items_active_application, "@@:" },
		{ "revision", (IMP)items_revision, "Q@:" },
		{ "currentModifierFlags", (IMP)items_current_modifier_flags,
		  "Q@:" },
		{ "readPreferences", (IMP)items_read_preferences, "@@:" },
		{ "runningApplications", (IMP)items_running_applications,
		  "@@:" },
		{ "snapshot", (IMP)items_snapshot, "@@:" },
		{ "dealloc", (IMP)items_dealloc, "v@:" },
		{ "refresh", (IMP)items_refresh, "v@:" },
		{ "start", (IMP)items_start, "v@:" },
		{ "stop", (IMP)items_stop, "v@:" },
		{ "subscribe:", (IMP)items_subscribe, "@@:@?" },
		{ "appMenuEntriesForPID:", (IMP)items_app_menu_entries,
		  "@@:i" },
		{ "fallbackWindowsForPID:active:", (IMP)items_fallback_windows,
		  "@@:iB" },
		{ "isPIDUnresponsive:", (IMP)items_is_pid_unresponsive,
		  "B@:i" },
		{ "recentDocumentsForBundle:", (IMP)items_recent_documents,
		  "@@:@" },
		{ "pluginItemsForURL:", (IMP)items_plugin_items, "@@:@" },
		{ "opensAtLoginForURL:", (IMP)items_opens_at_login, "B@:@" },
		{ "copyManagedDisplaySpaces",
		  (IMP)items_copy_managed_display_spaces, "^{__CFArray=}@:" },
		{ "spaceBindingForBundle:", (IMP)items_space_binding, "@@:@" },
		{ "contextMenuForItem:", (IMP)items_context_menu_for_item,
		  "@@:@" },
		{ "visibleOtherApplicationCountForItem:",
		  (IMP)items_visible_other_count, "Q@:@" },
		{ "performAppMenuPID:command:tag:modifiers:display:title:",
		  (IMP)items_perform_app_menu, "v@:iIQIi@" },
		{ "focusWindowPID:wid:", (IMP)items_focus_window, "v@:iI" },
		{ "setOtherOption:value:forURL:", (IMP)items_set_other_option,
		  "v@:@@@" },
		{ "setSpaceBinding:forBundle:pids:",
		  (IMP)items_set_space_binding, "v@:@@@" },
		{ "setKept:forURL:bundle:label:", (IMP)items_set_kept,
		  "v@:B@@@" },
		{ "setOpensAtLogin:forURL:", (IMP)items_set_opens_at_login,
		  "v@:B@" },
		{ "setChanged:", (IMP)items_set_changed, "v@:@?" },
		{ "setBadges:", (IMP)items_set_badges, "v@:@" },
		{ "unsubscribe:", (IMP)items_unsubscribe, "v@:@" },
		{ "removeOtherURL:", (IMP)items_remove_other_url, "v@:@" },
		{ "hideOthersKeepingPIDs:", (IMP)items_hide_others, "v@:@" },
		{ "revealURL:", (IMP)items_reveal_url, "v@:@" },
		{ "appMenuAction:", (IMP)items_app_menu_action, "v@:@" },
		{ "contextAction:", (IMP)items_context_action, "v@:@" },
		{ "relaunchFinderPID:", (IMP)items_relaunch_finder, "v@:i" },
		{ "forceQuitPID:", (IMP)items_force_quit, "v@:i" },
		{ "showAllWindowsForApp:", (IMP)items_show_all_windows,
		  "v@:@" },
		{ "contextMenuForItem:displayID:", (IMP)items_context_menu,
		  "@@:@I" },
		{ "performAction:item:completion:", (IMP)items_perform_action,
		  "v@:Q@@?" }
	};

	if (!di_cls)
		di_cls = mak4_define_class(
			"NSObject", "MAK4DockItems", sizeof(struct di_state),
			methods, sizeof(methods) / sizeof(*methods), &di_off);
	return di_cls;
}

id
mak4_dock_items_create(void)
{
	return mak4_ar(MID(MID((id)mak4_dock_items_class(), "alloc"), "init"));
}
