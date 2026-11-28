#include <ApplicationServices/ApplicationServices.h>
#include <CoreGraphics/CoreGraphics.h>
#include <string.h>
#include "app-activate.h"
#include "window-spaces.h"

static int dict_num(CFDictionaryRef d, CFStringRef k, CFNumberType t, void *out) {
	CFTypeRef v = CFDictionaryGetValue(d, k);
	return v && CFGetTypeID(v) == CFNumberGetTypeID() && CFNumberGetValue((CFNumberRef)v, t, out);
}

static int ax_copy(AXUIElementRef el, CFStringRef attr, CFTypeID type, CFTypeRef *out) {
	CFTypeRef v = NULL;
	if (AXUIElementCopyAttributeValue(el, attr, &v) != kAXErrorSuccess || !v) return 0;
	if (type && CFGetTypeID(v) != type) { CFRelease(v); return 0; }
	*out = v;
	return 1;
}

static int normal_window_id(CFDictionaryRef info, pid_t pid, uint32_t *wid_out) {
	CFTypeRef bref;
	CGRect b;
	double alpha = 1.0;
	int owner = 0, layer = -1, wid = 0;

	if (!info || CFGetTypeID(info) != CFDictionaryGetTypeID() ||
	    !dict_num(info, kCGWindowOwnerPID, kCFNumberIntType, &owner) || owner != (int)pid ||
	    !dict_num(info, kCGWindowLayer, kCFNumberIntType, &layer) || layer != 0 ||
	    (dict_num(info, kCGWindowAlpha, kCFNumberDoubleType, &alpha) && alpha <= 0.0))
		return 0;
	bref = CFDictionaryGetValue(info, kCGWindowBounds);
	if (!bref || CFGetTypeID(bref) != CFDictionaryGetTypeID() ||
	    !CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)bref, &b) ||
	    b.size.width <= 0.0 || b.size.height <= 0.0 ||
	    !dict_num(info, kCGWindowNumber, kCFNumberIntType, &wid) || wid <= 0)
		return 0;
	if (wid_out) *wid_out = (uint32_t)wid;
	return 1;
}

static int window_in_managed_space(uint32_t wid, void *ctx) {
	CFArrayRef spaces = mak4_window_spaces(wid);
	int found;
	(void)ctx;
	if (!spaces) return 0;
	found = CFArrayGetCount(spaces) > 0;
	CFRelease(spaces);
	return found;
}

static int onscreen(CFDictionaryRef info) {
	CFTypeRef v = CFDictionaryGetValue(info, kCGWindowIsOnscreen);
	return v && CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)v);
}

enum mak4_app_window_state mak4_app_window_state_from_list(pid_t pid, CFArrayRef windows,
    int (*in_space)(uint32_t wid, void *ctx), void *ctx) {
	CFIndex i, n;
	uint32_t wid;

	if (pid <= 0 || !windows) return MAK4_APP_WINDOWS_NONE;
	n = CFArrayGetCount(windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef w = (CFDictionaryRef)CFArrayGetValueAtIndex(windows, i);
		if (normal_window_id(w, pid, NULL) && onscreen(w)) return MAK4_APP_WINDOWS_ONSCREEN;
	}
	if (!in_space) in_space = window_in_managed_space;
	for (i = 0; i < n; i++)
		if (normal_window_id((CFDictionaryRef)CFArrayGetValueAtIndex(windows, i), pid, &wid) && in_space(wid, ctx))
			return MAK4_APP_WINDOWS_OFFSCREEN;
	return MAK4_APP_WINDOWS_NONE;
}

enum mak4_app_window_state mak4_app_window_state(pid_t pid) {
	CFArrayRef windows;
	enum mak4_app_window_state state;
	if (pid <= 0) return MAK4_APP_WINDOWS_NONE;
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
	state = mak4_app_window_state_from_list(pid, windows, NULL, NULL);
	if (windows) CFRelease(windows);
	return state;
}

int mak4_app_needs_window_fallback(int dock_running, enum mak4_app_window_state state) {
	return !dock_running && state == MAK4_APP_WINDOWS_OFFSCREEN;
}

static int unminimize_first_window(AXUIElementRef app) {
	CFTypeRef wref = NULL;
	CFIndex i, n;
	int restored = 0;

	if (!ax_copy(app, kAXWindowsAttribute, CFArrayGetTypeID(), &wref)) return 0;
	n = CFArrayGetCount((CFArrayRef)wref);
	for (i = 0; i < n; i++) {
		AXUIElementRef win = (AXUIElementRef)CFArrayGetValueAtIndex((CFArrayRef)wref, i);
		CFTypeRef mref = NULL;
		int is_min;
		if (!ax_copy(win, kAXMinimizedAttribute, CFBooleanGetTypeID(), &mref)) continue;
		is_min = CFBooleanGetValue((CFBooleanRef)mref);
		CFRelease(mref);
		if (is_min && AXUIElementSetAttributeValue(win, kAXMinimizedAttribute, kCFBooleanFalse) == kAXErrorSuccess) {
			AXUIElementPerformAction(win, kAXRaiseAction);
			restored = 1;
			break;
		}
	}
	CFRelease(wref);
	return restored;
}

static int is_cmd_n_item(AXUIElementRef item) {
	CFTypeRef cref = NULL, mref = NULL, eref = NULL;
	int mods = -1, matched = 0;

	if (!ax_copy(item, kAXMenuItemCmdCharAttribute, CFStringGetTypeID(), &cref)) return 0;
	if (CFStringCompare((CFStringRef)cref, CFSTR("N"), 0) == kCFCompareEqualTo &&
	    ax_copy(item, kAXMenuItemCmdModifiersAttribute, CFNumberGetTypeID(), &mref)) {
		if (CFNumberGetValue((CFNumberRef)mref, kCFNumberIntType, &mods) && mods == 0 &&
		    ax_copy(item, kAXEnabledAttribute, CFBooleanGetTypeID(), &eref)) {
			matched = CFBooleanGetValue((CFBooleanRef)eref);
			CFRelease(eref);
		}
		CFRelease(mref);
	}
	CFRelease(cref);
	return matched;
}

static int press_new_window_menu_item(AXUIElementRef app) {
	CFTypeRef bar = NULL, menus = NULL;
	CFIndex i, mc, s, sc, k, ic;
	int pressed = 0;

	if (!ax_copy(app, kAXMenuBarAttribute, 0, &bar)) return 0;
	if (!ax_copy((AXUIElementRef)bar, kAXChildrenAttribute, CFArrayGetTypeID(), &menus)) { CFRelease(bar); return 0; }
	mc = CFArrayGetCount((CFArrayRef)menus);
	for (i = 1; i < mc && !pressed; i++) {
		CFTypeRef subs = NULL;
		if (!ax_copy((AXUIElementRef)CFArrayGetValueAtIndex((CFArrayRef)menus, i), kAXChildrenAttribute, CFArrayGetTypeID(), &subs))
			continue;
		sc = CFArrayGetCount((CFArrayRef)subs);
		for (s = 0; s < sc && !pressed; s++) {
			CFTypeRef items = NULL;
			if (!ax_copy((AXUIElementRef)CFArrayGetValueAtIndex((CFArrayRef)subs, s), kAXChildrenAttribute, CFArrayGetTypeID(), &items))
				continue;
			ic = CFArrayGetCount((CFArrayRef)items);
			for (k = 0; k < ic; k++) {
				AXUIElementRef e = (AXUIElementRef)CFArrayGetValueAtIndex((CFArrayRef)items, k);
				if (is_cmd_n_item(e)) { pressed = AXUIElementPerformAction(e, kAXPressAction) == kAXErrorSuccess; break; }
			}
			CFRelease(items);
		}
		CFRelease(subs);
	}
	CFRelease(menus); CFRelease(bar);
	return pressed;
}

int mak4_app_present_window(pid_t pid) {
	AXUIElementRef app;
	int res = 0;
	if (pid <= 0 || mak4_app_window_state(pid) == MAK4_APP_WINDOWS_ONSCREEN || !(app = AXUIElementCreateApplication(pid)))
		return 0;
	AXUIElementSetMessagingTimeout(app, 0.5f);
	if (unminimize_first_window(app)) res = 1;
	else if (press_new_window_menu_item(app)) res = 2;
	CFRelease(app);
	return res;
}
