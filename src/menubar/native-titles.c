#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "../objc.h"
#include "appkit-method.h"
#include "native-titles.h"

static int active;
static Method producer;
static IMP original;
static id hosts; /* an owned weak NSHashTable */
static unsigned long blocked, retired;

static id
ivar(id owner, Class type, const char *name, const char *encoding)
{
	Ivar field = class_getInstanceVariable(type, name);

	return owner && field && !strcmp(ivar_getTypeEncoding(field), encoding) ?
	    object_getIvar(owner, field) : nil;
}

static void
perform(id owner, const char *name)
{
	((void (*)(id, SEL))objc_msgSend)(owner, sel_registerName(name));
}

static int
kind(id object, const char *name)
{
	return object && MSG1(BOOL, object, "isKindOfClass:", id, CLS(name));
}

/* An autoreleased array of every display host, live or remembered. */
static id
allhosts(void)
{
	id result, owner, bydisplay, main;
	Class manager;

	result = MSG(id, CLS("NSMutableSet"), "set");
	if (hosts)
		MSG1(void, result, "addObjectsFromArray:", id,
		    MSG(id, hosts, "allObjects"));
	manager = objc_getClass("NSMenuBarWindowManager");
	if (mak4_appkit_method(manager, "shared", "@16@0:8", 1)) {
		owner = MSG(id, manager, "shared");
		if (!kind(owner, "NSMenuBarWindowManager"))
			return nil;
		bydisplay = ivar(owner, manager, "_windowsByDisplay",
		    "@\"NSMutableDictionary\"");
		if (kind(bydisplay, "NSDictionary"))
			MSG1(void, result, "addObjectsFromArray:", id,
			    MSG(id, bydisplay, "allValues"));
		if ((main = ivar(owner, manager, "_mainWindow",
		    "@\"NSMenuBarDisplayWindow\"")))
			MSG1(void, result, "addObject:", id, main);
	}
	return MSG(id, result, "allObjects");
}

static unsigned long
count(id array)
{
	return MSG(unsigned long, array, "count");
}

static id
at(id array, unsigned long i)
{
	return MSG1(id, array, "objectAtIndex:", unsigned long, i);
}

static void
ensure(id host, SEL selector)
{
	if (active) {
		MSG1(void, hosts, "addObject:", id, host);
		++blocked;
		return;
	}
	((void (*)(id, SEL))original)(host, selector);
}

void
mak4_native_titles_retire(id host)
{
	id windows;

	if (!kind(host, "NSMenuBarLocalDisplayWindow"))
		return;
	if (hosts)
		MSG1(void, hosts, "addObject:", id, host);
	windows = MSG(id, host, "replicantWindows");
	if (kind(windows, "NSArray"))
		retired += count(windows);
	perform(host, "_removeAllReplicants");
}

static id
menubarimpl(void)
{
	Class presentation = objc_getClass("NSMenuBarPresentationInstance");

	return mak4_appkit_method(presentation, "menuBarImpl", "@16@0:8", 1) ?
	    MSG(id, presentation, "menuBarImpl") : nil;
}

static int
localhosts(void)
{
	id impl = menubarimpl(), list = allhosts();
	unsigned long i;

	if (!list || (impl && !mak4_appkit_method(object_getClass(impl),
	    "layoutAllMenuBarsImmediately:", "v20@0:8B16", 0)))
		return 0;
	if (kind(impl, "NSRemoteMenuBarImpl"))
		return 0;
	for (i = 0; i < count(list); i++)
		if (!kind(at(list, i), "NSMenuBarLocalDisplayWindow"))
			return 0;
	return 1;
}

int
mak4_native_titles_admitted(int producer_may_be_hooked)
{
	Class type = objc_getClass("NSMenuBarLocalDisplayWindow");

	if (active && producer_may_be_hooked)
		return method_getImplementation(producer) == (IMP)ensure &&
		    localhosts();
	/* Local presentationSettings starts with four zero IDs and fills
	 * only the slots for existing replicants. */
	return mak4_appkit_method(type, "_ensureReplicantWindows", "v16@0:8", 0) &&
	    mak4_appkit_method(type, "_removeAllReplicants", "v16@0:8", 0) &&
	    mak4_appkit_method(type, "_reconfigDisplay", "v16@0:8", 0) &&
	    mak4_appkit_method(type, "_applyFrameToReplicants", "v16@0:8", 0) &&
	    mak4_appkit_method(type, "replicantWindows", "@16@0:8", 0) &&
	    mak4_appkit_method(type, "presentationSettings", "@16@0:8", 0) &&
	    mak4_appkit_method(objc_getClass("NSMenuBarPresentationInstance"),
	    "menuBarImpl", "@16@0:8", 1) &&
	    mak4_appkit_method(objc_getClass("NSMenuBarWindowManager"), "shared",
	    "@16@0:8", 1) && localhosts();
}

int
mak4_native_titles_start(void)
{
	Method entry;
	id hostlist;
	unsigned long i;

	if (active)
		return 1;
	if (!mak4_native_titles_admitted(0))
		return 0;
	entry = mak4_appkit_method(objc_getClass("NSMenuBarLocalDisplayWindow"),
	    "_ensureReplicantWindows", "v16@0:8", 0);
	hosts = MSG(id, MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"),
	    "retain");
	producer = entry;
	original = method_getImplementation(entry);
	active = 1;
	method_setImplementation(entry, (IMP)ensure);
	hostlist = allhosts();
	for (i = 0; i < count(hostlist); i++)
		mak4_native_titles_retire(at(hostlist, i));
	return 1;
}

unsigned long
mak4_native_titles_windows(void)
{
	unsigned long total = 0, i;
	id hostlist = allhosts(), windows;

	for (i = 0; i < count(hostlist); i++) {
		if (!kind(at(hostlist, i), "NSMenuBarLocalDisplayWindow"))
			continue;
		windows = MSG(id, at(hostlist, i), "replicantWindows");
		if (kind(windows, "NSArray"))
			total += count(windows);
	}
	return total;
}

void
mak4_native_titles_restore(void)
{
	id impl, hostlist, host;
	unsigned long i;

	if (!active)
		return;
	active = 0;
	if (producer && method_getImplementation(producer) == (IMP)ensure)
		method_setImplementation(producer, original);
	/* Rebuild current menus and displays, then republish their new IDs. */
	hostlist = allhosts();
	for (i = 0; i < count(hostlist); i++) {
		host = at(hostlist, i);
		if (!kind(host, "NSMenuBarLocalDisplayWindow"))
			continue;
		perform(host, "_reconfigDisplay");
		perform(host, "_ensureReplicantWindows");
		perform(host, "_applyFrameToReplicants");
	}
	impl = menubarimpl();
	if (mak4_appkit_method(object_getClass(impl),
	    "layoutAllMenuBarsImmediately:", "v20@0:8B16", 0))
		MSG1(void, impl, "layoutAllMenuBarsImmediately:", BOOL, YES);
	MSG(void, hosts, "release");
	hosts = 0;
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
	return 0;
}

unsigned long
mak4_native_titles_retired(void)
{
	return retired;
}
