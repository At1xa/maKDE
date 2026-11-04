#import <AppKit/AppKit.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>

#include "popup-menu.h"
#include "weak-ivar.h"

struct State {
	__strong NSMenu *source, *display;
	__strong NSMapTable *items;
	__strong NSMutableArray *children, *observers;
	BOOL synchronizing;
};

struct Binding {
	const char *name;
	IMP implementation;
	const char *types;
};

typedef id (*Allocate)(struct objc_super *, SEL, NSZone *) NS_RETURNS_RETAINED;

static Class delegateclass, displayclass;
static ptrdiff_t stateoffset, owneroffset;
static unsigned long live;

static NSObject *create(NSMenu *source, NSMenu *snapshot);
static void synchronize(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE);

static struct State *
state(__unsafe_unretained id popup)
{
	return (struct State *)((char *)(__bridge void *)popup + stateoffset);
}

static NSObject *
owner(__unsafe_unretained id menu)
{
	return (__bridge NSObject *)mak4_weak_ivar_load((__bridge void *)menu,
	    owneroffset);
}

static id allocdelegate(id type, SEL selector, NSZone *zone) NS_RETURNS_RETAINED;
static id allocdisplay(id type, SEL selector, NSZone *zone) NS_RETURNS_RETAINED;

static id
allocdelegate(id type, SEL selector, NSZone *zone)
{
	struct objc_super super = {type, object_getClass(NSObject.class)};
	id object;

	object = ((Allocate)objc_msgSendSuper)(&super, selector, zone);
	if (object)
		live++;
	return object;
}

static id
allocdisplay(id type, SEL selector, NSZone *zone)
{
	struct objc_super super = {type, object_getClass(NSMenu.class)};
	id object;

	object = ((Allocate)objc_msgSendSuper)(&super, selector, zone);
	if (object)
		live++;
	return object;
}

/* Owner callbacks may release the session while using its state. */
static void
invoke(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenuItem *sender)
{
	NSMenuItem *original;
	NSMenu *menu;
	NSInteger index;

	(void)selector;
	original = [state(popup)->items objectForKey:sender];
	menu = original.menu;
	if (!original.enabled || original.hidden || !menu)
		return;
	index = [menu indexOfItem:original];
	if (index >= 0)
		[menu performActionForItemAtIndex:index];
}

static void
perform(__unsafe_unretained NSMenu *menu, SEL selector, NSInteger index)
{
	NSObject *popup;
	NSMenuItem *item;
	struct objc_super super = {menu, NSMenu.class};

	item = index >= 0 && index < menu.numberOfItems ?
	    [menu itemAtIndex:index] : nil;
	popup = owner(menu);
	if (!item || !popup)
		return;
	if ([state(popup)->items objectForKey:item])
		invoke(popup, NULL, item);
	else
		((void (*)(struct objc_super *, SEL, NSInteger))objc_msgSendSuper)(
		    &super, selector, index);
}

static void
destroydisplay(__unsafe_unretained id menu, SEL selector)
{
	struct objc_super super = {menu, NSMenu.class};

	mak4_weak_ivar_store((__bridge void *)menu, owneroffset, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void
destroydelegate(__unsafe_unretained id popup, SEL selector)
{
	struct State *s;
	struct objc_super super = {popup, NSObject.class};
	id token;

	s = state(popup);
	for (token in s->observers)
		[NSNotificationCenter.defaultCenter removeObserver:token];
	s->observers = nil;
	s->display.delegate = nil;
	if (s->display)
		mak4_weak_ivar_store((__bridge void *)s->display, owneroffset, NULL);
	s->children = nil;
	s->items = nil;
	s->display = nil;
	s->source = nil;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void
wire(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    NSMenuItem *item, NSMenuItem *original)
{
	struct State *s;
	NSObject *child;

	s = state(popup);
	[s->items setObject:original forKey:item];
	item.target = popup;
	item.action = original.action ? sel_registerName("invoke:") : NULL;
	if (original.submenu && item.submenu) {
		child = create(original.submenu, item.submenu);
		if (!child)
			[NSException raise:NSMallocException
			    format:@"Cannot create popup submenu"];
		item.submenu = state(child)->display;
		[s->children addObject:child];
	}
}

static void
attributes(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    NSMenuItem *original, NSMenuItem *item)
{
	struct State *s;
	NSObject *child;
	NSMenu *mapped = nil;

	s = state(popup);
	item.title = original.title;
	item.attributedTitle = original.attributedTitle;
	item.image = original.image;
	item.state = original.state;
	item.enabled = original.enabled;
	item.hidden = original.hidden;
	item.keyEquivalent = original.keyEquivalent;
	item.keyEquivalentModifierMask = original.keyEquivalentModifierMask;
	item.alternate = original.alternate;
	item.indentationLevel = original.indentationLevel;
	item.allowsKeyEquivalentWhenHidden = original.allowsKeyEquivalentWhenHidden;
	if (@available(macOS 12.0, *)) {
		item.allowsAutomaticKeyEquivalentLocalization =
		    original.allowsAutomaticKeyEquivalentLocalization;
		item.allowsAutomaticKeyEquivalentMirroring =
		    original.allowsAutomaticKeyEquivalentMirroring;
	}
	if (@available(macOS 14.0, *))
		item.badge = original.badge;
	item.toolTip = original.toolTip;
	item.tag = original.tag;
	item.representedObject = original.representedObject;
	item.onStateImage = original.onStateImage;
	item.offStateImage = original.offStateImage;
	item.mixedStateImage = original.mixedStateImage;
	item.target = popup;
	item.action = original.action ? sel_registerName("invoke:") : NULL;
	for (child in s->children)
		if (state(child)->display == item.submenu) {
			mapped = state(child)->source;
			break;
		}
	if (mapped == original.submenu)
		return;
	if (original.submenu) {
		child = create(original.submenu, [original.submenu copy]);
		if (!child)
			[NSException raise:NSMallocException
			    format:@"Cannot create popup submenu"];
		item.submenu = state(child)->display;
		[s->children addObject:child];
	} else {
		item.submenu = nil;
	}
}

static void
synchronize(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE)
{
	struct State *s;
	NSArray *originals, *shown;
	NSMenuItem *original, *item;
	NSUInteger i;
	int same;

	s = state(popup);
	if (s->synchronizing)
		return;
	s->synchronizing = YES;
	@try {
		originals = s->source.itemArray;
		shown = s->display.itemArray;
		same = originals.count == shown.count;
		for (i = 0; same && i < shown.count; i++)
			same = [s->items objectForKey:shown[i]] == originals[i];
		if (same) {
			for (i = 0; i < shown.count; i++)
				attributes(popup, originals[i], shown[i]);
		} else {
			[s->display removeAllItems];
			/* AppKit can still be dismissing removed child menus. */
			for (original in originals) {
				item = [original copy];
				[s->display addItem:item];
				wire(popup, item, original);
			}
		}
	} @finally {
		s->synchronizing = NO;
	}
}

static BOOL
responds(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, SEL query)
{
	id delegate;
	BOOL lazy;
	struct objc_super super = {popup, NSObject.class};

	if (query == @selector(menuNeedsUpdate:) ||
	    query == @selector(numberOfItemsInMenu:) ||
	    query == @selector(menu:updateItem:atIndex:shouldCancel:)) {
		delegate = state(popup)->source.delegate;
		lazy = [delegate respondsToSelector:@selector(numberOfItemsInMenu:)] &&
		    [delegate respondsToSelector:
		    @selector(menu:updateItem:atIndex:shouldCancel:)];
		if (query == @selector(menuNeedsUpdate:))
			return !lazy || [delegate respondsToSelector:query];
		return lazy;
	}
	return ((BOOL (*)(struct objc_super *, SEL, SEL))objc_msgSendSuper)(
	    &super, selector, query);
}

static void
needsupdate(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu)
{
	struct State *s;
	id<NSMenuDelegate> delegate;

	(void)menu;
	s = state(popup);
	delegate = s->source.delegate;
	s->synchronizing = YES;
	@try {
		if ([delegate respondsToSelector:selector])
			[delegate menuNeedsUpdate:s->source];
		[s->source update];
	} @finally {
		s->synchronizing = NO;
	}
	synchronize(popup);
}

static NSInteger
number(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu)
{
	struct State *s;
	id<NSMenuDelegate> delegate;
	NSInteger count;

	(void)menu;
	s = state(popup);
	delegate = s->source.delegate;
	count = [delegate respondsToSelector:selector] ?
	    [delegate numberOfItemsInMenu:s->source] : s->source.numberOfItems;
	s->synchronizing = YES;
	@try {
		while (s->source.numberOfItems < count)
			[s->source addItem:[[NSMenuItem alloc] initWithTitle:@""
			    action:NULL keyEquivalent:@""]];
		while (s->source.numberOfItems > count && count >= 0)
			[s->source removeItemAtIndex:s->source.numberOfItems - 1];
	} @finally {
		s->synchronizing = NO;
	}
	return count;
}

static BOOL
updateitem(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu,
    NSMenuItem *item, NSInteger index, BOOL cancel)
{
	struct State *s;
	NSMenuItem *original;
	id<NSMenuDelegate> delegate;
	BOOL result = NO;

	(void)menu;
	s = state(popup);
	if (index < 0 || index >= s->source.numberOfItems)
		return NO;
	original = [s->source itemAtIndex:index];
	delegate = s->source.delegate;
	s->synchronizing = YES;
	@try {
		if ([delegate respondsToSelector:selector])
			result = [delegate menu:s->source updateItem:original
			    atIndex:index shouldCancel:cancel];
	} @finally {
		s->synchronizing = NO;
	}
	[s->items setObject:original forKey:item];
	attributes(popup, original, item);
	return result;
}

static void
willopen(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu)
{
	id<NSMenuDelegate> delegate;

	(void)menu;
	delegate = state(popup)->source.delegate;
	if ([delegate respondsToSelector:selector])
		[delegate menuWillOpen:state(popup)->source];
}

static void
didclose(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu)
{
	id<NSMenuDelegate> delegate;

	(void)menu;
	delegate = state(popup)->source.delegate;
	if ([delegate respondsToSelector:selector])
		[delegate menuDidClose:state(popup)->source];
}

static void
highlight(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu,
    NSMenuItem *item)
{
	struct State *s;
	id<NSMenuDelegate> delegate;

	(void)menu;
	s = state(popup);
	delegate = s->source.delegate;
	if ([delegate respondsToSelector:selector])
		[delegate menu:s->source willHighlightItem:item ?
		    [s->items objectForKey:item] : nil];
}

static BOOL
keyequivalent(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu,
    NSEvent *event, id __autoreleasing *target, SEL *action)
{
	id<NSMenuDelegate> delegate;

	(void)menu;
	delegate = state(popup)->source.delegate;
	return [delegate respondsToSelector:selector] ?
	    [delegate menuHasKeyEquivalent:state(popup)->source forEvent:event
	    target:target action:action] : NO;
}

static NSRect
confinement(NSObject *popup NS_VALID_UNTIL_END_OF_SCOPE,
    SEL selector, NSMenu *menu,
    NSScreen *screen)
{
	id<NSMenuDelegate> delegate;

	(void)menu;
	delegate = state(popup)->source.delegate;
	return [delegate respondsToSelector:selector] ?
	    [delegate confinementRectForMenu:state(popup)->source onScreen:screen] :
	    NSZeroRect;
}

static int
bindmethods(Class type, Class base, const struct Binding *bindings, size_t count)
{
	size_t i;
	SEL selector;
	Method method;
	struct objc_method_description description;
	const char *types;

	for (i = 0; i < count; i++) {
		selector = sel_registerName(bindings[i].name);
		types = bindings[i].types;
		if (!types) {
			method = class_getInstanceMethod(base, selector);
			if (method)
				types = method_getTypeEncoding(method);
		}
		if (!types) {
			description = protocol_getMethodDescription(
			    @protocol(NSMenuDelegate), selector, NO, YES);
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
	Class proxy, display;
	char name[96];
	unsigned int suffix = 0;
	uint8_t alignment;
	const uint8_t weak[] = {0x01, 0};

	if (delegateclass)
		return 1;
	do {
		snprintf(name, sizeof(name), "MAK4Popup_%p_%u",
		    (void *)&delegateclass, suffix++);
	} while (objc_lookUpClass(name));
	proxy = objc_allocateClassPair(NSObject.class, name, 0);
	suffix = 0;
	do {
		snprintf(name, sizeof(name), "MAK4PopupDisplay_%p_%u",
		    (void *)&displayclass, suffix++);
	} while (objc_lookUpClass(name));
	display = objc_allocateClassPair(NSMenu.class, name, 0);
	if (!proxy || !display)
		goto fail;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(proxy, "state", sizeof(struct State), alignment,
	    @encode(struct State)) ||
	    !class_addIvar(display, "owner", sizeof(id), alignment, @encode(id)) ||
	    !bindmethods(proxy, NSObject.class, delegates,
	    sizeof(delegates) / sizeof(*delegates)) ||
	    !bindmethods(display, NSMenu.class, displays,
	    sizeof(displays) / sizeof(*displays)) ||
	    !bindmethods(object_getClass(proxy), object_getClass(NSObject.class),
	    delegatealloc, 1) ||
	    !bindmethods(object_getClass(display), object_getClass(NSMenu.class),
	    displayalloc, 1))
		goto fail;
	class_addProtocol(proxy, @protocol(NSMenuDelegate));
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

static NSObject *
create(NSMenu *source, NSMenu *snapshot)
{
	NSObject *popup;
	NSMenu *surface;
	NSMenuItem *item;
	NSMutableArray *selected;
	struct State *s;
	NSInteger i;
	id token;
	NSString *name;
	__weak NSObject *weak;

	popup = [delegateclass new];
	if (!popup)
		return nil;
	s = state(popup);
	s->source = source;
	s->items = [NSMapTable strongToStrongObjectsMapTable];
	surface = [[displayclass alloc] initWithTitle:snapshot.title];
	if (!surface)
		return nil;
	mak4_weak_ivar_store((__bridge void *)surface, owneroffset,
	    (__bridge void *)popup);
	surface.font = snapshot.font;
	surface.minimumWidth = snapshot.minimumWidth;
	surface.showsStateColumn = snapshot.showsStateColumn;
	surface.allowsContextMenuPlugIns = snapshot.allowsContextMenuPlugIns;
	surface.userInterfaceLayoutDirection = snapshot.userInterfaceLayoutDirection;
	selected = [NSMutableArray new];
	if (@available(macOS 14.0, *)) {
		surface.presentationStyle = snapshot.presentationStyle;
		surface.selectionMode = snapshot.selectionMode;
		for (item in source.selectedItems) {
			i = [source indexOfItem:item];
			if (i >= 0 && i < snapshot.numberOfItems)
				[selected addObject:[snapshot itemAtIndex:i]];
		}
	}
	for (item in snapshot.itemArray) {
		[snapshot removeItem:item];
		[surface addItem:item];
	}
	if (@available(macOS 14.0, *))
		surface.selectedItems = selected;
	s->display = surface;
	s->children = [NSMutableArray new];
	s->observers = [NSMutableArray new];
	surface.autoenablesItems = NO;
	surface.delegate = (id<NSMenuDelegate>)popup;
	for (i = 0; i < MIN(source.numberOfItems, surface.numberOfItems); i++)
		wire(popup, surface.itemArray[i], source.itemArray[i]);
	weak = popup;
	for (name in @[NSMenuDidAddItemNotification, NSMenuDidRemoveItemNotification,
	    NSMenuDidChangeItemNotification]) {
		token = [NSNotificationCenter.defaultCenter addObserverForName:name
		    object:source queue:nil usingBlock:^(NSNotification *note) {
			NSObject *current = weak;

			(void)note;
			if (current && !state(current)->synchronizing)
				synchronize(current);
		}];
		[s->observers addObject:token];
	}
	return popup;
}

NSObject *
mak4_popup_menu_create(NSMenu *source, NSMenu *snapshot)
{
	if (!source || !snapshot || !classes())
		return nil;
	return create(source, snapshot);
}

NSMenu *
mak4_popup_menu_display(NSObject *popup)
{
	return popup ? state(popup)->display : nil;
}

int
mak4_popup_menu_owns(NSObject *popup, NSMenu *source)
{
	NSObject *child;

	if (!popup)
		return 0;
	if (state(popup)->source == source)
		return 1;
	for (child in state(popup)->children)
		if (mak4_popup_menu_owns(child, source))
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
