#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#include "../menubar/skylight-build.h"
#include "dock-spaces.h"

typedef int (*SlsCidFn)(void);
typedef CFArrayRef (*SlsDisplaySpacesFn)(int);
typedef int (*SlsSetBindingsFn)(int, CFDictionaryRef);
typedef int (*SlsAssignSpaceFn)(int, int32_t, uint64_t);
typedef int (*SlsAssignAllFn)(int, int32_t);

static void *
skylight_sym(const char *name)
{
	void *sym = dlsym(RTLD_DEFAULT, name);

	return mak4_skylight_build(sym) ? sym : NULL;
}

static int
main_cid(void)
{
	static SlsCidFn fn;
	static int looked;

	if (!looked) {
		fn = (SlsCidFn)skylight_sym("SLSMainConnectionID");
		looked = 1;
	}
	return fn ? fn() : 0;
}

CFArrayRef
mak4_dock_copy_display_spaces(void)
{
	static SlsDisplaySpacesFn fn;
	static int looked;
	int cid;

	if (!looked) {
		fn = (SlsDisplaySpacesFn)skylight_sym(
			"SLSCopyManagedDisplaySpaces");
		looked = 1;
	}
	cid = main_cid();
	return fn && cid ? fn(cid) : NULL;
}

static uint64_t
space_dict_id64(CFDictionaryRef dict)
{
	CFTypeRef ref = CFDictionaryGetValue(dict, CFSTR("id64"));
	int64_t val = 0;

	if (!ref || CFGetTypeID(ref) != CFNumberGetTypeID())
		return 0;
	return CFNumberGetValue((CFNumberRef)ref, kCFNumberSInt64Type, &val) &&
	                       val > 0 ?
	               (uint64_t)val :
	               0;
}

static int
space_dict_type(CFDictionaryRef dict)
{
	CFTypeRef ref = CFDictionaryGetValue(dict, CFSTR("type"));
	int val = 0;

	if (!ref || CFGetTypeID(ref) != CFNumberGetTypeID())
		return 0;
	return CFNumberGetValue((CFNumberRef)ref, kCFNumberIntType, &val) ?
	               val :
	               0;
}

static CFStringRef
space_dict_uuid(CFDictionaryRef dict)
{
	CFTypeRef ref = CFDictionaryGetValue(dict, CFSTR("uuid"));

	return ref && CFGetTypeID(ref) == CFStringGetTypeID() ?
	               (CFStringRef)ref :
	               NULL;
}

static void
copy_utf8(CFStringRef str, char *dst, size_t cap)
{
	if (!dst || !cap)
		return;
	dst[0] = '\0';
	if (str)
		CFStringGetCString(str, dst, (CFIndex)cap,
		                   kCFStringEncodingUTF8);
}

static int
same_ci(CFStringRef a, CFStringRef b)
{
	return a && b &&
	       CFStringCompare(a, b, kCFCompareCaseInsensitive) ==
	               kCFCompareEqualTo;
}

uint64_t
mak4_dock_space_id_for_uuid(CFArrayRef display_spaces, CFStringRef space_uuid)
{
	CFIndex i, dc;

	if (!display_spaces || !space_uuid || !CFStringGetLength(space_uuid))
		return 0;
	dc = CFArrayGetCount(display_spaces);
	for (i = 0; i < dc; i++) {
		CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(
			display_spaces, i);
		CFArrayRef spaces;
		CFIndex j, sc;

		if (!d || CFGetTypeID(d) != CFDictionaryGetTypeID())
			continue;
		spaces = (CFArrayRef)CFDictionaryGetValue(d, CFSTR("Spaces"));
		if (!spaces || CFGetTypeID(spaces) != CFArrayGetTypeID())
			continue;
		sc = CFArrayGetCount(spaces);
		for (j = 0; j < sc; j++) {
			CFDictionaryRef s =
				(CFDictionaryRef)CFArrayGetValueAtIndex(spaces,
				                                        j);
			CFStringRef uuid;

			if (!s || CFGetTypeID(s) != CFDictionaryGetTypeID())
				continue;
			uuid = space_dict_uuid(s);
			if (same_ci(uuid, space_uuid))
				return space_dict_id64(s);
		}
	}
	return 0;
}

static size_t
count_user_spaces(CFArrayRef spaces)
{
	CFIndex j, sc;
	size_t n = 0;

	if (!spaces || CFGetTypeID(spaces) != CFArrayGetTypeID())
		return 0;
	sc = CFArrayGetCount(spaces);
	for (j = 0; j < sc; j++) {
		CFDictionaryRef s =
			(CFDictionaryRef)CFArrayGetValueAtIndex(spaces, j);

		if (!s || CFGetTypeID(s) != CFDictionaryGetTypeID())
			continue;
		if (space_dict_type(s) == 0 && space_dict_uuid(s))
			n++;
	}
	return n;
}

static void
append_choice(struct mak4_space_choice *out, size_t cap, size_t *count,
              const struct mak4_space_choice *item)
{
	if (*count < cap && out)
		out[*count] = *item;
	(*count)++;
}

static int
find_bound_in_display(CFArrayRef spaces, CFStringRef bound_uuid,
                      CFStringRef cur_uuid, int base_desktop,
                      int *desktop_idx_out, uint64_t *sid_out,
                      CFStringRef *uuid_out)
{
	CFIndex j, sc;
	int idx = base_desktop;

	if (!bound_uuid || !spaces ||
	    CFGetTypeID(spaces) != CFArrayGetTypeID())
		return 0;
	sc = CFArrayGetCount(spaces);
	for (j = 0; j < sc; j++) {
		CFDictionaryRef s =
			(CFDictionaryRef)CFArrayGetValueAtIndex(spaces, j);
		CFStringRef uuid;

		if (!s || CFGetTypeID(s) != CFDictionaryGetTypeID())
			continue;
		if (space_dict_type(s) != 0)
			continue;
		uuid = space_dict_uuid(s);
		if (!uuid)
			continue;
		idx++;
		if (same_ci(uuid, bound_uuid) && !same_ci(uuid, cur_uuid)) {
			*desktop_idx_out = idx;
			*sid_out = space_dict_id64(s);
			*uuid_out = uuid;
			return 1;
		}
	}
	return 0;
}

size_t
mak4_dock_space_menu_build(CFArrayRef display_spaces, CFStringRef bound_uuid,
                           struct mak4_space_choice *out, size_t cap,
                           int *visible_out)
{
	CFIndex i, dc;
	size_t valid_displays = 0, total_user_spaces = 0, count = 0;
	int any_checked = 0, base_desktop = 0, disp_num = 0;
	struct mak4_space_choice item;

	if (visible_out)
		*visible_out = 0;
	if (!display_spaces)
		return 0;
	dc = CFArrayGetCount(display_spaces);
	for (i = 0; i < dc; i++) {
		CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(
			display_spaces, i);
		CFArrayRef spaces;

		if (!d || CFGetTypeID(d) != CFDictionaryGetTypeID())
			continue;
		spaces = (CFArrayRef)CFDictionaryGetValue(d, CFSTR("Spaces"));
		if (!spaces || CFGetTypeID(spaces) != CFArrayGetTypeID())
			continue;
		valid_displays++;
		total_user_spaces += count_user_spaces(spaces);
	}
	if (valid_displays == 0 ||
	    (valid_displays == 1 && total_user_spaces <= 1))
		return 0;
	if (visible_out)
		*visible_out = 1;

	memset(&item, 0, sizeof(item));
	item.kind = MAK4_SPACE_CHOICE_ALL;
	item.checked = same_ci(bound_uuid, CFSTR("AllSpaces"));
	snprintf(item.space_uuid, sizeof(item.space_uuid), "AllSpaces");
	snprintf(item.title, sizeof(item.title), "All Desktops");
	if (item.checked)
		any_checked = 1;
	append_choice(out, cap, &count, &item);

	for (i = 0; i < dc; i++) {
		CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(
			display_spaces, i);
		CFArrayRef spaces;
		CFDictionaryRef cur;
		CFStringRef cur_uuid = NULL, other_uuid = NULL;
		uint64_t other_sid = 0;
		int other_idx = 0;

		if (!d || CFGetTypeID(d) != CFDictionaryGetTypeID())
			continue;
		spaces = (CFArrayRef)CFDictionaryGetValue(d, CFSTR("Spaces"));
		if (!spaces || CFGetTypeID(spaces) != CFArrayGetTypeID())
			continue;
		disp_num++;
		cur = (CFDictionaryRef)CFDictionaryGetValue(
			d, CFSTR("Current Space"));
		if (cur && CFGetTypeID(cur) == CFDictionaryGetTypeID() &&
		    space_dict_type(cur) == 0)
			cur_uuid = space_dict_uuid(cur);
		if (cur_uuid) {
			memset(&item, 0, sizeof(item));
			item.kind = valid_displays == 1 ?
			                    MAK4_SPACE_CHOICE_THIS_DESKTOP :
			                    MAK4_SPACE_CHOICE_DISPLAY_DESKTOP;
			item.display_index = disp_num;
			item.space_id = space_dict_id64(cur);
			copy_utf8(cur_uuid, item.space_uuid,
			          sizeof(item.space_uuid));
			item.checked = same_ci(bound_uuid, cur_uuid);
			if (valid_displays == 1)
				snprintf(item.title, sizeof(item.title),
				         "This Desktop");
			else
				snprintf(item.title, sizeof(item.title),
				         "Desktop on Display %d", disp_num);
			if (item.checked)
				any_checked = 1;
			append_choice(out, cap, &count, &item);
		}
		if (find_bound_in_display(spaces, bound_uuid, cur_uuid,
		                          base_desktop, &other_idx, &other_sid,
		                          &other_uuid)) {
			memset(&item, 0, sizeof(item));
			item.kind = MAK4_SPACE_CHOICE_OTHER_DESKTOP;
			item.checked = 1;
			item.display_index = disp_num;
			item.desktop_index = other_idx;
			item.space_id = other_sid;
			copy_utf8(other_uuid, item.space_uuid,
			          sizeof(item.space_uuid));
			if (valid_displays == 1)
				snprintf(item.title, sizeof(item.title),
				         "Desktop %d", other_idx);
			else
				snprintf(item.title, sizeof(item.title),
				         "Desktop %d on Display %d", other_idx,
				         disp_num);
			any_checked = 1;
			append_choice(out, cap, &count, &item);
		}
		base_desktop += (int)count_user_spaces(spaces);
	}

	memset(&item, 0, sizeof(item));
	item.kind = MAK4_SPACE_CHOICE_NONE;
	item.checked = any_checked ? 0 : 1;
	snprintf(item.title, sizeof(item.title), "None");
	append_choice(out, cap, &count, &item);
	return count;
}

struct ws_binding_ctx {
	CFArrayRef display_spaces;
	CFMutableDictionaryRef out;
};

static void
collect_ws_binding(const void *key, const void *val, void *context)
{
	struct ws_binding_ctx *ctx = (struct ws_binding_ctx *)context;
	CFStringRef bundle = (CFStringRef)key;
	CFStringRef space_uuid = (CFStringRef)val;
	uint64_t sid;

	if (!bundle || CFGetTypeID(bundle) != CFStringGetTypeID() ||
	    !space_uuid || CFGetTypeID(space_uuid) != CFStringGetTypeID())
		return;
	if (same_ci(space_uuid, CFSTR("AllSpaces"))) {
		CFDictionarySetValue(ctx->out, bundle, CFSTR("Sticky"));
		return;
	}
	sid = mak4_dock_space_id_for_uuid(ctx->display_spaces, space_uuid);
	if (sid > 0) {
		int64_t raw = (int64_t)sid;
		CFNumberRef num =
			CFNumberCreate(NULL, kCFNumberSInt64Type, &raw);

		if (num) {
			CFDictionarySetValue(ctx->out, bundle, num);
			CFRelease(num);
		}
	}
}

CFDictionaryRef
mak4_dock_ws_bindings_build(CFDictionaryRef app_bindings,
                            CFArrayRef display_spaces)
{
	struct ws_binding_ctx ctx;

	ctx.out = CFDictionaryCreateMutable(NULL, 0,
	                                    &kCFTypeDictionaryKeyCallBacks,
	                                    &kCFTypeDictionaryValueCallBacks);
	if (!ctx.out)
		return NULL;
	ctx.display_spaces = display_spaces;
	if (app_bindings &&
	    CFGetTypeID(app_bindings) == CFDictionaryGetTypeID() &&
	    display_spaces)
		CFDictionaryApplyFunction(app_bindings, collect_ws_binding,
		                          &ctx);
	return ctx.out;
}

int
mak4_dock_spaces_push_live(CFDictionaryRef app_bindings, CFStringRef new_value,
                           const pid_t *pids, size_t pid_count)
{
	static SlsSetBindingsFn set_bindings;
	static SlsAssignSpaceFn assign_space;
	static SlsAssignAllFn assign_all;
	static int looked;
	int cid;
	CFArrayRef display_spaces;
	CFDictionaryRef ws_dict;
	uint64_t target_sid = 0;
	int is_all = 0;
	size_t i;

	if (!looked) {
		set_bindings = (SlsSetBindingsFn)skylight_sym(
			"SLSSessionSetCurrentSessionWorkspaceApplicationBindin"
			"gs");
		assign_space = (SlsAssignSpaceFn)skylight_sym(
			"SLSProcessAssignToSpace");
		assign_all = (SlsAssignAllFn)skylight_sym(
			"SLSProcessAssignToAllSpaces");
		looked = 1;
	}
	cid = main_cid();
	display_spaces = mak4_dock_copy_display_spaces();
	if (!cid || !display_spaces) {
		if (display_spaces)
			CFRelease(display_spaces);
		return 0;
	}
	if (set_bindings) {
		ws_dict = mak4_dock_ws_bindings_build(app_bindings,
		                                      display_spaces);
		if (ws_dict) {
			set_bindings(cid, ws_dict);
			CFRelease(ws_dict);
		}
	}
	if (new_value) {
		if (same_ci(new_value, CFSTR("AllSpaces")))
			is_all = 1;
		else
			target_sid = mak4_dock_space_id_for_uuid(
				display_spaces, new_value);
	}
	for (i = 0; i < pid_count; i++) {
		if (!pids || pids[i] <= 0)
			continue;
		if (is_all && assign_all)
			assign_all(cid, (int32_t)pids[i]);
		else if (assign_space)
			assign_space(cid, (int32_t)pids[i], target_sid);
	}
	CFRelease(display_spaces);
	return set_bindings || assign_space || assign_all;
}
