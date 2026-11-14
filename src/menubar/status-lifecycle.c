#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "status-lifecycle.h"
#include "status-contract.h"
#include "status-model.h"
#include "status-canvas.h"
#include "status-entry.h"
#include "status-order-key.h"

/* NSSquareStatusItemLength, NSVariableStatusItemLength. */
#define SQUARE (-2.0)
#define VARIABLE (-1.0)

enum {
	WINDOW_INIT,
	INIT,
	WAKE,
	SCENE_WAKE,
	LOCAL_WAKE,
	SCENE_REQUEST,
	SCENE_CONNECT,
	VARIANT_CONNECT,
	REPLICANTS,
	ADJUST,
	VISIBLE,
	VIEW,
	NAME,
	SCENE_NAME,
	UNINSTALL,
	AUTOSAVE,
	CELL_ITEM,
	FRAME,
	SCREEN,
	HOOK_COUNT
};
struct Hook {
	Class class;
	const char *selector;
	const char *encoding;
	IMP replacement, original;
	Method method;
};

typedef id (*Init)(id, SEL, id, double, long, long, id);

extern id NSApp;

static struct Hook hooks[HOOK_COUNT];
static Ivar windowfield, viewfield;
static Ivar sceneinvalid, sceneidentifier;
static id items, inert;	/* owned weak NSHashTables */
/* Inert item -> its detached window. */
static id detached;	/* owned NSMapTable */
static id stopping;
static id cells;	/* owned NSMapTable: weak cell -> weak item */
static void (*changed)(void);
static int active, sizing, customviews, constructing;
static char lifecycle_error[192];

const char *
mak4_status_lifecycle_error(void)
{
	return lifecycle_error;
}

static int
reject(const char *reason)
{
	snprintf(lifecycle_error, sizeof(lifecycle_error), "%s", reason);
	return 0;
}
static int restoreitems(id restore);
static id initializewindow(id self, SEL selector, id item);
static id initialize(id self, SEL selector, id bar, double length,
    long priority, long order, id activeitem);

/* Dictionary access with heap-string keys (objc.h STR). */
static id
get(id dictionary, const char *key)
{
	return dictionary ? MSG1(id, dictionary, "objectForKey:", id, STR(key)) :
	    0;
}

static void
put(id dictionary, const char *key, id value)
{
	MSG2(void, dictionary, "setObject:forKey:", id, value, id, STR(key));
}

static void
drop(id dictionary, const char *key)
{
	MSG1(void, dictionary, "removeObjectForKey:", id, STR(key));
}

static int
yes(id value)
{
	return value && MSG(BOOL, value, "boolValue");
}

static id
flag(int value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, value != 0);
}

static int
kind(id object, const char *name)
{
	return object && MSG1(BOOL, object, "isKindOfClass:", id, CLS(name));
}

static unsigned long
count(id collection)
{
	return collection ? MSG(unsigned long, collection, "count") : 0;
}

static id
at(id array, unsigned long i)
{
	return MSG1(id, array, "objectAtIndex:", unsigned long, i);
}

static int
mainthread(void)
{
	return MSG(BOOL, CLS("NSThread"), "isMainThread");
}

static id
getter(id object, const char *name)
{
	return MSG(id, object, name);
}

int
mak4_status_requires_window(id view)
{
	return mak4_status_view_requires_window(view);
}

static const void *
statekey(void)
{
	return sel_registerName("mak4StatusLifecycleState");
}

static id
state(id item)
{
	id entry;

	entry = active ? objc_getAssociatedObject(item, statekey()) : 0;
	return yes(get(entry, "restoring")) ? 0 : entry;
}

struct Dispose {
	id item, entry, window;
};

static void
disposework(void *context)
{
	struct Dispose *d = context;

	if (get(d->entry, "modelWindow") ?
	    mak4_status_model_dispose(d->item, d->window) :
	    mak4_status_dispose_backings(d->item, d->window) != 0) {
		if (yes(get(d->entry, "modelContext")) &&
		    !mak4_status_model_attach(d->window, get(d->entry, "root")))
			return;
		drop(d->entry, "retiredWindow");
	}
}

static void
disposebackings(id item)
{
	struct Dispose d = {item, state(item), 0};

	d.window = get(d.entry, "retiredWindow");
	if (!d.window || yes(get(d.entry, "disposing")))
		return;
	put(d.entry, "disposing", flag(1));
	CFRetain(d.window);
	if (mak4_try(disposework, &d)) {
		if (yes(get(d.entry, "modelContext")))
			mak4_status_model_detach(d.window);
		fprintf(stderr, "Status backing disposal failed\n");
	}
	CFRelease(d.window);
	drop(d.entry, "disposing");
}

static int
admitted(void)
{
	Class item = objc_getClass("NSStatusItem");

	if (!mak4_status_contract())
		return 0;
	windowfield = class_getInstanceVariable(item, "_fWindow");
	viewfield = class_getInstanceVariable(item, "_fView");
	return 1;
}

static void
notify(void)
{
	if (active && changed)
		changed();
}

static void
track(id item)
{
	const void *key = sel_registerName("mak4StatusLifecycleNextIdentity");
	uint64_t identity;
	id entry, window, value;
	long number;

	if (state(item))
		return;
	value = objc_getAssociatedObject(NSApp, key);
	identity = value ? MSG(unsigned long long, value,
	    "unsignedLongLongValue") : 0;
	if (identity < UINT64_C(0x100000000))
		identity = UINT64_C(0x100000000);
	if (identity == INT64_MAX)
		abort();
	objc_setAssociatedObject(NSApp, key, MSG1(id, CLS("NSNumber"),
	    "numberWithUnsignedLongLong:", unsigned long long, identity + 1),
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	window = object_getIvar(item, windowfield);
	number = window ? MSG(long, window, "windowNumber") : 0;
	entry = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	put(entry, "identity", MSG1(id, CLS("NSNumber"),
	    "numberWithUnsignedLongLong:", unsigned long long, identity));
	put(entry, "sequence", MSG1(id, CLS("NSNumber"),
	    "numberWithUnsignedLongLong:", unsigned long long,
	    mak4_status_order_key(item, number > 0 ? (uint64_t)number : 0,
	    identity)));
	objc_setAssociatedObject(item, statekey(), entry,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG1(void, items, "addObject:", id, item);
}

static void
manual(id view)
{
	MSG1(void, view, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
	    YES);
}

/* Resets the flag while an exception unwinds too, as @finally did. */
static void
unflag(int **flagp)
{
	**flagp = 0;
}

static id
selfconstraints(id view)
{
	id saved = MSG(id, CLS("NSMutableArray"), "array");
	id constraints = getter(view, "constraints"), constraint;
	unsigned long i;

	for (i = 0; i < count(constraints); i++) {
		constraint = at(constraints, i);
		if (MSG(BOOL, constraint, "isActive") &&
		    MSG(id, constraint, "firstItem") == view &&
		    !MSG(id, constraint, "secondItem"))
			MSG1(void, saved, "addObject:", id, constraint);
	}
	return saved;
}

/*
 * Layout state of a swapped view: its active self constraints and its
 * translatesAutoresizingMaskIntoConstraints flag, both kept in the entry.
 * savelayout records and deactivates the constraints of view (none when
 * view is 0); restorelayout puts the flag back, applies frame if given,
 * then reactivates constraints.
 */
static id
savelayout(id entry, id view)
{
	id saved = selfconstraints(view);

	put(entry, "constraints", saved);
	MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id,
	    saved);
	return saved;
}

static void
restorelayout(id view, id entry, id constraints, const CGRect *frame)
{
	id saved = get(entry, "translates");

	if (saved)
		MSG1(void, view,
		    "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    yes(saved));
	if (frame)
		MSG1(void, view, "setFrame:", CGRect, *frame);
	MSG1(void, CLS("NSLayoutConstraint"), "activateConstraints:", id,
	    constraints);
}

static void
resize(id item, id entry)
{
	id content, root, button, previous, cell;
	CGRect frame;
	CGSize size;
	CGFloat width, thickness;
	int context;

	content = getter(item, "view");
	button = content ? 0 : getter(item, "button");
	if (!content)
		content = button;
	if (!content)
		return;
	if ((previous = get(entry, "view")) != content) {
		context = mak4_status_requires_window(content);
		if (previous) {
			restorelayout(previous, entry,
			    get(entry, "constraints"), 0);
			savelayout(entry, context ? 0 : content);
		}
		if (kind(previous, "NSButton") && (cell = getter(previous, "cell")))
			MSG1(void, cells, "removeObjectForKey:", id, cell);
		MSG(void, get(entry, "root"), "removeFromSuperview");
		put(entry, "view", content);
		put(entry, "frame", MSG1(id, CLS("NSValue"), "valueWithRect:",
		    CGRect, MSG(CGRect, content, "frame")));
		if (button)
			drop(entry, "translates");
		else
			put(entry, "translates", flag(MSG(BOOL, content,
			    "translatesAutoresizingMaskIntoConstraints")));
		if (!context)
			manual(content);
		if (button) {
			root = MSG1(id, MSG(id, CLS("NSView"), "alloc"),
			    "initWithFrame:", CGRect, CGRectMake(0, 0, 22, 22));
			MSG1(void, root, "addSubview:", id, button);
			MSG2(void, cells, "setObject:forKey:", id, item, id,
			    getter(button, "cell"));
			put(entry, "root", root);
			CFRelease(root);
		} else
			put(entry, "root", content);
	}
	root = get(entry, "root");
	if (button)
		manual(button);
	if (button && MSG(id, button, "superview") != root)
		MSG1(void, root, "addSubview:", id, button);
	thickness = MSG(CGFloat, getter(item, "statusBar"), "thickness");
	if (!(thickness > 0))
		thickness = 22;
	width = MSG(CGFloat, item, "length");
	if (width == SQUARE)
		width = thickness;
	else if (width == VARIABLE)
		width = button ? MSG(CGSize, getter(button, "cell"),
		    "cellSize").width : MSG(CGRect, content, "frame").size.width;
	if (!(width > 0))
		width = 1;
	frame = CGRectMake(0, 0, width, button ? thickness :
	    MSG(CGRect, content, "frame").size.height);
	size = MSG(CGRect, root, "frame").size;
	if (!CGSizeEqualToSize(size, frame.size))
		MSG1(void, root, "setFrameSize:", CGSize, frame.size);
	if (button && !CGRectEqualToRect(MSG(CGRect, button, "frame"), frame))
		MSG1(void, button, "setFrame:", CGRect, frame);
}

static void
syncitem(id item)
{
	id entry = state(item);
	int unused = 0, *guard __attribute__((cleanup(unflag))) = &unused;

	if (!entry || sizing || yes(get(entry, "removed")))
		return;
	guard = &sizing;
	sizing = 1;
	resize(item, entry);
}

static id
initializewindow(id self, SEL selector, id item)
{
	if (mainthread() && constructing && active) {
		MSG(void, self, "release");
		return 0;
	}
	return ((id (*)(id, SEL, id))hooks[WINDOW_INIT].original)(self,
	    selector, item);
}

/* Subclass initializers may read the native window after calling super. */
static int
inheritedinit(Class class)
{
	Class base = objc_getClass("NSStatusItem");
	Method *methods;
	const char *name;
	unsigned count, i;
	int inherited;

	for (; class && class != base; class = class_getSuperclass(class)) {
		if (class == objc_getClass("NSStatusItemReplicant"))
			return 0;
		if (class == objc_getClass("NSSceneStatusItem") ||
		    class == objc_getClass("NSLocalStatusItem"))
			continue;
		methods = class_copyMethodList(class, &count);
		inherited = 1;
		for (i = 0; i < count; i++) {
			name = sel_getName(method_getName(methods[i]));
			if (!strncmp(name, "init", 4) || !strncmp(name, "_init", 5))
				inherited = 0;
		}
		free(methods);
		if (!inherited)
			return 0;
	}
	return class == base;
}

struct Constructing {
	int previous;
};

static void
constructed(struct Constructing *c)
{
	constructing = c->previous;
}

static id
initialize(id self, SEL selector, id bar, double length, long priority,
    long order, id activeitem)
{
	id item;
	int taking;

	if (!mainthread())
		return ((Init)hooks[INIT].original)(self, selector, bar, length,
		    priority, order, activeitem);
	taking = active && !activeitem && inheritedinit(object_getClass(self));
	{
		struct Constructing c __attribute__((cleanup(constructed))) =
		    {constructing};

		constructing = taking;
		item = ((Init)hooks[INIT].original)(self, selector, bar, length,
		    priority, order, activeitem);
	}
	if (taking && item && !object_getIvar(item, windowfield))
		track(item);
	return item;
}

static void
wakeitem(id self, SEL selector, int hook)
{
	if (state(self) || (inert &&
	    MSG1(BOOL, inert, "containsObject:", id, self))) {
		notify();
		return;
	}
	((void (*)(id, SEL))hooks[hook].original)(self, selector);
}

static void
wake(id self, SEL selector)
{
	wakeitem(self, selector, WAKE);
}

static void
scenewake(id self, SEL selector)
{
	wakeitem(self, selector, SCENE_WAKE);
}

static void
localwake(id self, SEL selector)
{
	wakeitem(self, selector, LOCAL_WAKE);
}

static int
sceneretired(id item)
{
	return (mainthread() && item == stopping) || state(item) || (inert &&
	    MSG1(BOOL, inert, "containsObject:", id, item));
}

static void
requestscene(id self, SEL selector)
{
	if (!sceneretired(self))
		((void (*)(id, SEL))hooks[SCENE_REQUEST].original)(self, selector);
}

static BOOL
connectscene(id self, SEL selector, id scene)
{
	int hook = selector == method_getName(hooks[SCENE_CONNECT].method) ?
	    SCENE_CONNECT : VARIANT_CONNECT;

	return !sceneretired(self) &&
	    ((BOOL (*)(id, SEL, id))hooks[hook].original)(self, selector, scene);
}

static void
replicants(id self, SEL selector)
{
	if (state(self))
		return;
	if (MSG1(BOOL, inert, "containsObject:", id, self)) {
		MSG(void, self, "_removeAllReplicants");
		return;
	}
	((void (*)(id, SEL))hooks[REPLICANTS].original)(self, selector);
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
	((void (*)(id, SEL, BOOL))hooks[VISIBLE].original)(self, selector, value);
	/* Hosted window-backed items are untracked but still change the
	 * layout. */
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
scenename(id self, SEL selector, id value)
{
	((void (*)(id, SEL, id))hooks[SCENE_NAME].original)(self, selector,
	    value);
	notify();
}

static CGRect slotof(id entry);

static void
setview(id self, SEL selector, id value)
{
	id entry, model, single;
	CGRect slot;

	((void (*)(id, SEL, id))hooks[VIEW].original)(self, selector, value);
	if (!(entry = state(self)))
		return;
	model = get(entry, "modelWindow");
	if (value && !customviews) {
		syncitem(self);
		single = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, self);
		restoreitems(single);
		notify();
		return;
	}
	if (value && mak4_status_requires_window(value) && !model) {
		model = mak4_status_model_create(self);
		if (!model) {
			syncitem(self);
			single = MSG1(id, CLS("NSArray"), "arrayWithObject:",
			    id, self);
			restoreitems(single);
			notify();
			return;
		}
		put(entry, "modelWindow", model);
		put(entry, "ownedModel", flag(1));
	}
	syncitem(self);
	if ((entry = state(self)) && (model = get(entry, "modelWindow"))) {
		put(entry, "modelContext",
		    flag(mak4_status_requires_window(value)));
		mak4_status_model_detach(model);
		if (yes(get(entry, "modelContext"))) {
			if (!mak4_status_model_attach(model, get(entry, "root"))) {
				single = MSG1(id, CLS("NSArray"),
				    "arrayWithObject:", id, self);
				restoreitems(single);
				notify();
				return;
			}
			slot = slotof(entry);
			if (slot.size.width > 0 && slot.size.height > 0)
				mak4_status_model_place(model, slot.origin.x,
				    slot.origin.y, slot.size.width,
				    slot.size.height);
		}
	}
	notify();
}

static void
uninstall(id self, SEL selector)
{
	id entry;

	if (mainthread() && self == stopping) {
		((void (*)(id, SEL))hooks[UNINSTALL].original)(self, selector);
		return;
	}
	entry = state(self);
	if (entry) {
		mak4_status_model_detach(get(entry, "modelWindow"));
		drop(entry, "modelWindow");
		drop(entry, "retiredWindow");
		put(entry, "removed", flag(1));
		MSG1(void, items, "removeObject:", id, self);
		notify();
	}
	((void (*)(id, SEL))hooks[UNINSTALL].original)(self, selector);
	/* Removal is final: unhooking must not give the item a window. */
	if (inert)
		MSG1(void, inert, "removeObject:", id, self);
	if (detached && MSG1(id, detached, "objectForKey:", id, self)) {
		MSG1(void, detached, "removeObjectForKey:", id, self);
		MSG1(void, MSG(id, CLS("NSProcessInfo"), "processInfo"),
		    "enableAutomaticTermination:", id, STR("mak4 status window"));
	}
}

static void
unstopping(id *previous)
{
	stopping = *previous;
}

static void
stopnative(id item)
{
	id previous __attribute__((cleanup(unstopping))) = stopping;
	int scene = kind(item, "NSSceneStatusItem");

	if (!scene && !kind(item, "NSLocalStatusItem"))
		return;
	stopping = item;
	MSG(void, item, "_uninstall");
	if (scene) {
		/* A later wake must request a new scene. The cancelled
		 * request can still deliver a connection callback. */
		object_setIvarWithStrongDefault(item, sceneidentifier, nil);
		*((BOOL *)((char *)item + ivar_getOffset(sceneinvalid))) = NO;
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
	id item = active && cells ? MSG1(id, cells, "objectForKey:", id, self) :
	    0;

	return item ? item :
	    ((id (*)(id, SEL))hooks[CELL_ITEM].original)(self, selector);
}

static CGRect
slotof(id entry)
{
	return MSG(CGRect, get(entry, "slot"), "rectValue");
}

static CGRect
approximatedframe(id self, SEL selector)
{
	id entry = state(self);

	if (entry)
		return slotof(entry);
	return ((CGRect (*)(id, SEL))hooks[FRAME].original)(self, selector);
}

static id
itemscreen(id self, SEL selector)
{
	id entry = state(self), screens, screen, selected = 0;
	CGRect slot, intersection;
	CGFloat area, largest = 0;
	unsigned long i;

	if (!entry)
		return ((id (*)(id, SEL))hooks[SCREEN].original)(self, selector);
	slot = slotof(entry);
	screens = MSG(id, CLS("NSScreen"), "screens");
	for (i = 0; i < count(screens); i++) {
		screen = at(screens, i);
		intersection = CGRectIntersection(slot, MSG(CGRect, screen,
		    "frame"));
		if (CGRectIsNull(intersection))
			continue;
		area = intersection.size.width * intersection.size.height;
		if (area > largest) {
			largest = area;
			selected = screen;
		}
	}
	return selected;
}

static Class
hookclass(int i)
{
	if (i == WINDOW_INIT)
		return objc_getClass("NSStatusBarWindow");
	if (i == CELL_ITEM)
		return objc_getClass("NSStatusBarButtonCell");
	if (i == SCENE_WAKE || i == SCENE_NAME ||
	    i == SCENE_REQUEST || i == SCENE_CONNECT || i == VARIANT_CONNECT)
		return objc_getClass("NSSceneStatusItem");
	if (i == LOCAL_WAKE)
		return objc_getClass("NSLocalStatusItem");
	return objc_getClass("NSStatusItem");
}

int
mak4_status_lifecycle_hook(void (*callback)(void), int custom)
{
	const struct Hook table[HOOK_COUNT] = {
	    {Nil, "initForStatusItem:", "@24@0:8@16", (IMP)initializewindow,
	     NULL, NULL},
	    {Nil, "_initWithStatusBar:length:priority:systemInsertOrder:"
	     "activeItem:",
	     "@56@0:8@16d24q32q40@48", (IMP)initialize, NULL, NULL},
	    {Nil, "_wakeStatusItem", "v16@0:8", (IMP)wake, NULL, NULL},
	    {Nil, "_wakeStatusItem", "v16@0:8", (IMP)scenewake, NULL, NULL},
	    {Nil, "_wakeStatusItem", "v16@0:8", (IMP)localwake, NULL, NULL},
	    {Nil, "_requestScene", "v16@0:8", (IMP)requestscene, NULL, NULL},
	    {Nil, "_connectScene:", "B24@0:8@16", (IMP)connectscene, NULL, NULL},
	    {Nil, "_connectVariantViewScene:", "B24@0:8@16", (IMP)connectscene,
	     NULL, NULL},
	    {Nil, "_updateReplicants", "v16@0:8", (IMP)replicants, NULL, NULL},
	    {Nil, "_adjustLength", "v16@0:8", (IMP)adjust, NULL, NULL},
	    {Nil, "setVisible:", "v20@0:8B16", (IMP)visible, NULL, NULL},
	    {Nil, "setView:", "v24@0:8@16", (IMP)setview, NULL, NULL},
	    {Nil, "setAutosaveName:", "v24@0:8@16", (IMP)setname, NULL, NULL},
	    {Nil, "setAutosaveName:", "v24@0:8@16", (IMP)scenename, NULL, NULL},
	    {Nil, "_uninstall", "v16@0:8", (IMP)uninstall, NULL, NULL},
	    {Nil, "_autosavePosition", "v16@0:8", (IMP)autosave, NULL, NULL},
	    {Nil, "_statusItem", "@16@0:8", (IMP)cellitem, NULL, NULL},
	    {Nil, "_approximatedWindowFrame",
	     "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8", (IMP)approximatedframe,
	     NULL, NULL},
	    {Nil, "screen", "@16@0:8", (IMP)itemscreen, NULL, NULL}};
	Method method;
	Class class;
	SEL selector;
	int i;

	lifecycle_error[0] = 0;
	if (!admitted())
		return reject("native item fields or window accessor contract");
	sceneinvalid = class_getInstanceVariable(hookclass(SCENE_WAKE), "_invalid");
	sceneidentifier = class_getInstanceVariable(hookclass(SCENE_WAKE),
	    "_sceneIdentifier");
	if (!sceneinvalid || strcmp(ivar_getTypeEncoding(sceneinvalid), "B") ||
	    !sceneidentifier || strcmp(ivar_getTypeEncoding(sceneidentifier),
	    "@\"NSString\""))
		return reject("native scene fields contract");
	for (i = 0; i < HOOK_COUNT; ++i) {
		class = hookclass(i);
		selector = sel_registerName(table[i].selector);
		method = class_getInstanceMethod(class, selector);
		if (!method ||
		    strcmp(method_getTypeEncoding(method), table[i].encoding)) {
			snprintf(lifecycle_error, sizeof(lifecycle_error),
			    "%s %s encoding %s", class_getName(class),
			    table[i].selector, method ?
			    method_getTypeEncoding(method) : "missing");
			return 0;
		}
		if (class != hookclass(WAKE) && class_getInstanceMethod(
		    class_getSuperclass(class), selector) == method) {
			snprintf(lifecycle_error, sizeof(lifecycle_error),
			    "%s %s unexpectedly inherited", class_getName(class),
			    table[i].selector);
			return 0;
		}
	}
	if (!items)
		items = MSG(id, MSG(id, CLS("NSHashTable"),
		    "weakObjectsHashTable"), "retain");
	if (!cells)
		cells = MSG(id, MSG(id, CLS("NSMapTable"),
		    "weakToWeakObjectsMapTable"), "retain");
	for (i = 0; i < HOOK_COUNT; ++i) {
		if (hooks[i].method)
			continue;
		hooks[i] = table[i];
		class = hookclass(i);
		selector = sel_registerName(table[i].selector);
		method = class_getInstanceMethod(class, selector);
		hooks[i].method = method;
		hooks[i].original = method_setImplementation(method,
		    table[i].replacement);
	}
	changed = callback;
	customviews = custom;
	active = 1;
	return 1;
}

id
mak4_status_lifecycle_items(void)
{
	return items ? MSG(id, items, "allObjects") :
	    MSG(id, CLS("NSArray"), "array");
}

void
mak4_status_lifecycle_place(id item, CGRect frame)
{
	id entry = state(item);

	if (!entry || !isfinite(frame.origin.x) || !isfinite(frame.origin.y) ||
	    !isfinite(frame.size.width) || !isfinite(frame.size.height) ||
	    frame.size.width <= 0 || frame.size.height <= 0)
		return;
	put(entry, "slot", MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect,
	    frame));
	mak4_status_model_place(get(entry, "modelWindow"), frame.origin.x,
	    frame.origin.y, frame.size.width, frame.size.height);
}

struct Retire {
	id item, window, content, constraints;
	int custom, context;
};

static void
retirework(void *context)
{
	struct Retire *r = context;
	id entry;

	stopnative(r->item);
	MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id,
	    r->constraints);
	MSG1(void, r->window, "setStatusBarView:", id, 0);
	track(r->item);
	entry = state(r->item);
	put(entry, "constraints", r->constraints);
	put(entry, "ownedModel", flag(r->custom));
	put(entry, "modelContext", flag(r->context));
	if (r->custom || r->context)
		put(entry, "modelWindow", r->window);
	syncitem(r->item);
	MSG(void, r->item, "_removeAllReplicants");
	object_setIvarWithStrongDefault(r->item, windowfield, 0);
	MSG(void, r->window, "close");
}

/* Puts a failed retirement back; the native objects are as they were. */
static void
unretire(struct Retire *r)
{
	id entry = objc_getAssociatedObject(r->item, statekey()), cell;

	if (entry)
		put(entry, "restoring", flag(1));
	object_setIvarWithStrongDefault(r->item, windowfield, r->window);
	if (r->custom || r->context)
		mak4_status_model_awake(r->window);
	MSG(void, r->content, "removeFromSuperview");
	MSG1(void, r->window, "setStatusBarView:", id, r->content);
	restorelayout(r->content, entry, r->constraints, 0);
	MSG(void, r->item, "_wakeStatusItem");
	if (kind(r->content, "NSButton") && (cell = getter(r->content, "cell")))
		MSG1(void, cells, "removeObjectForKey:", id, cell);
	MSG1(void, items, "removeObject:", id, r->item);
	objc_setAssociatedObject(r->item, statekey(), 0,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	if (r->custom || r->context)
		mak4_status_model_forget(r->window);
	fprintf(stderr, "Status retirement failed\n");
}

int
mak4_status_lifecycle_retire(id item)
{
	struct Retire r = {.item = item};
	id single;

	if (!active)
		return 0;
	if (!mainthread())
		return reject("retirement outside main thread");
	if (state(item))
		return reject("item already retired");
	r.window = object_getIvar(item, windowfield);
	r.content = getter(item, "view");
	r.custom = r.content != 0;
	if (r.content) {
		if (!customviews)
			return reject("custom view retirement disabled");
	} else {
		/* Subclass initialization has finished; only construction needs
		 * the inherited-initializer gate. */
		r.content = getter(item, "button");
	}
	if (!r.window || !r.content)
		return reject("missing native window or content");
	r.context = mak4_status_requires_window(r.content);
	if ((r.custom || r.context) && !mak4_status_model_hold(r.window))
		return reject("native window model hold contract");
	r.constraints = selfconstraints(r.context ? 0 : r.content);
	/* The native fields held the only references. */
	CFRetain(r.window);
	MSG(id, r.window, "autorelease");
	if (mak4_try(retirework, &r)) {
		unretire(&r);
		return reject("exception retiring native item");
	}
	put(state(item), "retiredWindow", r.window);
	disposebackings(item);
	if (r.context && !mak4_status_model_context(r.window)) {
		single = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, item);
		restoreitems(single);
		return reject("windowless model context attachment");
	}
	lifecycle_error[0] = 0;
	notify();
	return 1;
}

struct Detach {
	id item, window, view;
	SEL content;
	int done;
};

static void
detachwork(void *context)
{
	struct Detach *d = context;
	id saved, keys[2], values[2];

	stopnative(d->item);
	MSG1(void, d->window, "setReleasedWhenClosed:", BOOL, NO);
	object_setIvarWithStrongDefault(d->item, windowfield, 0);
	((void (*)(id, SEL, id))objc_msgSend)(d->window, d->content, 0);
	MSG(void, d->window, "close");
	if (mak4_status_window_term(d->item, d->window) != 1)
		return;
	if (!detached)
		detached = MSG(id, MSG(id, CLS("NSMapTable"),
		    "weakToStrongObjectsMapTable"), "retain");
	MSG1(void, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	    "disableAutomaticTermination:", id, STR("mak4 status window"));
	keys[0] = STR("window");
	keys[1] = STR("view");
	values[0] = d->window;
	values[1] = d->view;
	saved = MSG3(id, CLS("NSDictionary"), "dictionaryWithObjects:forKeys:"
	    "count:", id *, values, id *, keys, unsigned long, 2);
	MSG2(void, detached, "setObject:forKey:", id, saved, id, d->item);
	d->done = 1;
}

/*
 * An inert item draws nothing anywhere, so it also gives up its window.
 * The view is taken out (its width changes would
 * resize the dead window, and Control Centre's frame-change handler then
 * locks focus on the view, which raises), the window is closed and its
 * WindowServer window terminated. A window that cannot be terminated is put
 * back, so the item only stays inert. An owner left without windows (Control
 * Centre once its clock goes) would be ended by AppKit's automatic
 * termination, which launchd does not restart: it is disabled while a window
 * is detached.
 */
static void
detach(id item)
{
	struct Detach d = {item, object_getIvar(item, windowfield), 0,
	    sel_registerName("setStatusBarView:"), 0};
	BOOL shown, released;

	if (!d.window || (detached && MSG1(id, detached, "objectForKey:", id,
	    item)))
		return;
	d.view = getter(item, "view");
	if (!d.view)
		d.view = getter(item, "button");
	if (!d.view || !MSG1(BOOL, d.window, "respondsToSelector:", SEL,
	    d.content))
		return;
	shown = MSG(BOOL, d.window, "isVisible");
	released = MSG(BOOL, d.window, "isReleasedWhenClosed");
	CFRetain(d.window);
	MSG(id, d.window, "autorelease");
	if (mak4_try(detachwork, &d))
		fprintf(stderr, "Status inert window failed\n");
	if (d.done)
		return;
	object_setIvarWithStrongDefault(item, windowfield, d.window);
	MSG1(void, d.window, "setReleasedWhenClosed:", BOOL, released);
	((void (*)(id, SEL, id))objc_msgSend)(d.window, d.content, d.view);
	if (shown)
		MSG1(void, d.window, "orderFront:", id, 0);
}

int
mak4_status_lifecycle_inert(id item)
{
	if (!active || !item)
		return 0;
	if (!inert)
		inert = MSG(id, MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"),
		    "retain");
	MSG1(void, inert, "addObject:", id, item);
	MSG(void, item, "_removeAllReplicants");
	detach(item);
	return 1;
}

struct Fresh {
	id item, window, view, fresh;
	CGRect frame;
	SEL content;
};

static void
freshwork(void *context)
{
	struct Fresh *f = context;

	f->fresh = MSG1(id, MSG(id, CLS("NSStatusBarWindow"), "alloc"),
	    "initForStatusItem:", id, f->item);
	if (!f->fresh)
		return;
	MSG(id, f->fresh, "autorelease");
	MSG1(void, f->fresh, "setTitle:", id, MSG(id, f->window, "title"));
	object_setIvarWithStrongDefault(f->item, windowfield, f->fresh);
	((void (*)(id, SEL, id))objc_msgSend)(f->fresh, f->content, f->view);
	if (MSG(CGFloat, f->item, "length") == VARIABLE)
		MSG1(void, f->view, "setFrame:", CGRect, f->frame);
	MSG(void, f->item, "_adjustLength");
	MSG(void, f->item, "_wakeStatusItem");
}

static void
unfreshwork(void *context)
{
	struct Fresh *f = context;

	stopnative(f->item);
	MSG(void, f->item, "_removeAllReplicants");
	((void (*)(id, SEL, id))objc_msgSend)(f->fresh, f->content, 0);
	MSG1(void, f->fresh, "setReleasedWhenClosed:", BOOL, NO);
	MSG(void, f->fresh, "close");
}

/*
 * The terminated window cannot serve again (woken, the status bar neither
 * places nor recognises it): the item gets a fresh status window holding the
 * same view, and waking the item registers it, as when the status bar
 * creates one. Until that window is registered the item stays detached, so a
 * failure can be retried.
 */
int
mak4_status_lifecycle_active(id item)
{
	struct Fresh f = {item, 0, 0, 0, CGRectZero,
	    sel_registerName("setStatusBarView:")};
	id saved = item && detached ? MSG1(id, detached, "objectForKey:", id,
	    item) : 0;
	BOOL wasinert = inert && MSG1(BOOL, inert, "containsObject:", id, item);

	if (wasinert)
		MSG1(void, inert, "removeObject:", id, item);
	if (!saved) {
		if (wasinert && object_getIvar(item, windowfield))
			MSG(void, item, "_wakeStatusItem");
		return 1;
	}
	CFRetain(saved);
	MSG(id, saved, "autorelease");
	f.window = get(saved, "window");
	f.view = get(saved, "view");
	f.frame = MSG(CGRect, f.view, "frame");
	if (mak4_try(freshwork, &f))
		fprintf(stderr, "Status inert window failed\n");
	if (f.fresh && getter(f.fresh, "statusItem") == item &&
	    MSG(long, f.fresh, "windowNumber") > 0) {
		MSG1(void, detached, "removeObjectForKey:", id, item);
		MSG1(void, MSG(id, CLS("NSProcessInfo"), "processInfo"),
		    "enableAutomaticTermination:", id, STR("mak4 status window"));
		return 1;
	}
	if (!inert)
		inert = MSG(id, MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"),
		    "retain");
	MSG1(void, inert, "addObject:", id, item);
	if (!f.fresh)
		return 0;
	if (mak4_try(unfreshwork, &f))
		fprintf(stderr, "Status inert window failed\n");
	object_setIvarWithStrongDefault(item, windowfield, 0);
	return 0;
}

id
mak4_status_lifecycle_state(id item)
{
	disposebackings(item);
	syncitem(item);
	return state(item);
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

static id
entryitem(const struct Mak4StatusEntry *data)
{
	id item = objc_loadWeakRetained((id *)&data->item);

	return item ? MSG(id, item, "autorelease") : 0;
}

static int
contains(id array, id object)
{
	return MSG1(BOOL, array, "containsObject:", id, object);
}

void
mak4_status_lifecycle_sync(id entries,
    const struct Mak4StatusLifecycleCalls *calls)
{
	id snapshot = mak4_status_lifecycle_items(), copy, record, root, button;
	id candidate, entry, owner, item, cell;
	struct Mak4StatusEntry *data;
	Class original, proxy, celloriginal, cellproxy;
	unsigned long i, k;
	int found, modified = 0;

	copy = MSG(id, entries, "copy");
	for (i = 0; i < count(copy); i++) {
		candidate = at(copy, i);
		data = calls->data(candidate);
		if (!data->lifecycle)
			continue;
		owner = entryitem(data);
		record = owner ? state(owner) : 0;
		if (!owner || !contains(snapshot, owner) ||
		    get(record, "root") != data->root) {
			calls->remove(candidate);
			modified = 1;
		}
	}
	CFRelease(copy);
	for (i = 0; i < count(snapshot); i++) {
		item = at(snapshot, i);
		record = mak4_status_lifecycle_state(item);
		if (!record || !(root = get(record, "root")))
			continue;
		found = 0;
		for (k = 0; k < count(entries); k++)
			if (entryitem(calls->data(at(entries, k))) ==
			    item)
				found = 1;
		if (found)
			continue;
		entry = calls->create();
		if (!entry)
			MSG(void, MSG3(id, CLS("NSException"),
			    "exceptionWithName:reason:userInfo:", id,
			    STR("NSMallocException"), id,
			    STR("Cannot create status entry"), id, 0), "raise");
		data = calls->data(entry);
		button = kind(get(record, "view"), "NSButton") ?
		    get(record, "view") : 0;
		objc_storeWeak((id *)&data->item, item);
		assign(&data->root, root);
		assign(&data->button, button);
		data->raster = data->lifecycle = data->dirty = YES;
		data->identity = MSG(unsigned long long, get(record, "identity"),
		    "unsignedLongLongValue");
		data->sequence = MSG(unsigned long long, get(record, "sequence"),
		    "unsignedLongLongValue");
		assign(&data->observers, MSG(id, CLS("NSMutableArray"), "array"));
		data->savedFrame = MSG(CGRect, root, "frame");
		data->savedButtonFrame = button ? MSG(CGRect, button, "frame") :
		    CGRectZero;
		data->savedPosts = MSG(BOOL, root, "postsFrameChangedNotifications");
		data->savedTranslates = MSG(BOOL, root,
		    "translatesAutoresizingMaskIntoConstraints");
		data->savedMask = MSG(unsigned long, root, "autoresizingMask");
		assign(&data->savedAppearance, MSG(id, root, "appearance"));
		if (button) {
			cell = getter(button, "cell");
			original = object_getClass(button);
			proxy = calls->buttonproxy(original);
			celloriginal = object_getClass(cell);
			cellproxy = calls->cellproxy(celloriginal);
			data->buttonClass = original;
			data->proxy = proxy;
			data->cellClass = celloriginal;
			data->cellProxy = cellproxy;
			if (proxy)
				object_setClass(button, proxy);
			if (cellproxy)
				object_setClass(cell, cellproxy);
		}
		MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, YES);
		objc_setAssociatedObject(root,
		    sel_registerName("mak4WindowlessTray"), flag(1),
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		calls->add(entry);
		modified = 1;
	}
	if (modified)
		MSG2(void, MSG(id, CLS("NSNotificationCenter"), "defaultCenter"),
		    "postNotificationName:object:", id,
		    STR("org.mak4.status-items.changed"), id, 0);
}

struct Restore {
	id restore;
};

static id
viewof(id item, id entry)
{
	id view = get(entry, "view");

	return view ? view : object_getIvar(item, viewfield);
}

static void
restorework(void *context)
{
	struct Restore *r = context;
	id item, entry, window, view, saved;
	CGRect frame = CGRectZero;
	unsigned long i;

	for (i = 0; i < count(r->restore); i++) {
		item = at(r->restore, i);
		entry = objc_getAssociatedObject(item, statekey());
		window = get(entry, "modelWindow");
		if (!window) {
			window = MSG1(id, MSG(id, CLS("NSStatusBarWindow"),
			    "alloc"), "initForStatusItem:", id, item);
			if (window)
				MSG(id, window, "autorelease");
		}
		if (!window)
			MSG(void, MSG3(id, CLS("NSException"),
			    "exceptionWithName:reason:userInfo:", id,
			    STR("Mak4StatusRestore"), id,
			    STR("Cannot allocate native status window"), id, 0),
			    "raise");
		put(entry, "restoreWindow", window);
	}
	for (i = 0; i < count(r->restore); i++) {
		item = at(r->restore, i);
		entry = objc_getAssociatedObject(item, statekey());
		put(entry, "restoring", flag(1));
		window = get(entry, "restoreWindow");
		view = viewof(item, entry);
		object_setIvarWithStrongDefault(item, windowfield, window);
		if (get(entry, "modelWindow"))
			mak4_status_model_awake(window);
		MSG(void, view, "removeFromSuperview");
		saved = get(entry, "frame");
		if (saved) {
			frame = MSG(CGRect, saved, "rectValue");
			if (!yes(get(entry, "ownedModel")))
				frame.size.width = MSG(CGRect, view, "frame").size.width;
			MSG1(void, view, "setFrame:", CGRect, frame);
		}
		MSG1(void, window, "setStatusBarView:", id, view);
		restorelayout(view, entry, get(entry, "constraints"),
		    MSG(CGFloat, item, "length") == VARIABLE && saved ?
		    &frame : 0);
	}
	for (i = 0; i < count(r->restore); i++) {
		item = at(r->restore, i);
		((void (*)(id, SEL))hooks[ADJUST].original)(item,
		    sel_registerName("_adjustLength"));
		MSG(void, item, "_wakeStatusItem");
	}
}

static void
unrestore(id restore)
{
	id item, entry, window, view;
	unsigned long i;

	for (i = 0; i < count(restore); i++) {
		item = at(restore, i);
		entry = objc_getAssociatedObject(item, statekey());
		window = get(entry, "restoreWindow");
		if (!window)
			continue;
		stopnative(item);
		view = viewof(item, entry);
		MSG(void, item, "_removeAllReplicants");
		MSG1(void, window, "setStatusBarView:", id, 0);
		MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id,
		    get(entry, "constraints"));
		if (!yes(get(entry, "modelContext")))
			manual(view);
		MSG(void, view, "removeFromSuperview");
		if (get(entry, "modelWindow"))
			mak4_status_model_pause(window);
		MSG(void, window, "close");
		object_setIvarWithStrongDefault(item, windowfield, 0);
		put(entry, "restoring", flag(0));
		put(entry, "retiredWindow", window);
		disposebackings(item);
		drop(entry, "restoreWindow");
		syncitem(item);
	}
	fprintf(stderr, "Status restoration failed\n");
}

static int
restoreitems(id restore)
{
	struct Restore r = {restore};
	id item, entry, view, cell;
	unsigned long i;

	if (mak4_try(restorework, &r)) {
		unrestore(restore);
		return 0;
	}
	for (i = 0; i < count(restore); i++) {
		item = at(restore, i);
		entry = objc_getAssociatedObject(item, statekey());
		mak4_status_model_forget(get(entry, "modelWindow"));
		view = get(entry, "view");
		if (kind(view, "NSButton") && (cell = getter(view, "cell")))
			MSG1(void, cells, "removeObjectForKey:", id, cell);
		objc_setAssociatedObject(item, statekey(), 0,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		MSG1(void, items, "removeObject:", id, item);
	}
	return 1;
}

int
mak4_status_lifecycle_unhook(void)
{
	id keys;
	unsigned long k;
	int i, restored = 1;

	if (items && !restoreitems(MSG(id, items, "allObjects")))
		return 0;
	keys = detached ? MSG(id, MSG(id, detached, "keyEnumerator"),
	    "allObjects") : 0;
	for (k = 0; k < count(keys); k++)
		restored &= mak4_status_lifecycle_active(at(keys, k));
	if (!restored)
		return 0;
	mak4_status_model_unhook();
	active = 0;
	changed = NULL;
	if (items)
		MSG(void, items, "removeAllObjects");
	if (inert)
		MSG(void, inert, "removeAllObjects");
	if (cells)
		MSG(void, cells, "removeAllObjects");
	for (i = HOOK_COUNT - 1; i >= 0; --i) {
		if (hooks[i].method && method_getImplementation(hooks[i].method) ==
		    hooks[i].replacement) {
			method_setImplementation(hooks[i].method, hooks[i].original);
			hooks[i].method = NULL;
		}
	}
	return 1;
}

/* After unhooking: the tables the image owns. */
void
mak4_status_lifecycle_clear(void)
{
	assign(&items, 0);
	assign(&inert, 0);
	assign(&cells, 0);
	if (detached && !count(detached))
		assign(&detached, 0);
}
