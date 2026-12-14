#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../objc.h"
#include "../panel/window-query.h"
#include "../panel/window-spaces.h"
#include "skylight-build.h"
#include "spaces.h"

typedef void (*space_move_fn)(uint32_t, CFArrayRef, CFArrayRef);
typedef void (*space_tag_fn)(CFTypeRef, uint32_t, const uint64_t *, int32_t,
                             int32_t);
extern CFUUIDRef CGDisplayCreateUUIDFromDisplayID(uint32_t);

static pthread_mutex_t duuid_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	uint32_t id;
	char uuid[64];
} duuid[16];
static size_t duuid_n;
static uint64_t duuid_gen;
static int duuid_reg;

static uint64_t
dict_id64(id dict)
{
	return dict ? mak4_u64v(mak4_get(dict, "id64")) : 0;
}

static CFArrayRef
single_int_array(long value)
{
	return (CFArrayRef)MSG1(id, CLS("NSArray"), "arrayWithObject:", id,
	                        mak4_integer(value));
}

static double
cf_dict_double(CFDictionaryRef dict, CFStringRef key)
{
	id value = (id)CFDictionaryGetValue(dict, key);

	return mak4_kind(value, "NSNumber") ? mak4_double(value) : 0.0;
}

static void
duuid_reconfig(CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags,
               void *user)
{
	(void)display;
	(void)flags;
	(void)user;
	pthread_mutex_lock(&duuid_lock);
	duuid_n = 0;
	duuid_gen++;
	pthread_mutex_unlock(&duuid_lock);
}

void
mak4_space_clear_display_cache(void)
{
	int registered;

	pthread_mutex_lock(&duuid_lock);
	registered = duuid_reg;
	duuid_reg = 0;
	duuid_n = 0;
	duuid_gen++;
	pthread_mutex_unlock(&duuid_lock);
	if (registered)
		CGDisplayRemoveReconfigurationCallback(duuid_reconfig, NULL);
}

__attribute__((destructor)) static void
duuid_destructor(void)
{
	mak4_space_clear_display_cache();
}

static void *
skylight_fn(int index)
{
	static void *syms[7];
	static const char *const names[7] = {
		"SLSGetDisplayMenubarHeight", "SLSCopyManagedDisplaySpaces",
		"SLSAddWindowsToSpaces",      "SLSRemoveWindowsFromSpaces",
		"SLSTransactionCreate",       "SLSTransactionSetWindowTags",
		"SLSTransactionCommit"
	};

	if (!syms[index])
		syms[index] = mak4_skylight_sym(names[index]);
	return syms[index];
}

uint64_t
mak4_sc(int kind, uintptr_t arg, const char *name)
{
	static const char *const sels[4] = {
		"isDisplayFullScreen:", "activeSpaceOnDisplay:", NULL,
		"visibleFullScreenSpaceOnScreen:"
	};
	static const char *const encs[4] = { "B20@0:8I16", "Q24@0:8^I16",
	                                     "Q16@0:8", "@24@0:8@16" };
	id cls;
	SEL sel;
	Method method;

	if (kind == 3)
		return MSG(unsigned,
		           mak4_get(MID((id)arg, "deviceDescription"),
		                    "NSScreenNumber"),
		           "unsignedIntValue");
	cls = kind == 2 ?
	              (id)mak4_sc(4, arg, NULL) :
	              CLS(kind == 4 ? "_NSFullScreenSpace" : "NSMenuUtils");
	sel = sel_registerName(kind == 2 ? name : sels[kind - (kind == 4)]);
	if (!cls)
		return 0;
	method = kind != 2 ?
	                 class_getClassMethod((Class)cls, sel) :
	                 class_getInstanceMethod(object_getClass(cls), sel);
	if (!method ||
	    strcmp(method_getTypeEncoding(method), encs[kind - (kind == 4)]))
		return 0;
	if (!kind)
		return (uint64_t)((BOOL (*)(id, SEL, uint32_t))objc_msgSend)(
			cls, sel, (uint32_t)arg);
	if (kind == 2)
		return ((uint64_t (*)(id, SEL))objc_msgSend)(cls, sel);
	return ((uint64_t (*)(id, SEL, uintptr_t))objc_msgSend)(cls, sel, arg);
}

static const char *
disp_uuid(uint32_t display, char buf[64])
{
	CFUUIDRef uuid;
	CFStringRef str;
	size_t i;
	uint64_t gen;
	int need_reg;

	pthread_mutex_lock(&duuid_lock);
	for (i = 0; i < duuid_n; i++) {
		if (duuid[i].id == display) {
			memcpy(buf, duuid[i].uuid, 64);
			pthread_mutex_unlock(&duuid_lock);
			return buf;
		}
	}
	need_reg = !duuid_reg;
	duuid_reg = 1;
	gen = duuid_gen;
	pthread_mutex_unlock(&duuid_lock);
	if (need_reg)
		CGDisplayRegisterReconfigurationCallback(duuid_reconfig, NULL);
	if (!(uuid = CGDisplayCreateUUIDFromDisplayID(display)))
		return NULL;
	str = CFUUIDCreateString(NULL, uuid);
	CFRelease(uuid);
	if (!str)
		return NULL;
	i = CFStringGetCString(str, buf, 64, kCFStringEncodingUTF8);
	CFRelease(str);
	if (!i)
		return NULL;
	pthread_mutex_lock(&duuid_lock);
	if (duuid_gen == gen) {
		for (i = 0; i < duuid_n && duuid[i].id != display; i++)
			;
		if (i == 16)
			i = 0;
		duuid[i].id = display;
		memcpy(duuid[i].uuid, buf, 64);
		if (i == duuid_n)
			duuid_n++;
	}
	pthread_mutex_unlock(&duuid_lock);
	return buf;
}

static id
display_entry(id displays, uint32_t display)
{
	char ub[64];
	const char *u = disp_uuid(display, ub), *es;
	id entry, ident;
	unsigned long i, n = u ? mak4_count(displays) : 0;

	for (i = 0; i < n; i++) {
		entry = mak4_at(displays, i);
		if (!mak4_kind(entry, "NSDictionary"))
			continue;
		ident = mak4_get(entry, "Display Identifier");
		if (!mak4_kind(ident, "NSString"))
			continue;
		es = mak4_utf8(ident);
		if (!strcmp(es, u) || (n == 1 && !strcmp(es, "Main")))
			return entry;
	}
	return 0;
}

int
mak4_native_menubar_height(uint32_t display)
{
	int32_t h = 0;
	int (*fn)(uint32_t, int32_t *) = skylight_fn(0);

	return fn && !fn(display, &h) && h > 0 ? h : -1;
}

id
mak4_native_managed_displays(void)
{
	CFArrayRef (*fn)(uint32_t) = skylight_fn(1);
	uint32_t conn = (uint32_t)mak4_skylight_conn();
	id result = fn && conn ? mak4_ar((id)fn(conn)) : 0;

	return mak4_kind(result, "NSArray") ? result : 0;
}

static uint64_t
current_parent(id display)
{
	id current = mak4_get(display, "Current Space");

	return mak4_kind(current, "NSDictionary") ? dict_id64(current) : 0;
}

/* Desktop targets use their own ID. A fullscreen target uses its WallSpace
 * for placement and its parent ID for activation. */
static void
each_target(id topology, void (^visit)(struct mak4_space_target, uint64_t))
{
	id screens = mak4_screens();
	size_t i, count = mak4_count(screens);

	if (!topology)
		topology = mak4_native_managed_displays();
	for (i = 0; i < count; i++) {
		id screen = mak4_at(screens, i);
		uint32_t display = mak4_screen_display(screen);
		id entry = display_entry(topology, display);
		id spaces = mak4_get(entry, "Spaces");
		uint64_t current = current_parent(entry);
		CGRect frame = mak4_frame(screen);
		size_t j, n = mak4_count(spaces);

		for (j = 0; j < n; j++) {
			id space = mak4_at(spaces, j);
			int type = (int)mak4_int(mak4_get(space, "type"));
			uint64_t parent = dict_id64(space), target = parent;

			if (type == 4) {
				id wall = mak4_get(space, "WallSpace");

				if (!mak4_kind(wall, "NSDictionary") ||
				    mak4_int(mak4_get(wall, "type")) != 6)
					continue;
				target = dict_id64(wall);
			} else if (type != 0) {
				continue;
			}
			if (parent && target)
				visit(
					(struct mak4_space_target){
						screen, frame, display, parent,
						target, type == 4 },
					current);
		}
	}
}

size_t
mak4_space_targets(id topology, struct mak4_space_target *out, size_t capacity)
{
	__block size_t count = 0;

	each_target(topology,
	            ^(struct mak4_space_target target, uint64_t current) {
		      (void)current;
		      if (count < capacity)
			      out[count] = target;
		      count++;
		    });
	return count;
}

struct mak4_space_target *
mak4_space_copy_targets(id topology, size_t *count, int active_only,
                        BOOL *deferred)
{
	__block struct mak4_space_target *targets = NULL;
	__block size_t used = 0, capacity = 0, total = 0;
	__block int found = 0, failed = 0;

	each_target(topology, ^(struct mak4_space_target target,
	                        uint64_t current) {
	  if (failed)
		  return;
	  total++;
	  /* Keep all targets as a fallback until the first active one. */
	  if (active_only) {
		  if (target.parent == current && !found) {
			  used = 0;
			  found = 1;
		  }
		  if (found && target.parent != current)
			  return;
	  }
	  if (used == capacity) {
		  size_t next = capacity ? 2 * capacity : 8;
		  struct mak4_space_target *grown =
			  realloc(targets, next * sizeof(*targets));

		  if (!grown) {
			  free(targets);
			  targets = NULL;
			  used = 0;
			  failed = 1;
			  return;
		  }
		  targets = grown;
		  capacity = next;
	  }
	  targets[used++] = target;
	});
	*count = used;
	if (deferred)
		*deferred = used && used < total;
	return targets;
}

int
mak4_space_current(const struct mak4_space_target *target, id topology)
{
	if (!target->space)
		return 1;
	if (!topology)
		topology = mak4_native_managed_displays();
	return target->parent &&
	       target->parent == current_parent(display_entry(
					 topology, target->display));
}

void
mak4_space_active_init(struct mak4_space_active *active, id topology,
                       const struct mak4_space_target *targets, size_t count)
{
	size_t i, j;

	active->count = 0;
	active->topology =
		topology ? topology : mak4_native_managed_displays();
	for (i = 0; i < count && active->count < 16; i++) {
		uint32_t d = targets[i].display;

		if (!targets[i].space)
			continue;
		for (j = 0; j < active->count; j++)
			if (active->display[j] == d)
				break;
		if (j < active->count)
			continue;
		active->display[active->count] = d;
		active->parent[active->count] =
			current_parent(display_entry(active->topology, d));
		active->count++;
	}
}

int
mak4_space_target_active(const struct mak4_space_target *target,
                         const struct mak4_space_active *active)
{
	size_t i;

	if (!target->space)
		return 1;
	if (!target->parent)
		return 0;
	for (i = 0; i < active->count; i++)
		if (active->display[i] == target->display)
			return target->parent == active->parent[i];
	return mak4_space_current(target, active->topology);
}

int
mak4_space_targets_equal(const struct mak4_space_target *a, size_t na,
                         const struct mak4_space_target *b, size_t nb)
{
	size_t i;

	if (na != nb)
		return 0;
	for (i = 0; i < na; i++)
		if (a[i].display != b[i].display || a[i].space != b[i].space ||
		    a[i].parent != b[i].parent ||
		    !!a[i].fullscreen != !!b[i].fullscreen)
			return 0;
	return 1;
}

void
mak4_space_binding(id window, struct mak4_space_target *target)
{
	struct mak4_space_target *data = mak4_assoc_pod(
		window, MAK4_SEL("mak4OwnedMenuSpace"), sizeof(*target), 0);

	if (data) {
		*target = *data;
		target->screen = mak4_assoc(
			window, MAK4_SEL("mak4OwnedMenuSpaceScreen"));
	} else {
		memset(target, 0, sizeof(*target));
	}
}

int
mak4_space_bind(id window, const struct mak4_space_target *target)
{
	struct mak4_space_target prev, *data;
	void *fn[5];
	CFArrayRef ws, cur;
	CFTypeRef tx;
	id val;
	uint32_t conn;
	uint64_t tag = (uint64_t)1 << 63, sp;
	long wid;
	size_t i, n;

	if (!window || !target->screen || !target->space ||
	    !(conn = (uint32_t)mak4_skylight_conn()))
		return 0;
	for (i = 0; i < 5; i++)
		if (!(fn[i] = skylight_fn((int)i + 2)))
			return 0;
	mak4_space_binding(window, &prev);
	if (prev.space == target->space && prev.display == target->display) {
		if (prev.screen == target->screen &&
		    prev.parent == target->parent &&
		    prev.fullscreen == target->fullscreen)
			return 1;
		goto save;
	}
	MV1(window, "orderOut:", id, 0);
	MV1(window, "setCollectionBehavior:", unsigned long, 0x50UL);
	wid = mak4_winnum(window);
	ws = single_int_array(wid);
	if (wid > 0 && (cur = mak4_window_spaces((uint32_t)wid))) {
		for (i = 0, n = mak4_count((id)cur); i < n; i++) {
			val = mak4_at((id)cur, i);
			if (mak4_kind(val, "NSNumber") &&
			    (sp = mak4_u64v(val)) && sp != target->space)
				((space_move_fn)fn[1])(
					conn, ws, single_int_array((long)sp));
		}
		CFRelease(cur);
	}
	if (prev.space && prev.space != target->space)
		((space_move_fn)fn[1])(conn, ws,
		                       single_int_array((long)prev.space));
	((space_move_fn)fn[0])(conn, ws,
	                       single_int_array((long)target->space));
	if (wid > 0 && (tx = ((CFTypeRef (*)(uint32_t))fn[2])(conn))) {
		((space_tag_fn)fn[3])(tx, (uint32_t)wid, &tag, 64, 0);
		((uint32_t (*)(CFTypeRef, int32_t))fn[4])(tx, 1);
		CFRelease(tx);
	}
save:
	data = mak4_assoc_pod(window, MAK4_SEL("mak4OwnedMenuSpace"),
	                      sizeof(*data), 1);
	if (!data)
		return 0;
	*data = *target;
	data->screen = 0;
	data->frame = CGRectZero;
	mak4_setassoc(window, MAK4_SEL("mak4OwnedMenuSpaceScreen"),
	              target->screen);
	return 1;
}

CGRect
mak4_coverage_region(CGRect panel, CGRect screen, const char *location,
                     double distance)
{
	panel.origin.y +=
		location && !strcmp(location, "bottom") ? distance : -distance;
	panel = CGRectIntersection(panel, screen);
	return CGRectIsNull(panel) ? CGRectZero : panel;
}

int
mak4_coverage_needed(CFDictionaryRef config)
{
	CFTypeRef mode =
		config ? CFDictionaryGetValue(config, CFSTR("opacityMode")) :
			 NULL;

	return config &&
	       !CFDictionaryContainsKey(config, CFSTR("panelCovered")) &&
	       (!mode || (!CFEqual(mode, CFSTR("opaque")) &&
	                  !CFEqual(mode, CFSTR("translucent"))));
}

CFArrayRef
mak4_background_coverage(CFDictionaryRef config)
{
	return mak4_coverage_needed(config) ?
	               CGWindowListCopyWindowInfo(17, 0) :
	               NULL;
}

CFArrayRef
mak4_space_coverage_windows(uint64_t space)
{
	CFArrayRef ids = mak4_space_window_ids(space);
	CFArrayRef windows = ids ? mak4_window_descriptions(ids) : NULL;

	mak4_rel((id)ids);
	return windows;
}

int
mak4_coverage_owner_eligible(pid_t pid)
{
	id app =
		pid > 0 && pid != getpid() ?
			MSG1(id, CLS("NSRunningApplication"),
			     "runningApplicationWithProcessIdentifier:", pid_t,
			     pid) :
			0;

	return app && !ML(app, "activationPolicy") && !MB(app, "isHidden");
}

int
mak4_window_covers(CFDictionaryRef info, CGRect region, double primary_height)
{
	CFDictionaryRef bounds_dict;
	CGRect bounds;
	double window;

	if (!info || mak4_empty_rect(region) ||
	    trunc(cf_dict_double(info, kCGWindowLayer)) != 0 ||
	    cf_dict_double(info, kCGWindowAlpha) <= 0 ||
	    !(bounds_dict = CFDictionaryGetValue(info, kCGWindowBounds)) ||
	    CFGetTypeID(bounds_dict) != CFDictionaryGetTypeID() ||
	    !CGRectMakeWithDictionaryRepresentation(bounds_dict, &bounds) ||
	    mak4_empty_rect(bounds))
		return 0;
	region.origin.y = primary_height - CGRectGetMaxY(region);
	if (!CGRectIntersectsRect(bounds, region))
		return 0;
	/* Dock animates list bounds into the task tile during minimize. */
	window = cf_dict_double(info, kCGWindowNumber);
	return window <= 0 || window > UINT32_MAX ||
	       !mak4_window_bounds((uint32_t)window, &bounds) ||
	       CGRectIntersectsRect(bounds, region);
}

int
mak4_windows_cover(CFArrayRef windows, CGRect region, double primary_height)
{
	CFIndex i, n = windows && !mak4_empty_rect(region) ?
	                       CFArrayGetCount(windows) :
	                       0;

	for (i = 0; i < n; i++)
		if (mak4_window_covers(CFArrayGetValueAtIndex(windows, i),
		                       region, primary_height))
			return 1;
	return 0;
}
