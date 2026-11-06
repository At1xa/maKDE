#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "../objc.h"
#include "popup-menu.h"
#include "weak-ivar.h"

/* The popup owns every object here. */
struct State {
	id source, display;
	id items; /* NSMapTable from shown to original items */
	id children, observers;
	id *self; /* weak, for the observers' blocks */
	BOOL synchronizing;
};

struct Binding {
	const char *name;
	IMP implementation;
	const char *types;
};

typedef id (*Allocate)(struct objc_super *, SEL, void *);

extern id NSMallocException, NSMenuDidAddItemNotification;
extern id NSMenuDidRemoveItemNotification, NSMenuDidChangeItemNotification;

static Class delegateclass, displayclass;
static ptrdiff_t stateoffset, owneroffset;
static unsigned long live;

static id create(id source, id snapshot);
static void synchronize(id popup);

static struct State *
state(id popup)
{
	return (struct State *)((char *)popup + stateoffset);
}

static id
owner(id menu)
{
	return (id)mak4_weak_ivar_load(menu, owneroffset);
}

static void
assign(id *field, id value)
{
	if (value)
		CFRetain(value);
	if (*field)
		CFRelease(*field);
	*field = value;
}

static unsigned long
count(id array)
{
	return array ? MSG(unsigned long, array, "count") : 0;
}

static id
at(id array, unsigned long i)
{
	return MSG1(id, array, "objectAtIndex:", unsigned long, i);
}

static id
mapped(id popup, id item)
{
	return MSG1(id, state(popup)->items, "objectForKey:", id, item);
}

static void
map(id popup, id item, id original)
{
	MSG2(void, state(popup)->items, "setObject:forKey:", id, original, id,
	    item);
}

static void
fail(const char *reason)
{
	MSG(void, MSG3(id, CLS("NSException"),
	    "exceptionWithName:reason:userInfo:", id, NSMallocException, id,
	    STR(reason), id, 0), "raise");
}

/* Resets the flag while an exception unwinds too (-fexceptions). */
static void
unsync(BOOL **flag)
{
	**flag = NO;
}

/* Keeps the popup alive to the end of the scope, exceptions included. */
static void
drop(id *object)
{
	CFRelease(*object);
}

#define HOLD(o) id hold __attribute__((cleanup(drop))) = (id)CFRetain(o)

#define SYNCHRONIZING(s) \
    BOOL *guard __attribute__((cleanup(unsync))) = &(s)->synchronizing; \
    *guard = YES

static id
allocdelegate(id type, SEL selector, void *zone)
{
	struct objc_super super = {type,
	    object_getClass((id)objc_getClass("NSObject"))};
	id object;

	object = ((Allocate)objc_msgSendSuper)(&super, selector, zone);
	if (object)
		live++;
	return object;
}

static id
allocdisplay(id type, SEL selector, void *zone)
{
	struct objc_super super = {type,
	    object_getClass((id)objc_getClass("NSMenu"))};
	id object;

	object = ((Allocate)objc_msgSendSuper)(&super, selector, zone);
	if (object)
		live++;
	return object;
}

/* Owner callbacks may release the session while using its state. */
static void
invoke(id popup, SEL selector, id sender)
{
	id original, menu;
	long index;

	(void)selector;
	HOLD(popup);

	original = mapped(popup, sender);
	menu = original ? MSG(id, original, "menu") : 0;
	if (original && MSG(BOOL, original, "isEnabled") &&
	    !MSG(BOOL, original, "isHidden") && menu) {
		index = MSG1(long, menu, "indexOfItem:", id, original);
		if (index >= 0)
			MSG1(void, menu, "performActionForItemAtIndex:", long,
			    index);
	}
}

static void
perform(id menu, SEL selector, long index)
{
	struct objc_super super = {menu, objc_getClass("NSMenu")};
	id popup, item;

	item = index >= 0 && index < MSG(long, menu, "numberOfItems") ?
	    MSG1(id, menu, "itemAtIndex:", long, index) : 0;
	popup = owner(menu);
	if (!item || !popup)
		return;
	if (mapped(popup, item))
		invoke(popup, NULL, item);
	else
		((void (*)(struct objc_super *, SEL, long))objc_msgSendSuper)(
		    &super, selector, index);
}

static void
destroydisplay(id menu, SEL selector)
{
	struct objc_super super = {menu, objc_getClass("NSMenu")};

	mak4_weak_ivar_store(menu, owneroffset, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void
destroydelegate(id popup, SEL selector)
{
	struct objc_super super = {popup, objc_getClass("NSObject")};
	struct State *s = state(popup);
	id center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	unsigned long i;

	for (i = 0; i < count(s->observers); i++)
		MSG1(void, center, "removeObserver:", id, at(s->observers, i));
	assign(&s->observers, 0);
	if (s->self) {
		objc_storeWeak(s->self, 0);
		free(s->self);
		s->self = NULL;
	}
	if (s->display) {
		MSG1(void, s->display, "setDelegate:", id, 0);
		mak4_weak_ivar_store(s->display, owneroffset, NULL);
	}
	assign(&s->children, 0);
	assign(&s->items, 0);
	assign(&s->display, 0);
	assign(&s->source, 0);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void
target(id popup, id item, id original)
{
	MSG1(void, item, "setTarget:", id, popup);
	MSG1(void, item, "setAction:", SEL, MSG(SEL, original, "action") ?
	    sel_registerName("invoke:") : NULL);
}

static void
adopt(id popup, id item, id source)
{
	id snapshot = MSG(id, source, "copy"), child;

	child = create(source, snapshot);
	CFRelease(snapshot);
	if (!child)
		fail("Cannot create popup submenu");
	MSG1(void, item, "setSubmenu:", id, state(child)->display);
	MSG1(void, state(popup)->children, "addObject:", id, child);
	CFRelease(child);
}

static void
wire(id popup, id item, id original)
{
	id submenu = MSG(id, original, "submenu"), child;

	map(popup, item, original);
	target(popup, item, original);
	if (submenu && MSG(id, item, "submenu")) {
		child = create(submenu, MSG(id, item, "submenu"));
		if (!child)
			fail("Cannot create popup submenu");
		MSG1(void, item, "setSubmenu:", id, state(child)->display);
		MSG1(void, state(popup)->children, "addObject:", id, child);
		CFRelease(child);
	}
}

enum { OBJECT, INTEGER, FLAG };

/* The item attributes a shown copy follows. */
static const struct {
	const char *getter, *setter;
	int type;
} copied[] = {
	{"title", "setTitle:", OBJECT},
	{"attributedTitle", "setAttributedTitle:", OBJECT},
	{"image", "setImage:", OBJECT},
	{"state", "setState:", INTEGER},
	{"isEnabled", "setEnabled:", FLAG},
	{"isHidden", "setHidden:", FLAG},
	{"keyEquivalent", "setKeyEquivalent:", OBJECT},
	{"keyEquivalentModifierMask", "setKeyEquivalentModifierMask:", INTEGER},
	{"isAlternate", "setAlternate:", FLAG},
	{"indentationLevel", "setIndentationLevel:", INTEGER},
	{"allowsKeyEquivalentWhenHidden", "setAllowsKeyEquivalentWhenHidden:",
	    FLAG},
	{"allowsAutomaticKeyEquivalentLocalization",
	    "setAllowsAutomaticKeyEquivalentLocalization:", FLAG},
	{"allowsAutomaticKeyEquivalentMirroring",
	    "setAllowsAutomaticKeyEquivalentMirroring:", FLAG},
	{"badge", "setBadge:", OBJECT},
	{"toolTip", "setToolTip:", OBJECT},
	{"tag", "setTag:", INTEGER},
	{"representedObject", "setRepresentedObject:", OBJECT},
	{"onStateImage", "setOnStateImage:", OBJECT},
	{"offStateImage", "setOffStateImage:", OBJECT},
	{"mixedStateImage", "setMixedStateImage:", OBJECT},
};

static void
attributes(id popup, id original, id item)
{
	struct State *s = state(popup);
	SEL get, set;
	id child, submenu, shown, mappedsource = 0;
	unsigned long i;

	for (i = 0; i < sizeof(copied) / sizeof(*copied); i++) {
		get = sel_registerName(copied[i].getter);
		set = sel_registerName(copied[i].setter);
		/* Newer attributes exist only on newer AppKit. */
		if (!MSG1(BOOL, item, "respondsToSelector:", SEL, set))
			continue;
		if (copied[i].type == OBJECT)
			((void (*)(id, SEL, id))objc_msgSend)(item, set,
			    ((id (*)(id, SEL))objc_msgSend)(original, get));
		else if (copied[i].type == INTEGER)
			((void (*)(id, SEL, long))objc_msgSend)(item, set,
			    ((long (*)(id, SEL))objc_msgSend)(original, get));
		else
			((void (*)(id, SEL, BOOL))objc_msgSend)(item, set,
			    ((BOOL (*)(id, SEL))objc_msgSend)(original, get));
	}
	target(popup, item, original);
	shown = MSG(id, item, "submenu");
	for (i = 0; i < count(s->children); i++) {
		child = at(s->children, i);
		if (state(child)->display == shown) {
			mappedsource = state(child)->source;
			break;
		}
	}
	submenu = MSG(id, original, "submenu");
	if (mappedsource == submenu)
		return;
	if (submenu)
		adopt(popup, item, submenu);
	else
		MSG1(void, item, "setSubmenu:", id, 0);
}

static void
rebuild(id popup)
{
	struct State *s = state(popup);
	id originals, shown, item;
	unsigned long i, n;
	int same;

	originals = MSG(id, s->source, "itemArray");
	shown = MSG(id, s->display, "itemArray");
	n = count(shown);
	same = count(originals) == n;
	for (i = 0; same && i < n; i++)
		same = mapped(popup, at(shown, i)) == at(originals, i);
	if (same) {
		for (i = 0; i < n; i++)
			attributes(popup, at(originals, i), at(shown, i));
		return;
	}
	MSG(void, s->display, "removeAllItems");
	/* AppKit can still be dismissing removed child menus. */
	for (i = 0; i < count(originals); i++) {
		item = MSG(id, at(originals, i), "copy");
		MSG1(void, s->display, "addItem:", id, item);
		wire(popup, item, at(originals, i));
		CFRelease(item);
	}
}

static void
synchronize(id popup)
{
	struct State *s = state(popup);

	if (s->synchronizing)
		return;
	{
		HOLD(popup);
		SYNCHRONIZING(s);

		rebuild(popup);
	}
}

static id
delegate(id popup)
{
	return MSG(id, state(popup)->source, "delegate");
}

static BOOL
answers(id object, const char *name)
{
	return object && MSG1(BOOL, object, "respondsToSelector:", SEL,
	    sel_registerName(name));
}

static BOOL
responds(id popup, SEL selector, SEL query)
{
	struct objc_super super = {popup, objc_getClass("NSObject")};
	id d;
	BOOL lazy;

	if (query == sel_registerName("menuNeedsUpdate:") ||
	    query == sel_registerName("numberOfItemsInMenu:") ||
	    query == sel_registerName("menu:updateItem:atIndex:shouldCancel:")) {
		d = delegate(popup);
		lazy = answers(d, "numberOfItemsInMenu:") &&
		    answers(d, "menu:updateItem:atIndex:shouldCancel:");
		if (query == sel_registerName("menuNeedsUpdate:"))
			return !lazy || (d && MSG1(BOOL, d,
			    "respondsToSelector:", SEL, query));
		return lazy;
	}
	return ((BOOL (*)(struct objc_super *, SEL, SEL))objc_msgSendSuper)(
	    &super, selector, query);
}

static void
needsupdate(id popup, SEL selector, id menu)
{
	struct State *s = state(popup);
	id d = delegate(popup);

	HOLD(popup);

	(void)menu;
	{
		SYNCHRONIZING(s);

		if (d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector))
			MSG1(void, d, "menuNeedsUpdate:", id, s->source);
		MSG(void, s->source, "update");
	}
	synchronize(popup);
}

static long
number(id popup, SEL selector, id menu)
{
	struct State *s = state(popup);
	id d = delegate(popup), item;
	long total;

	(void)menu;
	total = d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector) ?
	    MSG1(long, d, "numberOfItemsInMenu:", id, s->source) :
	    MSG(long, s->source, "numberOfItems");
	{
		SYNCHRONIZING(s);
		while (MSG(long, s->source, "numberOfItems") < total) {
			item = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
			    "initWithTitle:action:keyEquivalent:", id, STR(""),
			    SEL, NULL, id, STR(""));
			MSG1(void, s->source, "addItem:", id, item);
			CFRelease(item);
		}
		while (MSG(long, s->source, "numberOfItems") > total &&
		    total >= 0)
			MSG1(void, s->source, "removeItemAtIndex:", long,
			    MSG(long, s->source, "numberOfItems") - 1);
	}
	return total;
}

static BOOL
updateitem(id popup, SEL selector, id menu, id item, long index, BOOL cancel)
{
	struct State *s = state(popup);
	id original, d;
	BOOL result = NO;

	(void)menu;
	if (index < 0 || index >= MSG(long, s->source, "numberOfItems"))
		return NO;
	original = MSG1(id, s->source, "itemAtIndex:", long, index);
	d = delegate(popup);
	{
		SYNCHRONIZING(s);
		if (d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector))
			result = MSG4(BOOL, d,
			    "menu:updateItem:atIndex:shouldCancel:", id,
			    s->source, id, original, long, index, BOOL, cancel);
	}
	map(popup, item, original);
	attributes(popup, original, item);
	return result;
}

static void
willopen(id popup, SEL selector, id menu)
{
	id d = delegate(popup);

	(void)menu;
	if (d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector))
		MSG1(void, d, "menuWillOpen:", id, state(popup)->source);
}

static void
didclose(id popup, SEL selector, id menu)
{
	id d = delegate(popup);

	(void)menu;
	if (d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector))
		MSG1(void, d, "menuDidClose:", id, state(popup)->source);
}

static void
highlight(id popup, SEL selector, id menu, id item)
{
	id d = delegate(popup);

	(void)menu;
	if (d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector))
		MSG2(void, d, "menu:willHighlightItem:", id,
		    state(popup)->source, id, item ? mapped(popup, item) : 0);
}

static BOOL
keyequivalent(id popup, SEL selector, id menu, id event, id *target,
    SEL *action)
{
	id d = delegate(popup);

	(void)menu;
	return d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector) ?
	    MSG4(BOOL, d, "menuHasKeyEquivalent:forEvent:target:action:", id,
	    state(popup)->source, id, event, id *, target, SEL *, action) : NO;
}

static CGRect
confinement(id popup, SEL selector, id menu, id screen)
{
	id d = delegate(popup);

	(void)menu;
	return d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector) ?
	    MSG2(CGRect, d, "confinementRectForMenu:onScreen:", id,
	    state(popup)->source, id, screen) : CGRectZero;
}

static int
bindmethods(Class type, Class base, const struct Binding *bindings,
    size_t n, Protocol *protocol)
{
	size_t i;
	SEL selector;
	Method method;
	struct objc_method_description description;
	const char *types;

	for (i = 0; i < n; i++) {
		selector = sel_registerName(bindings[i].name);
		types = bindings[i].types;
		if (!types) {
			method = class_getInstanceMethod(base, selector);
			if (method)
				types = method_getTypeEncoding(method);
		}
		if (!types && protocol) {
			description = protocol_getMethodDescription(protocol,
			    selector, NO, YES);
			types = description.types;
		}
		if (!types || !class_addMethod(type, selector,
		    bindings[i].implementation, types))
			return 0;
	}
	return 1;
}

static int
classes(void)
{
	const struct Binding delegates[] = {
		{"respondsToSelector:", (IMP)responds, NULL},
		{"dealloc", (IMP)destroydelegate, NULL},
		{"invoke:", (IMP)invoke, "v24@0:8@16"},
		{"menuNeedsUpdate:", (IMP)needsupdate, NULL},
		{"numberOfItemsInMenu:", (IMP)number, NULL},
		{"menu:updateItem:atIndex:shouldCancel:", (IMP)updateitem, NULL},
		{"menuWillOpen:", (IMP)willopen, NULL},
		{"menuDidClose:", (IMP)didclose, NULL},
		{"menu:willHighlightItem:", (IMP)highlight, NULL},
		{"menuHasKeyEquivalent:forEvent:target:action:",
		    (IMP)keyequivalent, NULL},
		{"confinementRectForMenu:onScreen:", (IMP)confinement, NULL}
	};
	const struct Binding displays[] = {
		{"performActionForItemAtIndex:", (IMP)perform, NULL},
		{"dealloc", (IMP)destroydisplay, NULL}
	};
	const struct Binding delegatealloc[] = {
		{"allocWithZone:", (IMP)allocdelegate, NULL}
	};
	const struct Binding displayalloc[] = {
		{"allocWithZone:", (IMP)allocdisplay, NULL}
	};
	Class object = objc_getClass("NSObject"), menu = objc_getClass("NSMenu");
	Class proxy, display;
	Protocol *protocol = objc_getProtocol("NSMenuDelegate");
	char name[96];
	unsigned int suffix = 0;
	uint8_t alignment;
	const uint8_t weak[] = {0x01, 0};

	if (delegateclass)
		return 1;
	if (!protocol || !menu)
		return 0;
	do {
		snprintf(name, sizeof(name), "MAK4Popup_%p_%u",
		    (void *)&delegateclass, suffix++);
	} while (objc_lookUpClass(name));
	proxy = objc_allocateClassPair(object, name, 0);
	suffix = 0;
	do {
		snprintf(name, sizeof(name), "MAK4PopupDisplay_%p_%u",
		    (void *)&displayclass, suffix++);
	} while (objc_lookUpClass(name));
	display = objc_allocateClassPair(menu, name, 0);
	if (!proxy || !display)
		goto fail;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(proxy, "state", sizeof(struct State), alignment,
	    "{State=@@@@@^@C}") ||
	    !class_addIvar(display, "owner", sizeof(id), alignment, "@") ||
	    !bindmethods(proxy, object, delegates,
	    sizeof(delegates) / sizeof(*delegates), protocol) ||
	    !bindmethods(display, menu, displays,
	    sizeof(displays) / sizeof(*displays), NULL) ||
	    !bindmethods(object_getClass((id)proxy),
	    object_getClass((id)object), delegatealloc, 1, NULL) ||
	    !bindmethods(object_getClass((id)display),
	    object_getClass((id)menu), displayalloc, 1, NULL))
		goto fail;
	class_addProtocol(proxy, protocol);
	class_setWeakIvarLayout(display, weak);
	objc_registerClassPair(proxy);
	objc_registerClassPair(display);
	delegateclass = proxy;
	displayclass = display;
	stateoffset = ivar_getOffset(class_getInstanceVariable(proxy, "state"));
	owneroffset = ivar_getOffset(class_getInstanceVariable(display, "owner"));
	return 1;
fail:
	if (display)
		objc_disposeClassPair(display);
	if (proxy)
		objc_disposeClassPair(proxy);
	return 0;
}

static void
watch(id popup, id source)
{
	id names[3] = {NSMenuDidAddItemNotification,
	    NSMenuDidRemoveItemNotification, NSMenuDidChangeItemNotification};
	id center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	id *weak = state(popup)->self, token;
	unsigned long i;

	for (i = 0; i < 3; i++) {
		token = MSG4(id, center,
		    "addObserverForName:object:queue:usingBlock:", id, names[i],
		    id, source, id, 0, void (^)(id), ^(id note) {
			id current = objc_loadWeakRetained(weak);

			(void)note;
			if (current && !state(current)->synchronizing)
				synchronize(current);
			if (current)
				CFRelease(current);
		});
		MSG1(void, state(popup)->observers, "addObject:", id, token);
	}
}

/* Owned. */
static id
create(id source, id snapshot)
{
	id popup, surface, selected, items, item;
	struct State *s;
	long i, n;

	popup = MSG(id, (id)delegateclass, "new");
	if (!popup)
		return 0;
	s = state(popup);
	assign(&s->source, source);
	assign(&s->items, MSG(id, CLS("NSMapTable"),
	    "strongToStrongObjectsMapTable"));
	if (!(s->self = calloc(1, sizeof(*s->self)))) {
		CFRelease(popup);
		return 0;
	}
	objc_storeWeak(s->self, popup);
	surface = MSG1(id, MSG(id, (id)displayclass, "alloc"), "initWithTitle:",
	    id, MSG(id, snapshot, "title"));
	if (!surface) {
		CFRelease(popup);
		return 0;
	}
	s->display = surface;
	mak4_weak_ivar_store(surface, owneroffset, popup);
	MSG1(void, surface, "setFont:", id, MSG(id, snapshot, "font"));
	MSG1(void, surface, "setMinimumWidth:", CGFloat,
	    MSG(CGFloat, snapshot, "minimumWidth"));
	MSG1(void, surface, "setShowsStateColumn:", BOOL,
	    MSG(BOOL, snapshot, "showsStateColumn"));
	MSG1(void, surface, "setAllowsContextMenuPlugIns:", BOOL,
	    MSG(BOOL, snapshot, "allowsContextMenuPlugIns"));
	MSG1(void, surface, "setUserInterfaceLayoutDirection:", long,
	    MSG(long, snapshot, "userInterfaceLayoutDirection"));
	selected = MSG(id, CLS("NSMutableArray"), "array");
	/* Selection and presentation styles exist from macOS 14. */
	if (answers(surface, "setSelectedItems:")) {
		MSG1(void, surface, "setPresentationStyle:", long,
		    MSG(long, snapshot, "presentationStyle"));
		MSG1(void, surface, "setSelectionMode:", long,
		    MSG(long, snapshot, "selectionMode"));
		items = MSG(id, source, "selectedItems");
		for (i = 0; i < (long)count(items); i++) {
			n = MSG1(long, source, "indexOfItem:", id,
			    at(items, (unsigned long)i));
			if (n >= 0 && n < MSG(long, snapshot, "numberOfItems"))
				MSG1(void, selected, "addObject:", id,
				    MSG1(id, snapshot, "itemAtIndex:", long, n));
		}
	}
	items = MSG(id, snapshot, "itemArray");
	for (i = 0; i < (long)count(items); i++) {
		item = at(items, (unsigned long)i);
		MSG1(void, snapshot, "removeItem:", id, item);
		MSG1(void, surface, "addItem:", id, item);
	}
	if (answers(surface, "setSelectedItems:"))
		MSG1(void, surface, "setSelectedItems:", id, selected);
	assign(&s->children, MSG(id, CLS("NSMutableArray"), "array"));
	assign(&s->observers, MSG(id, CLS("NSMutableArray"), "array"));
	MSG1(void, surface, "setAutoenablesItems:", BOOL, NO);
	MSG1(void, surface, "setDelegate:", id, popup);
	n = MSG(long, source, "numberOfItems");
	if (MSG(long, surface, "numberOfItems") < n)
		n = MSG(long, surface, "numberOfItems");
	for (i = 0; i < n; i++)
		wire(popup, MSG1(id, surface, "itemAtIndex:", long, i),
		    MSG1(id, source, "itemAtIndex:", long, i));
	watch(popup, source);
	return popup;
}

/* Autoreleased. */
id
mak4_popup_menu_create(id source, id snapshot)
{
	id popup;

	if (!source || !snapshot || !classes())
		return 0;
	popup = create(source, snapshot);
	return popup ? MSG(id, popup, "autorelease") : 0;
}

id
mak4_popup_menu_display(OBJ(NSObject) popup)
{
	return popup ? state(popup)->display : 0;
}

int
mak4_popup_menu_owns(OBJ(NSObject) popup, id source)
{
	unsigned long i;

	if (!popup)
		return 0;
	if (state(popup)->source == source)
		return 1;
	for (i = 0; i < count(state(popup)->children); i++)
		if (mak4_popup_menu_owns(at(state(popup)->children, i), source))
			return 1;
	return 0;
}

int
mak4_popup_menu_clear(void)
{
	if (live)
		return 0;
	if (displayclass)
		objc_disposeClassPair(displayclass);
	if (delegateclass)
		objc_disposeClassPair(delegateclass);
	displayclass = delegateclass = Nil;
	stateoffset = owneroffset = 0;
	return 1;
}
