#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "appkit-method.h"
#include "native-titles.h"

static int active;
static Method producer;
static IMP original;
static Method source_method;
static IMP source_original;
static id hosts; /* an owned weak NSHashTable */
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
		bydisplay = ivar(owner, "_windowsByDisplay");
		if (kind(bydisplay, "NSDictionary"))
			MSG1(void, result, "addObjectsFromArray:", id,
			    MSG(id, bydisplay, "allValues"));
		if ((main = ivar(owner, "_mainWindow")))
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

	if (hosts)
		MSG1(void, hosts, "addObject:", id, host);
	windows = ivar(host, "_replicantWindows");
	if (kind(windows, "NSArray"))
		retired += count(windows);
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
	id hostlist;
	unsigned long i;

	if (active)
		return 1;
	if (!mak4_native_titles_admitted(0))
		return 0;
	entry = mak4_appkit_method(objc_getClass("NSMenuBarDisplayWindow"),
	    "_ensureReplicantWindows", "v16@0:8", 0);
	hosts = MSG(id, MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"),
	    "retain");
	producer = entry;
	original = method_getImplementation(entry);
	source_method = mak4_appkit_method(
	    objc_getClass("NSMenuBarPresentationInstance"),
	    "_replicantWindows:forHostingWindow:", "v32@0:8[4I]16@24", 0);
	source_original = method_getImplementation(source_method);
	active = 1;
	method_setImplementation(entry, (IMP)ensure);
	method_setImplementation(source_method, (IMP)sourceids);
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
		windows = ivar(at(hostlist, i), "_replicantWindows");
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
	if (source_method && method_getImplementation(source_method) ==
	    (IMP)sourceids)
		method_setImplementation(source_method, source_original);
	/* Rebuild current menus and displays, then republish their new IDs. */
	hostlist = allhosts();
	for (i = 0; i < count(hostlist); i++) {
		host = at(hostlist, i);
		perform(host, "_reconfigDisplay");
		perform(host, "_ensureReplicantWindows");
		perform(host, "_applyFrameToReplicants");
	}
	impl = ((id (*)(id, SEL))objc_msgSend)(
	    (id)objc_getClass("NSMenuBarPresentationInstance"),
	    sel_registerName("menuBarImpl"));
	((void (*)(id, SEL, BOOL))objc_msgSend)(impl,
	    sel_registerName("layoutAllMenuBarsImmediately:"), YES);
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
	return publications;
}

unsigned long
mak4_native_titles_retired(void)
{
	return retired;
}
