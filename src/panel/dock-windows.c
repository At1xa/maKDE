/* SkyLight/AX window queries, minimized classification, focus and Spaces. */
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
#include <pthread.h>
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
#include "../util.h"
#include "dock-items.h"
#include "dock-menu-icons.h"
#include "dock-recent.h"
#include "window-query.h"
#include "dock-items-internal.h"

static void *skylight[SLS_COUNT];
static pthread_once_t skylight_once = PTHREAD_ONCE_INIT;
static AXError (*ax_get_window_fn)(AXUIElementRef, CGWindowID *);
static pthread_once_t ax_get_window_once = PTHREAD_ONCE_INIT;
static int (*cgs_hotkey_enabled)(int);
static int (*cgs_hotkey_value)(int, uint16_t *, uint16_t *, uint32_t *);
static pthread_once_t hotkey_syms_once = PTHREAD_ONCE_INIT;

static void
load_skylight_once(void)
{
	const char *name =
		"SLSCopyWindowProperty\0SLSCopyManagedDisplaySpaces\0"
		"SLSManagedDisplaySetCurrentSpace\0"
		"_SLPSSetFrontProcessWithOptions\0"
		"SLPSPostEventRecordTo\0SLSEventIsAppUnresponsive\0"
		"SLSSessionSetCurrentSessionWorkspaceApplicationBindings\0"
		"SLSProcessAssignToSpace\0SLSProcessAssignToAllSpaces";
	int i;

	for (i = 0; i < SLS_COUNT; i++) {
		skylight[i] = mkd_skylight_sym(name);
		name += strlen(name) + 1;
	}
}

static void
load_skylight(void)
{
	pthread_once(&skylight_once, load_skylight_once);
}

static uint64_t
space_id64(CFTypeRef space)
{
	int64_t v = 0;

	if (!cf_is(space, CFDictionaryGetTypeID))
		return 0;
	if (!dict_number(space, CFSTR("id64"), kCFNumberSInt64Type, &v))
		return 0;
	if (v <= 0)
		return 0;
	return (uint64_t)v;
}

static CFTypeRef
ax_copy_attribute(AXUIElementRef el, CFStringRef attr, CFTypeID type)
{
	CFTypeRef v = 0;

	if (AXUIElementCopyAttributeValue(el, attr, &v) || !v)
		return 0;
	if (type && CFGetTypeID(v) != type) {
		CFRelease(v);
		return 0;
	}
	return v;
}

static int
ax_flag(AXUIElementRef el, CFStringRef attr)
{
	CFTypeRef r = ax_copy_attribute(el, attr, CFBooleanGetTypeID());
	int v = r && CFBooleanGetValue(r);

	if (r)
		CFRelease(r);
	return v;
}

static void
load_ax_get_window(void)
{
	ax_get_window_fn = dlsym(RTLD_DEFAULT, "_AXUIElementGetWindow");
}

static uint32_t
ax_window_id(AXUIElementRef window)
{
	CGWindowID wid = 0;

	pthread_once(&ax_get_window_once, load_ax_get_window);
	if (!ax_get_window_fn || !window || ax_get_window_fn(window, &wid))
		return 0;
	return (uint32_t)wid;
}

/* The app's AX windows; the app element goes to app_out or is released. */
static CFArrayRef
ax_copy_windows(pid_t pid, float timeout, AXUIElementRef *app_out)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFArrayRef windows;

	if (!app)
		return 0;
	AXUIElementSetMessagingTimeout(app, timeout);
	windows = (CFArrayRef)ax_copy_attribute(app, kAXWindowsAttribute,
	                                        CFArrayGetTypeID());
	if (app_out)
		*app_out = app;
	else
		CFRelease(app);
	return windows;
}

/* Validate layer-0 visible window geometry/id after owner match. */
static int
cg_is_app_window_fields(CFDictionaryRef info, double min_size,
                        uint32_t *wid_out, int *onscreen_out)
{
	CFTypeRef bounds, onscreen;
	CGRect b;
	double alpha = 1;
	int layer = -1, wid = 0;

	if (!dict_number(info, kCGWindowLayer, kCFNumberIntType, &layer) ||
	    layer)
		return 0;
	if (dict_number(info, kCGWindowAlpha, kCFNumberDoubleType, &alpha) &&
	    alpha <= 0)
		return 0;
	bounds = CFDictionaryGetValue(info, kCGWindowBounds);
	if (!cf_is(bounds, CFDictionaryGetTypeID) ||
	    !CGRectMakeWithDictionaryRepresentation(bounds, &b))
		return 0;
	if (b.size.width < min_size || b.size.height < min_size ||
	    b.size.width <= 0 || b.size.height <= 0)
		return 0;
	if (!dict_number(info, kCGWindowNumber, kCFNumberIntType, &wid) ||
	    wid <= 0)
		return 0;
	if (wid_out)
		*wid_out = (uint32_t)wid;
	if (onscreen_out) {
		onscreen = CFDictionaryGetValue(info, kCGWindowIsOnscreen);
		*onscreen_out = cf_is(onscreen, CFBooleanGetTypeID) &&
		                CFBooleanGetValue(onscreen);
	}
	return 1;
}

/* A visible layer-0 window of pid at least min_size points on each side. */
static int
cg_is_app_window(CFDictionaryRef info, pid_t pid, double min_size,
                 uint32_t *wid_out, int *onscreen_out)
{
	int owner = 0;

	if (!cf_is(info, CFDictionaryGetTypeID) ||
	    !dict_number(info, kCGWindowOwnerPID, kCFNumberIntType, &owner) ||
	    owner != (int)pid)
		return 0;
	return cg_is_app_window_fields(info, min_size, wid_out, onscreen_out);
}

/* The first Space a window is on, or 0; ctx is unused. */
static uint64_t
window_space(uint32_t wid, void *ctx)
{
	CFArrayRef spaces;
	int64_t v = 0;
	uint64_t sid = 0;

	(void)ctx;
	spaces = wid ? mkd_window_spaces(wid) : 0;
	if (!spaces)
		return 0;
	if (CFArrayGetCount(spaces) > 0 &&
	    cf_number(CFArrayGetValueAtIndex(spaces, 0), kCFNumberSInt64Type,
	              &v) &&
	    v > 0)
		sid = (uint64_t)v;
	CFRelease(spaces);
	return sid;
}

/* ctx points to the SkyLight connection. */
static CFStringRef
copy_window_title(uint32_t wid, void *ctx)
{
	int cid = ctx ? *(int *)ctx : 0;
	int (*copy_property)(int, uint32_t, CFStringRef, CFTypeRef *);
	CFTypeRef title = 0;

	load_skylight();
	copy_property = skylight[SLS_COPY_WINDOW_PROPERTY];
	if (!copy_property || !cid || !wid)
		return 0;
	if (copy_property(cid, wid, CFSTR("kCGSWindowTitle"), &title) ||
	    !title)
		return 0;
	if (!cf_is(title, CFStringGetTypeID)) {
		CFRelease(title);
		return 0;
	}
	return title;
}

static int
contains_wid(const uint32_t *list, size_t n, uint32_t wid)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (list[i] == wid)
			return 1;
	}
	return 0;
}

static size_t
app_windows_from_cg_skip(pid_t pid, CFArrayRef cg_windows,
                         CFStringRef (*copy_title)(uint32_t, void *),
                         uint64_t (*space_of)(uint32_t, void *), void *ctx,
                         struct mkd_app_window *out, size_t cap,
                         const uint32_t *skip, size_t nskip)
{
	CFIndex i;
	size_t n = 0;

	if (pid <= 0 || !cg_windows)
		return 0;
	for (i = 0; i < CFArrayGetCount(cg_windows); i++) {
		CFDictionaryRef info =
			(void *)CFArrayGetValueAtIndex(cg_windows, i);
		struct mkd_app_window e = { 0 };
		CFStringRef alt;
		int onscreen = 0;

		if (!cg_is_app_window(info, pid, 1, &e.wid, &onscreen))
			continue;
		if (contains_wid(skip, nskip, e.wid))
			continue;
		cf_utf8(CFDictionaryGetValue(info, kCGWindowName), e.title,
		        sizeof(e.title));
		if (!e.title[0] && copy_title) {
			alt = copy_title(e.wid, ctx);
			if (alt) {
				cf_utf8(alt, e.title, sizeof(e.title));
				CFRelease(alt);
			}
		}
		if (!e.title[0])
			continue;
		e.space_id = space_of ? space_of(e.wid, ctx) : 0;
		e.minimized = !onscreen && !e.space_id;
		e.active = onscreen;
		if (n < cap)
			out[n] = e;
		n++;
	}
	return n;
}

size_t
mkd_app_windows_from_cg(pid_t pid, CFArrayRef cgw,
                        CFStringRef (*ct)(uint32_t, void *),
                        uint64_t (*sf)(uint32_t, void *), void *ctx,
                        struct mkd_app_window *out, size_t cap)
{
	return app_windows_from_cg_skip(pid, cgw, ct, sf, ctx, out, cap, 0, 0);
}

int
mkd_app_all_minimized_from_cg(
	pid_t pid, int active, int hidden, CFArrayRef cg_windows,
	int (*any_in_space)(const uint32_t *, size_t, void *), void *ctx)
{
	uint32_t stack_wids[64], *wids = stack_wids;
	size_t nw = 0, cap = 64;
	CFIndex i, n;
	int res = 0;

	if (pid <= 0 || active || hidden || !cg_windows)
		return 0;
	n = CFArrayGetCount(cg_windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef info =
			(void *)CFArrayGetValueAtIndex(cg_windows, i);
		uint32_t wid = 0;
		int onscreen = 0;

		if (!cg_is_app_window(info, pid, 1, &wid, &onscreen))
			continue;
		if (onscreen) {
			nw = 0;
			break;
		}
		if (nw == cap) {
			size_t ncap = cap * 2;
			uint32_t *g = wids == stack_wids ?
			                      malloc(ncap * sizeof(*g)) :
			                      realloc(wids, ncap * sizeof(*g));
			if (!g) {
				nw = 0;
				break;
			}
			if (wids == stack_wids)
				memcpy(g, stack_wids, nw * sizeof(*g));
			wids = g;
			cap = ncap;
		}
		wids[nw++] = wid;
	}
	if (nw > 0)
		res = any_in_space ? !any_in_space(wids, nw, ctx) : 1;
	if (wids != stack_wids)
		free(wids);
	return res;
}

struct cg_min_state {
	int onscreen;
	uint32_t *wids;
	size_t nw, cap;
};

/* Classify minimized state for nr apps sorted by pid in one pass over
 * cg_windows instead of scanning cg_windows once per app. */
void
cg_classify_minimized(CFArrayRef cg_windows, struct running_app_desc *rows,
                      size_t nr)
{
	struct cg_min_state stack_st[64], *st = stack_st;
	CFIndex i, n;
	size_t k;

	if (!nr || !rows || !cg_windows)
		return;
	if (nr > 64 && !(st = calloc(nr, sizeof(*st))))
		return;
	if (st == stack_st)
		memset(st, 0, nr * sizeof(*st));
	n = CFArrayGetCount(cg_windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef info =
			(void *)CFArrayGetValueAtIndex(cg_windows, i);
		int owner = 0, onscr = 0;
		uint32_t wid = 0;
		size_t lo = 0, hi = nr, mid;

		if (!cf_is(info, CFDictionaryGetTypeID) ||
		    !dict_number(info, kCGWindowOwnerPID, kCFNumberIntType,
		                 &owner) ||
		    owner <= 0)
			continue;
		while (lo < hi) {
			mid = lo + (hi - lo) / 2;
			if (rows[mid].pid < (pid_t)owner)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (lo >= nr || rows[lo].pid != (pid_t)owner ||
		    rows[lo].active || rows[lo].hidden || st[lo].onscreen)
			continue;
		if (!cg_is_app_window_fields(info, 1, &wid, &onscr))
			continue;
		if (onscr) {
			st[lo].onscreen = 1;
			st[lo].nw = 0;
			continue;
		}
		if (st[lo].nw == st[lo].cap) {
			size_t ncap = st[lo].cap ? st[lo].cap * 2 : 8;
			uint32_t *g = realloc(st[lo].wids, ncap * sizeof(*g));
			if (!g) {
				st[lo].nw = 0;
				st[lo].onscreen = 1;
				continue;
			}
			st[lo].wids = g;
			st[lo].cap = ncap;
		}
		st[lo].wids[st[lo].nw++] = wid;
	}
	for (k = 0; k < nr; k++) {
		rows[k].on_current_desktop =
			(unsigned char)(rows[k].active || st[k].onscreen);
		if (!rows[k].active && !rows[k].hidden && !st[k].onscreen &&
		    st[k].nw > 0)
			rows[k].minimized =
				(unsigned char)!mkd_windows_have_space(
					st[k].wids, st[k].nw);
		free(st[k].wids);
	}
	if (st != stack_st)
		free(st);
}

static CFArrayRef
ax_window_attributes(void)
{
	static CFArrayRef attrs;
	const void *names[5] = { kAXSubroleAttribute, kAXTitleAttribute,
	                         kAXMinimizedAttribute, kAXMainAttribute,
	                         kAXFocusedAttribute };

	if (!attrs)
		attrs = CFArrayCreate(0, names, 5, &kCFTypeArrayCallBacks);
	return attrs;
}

static int
is_skipped_subrole(CFTypeRef subrole)
{
	return cf_is(subrole, CFStringGetTypeID) &&
	       (CFEqual(subrole, CFSTR("AXDesktop")) ||
	        CFEqual(subrole, kAXSystemDialogSubrole) ||
	        CFEqual(subrole, kAXFloatingWindowSubrole));
}

CFArrayRef
copy_cg_windows(void)
{
	return CGWindowListCopyWindowInfo(
		kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
		kCGNullWindowID);
}

/* The Spaces of display i of a managed-display-spaces list, or 0. */
static CFArrayRef
display_spaces(CFArrayRef displays, CFIndex i, CFDictionaryRef *display_out)
{
	CFDictionaryRef display = (void *)CFArrayGetValueAtIndex(displays, i);
	CFTypeRef spaces = 0;

	if (cf_is(display, CFDictionaryGetTypeID))
		spaces = CFDictionaryGetValue(display, CFSTR("Spaces"));
	if (display_out)
		*display_out = display;
	if (!cf_is(spaces, CFArrayGetTypeID))
		return 0;
	return spaces;
}

/* Fill e from AX window w; 0 when the window is not listed. */
static int
ax_window_entry(AXUIElementRef w, int *cid, struct mkd_app_window *e)
{
	CFArrayRef vals = 0;
	CFTypeRef subrole = 0, title = 0;
	int skip = 0, batched = 0;

	if (!AXUIElementCopyMultipleAttributeValues(w, ax_window_attributes(),
	                                            0, &vals) &&
	    vals && CFArrayGetCount(vals) == 5) {
		batched = 1;
		skip = is_skipped_subrole(CFArrayGetValueAtIndex(vals, 0));
		if (!skip) {
			cf_utf8(CFArrayGetValueAtIndex(vals, 1), e->title,
			        sizeof(e->title));
			e->minimized =
				cf_true(CFArrayGetValueAtIndex(vals, 2));
			e->active =
				!e->minimized &&
				(cf_true(CFArrayGetValueAtIndex(vals, 3)) ||
				 cf_true(CFArrayGetValueAtIndex(vals, 4)));
		}
		CFRelease(vals);
	} else {
		if (vals)
			CFRelease(vals);
		subrole = ax_copy_attribute(w, kAXSubroleAttribute,
		                            CFStringGetTypeID());
		if (subrole) {
			skip = is_skipped_subrole(subrole);
			CFRelease(subrole);
		}
		if (!skip) {
			title = ax_copy_attribute(w, kAXTitleAttribute,
			                          CFStringGetTypeID());
			if (title) {
				cf_utf8(title, e->title, sizeof(e->title));
				CFRelease(title);
			}
		}
	}
	if (skip)
		return 0;
	e->wid = ax_window_id(w);
	if (!e->title[0] && e->wid) {
		title = copy_window_title(e->wid, cid);
		if (title) {
			cf_utf8(title, e->title, sizeof(e->title));
			CFRelease(title);
		}
	}
	if (!e->title[0] && !e->wid)
		return 0;
	if (!batched) {
		e->minimized = ax_flag(w, kAXMinimizedAttribute);
		e->active = !e->minimized && (ax_flag(w, kAXMainAttribute) ||
		                              ax_flag(w, kAXFocusedAttribute));
	}
	return 1;
}

/* AX windows first, then CG windows AX did not report; one stays active. */
size_t
app_window_list(pid_t pid, CFArrayRef cg_snap, struct mkd_app_window *out,
                size_t cap)
{
	int cid = mkd_skylight_conn(), any_active = 0;
	CFArrayRef windows, cg;
	struct mkd_app_window buf[MAX_WINDOWS], cg_buf[MAX_WINDOWS];
	uint32_t seen[MAX_WINDOWS];
	size_t n = 0, cg_n, nseen = 0, i;
	CFIndex j;

	if (pid <= 0)
		return 0;
	if ((windows = ax_copy_windows(pid, 0.25f, 0))) {
		for (j = 0; j < CFArrayGetCount(windows) && n < MAX_WINDOWS;
		     j++) {
			AXUIElementRef w =
				(void *)CFArrayGetValueAtIndex(windows, j);
			struct mkd_app_window e = { 0 };

			if (!ax_window_entry(w, &cid, &e))
				continue;
			any_active |= e.active;
			e.space_id = e.wid ? window_space(e.wid, 0) : 0;
			buf[n++] = e;
		}
		CFRelease(windows);
	}
	cg = cg_snap ? cg_snap : copy_cg_windows();
	if (cg) {
		for (i = 0; i < n; i++) {
			if (buf[i].wid)
				seen[nseen++] = buf[i].wid;
		}
		cg_n = app_windows_from_cg_skip(pid, cg, copy_window_title,
		                                window_space, &cid, cg_buf,
		                                MAX_WINDOWS, seen, nseen);
		if (cg_n > MAX_WINDOWS)
			cg_n = MAX_WINDOWS;
		for (i = 0; i < cg_n && n < MAX_WINDOWS; i++) {
			if (!any_active && cg_buf[i].active) {
				any_active = 1;
				cg_buf[i].active = 1;
			} else {
				cg_buf[i].active = 0;
			}
			buf[n++] = cg_buf[i];
		}
		if (!cg_snap)
			CFRelease(cg);
	}
	if (out && cap)
		memcpy(out, buf, (n < cap ? n : cap) * sizeof(*out));
	return n;
}

CFArrayRef
copy_display_spaces(void)
{
	int cid = mkd_skylight_conn();
	CFArrayRef (*copy_spaces)(int);

	load_skylight();
	copy_spaces = skylight[SLS_COPY_MANAGED_DISPLAY_SPACES];
	if (!copy_spaces || !cid)
		return 0;
	return copy_spaces(cid);
}

/* Make space the current Space of the display that has it. */
void
switch_to_space(int cid, uint64_t space)
{
	int (*set_current)(int, CFStringRef, uint64_t);
	CFArrayRef displays, spaces;
	CFDictionaryRef display;
	CFTypeRef display_id;
	CFIndex i, j;
	int found;

	load_skylight();
	set_current = skylight[SLS_SET_CURRENT_SPACE];
	if (!cid || !space || !set_current)
		return;
	if (!(displays = copy_display_spaces()))
		return;
	for (i = 0; i < CFArrayGetCount(displays); i++) {
		if (!(spaces = display_spaces(displays, i, &display)))
			continue;
		found = 0;
		for (j = 0; j < CFArrayGetCount(spaces) && !found; j++)
			found = space_id64(CFArrayGetValueAtIndex(spaces,
			                                          j)) == space;
		if (!found)
			continue;
		display_id = CFDictionaryGetValue(display,
		                                  CFSTR("Display Identifier"));
		if (space_id64(CFDictionaryGetValue(
			    display, CFSTR("Current Space"))) != space &&
		    cf_is(display_id, CFStringGetTypeID))
			set_current(cid, display_id, space);
		break;
	}
	CFRelease(displays);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
/* Bring wid's process forward and post the window-activation event
 * records that make wid key. */
void
activate_window(pid_t pid, uint32_t wid)
{
	int (*set_front)(const ProcessSerialNumber *, uint32_t, uint32_t);
	int (*post_record)(const ProcessSerialNumber *, const uint8_t *);
	ProcessSerialNumber psn = { 0, 0 };
	uint8_t record[0xf8] = { 0 };

	load_skylight();
	set_front = skylight[SLPS_SET_FRONT_PROCESS];
	post_record = skylight[SLPS_POST_EVENT_RECORD];
	if (GetProcessForPID(pid, &psn))
		return;
	if (set_front)
		set_front(&psn, wid, 0x200u);
	if (!post_record || !wid)
		return;
	record[4] = 0xf8;
	record[0x3a] = 0x10;
	memcpy(record + 0x3c, &wid, 4);
	memset(record + 0x20, 0xff, 0x10);
	record[8] = 1;
	post_record(&psn, record);
	record[8] = 2;
	post_record(&psn, record);
}

int
is_app_unresponsive(pid_t pid)
{
	int (*is_unresponsive)(int, const ProcessSerialNumber *);
	ProcessSerialNumber psn = { 0, 0 };
	int cid;

	load_skylight();
	is_unresponsive = skylight[SLS_EVENT_IS_APP_UNRESPONSIVE];
	cid = mkd_skylight_conn();
	if (pid <= 0 || !cid || !is_unresponsive)
		return 0;
	if (GetProcessForPID(pid, &psn))
		return 0;
	return is_unresponsive(cid, &psn) != 0;
}

#pragma clang diagnostic pop

/* Switch to wid's Space, unminimize and raise it (or the first window when
 * wid is 0), then activate it. */
static void
focus_window(pid_t pid, uint32_t wid)
{
	CFArrayRef windows;
	CFIndex i;
	uint64_t space;
	int cid = mkd_skylight_conn();

	if (pid <= 0)
		return;
	if (wid) {
		space = window_space(wid, 0);
		if (space && cid)
			switch_to_space(cid, space);
	}
	if ((windows = ax_copy_windows(pid, 0.35f, 0))) {
		for (i = 0; i < CFArrayGetCount(windows); i++) {
			AXUIElementRef w =
				(void *)CFArrayGetValueAtIndex(windows, i);

			if ((wid && ax_window_id(w) != wid) || (!wid && i))
				continue;
			if (ax_flag(w, kAXMinimizedAttribute))
				AXUIElementSetAttributeValue(
					w, kAXMinimizedAttribute,
					kCFBooleanFalse);
			AXUIElementSetAttributeValue(w, kAXMainAttribute,
			                             kCFBooleanTrue);
			AXUIElementPerformAction(w, kAXRaiseAction);
			break;
		}
		CFRelease(windows);
	}
	activate_window(pid, wid);
}

void
focus_window_async(pid_t pid, uint32_t wid)
{
	if (pid <= 0)
		return;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 focus_window(pid, wid);
		       });
}

static void
load_hotkey_syms(void)
{
	cgs_hotkey_enabled = dlsym(RTLD_DEFAULT, "CGSIsSymbolicHotKeyEnabled");
	cgs_hotkey_value = dlsym(RTLD_DEFAULT, "CGSGetSymbolicHotKeyValue");
}

/* Press the App Exposé shortcut (symbolic hot key 33) when one is set,
 * else focus the app's first window. */
void
expose_or_focus(pid_t pid)
{
	uint16_t ch = 0, key = 0;
	uint32_t mods = 0;
	CGEventSourceRef src;
	CGEventRef down = 0, up = 0;

	pthread_once(&hotkey_syms_once, load_hotkey_syms);
	if (cgs_hotkey_enabled && cgs_hotkey_value && cgs_hotkey_enabled(33) &&
	    !cgs_hotkey_value(33, &ch, &key, &mods) && key != 0xFFFF) {
		src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
		down = CGEventCreateKeyboardEvent(src, (CGKeyCode)key, 1);
		up = CGEventCreateKeyboardEvent(src, (CGKeyCode)key, 0);
		if (down && up) {
			CGEventSetFlags(down, mods);
			CGEventSetFlags(up, mods);
			CGEventPost(kCGHIDEventTap, down);
			CGEventPost(kCGHIDEventTap, up);
		}
		if (down)
			CFRelease(down);
		if (up)
			CFRelease(up);
		if (src)
			CFRelease(src);
	}
	if (!down || !up)
		focus_window_async(pid, 0);
}

int
app_window_state_in(CFArrayRef windows, pid_t pid)
{
	CFArrayRef spaces;
	CFIndex i;
	uint32_t wid;
	int onscreen, elsewhere = 0;

	if (pid <= 0 || !windows)
		return WINDOWS_NONE;
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		if (!cg_is_app_window(
			    (void *)CFArrayGetValueAtIndex(windows, i), pid, 0,
			    &wid, &onscreen))
			continue;
		if (onscreen)
			return WINDOWS_ON_SCREEN;
		if (!elsewhere && (spaces = mkd_window_spaces(wid))) {
			elsewhere = CFArrayGetCount(spaces) > 0;
			CFRelease(spaces);
		}
	}
	return elsewhere ? WINDOWS_ON_OTHER_SPACE : WINDOWS_NONE;
}

static int
app_window_state(pid_t pid)
{
	CFArrayRef windows;
	int state;

	if (pid <= 0 || !(windows = copy_cg_windows()))
		return WINDOWS_NONE;
	state = app_window_state_in(windows, pid);
	CFRelease(windows);
	return state;
}

/* Press the enabled, unmodified ⌘N item depth levels below el; at the
 * menu bar (depth 3) the Apple menu is skipped. */
static int
press_new_window_item(AXUIElementRef el, int depth)
{
	CFArrayRef children;
	CFTypeRef key, mods_ref;
	CFIndex i;
	int ok = 0, mods = -1;

	if (!depth) {
		if (!(key = ax_copy_attribute(el, kAXMenuItemCmdCharAttribute,
		                              CFStringGetTypeID())))
			return 0;
		if (!CFStringCompare(key, CFSTR("N"), 0) &&
		    (mods_ref = ax_copy_attribute(
			     el, kAXMenuItemCmdModifiersAttribute,
			     CFNumberGetTypeID()))) {
			if (cf_number(mods_ref, kCFNumberIntType, &mods) &&
			    !mods && ax_flag(el, kAXEnabledAttribute))
				ok = !AXUIElementPerformAction(el,
				                               kAXPressAction);
			CFRelease(mods_ref);
		}
		CFRelease(key);
		return ok;
	}
	if (!(children = (CFArrayRef)ax_copy_attribute(
		      el, kAXChildrenAttribute, CFArrayGetTypeID())))
		return 0;
	for (i = (depth == 3); i < CFArrayGetCount(children) && !ok; i++)
		ok = press_new_window_item(
			(void *)CFArrayGetValueAtIndex(children, i),
			depth - 1);
	CFRelease(children);
	return ok;
}

/* Give an app without an on-screen window one: unminimize a window, else
 * choose File > New. */
void
present_window(pid_t pid)
{
	AXUIElementRef app = 0;
	CFArrayRef windows;
	CFTypeRef bar;
	CFIndex i;
	int done = 0;

	if (pid <= 0 || app_window_state(pid) == WINDOWS_ON_SCREEN)
		return;
	if ((windows = ax_copy_windows(pid, 0.5f, &app))) {
		for (i = 0; i < CFArrayGetCount(windows) && !done; i++) {
			AXUIElementRef w =
				(void *)CFArrayGetValueAtIndex(windows, i);

			if (ax_flag(w, kAXMinimizedAttribute) &&
			    !AXUIElementSetAttributeValue(
				    w, kAXMinimizedAttribute,
				    kCFBooleanFalse)) {
				AXUIElementPerformAction(w, kAXRaiseAction);
				done = 1;
			}
		}
		CFRelease(windows);
	}
	if (app && !done &&
	    (bar = ax_copy_attribute(app, kAXMenuBarAttribute, 0))) {
		press_new_window_item((void *)bar, 3);
		CFRelease(bar);
	}
	if (app)
		CFRelease(app);
}

/* The UUID of a user Space (type 0), or 0 for other Spaces. */
static CFStringRef
user_space_uuid(CFTypeRef space)
{
	int type = 0;
	CFTypeRef uuid;

	if (!cf_is(space, CFDictionaryGetTypeID))
		return 0;
	if (dict_number(space, CFSTR("type"), kCFNumberIntType, &type) && type)
		return 0;
	uuid = CFDictionaryGetValue(space, CFSTR("uuid"));
	if (!cf_is(uuid, CFStringGetTypeID))
		return 0;
	return uuid;
}

uint64_t
space_id_for_uuid(CFArrayRef displays, CFStringRef uuid)
{
	CFIndex i, j;
	CFArrayRef spaces;
	CFDictionaryRef space;
	CFTypeRef u;

	if (!displays || !uuid || !CFStringGetLength(uuid))
		return 0;
	for (i = 0; i < CFArrayGetCount(displays); i++) {
		if (!(spaces = display_spaces(displays, i, 0)))
			continue;
		for (j = 0; j < CFArrayGetCount(spaces); j++) {
			space = (void *)CFArrayGetValueAtIndex(spaces, j);
			u = 0;
			if (cf_is(space, CFDictionaryGetTypeID))
				u = CFDictionaryGetValue(space, CFSTR("uuid"));
			if (cf_is(u, CFStringGetTypeID) &&
			    same_string(u, uuid))
				return space_id64(space);
		}
	}
	return 0;
}

static void
push_space_choice(struct mkd_space_choice *out, size_t cap, size_t *count,
                  int kind, int checked, int display, int desktop,
                  uint64_t space, CFStringRef uuid)
{
	static const char *const formats[6] = { "All Desktops",
	                                        "This Desktop",
	                                        "Desktop on Display %d",
	                                        "Desktop %d on Display %d",
	                                        "None",
	                                        "Desktop %d" };
	struct mkd_space_choice it = { kind, checked, space, "", "" };
	size_t format;

	if (uuid)
		cf_utf8(uuid, it.space_uuid, sizeof(it.space_uuid));
	if (kind == MKD_SPACE_CHOICE_OTHER_DESKTOP && display <= 0)
		format = 5;
	else if (kind >= MKD_SPACE_CHOICE_ALL &&
	         kind <= MKD_SPACE_CHOICE_NONE)
		format = (size_t)(kind - 1);
	else
		format = 4;
	snprintf(it.title, sizeof(it.title), formats[format],
	         kind == MKD_SPACE_CHOICE_DISPLAY_DESKTOP ? display : desktop,
	         display);
	if (*count < cap && out)
		out[*count] = it;
	(*count)++;
}

size_t
mkd_dock_space_menu_build(CFArrayRef ds, CFStringRef bu,
                           struct mkd_space_choice *out, size_t cap, int *vo)
{
	CFIndex i, j;
	size_t displays = 0, user_spaces = 0, count = 0;
	int any = 0, base = 0, display = 0;

	if (vo)
		*vo = 0;
	if (!ds)
		return 0;
	for (i = 0; i < CFArrayGetCount(ds); i++) {
		CFArrayRef spaces = display_spaces(ds, i, 0);

		if (!spaces)
			continue;
		displays++;
		for (j = 0; j < CFArrayGetCount(spaces); j++)
			user_spaces += user_space_uuid(CFArrayGetValueAtIndex(
					       spaces, j)) != 0;
	}
	if (!displays || (displays == 1 && user_spaces <= 1))
		return 0;
	if (vo)
		*vo = 1;
	any = same_string(bu, CFSTR("AllSpaces"));
	push_space_choice(out, cap, &count, MKD_SPACE_CHOICE_ALL, any, 0, 0,
	                  0, CFSTR("AllSpaces"));
	for (i = 0; i < CFArrayGetCount(ds); i++) {
		CFDictionaryRef d;
		CFArrayRef spaces = display_spaces(ds, i, &d);
		CFTypeRef current;
		CFStringRef current_uuid, uuid;
		int index = base, checked;

		if (!spaces)
			continue;
		display++;
		current = CFDictionaryGetValue(d, CFSTR("Current Space"));
		if ((current_uuid = user_space_uuid(current))) {
			checked = same_string(bu, current_uuid);
			any |= checked;
			push_space_choice(
				out, cap, &count,
				displays == 1 ?
					MKD_SPACE_CHOICE_THIS_DESKTOP :
					MKD_SPACE_CHOICE_DISPLAY_DESKTOP,
				checked, display, 0, space_id64(current),
				current_uuid);
		}
		/* The bound Space, when it is not a display's current one. */
		for (j = 0; j < CFArrayGetCount(spaces); j++) {
			uuid = user_space_uuid(
				CFArrayGetValueAtIndex(spaces, j));
			if (!uuid)
				continue;
			index++;
			if (!bu || !same_string(uuid, bu) ||
			    same_string(uuid, current_uuid))
				continue;
			push_space_choice(
				out, cap, &count,
				MKD_SPACE_CHOICE_OTHER_DESKTOP, 1,
				displays == 1 ? 0 : display, index,
				space_id64(CFArrayGetValueAtIndex(spaces, j)),
				uuid);
			any = 1;
			bu = 0;
		}
		base = index;
	}
	push_space_choice(out, cap, &count, MKD_SPACE_CHOICE_NONE, !any, 0, 0,
	                  0, 0);
	return count;
}

CFDictionaryRef
mkd_dock_ws_bindings_build(CFDictionaryRef ab, CFArrayRef ds)
{
	CFMutableDictionaryRef out =
		CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks,
		                          &kCFTypeDictionaryValueCallBacks);
	CFIndex n, i;
	const void **keys, **values;
	int64_t space;
	CFNumberRef num;

	if (!out || !cf_is(ab, CFDictionaryGetTypeID) || !ds)
		return out;
	if (!(n = CFDictionaryGetCount(ab)))
		return out;
	if (!(keys = malloc((size_t)n * 2 * sizeof(*keys))))
		return out;
	values = keys + n;
	CFDictionaryGetKeysAndValues(ab, keys, values);
	for (i = 0; i < n; i++) {
		if (!cf_is(keys[i], CFStringGetTypeID) ||
		    !cf_is(values[i], CFStringGetTypeID))
			continue;
		if (same_string(values[i], CFSTR("AllSpaces"))) {
			CFDictionarySetValue(out, keys[i], CFSTR("Sticky"));
			continue;
		}
		space = (int64_t)space_id_for_uuid(ds, values[i]);
		if (space <= 0)
			continue;
		if (!(num = CFNumberCreate(0, kCFNumberSInt64Type, &space)))
			continue;
		CFDictionarySetValue(out, keys[i], num);
		CFRelease(num);
	}
	free(keys);
	return out;
}

void *
dock_skylight_sym(int idx)
{
	load_skylight();
	return (idx >= 0 && idx < SLS_COUNT) ? skylight[idx] : NULL;
}
