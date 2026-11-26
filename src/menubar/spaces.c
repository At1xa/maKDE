#include <CoreFoundation/CoreFoundation.h>
#include <ColorSync/ColorSync.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../objc.h"
#include "skylight-build.h"
#include "spaces.h"

typedef int (*Height)(uint32_t, int32_t *);
typedef CFArrayRef (*Copy)(uint32_t);
typedef uint32_t (*Connection)(void);
typedef void (*Assign)(uint32_t, CFArrayRef, CFArrayRef);
typedef CFTypeRef (*Transaction)(uint32_t);
typedef void (*SetTags)(CFTypeRef, uint32_t, const uint64_t *, int32_t,
    int32_t);
typedef uint32_t (*Commit)(CFTypeRef, int32_t);

enum {
	TRIVIAL_LAYER_TREE_TAG = 63,
};

static void *skylight(const char *name) { void *p = dlsym(RTLD_DEFAULT, name); return mak4_skylight_build(p) ? p : NULL; }
static int same(id a, id b) { return a && MSG1(BOOL, a, "isEqual:", id, b); }
static int integer(id value) { return value ? MSG(int, value, "intValue") : 0; }
static uint64_t id64(id d) { return d ? MSG(unsigned long long, mak4_get(d, "id64"), "unsignedLongLongValue") : 0; }

int
mak4_native_menubar_height(uint32_t display)
{
	static Height getter;
	static int looked;
	int32_t height = 0;

	if (!looked) { getter = (Height)skylight("SLSGetDisplayMenubarHeight"); looked = 1; }
	return getter && getter(display, &height) == 0 && height > 0 ? height : -1;
}

id
mak4_native_managed_displays(void)
{
	static Copy copy;
	static Connection connection;
	static int looked;
	CFArrayRef result;

	if (!looked) {
		copy = (Copy)skylight("SLSCopyManagedDisplaySpaces");
		connection = (Connection)skylight("SLSMainConnectionID");
		looked = 1;
	}
	if (!copy || !connection || !(result = copy(connection()))) return 0;
	MSG(id, (id)result, "autorelease");
	return mak4_kind((id)result, "NSArray") ? (id)result : 0;
}

/* The display's UUID string, autoreleased, or 0. */
static id
identifier(uint32_t display)
{
	CFUUIDRef uuid = CGDisplayCreateUUIDFromDisplayID(display);
	CFStringRef text = uuid ? CFUUIDCreateString(NULL, uuid) : NULL;

	if (uuid) CFRelease(uuid);
	return text ? MSG(id, (id)text, "autorelease") : 0;
}

static int
matches(id displays, id entry, id name)
{
	id entryname = mak4_get(entry, "Display Identifier");
	return same(entryname, name) || (mak4_count(displays) == 1 && same(entryname, STR("Main")));
}

id
mak4_native_display_space(id displays, uint32_t display)
{
	id name = identifier(display), entry, current;

	if (!name) return 0;
	for (unsigned long i = 0; i < mak4_count(displays); i++) {
		entry = mak4_at(displays, i);
		if (!mak4_kind(entry, "NSDictionary") || !matches(displays, entry, name)) continue;
		current = mak4_get(entry, "Current Space");
		return mak4_kind(current, "NSDictionary") ? current : 0;
	}
	return 0;
}

int
mak4_native_fullscreen(uint32_t display)
{
	id c = CLS("NSMenuUtils");
	SEL s = sel_registerName("isDisplayFullScreen:");
	Method m = c ? class_getClassMethod((Class)c, s) : NULL;
	return m && !strcmp(method_getTypeEncoding(m), "B20@0:8I16") &&
	    ((BOOL (*)(id, SEL, uint32_t))objc_msgSend)(c, s, display);
}

uint64_t
mak4_native_space(void)
{
	id c = CLS("NSMenuUtils");
	SEL s = sel_registerName("activeSpaceOnDisplay:");
	Method m = c ? class_getClassMethod((Class)c, s) : NULL;
	return m && !strcmp(method_getTypeEncoding(m), "Q24@0:8^I16") ?
	    ((uint64_t (*)(id, SEL, uint32_t *))objc_msgSend)(c, s, NULL) : 0;
}

uint64_t
mak4_native_fullscreen_space(id screen, const char *name)
{
	id c = CLS("_NSFullScreenSpace"), instance;
	SEL s = sel_registerName("visibleFullScreenSpaceOnScreen:"), tile = sel_registerName(name);
	Method m = c ? class_getClassMethod((Class)c, s) : NULL, getter;

	if (!m || strcmp(method_getTypeEncoding(m), "@24@0:8@16")) return 0;
	instance = ((id (*)(id, SEL, id))objc_msgSend)(c, s, screen);
	getter = instance ? class_getInstanceMethod(object_getClass(instance), tile) : NULL;
	return getter && !strcmp(method_getTypeEncoding(getter), "Q16@0:8") ?
	    ((uint64_t (*)(id, SEL))objc_msgSend)(instance, tile) : 0;
}

uint32_t
mak4_screen_display(id screen)
{
	id number = mak4_get(MSG(id, screen, "deviceDescription"), "NSScreenNumber");
	return number ? MSG(unsigned int, number, "unsignedIntValue") : 0;
}

size_t
mak4_space_targets(id topology, struct mak4_space_target *targets, size_t capacity)
{
	id screens = MSG(id, CLS("NSScreen"), "screens"), screen, name, entry, spaces, space, wall;
	uint64_t parent, output;
	uint32_t display;
	size_t n = 0;

	if (!topology) topology = mak4_native_managed_displays();
	for (unsigned long s = 0; s < mak4_count(screens); s++) {
		screen = mak4_at(screens, s);
		display = mak4_screen_display(screen);
		name = identifier(display);
		for (unsigned long e = 0; e < mak4_count(topology); e++) {
			entry = mak4_at(topology, e);
			if (!matches(topology, entry, name)) continue;
			spaces = mak4_get(entry, "Spaces");
			for (unsigned long k = 0; k < mak4_count(spaces); k++) {
				space = mak4_at(spaces, k);
				int type = integer(mak4_get(space, "type"));
				parent = output = id64(space);
				if (type == 4) {
					wall = mak4_get(space, "WallSpace");
					if (integer(mak4_get(wall, "type")) != 6) continue;
					output = id64(wall);
				} else if (type != 0)
					continue;
				if (!parent || !output) continue;
				if (n < capacity)
					targets[n] = (struct mak4_space_target){
					    screen, MSG(CGRect, screen, "frame"),
					    display, parent, output, type == 4};
				n++;
			}
		}
	}
	return n;
}

int
mak4_space_current(const struct mak4_space_target *target, id topology)
{
	if (!target->space) return 1;
	if (!topology) topology = mak4_native_managed_displays();
	return id64(mak4_native_display_space(topology, target->display)) == target->parent;
}

void mak4_space_key(const struct mak4_space_target *target, char *key) { snprintf(key, 48, "%" PRIu32 ":%" PRIu64, target->display, target->space); }

int
mak4_space_targets_equal(const struct mak4_space_target *a, size_t na, const struct mak4_space_target *b, size_t nb)
{
	if (na != nb) return 0;
	for (size_t i = 0; i < na; i++)
		if (a[i].display != b[i].display || a[i].space != b[i].space) return 0;
	return 1;
}

static const void *binding_key(void) { return sel_registerName("mak4OwnedMenuSpace"); }
static uint64_t number(id dictionary, CFStringRef key) { return MSG(unsigned long long, mak4_get_key(dictionary, key), "unsignedLongLongValue"); }

void
mak4_space_binding(id window, struct mak4_space_target *target)
{
	id value = objc_getAssociatedObject(window, binding_key());
	*target = (struct mak4_space_target){
	    mak4_get(value, "screen"), CGRectZero,
	    (uint32_t)number(value, CFSTR("display")),
	    number(value, CFSTR("parent")), number(value, CFSTR("space")),
	    (int)number(value, CFSTR("fullscreen"))};
}

static void
store(id dictionary, const char *key, uint64_t value)
{
	mak4_put(dictionary, key, MSG1(id, CLS("NSNumber"), "numberWithUnsignedLongLong:", unsigned long long, value));
}

static CFArrayRef
single_i64_array(int64_t v)
{
	CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt64Type, &v);
	CFArrayRef a = CFArrayCreate(NULL, (const void **)&n, 1, &kCFTypeArrayCallBacks);
	CFRelease(n);
	return a;
}

static void
move_space(Assign fn, uint32_t cid, CFArrayRef windows, uint64_t space)
{
	CFArrayRef spaces = single_i64_array((int64_t)space);
	fn(cid, windows, spaces);
	CFRelease(spaces);
}

static void
prevent_flattening(Transaction create, SetTags set_tags, Commit commit,
    uint32_t cid, uint32_t wid)
{
	uint64_t tag = (uint64_t)1 << TRIVIAL_LAYER_TREE_TAG;
	CFTypeRef txn;

	if (!wid || !(txn = create(cid)))
		return;
	set_tags(txn, wid, &tag, 64, 0);
	commit(txn, 1);
	CFRelease(txn);
}

int
mak4_space_bind(id window, const struct mak4_space_target *target)
{
	static Connection connection;
	static Assign add, remove;
	static Transaction create;
	static SetTags set_tags;
	static Commit commit;
	static int looked;
	struct mak4_space_target previous;
	CFArrayRef windows;
	long wid;
	uint32_t cid;
	id value;

	if (!looked) {
		connection = (Connection)skylight("SLSMainConnectionID");
		add = (Assign)skylight("SLSAddWindowsToSpaces");
		remove = (Assign)skylight("SLSRemoveWindowsFromSpaces");
		create = (Transaction)skylight("SLSTransactionCreate");
		set_tags = (SetTags)skylight("SLSTransactionSetWindowTags");
		commit = (Commit)skylight("SLSTransactionCommit");
		looked = 1;
	}
	if (!window || !target->screen || !target->space || !connection ||
	    !add || !remove || !create || !set_tags || !commit)
		return 0;
	mak4_space_binding(window, &previous);
	if (previous.space != target->space || previous.display != target->display) {
		MSG1(void, window, "orderOut:", id, 0);
		/* Managed takes precedence over Stationary in AppKit. */
		MSG1(void, window, "setCollectionBehavior:", unsigned long, (1UL << 4) | (1UL << 6));
		wid = MSG(long, window, "windowNumber");
		windows = single_i64_array(wid);
		cid = connection();
		move_space(add, cid, windows, target->space);
		if (previous.space && previous.space != target->space)
			move_space(remove, cid, windows, previous.space);
		CFRelease(windows);
		/* Prevent Mission Control flattening of backdrop panels. */
		if (wid > 0)
			prevent_flattening(create, set_tags, commit, cid,
			    (uint32_t)wid);
	}
	if (previous.space == target->space && previous.display == target->display &&
	    previous.screen == target->screen && previous.parent == target->parent &&
	    previous.fullscreen == target->fullscreen)
		return 1;
	value = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(value, "screen", target->screen);
	store(value, "display", target->display);
	store(value, "parent", target->parent);
	store(value, "space", target->space);
	store(value, "fullscreen", target->fullscreen);
	objc_setAssociatedObject(window, binding_key(), value, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	return 1;
}
