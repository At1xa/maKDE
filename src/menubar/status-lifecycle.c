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
#include "../objc-hook.h"
#include "mb-objc.h"
#include "status-lifecycle.h"
#include "status-contract.h"
#include "status-model.h"
#include "status-canvas.h"
#include "status-entry.h"
#include "status-order-key.h"

#define SQUARE (-2.0)
#define VARIABLE (-1.0)

enum {
	WINDOW_INIT, INIT, WAKE, SCENE_WAKE, LOCAL_WAKE, SCENE_REQUEST,
	SCENE_CONNECT, VARIANT_CONNECT, REPLICANTS, ADJUST, VISIBLE, VIEW,
	NAME, SCENE_NAME, UNINSTALL, AUTOSAVE, CELL_ITEM, FRAME, SCREEN, HOOK_COUNT
};
struct HookSpec { const char *cls, *selector, *encoding; IMP replacement; };
typedef id (*Init)(id, SEL, id, double, long, long, id);

extern id NSApp;

static struct mak4_hook hooks[HOOK_COUNT];
static Ivar windowfield, viewfield, sceneinvalid, sceneidentifier;
static id items, inert, detached, stopping, cells, fallbacks;
static void (*changed)(void);
static int active, sizing, customviews, constructing;
static char lifecycle_error[192];

const char *mak4_status_lifecycle_error(void) { return lifecycle_error; }
int mak4_status_requires_window(id view) { return mak4_status_view_requires_window(view); }

static int reject(const char *reason) { snprintf(lifecycle_error, sizeof(lifecycle_error), "%s", reason); return 0; }
static void drop(id d, const char *k) { MSG1(void, d, "removeObjectForKey:", id, STR(k)); }
static const void *statekey(void) { return sel_registerName("mak4StatusLifecycleState"); }
static id state(id item) { id e = active ? mb_assoc(item, statekey()) : 0; return mak4_flag(mak4_get(e, "restoring")) ? 0 : e; }
static id fallbackentry(id item) { return fallbacks && item ? mb_get(fallbacks, item) : 0; }
static int isfallback(id item) {
	id e = fallbackentry(item);
	return e && !mak4_flag(mak4_get(e, "removed"));
}
static void notify(void) { if (active && changed) changed(); }
static void manual(id view) { MSG1(void, view, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, YES); }
static void unflag(int **flagp) { **flagp = 0; }
static CGRect slotof(id entry) { return MSG(CGRect, mak4_get(entry, "slot"), "rectValue"); }
static int contains(id array, id object) { return MSG1(BOOL, array, "containsObject:", id, object); }

static int restoreitems(id restore);
static id initializewindow(id self, SEL selector, id item);
static id initialize(id self, SEL selector, id bar, double length, long priority, long order, id activeitem);

static id alloc_status_window(id item) {
	id w = MSG1(id, MSG(id, CLS("NSStatusBarWindow"), "alloc"), "initForStatusItem:", id, item);
	return w ? MSG(id, w, "autorelease") : 0;
}

static void autoterm(int enable) {
	MSG1(void, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	    enable ? "enableAutomaticTermination:" : "disableAutomaticTermination:",
	    id, STR("mak4 status window"));
}

static void dropcell(id view) {
	id cell;
	if (mak4_kind(view, "NSButton") && (cell = MSG(id, view, "cell")))
		MSG1(void, cells, "removeObjectForKey:", id, cell);
}

struct Dispose { id item, entry, window; };

static void disposework(void *context) {
	struct Dispose *d = context;
	if (mak4_get(d->entry, "modelWindow") ? mak4_status_model_dispose(d->item, d->window) :
	    mak4_status_dispose_backings(d->item, d->window) != 0) {
		if (mak4_flag(mak4_get(d->entry, "modelContext")) &&
		    !mak4_status_model_attach(d->window, mak4_get(d->entry, "root")))
			return;
		drop(d->entry, "retiredWindow");
	}
}

static void disposebackings(id item) {
	struct Dispose d = {item, state(item), 0};
	d.window = mak4_get(d.entry, "retiredWindow");
	if (!d.window || mak4_flag(mak4_get(d.entry, "disposing"))) return;
	mak4_put(d.entry, "disposing", mak4_boolean(1));
	CFRetain(d.window);
	if (mak4_try(disposework, &d)) {
		if (mak4_flag(mak4_get(d.entry, "modelContext")))
			mak4_status_model_detach(d.window);
		fprintf(stderr, "Status backing disposal failed\n");
	}
	CFRelease(d.window);
	drop(d.entry, "disposing");
}

static uint64_t nextidentity(void) {
	const void *key = sel_registerName("mak4StatusLifecycleNextIdentity");
	id value = mb_assoc(NSApp, key);
	uint64_t identity = value ?
	    MSG(unsigned long long, value, "unsignedLongLongValue") : 0;

	if (identity < UINT64_C(0x100000000))
		identity = UINT64_C(0x100000000);
	if (identity == INT64_MAX)
		abort();
	mb_setassoc(NSApp, key, mb_u64(identity + 1));
	return identity;
}

static void track(id item) {
	id window, entry;
	uint64_t identity;
	long number;
	if (state(item)) return;
	identity = nextidentity();
	window = object_getIvar(item, windowfield);
	number = window ? MSG(long, window, "windowNumber") : 0;
	entry = mb_dict();
	mak4_put(entry, "identity", mb_u64(identity));
	mak4_put(entry, "sequence", mb_u64(mak4_status_order_key(item, number > 0 ? (uint64_t)number : 0, identity)));
	mb_setassoc(item, statekey(), entry);
	MSG1(void, items, "addObject:", id, item);
}

static id selfconstraints(id view) {
	id saved = mb_arr(), constraints = MSG(id, view, "constraints"), c;
	for (unsigned long i = 0; i < mak4_count(constraints); i++) {
		c = mak4_at(constraints, i);
		if (MSG(BOOL, c, "isActive") && MSG(id, c, "firstItem") == view && !MSG(id, c, "secondItem"))
			MSG1(void, saved, "addObject:", id, c);
	}
	return saved;
}

static id savelayout(id entry, id view) {
	id saved = selfconstraints(view);
	mak4_put(entry, "constraints", saved);
	MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id, saved);
	return saved;
}

static void restorelayout(id view, id entry, id constraints, const CGRect *frame) {
	id saved = mak4_get(entry, "translates");
	if (saved) MSG1(void, view, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, mak4_flag(saved));
	if (frame) MSG1(void, view, "setFrame:", CGRect, *frame);
	MSG1(void, CLS("NSLayoutConstraint"), "activateConstraints:", id, constraints);
}

static void resize(id item, id entry) {
	id content = MSG(id, item, "view"), button = content ? 0 : MSG(id, item, "button"), root, previous;
	CGRect frame;
	CGFloat width, thickness;
	int context;

	if (!content) content = button;
	if (!content) return;
	if ((previous = mak4_get(entry, "view")) != content) {
		context = mak4_status_requires_window(content);
		if (previous) {
			restorelayout(previous, entry, mak4_get(entry, "constraints"), 0);
			savelayout(entry, context ? 0 : content);
		}
		dropcell(previous);
		MSG(void, mak4_get(entry, "root"), "removeFromSuperview");
		mak4_put(entry, "view", content);
		mak4_put(entry, "frame", mb_rectval(mb_frame(content)));
		if (button) drop(entry, "translates");
		else mak4_put(entry, "translates", mak4_boolean(MSG(BOOL, content, "translatesAutoresizingMaskIntoConstraints")));
		if (!context) manual(content);
		if (button) {
			root = MSG1(id, MSG(id, CLS("NSView"), "alloc"), "initWithFrame:", CGRect, CGRectMake(0, 0, 22, 22));
			MSG1(void, root, "addSubview:", id, button);
			mb_set(cells, MSG(id, button, "cell"), item);
			mak4_put(entry, "root", root);
			CFRelease(root);
		} else mak4_put(entry, "root", content);
	}
	root = mak4_get(entry, "root");
	if (button) {
		manual(button);
		if (MSG(id, button, "superview") != root) MSG1(void, root, "addSubview:", id, button);
	}
	thickness = MSG(CGFloat, MSG(id, item, "statusBar"), "thickness");
	if (!(thickness > 0)) thickness = 22;
	width = MSG(CGFloat, item, "length");
	if (width == SQUARE) width = thickness;
	else if (width == VARIABLE) width = button ? MSG(CGSize, MSG(id, button, "cell"), "cellSize").width : mb_frame(content).size.width;
	if (!(width > 0)) width = 1;
	frame = CGRectMake(0, 0, width, button ? thickness : mb_frame(content).size.height);
	if (!CGSizeEqualToSize(mb_frame(root).size, frame.size)) MSG1(void, root, "setFrameSize:", CGSize, frame.size);
	if (button && !CGRectEqualToRect(mb_frame(button), frame)) mb_setframe(button, frame);
}

static void syncitem(id item) {
	id entry = state(item);
	int unused = 0, *guard __attribute__((cleanup(unflag))) = &unused;
	if (!entry || sizing || mak4_flag(mak4_get(entry, "removed"))) return;
	guard = &sizing; sizing = 1;
	resize(item, entry);
}

static id initializewindow(id self, SEL selector, id item) {
	if (mak4_mainthread() && constructing && active) { MSG(void, self, "release"); return 0; }
	return ((id (*)(id, SEL, id))hooks[WINDOW_INIT].original)(self, selector, item);
}

static int inheritedinit(Class class) {
	Class base = objc_getClass("NSStatusItem");
	Method *methods;
	const char *name;
	unsigned count, i;
	int inherited;
	for (; class && class != base; class = class_getSuperclass(class)) {
		if (class == objc_getClass("NSStatusItemReplicant")) return 0;
		if (class == objc_getClass("NSSceneStatusItem") || class == objc_getClass("NSLocalStatusItem")) continue;
		methods = class_copyMethodList(class, &count);
		for (inherited = 1, i = 0; i < count; i++) {
			name = sel_getName(method_getName(methods[i]));
			if (!strncmp(name, "init", 4) || !strncmp(name, "_init", 5)) inherited = 0;
		}
		free(methods);
		if (!inherited) return 0;
	}
	return class == base;
}

struct Constructing { int previous; };
static void constructed(struct Constructing *c) { constructing = c->previous; }

static id initialize(id self, SEL selector, id bar, double length, long priority, long order, id activeitem) {
	id item;
	int taking;
	if (!mak4_mainthread())
		return ((Init)hooks[INIT].original)(self, selector, bar, length, priority, order, activeitem);
	taking = active && !activeitem && inheritedinit(object_getClass(self));
	{
		struct Constructing c __attribute__((cleanup(constructed))) = {constructing};
		constructing = taking;
		item = ((Init)hooks[INIT].original)(self, selector, bar, length, priority, order, activeitem);
	}
	if (taking && item && !object_getIvar(item, windowfield)) track(item);
	return item;
}

static void wakeitem(id self, SEL selector, int hook) {
	if (state(self) || isfallback(self) || (inert && contains(inert, self))) {
		notify();
		return;
	}
	((void (*)(id, SEL))hooks[hook].original)(self, selector);
}
static void wake(id self, SEL selector) { wakeitem(self, selector, WAKE); }
static void scenewake(id self, SEL selector) { wakeitem(self, selector, SCENE_WAKE); }
static void localwake(id self, SEL selector) { wakeitem(self, selector, LOCAL_WAKE); }
static int sceneretired(id item) {
	return (mak4_mainthread() && item == stopping) || state(item) ||
	    isfallback(item) || (inert && contains(inert, item));
}
static void requestscene(id self, SEL selector) { if (!sceneretired(self)) ((void (*)(id, SEL))hooks[SCENE_REQUEST].original)(self, selector); }

static BOOL connectscene(id self, SEL selector, id scene) {
	int hook = selector == method_getName(hooks[SCENE_CONNECT].method) ? SCENE_CONNECT : VARIANT_CONNECT;
	return !sceneretired(self) && ((BOOL (*)(id, SEL, id))hooks[hook].original)(self, selector, scene);
}

static void replicants(id self, SEL selector) {
	if (state(self) || isfallback(self)) return;
	if (contains(inert, self)) { MSG(void, self, "_removeAllReplicants"); return; }
	((void (*)(id, SEL))hooks[REPLICANTS].original)(self, selector);
}

static void adjust(id self, SEL selector) {
	if (state(self)) { syncitem(self); if (!sizing) notify(); return; }
	if (isfallback(self)) { notify(); return; }
	((void (*)(id, SEL))hooks[ADJUST].original)(self, selector);
}

static void visible(id self, SEL s, BOOL v) { ((void (*)(id, SEL, BOOL))hooks[VISIBLE].original)(self, s, v); notify(); }
static void setname(id self, SEL s, id v) { ((void (*)(id, SEL, id))hooks[NAME].original)(self, s, v); notify(); }
static void scenename(id self, SEL s, id v) { ((void (*)(id, SEL, id))hooks[SCENE_NAME].original)(self, s, v); notify(); }
static void restoreone(id self) { restoreitems(MSG1(id, CLS("NSArray"), "arrayWithObject:", id, self)); notify(); }

static void setview(id self, SEL selector, id value) {
	id entry, model;
	CGRect slot;
	((void (*)(id, SEL, id))hooks[VIEW].original)(self, selector, value);
	if (!(entry = state(self))) return;
	model = mak4_get(entry, "modelWindow");
	if (value && !customviews) { syncitem(self); restoreone(self); return; }
	if (value && mak4_status_requires_window(value) && !model) {
		if (!(model = mak4_status_model_create(self))) { syncitem(self); restoreone(self); return; }
		mak4_put(entry, "modelWindow", model);
		mak4_put(entry, "ownedModel", mak4_boolean(1));
	}
	syncitem(self);
	if ((entry = state(self)) && (model = mak4_get(entry, "modelWindow"))) {
		mak4_put(entry, "modelContext", mak4_boolean(mak4_status_requires_window(value)));
		mak4_status_model_detach(model);
		if (mak4_flag(mak4_get(entry, "modelContext"))) {
			if (!mak4_status_model_attach(model, mak4_get(entry, "root"))) { restoreone(self); return; }
			slot = slotof(entry);
			if (slot.size.width > 0 && slot.size.height > 0)
				mak4_status_model_place(model, slot.origin.x, slot.origin.y, slot.size.width, slot.size.height);
		}
	}
	notify();
}

static void uninstall(id self, SEL selector) {
	id entry;
	if (mak4_mainthread() && self == stopping) {
		((void (*)(id, SEL))hooks[UNINSTALL].original)(self, selector);
		return;
	}
	if ((entry = state(self))) {
		mak4_status_model_detach(mak4_get(entry, "modelWindow"));
		drop(entry, "modelWindow"); drop(entry, "retiredWindow");
		mak4_put(entry, "removed", mak4_boolean(1));
		MSG1(void, items, "removeObject:", id, self);
		notify();
	} else if ((entry = fallbackentry(self))) {
		id win = mak4_get(entry, "window");

		mak4_status_model_detach(win);
		mak4_status_model_forget(win);
		mak4_put(entry, "removed", mak4_boolean(1));
		notify();
	}
	((void (*)(id, SEL))hooks[UNINSTALL].original)(self, selector);
	if (inert) MSG1(void, inert, "removeObject:", id, self);
	if (mb_get(detached, self)) { mb_del(detached, self); autoterm(1); }
}

static void unstopping(id *previous) { stopping = *previous; }

static void stopnative(id item) {
	id previous __attribute__((cleanup(unstopping))) = stopping;
	int scene = mak4_kind(item, "NSSceneStatusItem");
	if (!scene && !mak4_kind(item, "NSLocalStatusItem")) return;
	stopping = item;
	MSG(void, item, "_uninstall");
	if (scene && sceneidentifier && sceneinvalid) {
		object_setIvarWithStrongDefault(item, sceneidentifier, nil);
		*((BOOL *)((char *)item + ivar_getOffset(sceneinvalid))) = NO;
	}
}

static void autosave(id self, SEL selector) {
	if (!state(self) && !isfallback(self))
		((void (*)(id, SEL))hooks[AUTOSAVE].original)(self, selector);
}
static id cellitem(id self, SEL selector) {
	id item = active && cells ? MSG1(id, cells, "objectForKey:", id, self) : 0;
	return item ? item : ((id (*)(id, SEL))hooks[CELL_ITEM].original)(self, selector);
}
static CGRect approximatedframe(id self, SEL selector) {
	id entry = state(self);
	if (!entry) entry = fallbackentry(self);
	return entry ? slotof(entry) : ((CGRect (*)(id, SEL))hooks[FRAME].original)(self, selector);
}

static id
itemscreen(id self, SEL selector)
{
	id entry = state(self), list, screen, selected = 0;
	CGRect slot, intersection;
	CGFloat area, largest = 0;

	if (!entry)
		entry = fallbackentry(self);
	if (!entry)
		return ((id (*)(id, SEL))hooks[SCREEN].original)(self, selector);
	slot = slotof(entry);
	list = MSG(id, CLS("NSScreen"), "screens");
	for (unsigned long i = 0; i < mak4_count(list); i++) {
		screen = mak4_at(list, i);
		intersection = CGRectIntersection(slot, MSG(CGRect, screen, "frame"));
		if (!CGRectIsNull(intersection) &&
		    (area = intersection.size.width * intersection.size.height) > largest) {
			largest = area;
			selected = screen;
		}
	}
	return selected;
}

static int
resolvefields(void)
{
	Class itemcls = objc_getClass("NSStatusItem");
	Class scenecls = objc_getClass("NSSceneStatusItem");

	if (!mak4_status_contract())
		return reject("native item fields or window accessor contract");
	windowfield = class_getInstanceVariable(itemcls, "_fWindow");
	viewfield = class_getInstanceVariable(itemcls, "_fView");
	sceneinvalid = class_getInstanceVariable(scenecls, "_invalid");
	sceneidentifier =
	    class_getInstanceVariable(scenecls, "_sceneIdentifier");
	if (!sceneinvalid || strcmp(ivar_getTypeEncoding(sceneinvalid), "B") ||
	    !sceneidentifier ||
	    strcmp(ivar_getTypeEncoding(sceneidentifier), "@\"NSString\""))
		return reject("native scene fields contract");
	return 1;
}

int
mak4_status_lifecycle_hook(void (*callback)(void), int custom)
{
	static const struct HookSpec table[HOOK_COUNT] = {
		{"NSStatusBarWindow", "initForStatusItem:", "@24@0:8@16", (IMP)initializewindow},
		{"NSStatusItem", "_initWithStatusBar:length:priority:systemInsertOrder:activeItem:", "@56@0:8@16d24q32q40@48", (IMP)initialize},
		{"NSStatusItem", "_wakeStatusItem", "v16@0:8", (IMP)wake},
		{"NSSceneStatusItem", "_wakeStatusItem", "v16@0:8", (IMP)scenewake},
		{"NSLocalStatusItem", "_wakeStatusItem", "v16@0:8", (IMP)localwake},
		{"NSSceneStatusItem", "_requestScene", "v16@0:8", (IMP)requestscene},
		{"NSSceneStatusItem", "_connectScene:", "B24@0:8@16", (IMP)connectscene},
		{"NSSceneStatusItem", "_connectVariantViewScene:", "B24@0:8@16", (IMP)connectscene},
		{"NSStatusItem", "_updateReplicants", "v16@0:8", (IMP)replicants},
		{"NSStatusItem", "_adjustLength", "v16@0:8", (IMP)adjust},
		{"NSStatusItem", "setVisible:", "v20@0:8B16", (IMP)visible},
		{"NSStatusItem", "setView:", "v24@0:8@16", (IMP)setview},
		{"NSStatusItem", "setAutosaveName:", "v24@0:8@16", (IMP)setname},
		{"NSSceneStatusItem", "setAutosaveName:", "v24@0:8@16", (IMP)scenename},
		{"NSStatusItem", "_uninstall", "v16@0:8", (IMP)uninstall},
		{"NSStatusItem", "_autosavePosition", "v16@0:8", (IMP)autosave},
		{"NSStatusBarButtonCell", "_statusItem", "@16@0:8", (IMP)cellitem},
		{"NSStatusItem", "_approximatedWindowFrame", "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8", (IMP)approximatedframe},
		{"NSStatusItem", "screen", "@16@0:8", (IMP)itemscreen},
	};
	Method method, methods[HOOK_COUNT];
	Class type;
	SEL selector;
	int i;

	lifecycle_error[0] = 0;
	if (!resolvefields())
		return 0;
	for (i = 0; i < HOOK_COUNT; ++i) {
		type = objc_getClass(table[i].cls);
		selector = sel_registerName(table[i].selector);
		method = type ? class_getInstanceMethod(type, selector) : NULL;
		if (!method || strcmp(method_getTypeEncoding(method), table[i].encoding)) {
			snprintf(lifecycle_error, sizeof(lifecycle_error), "%s %s encoding %s",
			    type ? class_getName(type) : table[i].cls, table[i].selector,
			    method ? method_getTypeEncoding(method) : "missing");
			return 0;
		}
		if (i != WAKE && class_getInstanceMethod(class_getSuperclass(type), selector) == method) {
			snprintf(lifecycle_error, sizeof(lifecycle_error), "%s %s unexpectedly inherited",
			    class_getName(type), table[i].selector);
			return 0;
		}
		methods[i] = method;
	}
	if (!items) items = MSG(id, mb_weakset(), "retain");
	if (!cells) cells = MSG(id, MSG(id, CLS("NSMapTable"), "weakToWeakObjectsMapTable"), "retain");
	for (i = 0; i < HOOK_COUNT; ++i)
		mak4_hook_install(&hooks[i], methods[i], table[i].replacement);
	changed = callback;
	customviews = custom;
	active = 1;
	return 1;
}

id mak4_status_lifecycle_items(void) { return items ? MSG(id, items, "allObjects") : MSG(id, CLS("NSArray"), "array"); }

void mak4_status_lifecycle_place(id item, CGRect frame) {
	id entry = state(item), win;
	if (!entry) entry = fallbackentry(item);
	if (!entry || !isfinite(frame.origin.x) || !isfinite(frame.origin.y) ||
	    !isfinite(frame.size.width) || !isfinite(frame.size.height) || frame.size.width <= 0 || frame.size.height <= 0)
		return;
	mak4_put(entry, "slot", MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect, frame));
	win = mak4_get(entry, "modelWindow");
	if (!win) win = mak4_get(entry, "window");
	mak4_status_model_place(win, frame.origin.x, frame.origin.y, frame.size.width, frame.size.height);
}

struct Retire { id item, window, content, constraints; int custom, context; };

static void
retirework(void *context)
{
	struct Retire *r = context;
	id entry;

	stopnative(r->item);
	MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id, r->constraints);
	MSG1(void, r->window, "setStatusBarView:", id, 0);
	track(r->item);
	entry = state(r->item);
	mak4_put(entry, "constraints", r->constraints);
	mak4_put(entry, "ownedModel", mak4_boolean(r->custom));
	mak4_put(entry, "modelContext", mak4_boolean(r->context));
	if (r->custom || r->context)
		mak4_put(entry, "modelWindow", r->window);
	syncitem(r->item);
	MSG(void, r->item, "_removeAllReplicants");
	object_setIvarWithStrongDefault(r->item, windowfield, 0);
	MSG(void, r->window, "close");
}

static void unretire(struct Retire *r) {
	id entry = mb_assoc(r->item, statekey());
	if (entry) mak4_put(entry, "restoring", mak4_boolean(1));
	object_setIvarWithStrongDefault(r->item, windowfield, r->window);
	if (r->custom || r->context) mak4_status_model_awake(r->window);
	MSG(void, r->content, "removeFromSuperview");
	MSG1(void, r->window, "setStatusBarView:", id, r->content);
	restorelayout(r->content, entry, r->constraints, 0);
	MSG(void, r->item, "_wakeStatusItem");
	dropcell(r->content);
	MSG1(void, items, "removeObject:", id, r->item);
	mb_setassoc(r->item, statekey(), 0);
	if (r->custom || r->context) mak4_status_model_forget(r->window);
	fprintf(stderr, "Status retirement failed\n");
}

int
mak4_status_lifecycle_retire(id item)
{
	struct Retire r = {.item = item};

	if (!active) return 0;
	if (!mak4_mainthread()) return reject("retirement outside main thread");
	if (state(item)) return reject("item already retired");
	r.window = object_getIvar(item, windowfield);
	r.content = MSG(id, item, "view");
	r.custom = r.content != 0;
	if (r.content) {
		if (!customviews) return reject("custom view retirement disabled");
	} else
		r.content = MSG(id, item, "button");
	if (!r.window || !r.content) return reject("missing native window or content");
	r.context = mak4_status_requires_window(r.content);
	if ((r.custom || r.context) && !mak4_status_model_hold(r.window))
		return reject("native window model hold contract");
	r.constraints = selfconstraints(r.context ? 0 : r.content);
	CFRetain(r.window);
	MSG(id, r.window, "autorelease");
	if (mak4_try(retirework, &r)) {
		unretire(&r);
		return reject("exception retiring native item");
	}
	mak4_put(state(item), "retiredWindow", r.window);
	disposebackings(item);
	if (r.context && !mak4_status_model_context(r.window)) {
		restoreone(item);
		return reject("windowless model context attachment");
	}
	lifecycle_error[0] = 0;
	notify();
	return 1;
}

struct Detach { id item, window, view; SEL content; int done; };

static void
detachwork(void *context)
{
	struct Detach *d = context;
	id saved = mb_dict();

	stopnative(d->item);
	MSG1(void, d->window, "setReleasedWhenClosed:", BOOL, NO);
	object_setIvarWithStrongDefault(d->item, windowfield, 0);
	((void (*)(id, SEL, id))objc_msgSend)(d->window, d->content, 0);
	MSG(void, d->window, "close");
	if (mak4_status_window_term(d->item, d->window) != 1)
		return;
	if (!detached) detached = MSG(id, mb_weakmap(), "retain");
	autoterm(0);
	mak4_put(saved, "window", d->window);
	mak4_put(saved, "view", d->view);
	MSG2(void, detached, "setObject:forKey:", id, saved, id, d->item);
	d->done = 1;
}

/* Detach and terminate the native window of an inert item; keep automatic termination off. */
static void detach(id item) {
	struct Detach d = {item, object_getIvar(item, windowfield), 0, sel_registerName("setStatusBarView:"), 0};
	BOOL shown, released;
	if (!d.window || (detached && MSG1(id, detached, "objectForKey:", id, item))) return;
	if (!(d.view = MSG(id, item, "view"))) d.view = MSG(id, item, "button");
	if (!d.view || !MSG1(BOOL, d.window, "respondsToSelector:", SEL, d.content)) return;
	shown = MSG(BOOL, d.window, "isVisible");
	released = MSG(BOOL, d.window, "isReleasedWhenClosed");
	CFRetain(d.window);
	MSG(id, d.window, "autorelease");
	if (mak4_try(detachwork, &d)) fprintf(stderr, "Status inert window failed\n");
	if (d.done) return;
	object_setIvarWithStrongDefault(item, windowfield, d.window);
	MSG1(void, d.window, "setReleasedWhenClosed:", BOOL, released);
	((void (*)(id, SEL, id))objc_msgSend)(d.window, d.content, d.view);
	if (shown) MSG1(void, d.window, "orderFront:", id, 0);
}

int mak4_status_lifecycle_inert(id item) {
	if (!active || !item) return 0;
	if (!inert) inert = MSG(id, mb_weakset(), "retain");
	MSG1(void, inert, "addObject:", id, item);
	MSG(void, item, "_removeAllReplicants");
	detach(item);
	return 1;
}

struct Fresh { id item, window, view, fresh; CGRect frame; SEL content; };

static void freshwork(void *context) {
	struct Fresh *f = context;
	if (!(f->fresh = alloc_status_window(f->item))) return;
	MSG1(void, f->fresh, "setTitle:", id, MSG(id, f->window, "title"));
	object_setIvarWithStrongDefault(f->item, windowfield, f->fresh);
	((void (*)(id, SEL, id))objc_msgSend)(f->fresh, f->content, f->view);
	if (MSG(CGFloat, f->item, "length") == VARIABLE) MSG1(void, f->view, "setFrame:", CGRect, f->frame);
	MSG(void, f->item, "_adjustLength");
	MSG(void, f->item, "_wakeStatusItem");
}

static void unfreshwork(void *context) {
	struct Fresh *f = context;
	stopnative(f->item);
	MSG(void, f->item, "_removeAllReplicants");
	((void (*)(id, SEL, id))objc_msgSend)(f->fresh, f->content, 0);
	MSG1(void, f->fresh, "setReleasedWhenClosed:", BOOL, NO);
	MSG(void, f->fresh, "close");
}

int mak4_status_lifecycle_active(id item) {
	struct Fresh f = {item, 0, 0, 0, CGRectZero, sel_registerName("setStatusBarView:")};
	id saved = item && detached ? MSG1(id, detached, "objectForKey:", id, item) : 0;
	BOOL wasinert = inert && contains(inert, item);

	if (wasinert) MSG1(void, inert, "removeObject:", id, item);
	if (!saved) {
		if (wasinert && object_getIvar(item, windowfield)) MSG(void, item, "_wakeStatusItem");
		return 1;
	}
	CFRetain(saved);
	MSG(id, saved, "autorelease");
	f.window = mak4_get(saved, "window");
	f.view = mak4_get(saved, "view");
	f.frame = MSG(CGRect, f.view, "frame");
	if (mak4_try(freshwork, &f)) fprintf(stderr, "Status inert window failed\n");
	if (f.fresh && MSG(id, f.fresh, "statusItem") == item && MSG(long, f.fresh, "windowNumber") > 0) {
		MSG1(void, detached, "removeObjectForKey:", id, item);
		autoterm(1);
		return 1;
	}
	if (!inert) inert = MSG(id, mb_weakset(), "retain");
	MSG1(void, inert, "addObject:", id, item);
	if (!f.fresh) return 0;
	if (mak4_try(unfreshwork, &f)) fprintf(stderr, "Status inert window failed\n");
	object_setIvarWithStrongDefault(item, windowfield, 0);
	return 0;
}

id mak4_status_lifecycle_state(id item) { disposebackings(item); syncitem(item); return state(item); }
static id entryitem(const struct Mak4StatusEntry *data) {
	id item = objc_loadWeakRetained((id *)&data->item);
	return item ? MSG(id, item, "autorelease") : 0;
}

void
mak4_status_lifecycle_sync(id entries,
                           const struct Mak4StatusLifecycleCalls *calls)
{
	id snapshot = mak4_status_lifecycle_items(), copy = mb_copy(entries),
	   record, root, button;
	id candidate, entry, owner, item, cell;
	struct Mak4StatusEntry *data;
	unsigned long i, k, ncopy, nsnap, nentries;
	int found, modified = 0;

	ncopy = mak4_count(copy);
	for (i = 0; i < ncopy; i++) {
		candidate = mak4_at(copy, i);
		data = calls->data(candidate);
		if (!data->lifecycle)
			continue;
		owner = entryitem(data);
		record = owner ? state(owner) : 0;
		if (!owner || !contains(snapshot, owner) ||
		    mak4_get(record, "root") != data->root) {
			calls->remove(candidate);
			modified = 1;
		}
	}
	CFRelease(copy);
	nsnap = mak4_count(snapshot);
	for (i = 0; i < nsnap; i++) {
		item = mak4_at(snapshot, i);
		if (!(record = mak4_status_lifecycle_state(item)) ||
		    !(root = mak4_get(record, "root")))
			continue;
		found = 0;
		nentries = mak4_count(entries);
		for (k = 0; k < nentries; k++) {
			if (entryitem(calls->data(mak4_at(entries, k))) ==
			    item) {
				found = 1;
				break;
			}
		}
		if (found)
			continue;
		if (!(entry = calls->create())) mak4_raise(STR("NSMallocException"), "Cannot create status entry");
		data = calls->data(entry);
		button = mak4_kind(mak4_get(record, "view"), "NSButton") ? mak4_get(record, "view") : 0;
		objc_storeWeak((id *)&data->item, item);
		mak4_assign(&data->root, root); mak4_assign(&data->button, button);
		data->raster = data->lifecycle = data->dirty = YES;
		data->identity = mb_u64v(mak4_get(record, "identity"));
		data->sequence = mb_u64v(mak4_get(record, "sequence"));
		mak4_assign(&data->observers, mb_arr());
		data->savedFrame = mb_frame(root);
		data->savedButtonFrame = button ? mb_frame(button) : CGRectZero;
		data->savedPosts = MSG(BOOL, root, "postsFrameChangedNotifications");
		data->savedTranslates = MSG(BOOL, root, "translatesAutoresizingMaskIntoConstraints");
		data->savedMask = MSG(unsigned long, root, "autoresizingMask");
		mak4_assign(&data->savedAppearance, MSG(id, root, "appearance"));
		if (button) {
			cell = MSG(id, button, "cell");
			data->buttonClass = object_getClass(button);
			data->proxy = calls->buttonproxy(data->buttonClass);
			data->cellClass = object_getClass(cell);
			data->cellProxy = calls->cellproxy(data->cellClass);
			if (data->proxy) object_setClass(button, data->proxy);
			if (data->cellProxy) object_setClass(cell, data->cellProxy);
		}
		MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, YES);
		mb_setassoc(root, sel_registerName("mak4WindowlessTray"), mak4_boolean(1));
		calls->add(entry); modified = 1;
	}
	if (modified) MSG2(void, mb_nc(), "postNotificationName:object:", id, STR("org.mak4.status-items.changed"), id, 0);
}

struct Restore { id restore; };
static id viewof(id item, id entry) { id v = mak4_get(entry, "view"); return v ? v : object_getIvar(item, viewfield); }

static void restorework(void *context) {
	struct Restore *r = context;
	id item, entry, window, view, saved;
	CGRect frame = CGRectZero;
	unsigned long i;

	for (i = 0; i < mak4_count(r->restore); i++) {
		item = mak4_at(r->restore, i);
		entry = mb_assoc(item, statekey());
		if (!(window = mak4_get(entry, "modelWindow")) && !(window = alloc_status_window(item)))
			mak4_raise(STR("Mak4StatusRestore"), "Cannot allocate native status window");
		mak4_put(entry, "restoreWindow", window);
	}
	for (i = 0; i < mak4_count(r->restore); i++) {
		item = mak4_at(r->restore, i);
		entry = mb_assoc(item, statekey());
		mak4_put(entry, "restoring", mak4_boolean(1));
		window = mak4_get(entry, "restoreWindow");
		view = viewof(item, entry);
		object_setIvarWithStrongDefault(item, windowfield, window);
		if (mak4_get(entry, "modelWindow")) mak4_status_model_awake(window);
		MSG(void, view, "removeFromSuperview");
		if ((saved = mak4_get(entry, "frame"))) {
			frame = MSG(CGRect, saved, "rectValue");
			if (!mak4_flag(mak4_get(entry, "ownedModel")))
				frame.size.width = MSG(CGRect, view, "frame").size.width;
			MSG1(void, view, "setFrame:", CGRect, frame);
		}
		MSG1(void, window, "setStatusBarView:", id, view);
		restorelayout(view, entry, mak4_get(entry, "constraints"),
		    MSG(CGFloat, item, "length") == VARIABLE && saved ? &frame : 0);
	}
	for (i = 0; i < mak4_count(r->restore); i++) {
		item = mak4_at(r->restore, i);
		((void (*)(id, SEL))hooks[ADJUST].original)(item, sel_registerName("_adjustLength"));
		MSG(void, item, "_wakeStatusItem");
	}
}

static void unrestore(id restore) {
	id item, entry, window, view;
	for (unsigned long i = 0; i < mak4_count(restore); i++) {
		item = mak4_at(restore, i);
		entry = mb_assoc(item, statekey());
		if (!(window = mak4_get(entry, "restoreWindow"))) continue;
		stopnative(item);
		view = viewof(item, entry);
		MSG(void, item, "_removeAllReplicants");
		MSG1(void, window, "setStatusBarView:", id, 0);
		MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id, mak4_get(entry, "constraints"));
		if (!mak4_flag(mak4_get(entry, "modelContext"))) manual(view);
		MSG(void, view, "removeFromSuperview");
		if (mak4_get(entry, "modelWindow")) mak4_status_model_pause(window);
		MSG(void, window, "close");
		object_setIvarWithStrongDefault(item, windowfield, 0);
		mak4_put(entry, "restoring", mak4_boolean(0));
		mak4_put(entry, "retiredWindow", window);
		disposebackings(item);
		drop(entry, "restoreWindow");
		syncitem(item);
	}
	fprintf(stderr, "Status restoration failed\n");
}

static int restoreitems(id restore) {
	struct Restore r = {restore};
	id item, entry;
	if (mak4_try(restorework, &r)) { unrestore(restore); return 0; }
	for (unsigned long i = 0; i < mak4_count(restore); i++) {
		item = mak4_at(restore, i);
		entry = mb_assoc(item, statekey());
		mak4_status_model_forget(mak4_get(entry, "modelWindow"));
		dropcell(mak4_get(entry, "view"));
		mb_setassoc(item, statekey(), 0);
		MSG1(void, items, "removeObject:", id, item);
	}
	return 1;
}

int mak4_status_lifecycle_unhook(void) {
	id keys = detached ? MSG(id, MSG(id, detached, "keyEnumerator"), "allObjects") : 0;
	int restored = 1, i;
	if (items && !restoreitems(MSG(id, items, "allObjects"))) return 0;
	for (unsigned long k = 0; k < mak4_count(keys); k++)
		restored &= mak4_status_lifecycle_active(mak4_at(keys, k));
	if (!restored) return 0;
	if (!fallbacks || !mak4_count(fallbacks))
		mak4_status_model_unhook();
	active = 0; changed = NULL;
	if (items) MSG(void, items, "removeAllObjects");
	if (inert) MSG(void, inert, "removeAllObjects");
	if (cells) MSG(void, cells, "removeAllObjects");
	for (i = HOOK_COUNT - 1; i >= 0; --i) mak4_hook_remove(&hooks[i]);
	return 1;
}

void mak4_status_lifecycle_clear(void) {
	mak4_assign(&items, 0); mak4_assign(&inert, 0); mak4_assign(&cells, 0);
	if (detached && !mak4_count(detached)) mak4_assign(&detached, 0);
	if (fallbacks && !mak4_count(fallbacks)) mak4_assign(&fallbacks, 0);
}

struct RetireFallback { id item, window, root; int context, done; };

static void
retirefallbackwork(void *context)
{
	struct RetireFallback *r = context;

	MSG1(void, r->window, "setReleasedWhenClosed:", BOOL, NO);
	stopnative(r->item);
	MSG(void, r->item, "_removeAllReplicants");
	object_setIvarWithStrongDefault(r->item, windowfield, 0);
	MSG1(void, r->window, "orderOut:", id, 0);
	MSG(void, r->window, "close");
	if (!mak4_status_model_dispose(r->item, r->window))
		return;
	if (r->context && !mak4_status_model_attach(r->window, r->root))
		return;
	r->done = 1;
}

int
mak4_status_lifecycle_retire_fallback(id item, id window, id root, int context,
    uint64_t *identity)
{
	struct RetireFallback r = {item, window, root, context, 0};
	id existing, rec;
	uint64_t idval;
	BOOL saved;

	if (!mak4_mainthread() || !resolvefields() ||
	    !mak4_kind(item, "NSStatusItem") ||
	    !mak4_kind(window, "NSStatusBarWindow"))
		return 0;
	if ((existing = fallbackentry(item))) {
		if (identity)
			*identity = mb_u64v(mak4_get(existing, "identity"));
		return 1;
	}
	if (!mak4_status_model_hold(window))
		return 0;
	saved = MSG(BOOL, window, "isReleasedWhenClosed");
	CFRetain(window);
	MSG(id, window, "autorelease");
	if (mak4_try(retirefallbackwork, &r) || !r.done ||
	    MSG(long, window, "windowNumber") != -1 ||
	    (context && !mak4_status_model_context(window))) {
		mak4_status_model_detach(window);
		object_setIvarWithStrongDefault(item, windowfield, window);
		mak4_status_model_awake(window);
		MSG1(void, window, "setReleasedWhenClosed:", BOOL, saved);
		mak4_status_model_forget(window);
		return 0;
	}
	if (!fallbacks)
		fallbacks = MSG(id, mb_weakmap(), "retain");
	idval = nextidentity();
	rec = mb_dict();
	mak4_put(rec, "window", window);
	mak4_put(rec, "released", mak4_boolean(saved));
	mak4_put(rec, "context", mak4_boolean(context));
	mak4_put(rec, "identity", mb_u64(idval));
	MSG2(void, fallbacks, "setObject:forKey:", id, rec, id, item);
	if (identity)
		*identity = idval;
	return 1;
}

int
mak4_status_lifecycle_restore_fallback(id item, id window, int removed)
{
	id rec = item && fallbacks ? mb_get(fallbacks, item) : 0, w;
	int gone = !item || removed ||
	    (rec && mak4_flag(mak4_get(rec, "removed")));

	if (rec) {
		CFRetain(rec);
		MSG(id, rec, "autorelease");
		mb_del(fallbacks, item);
	}
	w = window ? window : (rec ? mak4_get(rec, "window") : 0);
	if (!w)
		return 0;
	mak4_status_model_detach(w);
	if (gone || !resolvefields()) {
		mak4_status_model_forget(w);
		return 0;
	}
	object_setIvarWithStrongDefault(item, windowfield, w);
	mak4_status_model_awake(w);
	if (rec)
		MSG1(void, w, "setReleasedWhenClosed:", BOOL,
		    mak4_flag(mak4_get(rec, "released")));
	mak4_status_model_forget(w);
	return 1;
}

void
mak4_status_lifecycle_wake_fallback(id item)
{
	if (!item)
		return;
	if (hooks[ADJUST].method && hooks[ADJUST].original)
		((void (*)(id, SEL))hooks[ADJUST].original)(item,
		    sel_registerName("_adjustLength"));
	else
		MSG(void, item, "_adjustLength");
	MSG(void, item, "_wakeStatusItem");
}

int
mak4_status_lifecycle_fallback_removed(id item)
{
	id rec = item && fallbacks ? mb_get(fallbacks, item) : 0;

	return rec && mak4_flag(mak4_get(rec, "removed"));
}
