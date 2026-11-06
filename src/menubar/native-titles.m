#import <AppKit/AppKit.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "appkit-method.h"
#include "native-titles.h"

static int active;
static Method producer;
static IMP original;
static Method source_method;
static IMP source_original;
static NSHashTable *hosts;
static unsigned long blocked, retired, publications;

static id
ivar(id owner, const char *name)
{
	Ivar field;

	field = owner ? class_getInstanceVariable(object_getClass(owner), name) :
	    NULL;
	return field && ivar_getTypeEncoding(field)[0] == '@' ?
	    object_getIvar(owner, field) : nil;
}

static void
perform(id owner, const char *name)
{
	((void (*)(id, SEL))objc_msgSend)(owner, sel_registerName(name));
}

static NSMutableSet *
allhosts(void)
{
	NSMutableSet *result;
	Class manager;
	id owner, bydisplay, main;

	result = [NSMutableSet setWithArray:hosts.allObjects ?: @[]];
	manager = objc_getClass("NSMenuBarWindowManager");
	if (!mak4_appkit_method(manager, "shared", "@16@0:8", 1))
		return result;
	owner = ((id (*)(id, SEL))objc_msgSend)(manager,
	    sel_registerName("shared"));
	bydisplay = ivar(owner, "_windowsByDisplay");
	if ([bydisplay isKindOfClass:NSDictionary.class])
		[result addObjectsFromArray:[bydisplay allValues]];
	main = ivar(owner, "_mainWindow");
	if (main)
		[result addObject:main];
	return result;
}

static void
ensure(id host, SEL selector)
{
	if (active) {
		[hosts addObject:host];
		++blocked;
		return;
	}
	((void (*)(id, SEL))original)(host, selector);
}

static void
sourceids(id owner, SEL selector, uint32_t *ids, id host)
{
	/* AppKit 0x184a7bf7c fills only existing replicant slots. The builder
	 * at 0x184a7c188 passes an uninitialized four-ID array after retirement.
	 * Let AppKit visit the host and build policy as usual.
	 */
	if (active) {
		memset(ids, 0, 4 * sizeof(*ids));
		++publications;
	}
	((void (*)(id, SEL, uint32_t *, id))source_original)(owner, selector,
	    ids, host);
}

void
mak4_native_titles_retire(id host)
{
	id windows;

	[hosts addObject:host];
	windows = ivar(host, "_replicantWindows");
	if ([windows isKindOfClass:NSArray.class])
		retired += [windows count];
	perform(host, "_removeAllReplicants");
}

int
mak4_native_titles_admitted(int producer_may_be_hooked)
{
	Class type;
	Method entry, sources;

	if (active)
		return 1;
	type = objc_getClass("NSMenuBarDisplayWindow");
	entry = producer_may_be_hooked ? class_getInstanceMethod(type,
	    sel_registerName("_ensureReplicantWindows")) :
	    mak4_appkit_method(type, "_ensureReplicantWindows", "v16@0:8", 0);
	sources = producer_may_be_hooked ? class_getInstanceMethod(
	    objc_getClass("NSMenuBarPresentationInstance"),
	    sel_registerName("_replicantWindows:forHostingWindow:")) :
	    mak4_appkit_method(objc_getClass("NSMenuBarPresentationInstance"),
	    "_replicantWindows:forHostingWindow:", "v32@0:8[4I]16@24", 0);
	return entry && !strcmp(method_getTypeEncoding(entry), "v16@0:8") &&
	    sources && !strcmp(method_getTypeEncoding(sources),
	    "v32@0:8[4I]16@24") &&
	    mak4_appkit_method(type, "_removeAllReplicants", "v16@0:8", 0) &&
	    mak4_appkit_method(type, "_reconfigDisplay", "v16@0:8", 0) &&
	    mak4_appkit_method(type, "_applyFrameToReplicants", "v16@0:8", 0) &&
	    mak4_appkit_method(type, "replicantWindows", "@16@0:8", 0) &&
	    mak4_appkit_method(objc_getClass("NSMenuBarImpl"),
	    "layoutAllMenuBarsImmediately:", "v20@0:8B16", 0) &&
	    mak4_appkit_method(objc_getClass("NSMenuBarPresentationInstance"),
	    "menuBarImpl", "@16@0:8", 1) &&
	    mak4_appkit_method(objc_getClass("NSMenuBarWindowManager"), "shared",
	    "@16@0:8", 1);
}

int
mak4_native_titles_start(void)
{
	Method entry;

	if (active)
		return 1;
	if (!mak4_native_titles_admitted(0))
		return 0;
	entry = mak4_appkit_method(objc_getClass("NSMenuBarDisplayWindow"),
	    "_ensureReplicantWindows", "v16@0:8", 0);
	hosts = [NSHashTable weakObjectsHashTable];
	producer = entry;
	original = method_getImplementation(entry);
	source_method = mak4_appkit_method(
	    objc_getClass("NSMenuBarPresentationInstance"),
	    "_replicantWindows:forHostingWindow:", "v32@0:8[4I]16@24", 0);
	source_original = method_getImplementation(source_method);
	active = 1;
	method_setImplementation(entry, (IMP)ensure);
	method_setImplementation(source_method, (IMP)sourceids);
	for (id host in allhosts())
		mak4_native_titles_retire(host);
	return 1;
}

NSUInteger
mak4_native_titles_windows(void)
{
	NSUInteger count = 0;
	id windows;

	for (id host in allhosts()) {
		windows = ivar(host, "_replicantWindows");
		if ([windows isKindOfClass:NSArray.class])
			count += [windows count];
	}
	return count;
}

void
mak4_native_titles_restore(void)
{
	id impl;

	if (!active)
		return;
	active = 0;
	if (producer && method_getImplementation(producer) == (IMP)ensure)
		method_setImplementation(producer, original);
	if (source_method && method_getImplementation(source_method) ==
	    (IMP)sourceids)
		method_setImplementation(source_method, source_original);
	/* Rebuild current menus and displays, then republish their new IDs. */
	for (id host in allhosts()) {
		perform(host, "_reconfigDisplay");
		perform(host, "_ensureReplicantWindows");
		perform(host, "_applyFrameToReplicants");
	}
	impl = ((id (*)(id, SEL))objc_msgSend)(
	    objc_getClass("NSMenuBarPresentationInstance"),
	    sel_registerName("menuBarImpl"));
	((void (*)(id, SEL, BOOL))objc_msgSend)(impl,
	    sel_registerName("layoutAllMenuBarsImmediately:"), YES);
	hosts = nil;
}

int
mak4_native_titles_active(void)
{
	return active;
}

unsigned long
mak4_native_titles_blocked(void)
{
	return blocked;
}

unsigned long
mak4_native_titles_publications(void)
{
	return publications;
}

unsigned long
mak4_native_titles_retired(void)
{
	return retired;
}
