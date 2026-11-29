#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>

#include "../menubar/skylight-build.h"
#include "app-windows.h"
#include "window-spaces.h"

typedef int (*SlsCidFn)(void);
typedef int (*SlsCopyPropFn)(int, uint32_t, CFStringRef, CFTypeRef *);
typedef CFArrayRef (*SlsDisplaySpacesFn)(int);
typedef int (*SlsSetSpaceFn)(int, CFStringRef, uint64_t);
typedef int (*SlsFrontProcessFn)(const ProcessSerialNumber *, uint32_t,
                                 uint32_t);
typedef int (*SlsPostEventFn)(const ProcessSerialNumber *, const uint8_t *);
typedef int (*SlsUnrespFn)(int, const ProcessSerialNumber *);

static void *
skylight_sym(const char *name)
{
	void *sym = dlsym(RTLD_DEFAULT, name);

	return mak4_skylight_build(sym) ? sym : NULL;
}

static void
copy_cf_utf8(CFTypeRef ref, char *dst, size_t cap)
{
	if (!dst || !cap)
		return;
	dst[0] = '\0';
	if (!ref || CFGetTypeID(ref) != CFStringGetTypeID())
		return;
	CFStringGetCString((CFStringRef)ref, dst, (CFIndex)cap,
	                   kCFStringEncodingUTF8);
}

static int
dict_int(CFDictionaryRef dict, CFStringRef key, int *out)
{
	CFTypeRef val = dict ? CFDictionaryGetValue(dict, key) : NULL;

	return val && CFGetTypeID(val) == CFNumberGetTypeID() &&
	       CFNumberGetValue((CFNumberRef)val, kCFNumberIntType, out);
}

static int
dict_double(CFDictionaryRef dict, CFStringRef key, double *out)
{
	CFTypeRef val = dict ? CFDictionaryGetValue(dict, key) : NULL;

	return val && CFGetTypeID(val) == CFNumberGetTypeID() &&
	       CFNumberGetValue((CFNumberRef)val, kCFNumberDoubleType, out);
}

static int
dict_bool(CFDictionaryRef dict, CFStringRef key)
{
	CFTypeRef val = dict ? CFDictionaryGetValue(dict, key) : NULL;

	return val && CFGetTypeID(val) == CFBooleanGetTypeID() &&
	       CFBooleanGetValue((CFBooleanRef)val);
}

static uint64_t
first_window_space(uint32_t wid, void *ctx)
{
	CFArrayRef spaces;
	uint64_t sid = 0;

	(void)ctx;
	if (!wid)
		return 0;
	spaces = mak4_window_spaces(wid);
	if (spaces && CFArrayGetCount(spaces) > 0) {
		CFTypeRef first = CFArrayGetValueAtIndex(spaces, 0);

		if (first && CFGetTypeID(first) == CFNumberGetTypeID()) {
			int64_t tmp = 0;

			if (CFNumberGetValue((CFNumberRef)first,
			                     kCFNumberSInt64Type, &tmp) &&
			    tmp > 0)
				sid = (uint64_t)tmp;
		}
	}
	if (spaces)
		CFRelease(spaces);
	return sid;
}

static CFStringRef
sls_copy_title(uint32_t wid, void *ctx)
{
	static SlsCopyPropFn copy_prop;
	static int looked;
	int cid = ctx ? *(int *)ctx : 0;
	CFTypeRef ref = NULL;

	if (!looked) {
		copy_prop =
			(SlsCopyPropFn)skylight_sym("SLSCopyWindowProperty");
		looked = 1;
	}
	if (!copy_prop || !cid || !wid)
		return NULL;
	if (copy_prop(cid, wid, CFSTR("kCGSWindowTitle"), &ref) != 0 || !ref)
		return NULL;
	if (CFGetTypeID(ref) != CFStringGetTypeID()) {
		CFRelease(ref);
		return NULL;
	}
	return (CFStringRef)ref;
}

size_t
mak4_app_windows_from_cg(pid_t pid, CFArrayRef cg_windows,
                         CFStringRef (*copy_title)(uint32_t wid, void *ctx),
                         uint64_t (*space_fn)(uint32_t wid, void *ctx),
                         void *ctx, struct mak4_app_window *out, size_t cap)
{
	CFIndex i, total;
	size_t count = 0;

	if (pid <= 0 || !cg_windows)
		return 0;
	total = CFArrayGetCount(cg_windows);
	for (i = 0; i < total; i++) {
		CFDictionaryRef info =
			(CFDictionaryRef)CFArrayGetValueAtIndex(cg_windows, i);
		CFTypeRef bref;
		CGRect bounds;
		double alpha = 1.0;
		int owner = 0, layer = -1, wid = 0, on_scr;
		struct mak4_app_window entry;

		if (!info || CFGetTypeID(info) != CFDictionaryGetTypeID())
			continue;
		if (!dict_int(info, kCGWindowOwnerPID, &owner) ||
		    owner != (int)pid ||
		    !dict_int(info, kCGWindowLayer, &layer) || layer != 0)
			continue;
		if (dict_double(info, kCGWindowAlpha, &alpha) && alpha <= 0.0)
			continue;
		bref = CFDictionaryGetValue(info, kCGWindowBounds);
		if (!bref || CFGetTypeID(bref) != CFDictionaryGetTypeID() ||
		    !CGRectMakeWithDictionaryRepresentation(
			    (CFDictionaryRef)bref, &bounds) ||
		    bounds.size.width < 1.0 || bounds.size.height < 1.0)
			continue;
		if (!dict_int(info, kCGWindowNumber, &wid) || wid <= 0)
			continue;
		memset(&entry, 0, sizeof(entry));
		entry.wid = (uint32_t)wid;
		copy_cf_utf8(CFDictionaryGetValue(info, kCGWindowName),
		             entry.title, sizeof(entry.title));
		if (!entry.title[0] && copy_title) {
			CFStringRef alt = copy_title(entry.wid, ctx);

			if (alt) {
				copy_cf_utf8(alt, entry.title,
				             sizeof(entry.title));
				CFRelease(alt);
			}
		}
		if (!entry.title[0])
			continue;
		entry.space_id = space_fn ? space_fn(entry.wid, ctx) : 0;
		on_scr = dict_bool(info, kCGWindowIsOnscreen);
		entry.minimized = (!on_scr && !entry.space_id) ? 1 : 0;
		entry.active = on_scr ? 1 : 0;
		if (count < cap)
			out[count] = entry;
		count++;
	}
	return count;
}

static int
ax_copy(AXUIElementRef el, CFStringRef attr, CFTypeID type, CFTypeRef *out)
{
	CFTypeRef v = NULL;

	if (AXUIElementCopyAttributeValue(el, attr, &v) != kAXErrorSuccess ||
	    !v)
		return 0;
	if (type && CFGetTypeID(v) != type) {
		CFRelease(v);
		return 0;
	}
	*out = v;
	return 1;
}

static int
ax_bool_attr(AXUIElementRef el, CFStringRef attr)
{
	CFTypeRef ref = NULL;
	int val = 0;

	if (ax_copy(el, attr, CFBooleanGetTypeID(), &ref)) {
		val = CFBooleanGetValue((CFBooleanRef)ref) ? 1 : 0;
		CFRelease(ref);
	}
	return val;
}

static uint32_t
ax_window_id(AXUIElementRef win)
{
	typedef AXError (*GetWinFn)(AXUIElementRef, CGWindowID *);
	static GetWinFn get_win;
	static int looked;
	CGWindowID wid = 0;

	if (!looked) {
		get_win =
			(GetWinFn)dlsym(RTLD_DEFAULT, "_AXUIElementGetWindow");
		looked = 1;
	}
	if (!get_win || !win)
		return 0;
	return get_win(win, &wid) == kAXErrorSuccess ? (uint32_t)wid : 0;
}

static int
skip_ax_subrole(AXUIElementRef win)
{
	CFTypeRef sub = NULL;
	int skip = 0;

	if (!ax_copy(win, kAXSubroleAttribute, CFStringGetTypeID(), &sub))
		return 0;
	if (CFEqual(sub, CFSTR("AXDesktop")) ||
	    CFEqual(sub, kAXSystemDialogSubrole) ||
	    CFEqual(sub, kAXFloatingWindowSubrole))
		skip = 1;
	CFRelease(sub);
	return skip;
}

static int
seen_wid(const struct mak4_app_window *list, size_t n, uint32_t wid)
{
	size_t i;

	if (!wid)
		return 0;
	for (i = 0; i < n; i++)
		if (list[i].wid == wid)
			return 1;
	return 0;
}

size_t
mak4_app_window_list(pid_t pid, int app_is_frontmost,
                     struct mak4_app_window *out, size_t cap)
{
	static SlsCidFn cid_fn;
	static int cid_looked;
	int cid = 0;
	AXUIElementRef ax;
	CFTypeRef wins = NULL;
	CFArrayRef cg;
	struct mak4_app_window buf[64];
	size_t n = 0, cg_n, i;
	int has_active = 0;

	(void)app_is_frontmost;
	if (pid <= 0)
		return 0;
	if (!cid_looked) {
		cid_fn = (SlsCidFn)skylight_sym("SLSMainConnectionID");
		cid_looked = 1;
	}
	cid = cid_fn ? cid_fn() : 0;
	if ((ax = AXUIElementCreateApplication(pid)) != NULL) {
		AXUIElementSetMessagingTimeout(ax, 0.25f);
		if (ax_copy(ax, kAXWindowsAttribute, CFArrayGetTypeID(),
		            &wins)) {
			CFIndex axn = CFArrayGetCount((CFArrayRef)wins);
			CFIndex j;

			for (j = 0; j < axn && n < 64; j++) {
				AXUIElementRef w =
					(AXUIElementRef)CFArrayGetValueAtIndex(
						(CFArrayRef)wins, j);
				CFTypeRef tref = NULL;
				struct mak4_app_window entry;
				int is_min, is_main;

				if (skip_ax_subrole(w))
					continue;
				memset(&entry, 0, sizeof(entry));
				entry.wid = ax_window_id(w);
				if (ax_copy(w, kAXTitleAttribute,
				            CFStringGetTypeID(), &tref)) {
					copy_cf_utf8(tref, entry.title,
					             sizeof(entry.title));
					CFRelease(tref);
				}
				if (!entry.title[0] && entry.wid) {
					CFStringRef alt = sls_copy_title(
						entry.wid, &cid);

					if (alt) {
						copy_cf_utf8(
							alt, entry.title,
							sizeof(entry.title));
						CFRelease(alt);
					}
				}
				if (!entry.title[0] && !entry.wid)
					continue;
				is_min =
					ax_bool_attr(w, kAXMinimizedAttribute);
				is_main = ax_bool_attr(w, kAXMainAttribute) ||
				          ax_bool_attr(w, kAXFocusedAttribute);
				entry.minimized = is_min;
				entry.active = (is_main && !is_min) ? 1 : 0;
				if (entry.active)
					has_active = 1;
				entry.space_id =
					entry.wid ? first_window_space(
							    entry.wid, NULL) :
						    0;
				buf[n++] = entry;
			}
			CFRelease(wins);
		}
		CFRelease(ax);
	}
	cg = CGWindowListCopyWindowInfo(
		kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
		kCGNullWindowID);
	if (cg) {
		struct mak4_app_window cg_buf[64];

		cg_n = mak4_app_windows_from_cg(pid, cg, sls_copy_title,
		                                first_window_space, &cid,
		                                cg_buf, 64);
		if (cg_n > 64)
			cg_n = 64;
		for (i = 0; i < cg_n && n < 64; i++) {
			if (seen_wid(buf, n, cg_buf[i].wid))
				continue;
			if (has_active || !cg_buf[i].active)
				cg_buf[i].active = 0;
			else
				has_active = 1;
			buf[n++] = cg_buf[i];
		}
		CFRelease(cg);
	}
	if (out && cap) {
		size_t copy_n = n < cap ? n : cap;

		memcpy(out, buf, copy_n * sizeof(*out));
	}
	return n;
}

static uint64_t
dict_id64(CFTypeRef ref)
{
	CFTypeRef idref;
	int64_t val = 0;

	if (!ref || CFGetTypeID(ref) != CFDictionaryGetTypeID())
		return 0;
	idref = CFDictionaryGetValue((CFDictionaryRef)ref, CFSTR("id64"));
	if (!idref || CFGetTypeID(idref) != CFNumberGetTypeID())
		return 0;
	return CFNumberGetValue((CFNumberRef)idref, kCFNumberSInt64Type,
	                        &val) &&
	                       val > 0 ?
	               (uint64_t)val :
	               0;
}

static int
display_has_space(CFDictionaryRef display, uint64_t target_space)
{
	CFTypeRef spaces = CFDictionaryGetValue(display, CFSTR("Spaces"));
	CFIndex j, sc;

	if (!spaces || CFGetTypeID(spaces) != CFArrayGetTypeID())
		return 0;
	sc = CFArrayGetCount((CFArrayRef)spaces);
	for (j = 0; j < sc; j++) {
		if (dict_id64(CFArrayGetValueAtIndex((CFArrayRef)spaces, j)) ==
		    target_space)
			return 1;
	}
	return 0;
}

static void
switch_display_to_space(int cid, uint64_t target_space)
{
	static SlsDisplaySpacesFn copy_spaces;
	static SlsSetSpaceFn set_space;
	static int looked;
	CFArrayRef displays;
	CFIndex i, dc;

	if (!cid || !target_space)
		return;
	if (!looked) {
		copy_spaces = (SlsDisplaySpacesFn)skylight_sym(
			"SLSCopyManagedDisplaySpaces");
		set_space = (SlsSetSpaceFn)skylight_sym(
			"SLSManagedDisplaySetCurrentSpace");
		looked = 1;
	}
	if (!copy_spaces || !set_space)
		return;
	displays = copy_spaces(cid);
	if (!displays)
		return;
	dc = CFArrayGetCount(displays);
	for (i = 0; i < dc; i++) {
		CFDictionaryRef d =
			(CFDictionaryRef)CFArrayGetValueAtIndex(displays, i);
		CFTypeRef cur, did;

		if (!d || CFGetTypeID(d) != CFDictionaryGetTypeID() ||
		    !display_has_space(d, target_space))
			continue;
		cur = CFDictionaryGetValue(d, CFSTR("Current Space"));
		did = CFDictionaryGetValue(d, CFSTR("Display Identifier"));
		if (dict_id64(cur) != target_space && did &&
		    CFGetTypeID(did) == CFStringGetTypeID())
			set_space(cid, (CFStringRef)did, target_space);
		break;
	}
	CFRelease(displays);
}

static int
ax_unminimize_and_raise(pid_t pid, uint32_t wid)
{
	AXUIElementRef ax;
	CFTypeRef wins = NULL;
	CFIndex i, n;
	int raised = 0;

	if (pid <= 0 || !(ax = AXUIElementCreateApplication(pid)))
		return 0;
	AXUIElementSetMessagingTimeout(ax, 0.35f);
	if (ax_copy(ax, kAXWindowsAttribute, CFArrayGetTypeID(), &wins)) {
		n = CFArrayGetCount((CFArrayRef)wins);
		for (i = 0; i < n; i++) {
			AXUIElementRef w =
				(AXUIElementRef)CFArrayGetValueAtIndex(
					(CFArrayRef)wins, i);
			uint32_t w_id = ax_window_id(w);

			if ((wid && w_id != wid) || (!wid && i > 0))
				continue;
			if (ax_bool_attr(w, kAXMinimizedAttribute))
				AXUIElementSetAttributeValue(
					w, kAXMinimizedAttribute,
					kCFBooleanFalse);
			AXUIElementSetAttributeValue(w, kAXMainAttribute,
			                             kCFBooleanTrue);
			AXUIElementPerformAction(w, kAXRaiseAction);
			raised = 1;
			break;
		}
		CFRelease(wins);
	}
	CFRelease(ax);
	return raised;
}

static void
activate_process_window(pid_t pid, uint32_t wid)
{
	static SlsFrontProcessFn set_front;
	static SlsPostEventFn post_event;
	static int looked;
	ProcessSerialNumber psn = { 0, 0 };

	if (!looked) {
		set_front = (SlsFrontProcessFn)skylight_sym(
			"_SLPSSetFrontProcessWithOptions");
		post_event =
			(SlsPostEventFn)skylight_sym("SLPSPostEventRecordTo");
		looked = 1;
	}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (GetProcessForPID(pid, &psn) != noErr)
		return;
#pragma clang diagnostic pop
	if (set_front)
		set_front(&psn, wid, 0x200u);
	if (post_event && wid) {
		uint8_t bytes[0xf8];

		memset(bytes, 0, sizeof(bytes));
		bytes[0x04] = 0xf8;
		bytes[0x3a] = 0x10;
		memcpy(bytes + 0x3c, &wid, sizeof(wid));
		memset(bytes + 0x20, 0xff, 0x10);
		bytes[0x08] = 0x01;
		post_event(&psn, bytes);
		bytes[0x08] = 0x02;
		post_event(&psn, bytes);
	}
}

int
mak4_app_focus_window(pid_t pid, uint32_t wid)
{
	static SlsCidFn cid_fn;
	static int cid_looked;
	uint64_t space_id = 0;
	int cid = 0, raised;

	if (pid <= 0)
		return 0;
	if (!cid_looked) {
		cid_fn = (SlsCidFn)skylight_sym("SLSMainConnectionID");
		cid_looked = 1;
	}
	cid = cid_fn ? cid_fn() : 0;
	if (wid)
		space_id = first_window_space(wid, NULL);
	if (space_id && cid)
		switch_display_to_space(cid, space_id);
	raised = ax_unminimize_and_raise(pid, wid);
	activate_process_window(pid, wid);
	return raised || wid != 0;
}

int
mak4_app_focus_window_by_title(pid_t pid, const char *title)
{
	struct mak4_app_window list[64];
	size_t n, i;

	if (pid <= 0 || !title || !*title)
		return 0;
	n = mak4_app_window_list(pid, 1, list, 64);
	if (n > 64)
		n = 64;
	for (i = 0; i < n; i++) {
		if (!strcmp(list[i].title, title)) {
			if (list[i].space_id) {
				SlsCidFn cid_fn = (SlsCidFn)skylight_sym(
					"SLSMainConnectionID");

				if (cid_fn)
					switch_display_to_space(
						cid_fn(), list[i].space_id);
			}
			activate_process_window(pid, list[i].wid);
			return 1;
		}
	}
	return 0;
}

int
mak4_app_is_unresponsive(pid_t pid)
{
	static SlsCidFn cid_fn;
	static SlsUnrespFn unresp_fn;
	static int looked;
	ProcessSerialNumber psn = { 0, 0 };

	if (pid <= 0)
		return 0;
	if (!looked) {
		cid_fn = (SlsCidFn)skylight_sym("SLSMainConnectionID");
		unresp_fn =
			(SlsUnrespFn)skylight_sym("SLSEventIsAppUnresponsive");
		looked = 1;
	}
	if (!cid_fn || !unresp_fn)
		return 0;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (GetProcessForPID(pid, &psn) != noErr)
		return 0;
#pragma clang diagnostic pop
	return unresp_fn(cid_fn(), &psn) != 0;
}

int
mak4_app_trigger_expose_hotkey(void)
{
	typedef int (*IsEnabledFn)(int);
	typedef int (*GetValueFn)(int, uint16_t *, uint16_t *, uint32_t *);
	IsEnabledFn is_enabled;
	GetValueFn get_value;
	uint16_t ch = 0, vk = 0;
	uint32_t mods = 0;
	CGEventSourceRef src;
	CGEventRef down, up;

	is_enabled =
		(IsEnabledFn)dlsym(RTLD_DEFAULT, "CGSIsSymbolicHotKeyEnabled");
	get_value =
		(GetValueFn)dlsym(RTLD_DEFAULT, "CGSGetSymbolicHotKeyValue");
	if (!is_enabled || !get_value || !is_enabled(33))
		return 0;
	if (get_value(33, &ch, &vk, &mods) != 0 || vk == 0xFFFF)
		return 0;
	src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
	down = CGEventCreateKeyboardEvent(src, (CGKeyCode)vk, 1);
	up = CGEventCreateKeyboardEvent(src, (CGKeyCode)vk, 0);
	if (down && up) {
		CGEventSetFlags(down, (CGEventFlags)mods);
		CGEventSetFlags(up, (CGEventFlags)mods);
		CGEventPost(kCGHIDEventTap, down);
		CGEventPost(kCGHIDEventTap, up);
	}
	if (down)
		CFRelease(down);
	if (up)
		CFRelease(up);
	if (src)
		CFRelease(src);
	return down && up ? 1 : 0;
}
