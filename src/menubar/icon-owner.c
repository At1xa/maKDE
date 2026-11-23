#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "icon-owner.h"
#include "status-contract.h"

static id owners;	/* owned NSMapTable: NSNumber -> weak item */
static id observer;
static void (*listener)(void);
static unsigned generation;

void
mak4_icon_owner_watch(void (*changed)(void))
{
	id center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	unsigned current;

	if (listener == changed)
		return;
	current = ++generation;
	if (observer) {
		MSG1(void, center, "removeObserver:", id, observer);
		mak4_assign(&observer, 0);
	}
	if (!(listener = changed))
		return;
	mak4_assign(&observer, MSG4(id, center, "addObserverForName:object:queue:usingBlock:",
	    id, STR("org.mak4.status-items.changed"), id, 0, id,
	    MSG(id, CLS("NSOperationQueue"), "mainQueue"), void (^)(id), ^(id note) {
		(void)note;
		if (current == generation && listener)
			listener();
	}));
}

static id
find(id all, const char *autosave)
{
	Class replicant = objc_getClass("NSStatusItemReplicant");
	id item, name, wanted;
	unsigned long i, n = mak4_count(all);

	if (!autosave)
		return 0;
	wanted = STR(autosave);
	for (i = 0; i < n; i++) {
		item = mak4_at(all, i);
		name = MSG(id, item, "autosaveName");
		if (!MSG1(BOOL, item, "isKindOfClass:", Class, replicant) && name &&
		    MSG1(BOOL, name, "isEqualToString:", id, wanted))
			return item;
	}
	return 0;
}

id mak4_icon_owner_find(const char *autosave) { return find(mak4_status_native_items(), autosave); }

static id key(unsigned kind) { return MSG1(id, CLS("NSNumber"), "numberWithUnsignedInt:", unsigned, kind); }

id mak4_icon_owner_get(unsigned kind) { return owners ? MSG1(id, owners, "objectForKey:", id, key(kind)) : 0; }

void
mak4_icon_owner_set(unsigned kind, id item)
{
	if (!owners)
		mak4_assign(&owners, MSG(id, CLS("NSMapTable"), "strongToWeakObjectsMapTable"));
	if (item)
		MSG2(void, owners, "setObject:forKey:", id, item, id, key(kind));
	else
		MSG1(void, owners, "removeObjectForKey:", id, key(kind));
}

void
mak4_icon_owner_clear(void)
{
	mak4_icon_owner_watch(NULL);
	mak4_assign(&owners, 0);
}

static id
hosting(id view, unsigned depth)
{
	id subviews, found;
	unsigned long i, n;

	if (!view)
		return 0;
	if (strstr(object_getClassName(view), "NSHostingView"))
		return view;
	if (depth >= 4)
		return 0;
	subviews = MSG(id, view, "subviews");
	for (i = 0, n = mak4_count(subviews); i < n; i++)
		if ((found = hosting(mak4_at(subviews, i), depth + 1)))
			return found;
	return 0;
}

id
mak4_icon_owner_host(id item)
{
	id view = MSG(id, item, "view"), found;

	if (!view)
		view = MSG(id, item, "button");
	if ((found = hosting(view, 0)))
		return found;
	for (; view; view = MSG(id, view, "superview"))
		if (!strcmp(class_getName(MSG(Class, view, "class")), "NSStatusBarContentView"))
			return hosting(view, 0);
	return 0;
}

int
mak4_icon_owner_attached(unsigned kind, id overlay)
{
	id item = mak4_icon_owner_get(kind), window, identifier, flag;

	if (!item || !overlay || MSG(id, item, "view") != overlay)
		return 0;
	if (!(window = MSG(id, overlay, "window"))) {
		flag = objc_getAssociatedObject(overlay, sel_registerName("mak4WindowlessTray"));
		return flag && MSG(BOOL, flag, "boolValue");
	}
	identifier = MSG(id, window, "identifier");
	return window == MSG(id, item, "_window") ||
	    (identifier && MSG1(BOOL, identifier, "isEqualToString:", id, STR("mak4.status-preview")));
}

double
mak4_icon_owner_scale(unsigned kind)
{
	id item = mak4_icon_owner_get(kind), window = item ? MSG(id, item, "_window") : 0;
	double scale = window ? MSG(CGFloat, window, "backingScaleFactor") : 0;

	if (!(scale > 0))
		scale = MSG(CGFloat, MSG(id, CLS("NSScreen"), "mainScreen"), "backingScaleFactor");
	return scale > 0 ? scale : 1;
}

int
mak4_icon_owner_applied(unsigned kind, id overlay, const char *autosave)
{
	id inventory = mak4_status_native_items(), native;

	if (!inventory)
		return 0;
	native = find(inventory, autosave);
	return !native || (native == mak4_icon_owner_get(kind) &&
	    mak4_icon_owner_attached(kind, overlay));
}
