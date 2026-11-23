#include <ApplicationServices/ApplicationServices.h>
#include <CoreGraphics/CoreGraphics.h>
#include <string.h>

#include "app-activate.h"
#include "window-spaces.h"

static int
dict_num(CFDictionaryRef dict, CFStringRef key, CFNumberType type, void *out)
{
	CFTypeRef v = CFDictionaryGetValue(dict, key);
	return v && CFGetTypeID(v) == CFNumberGetTypeID() &&
	    CFNumberGetValue((CFNumberRef)v, type, out);
}

static int
ax_copy(AXUIElementRef el, CFStringRef attr, CFTypeID type, CFTypeRef *out)
{
	CFTypeRef v = NULL;
	if (AXUIElementCopyAttributeValue(el, attr, &v) != kAXErrorSuccess || !v)
		return 0;
	if (type && CFGetTypeID(v) != type) {
		CFRelease(v);
		return 0;
	}
	*out = v;
	return 1;
}

static int
normal_window_id(CFDictionaryRef info, pid_t pid, uint32_t *wid_out)
{
	CFTypeRef bounds_ref;
	CGRect bounds;
	double alpha = 1.0;
	int owner = 0, layer = -1, wid = 0;

	if (!info || CFGetTypeID(info) != CFDictionaryGetTypeID() ||
	    !dict_num(info, kCGWindowOwnerPID, kCFNumberIntType, &owner) ||
	    owner != (int)pid ||
	    !dict_num(info, kCGWindowLayer, kCFNumberIntType, &layer) || layer != 0 ||
	    (dict_num(info, kCGWindowAlpha, kCFNumberDoubleType, &alpha) && alpha <= 0.0))
		return 0;
	bounds_ref = CFDictionaryGetValue(info, kCGWindowBounds);
	if (!bounds_ref || CFGetTypeID(bounds_ref) != CFDictionaryGetTypeID() ||
	    !CGRectMakeWithDictionaryRepresentation((CFDictionaryRef)bounds_ref, &bounds) ||
	    bounds.size.width <= 0.0 || bounds.size.height <= 0.0 ||
	    !dict_num(info, kCGWindowNumber, kCFNumberIntType, &wid) || wid <= 0)
		return 0;
	if (wid_out)
		*wid_out = (uint32_t)wid;
	return 1;
}

static int
window_in_managed_space(uint32_t wid, void *ctx)
{
	CFArrayRef spaces;
	int found;
	(void)ctx;
	if (!(spaces = mak4_window_spaces(wid)))
		return 0;
	found = CFArrayGetCount(spaces) > 0;
	CFRelease(spaces);
	return found;
}

static int
onscreen(CFDictionaryRef info)
{
	CFTypeRef v = CFDictionaryGetValue(info, kCGWindowIsOnscreen);
	return v && CFGetTypeID(v) == CFBooleanGetTypeID() &&
	    CFBooleanGetValue((CFBooleanRef)v);
}

enum mak4_app_window_state
mak4_app_window_state_from_list(pid_t pid, CFArrayRef windows,
    int (*in_space)(uint32_t wid, void *ctx), void *ctx)
{
	CFIndex i, count;
	uint32_t wid;

	if (pid <= 0 || !windows)
		return MAK4_APP_WINDOWS_NONE;
	count = CFArrayGetCount(windows);
	for (i = 0; i < count; i++)
		if (normal_window_id((CFDictionaryRef)CFArrayGetValueAtIndex(windows, i),
		    pid, NULL) && onscreen((CFDictionaryRef)CFArrayGetValueAtIndex(windows, i)))
			return MAK4_APP_WINDOWS_ONSCREEN;
	if (!in_space)
		in_space = window_in_managed_space;
	for (i = 0; i < count; i++)
		if (normal_window_id((CFDictionaryRef)CFArrayGetValueAtIndex(windows, i),
		    pid, &wid) && in_space(wid, ctx))
			return MAK4_APP_WINDOWS_OFFSCREEN;
	return MAK4_APP_WINDOWS_NONE;
}

enum mak4_app_window_state
mak4_app_window_state(pid_t pid)
{
	CFArrayRef windows;
	enum mak4_app_window_state state;

	if (pid <= 0)
		return MAK4_APP_WINDOWS_NONE;
	windows = CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
	state = mak4_app_window_state_from_list(pid, windows, NULL, NULL);
	if (windows)
		CFRelease(windows);
	return state;
}

int
mak4_app_needs_window_fallback(int dock_running, enum mak4_app_window_state state)
{
	return !dock_running && state == MAK4_APP_WINDOWS_OFFSCREEN;
}

static int
unminimize_first_window(AXUIElementRef app)
{
	CFTypeRef windows_ref = NULL;
	CFIndex i, count;
	int restored = 0;

	if (!ax_copy(app, kAXWindowsAttribute, CFArrayGetTypeID(), &windows_ref))
		return 0;
	count = CFArrayGetCount((CFArrayRef)windows_ref);
	for (i = 0; i < count; i++) {
		AXUIElementRef win = (AXUIElementRef)CFArrayGetValueAtIndex(
		    (CFArrayRef)windows_ref, i);
		CFTypeRef min_ref = NULL;
		int is_min;

		if (!ax_copy(win, kAXMinimizedAttribute, CFBooleanGetTypeID(), &min_ref))
			continue;
		is_min = CFBooleanGetValue((CFBooleanRef)min_ref);
		CFRelease(min_ref);
		if (is_min && AXUIElementSetAttributeValue(win, kAXMinimizedAttribute,
		    kCFBooleanFalse) == kAXErrorSuccess) {
			AXUIElementPerformAction(win, kAXRaiseAction);
			restored = 1;
			break;
		}
	}
	CFRelease(windows_ref);
	return restored;
}

static int
is_cmd_n_item(AXUIElementRef item)
{
	CFTypeRef cmd_ref = NULL, mods_ref = NULL, enabled_ref = NULL;
	int mods = -1, matched = 0;

	if (!ax_copy(item, kAXMenuItemCmdCharAttribute, CFStringGetTypeID(), &cmd_ref))
		return 0;
	if (CFStringCompare((CFStringRef)cmd_ref, CFSTR("N"), 0) == kCFCompareEqualTo &&
	    ax_copy(item, kAXMenuItemCmdModifiersAttribute, CFNumberGetTypeID(), &mods_ref)) {
		if (CFNumberGetValue((CFNumberRef)mods_ref, kCFNumberIntType, &mods) &&
		    mods == 0 &&
		    ax_copy(item, kAXEnabledAttribute, CFBooleanGetTypeID(), &enabled_ref)) {
			matched = CFBooleanGetValue((CFBooleanRef)enabled_ref);
			CFRelease(enabled_ref);
		}
		CFRelease(mods_ref);
	}
	CFRelease(cmd_ref);
	return matched;
}

static int
press_new_window_menu_item(AXUIElementRef app)
{
	CFTypeRef bar_ref = NULL, menus_ref = NULL;
	CFIndex i, mcount, s, scount, k, icount;
	int pressed = 0;

	if (!ax_copy(app, kAXMenuBarAttribute, 0, &bar_ref))
		return 0;
	if (!ax_copy((AXUIElementRef)bar_ref, kAXChildrenAttribute, CFArrayGetTypeID(),
	    &menus_ref)) {
		CFRelease(bar_ref);
		return 0;
	}
	mcount = CFArrayGetCount((CFArrayRef)menus_ref);
	for (i = 1; i < mcount && !pressed; i++) {
		CFTypeRef subs_ref = NULL;
		if (!ax_copy((AXUIElementRef)CFArrayGetValueAtIndex((CFArrayRef)menus_ref, i),
		    kAXChildrenAttribute, CFArrayGetTypeID(), &subs_ref))
			continue;
		scount = CFArrayGetCount((CFArrayRef)subs_ref);
		for (s = 0; s < scount && !pressed; s++) {
			CFTypeRef items_ref = NULL;
			if (!ax_copy((AXUIElementRef)CFArrayGetValueAtIndex((CFArrayRef)subs_ref, s),
			    kAXChildrenAttribute, CFArrayGetTypeID(), &items_ref))
				continue;
			icount = CFArrayGetCount((CFArrayRef)items_ref);
			for (k = 0; k < icount; k++) {
				AXUIElementRef entry = (AXUIElementRef)CFArrayGetValueAtIndex(
				    (CFArrayRef)items_ref, k);
				if (is_cmd_n_item(entry)) {
					pressed = AXUIElementPerformAction(entry, kAXPressAction) ==
					    kAXErrorSuccess;
					break;
				}
			}
			CFRelease(items_ref);
		}
		CFRelease(subs_ref);
	}
	CFRelease(menus_ref);
	CFRelease(bar_ref);
	return pressed;
}

int
mak4_app_present_window(pid_t pid)
{
	AXUIElementRef app;
	int result = 0;

	if (pid <= 0 || mak4_app_window_state(pid) == MAK4_APP_WINDOWS_ONSCREEN ||
	    !(app = AXUIElementCreateApplication(pid)))
		return 0;
	AXUIElementSetMessagingTimeout(app, 0.5f);
	if (unminimize_first_window(app))
		result = 1;
	else if (press_new_window_menu_item(app))
		result = 2;
	CFRelease(app);
	return result;
}
