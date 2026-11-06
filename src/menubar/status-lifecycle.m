#import <AppKit/AppKit.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "status-lifecycle.h"
#include "status-contract.h"
#include "status-model.h"
#include "status-canvas.h"
#include "status-entry.h"
#include "status-order-key.h"

@interface NSWindow (Mak4StatusLifecycle)
- (instancetype)initForStatusItem:(NSStatusItem *)item;
- (void)setStatusBarView:(NSView *)view;
@end

enum {
	ALLOC,
	INIT,
	WAKE,
	REPLICANTS,
	METRICS,
	ADJUST,
	VISIBLE,
	VIEW,
	NAME,
	UNINSTALL,
	AUTOSAVE,
	CELL_ITEM,
	FRAME,
	SCREEN,
	HOOK_COUNT
};
struct Hook {
	Class class;
	SEL selector;
	const char *encoding;
	IMP replacement, original;
	Method method;
};

typedef id (*Alloc)(id, SEL, NSZone *) __attribute__((ns_returns_retained));
typedef id (*Init)(id __attribute__((ns_consumed)), SEL, id, double, NSInteger,
                   NSInteger) __attribute__((ns_returns_retained));

static struct Hook hooks[HOOK_COUNT];
static Ivar windowfield, viewfield, cgsfield;
static NSHashTable *items, *inert;
/* Inert item -> its detached window. */
static NSMapTable *detached;
static NSMapTable *cells;
static void (*changed)(void);
static int active, sizing, customviews, constructing;
static int restoreitems(NSArray *restore);
static id allocate(id self, SEL selector, NSZone *zone)
    __attribute__((ns_returns_retained));
static id initialize(id __attribute__((ns_consumed)) self, SEL selector,
                     id bar, double length, NSInteger priority,
                     NSInteger order) __attribute__((ns_returns_retained));

int
mak4_status_requires_window(NSView *view)
{
	return mak4_status_view_requires_window((__bridge void *)view);
}

static const void *
statekey(void)
{
	return sel_registerName("mak4StatusLifecycleState");
}

static NSMutableDictionary *
state(id item)
{
	NSMutableDictionary *entry;

	entry = active ? objc_getAssociatedObject(item, statekey()) : nil;
	return [entry[@"restoring"] boolValue] ? nil : entry;
}

static void
disposebackings(NSStatusItem *item)
{
	NSMutableDictionary *entry = state(item);
	NSWindow *window = entry[@"retiredWindow"];

	if (!window || [entry[@"disposing"] boolValue])
		return;
	entry[@"disposing"] = @YES;
	@try {
		if (entry[@"modelWindow"] ?
		    mak4_status_model_dispose((__bridge void *)item,
		        (__bridge void *)window) :
		    mak4_status_dispose_backings((__bridge void *)item,
		    (__bridge void *)window) != 0) {
			if ([entry[@"modelContext"] boolValue] &&
			    !mak4_status_model_attach((__bridge void *)window,
			        (__bridge void *)entry[@"root"]))
				return;
			[entry removeObjectForKey:@"retiredWindow"];
		}
	} @catch (NSException *exception) {
		if ([entry[@"modelContext"] boolValue])
			mak4_status_model_detach((__bridge void *)window);
		fprintf(stderr, "Status backing disposal: %s\n",
		    exception.reason.UTF8String);
	} @finally {
		[entry removeObjectForKey:@"disposing"];
	}
}

static int
admitted(void)
{
	if (!mak4_status_contract())
		return 0;
	windowfield =
	    class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	viewfield = class_getInstanceVariable(NSStatusItem.class, "_fView");
	cgsfield = class_getInstanceVariable(NSStatusItem.class, "_cgsItem");
	return 1;
}

static void
notify(void)
{
	if (active && changed)
		changed();
}

static void
track(NSStatusItem *item)
{
	NSMutableDictionary *entry;
	const void *key = sel_registerName("mak4StatusLifecycleNextIdentity");
	uint64_t identity;
	NSWindow *window;
	NSInteger number;

	if (state(item))
		return;
	identity =
	    [objc_getAssociatedObject(NSApp, key) unsignedLongLongValue];
	if (identity < UINT64_C(0x100000000))
		identity = UINT64_C(0x100000000);
	if (identity == INT64_MAX)
		abort();
	objc_setAssociatedObject(NSApp, key, @(identity + 1),
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	window = object_getIvar(item, windowfield);
	number = window.windowNumber;
	entry = [@{@"identity" : @(identity), @"sequence" :
	    @(mak4_status_order_key((__bridge void *)item,
	    number > 0 ? (uint32_t)number : 0, identity))} mutableCopy];
	objc_setAssociatedObject(item, statekey(), entry,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	[items addObject:item];
}

static void
manual(NSView *view)
{
	view.translatesAutoresizingMaskIntoConstraints = YES;
}

static void
syncitem(NSStatusItem *item)
{
	NSMutableDictionary *entry = state(item);
	NSView *content, *root;
	NSButton *button;
	NSRect frame;
	CGFloat width, thickness;

	if (!entry || sizing || [entry[@"removed"] boolValue])
		return;
	sizing = 1;
	@try {
		content = ((id(*)(id, SEL))objc_msgSend)(
		    item, sel_registerName("view"));
		button = content ? nil : item.button;
		content = content ?: button;
		if (!content)
			return;
		if (entry[@"view"] != content) {
			if ([entry[@"view"] isKindOfClass:NSButton.class])
				[cells
				    removeObjectForKey:[entry[@"view"] cell]];
			[entry[@"root"] removeFromSuperview];
			entry[@"view"] = content;
			entry[@"frame"] =
			    [NSValue valueWithRect:content.frame];
			if (button) {
				root = [[NSView alloc]
				    initWithFrame:NSMakeRect(0, 0, 22, 22)];
				[root addSubview:button];
				[cells setObject:item forKey:button.cell];
			} else {
				root = content;
			}
			entry[@"root"] = root;
		}
		root = entry[@"root"];
		if (button)
			manual(button);
		if (button && button.superview != root)
			[root addSubview:button];
		thickness = item.statusBar.thickness;
		if (!(thickness > 0))
			thickness = 22;
		width = item.length;
		if (width == NSSquareStatusItemLength)
			width = thickness;
		else if (width == NSVariableStatusItemLength)
			width = button ? button.cell.cellSize.width
			               : NSWidth(content.frame);
		if (!(width > 0))
			width = 1;
		frame = NSMakeRect(
		    0, 0, width, button ? thickness : NSHeight(content.frame));
		if (!NSEqualSizes(root.frame.size, frame.size))
			[root setFrameSize:frame.size];
		if (button && !NSEqualRects(button.frame, frame))
			button.frame = frame;
	} @finally {
		sizing = 0;
	}
}

static id
allocate(id self, SEL selector, NSZone *zone)
{
	if (NSThread.isMainThread && constructing && active)
		return nil;
	return ((Alloc)hooks[ALLOC].original)(self, selector, zone);
}

/* Subclass initializers may read the native window after calling super. */
static int
inheritedinit(Class class)
{
	Class base = NSStatusItem.class;
	Method *methods;
	const char *name;
	unsigned count, i;
	int inherited;

	for (; class && class != base; class = class_getSuperclass(class)) {
		if (class == objc_getClass("NSStatusItemReplicant"))
			return 0;
		methods = class_copyMethodList(class, &count);
		inherited = 1;
		for (i = 0; i < count; i++) {
			name = sel_getName(method_getName(methods[i]));
			if (!strncmp(name, "init", 4) ||
			    !strncmp(name, "_init", 5))
				inherited = 0;
		}
		free(methods);
		if (!inherited)
			return 0;
	}
	return class == base;
}

static id
initialize(id __attribute__((ns_consumed)) self, SEL selector, id bar,
           double length, NSInteger priority, NSInteger order)
{
	id item;
	int previous, taking;

	if (!NSThread.isMainThread)
		return ((Init)hooks[INIT].original)(self, selector, bar,
		    length, priority, order);
	previous = constructing;
	taking = active && inheritedinit(object_getClass(self));

	constructing = taking;
	@try {
		item = ((Init)hooks[INIT].original)(self, selector, bar,
		                                    length, priority, order);
	} @finally {
		constructing = previous;
	}
	if (taking && item && !object_getIvar(item, windowfield))
		track(item);
	return item;
}

static void
wake(id self, SEL selector)
{
	if (state(self)) {
		notify();
		return;
	}
	((void (*)(id, SEL))hooks[WAKE].original)(self, selector);
}

static void
replicants(id self, SEL selector)
{
	if (!state(self))
		((void (*)(id, SEL))hooks[REPLICANTS].original)(self,
		                                                selector);
}

/*
 * -[NSStatusItem _updateItemForMetrics:] creates a replica per display and
 * Space (_NSStatusItemMetricsEnumerateDisplays); an inert item gets none.
 */
static void
metrics(id self, SEL selector, id value)
{
	if (state(self))
		return;
	if ([inert containsObject:self]) {
		((void (*)(id, SEL))objc_msgSend)(self,
		    sel_registerName("_removeAllReplicants"));
		return;
	}
	((void (*)(id, SEL, id))hooks[METRICS].original)(self, selector,
	    value);
}

static void
adjust(id self, SEL selector)
{
	if (state(self)) {
		syncitem(self);
		if (!sizing)
			notify();
		return;
	}
	((void (*)(id, SEL))hooks[ADJUST].original)(self, selector);
}

static void
visible(id self, SEL selector, BOOL value)
{
	((void (*)(id, SEL, BOOL))hooks[VISIBLE].original)(self, selector,
	                                                   value);
	/* Hosted window-backed items are untracked but still change the layout. */
	notify();
}

/* A new autosave name selects a new saved preferred position. */
static void
setname(id self, SEL selector, id value)
{
	((void (*)(id, SEL, id))hooks[NAME].original)(self, selector, value);
	notify();
}

static void
setview(id self, SEL selector, id value)
{
	((void (*)(id, SEL, id))hooks[VIEW].original)(self, selector, value);
	if (state(self)) {
		if (value && (!customviews ||
		    (mak4_status_requires_window(value) &&
		    !state(self)[@"modelWindow"]))) {
			syncitem(self);
			restoreitems(@[ self ]);
			notify();
			return;
		}
		syncitem(self);
		if (state(self)[@"modelWindow"]) {
			state(self)[@"modelContext"] =
			    @(mak4_status_requires_window(value));
			mak4_status_model_detach(
			    (__bridge void *)state(self)[@"modelWindow"]);
			if ([state(self)[@"modelContext"] boolValue])
				mak4_status_model_attach(
				    (__bridge void *)state(self)[@"modelWindow"],
				    (__bridge void *)state(self)[@"root"]);
		}
		notify();
	}
}

static void
uninstall(id self, SEL selector)
{
	NSMutableDictionary *entry = state(self);

	if (entry) {
		mak4_status_model_detach((__bridge void *)entry[@"modelWindow"]);
		[entry removeObjectForKey:@"modelWindow"];
		[entry removeObjectForKey:@"retiredWindow"];
		entry[@"removed"] = @YES;
		[items removeObject:self];
		notify();
	}
	((void (*)(id, SEL))hooks[UNINSTALL].original)(self, selector);
	/* Removal is final: unhooking must not give the item a window. */
	[inert removeObject:self];
	if ([detached objectForKey:self]) {
		[detached removeObjectForKey:self];
		[NSProcessInfo.processInfo
		    enableAutomaticTermination:@"mak4 status window"];
	}
}

static void
autosave(id self, SEL selector)
{
	if (!state(self))
		((void (*)(id, SEL))hooks[AUTOSAVE].original)(self, selector);
}

static id
cellitem(id self, SEL selector)
{
	NSStatusItem *item = active ? [cells objectForKey:self] : nil;

	return item
	           ?: ((id(*)(id, SEL))hooks[CELL_ITEM].original)(self,
	                                                          selector);
}

static NSRect
approximatedframe(id self, SEL selector)
{
	NSMutableDictionary *entry = state(self);

	if (entry)
		return [entry[@"slot"] rectValue];
	return ((NSRect (*)(id, SEL))hooks[FRAME].original)(self, selector);
}

static id
itemscreen(id self, SEL selector)
{
	NSMutableDictionary *entry = state(self);
	IMP original = hooks[SCREEN].original;
	NSScreen *selected = nil;
	NSRect slot, intersection;
	CGFloat area, largest = 0;

	if (!entry)
		return ((id(*)(id, SEL))original)(self, selector);
	slot = [entry[@"slot"] rectValue];
	for (NSScreen *screen in NSScreen.screens) {
		intersection = NSIntersectionRect(slot, screen.frame);
		area = NSWidth(intersection) * NSHeight(intersection);
		if (area > largest) {
			largest = area;
			selected = screen;
		}
	}
	return selected;
}

int
mak4_status_lifecycle_hook(void (*callback)(void), int custom)
{
	const struct Hook table[HOOK_COUNT] = {
	    {Nil, @selector(allocWithZone:), "@24@0:8^{_NSZone=}16",
	     (IMP)allocate, NULL, NULL},
	    {Nil,
	     sel_registerName(
	         "_initWithStatusBar:length:priority:systemInsertOrder:"),
	     "@48@0:8@16d24q32q40", (IMP)initialize, NULL, NULL},
	    {Nil, sel_registerName("_wakeStatusItem"), "v16@0:8", (IMP)wake,
	     NULL, NULL},
	    {Nil, sel_registerName("_updateReplicants"), "v16@0:8",
	     (IMP)replicants, NULL, NULL},
	    {Nil, sel_registerName("_updateItemForMetrics:"), "v24@0:8@16",
	     (IMP)metrics, NULL, NULL},
	    {Nil, sel_registerName("_adjustLength"), "v16@0:8", (IMP)adjust,
	     NULL, NULL},
	    {Nil, @selector(setVisible:), "v20@0:8B16", (IMP)visible, NULL,
	     NULL},
	    {Nil, sel_registerName("setView:"), "v24@0:8@16", (IMP)setview,
	     NULL, NULL},
	    {Nil, @selector(setAutosaveName:), "v24@0:8@16", (IMP)setname,
	     NULL, NULL},
	    {Nil, sel_registerName("_uninstall"), "v16@0:8", (IMP)uninstall,
	     NULL, NULL},
	    {Nil, sel_registerName("_autosavePosition"), "v16@0:8",
	     (IMP)autosave, NULL, NULL},
	    {Nil, sel_registerName("_statusItem"), "@16@0:8", (IMP)cellitem,
	     NULL, NULL},
	    {Nil, sel_registerName("_approximatedWindowFrame"),
	     "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8",
	     (IMP)approximatedframe, NULL, NULL},
	    {Nil, sel_registerName("screen"), "@16@0:8", (IMP)itemscreen,
	     NULL, NULL}};
	Method method;
	Class class;
	int i;

	if (!admitted())
		return 0;
	for (i = 0; i < HOOK_COUNT; ++i) {
		class =
		    i == ALLOC
		        ? object_getClass(objc_getClass("NSStatusBarWindow"))
		    : i == CELL_ITEM ? objc_getClass("NSStatusBarButtonCell")
		                     : NSStatusItem.class;
		method = class_getInstanceMethod(class, table[i].selector);
		if (!method ||
		    strcmp(method_getTypeEncoding(method), table[i].encoding))
			return 0;
	}
	if (!items)
		items = [NSHashTable weakObjectsHashTable];
	if (!cells)
		cells = [NSMapTable weakToWeakObjectsMapTable];
	for (i = 0; i < HOOK_COUNT; ++i) {
		if (hooks[i].method)
			continue;
		hooks[i] = table[i];
		class =
		    i == ALLOC
		        ? object_getClass(objc_getClass("NSStatusBarWindow"))
		    : i == CELL_ITEM ? objc_getClass("NSStatusBarButtonCell")
		                     : NSStatusItem.class;
		method = class_getInstanceMethod(class, table[i].selector);
		if (i == ALLOC) {
			class_addMethod(class, table[i].selector,
			                method_getImplementation(method),
			                table[i].encoding);
			method =
			    class_getInstanceMethod(class, table[i].selector);
		}
		hooks[i].method = method;
		hooks[i].original =
		    method_setImplementation(method, table[i].replacement);
	}
	changed = callback;
	customviews = custom;
	active = 1;
	return 1;
}

NSArray *
mak4_status_lifecycle_items(void)
{
	return items.allObjects;
}

void
mak4_status_lifecycle_place(NSStatusItem *item, NSRect frame)
{
	NSMutableDictionary *entry = state(item);

	if (!entry || !isfinite(NSMinX(frame)) || !isfinite(NSMinY(frame)) ||
	    !isfinite(NSWidth(frame)) || !isfinite(NSHeight(frame)) ||
	    NSIsEmptyRect(frame))
		return;
	entry[@"slot"] = [NSValue valueWithRect:frame];
	mak4_status_model_place((__bridge void *)entry[@"modelWindow"],
	    frame.origin.x, frame.origin.y, frame.size.width, frame.size.height);
}

int
mak4_status_lifecycle_retire(NSStatusItem *item)
{
	NSWindow *window;
	NSView *content;
	id registration;
	NSMutableDictionary *entry;
	NSMutableArray *constraints;
	int custom, context;

	if (!active || !NSThread.isMainThread || state(item))
		return 0;
	window = object_getIvar(item, windowfield);
	content = ((id(*)(id, SEL))objc_msgSend)(item,
	    sel_registerName("view"));
	custom = content != nil;
	if (content) {
		if (!customviews)
			return 0;
	} else {
		if (item.class != NSStatusItem.class)
			return 0;
		content = item.button;
	}
	registration = object_getIvar(item, cgsfield);
	if (!window || !content)
		return 0;
	context = mak4_status_requires_window(content);
	if ((custom || context) &&
	    !mak4_status_model_hold((__bridge void *)window))
		return 0;
	constraints = [NSMutableArray new];
	if (!context)
		for (NSLayoutConstraint *constraint in content.constraints)
			if (constraint.active && constraint.firstItem == content &&
			    !constraint.secondItem)
				[constraints addObject:constraint];
	@try {
		[NSLayoutConstraint deactivateConstraints:constraints];
		[window setStatusBarView:nil];
		if (!context)
			manual(content);
		track(item);
		state(item)[@"constraints"] = constraints;
		state(item)[@"ownedModel"] = @(custom);
		state(item)[@"modelContext"] = @(context);
		if (custom || context)
			state(item)[@"modelWindow"] = window;
		syncitem(item);
		((void (*)(id, SEL, BOOL))objc_msgSend)(registration,
		    @selector(setInstalled:), NO);
		((void (*)(id, SEL))objc_msgSend)(item,
		    sel_registerName("_removeAllReplicants"));
		object_setIvarWithStrongDefault(item, windowfield, nil);
		[window close];
		object_setIvarWithStrongDefault(item, cgsfield, nil);
	} @catch (NSException *exception) {
		entry = objc_getAssociatedObject(item, statekey());
		entry[@"restoring"] = @YES;
		object_setIvarWithStrongDefault(item, windowfield, window);
		if (custom || context)
			mak4_status_model_awake((__bridge void *)window);
		object_setIvarWithStrongDefault(item, cgsfield, registration);
		[content removeFromSuperview];
		[window setStatusBarView:content];
		[NSLayoutConstraint activateConstraints:constraints];
		((void (*)(id, SEL))hooks[WAKE].original)(item,
		    sel_registerName("_wakeStatusItem"));
		if ([content isKindOfClass:NSButton.class])
			[cells removeObjectForKey:[(NSButton *)content cell]];
		[items removeObject:item];
		objc_setAssociatedObject(item, statekey(), nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		if (custom || context)
			mak4_status_model_forget((__bridge void *)window);
		fprintf(stderr, "Status retirement: %s\n",
		    exception.reason.UTF8String);
		return 0;
	}
	state(item)[@"retiredWindow"] = window;
	disposebackings(item);
	if (context && !mak4_status_model_context((__bridge void *)window)) {
		restoreitems(@[ item ]);
		return 0;
	}
	notify();
	return 1;
}

/*
 * An inert item draws nothing anywhere, so it also gives up its window: both
 * native fields are cleared, the view taken out (its width changes would
 * resize the dead window, and Control Centre's frame-change handler then
 * locks focus on the view, which raises), the window is closed and its
 * WindowServer window terminated. A window that cannot be terminated is put back, so the item
 * only stays inert. An owner left without windows (Control Centre once its
 * clock goes) would be ended by AppKit's automatic termination, which
 * launchd does not restart: it is disabled while a window is detached.
 */
static void
detach(NSStatusItem *item)
{
	NSWindow *window = object_getIvar(item, windowfield);
	id registration = object_getIvar(item, cgsfield);
	SEL content = sel_registerName("setStatusBarView:");
	NSView *view;
	BOOL visible, released;

	if (!window || [detached objectForKey:item])
		return;
	view = ((id(*)(id, SEL))objc_msgSend)(item, sel_registerName("view")) ?:
	    item.button;
	if (!view || ![window respondsToSelector:content])
		return;
	visible = window.visible;
	released = window.releasedWhenClosed;
	@try {
		window.releasedWhenClosed = NO;
		object_setIvarWithStrongDefault(item, windowfield, nil);
		object_setIvarWithStrongDefault(item, cgsfield, nil);
		((void (*)(id, SEL, id))objc_msgSend)(window, content, nil);
		[window close];
		if (mak4_status_window_term((__bridge void *)item,
		    (__bridge void *)window) == 1) {
			if (!detached)
				detached = [NSMapTable weakToStrongObjectsMapTable];
			[NSProcessInfo.processInfo
			    disableAutomaticTermination:@"mak4 status window"];
			[detached setObject:@{@"window": window, @"view": view}
			    forKey:item];
			return;
		}
	} @catch (NSException *exception) {
		fprintf(stderr, "Status inert window: %s\n",
		    exception.reason.UTF8String);
	}
	object_setIvarWithStrongDefault(item, windowfield, window);
	object_setIvarWithStrongDefault(item, cgsfield, registration);
	window.releasedWhenClosed = released;
	((void (*)(id, SEL, id))objc_msgSend)(window, content, view);
	if (visible)
		[window orderFront:nil];
}

void
mak4_status_lifecycle_inert(NSStatusItem *item)
{
	if (!active || !item)
		return;
	if (!inert)
		inert = [NSHashTable weakObjectsHashTable];
	[inert addObject:item];
	((void (*)(id, SEL))objc_msgSend)(item,
	    sel_registerName("_removeAllReplicants"));
	detach(item);
}

/*
 * The terminated window cannot serve again (woken, the status bar neither
 * places nor recognises it): the item gets a fresh status window holding the
 * same view, and waking the item registers it, as when the status bar
 * creates one. Until that window is registered the item stays detached, so a
 * failure can be retried.
 */
int
mak4_status_lifecycle_active(NSStatusItem *item)
{
	NSDictionary *saved = item ? [detached objectForKey:item] : nil;
	NSWindow *window = saved[@"window"], *fresh = nil;
	NSView *view = saved[@"view"];
	NSRect frame = view.frame;
	SEL content = sel_registerName("setStatusBarView:");

	[inert removeObject:item];
	if (!saved)
		return 1;
	@try {
		fresh = ((id(*)(id, SEL, id))objc_msgSend)(
		    [NSClassFromString(@"NSStatusBarWindow") alloc],
		    sel_registerName("initForStatusItem:"), item);
		if (fresh) {
			fresh.title = window.title;
			object_setIvarWithStrongDefault(item, windowfield,
			    fresh);
			((void (*)(id, SEL, id))objc_msgSend)(fresh, content,
			    view);
			if (item.length == NSVariableStatusItemLength)
				view.frame = frame;
			((void (*)(id, SEL))objc_msgSend)(item,
			    sel_registerName("_adjustLength"));
			((void (*)(id, SEL))objc_msgSend)(item,
			    sel_registerName("_wakeStatusItem"));
		}
	} @catch (NSException *exception) {
		fprintf(stderr, "Status inert window: %s\n",
		    exception.reason.UTF8String);
	}
	if (fresh && object_getIvar(item, cgsfield)) {
		[detached removeObjectForKey:item];
		[NSProcessInfo.processInfo
		    enableAutomaticTermination:@"mak4 status window"];
		return 1;
	}
	[inert addObject:item];
	if (!fresh)
		return 0;
	@try {
		((void (*)(id, SEL, BOOL))objc_msgSend)(
		    object_getIvar(item, cgsfield), @selector(setInstalled:),
		    NO);
		((void (*)(id, SEL))objc_msgSend)(item,
		    sel_registerName("_removeAllReplicants"));
		((void (*)(id, SEL, id))objc_msgSend)(fresh, content, nil);
		fresh.releasedWhenClosed = NO;
		[fresh close];
	} @catch (NSException *exception) {
		fprintf(stderr, "Status inert window: %s\n",
		    exception.reason.UTF8String);
	}
	object_setIvarWithStrongDefault(item, windowfield, nil);
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	return 0;
}

NSDictionary *
mak4_status_lifecycle_state(NSStatusItem *item)
{
	disposebackings(item);
	syncitem(item);
	return state(item);
}

void
mak4_status_lifecycle_sync(NSArray *entries,
                           const struct Mak4StatusLifecycleCalls *calls)
{
	NSArray *snapshot = items.allObjects;
	NSMutableDictionary *record;
	NSView *root;
	NSButton *button;
	Class original, proxy, celloriginal, cellproxy;
	id entry;
	struct Mak4StatusEntry *data;
	NSStatusItem *owner;
	int found, modified = 0;

	for (id candidate in [entries copy]) {
		data = calls->data(candidate);
		if (!data->lifecycle)
			continue;
		owner = data->item;
		record = state(owner);
		if (![snapshot containsObject:owner] || record[@"root"] != data->root)
		{
			calls->remove(candidate);
			modified = 1;
		}
	}
	for (NSStatusItem *item in snapshot) {
		record = (id)mak4_status_lifecycle_state(item);
		if (!record || !(root = record[@"root"]))
			continue;
		found = 0;
		for (id candidate in entries)
			if (calls->data(candidate)->item == item)
				found = 1;
		if (found)
			continue;
		entry = calls->create();
		if (!entry)
			[NSException raise:NSMallocException
			    format:@"Cannot create status entry"];
		data = calls->data(entry);
		button = [record[@"view"] isKindOfClass:NSButton.class]
		             ? record[@"view"]
		             : nil;
		data->item = item;
		data->root = root;
		data->button = button;
		data->raster = data->lifecycle = data->dirty = YES;
		data->identity = [record[@"identity"] unsignedLongLongValue];
		data->sequence = [record[@"sequence"] unsignedLongLongValue];
		data->observers = [NSMutableArray new];
		data->savedFrame = root.frame;
		data->savedButtonFrame = button.frame;
		data->savedPosts = root.postsFrameChangedNotifications;
		data->savedTranslates = root.translatesAutoresizingMaskIntoConstraints;
		data->savedMask = root.autoresizingMask;
		data->savedAppearance = root.appearance;
		if (button) {
			original = object_getClass(button);
			proxy = calls->buttonproxy(original);
			celloriginal = object_getClass(button.cell);
			cellproxy = calls->cellproxy(celloriginal);
			data->buttonClass = original;
			data->proxy = proxy;
			data->cellClass = celloriginal;
			data->cellProxy = cellproxy;
			if (proxy)
				object_setClass(button, proxy);
			if (cellproxy)
				object_setClass(button.cell, cellproxy);
		}
		root.postsFrameChangedNotifications = YES;
		objc_setAssociatedObject(
		    root, sel_registerName("mak4WindowlessTray"), @YES,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		calls->add(entry);
		modified = 1;
	}
	if (modified)
		[NSNotificationCenter.defaultCenter postNotificationName:
		    @"org.mak4.status-items.changed" object:nil];
}

static int
restoreitems(NSArray *restore)
{
	NSMutableDictionary *entry;
	NSWindow *window;
	NSView *view;
	NSValue *savedframe;
	NSRect frame;

	@try {
		for (NSStatusItem *item in restore) {
			entry = objc_getAssociatedObject(item, statekey());
			window = entry[@"modelWindow"];
			if (!window)
				window = [[objc_getClass("NSStatusBarWindow") alloc]
				    initForStatusItem:item];
			if (!window)
				@throw [NSException
				    exceptionWithName:@"Mak4StatusRestore"
				               reason:@"Cannot allocate "
				                      @"native status window"
				             userInfo:nil];
			entry[@"restoreWindow"] = window;
		}
		for (NSStatusItem *item in restore) {
			entry = objc_getAssociatedObject(item, statekey());
			entry[@"restoring"] = @YES;
			window = entry[@"restoreWindow"];
			view =
			    entry[@"view"] ?: object_getIvar(item, viewfield);
			object_setIvarWithStrongDefault(item, windowfield,
			                                window);
			if (entry[@"modelWindow"])
				mak4_status_model_awake((__bridge void *)window);
			[view removeFromSuperview];
			savedframe = entry[@"frame"];
			if (savedframe) {
				frame = savedframe.rectValue;
				if (![entry[@"ownedModel"] boolValue])
					frame.size.width = NSWidth(view.frame);
				view.frame = frame;
			}
			[window setStatusBarView:view];
			if (item.length == NSVariableStatusItemLength &&
			    savedframe)
				view.frame = frame;
			[NSLayoutConstraint
			    activateConstraints:entry[@"constraints"]];
		}
		for (NSStatusItem *item in restore) {
			((void (*)(id, SEL))hooks[ADJUST].original)(
			    item, sel_registerName("_adjustLength"));
			((void (*)(id, SEL))hooks[WAKE].original)(
			    item, sel_registerName("_wakeStatusItem"));
		}
	} @catch (NSException *exception) {
		for (NSStatusItem *item in restore) {
			entry = objc_getAssociatedObject(item, statekey());
			window = entry[@"restoreWindow"];
			if (!window)
				continue;
			view =
			    entry[@"view"] ?: object_getIvar(item, viewfield);
			((void (*)(id, SEL, BOOL))objc_msgSend)(
			    object_getIvar(item, cgsfield),
			    @selector(setInstalled:), NO);
			((void (*)(id, SEL))objc_msgSend)(item,
			    sel_registerName("_removeAllReplicants"));
			[window setStatusBarView:nil];
			[NSLayoutConstraint deactivateConstraints:
			    entry[@"constraints"]];
			if (![entry[@"modelContext"] boolValue])
				manual(view);
			[view removeFromSuperview];
			if (entry[@"modelWindow"])
				mak4_status_model_pause((__bridge void *)window);
			[window close];
			object_setIvarWithStrongDefault(item, windowfield,
			                                nil);
			object_setIvarWithStrongDefault(item, cgsfield, nil);
			entry[@"restoring"] = @NO;
			entry[@"retiredWindow"] = window;
			disposebackings(item);
			[entry removeObjectForKey:@"restoreWindow"];
			syncitem(item);
		}
		fprintf(stderr, "Status restoration: %s\n",
		        exception.reason.UTF8String);
		return 0;
	}
	for (NSStatusItem *item in restore) {
		entry = objc_getAssociatedObject(item, statekey());
		mak4_status_model_forget((__bridge void *)entry[@"modelWindow"]);
		if ([entry[@"view"] isKindOfClass:NSButton.class])
			[cells removeObjectForKey:[entry[@"view"] cell]];
		objc_setAssociatedObject(item, statekey(), nil,
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		[items removeObject:item];
	}
	return 1;
}

int
mak4_status_lifecycle_unhook(void)
{
	int i, restored = 1;

	if (!restoreitems(items.allObjects))
		return 0;
	for (NSStatusItem *item in detached.keyEnumerator.allObjects)
		restored &= mak4_status_lifecycle_active(item);
	if (!restored)
		return 0;
	mak4_status_model_unhook();
	active = 0;
	changed = NULL;
	[items removeAllObjects];
	[inert removeAllObjects];
	[cells removeAllObjects];
	for (i = HOOK_COUNT - 1; i >= 0; --i) {
		if (hooks[i].method &&
		    method_getImplementation(hooks[i].method) ==
		        hooks[i].replacement) {
			method_setImplementation(hooks[i].method,
			                         hooks[i].original);
			hooks[i].method = NULL;
		}
	}
	return 1;
}
