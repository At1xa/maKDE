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
static NSHashTable *hosts;
static unsigned long blocked, retired;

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
	Method entry;

	if (active)
		return 1;
	type = objc_getClass("NSMenuBarDisplayWindow");
	entry = producer_may_be_hooked ? class_getInstanceMethod(type,
	    sel_registerName("_ensureReplicantWindows")) :
	    mak4_appkit_method(type, "_ensureReplicantWindows", "v16@0:8", 0);
	return entry && !strcmp(method_getTypeEncoding(entry), "v16@0:8") &&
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
	active = 1;
	method_setImplementation(entry, (IMP)ensure);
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
mak4_native_titles_retired(void)
{
	return retired;
}
