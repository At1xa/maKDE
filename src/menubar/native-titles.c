#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "../objc.h"
#include "appkit-method.h"
#include "native-titles.h"

extern id NSApp;

static int active, remotemode;
static Method producer, remote_items_method, remote_setbar_method;
static IMP original, remote_items_original, remote_setbar_original;
static id hosts; /* an owned weak NSHashTable */
static unsigned long blocked, retired, publications;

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
		if (!mak4_kind(owner, "NSMenuBarWindowManager"))
			return nil;
		bydisplay = ivar(owner, manager, "_windowsByDisplay",
		    "@\"NSMutableDictionary\"");
		if (mak4_kind(bydisplay, "NSDictionary"))
			MSG1(void, result, "addObjectsFromArray:", id,
			    MSG(id, bydisplay, "allValues"));
		if ((main = ivar(owner, manager, "_mainWindow",
		    "@\"NSMenuBarDisplayWindow\"")))
			MSG1(void, result, "addObject:", id, main);
	}
	return MSG(id, result, "allObjects");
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

static Class
itemmanagerclass(void)
{
	Class mbm = objc_getClass("MBMenuBarItemManager");

	if (!mbm) {
		dlopen("/System/Library/PrivateFrameworks/"
		    "MenuBarClientCore.framework/MenuBarClientCore",
		    RTLD_LAZY);
		mbm = objc_getClass("MBMenuBarItemManager");
	}
	return mbm;
}

static Method
agentitemsmethod(void)
{
	Class mbm = itemmanagerclass();
	Method m;

	if (!mbm)
		return NULL;
	m = class_getInstanceMethod(mbm,
	    sel_registerName("setItems:completionHandler:"));
	return m && !strcmp(method_getTypeEncoding(m), "v32@0:8@16@?24") ?
	    m : NULL;
}

static void
setremoteitems(id self, SEL selector, id items, id handler)
{
	if (active) {
		if (mak4_count(items))
			++publications;
		++blocked;
		items = MSG(id, CLS("NSArray"), "array");
	}
	if (remote_items_original)
		((void (*)(id, SEL, id, id))remote_items_original)(self,
		    selector, items, handler);
}

static void
setmainbar(id self, SEL selector)
{
	if (active) {
		++blocked;
		return;
	}
	if (remote_setbar_original)
		((void (*)(id, SEL))remote_setbar_original)(self, selector);
}

static void
hookremoteitems(void)
{
	Method m = agentitemsmethod();

	if (!m || remote_items_method)
		return;
	remote_items_method = m;
	remote_items_original = method_setImplementation(m,
	    (IMP)setremoteitems);
}

static void
unhookremoteitems(void)
{
	if (!remote_items_method ||
	    method_getImplementation(remote_items_method) !=
	    (IMP)setremoteitems)
		return;
	method_setImplementation(remote_items_method, remote_items_original);
	remote_items_method = NULL;
	remote_items_original = NULL;
}

static void
pushmainmenu(void)
{
	id mainmenu = NSApp ? MSG(id, NSApp, "mainMenu") : nil;

	if (mainmenu && mak4_appkit_method(objc_getClass("NSMenu"),
	    "_agent_pushMenuBarItems", "v16@0:8", 0))
		perform(mainmenu, "_agent_pushMenuBarItems");
}

void
mak4_native_titles_retire(id host)
{
	id windows;

	if (mak4_kind(host, "NSRemoteMenuBarImpl")) {
		perform(host, "clearAsMainMenuBar");
		pushmainmenu();
		return;
	}
	if (!mak4_kind(host, "NSMenuBarLocalDisplayWindow"))
		return;
	if (hosts)
		MSG1(void, hosts, "addObject:", id, host);
	windows = MSG(id, host, "replicantWindows");
	if (mak4_kind(windows, "NSArray"))
		retired += mak4_count(windows);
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
remoteadmitted(int producer_may_be_hooked)
{
	Class rmb = objc_getClass("NSRemoteMenuBarImpl");
	Class nsmenu = objc_getClass("NSMenu");
	Method setbar, items;

	if (active && producer_may_be_hooked)
		return remote_items_method && remote_setbar_method &&
		    method_getImplementation(remote_items_method) ==
		    (IMP)setremoteitems &&
		    method_getImplementation(remote_setbar_method) ==
		    (IMP)setmainbar;
	setbar = mak4_appkit_method(rmb, "setAsMainMenuBar", "v16@0:8", 0);
	items = agentitemsmethod();
	return rmb && setbar && items &&
	    mak4_appkit_method(rmb, "clearAsMainMenuBar", "v16@0:8", 0) &&
	    mak4_appkit_method(rmb, "layoutAllMenuBarsImmediately:",
	    "v20@0:8B16", 0) &&
	    mak4_appkit_method(nsmenu, "_agent_pushMenuBarItems",
	    "v16@0:8", 0);
}

static int
localhosts(void)
{
	id impl = menubarimpl(), list = allhosts();
	unsigned long i;

	if (!list || (impl && !mak4_appkit_method(object_getClass(impl),
	    "layoutAllMenuBarsImmediately:", "v20@0:8B16", 0)))
		return 0;
	if (mak4_kind(impl, "NSRemoteMenuBarImpl"))
		return 0;
	for (i = 0; i < mak4_count(list); i++)
		if (!mak4_kind(mak4_at(list, i), "NSMenuBarLocalDisplayWindow"))
			return 0;
	return 1;
}

int
mak4_native_titles_admitted(int producer_may_be_hooked)
{
	Class type = objc_getClass("NSMenuBarLocalDisplayWindow");
	id impl = menubarimpl();

	if (mak4_kind(impl, "NSRemoteMenuBarImpl"))
		return remoteadmitted(producer_may_be_hooked);
	if (active && producer_may_be_hooked)
		return producer &&
		    method_getImplementation(producer) == (IMP)ensure &&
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
	id impl, hostlist;
	unsigned long i;

	if (active)
		return 1;
	if (!mak4_native_titles_admitted(0))
		return 0;
	impl = menubarimpl();
	if (mak4_kind(impl, "NSRemoteMenuBarImpl")) {
		Method m = remote_setbar_method;

		if (!m) {
			m = mak4_appkit_method(
			    objc_getClass("NSRemoteMenuBarImpl"),
			    "setAsMainMenuBar", "v16@0:8", 0);
			if (!m)
				return 0;
			if (!agentitemsmethod())
				return 0;
			remote_setbar_method = m;
			remote_setbar_original = method_setImplementation(m,
			    (IMP)setmainbar);
		} else if (!agentitemsmethod())
			return 0;
		remotemode = 1;
		active = 1;
		hookremoteitems();
		perform(impl, "clearAsMainMenuBar");
		pushmainmenu();
		return 1;
	}
	entry = mak4_appkit_method(objc_getClass("NSMenuBarLocalDisplayWindow"),
	    "_ensureReplicantWindows", "v16@0:8", 0);
	hosts = MSG(id, MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"),
	    "retain");
	producer = entry;
	original = method_getImplementation(entry);
	remotemode = 0;
	active = 1;
	method_setImplementation(entry, (IMP)ensure);
	hookremoteitems();
	hostlist = allhosts();
	for (i = 0; i < mak4_count(hostlist); i++)
		mak4_native_titles_retire(mak4_at(hostlist, i));
	pushmainmenu();
	return 1;
}

unsigned long
mak4_native_titles_windows(void)
{
	unsigned long total = 0, i;
	id hostlist;
	id windows;

	if (remotemode)
		return 0;
	hostlist = allhosts();
	for (i = 0; i < mak4_count(hostlist); i++) {
		if (!mak4_kind(mak4_at(hostlist, i), "NSMenuBarLocalDisplayWindow"))
			continue;
		windows = MSG(id, mak4_at(hostlist, i), "replicantWindows");
		if (mak4_kind(windows, "NSArray"))
			total += mak4_count(windows);
	}
	return total;
}

void
mak4_native_titles_restore(void)
{
	id impl, hostlist, host;
	unsigned long i;
	int wasremote;

	if (!active)
		return;
	wasremote = remotemode;
	active = 0;
	remotemode = 0;
	unhookremoteitems();
	if (wasremote) {
		if (remote_setbar_method &&
		    method_getImplementation(remote_setbar_method) ==
		    (IMP)setmainbar) {
			method_setImplementation(remote_setbar_method,
			    remote_setbar_original);
			remote_setbar_method = NULL;
			remote_setbar_original = NULL;
		}
		pushmainmenu();
		impl = menubarimpl();
		if (NSApp && MSG(BOOL, NSApp, "isActive") &&
		    mak4_kind(impl, "NSRemoteMenuBarImpl")) {
			perform(impl, "setAsMainMenuBar");
			MSG1(void, impl, "layoutAllMenuBarsImmediately:",
			    BOOL, YES);
		}
		return;
	}
	if (producer && method_getImplementation(producer) == (IMP)ensure)
		method_setImplementation(producer, original);
	/* Rebuild current menus and displays, then republish their new IDs. */
	hostlist = allhosts();
	for (i = 0; i < mak4_count(hostlist); i++) {
		host = mak4_at(hostlist, i);
		if (!mak4_kind(host, "NSMenuBarLocalDisplayWindow"))
			continue;
		perform(host, "_reconfigDisplay");
		perform(host, "_ensureReplicantWindows");
		perform(host, "_applyFrameToReplicants");
	}
	pushmainmenu();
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
	return publications;
}

unsigned long
mak4_native_titles_retired(void)
{
	return retired;
}
