#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "../objc.h"
#include "mb-objc.h"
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

typedef id (*Allocate)(struct objc_super *, SEL, void *);

extern id NSMallocException, NSMenuDidAddItemNotification;
extern id NSMenuDidRemoveItemNotification, NSMenuDidChangeItemNotification;

static Class delegateclass, displayclass;
static ptrdiff_t stateoffset, owneroffset;
static unsigned long live;

static id create(id source, id snapshot);
static void synchronize(id popup);

static struct State *state(id popup) { return (struct State *)((char *)popup + stateoffset); }
static id owner(id menu) { return (id)mak4_weak_ivar_load(menu, owneroffset); }
static id mapped(id popup, id item) { return MSG1(id, state(popup)->items, "objectForKey:", id, item); }
static void map(id popup, id item, id original) { MSG2(void, state(popup)->items, "setObject:forKey:", id, original, id, item); }
/* Resets the flag while an exception unwinds too (-fexceptions). */
static void unsync(BOOL **flag) { **flag = NO; }
/* Keeps the popup alive to the end of the scope, exceptions included. */
static void drop(id *object) { CFRelease(*object); }

#define HOLD(o) id hold __attribute__((cleanup(drop))) = (id)CFRetain(o)
#define SYNCHRONIZING(s) \
    BOOL *guard __attribute__((cleanup(unsync))) = &(s)->synchronizing; \
    *guard = YES

static id alloccounted(id type, SEL selector, void *zone) {
	struct objc_super super = {type, class_getSuperclass(object_getClass(type))};
	id object = ((Allocate)objc_msgSendSuper)(&super, selector, zone);
	if (object) live++;
	return object;
}

/* Owner callbacks may release the session while using its state. */
static void invoke(id popup, SEL selector, id sender) {
	id original, menu;
	long index;
	(void)selector;
	HOLD(popup);
	original = mapped(popup, sender);
	menu = original ? MSG(id, original, "menu") : 0;
	if (original && MSG(BOOL, original, "isEnabled") && !MSG(BOOL, original, "isHidden") &&
	    menu && (index = MSG1(long, menu, "indexOfItem:", id, original)) >= 0)
		MSG1(void, menu, "performActionForItemAtIndex:", long, index);
}

static void perform(id menu, SEL selector, long index) {
	struct objc_super super = {menu, objc_getClass("NSMenu")};
	id item = index >= 0 && index < MSG(long, menu, "numberOfItems") ? MSG1(id, menu, "itemAtIndex:", long, index) : 0;
	id popup = owner(menu);
	if (!item || !popup) return;
	if (mapped(popup, item)) invoke(popup, NULL, item);
	else ((void (*)(struct objc_super *, SEL, long))objc_msgSendSuper)(&super, selector, index);
}

static void destroydisplay(id menu, SEL selector) {
	struct objc_super super = {menu, objc_getClass("NSMenu")};
	mak4_weak_ivar_store(menu, owneroffset, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void destroydelegate(id popup, SEL selector) {
	struct objc_super super = {popup, objc_getClass("NSObject")};
	struct State *s = state(popup);
	id center = mb_nc();
	for (unsigned long i = 0; i < mak4_count(s->observers); i++)
		MSG1(void, center, "removeObserver:", id, mak4_at(s->observers, i));
	mak4_assign(&s->observers, 0);
	mb_weak_free(&s->self);
	if (s->display) {
		MSG1(void, s->display, "setDelegate:", id, 0);
		mak4_weak_ivar_store(s->display, owneroffset, NULL);
	}
	mak4_assign(&s->children, 0); mak4_assign(&s->items, 0);
	mak4_assign(&s->display, 0); mak4_assign(&s->source, 0);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void target(id popup, id item, id original) {
	MSG1(void, item, "setTarget:", id, popup);
	MSG1(void, item, "setAction:", SEL, MSG(SEL, original, "action") ? sel_registerName("invoke:") : NULL);
}

static void attachchild(id popup, id item, id source, id snapshot) {
	id child = create(source, snapshot);
	if (!child) mak4_raise(NSMallocException, "Cannot create popup submenu");
	MSG1(void, item, "setSubmenu:", id, state(child)->display);
	MSG1(void, state(popup)->children, "addObject:", id, child);
	CFRelease(child);
}

static void wire(id popup, id item, id original) {
	id submenu = MSG(id, original, "submenu"), copy = MSG(id, item, "submenu");
	map(popup, item, original);
	target(popup, item, original);
	if (submenu && copy) attachchild(popup, item, submenu, copy);
}

enum { OBJECT, INTEGER, FLAG, FLOAT };
struct Attr { const char *getter, *setter; int type; };

static void copyattrs(id dst, id src, const struct Attr *list, size_t count) {
	for (size_t i = 0; i < count; i++) {
		SEL get = sel_registerName(list[i].getter), set = sel_registerName(list[i].setter);
		/* Newer attributes exist only on newer AppKit. */
		if (!MSG1(BOOL, dst, "respondsToSelector:", SEL, set)) continue;
		if (list[i].type == OBJECT) ((void (*)(id, SEL, id))objc_msgSend)(dst, set, ((id (*)(id, SEL))objc_msgSend)(src, get));
		else if (list[i].type == INTEGER) ((void (*)(id, SEL, long))objc_msgSend)(dst, set, ((long (*)(id, SEL))objc_msgSend)(src, get));
		else if (list[i].type == FLOAT) ((void (*)(id, SEL, CGFloat))objc_msgSend)(dst, set, ((CGFloat (*)(id, SEL))objc_msgSend)(src, get));
		else ((void (*)(id, SEL, BOOL))objc_msgSend)(dst, set, ((BOOL (*)(id, SEL))objc_msgSend)(src, get));
	}
}

/* The item attributes a shown copy follows. */
static const struct Attr copied[] = {
	{"title", "setTitle:", OBJECT}, {"attributedTitle", "setAttributedTitle:", OBJECT},
	{"image", "setImage:", OBJECT}, {"state", "setState:", INTEGER},
	{"isEnabled", "setEnabled:", FLAG}, {"isHidden", "setHidden:", FLAG},
	{"keyEquivalent", "setKeyEquivalent:", OBJECT}, {"keyEquivalentModifierMask", "setKeyEquivalentModifierMask:", INTEGER},
	{"isAlternate", "setAlternate:", FLAG}, {"indentationLevel", "setIndentationLevel:", INTEGER},
	{"allowsKeyEquivalentWhenHidden", "setAllowsKeyEquivalentWhenHidden:", FLAG},
	{"allowsAutomaticKeyEquivalentLocalization", "setAllowsAutomaticKeyEquivalentLocalization:", FLAG},
	{"allowsAutomaticKeyEquivalentMirroring", "setAllowsAutomaticKeyEquivalentMirroring:", FLAG},
	{"badge", "setBadge:", OBJECT}, {"toolTip", "setToolTip:", OBJECT},
	{"tag", "setTag:", INTEGER}, {"representedObject", "setRepresentedObject:", OBJECT},
	{"onStateImage", "setOnStateImage:", OBJECT}, {"offStateImage", "setOffStateImage:", OBJECT},
	{"mixedStateImage", "setMixedStateImage:", OBJECT},
};

static void attributes(id popup, id original, id item) {
	struct State *s = state(popup);
	id submenu, shown, mappedsource = 0, snapshot;
	copyattrs(item, original, copied, sizeof(copied) / sizeof(*copied));
	target(popup, item, original);
	shown = MSG(id, item, "submenu");
	for (unsigned long i = 0; i < mak4_count(s->children); i++) {
		id child = mak4_at(s->children, i);
		if (state(child)->display == shown) { mappedsource = state(child)->source; break; }
	}
	submenu = MSG(id, original, "submenu");
	if (mappedsource == submenu) return;
	if (submenu) {
		snapshot = MSG(id, submenu, "copy");
		attachchild(popup, item, submenu, snapshot);
		CFRelease(snapshot);
	} else
		MSG1(void, item, "setSubmenu:", id, 0);
}

static void rebuild(id popup) {
	struct State *s = state(popup);
	id originals = MSG(id, s->source, "itemArray"), shown = MSG(id, s->display, "itemArray"), item;
	unsigned long i, n = mak4_count(shown);
	int same = mak4_count(originals) == n;
	for (i = 0; same && i < n; i++) same = mapped(popup, mak4_at(shown, i)) == mak4_at(originals, i);
	if (same) {
		for (i = 0; i < n; i++) attributes(popup, mak4_at(originals, i), mak4_at(shown, i));
		return;
	}
	MSG(void, s->display, "removeAllItems");
	/* AppKit can still be dismissing removed child menus. */
	for (i = 0; i < mak4_count(originals); i++) {
		item = MSG(id, mak4_at(originals, i), "copy");
		MSG1(void, s->display, "addItem:", id, item);
		wire(popup, item, mak4_at(originals, i));
		CFRelease(item);
	}
}

static void synchronize(id popup) {
	struct State *s = state(popup);
	if (s->synchronizing) return;
	HOLD(popup); SYNCHRONIZING(s); rebuild(popup);
}

static id responder(id popup, SEL selector) {
	id d = MSG(id, state(popup)->source, "delegate");
	return d && MSG1(BOOL, d, "respondsToSelector:", SEL, selector) ? d : 0;
}

static BOOL responds(id popup, SEL selector, SEL query) {
	struct objc_super super = {popup, objc_getClass("NSObject")};
	id d;
	BOOL lazy;
	if (query == sel_registerName("menuNeedsUpdate:") || query == sel_registerName("numberOfItemsInMenu:") ||
	    query == sel_registerName("menu:updateItem:atIndex:shouldCancel:")) {
		d = MSG(id, state(popup)->source, "delegate");
		lazy = mb_responds(d, "numberOfItemsInMenu:") && mb_responds(d, "menu:updateItem:atIndex:shouldCancel:");
		return query == sel_registerName("menuNeedsUpdate:") ? (!lazy || (d && MSG1(BOOL, d, "respondsToSelector:", SEL, query))) : lazy;
	}
	return ((BOOL (*)(struct objc_super *, SEL, SEL))objc_msgSendSuper)(&super, selector, query);
}

static void needsupdate(id popup, SEL selector, id menu) {
	struct State *s = state(popup);
	id d = responder(popup, selector);
	HOLD(popup); (void)menu;
	{ SYNCHRONIZING(s); if (d) MSG1(void, d, "menuNeedsUpdate:", id, s->source); MSG(void, s->source, "update"); }
	synchronize(popup);
}

static long number(id popup, SEL selector, id menu) {
	struct State *s = state(popup);
	id d = responder(popup, selector), item;
	long total = d ? MSG1(long, d, "numberOfItemsInMenu:", id, s->source) : MSG(long, s->source, "numberOfItems");
	(void)menu;
	SYNCHRONIZING(s);
	while (MSG(long, s->source, "numberOfItems") < total) {
		item = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"), "initWithTitle:action:keyEquivalent:", id, STR(""), SEL, NULL, id, STR(""));
		MSG1(void, s->source, "addItem:", id, item);
		CFRelease(item);
	}
	while (MSG(long, s->source, "numberOfItems") > total && total >= 0)
		MSG1(void, s->source, "removeItemAtIndex:", long, MSG(long, s->source, "numberOfItems") - 1);
	return total;
}

static BOOL updateitem(id popup, SEL selector, id menu, id item, long index, BOOL cancel) {
	struct State *s = state(popup);
	id original, d = responder(popup, selector);
	BOOL result = NO;
	(void)menu;
	if (index < 0 || index >= MSG(long, s->source, "numberOfItems")) return NO;
	original = MSG1(id, s->source, "itemAtIndex:", long, index);
	{ SYNCHRONIZING(s); if (d) result = MSG4(BOOL, d, "menu:updateItem:atIndex:shouldCancel:", id, s->source, id, original, long, index, BOOL, cancel); }
	map(popup, item, original); attributes(popup, original, item);
	return result;
}

static void willopen(id popup, SEL selector, id menu) { id d = responder(popup, selector); (void)menu; if (d) MSG1(void, d, "menuWillOpen:", id, state(popup)->source); }
static void didclose(id popup, SEL selector, id menu) { id d = responder(popup, selector); (void)menu; if (d) MSG1(void, d, "menuDidClose:", id, state(popup)->source); }
static void highlight(id popup, SEL selector, id menu, id item) {
	id d = responder(popup, selector); (void)menu;
	if (d) MSG2(void, d, "menu:willHighlightItem:", id, state(popup)->source, id, item ? mapped(popup, item) : 0);
}
static BOOL keyequivalent(id popup, SEL selector, id menu, id event, id *t, SEL *action) {
	id d = responder(popup, selector); (void)menu;
	return d ? MSG4(BOOL, d, "menuHasKeyEquivalent:forEvent:target:action:", id, state(popup)->source, id, event, id *, t, SEL *, action) : NO;
}
static CGRect confinement(id popup, SEL selector, id menu, id screen) {
	id d = responder(popup, selector); (void)menu;
	return d ? MSG2(CGRect, d, "confinementRectForMenu:onScreen:", id, state(popup)->source, id, screen) : CGRectZero;
}

static Class allocpair(Class base, const char *fmt, const void *tag) {
	char name[96];
	unsigned int suffix = 0;
	do { snprintf(name, sizeof(name), fmt, tag, suffix++); } while (objc_lookUpClass(name));
	return objc_allocateClassPair(base, name, 0);
}

static int
classes(void)
{
	static const struct mb_method delegates[] = {
		{"respondsToSelector:", (IMP)responds, NULL},
		{"dealloc", (IMP)destroydelegate, NULL},
		{"invoke:", (IMP)invoke, "v24@0:8@16"},
		{"menuNeedsUpdate:", (IMP)needsupdate, NULL},
		{"numberOfItemsInMenu:", (IMP)number, NULL},
		{"menu:updateItem:atIndex:shouldCancel:", (IMP)updateitem, NULL},
		{"menuWillOpen:", (IMP)willopen, NULL},
		{"menuDidClose:", (IMP)didclose, NULL},
		{"menu:willHighlightItem:", (IMP)highlight, NULL},
		{"menuHasKeyEquivalent:forEvent:target:action:", (IMP)keyequivalent, NULL},
		{"confinementRectForMenu:onScreen:", (IMP)confinement, NULL}
	};
	static const struct mb_method displays[] = {
		{"performActionForItemAtIndex:", (IMP)perform, NULL},
		{"dealloc", (IMP)destroydisplay, NULL}
	};
	static const struct mb_method allocs[] = {
		{"allocWithZone:", (IMP)alloccounted, NULL}
	};
	Class object = objc_getClass("NSObject"), menu = objc_getClass("NSMenu");
	Class proxy, display;
	Protocol *protocol = objc_getProtocol("NSMenuDelegate");
	uint8_t alignment;
	const uint8_t weak[] = {0x01, 0};

	if (delegateclass)
		return 1;
	if (!protocol || !menu)
		return 0;
	proxy = allocpair(object, "MAK4Popup_%p_%u", (void *)&delegateclass);
	display = allocpair(menu, "MAK4PopupDisplay_%p_%u", (void *)&displayclass);
	if (!proxy || !display)
		goto fail;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(proxy, "state", sizeof(struct State), alignment, "{State=@@@@@^@C}") ||
	    !class_addIvar(display, "owner", sizeof(id), alignment, "@") ||
	    !mb_add_methods(proxy, object, protocol, delegates, sizeof(delegates) / sizeof(*delegates)) ||
	    !mb_add_methods(display, menu, NULL, displays, sizeof(displays) / sizeof(*displays)) ||
	    !mb_add_methods(object_getClass((id)proxy), object_getClass((id)object), NULL, allocs, 1) ||
	    !mb_add_methods(object_getClass((id)display), object_getClass((id)menu), NULL, allocs, 1))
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

static void watch(id popup, id source) {
	id names[3] = {NSMenuDidAddItemNotification, NSMenuDidRemoveItemNotification, NSMenuDidChangeItemNotification};
	id center = mb_nc(), *weak = state(popup)->self;
	for (unsigned long i = 0; i < 3; i++)
		MSG1(void, state(popup)->observers, "addObject:", id,
		    MSG4(id, center, "addObserverForName:object:queue:usingBlock:", id, names[i], id, source, id, 0,
		    void (^)(id), ^(id note) {
			id current = objc_loadWeakRetained(weak);
			(void)note;
			if (current && !state(current)->synchronizing) synchronize(current);
			if (current) CFRelease(current);
		}));
}

/* Owned. */
static id create(id source, id snapshot) {
	static const struct Attr sprops[] = {
		{"font", "setFont:", OBJECT}, {"minimumWidth", "setMinimumWidth:", FLOAT},
		{"showsStateColumn", "setShowsStateColumn:", FLAG},
		{"allowsContextMenuPlugIns", "setAllowsContextMenuPlugIns:", FLAG},
		{"userInterfaceLayoutDirection", "setUserInterfaceLayoutDirection:", INTEGER},
		/* Selection and presentation styles exist from macOS 14. */
		{"presentationStyle", "setPresentationStyle:", INTEGER}, {"selectionMode", "setSelectionMode:", INTEGER},
	};
	id popup = MSG(id, (id)delegateclass, "new"), surface, selected, items, item;
	struct State *s;
	long i, n;
	if (!popup) return 0;
	s = state(popup);
	mak4_assign(&s->source, source);
	mak4_assign(&s->items, MSG(id, CLS("NSMapTable"), "strongToStrongObjectsMapTable"));
	if (!(s->self = calloc(1, sizeof(*s->self))) ||
	    !(surface = MSG1(id, MSG(id, (id)displayclass, "alloc"), "initWithTitle:", id, MSG(id, snapshot, "title")))) {
		CFRelease(popup);
		return 0;
	}
	objc_storeWeak(s->self, popup);
	s->display = surface;
	mak4_weak_ivar_store(surface, owneroffset, popup);
	copyattrs(surface, snapshot, sprops, sizeof(sprops) / sizeof(*sprops));
	selected = mb_arr();
	if (mb_responds(surface, "setSelectedItems:")) {
		items = MSG(id, source, "selectedItems");
		for (i = 0; i < (long)mak4_count(items); i++) {
			n = MSG1(long, source, "indexOfItem:", id, mak4_at(items, (unsigned long)i));
			if (n >= 0 && n < MSG(long, snapshot, "numberOfItems"))
				MSG1(void, selected, "addObject:", id, MSG1(id, snapshot, "itemAtIndex:", long, n));
		}
	}
	items = MSG(id, snapshot, "itemArray");
	for (i = 0; i < (long)mak4_count(items); i++) {
		item = mak4_at(items, (unsigned long)i);
		MSG1(void, snapshot, "removeItem:", id, item);
		MSG1(void, surface, "addItem:", id, item);
	}
	if (mb_responds(surface, "setSelectedItems:")) MSG1(void, surface, "setSelectedItems:", id, selected);
	mak4_assign(&s->children, mb_arr());
	mak4_assign(&s->observers, mb_arr());
	MSG1(void, surface, "setAutoenablesItems:", BOOL, NO);
	MSG1(void, surface, "setDelegate:", id, popup);
	n = MSG(long, source, "numberOfItems");
	if (MSG(long, surface, "numberOfItems") < n) n = MSG(long, surface, "numberOfItems");
	for (i = 0; i < n; i++)
		wire(popup, MSG1(id, surface, "itemAtIndex:", long, i), MSG1(id, source, "itemAtIndex:", long, i));
	watch(popup, source);
	return popup;
}

/* Autoreleased. */
id mak4_popup_menu_create(id source, id snapshot) {
	id popup = source && snapshot && classes() ? create(source, snapshot) : 0;
	return popup ? MSG(id, popup, "autorelease") : 0;
}

id mak4_popup_menu_display(OBJ(NSObject) popup) { return popup ? state(popup)->display : 0; }

int mak4_popup_menu_owns(OBJ(NSObject) popup, id source) {
	if (!popup) return 0;
	if (state(popup)->source == source) return 1;
	for (unsigned long i = 0; i < mak4_count(state(popup)->children); i++)
		if (mak4_popup_menu_owns(mak4_at(state(popup)->children, i), source)) return 1;
	return 0;
}

int mak4_popup_menu_clear(void) {
	if (live) return 0;
	if (displayclass) objc_disposeClassPair(displayclass);
	if (delegateclass) objc_disposeClassPair(delegateclass);
	displayclass = delegateclass = Nil;
	stateoffset = owneroffset = 0;
	return 1;
}
