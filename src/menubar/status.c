/*
 * The status runtime in an application with status items. Panel placement
 * (bar.json "integrated"): native content trees are hosted and packed into
 * the panel's status area. The panel host allocates owners: each announces
 * "PID WIDTH" and receives "PID RIGHT Y HEIGHT VISIBLE" (Cocoa screen
 * coordinates).
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <math.h>
#include <stdarg.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../objc.h"
#include "../objc-hook.h"
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "command-reply.h"
#include "mb-objc.h"
#include "menu-control.h"
#include "native-events.h"
#include "panel-geometry.h"
#include "panel-image.h"
#include "popup-anchor.h"
#include "popup-content.h"
#include "popup-material.h"
#include "popup-place.h"
#include "remote.h"
#include "spaces.h"
#include "surface.h"
#include "status-pixels.h"
#include "status-input.h"
#include "status-canvas.h"
#include "status-view.h"
#include "status-entry.h"
#include "status-views.h"
#include "work-area.h"
#include "status-registration.h"
#include "status-lifecycle.h"
#include "status-model.h"
#include "status-contract.h"
#include "status-banner.h"
#include "status-scene.h"
#include "status-order.h"
#include "status-accessibility.h"
#include "status-navigation.h"
#include "status-ax-target.h"
#include "status-transport.h"
#include "../panel/tray-grid.h"

#define TEXT_INNER(a) #a
#define TEXT(a) TEXT_INNER(a)

/* NSEvent types, masks and modifier flags. */
enum {
	LEFTDOWN = 1, LEFTUP = 2, RIGHTDOWN = 3, RIGHTUP = 4, MOVED = 5,
	LEFTDRAGGED = 6, RIGHTDRAGGED = 7, ENTERED = 8, EXITED = 9,
	KEYDOWN = 10, KEYUP = 11, FLAGSCHANGED = 12, SCROLLWHEEL = 22,
	OTHERUP = 26, OTHERDRAGGED = 27, APPDEFINED = 15, OTHERDOWN = 25
};
#define MASK(type) (1ULL << (type))
#define COMMAND (1UL << 20)
#define LEN(a) (sizeof(a) / sizeof(*(a)))

extern id NSApp;
extern id NSWindowWillCloseNotification, NSViewFrameDidChangeNotification;
extern id NSWindowDidMoveNotification, NSWindowDidResizeNotification;
extern id NSWindowDidChangeScreenNotification, NSWindowDidChangeOcclusionStateNotification;
extern id NSApplicationDidChangeScreenParametersNotification, NSWorkspaceActiveSpaceDidChangeNotification;
id NSStringFromRect(CGRect rect);
CGRect NSRectFromString(id string);
CGSize NSSizeFromString(id string);
const char *mak4_menubar_status_call(const char *command, const char *argument);

typedef struct Mak4StatusEntry Entry;

static Entry *data(id entry) { return mak4_status_entry_data(entry); }
static id controlview(Entry *d) { return d->button ? d->button : d->root; }
static int empty(CGRect r) { return r.size.width <= 0 || r.size.height <= 0; }
static CGPoint mouselocation(void) { return MSG(CGPoint, CLS("NSEvent"), "mouseLocation"); }
static id itemof(id entry) { return mak4_status_entry_item(data(entry)); }
static void dropsurface(IOSurfaceRef *p) { if (*p) { CFRelease(*p); *p = NULL; } }
static void orderout(id w) { MSG1(void, w, "orderOut:", id, 0); }
static void dropport(mach_port_t *p) { if (MACH_PORT_VALID(*p)) mach_port_deallocate(mach_task_self(), *p); *p = MACH_PORT_NULL; }

static id mouseev(unsigned long type, CGPoint at, unsigned long flags, double ts,
    long win, long num, long clicks, float press) {
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	    long, id, long, long, float))objc_msgSend)(CLS("NSEvent"),
	    sel_registerName("mouseEventWithType:location:modifierFlags:"
	    "timestamp:windowNumber:context:eventNumber:clickCount:pressure:"),
	    type, at, flags, ts, win, 0, num, clicks, press);
}

static id format(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static id format(const char *fmt, ...) {
	char text[512];
	va_list ap;
	va_start(ap, fmt); vsnprintf(text, sizeof(text), fmt, ap); va_end(ap);
	return STR(text);
}

/* State, owned by the image (released on retirement). */
static id entries, observers, proxies, configuration, rejected;
static CGFloat height;
static int installed, layoutpending, laying, scenesdirty, hostcustom, hostbuttons = 1;
static dispatch_source_t scenetimer;
static unsigned sceneunresolved;
static unsigned long generation, layouts, presents;
static unsigned long observing, keptclasses, autoadopted, skipped;
static id publishedsurfaces, panelobservers, inertclocks, inertscenes;
static mach_port_t pixelhost = MACH_PORT_NULL;
static struct mak4_status_owner *pixeltransport;
static struct mak4_status_retry pixelretry;
static unsigned long pixelrenders, pixelpublishes, pixelunchanged, pixelfailures, pixelrecycled;
static kern_return_t pixellastresult = KERN_SUCCESS;
static CGFloat panelright = -1, panely, panelheight, announcedwidth = -1;
static int panelvisible, paneloverview;
static uint64_t panelspace;
static id pressedentry; /* weak */
static id modules, moduleanchors; /* NSMapTable */
static unsigned long bounded, traypublishes, moduleplacements;
static unsigned long displayrequests, rastermarks, hostpresses, wrappers;
static const char *modulestate = "off";
static int pending; /* 1 while an unload is scheduled, 2 once committed (unload.h) */
static CFMessagePortRef control;
static id recentpresses, recentevents;

struct Popup { id entry, menu; };
#define POPUPS 16
static struct {
	struct Popup popups[POPUPS];
	int count, depth, woken;
} tracking;
static const short wakesubtype = 0x4d34;

static struct mak4_hook backgroundhook, monitorhook, popuphook;
static const char *const moduleclassname = "ControlCenterApp.ModuleWindow";
static const char *const topleftencoding = "v32@0:8{CGPoint=dd}16";
static const char *const monitorencoding = "@32@0:8Q16@?24";
static struct mb_addhook modulehook, modulekeyhook;
static const char replacedkey = 0;

static void schedulelayout(void);
static void unhostentry(id entry, int removed);
static void unhost(id entry);
static void setactive(id entry, int active);
static void retire(void);

static void boundedpush(id *list, id text, unsigned long limit) {
	if (!*list) *list = MSG(id, MSG(id, CLS("NSMutableArray"), "alloc"), "init");
	MSG1(void, *list, "addObject:", id, text);
	if (mak4_count(*list) > limit) MSG1(void, *list, "removeObjectAtIndex:", unsigned long, 0);
}
static void trace(id event) { boundedpush(&recentevents, event, 24); }

static id wakeevent(void) {
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	    long, id, short, long, long))objc_msgSend)(CLS("NSEvent"),
	    sel_registerName("otherEventWithType:location:modifierFlags:"
	    "timestamp:windowNumber:context:subtype:data1:data2:"), APPDEFINED,
	    CGPointZero, 0, 0, 0, 0, wakesubtype, (long)&tracking, 0);
}
static int iswake(id event) { return MSG(short, event, "subtype") == wakesubtype && MSG(long, event, "data1") == (long)&tracking; }

static void dropwake(void) {
	id others = mb_arr(), event;
	while ((event = MSG4(id, NSApp, "nextEventMatchingMask:untilDate:inMode:dequeue:",
	    unsigned long long, MASK(APPDEFINED), id, 0, id, (id)kCFRunLoopDefaultMode, BOOL, YES)))
		if (!iswake(event)) mb_add(others, event);
	for (unsigned long i = mak4_count(others); i > 0; i--)
		MSG2(void, NSApp, "postEvent:atStart:", id, mak4_at(others, i - 1), BOOL, YES);
}

static Ivar activeivar(void) {
	static Ivar active;
	if (!active) active = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_activeItem");
	return active;
}

static int replicaitem(id item) {
	Class type = objc_getClass("NSStatusItemReplicant");
	Ivar active = activeivar();
	return mak4_kind(item, "NSStatusItem") && ((active && object_getIvar(item, active)) ||
	    (type && MSG1(BOOL, item, "isKindOfClass:", Class, type)));
}

static id logicalitem(id item) {
	Ivar active = activeivar();
	unsigned depth;
	for (depth = 0; item && replicaitem(item) && depth < 8; ++depth) {
		id parent = active ? object_getIvar(item, active) : nil;
		if (!parent) parent = mb_getter(item, "parentItem");
		if (!mak4_kind(parent, "NSStatusItem") || parent == item) return 0;
		item = parent;
	}
	return replicaitem(item) ? 0 : item;
}

static uint64_t itemidentity(id entry) {
	Entry *d = data(entry);
	return d->identity ? d->identity : (uint64_t)mb_winnum(d->original);
}

static void
setcurrentevent(id event)
{
	SEL selector = sel_registerName("_setCurrentEvent:");
	Method method = class_getInstanceMethod(
	    objc_getClass("NSApplication"), selector);

	if (method && !strcmp(method_getTypeEncoding(method), "v24@0:8@16"))
		((void (*)(id, SEL, id))objc_msgSend)(NSApp, selector, event);
}

static const void *closedkey(void) { return sel_registerName("mak4MenubarStatusClosedItems"); }
static const void *retirekey(void) { return sel_registerName("mak4MenubarStatusRetire"); }
static void (^const retireblock)(void) = ^{ retire(); };

static id hosted(id button) {
	if (!button) return 0;
	for (unsigned long i = 0; i < mak4_count(entries); i++) {
		id entry = mak4_at(entries, i);
		if (data(entry)->button == button && data(entry)->raster)
			return entry;
	}
	return 0;
}

static Class base(id object) {
	Class type;
	for (type = object_getClass(object); type; type = class_getSuperclass(type))
		if (proxies && MSG1(BOOL, proxies, "containsObject:", id, (id)type))
			return class_getSuperclass(type);
	return object_getClass(object);
}

static void forward(id self, SEL selector, id argument) {
	((void (*)(id, SEL, id))class_getMethodImplementation(base(self), selector))(self, selector, argument);
}

static CGRect drawnslot(id entry) {
	Entry *d = data(entry);
	CGRect slot = d->panelSlot;
	if (empty(slot)) return slot;
	slot.origin.x += d->drawnOrigin.x;
	slot.size.width = MSG(CGRect, d->root, "bounds").size.width;
	return slot;
}

static id rasterowner(id view) {
	if (!installed) return 0;
	for (; view; view = MSG(id, view, "superview"))
		if (mb_assoc(view, sel_registerName("mak4WindowlessTray")))
			for (unsigned long i = 0; i < mak4_count(entries); i++)
				if (data(mak4_at(entries, i))->raster && data(mak4_at(entries, i))->root == view)
					return mak4_at(entries, i);
	return 0;
}

static id rasterroot(id view, CGRect *slot) {
	++displayrequests;
	id entry = rasterowner(view);
	if (entry && slot) *slot = drawnslot(entry);
	return entry ? data(entry)->root : 0;
}

static void rastermark(id root) {
	id entry = rasterowner(root);
	if (!entry) return;
	data(entry)->dirty = YES;
	++rastermarks;
	schedulelayout();
}

static const struct StatusViewCalls rastercalls = {rasterroot, rastermark};

static id viewstring(id root, const char *name) {
	SEL s = sel_registerName(name);
	id v = MSG1(BOOL, root, "respondsToSelector:", SEL, s) ? ((id (*)(id, SEL))objc_msgSend)(root, s) : mb_assoc(root, s);
	return mak4_kind(v, "NSString") ? v : 0;
}

static void setpaneldrawn(id entry, BOOL drawn) {
	Entry *d = data(entry);
	SEL selector = sel_registerName("mak4PanelDraws:");
	if (d->panelDrawn == drawn) return;
	d->panelDrawn = drawn;
	if (drawn) dropsurface(&d->pixels);
	if (MSG1(BOOL, d->root, "respondsToSelector:", SEL, selector))
		((void (*)(id, SEL, BOOL))objc_msgSend)(d->root, selector, drawn);
	if (!drawn) { d->dirty = YES; schedulelayout(); }
}

static void setslot(id entry, CGRect frame) {
	Entry *d = data(entry);
	if (empty(frame)) return;
	d->panelSlot = frame;
	if (d->lifecycle || d->retired)
		mak4_status_lifecycle_place(itemof(entry), frame);
	if (d->raster && !d->scene) mak4_status_views_slot(d->root, drawnslot(entry));
}

static int owntray(id entry) { return mb_flagor(mb_getter(itemof(entry), "view"), "mak4OwnTrayView", 0); }

static void
setactive(id entry, int active)
{
	Entry *d = data(entry);
	int on = active != 0;

	if (!d->raster || (!d->button && owntray(entry)) || d->highlighted == on)
		return;
	d->highlighted = on;
	d->dirty = YES;
	schedulelayout();
}

static int inpanelband(CGPoint point) {
	id list = mb_screens();
	for (unsigned long i = 0; i < mak4_count(list); i++) {
		CGRect frame = mb_frame(mak4_at(list, i));
		if (CGRectContainsPoint(frame, point))
			return point.y >= CGRectGetMaxY(frame) - panelheight - 2 * MAK4_PANEL_FLOATING_GAP - 1;
	}
	return 0;
}

static CGPoint eventpoint(id event) {
	id window = MSG(id, event, "window");
	CGEventRef cg;
	if (window) return MSG1(CGPoint, window, "convertPointToScreen:", CGPoint, MSG(CGPoint, event, "locationInWindow"));
	if ((cg = MSG(CGEventRef, event, "CGEvent"))) {
		CGPoint g = CGEventGetLocation(cg);
		return CGPointMake(g.x, CGRectGetMaxY(mb_frame(MSG(id, mb_screens(), "firstObject"))) - g.y);
	}
	return mouselocation();
}

static int traydown(id owner, id event) {
	(void)owner;
	if (!tracking.depth || !tracking.count || !inpanelband(eventpoint(event))) return 0;
	mak4_native_events_cancel(tracking.popups[0].menu);
	return 1;
}
static int traypassive(id owner, id event) { (void)owner; (void)event; return 0; }
static int slotshown(id entry) { return data(entry)->slotVisible; }

static id slotscreen(id entry) {
	id list = mb_screens(), screen;
	for (unsigned long i = 0; i < mak4_count(list); i++)
		if (CGRectIntersectsRect(mb_frame(mak4_at(list, i)), data(entry)->panelSlot)) return mak4_at(list, i);
	screen = data(entry)->original ? MSG(id, data(entry)->original, "screen") : 0;
	return screen ? screen : MSG(id, CLS("NSScreen"), "mainScreen");
}

struct Presented { id entry; int hooked, entered; };

static void presented(struct Presented *p) {
	Entry *d = data(p->entry);
	id popped;

	if (p->hooked) mak4_native_events_remove();
	d->open = NO;
	d->hovered = CGRectContainsPoint(d->panelSlot, mouselocation());
	setactive(p->entry, d->hovered);
	if (tracking.count) {
		popped = tracking.popups[--tracking.count].entry;
		mak4_assign(&tracking.popups[tracking.count].menu, 0);
		tracking.popups[tracking.count].entry = 0;
		if (popped) CFRelease(popped);
	}
	if (tracking.depth == 1)
		while (tracking.woken) { tracking.woken = 0; dropwake(); }
	--tracking.depth;
	CFRelease(p->entry);
	if (p->entered) dispatch_group_leave(mak4_calls());
}

static int present(id entry, id popped) {
	static const struct Mak4NativeEventCalls calls = {traypassive, traypassive, NULL, NULL, traydown};
	Entry *d = data(entry);
	id menu = popped ? popped : MSG(id, itemof(entry), "menu");
	CGRect bar = d->panelSlot, screen;
	CGPoint anchor;
	int top;

	if (!menu || !d->raster || tracking.count >= POPUPS) return 0;
	mak4_popup_menu_prepare(menu);
	screen = mb_frame(slotscreen(entry));
	top = CGRectGetMidY(bar) >= CGRectGetMidY(screen);
	anchor = mak4_popup_menu_location(menu, CGRectGetMinX(bar),
	    !isnan(d->popupEdge) ? d->popupEdge : top ? CGRectGetMinY(bar) : CGRectGetMaxY(bar), top);
	trace(format("present/%s/edge%g/pad%g/at%g/h%g/popped%d",
	    mb_utf8(MSG(id, itemof(entry), "autosaveName")), d->popupEdge, mak4_popup_menu_top_padding(menu),
	    anchor.y, MSG(CGSize, menu, "size").height, popped != 0));
	++presents; ++tracking.depth;
	tracking.popups[tracking.count].entry = (id)CFRetain(entry);
	tracking.popups[tracking.count].menu = 0;
	mak4_assign(&tracking.popups[tracking.count++].menu, menu);
	d->open = YES;
	setactive(entry, 1);
	{
		struct Presented p __attribute__((cleanup(presented))) = {(id)CFRetain(entry), 0, 1};
		dispatch_group_enter(mak4_calls());
		p.hooked = tracking.depth == 1 && mak4_native_events_install(&calls);
		MSG3(BOOL, menu, "popUpMenuPositioningItem:atLocation:inView:", id, 0, CGPoint, anchor, id, 0);
	}
	return 1;
}

static BOOL setopen(id entry, BOOL on) {
	if (!entry) return on;
	data(entry)->open = on;
	setactive(entry, on || data(entry)->hovered);
	return NO;
}

static void proxymousedown(id self, SEL selector, id event) {
	id entry = hosted(self);
	if (entry && present(entry, 0)) return;
	forward(self, selector, event);
}

static void proxyaction(id self, SEL selector, id arg) {
	id entry = hosted(self);
	if (entry && present(entry, 0)) return;
	forward(self, selector, arg);
}

static Class proxyclass(id self, SEL selector) { (void)selector; return base(self); }

static void proxyhighlight(id self, SEL selector, BOOL on) {
	on = setopen(hosted(self), on);
	((void (*)(id, SEL, BOOL))class_getMethodImplementation(base(self), selector))(self, selector, on);
}

static void proxycellhighlight(id self, SEL selector, BOOL on, CGRect frame, id view) {
	on = setopen(hosted(view), on);
	((void (*)(id, SEL, BOOL, CGRect, id))class_getMethodImplementation(base(self), selector))(self, selector, on, frame, view);
}

static Class allocproxy(Class type, int *fresh) {
	char name[256];
	Class proxy;
	snprintf(name, sizeof(name), "%s_%s", TEXT(MAK4_STATUS_CLASS), class_getName(type));
	*fresh = 0;
	if (!(proxy = objc_getClass(name))) {
		if (!(proxy = objc_allocateClassPair(type, name, 0))) return Nil;
		*fresh = 1;
	} else if (class_getSuperclass(proxy) != type) return Nil;
	return proxy;
}

static Class finishproxy(Class proxy, Class type, int fresh) {
	if (fresh) {
		objc_registerClassPair(proxy);
		if (class_getSuperclass(proxy) != type) return Nil;
	}
	mb_add(proxies, (id)proxy);
	return proxy;
}

static Class proxyfor(Class type) {
	static const struct mb_method methods[] = {
		{"mouseDown:", (IMP)proxymousedown, "v24@0:8@16"},
		{"rightMouseDown:", (IMP)proxyaction, "v24@0:8@16"},
		{"performClick:", (IMP)proxyaction, "v24@0:8@16"},
		{"class", (IMP)proxyclass, "#16@0:8"},
		{"highlight:", (IMP)proxyhighlight, "v20@0:8B16"},
		{"setHighlighted:", (IMP)proxyhighlight, "v20@0:8B16"},
	};
	int fresh;
	Class proxy = allocproxy(type, &fresh);
	if (!proxy) return Nil;
	if (fresh) mb_add_methods(proxy, objc_getClass("NSView"), NULL, methods, LEN(methods));
	return finishproxy(proxy, type, fresh);
}

static Class cellproxyfor(Class type) {
	SEL highlight = sel_registerName("highlight:withFrame:inView:");
	Method native = class_getInstanceMethod(type, highlight);
	int fresh;
	Class proxy;
	if (!native || !(proxy = allocproxy(type, &fresh))) return Nil;
	if (fresh) {
		class_addMethod(proxy, highlight, (IMP)proxycellhighlight, method_getTypeEncoding(native));
		class_addMethod(proxy, sel_registerName("class"), (IMP)proxyclass, "#16@0:8");
	}
	return finishproxy(proxy, type, fresh);
}

static void itembackground(id self, SEL selector, CGRect rect, BOOL highlight) {
	for (unsigned long i = 0; installed && i < mak4_count(entries); i++) {
		id entry = mak4_at(entries, i);
		if (itemof(entry) != self) continue;
		highlight = data(entry)->open != highlight ? setopen(entry, highlight) : NO;
		break;
	}
	((void (*)(id, SEL, CGRect, BOOL))backgroundhook.original)(self, selector, rect, highlight);
}

static id nativeitem(id window, id *button, int repair) {
	Class rootclass = objc_getClass("NSStatusBarContentView"), buttonclass = objc_getClass("NSStatusBarButton");
	id root = MSG(id, window, "contentView"), wrapper, candidate, item;

	if (!rootclass || !buttonclass || !root || object_getClass(root) != rootclass ||
	    mak4_count(MSG(id, root, "subviews")) != 1) return 0;
	wrapper = MSG(id, MSG(id, root, "subviews"), "firstObject");
	if (object_getClass(wrapper) != objc_getClass("NSView") ||
	    mak4_count(MSG(id, wrapper, "subviews")) != 1) return 0;
	candidate = MSG(id, MSG(id, wrapper, "subviews"), "firstObject");
	if (repair && MSG1(BOOL, candidate, "isKindOfClass:", Class, buttonclass) &&
	    mb_has(proxies, (id)object_getClass(candidate)))
		object_setClass(candidate, class_getSuperclass(object_getClass(candidate)));
	if (!MSG1(BOOL, candidate, "isKindOfClass:", Class, buttonclass) ||
	    object_getClass(candidate) != MSG(Class, candidate, "class")) return 0;
	item = mb_getter(candidate, "_statusItem");
	if (!mak4_kind(item, "NSStatusItem")) item = mb_getter(window, "statusItem");
	if (!mak4_kind(item, "NSStatusItem") || MSG(id, item, "button") != candidate || MSG(id, item, "view")) return 0;
	*button = candidate;
	return item;
}

static id customitem(id window) {
	Class rootclass = objc_getClass("NSStatusBarContentView");
	id root = MSG(id, window, "contentView"), item = mb_getter(window, "statusItem"), candidate;

	if (!mak4_kind(item, "NSStatusItem") || !rootclass ||
	    (mb_visible(item) && (!root || object_getClass(root) != rootclass))) return 0;
	candidate = MSG(id, item, "view");
	return candidate && candidate != root && ((root && MSG1(BOOL, candidate, "isDescendantOf:", id, root)) ||
	    (!mb_visible(item) && (!MSG(id, candidate, "window") || MSG(id, candidate, "window") == window))) ? item : 0;
}

static CGRect placementframe(id entry) {
	return MSG(CGRect, data(entry)->root, "bounds");
}

static int anchored(id entry, CGPoint point) {
	Entry *d;
	if (!entry) return 0;
	d = data(entry);
	return d->raster && slotshown(entry) && MSG1(BOOL, entries, "containsObject:", id, entry) &&
	    point.y >= CGRectGetMinY(d->panelSlot) - 8 && point.y <= CGRectGetMaxY(d->panelSlot);
}

static void expanderopen(id entry, BOOL open) {
	Entry *d = entry ? data(entry) : NULL;
	if (d && d->applet && !strcmp(d->applet, "controlcenter") && d->open != open) {
		d->open = open;
		schedulelayout();
	}
}

static CGPoint
boundmodule(id window, CGPoint point, int fresh)
{
	id pressed = mb_weak(&pressedentry), known, remote, entry, info, later;
	CGRect native, screen, source;
	CGPoint requested;
	struct PopupMargin margin;
	CGFloat edge;
	int laidout, top;
	Entry *d;

	known = pressed && fresh ? 0 : MSG1(id, modules, "objectForKey:", id, window);
	if (pressed && data(pressed)->scene && slotshown(pressed) && (!known || known == pressed)) {
		known = pressed;
		objc_storeWeak(&pressedentry, 0);
		MSG2(void, modules, "setObject:forKey:", id, known, id, window);
		expanderopen(known, YES);
	}
	if (known && data(known)->scene) {
		if (!slotshown(known))
			return point;
		entry = known;
		goto place;
	}
	remote = known ? known : pressed;
	native = remote ? placementframe(remote) : CGRectZero;
	if (remote && point.y >= CGRectGetMinY(native) - 8 && point.y <= CGRectGetMaxY(native)) {
		point.x += data(remote)->panelSlot.origin.x - native.origin.x;
		point.y += data(remote)->panelSlot.origin.y - native.origin.y;
	}
	entry = known ? 0 : pressed;
	if (anchored(entry, point)) {
		objc_storeWeak(&pressedentry, 0);
		MSG2(void, modules, "setObject:forKey:", id, entry, id, window);
		info = mb_dict();
		mak4_put(info, "expander", mak4_boolean(MSG1(BOOL, MSG(id, itemof(entry), "autosaveName"),
		    "isEqual:", id, STR("BentoBox"))));
		MSG3(void, mb_nc(), "postNotificationName:object:userInfo:", id,
		    STR("org.mak4.tray.popup-window"), id, window, id, info);
	} else if (!anchored(entry = known, point))
		return point;
place:
	d = data(entry);
	source = d->panelSlot;
	MSG2(void, moduleanchors, "setObject:forKey:", id,
	    MSG1(id, CLS("NSValue"), "valueWithPoint:", CGPoint,
	    CGPointMake(point.y, CGRectGetMinY(source))), id, window);
	screen = MSG(CGRect, slotscreen(entry), "frame");
	margin = mak4_popup_content(window, &laidout);
	top = CGRectGetMidY(d->panelSlot) >= CGRectGetMidY(screen);
	edge = !isnan(d->popupEdge) ? d->popupEdge : top ? CGRectGetMinY(d->panelSlot) : CGRectGetMaxY(d->panelSlot);
	requested = point;
	point = popup_place(d->panelSlot, edge, screen, MSG(CGRect, window, "frame").size, margin, d->popupSpacing);
	if (!CGPointEqualToPoint(point, requested))
		++bounded;
	trace(format("place/edge%g/margin%g,%g/%g,%g->%g,%g", edge, margin.left, margin.top,
	    requested.x, requested.y, point.x, point.y));
	if (!laidout && !mb_assoc(window, &replacedkey)) {
		mb_setassoc(window, &replacedkey, mak4_boolean(1));
		later = (id)CFRetain(window);
		dispatch_group_enter(mak4_calls());
		dispatch_async(dispatch_get_main_queue(), ^{
			if (MSG(BOOL, later, "isVisible")) {
				CGRect f = MSG(CGRect, later, "frame");
				MSG1(void, later, "setFrameTopLeftPoint:", CGPoint, CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f)));
			}
			CFRelease(later);
			dispatch_group_leave(mak4_calls());
		});
	}
	return point;
}

static void modulesettopleft(id self, SEL selector, CGPoint point) {
	IMP next = mb_addhook_next(&modulehook, selector);
	id pressed;
	int fresh = installed && modules && !MSG1(id, modules, "objectForKey:", id, self);

	++moduleplacements;
	trace(format("place/w%ld/t%.3f/press%lu/at%g,%g", MSG(long, self, "windowNumber"),
	    mak4_uptime(), hostpresses, point.x, point.y));
	if (fresh && (pressed = mb_weak(&pressedentry)) && !data(pressed)->scene)
		MSG2(void, modules, "setObject:forKey:", id, pressed, id, self);
	if (installed && modules)
		point = boundmodule(self, point, fresh);
	((void (*)(id, SEL, CGPoint))next)(self, selector, point);
}

static int ownsglobalpress(id event) {
	unsigned long type = MSG(unsigned long, event, "type"), i;
	CGPoint point;
	if (!installed || (type != LEFTDOWN && type != RIGHTDOWN && type != OTHERDOWN))
		return 0;
	point = eventpoint(event);
	if (!inpanelband(point))
		return 0;
	for (i = 0; i < mak4_count(entries); i++) {
		Entry *d = data(mak4_at(entries, i));
		if (CGRectContainsPoint(d->panelSlot, point) && d->slotVisible)
			return 1;
	}
	return 0;
}

static id addglobalmonitor(id self, SEL selector, unsigned long long mask, id handler) {
	void (^original)(id) = handler ? (void (^)(id))MSG(id, handler, "copy") : NULL;
	void (^wrapped)(id) = NULL;
	if (original) {
		wrappers++;
		wrapped = ^(id event) { if (!ownsglobalpress(event)) original(event); };
	}
	return ((id (*)(id, SEL, unsigned long long, id))monitorhook.original)(self, selector, mask, (id)wrapped);
}

static void popupstatusitemmenu(id self, SEL selector, id menu) {
	if (installed && menu)
		for (unsigned long i = 0; i < mak4_count(entries); i++) {
			id entry = mak4_at(entries, i);
			if (itemof(entry) == self && slotshown(entry) && present(entry, menu))
				return;
		}
	((void (*)(id, SEL, id))popuphook.original)(self, selector, menu);
}

static BOOL modulecanbecomekey(id self, SEL selector) {
	return installed ? NO : ((BOOL (*)(id, SEL))mb_addhook_next(&modulekeyhook, selector))(self, selector);
}

/* Reads an object-valued instance variable by exact name, or nil. */
static id
ivarobj(id obj, const char *name)
{
	Ivar iv;

	iv = obj ? class_getInstanceVariable(object_getClass(obj), name) :
	           NULL;
	return iv ? object_getIvar(obj, iv) : 0;
}

/* Copies entry's visible panel tray slot bounds into out. */
static int
bannerentryslot(id entry, struct mak4_banner_slot *out)
{
	Entry *d = data(entry);

	if (!slotshown(entry) || empty(d->panelSlot))
		return 0;
	out->x = d->panelSlot.origin.x;
	out->y = d->panelSlot.origin.y;
	out->w = d->panelSlot.size.width;
	out->h = d->panelSlot.size.height;
	out->edge = d->popupEdge;
	out->spacing = d->popupSpacing;
	out->valid = 1;
	return 1;
}

/* Matches a local SystemBannerWindow against visible hosted tray entries. */
static int
bannerlocal(void *window, struct mak4_banner_slot *out)
{
	id controller, item, sceneid, entry;
	Entry *d;
	unsigned long i;

	controller = ivarobj((id)window, "controller");
	item = ivarobj(controller, "statusItem");
	sceneid = ivarobj(item, "_sceneIdentifier");
	for (i = 0; i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		d = data(entry);
		if ((item && itemof(entry) == item) ||
		    (sceneid && d->scene && mb_eq(d->scene, sceneid)))
			return bannerentryslot(entry, out);
	}
	return 0;
}

/* Emits each visible hosted tray entry slot for cross-process banner sync. */
static void
bannerwalkslots(mak4_banner_emit_fn emit, void *ctx)
{
	unsigned long i;
	id entry, item, autosave, scene, applet;
	Entry *d;
	struct mak4_banner_slot slot;
	const char *ap, *sc, *au;

	for (i = 0; i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		if (!bannerentryslot(entry, &slot))
			continue;
		d = data(entry);
		item = itemof(entry);
		autosave = item ? MSG(id, item, "autosaveName") : 0;
		scene = d->scene ? d->scene :
		                   ivarobj(item, "_sceneIdentifier");
		applet = d->applet ?
		                 0 :
		                 viewstring(controlview(d), "mak4TrayApplet");
		ap = d->applet ? d->applet : (applet ? mb_utf8(applet) : NULL);
		sc = scene ? mb_utf8(scene) : NULL;
		au = autosave && mak4_length(autosave) ? mb_utf8(autosave) :
		                                         NULL;
		emit(ap, sc, au, &slot, ctx);
	}
}

static int hookmodules(void) {
	Class type = objc_getClass(moduleclassname), window = objc_getClass("NSWindow");
	Method basem = class_getInstanceMethod(window, sel_registerName("setFrameTopLeftPoint:"));
	int ok;
	if (modulehook.hooked)
		return 1;
	if (!type || !basem || !MSG1(BOOL, (id)type, "isSubclassOfClass:", Class, window) ||
	    strcmp(method_getTypeEncoding(basem), topleftencoding))
		return 0;
	ok = mb_addhook_install(&modulehook, type, "setFrameTopLeftPoint:", topleftencoding, (IMP)modulesettopleft);
	return ok;
}

static void unhookmodules(int final) {
	objc_storeWeak(&pressedentry, 0);
	mak4_assign(&modules, 0);
	mak4_assign(&moduleanchors, 0);
	mb_addhook_remove(&modulehook, "setFrameTopLeftPoint:", (IMP)modulesettopleft, final);
}

static id viewtree(id view, unsigned depth, unsigned *remaining) {
	id children, subviews, tree;
	unsigned long i;
	if (!view || !*remaining) return MSG(id, CLS("NSDictionary"), "dictionary");
	--*remaining;
	children = mb_arr();
	subviews = MSG(id, view, "subviews");
	for (i = 0; depth < 6 && i < mak4_count(subviews) && *remaining; i++)
		MSG1(void, children, "addObject:", id, viewtree(mak4_at(subviews, i), depth + 1, remaining));
	tree = mb_dict();
	mak4_put(tree, "class", STR(object_getClassName(view)));
	mak4_put(tree, "frame", NSStringFromRect(MSG(CGRect, view, "frame")));
	mak4_put(tree, "children", children);
	mak4_put(tree, "truncated", mak4_boolean(mak4_count(children) < mak4_count(subviews)));
	return tree;
}

static id textof(id s) { return s ? s : STR(""); }

static char *
inventory(void)
{
	id windows = mb_arr(), identities = mb_arr();
	id appwindows = MSG(id, NSApp, "windows"), window, button, item, root;
	id record, identity, logical, report, json, textstr, entry, view;
	Class windowclass = objc_getClass("NSStatusBarWindow");
	unsigned long i, k, total, identitycount;
	unsigned remaining;
	int standard;
	char *result;

	for (i = 0; i < mak4_count(appwindows); i++) {
		window = mak4_at(appwindows, i);
		if (!windowclass || !MSG1(BOOL, window, "isKindOfClass:", Class, windowclass)) continue;
		button = 0;
		item = mb_getter(window, "statusItem");
		standard = nativeitem(window, &button, 0) != 0;
		root = MSG(id, window, "contentView");
		for (k = 0; k < mak4_count(entries); k++) {
			entry = mak4_at(entries, k);
			if (data(entry)->original == window) {
				root = data(entry)->root;
				standard = data(entry)->button != 0;
				item = itemof(entry);
			}
		}
		remaining = 128;
		record = mb_dict();
		mak4_put(record, "windowClass", STR(object_getClassName(window)));
		mak4_put(record, "visible", mak4_boolean(MSG(BOOL, window, "isVisible")));
		mak4_put(record, "standard", mak4_boolean(standard));
		mak4_put(record, "viewTree", viewtree(root, 0, &remaining));
		if (mak4_kind(item, "NSStatusItem")) {
			logical = logicalitem(item);
			identity = mb_dict();
			mak4_put(identity, "window", mak4_integer(MSG(long, window, "windowNumber")));
			mak4_put(identity, "class", STR(object_getClassName(item)));
			mak4_put(identity, "replica", mak4_boolean(replicaitem(item)));
			mak4_put(identity, "logicalName", textof(logical ? MSG(id, logical, "autosaveName") : 0));
			MSG1(void, identities, "addObject:", id, identity);
			mak4_put(record, "autosaveName", textof(MSG(id, item, "autosaveName")));
			mak4_put(record, "hasMenu", mak4_boolean(MSG(id, item, "menu") != 0));
			view = MSG(id, item, "view");
			mak4_put(record, "customViewClass", view ? STR(object_getClassName(view)) : STR(""));
		}
		MSG1(void, windows, "addObject:", id, record);
	}
	total = mak4_count(windows);
	identitycount = mak4_count(identities);
	report = mb_dict();
	mak4_put(report, "windows", windows);
	mak4_put(report, "logicalItems", identities);
	for (;;) {
		mak4_put(report, "omittedWindows", mak4_integer(total - mak4_count(windows)));
		mak4_put(report, "omittedLogicalItems", mak4_integer(identitycount - mak4_count(identities)));
		json = MSG3(id, CLS("NSJSONSerialization"), "dataWithJSONObject:options:error:",
		    id, report, unsigned long, 2, id *, NULL);
		if (!json || MSG(unsigned long, json, "length") <= 3800) break;
		if (mak4_count(windows)) MSG(void, windows, "removeLastObject");
		else if (mak4_count(identities)) MSG(void, identities, "removeLastObject");
		else break;
	}
	textstr = json ? MSG(id, MSG2(id, MSG(id, CLS("NSString"), "alloc"),
	    "initWithData:encoding:", id, json, unsigned long, 4), "autorelease") : 0;
	if (asprintf(&result, "PASS: native status inventory; views unchanged.\n%s\n",
	    textstr ? mb_utf8(textstr) : "{}") < 0)
		return NULL;
	return result;
}

static void
watch(id entry, id name, id object, void (^callback)(void))
{
	id *weak = calloc(1, sizeof(*weak)), token;
	void (^copied)(void) = (void (^)(void))MSG(id, (id)callback, "copy");

	if (!weak)
		abort();
	objc_storeWeak(weak, entry);
	token = MSG4(id, mb_nc(),
	    "addObserverForName:object:queue:usingBlock:", id, name, id, object, id, 0,
	    void (^)(id), ^(id note) {
		id strong = objc_loadWeakRetained(weak);
		(void)note;
		if (installed && strong && MSG1(BOOL, entries, "containsObject:", id, strong))
			copied();
		if (strong)
			CFRelease(strong);
	});
	MSG1(void, data(entry)->observers, "addObject:", id, token);
	mb_setassoc(token, sel_registerName("mak4StatusWeak"),
	    MSG(id, MSG2(id, MSG(id, CLS("NSValue"), "alloc"), "initWithBytes:objCType:",
	    void *, &weak, const char *, "^v"), "autorelease"));
	mb_setassoc(token, sel_registerName("mak4StatusBlock"), (id)copied);
	MSG(void, (id)copied, "release");
	++observing;
}

static void
unwatch(id entry)
{
	id center = mb_nc(), token, cell, obs = data(entry)->observers;
	id *weak;
	unsigned long i;

	for (i = 0; i < mak4_count(obs); i++) {
		token = mak4_at(obs, i);
		MSG1(void, center, "removeObserver:", id, token);
		weak = NULL;
		if ((cell = mb_assoc(token, sel_registerName("mak4StatusWeak"))))
			MSG1(void, cell, "getValue:", void *, &weak);
		mb_weak_free(&weak);
		mb_setassoc(token, sel_registerName("mak4StatusWeak"), 0);
		mb_setassoc(token, sel_registerName("mak4StatusBlock"), 0);
	}
	observing -= mak4_count(obs);
	mak4_assign(&data(entry)->observers, 0);
}

static void
watchclose(id entry, id window)
{
	watch(entry, NSWindowWillCloseNotification, window, ^{
		mak4_status_registration_closed(window, itemof(entry));
		unhost(entry);
		orderout(window);
	});
}

static void watchframes(id entry, id window) {
	id names[3] = {NSWindowDidMoveNotification, NSWindowDidResizeNotification, NSWindowDidChangeScreenNotification};
	int i;
	watch(entry, NSViewFrameDidChangeNotification, data(entry)->root, ^{ if (!laying) schedulelayout(); });
	for (i = 0; window && i < 3; i++)
		watch(entry, names[i], window, ^{ schedulelayout(); });
}

static void lifecycleadded(id entry) { MSG1(void, entries, "addObject:", id, entry); watchframes(entry, 0); }
static void lifecycleremoved(id entry) { unhost(entry); }
static struct Mak4StatusEntry *lifecycledata(id entry) { return data(entry); }
static const struct Mak4StatusLifecycleCalls lifecyclecalls = {
	proxyfor, cellproxyfor, lifecycleadded, lifecycleremoved, mak4_status_entry_create, lifecycledata
};

static int restrictedowner(void) {
	return !mak4_status_transport_available(pixeltransport,
	    mb_utf8(mak4_remote_own_port()), mb_utf8(mak4_remote_channel("org.mak4.panel.status-pixels")));
}

static id rootconstraints(id root, id from) {
	id constraints = mb_arr(), list, c, ancestor;
	for (ancestor = from; ancestor; ancestor = MSG(id, ancestor, "superview")) {
		list = MSG(id, ancestor, "constraints");
		for (unsigned long i = 0; i < mak4_count(list); i++) {
			c = mak4_at(list, i);
			if (MSG(id, c, "firstItem") == root || MSG(id, c, "secondItem") == root)
				MSG1(void, constraints, "addObject:", id, c);
		}
	}
	return constraints;
}

static void saveroot(id entry, id window, id item, id root, id button, Class proxy) {
	Entry *d = data(entry);
	mak4_assign(&d->original, window);
	mak4_assign(&d->root, root);
	mak4_assign(&d->savedAppearance, MSG(id, root, "appearance"));
	mak4_assign(&d->button, button);
	mak4_status_entry_set_item(d, item);
	mak4_status_entry_sequence(entry);
	d->buttonClass = button ? object_getClass(button) : Nil;
	d->proxy = proxy;
	d->savedFrame = MSG(CGRect, root, "frame");
	d->savedButtonFrame = button ? MSG(CGRect, button, "frame") : CGRectZero;
	d->savedMask = MSG(unsigned long, root, "autoresizingMask");
	d->savedPosts = MSG(BOOL, root, "postsFrameChangedNotifications");
	d->savedTranslates = MSG(BOOL, root, "translatesAutoresizingMaskIntoConstraints");
	mak4_assign(&d->observers, mb_arr());
	d->native = CGRectZero;
}

static void proxycell(id entry, id button) {
	Entry *d = data(entry);
	id cell = MSG(id, button, "cell");
	d->cellClass = cell ? object_getClass(cell) : Nil;
	if ((d->cellProxy = cell ? cellproxyfor(d->cellClass) : Nil))
		object_setClass(cell, d->cellProxy);
}

static void detachfrombar(Entry *d, id root, id from) {
	mak4_assign(&d->nativeParent, MSG(id, root, "superview"));
	mak4_assign(&d->nativeConstraints, rootconstraints(root, from));
	MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id, d->nativeConstraints);
	MSG(void, root, "removeFromSuperview");
}

static void
finishraster(id entry, id window, id item, id root, int context)
{
	Entry *d = data(entry);

	MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, YES);
	mb_setassoc(root, sel_registerName("mak4WindowlessTray"), mak4_boolean(1));
	d->retired = mak4_status_lifecycle_retire_fallback(item, window, root,
	    context, &d->identity);
	if (!d->retired) {
		d->retired = mak4_status_registration_retire(item);
		if (!d->identity && mb_winnum(window) > 0)
			d->identity = (uint64_t)mb_winnum(window);
	}
	MSG1(void, entries, "addObject:", id, entry);
	watchframes(entry, d->retired ? 0 : window);
	if (!d->retired)
		watchclose(entry, window);
	CFRelease(root);
}

static void
hostbutton(id entry, id window, id item, id button, Class proxy)
{
	Entry *d = data(entry);
	id root = MSG(id, button, "superview"), appearance = MSG(id, root, "effectiveAppearance");

	saveroot(entry, window, item, root, button, proxy);
	d->raster = d->dirty = YES;
	CFRetain(root);
	detachfrombar(d, root, MSG(id, root, "superview"));
	MSG1(void, root, "setAppearance:", id, appearance);
	mak4_assign(&d->buttonHeight, MSG1(id, MSG(id, root, "heightAnchor"),
	    "constraintEqualToConstant:", CGFloat,
	    d->savedFrame.size.height > 0 ? d->savedFrame.size.height : 22));
	MSG1(void, d->buttonHeight, "setActive:", BOOL, YES);
	object_setClass(button, proxy);
	proxycell(entry, button);
	MSG1(void, button, "highlight:", BOOL, NO);
	finishraster(entry, window, item, root, 0);
}

static void scenewindows(id replicas, int retire) {
	for (unsigned long i = 0; i < mak4_count(replicas); i++)
		(retire ? mak4_status_scene_retire_window : mak4_status_scene_restore_window)(mak4_at(replicas, i));
}

static void restorescenemissing(id old, id replicas) {
	for (unsigned long j = 0; j < mak4_count(old); j++)
		if (!MSG1(BOOL, replicas, "containsObject:", id, mak4_at(old, j)))
			mak4_status_scene_restore_window(mak4_at(old, j));
}

static void hostinertscene(id name, id replicas) {
	if (!inertscenes) mak4_assign(&inertscenes, mb_dict());
	restorescenemissing(MSG1(id, inertscenes, "objectForKey:", id, name), replicas);
	MSG2(void, inertscenes, "setObject:forKey:", id, replicas, id, name);
	scenewindows(replicas, 1);
}

static void inertscenesback(void) {
	id keys = inertscenes ? MSG(id, inertscenes, "allKeys") : 0;
	for (unsigned long i = 0; i < mak4_count(keys); i++)
		scenewindows(MSG1(id, inertscenes, "objectForKey:", id, mak4_at(keys, i)), 0);
	mak4_assign(&inertscenes, 0);
}

static void hostsceneclock(id name, id replicas) {
	id clock, record;
	if (!inertclocks) mak4_assign(&inertclocks, mb_arr());
	for (unsigned long i = 0; i < mak4_count(inertclocks); i++) {
		clock = mak4_at(inertclocks, i);
		if (!MSG1(BOOL, mak4_get(clock, "scene"), "isEqual:", id, name)) continue;
		restorescenemissing(mak4_get(clock, "windows"), replicas);
		mak4_put(clock, "windows", replicas);
		scenewindows(replicas, 1);
		return;
	}
	record = mb_dict();
	mak4_put(record, "scene", name); mak4_put(record, "windows", replicas);
	scenewindows(replicas, 1);
	MSG1(void, inertclocks, "addObject:", id, record);
	++skipped;
}

static void hostclock(id window, id logical) {
	id clock, record;
	int saved = 0, retired = 0;
	if (!inertclocks) mak4_assign(&inertclocks, mb_arr());
	for (unsigned long i = 0; i < mak4_count(inertclocks); i++) {
		clock = mak4_at(inertclocks, i);
		if (mak4_get(clock, "window") == window) saved = 1;
		if (logical && mak4_get(clock, "item") == logical) retired = 1;
	}
	if (!saved) {
		record = mb_dict();
		mak4_put(record, "window", window);
		if (!retired && logical && mak4_kind(logical, "NSSceneStatusItem")) {
			if (mak4_status_lifecycle_inert(logical)) mak4_put(record, "item", logical);
		} else if (!retired && logical && mak4_status_registration_retire(logical)) {
			mak4_put(record, "item", logical);
			mak4_status_lifecycle_inert(logical);
		}
		MSG1(void, inertclocks, "addObject:", id, record);
	}
	++skipped;
}

static int isclock(id window, id logical) {
	(void)window;
	if (logical && MSG1(BOOL, MSG(id, logical, "autosaveName"), "isEqual:", id, STR("Clock"))) return 1;
	for (unsigned long i = 0; logical && i < mak4_count(inertclocks); i++)
		if (logicalitem(mb_getter(mak4_get(mak4_at(inertclocks, i), "window"), "statusItem")) == logical)
			return 1;
	return 0;
}

static void
hostraster(id entry, id window, id item, id root, Class proxy, int windowed)
{
	Entry *d = data(entry);

	saveroot(entry, window, item, root, 0, proxy);
	d->raster = d->dirty = YES;
	CFRetain(root);
	detachfrombar(d, root, windowed ? MSG(id, root, "superview") : root);
	if (!windowed)
		MSG1(void, root, "setTranslatesAutoresizingMaskIntoConstraints:",
		    BOOL, YES);
	finishraster(entry, window, item, root, windowed);
}

static void
host(id window)
{
	id button = 0, item, logical, closed, entry, owned, wrapper;
	Class proxy;

	if (MSG(long, window, "windowNumber") == 0 || mak4_status_model_context(window)) return;
	item = mb_getter(window, "statusItem");
	if (!mak4_kind(item, "NSStatusItem") || mb_getter(item, "_window") != window ||
	    !mak4_status_contract())
		return;
	if (!replicaitem(item) && (mak4_kind(item, "NSSceneStatusItem") || mak4_kind(item, "NSLocalStatusItem")) &&
	    !MSG1(BOOL, mak4_status_native_items(), "containsObject:", id, item))
		return;
	item = nativeitem(window, &button, 1);
	proxy = item ? proxyfor(object_getClass(button)) : Nil;
	if (!item && hostcustom) item = customitem(window);
	if (!proxy && (button || !item)) { ++skipped; return; }
	logical = logicalitem(item);
	if (isclock(window, logical)) { hostclock(window, logical); return; }
	if (replicaitem(item)) { ++skipped; return; }
	closed = objc_getAssociatedObject(window, closedkey());
	if (closed && MSG1(BOOL, closed, "containsObject:", id, item))
		return;
	owned = mb_getter(item, "view");
	wrapper = button ? MSG(id, button, "superview") : 0;
	if (button && proxy && !owned && mak4_status_views_hooked() &&
	    wrapper && MSG(id, wrapper, "superview") &&
	    mak4_count(MSG(id, wrapper, "subviews")) == 1 &&
	    MSG(id, MSG(id, wrapper, "subviews"), "firstObject") == button) {
		if (hostbuttons && !restrictedowner() && mak4_status_lifecycle_retire(item))
			return;
		if (MSG(BOOL, window, "isVisible") || MSG(BOOL, item, "isVisible")) {
			if (!(entry = mak4_status_entry_create()))
				mak4_raise(STR("NSMallocException"), "Cannot create status entry");
			hostbutton(entry, window, item, button, proxy);
		}
		return;
	}
	if (owned && hostcustom && !button && mak4_status_views_hooked()) {
		if (!restrictedowner() && mak4_status_lifecycle_retire(item))
			return;
		if (!MSG(BOOL, window, "isVisible") && !MSG(BOOL, item, "isVisible"))
			return;
		if (!(entry = mak4_status_entry_create()))
			mak4_raise(STR("NSMallocException"), "Cannot create status entry");
		hostraster(entry, window, item, owned, proxy,
		    mak4_status_requires_window(owned));
		return;
	}
	++skipped;
}

static int known(id window) {
	for (unsigned long i = 0; i < mak4_count(entries); i++)
		if (data(mak4_at(entries, i))->original == window) return 1;
	return 0;
}

static void adoptwindow(id window) {
	Class windowclass = objc_getClass("NSStatusBarWindow");
	unsigned long before;
	if (!windowclass || !MSG1(BOOL, window, "isKindOfClass:", Class, windowclass) ||
	    (rejected && MSG1(BOOL, rejected, "containsObject:", id, window)) || known(window))
		return;
	before = mak4_count(entries);
	host(window);
	if (mak4_count(entries) != before) {
		++autoadopted;
		schedulelayout();
	} else if (MSG(BOOL, window, "isVisible"))
		MSG1(void, rejected, "addObject:", id, window);
}

static void adopt(void) {
	Class windowclass = objc_getClass("NSStatusBarWindow");
	id windows, window, native, item;
	unsigned long i;
	if (!windowclass) return;
	scenesdirty = 1; sceneunresolved = 0; skipped = 0;
	MSG(void, rejected, "removeAllObjects");
	native = mak4_status_native_items();
	for (i = 0; i < mak4_count(native); i++) {
		item = mak4_at(native, i);
		if (!replicaitem(item) && (window = mb_getter(item, "_window")) && !known(window))
			host(window);
	}
	windows = MSG(id, MSG(id, NSApp, "windows"), "copy");
	for (i = 0; i < mak4_count(windows); i++) {
		window = mak4_at(windows, i);
		if (MSG1(BOOL, window, "isKindOfClass:", Class, windowclass) && !known(window))
			host(window);
	}
	CFRelease(windows);
}

static void restoreconstraints(Entry *d) {
	if (d->nativeConstraints)
		MSG1(void, CLS("NSLayoutConstraint"), "activateConstraints:", id, d->nativeConstraints);
}

static void restorebuttonclass(Entry *d) {
	id button = d->button, cell;
	if (!button) return;
	if (object_getClass(button) == d->proxy) object_setClass(button, d->buttonClass);
	else ++keptclasses;
	cell = MSG(id, button, "cell");
	if (d->cellProxy && cell && object_getClass(cell) == d->cellProxy)
		object_setClass(cell, d->cellClass);
}

static void
restoreview(Entry *d, id root, int attach, CGRect frame)
{
	if (attach && d->nativeParent && MSG(id, root, "superview") != d->nativeParent)
		MSG1(void, d->nativeParent, "addSubview:", id, root);
	if (frame.size.width >= 0 && !CGRectEqualToRect(MSG(CGRect, root, "frame"), frame))
		MSG1(void, root, "setFrame:", CGRect, frame);
	MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, d->savedPosts);
	MSG1(void, root, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, d->savedTranslates);
	if (attach)
		restoreconstraints(d);
}

static void
unhostraster(id entry, int removed)
{
	Entry *d = data(entry);
	id root = d->root, button = d->button, item = itemof(entry);
	int owns = !button && item && mb_getter(item, "view") == root;
	int wake = 0;

	if (d->retired && !d->lifecycle) {
		wake = mak4_status_lifecycle_restore_fallback(item, d->original,
		    removed);
		if (!wake && !removed && item)
			mak4_status_registration_restore(item);
		d->retired = NO;
	}
	if (!root)
		goto finish;
	setpaneldrawn(entry, NO);
	MSG1(void, root, "setAppearance:", id, d->savedAppearance);
	mb_setassoc(root, sel_registerName("mak4WindowlessTray"), 0);
	if (button) {
		MSG1(void, d->buttonHeight, "setActive:", BOOL, NO);
		mak4_assign(&d->buttonHeight, 0);
		d->highlighted = NO;
		d->pressedButton = 0;
		restorebuttonclass(d);
		if (!removed)
			restoreview(d, root, 1, CGRectMake(0, 0, -1, 0));
	} else {
		MSG1(void, root, "setAutoresizingMask:", unsigned long,
		    d->savedMask);
		if (!removed)
			restoreview(d, root, owns, d->savedFrame);
	}
finish:
	if (wake)
		mak4_status_lifecycle_wake_fallback(item);
}

static void
unhostentry(id entry, int removed)
{
	Entry *d;
	int i;

	if (!entries || !MSG1(BOOL, entries, "containsObject:", id, entry))
		return;
	CFRetain(entry);
	d = data(entry);
	if (mb_weak(&pressedentry) == entry)
		objc_storeWeak(&pressedentry, 0);
	if (tracking.depth) {
		for (i = 0; i < tracking.count; i++) {
			if (tracking.popups[i].entry != entry)
				continue;
			MSG(void, tracking.popups[i].menu,
			    "cancelTrackingWithoutAnimation");
			if (!tracking.woken) {
				tracking.woken = 1;
				MSG2(void, NSApp, "postEvent:atStart:", id,
				    wakeevent(), BOOL, NO);
			}
		}
	}
	unwatch(entry);
	if (d->scene)
		scenewindows(d->replicas, 0);
	else
		unhostraster(entry, removed);
	MSG1(void, entries, "removeObject:", id, entry);
	CFRelease(entry);
}

static void
unhost(id entry)
{
	unhostentry(entry, 0);
}

static int
pubmsg(const char *verb, id message, int fallback)
{
	kern_return_t result = pixeltransport ?
	    mak4_status_owner_message(pixeltransport, verb, mb_utf8(message)) : -1;

	if (result == MACH_SEND_TIMED_OUT)
		return 0;
	if (!pixeltransport || (fallback && result != KERN_SUCCESS)) {
		if (!strcmp(verb, "tray"))
			mak4_remote_publish("tray", message);
		else
			MSG4(void, mb_dnc(), "postNotificationName:object:userInfo:deliverImmediately:",
			    id, mak4_remote_channel("org.mak4.panel.status"), id, message, id, 0, BOOL, YES);
	}
	return 1;
}

static void
announcewidth(CGFloat width)
{
	if (width != announcedwidth && pubmsg("status", format("%d %.2f", (int)getpid(), (double)width), 1))
		announcedwidth = width;
}

static id
traydict(id entry, id winval, CGFloat x, CGFloat y, CGSize size, CGFloat cellh, CGFloat length)
{
	id surface = mb_dict();
	double position = mak4_status_preferred_position(itemof(entry));

	mak4_put(surface, "window", winval);
	mak4_put(surface, "port", mak4_remote_own_port());
	mak4_put(surface, "x", mak4_number(x - panelright));
	mak4_put(surface, "y", mak4_number(y - panely));
	mak4_put(surface, "width", mak4_number(size.width));
	mak4_put(surface, "height", mak4_number(cellh));
	mak4_put(surface, "length", mak4_number(length));
	mak4_put(surface, "sequence", mb_u64(mak4_status_entry_sequence(entry)));
	if (isfinite(position))
		mak4_put(surface, "position", mak4_number(position));
	return surface;
}

static id
publishedframe(id entry, CGFloat x, CGFloat y, CGSize size, CGFloat cellh, CGFloat scale)
{
	Entry *d = data(entry);
	id surface = traydict(entry, mb_u64(itemidentity(entry)), x, y, size, cellh,
	    d->applet || owntray(entry) ? 22 : size.width), view, applet, icon, label, item = itemof(entry);

	mak4_put(surface, "raster", mak4_boolean(d->raster));
	mak4_put(surface, "scale", mak4_number(scale));
	if (d->scene) {
		if (d->applet) {
			mak4_put(surface, "applet", STR(d->applet));
			mak4_put(surface, "interactive", mak4_boolean(1));
			if (d->open && !strcmp(d->applet, "controlcenter"))
				mak4_put(surface, "icon", STR("arrow-up"));
		}
		view = mak4_status_scene_item(d->root);
		label = mb_getter(view, "accessibilityLabel");
		mak4_put(surface, "axLabel", mak4_kind(label, "NSString") ? label : d->scene);
		mak4_put(surface, "axEnabled", mak4_boolean(view != nil));
		mak4_put(surface, "position", mak4_number(-CGRectGetMaxX(MSG(CGRect, d->original, "frame"))));
		return surface;
	}
	view = controlview(d);
	MSG1(void, surface, "addEntriesFromDictionary:", id,
	    mak4_status_accessibility(view, item && MSG(id, item, "menu")));
	if ((applet = viewstring(view, "mak4TrayApplet"))) {
		mak4_put(surface, "applet", applet);
		if ((icon = viewstring(view, "mak4TrayAppletIcon")))
			mak4_put(surface, "icon", icon);
		if ((label = viewstring(view, "mak4TrayAppletLabel")))
			mak4_put(surface, "label", label);
	}
	return surface;
}

static void
renderframe(id entry, CGRect frame, CGFloat scale)
{
	Entry *d = data(entry);
	IOSurfaceRef surface, previous;
	int published = 0;
	id foreground = mak4_get(configuration, "text");

	if (mak4_count(foreground) == 3)
		mak4_status_render_appearance(d->root,
		    mak4_double(mak4_at(foreground, 0)), mak4_double(mak4_at(foreground, 1)),
		    mak4_double(mak4_at(foreground, 2)));
	mak4_status_views_rendering(1);
	surface = mak4_status_render_cached(&d->canvas, d->scene ? nil : d->root,
	    controlview(d), frame.size.width, frame.size.height, scale,
	    d->highlighted, d->pixels);
	mak4_status_views_rendering(0);
	++pixelrenders;
	++d->renders;
	if (!surface) {
		++pixelfailures;
		return;
	}
	previous = d->pixels ? (IOSurfaceRef)CFRetain(d->pixels) : NULL;
	pixellastresult = pixeltransport ?
	    mak4_status_owner_publish(pixeltransport, itemidentity(entry), surface, &d->pixels, &published) :
	    mak4_status_publish_pixels(mb_utf8(mak4_remote_channel("org.mak4.panel.status-pixels")),
	    &pixelhost, itemidentity(entry), surface, &d->pixels, &published);
	if (pixellastresult == KERN_SUCCESS) {
		d->dirty = NO;
		if (published) {
			++pixelpublishes;
			++d->publishes;
			if (previous && previous != d->pixels) {
				dropsurface(&d->released);
				d->released = previous;
				previous = NULL;
			}
		} else
			++pixelunchanged;
	} else {
		++pixelfailures;
		if (pixellastresult == MACH_SEND_TIMED_OUT)
			mak4_status_retry_schedule(&pixelretry, schedulelayout);
	}
	CFRelease(surface);
	dropsurface(&previous);
}

static id
rastersurface(id entry, CGFloat x, CGFloat y, CGSize size, CGFloat cellh)
{
	Entry *d = data(entry);
	CGSize cell = d->cell.width > 0 ? d->cell : CGSizeMake(size.width, cellh);
	CGRect frame = CGRectMake(0, 0, cell.width, cell.height);
	CGFloat scale = d->slotScale > 0 ? d->slotScale :
	    MSG(CGFloat, d->original, "backingScaleFactor");
	CGPoint origin;

	if (scale <= 0)
		scale = 1;
	if (d->scene) {
		if (d->dirty && d->pixelBound)
			renderframe(entry, frame, scale);
		return publishedframe(entry, x, y, size, cellh, scale);
	}
	if (d->button) {
		if (!CGSizeEqualToSize(d->rendered, frame.size)) {
			d->rendered = frame.size;
			d->dirty = YES;
		}
	} else if (mak4_status_content_place(d->root, size, cell, owntray(entry)))
		d->dirty = YES;
	origin = mak4_status_content_origin(d->root, controlview(d), cell, scale);
	mak4_status_model_align(d->root, origin.x, origin.y);
	if (!CGPointEqualToPoint(origin, d->drawnOrigin)) {
		d->drawnOrigin = origin;
		mak4_status_views_slot(d->root, drawnslot(entry));
	}
	if (d->pixelScale != scale) {
		d->pixelScale = scale;
		d->dirty = YES;
	}
	if (d->dirty && d->pixelBound && !d->panelDrawn)
		renderframe(entry, frame, scale);
	if (d->panelDrawn)
		d->dirty = NO;
	return publishedframe(entry, x, y, size, cellh, scale);
}

static void
publishtray(id surfaces)
{
	id body = mb_dict(), message;

	mak4_put(body, "pid", mak4_integer(getpid()));
	mak4_put(body, "surfaces", surfaces);
	message = mak4_remote_encode(body);
	if (publishedsurfaces && MSG1(BOOL, publishedsurfaces, "isEqual:", id, message))
		return;
	if (!pubmsg("tray", message, 1))
		return;
	mak4_assign(&publishedsurfaces, message);
	++traypublishes;
}

static void
panellayout(id *shown, size_t n)
{
	struct Mak4StatusOrder *order;
	struct TrayGridMetrics grid;
	id surfaces = mb_arr(), surface;
	CGFloat total = 0, x, y, cellh;
	CGSize size;
	size_t i;
	unsigned long index = 0;
	int owngrid = n > 0;

	for (i = 0; i < n; i++)
		if (data(shown[i])->raster && data(shown[i])->button)
			MSG(void, data(shown[i])->root, "layoutSubtreeIfNeeded");
	if (n && (order = calloc(n, sizeof(*order)))) {
		for (i = 0; i < n; i++)
			order[i] = (struct Mak4StatusOrder){
			    mak4_status_preferred_position(itemof(shown[i])),
			    mak4_status_entry_sequence(shown[i]), i, shown[i]};
		mak4_status_order(order, n);
		for (i = 0; i < n; i++) shown[i] = order[i].value;
		free(order);
	}
	for (i = 0; i < n; i++)
		owngrid &= owntray(shown[i]) || data(shown[i])->applet;
	grid = tray_grid_metrics((int)lround(panelheight), n);
	if (owngrid) total = grid.columns * grid.cellWidth;
	else for (i = 0; i < n; i++)
		total += (owntray(shown[i]) || data(shown[i])->applet) ?
		    grid.cellWidth : MSG(CGRect, data(shown[i])->root, "frame").size.width;
	announcewidth(total);
	x = panelright;
	if (panelright < 0)
		return;
	for (i = 0; i < n; i++) {
		size = MSG(CGRect, data(shown[i])->root, "frame").size;
		if (owntray(shown[i]) || data(shown[i])->applet) size.width = grid.cellWidth;
		cellh = owngrid ? grid.cellHeight : panelheight;
		x = owngrid ? panelright - (index / grid.rows + 1) * grid.cellWidth : x - size.width;
		y = owngrid ? panely + panelheight - (index % grid.rows + 1) * cellh : panely;
		++index;
		if (data(shown[i])->applet) {
			data(shown[i])->dirty = NO;
			surface = publishedframe(shown[i], x, y, size, cellh, 1);
		} else
			surface = rastersurface(shown[i], x, y, size, cellh);
		if (surface) MSG1(void, surfaces, "addObject:", id, surface);
	}
	publishtray(surfaces);
}

static void
stopscenetimer(void)
{
	if (!scenetimer)
		return;
	dispatch_source_cancel(scenetimer);
	dispatch_release(scenetimer);
	scenetimer = NULL;
}

static void
syncscenes(void)
{
	id windows, names, name, copy, entry, window, replicas, clock;
	const char *identifier, *applet;
	Entry *d;
	unsigned long i;
	int unresolved = 0;

	windows = mak4_status_scene_windows(&unresolved);
	scenesdirty = 0;
	for (i = mak4_count(inertclocks); i > 0; i--) {
		clock = mak4_at(inertclocks, i - 1);
		if (!(name = mak4_get(clock, "scene"))) continue;
		if ((replicas = mb_get(windows, name))) { hostsceneclock(name, replicas); mb_del(windows, name); }
		else { scenewindows(mak4_get(clock, "windows"), 0); MSG1(void, inertclocks, "removeObjectAtIndex:", unsigned long, i - 1); }
	}
	names = inertscenes ? MSG(id, inertscenes, "allKeys") : 0;
	for (i = 0; i < mak4_count(names); i++) {
		name = mak4_at(names, i);
		if ((replicas = mb_get(windows, name))) { hostinertscene(name, replicas); mb_del(windows, name); }
		else { scenewindows(mb_get(inertscenes, name), 0); mb_del(inertscenes, name); }
	}
	copy = mb_copy(entries);
	for (i = 0; i < mak4_count(copy); i++) {
		entry = mak4_at(copy, i); d = data(entry);
		if (!d->scene) continue;
		if (!(replicas = mb_get(windows, d->scene))) { unhost(entry); continue; }
		restorescenemissing(d->replicas, replicas);
		mak4_assign(&d->replicas, replicas);
		scenewindows(replicas, 1);
		window = mak4_status_scene_representative(replicas);
		mak4_assign(&d->original, window);
		mak4_assign(&d->root, MSG(id, window, "contentView"));
		if (d->raster)
			d->dirty = YES;
		mb_del(windows, d->scene);
	}
	CFRelease(copy);
	names = MSG(id, windows, "allKeys");
	for (i = 0; i < mak4_count(names); i++) {
		name = mak4_at(names, i); identifier = mb_utf8(name); replicas = mb_get(windows, name);
		if (!strcmp(identifier, "com.apple.menuextra.clock")) { hostsceneclock(name, replicas); continue; }
		applet = mak4_status_scene_applet(identifier);
		if (!applet && mak4_status_scene_builtin(identifier)) { hostinertscene(name, replicas); continue; }
		if (!(window = mak4_status_scene_representative(replicas)) || !(entry = mak4_status_entry_create())) continue;
		d = data(entry);
		mak4_assign(&d->scene, name); mak4_assign(&d->replicas, replicas);
		mak4_assign(&d->original, window); mak4_assign(&d->root, MSG(id, window, "contentView"));
		d->identity = MSG(unsigned long long, window, "windowNumber");
		d->applet = applet;
		scenewindows(replicas, 1);
		if (!applet)
			d->raster = d->dirty = YES;
		mb_add(entries, entry);
	}
	if (!unresolved)
		sceneunresolved = 0;
	if (!unresolved || sceneunresolved >= 20) {
		stopscenetimer();
		return;
	}
	++sceneunresolved;
	if (!scenetimer && (scenetimer = dispatch_source_create(
				    DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
				    dispatch_get_main_queue()))) {
		dispatch_group_enter(mak4_calls());
		dispatch_source_set_cancel_handler(scenetimer, ^{
		  dispatch_group_leave(mak4_calls());
		});
		dispatch_source_set_event_handler(scenetimer, ^{
		  scenesdirty = 1;
		  schedulelayout();
		});
		dispatch_source_set_timer(
			scenetimer,
			dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 4),
			NSEC_PER_SEC / 4, NSEC_PER_SEC / 16);
		dispatch_resume(scenetimer);
	}
}

static void
layout(void)
{
	id copy, native, entry, item, window, *shown;
	size_t n = 0;
	unsigned long i;
	Entry *d;

	layoutpending = 0;
	if (!installed) return;
	mak4_status_lifecycle_sync(entries, &lifecyclecalls);
	++layouts;
	laying = 1;
	if (scenesdirty) syncscenes();
	native = mak4_status_native_items();
	copy = MSG(id, entries, "copy");
	if (!(shown = calloc(mak4_count(copy) + 1, sizeof(*shown)))) abort();
	for (i = 0; i < mak4_count(copy); i++) {
		entry = mak4_at(copy, i);
		d = data(entry);
		if (d->scene) { shown[n++] = entry; continue; }
		if (!(item = itemof(entry)) || (!d->lifecycle &&
		    (mak4_status_lifecycle_fallback_removed(item) ||
		    (d->retired && (mak4_kind(item, "NSSceneStatusItem") ||
		    mak4_kind(item, "NSLocalStatusItem")) && native &&
		    !MSG1(BOOL, native, "containsObject:", id, item))))) {
			unhostentry(entry, 1);
			continue;
		}
		mak4_status_model_show(d->root, d->slotVisible);
		if (d->raster && !d->button && mb_getter(item, "view") != d->root) {
			window = d->original ? (id)CFRetain(d->original) : 0;
			unhost(entry);
			if (window) { host(window); CFRelease(window); }
			schedulelayout();
			continue;
		}
		if (!MSG(BOOL, item, "isVisible")) continue;
		shown[n++] = entry;
	}
	panellayout(shown, n);
	free(shown);
	CFRelease(copy);
	laying = 0;
}

static void
schedulelayout(void)
{
	unsigned long scheduled;

	if (!mak4_mainthread()) {
		dispatch_group_enter(mak4_calls());
		dispatch_async(dispatch_get_main_queue(), ^{ schedulelayout(); dispatch_group_leave(mak4_calls()); });
		return;
	}
	if (layoutpending) return;
	layoutpending = 1;
	scheduled = generation;
	dispatch_group_enter(mak4_calls());
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
		if (scheduled == generation) layout();
		dispatch_group_leave(mak4_calls());
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static void unhookall(int final) {
	unhookmodules(final);
	mak4_status_banner_uninstall(final);
	mb_addhook_remove(&modulekeyhook, "canBecomeKeyWindow", (IMP)modulecanbecomekey, final);
	mak4_hook_remove(&monitorhook);
	mak4_hook_remove(&popuphook);
	mak4_status_views_unhook();
	mak4_status_registration_unhook();
	mak4_status_model_unhook();
	mak4_hook_remove(&backgroundhook);
	mak4_popup_material_remove();
	modulestate = "off";
}

struct Unhosting { id entry; };
static void unhostwork(void *context) { unhost(((struct Unhosting *)context)->entry); }

static void removepairs(id *pairs) {
	for (unsigned long i = 0; *pairs && i + 1 < mak4_count(*pairs); i += 2) {
		MSG1(void, mak4_at(*pairs, i), "removeObserver:", id, mak4_at(*pairs, i + 1));
		--observing;
	}
	mak4_assign(pairs, 0);
}

static void clocksback(void) {
	for (unsigned long i = 0; i < mak4_count(inertclocks); i++) {
		id clock = mak4_at(inertclocks, i), item, windows;
		if ((item = mak4_get(clock, "item"))) {
			mak4_status_registration_restore(item);
			mak4_status_lifecycle_active(item);
		}
		if ((windows = mak4_get(clock, "windows")))
			scenewindows(windows, 0);
	}
	mak4_assign(&inertclocks, 0);
}

static int
restore(int keepcache)
{
	id copy, entry, emptyarr;
	struct Unhosting u;
	unsigned long i;
	int restored = 1;

	if (!mak4_status_lifecycle_unhook()) return 0;
	mak4_work_area_notifications_restore();
	++generation;
	installed = layoutpending = scenesdirty = 0;
	sceneunresolved = 0;
	stopscenetimer();
	removepairs(&observers);
	copy = entries ? MSG(id, entries, "copy") : 0;
	for (i = 0; i < mak4_count(copy); i++) {
		u.entry = entry = mak4_at(copy, i);
		if (mak4_try(unhostwork, &u)) {
			fprintf(stderr, "Status restoration failed\n");
			MSG1(void, entries, "removeObject:", id, entry);
			restored = 0;
		}
	}
	if (copy) CFRelease(copy);
	dropport(&pixelhost);
	mak4_status_retry_cancel(&pixelretry);
	clocksback();
	inertscenesback();
	mak4_status_banner_clear_slots();
	mak4_status_agent_restore();
	removepairs(&panelobservers);
	if (announcedwidth >= 0) pubmsg("status", format("%d -1", (int)getpid()), 0);
	if (configuration) {
		emptyarr = mb_dict();
		mak4_put(emptyarr, "pid", mak4_integer(getpid()));
		mak4_put(emptyarr, "surfaces", MSG(id, CLS("NSArray"), "array"));
		pubmsg("tray", mak4_remote_encode(emptyarr), 0);
	}
	mak4_assign(&publishedsurfaces, 0);
	announcedwidth = panelright = -1;
	mak4_assign(&entries, 0);
	mak4_assign(&rejected, 0);
	mak4_assign(&configuration, 0);
	skipped = hostcustom = 0;
	unhookall(0);
	if (!keepcache) {
		mak4_status_owner_stop(pixeltransport);
		pixeltransport = NULL;
		mak4_panel_cache_clear();
	}
	if (mb_assoc(NSApp, retirekey()) == (id)retireblock) mb_setassoc(NSApp, retirekey(), 0);
	if (!restored) installed = 1;
	return restored;
}

static void addobs(id *pairs, id center, id name, id object, id queue, void (^callback)(id)) {
	id token = MSG4(id, center, "addObserverForName:object:queue:usingBlock:",
	    id, name, id, object, id, queue, void (^)(id), callback);
	if (!*pairs) *pairs = MSG(id, MSG(id, CLS("NSMutableArray"), "alloc"), "init");
	MSG1(void, *pairs, "addObject:", id, center);
	MSG1(void, *pairs, "addObject:", id, token);
	++observing;
}

static void watchpanel(const char *name, void (^callback)(id)) {
	addobs(&panelobservers, mb_dnc(), mak4_remote_channel(name), 0,
	    MSG(id, CLS("NSOperationQueue"), "mainQueue"), callback);
}

static void
observenewitems(void)
{
	id names[3] = {NSWindowDidChangeOcclusionStateNotification,
	    NSWindowDidMoveNotification, NSWindowDidResizeNotification};
	id center = mb_nc();
	unsigned long installation = generation;
	int i;

	if (!objc_getClass("NSStatusBarWindow"))
		return;
	addobs(&observers, center, NSWindowWillCloseNotification, 0, 0, ^(id note) {
		if (installed && installation == generation)
			expanderopen(MSG1(id, modules, "objectForKey:", id, MSG(id, note, "object")), NO);
	});
	for (i = 0; i < 3; i++)
		addobs(&observers, center, names[i], 0, 0, ^(id note) {
			id window = MSG(id, note, "object"), held;
			Class type = objc_getClass("NSStatusBarWindow");

			if (!installed || installation != generation)
				return;
			if (MSG1(BOOL, window, "isKindOfClass:", Class, modulehook.type) &&
			    !MSG(BOOL, window, "isVisible"))
				expanderopen(MSG1(id, modules, "objectForKey:", id, window), NO);
			if (mak4_status_scene_window(window)) {
				scenesdirty = 1;
				schedulelayout();
				return;
			}
			if (!MSG1(BOOL, window, "isKindOfClass:", Class, type) ||
			    MSG1(BOOL, rejected, "containsObject:", id, window))
				return;
			if (known(window)) {
				schedulelayout();
				return;
			}
			held = (id)CFRetain(window);
			dispatch_group_enter(mak4_calls());
			CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
				if (installed && installation == generation)
					adoptwindow(held);
				CFRelease(held);
				dispatch_group_leave(mak4_calls());
			});
			CFRunLoopWakeUp(CFRunLoopGetMain());
		});
}

static id joined(id list) { return list ? MSG1(id, list, "componentsJoinedByString:", id, STR(",")) : STR(""); }

static char *
statusline(void)
{
	id raster = MSG(id, CLS("NSMutableString"), "string");
	id entry, name, item;
	unsigned long i, rasters = 0, bound = 0, capable = 0, retireditems = 0;
	unsigned long inert = 0, retiredclocks = 0, lifecycleitems = 0;
	Entry *d;
	char *result;

	for (i = 0; i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		d = data(entry);
		item = itemof(entry);
		retireditems += !!(d->retired || d->lifecycle);
		lifecycleitems += !!d->lifecycle;
		if (d->raster) {
			++rasters;
			name = item ? MSG(id, item, "autosaveName") : 0;
			MSG1(void, raster, "appendString:", id, format(" %s:%lu/%lu%s",
			    name && MSG(unsigned long, name, "length") ? mb_utf8(name) :
			    mb_utf8(format("%llu", (unsigned long long)itemidentity(entry))),
			    d->renders, d->publishes, d->panelDrawn ? "=panel" : d->dirty ? "*" : ""));
		}
		bound += !!d->pixelBound;
		capable += !!mb_flagor(d->root, "mak4WindowlessTrayView", 0);
	}
	for (i = 0; i < mak4_count(inertclocks); i++) {
		entry = mak4_at(inertclocks, i);
		if (mak4_get(entry, "item") || mak4_get(entry, "scene")) {
			++inert;
			++retiredclocks;
		}
	}
	if (asprintf(&result, "%s status preview %s, hosted=%lu, custom=%lu, "
	    "raster=%lu, rasterItems=%s, retired=%lu, displayRequests=%lu, "
	    "rasterMarks=%lu, pixelRenders=%lu, pixelPublishes=%lu, "
	    "pixelUnchanged=%lu, pixelFailures=%lu, pixelRecycled=%lu, "
	    "integrated=%d, "
	    "pixelBound=%lu, pixelCapable=%lu, restricted=%d, "
	    "announcedWidth=%f, directTransport=%d, pixelLastResult=%d, "
	    "nativeInputs=%lu, visibleInputs=%lu, inputFrames=%s, "
	    "inertClocks=%lu, retiredClocks=%lu, trayRight=%lld, "
	    "panelSpace=%llu, skipped=%lu, adopted=%lu, layouts=%lu, "
	    "presses=%lu, modulePlacements=%lu, recentPresses=%s, presents=%lu, "
	    "unsupported=%lu, drags=%lu, keptClasses=%lu, moduleHook=%s, "
	    "bannerHook=%s, bannerPlacements=%lu, "
	    "bounded=%lu, sourceContexts=%lu, trayPublishes=%lu, observers=%lu, "
	    "lifecycleItems=%lu, lifecycleError=%s, recentEvents=%s.\n", installed ? "PASS:" : "ERROR:",
	    installed ? "on" : "off", mak4_count(entries), 0UL, rasters,
	    mb_utf8(raster), retireditems, displayrequests, rastermarks,
	    pixelrenders, pixelpublishes, pixelunchanged, pixelfailures,
	    pixelrecycled, installed, bound, capable, installed ? restrictedowner() : 0,
	    (double)announcedwidth, pixeltransport != NULL, (int)pixellastresult,
	    0UL, 0UL, "", inert, retiredclocks,
	    llround(panelright), (unsigned long long)panelspace, skipped,
	    autoadopted, layouts, hostpresses, moduleplacements,
	    mb_utf8(joined(recentpresses)), presents, 0UL, 0UL,
	    keptclasses, modulestate, mak4_status_banner_state(),
	    mak4_status_banner_placements(), bounded, 0UL,
	    traypublishes,
	    observing, lifecycleitems, mak4_status_lifecycle_error(), mb_utf8(joined(recentevents))) < 0)
		return NULL;
	return result;
}

static void applypanellayout(id object) {
	id parts;
	unsigned long n;
	if (!mak4_kind(object, "NSString")) return;
	parts = MSG1(id, object, "componentsSeparatedByString:", id, STR(" "));
	n = mak4_count(parts);
	if (!installed || (n != 5 && n != 7) || MSG(int, mak4_at(parts, 0), "intValue") != getpid()) return;
	panelright = MSG(double, mak4_at(parts, 1), "doubleValue");
	panely = MSG(double, mak4_at(parts, 2), "doubleValue");
	panelheight = MSG(double, mak4_at(parts, 3), "doubleValue");
	panelvisible = MSG(BOOL, mak4_at(parts, 4), "boolValue");
	panelspace = n == 7 ? MSG(long long, mak4_at(parts, 5), "longLongValue") : 0;
	paneloverview = n == 7 ? MSG(BOOL, mak4_at(parts, 6), "boolValue") : 0;
	schedulelayout();
}

static void
buttoninput(id entry, unsigned long type, id event)
{
	Entry *d = data(entry);
	id button = d->button;
	unsigned long long mask;
	uint8_t which;
	int down;

	if (type == ENTERED || type == EXITED) {
		d->hovered = type == ENTERED;
		if (!d->hovered) d->pressedButton = 0;
		setactive(entry, d->hovered || d->open || d->pressedButton);
		return;
	}
	if (type == SCROLLWHEEL) { MSG1(void, button, "scrollWheel:", id, event); return; }
	if (!MSG(BOOL, button, "isEnabled")) return;
	which = type == LEFTDOWN || type == LEFTUP ? 1 : 2;
	down = type == LEFTDOWN || type == RIGHTDOWN;
	mask = MSG1(long, button, "sendActionOn:", unsigned long long, MASK(LEFTUP));
	MSG1(long, button, "sendActionOn:", unsigned long long, mask);
	if (down) d->pressedButton = which;
	else if (d->pressedButton == which) d->pressedButton = 0;
	else return;
	setactive(entry, d->pressedButton || d->hovered || d->open);
	if (mask & MASK(type))
		MSG2(BOOL, button, "sendAction:to:", SEL, MSG(SEL, button, "action"),
		    id, MSG(id, button, "target"));
}

static id
decodehex(const char *hex)
{
	unsigned char out[65];
	size_t i, n;
	unsigned int byte;

	if (!hex || !*hex || !strcmp(hex, "-") || (n = strlen(hex)) % 2 || n / 2 > 64) return STR("");
	for (i = 0; i < n / 2; i++) {
		if (sscanf(hex + i * 2, "%2x", &byte) != 1) return STR("");
		out[i] = (unsigned char)byte;
	}
	out[n / 2] = 0;
	return MSG1(id, CLS("NSString"), "stringWithUTF8String:", const char *, (const char *)out) ?: STR("");
}

static id
makeevent(id entry, const struct mak4_status_input *in)
{
	long window = data(entry)->original ?
	    MSG(long, data(entry)->original, "windowNumber") : 0;
	unsigned long flags = in->hasflags ? in->flags : MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
	long clicks = in->clicks > 0 ? in->clicks : 1;
	CGEventRef scroll;
	id event, chars;

	if (window < 0)
		window = 0;

	switch (in->type) {
	case LEFTDOWN: case LEFTUP: case RIGHTDOWN: case RIGHTUP:
	case OTHERDOWN: case OTHERUP: case LEFTDRAGGED: case RIGHTDRAGGED:
	case OTHERDRAGGED: case MOVED:
		return mouseev(in->type, in->point, flags, in->time, window, in->button, clicks,
		    in->type == LEFTDOWN || in->type == RIGHTDOWN || in->type == OTHERDOWN ? 1.0f : 0.0f);
	case ENTERED: case EXITED:
		return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
		    long, id, long, long, void *))objc_msgSend)(CLS("NSEvent"),
		    sel_registerName("enterExitEventWithType:location:modifierFlags:"
		    "timestamp:windowNumber:context:eventNumber:trackingNumber:userData:"),
		    in->type, in->point, flags, in->time, window, 0, 0, 0, NULL);
	case SCROLLWHEEL:
		if (!(scroll = CGEventCreateScrollWheelEvent(NULL, kCGScrollEventUnitLine, 2, 0, 0))) return 0;
		CGEventSetDoubleValueField(scroll, kCGScrollWheelEventFixedPtDeltaAxis1, in->deltaY);
		CGEventSetDoubleValueField(scroll, kCGScrollWheelEventFixedPtDeltaAxis2, in->deltaX);
		event = MSG1(id, CLS("NSEvent"), "eventWithCGEvent:", CGEventRef, scroll);
		CFRelease(scroll);
		return event;
	case KEYDOWN: case KEYUP: case FLAGSCHANGED:
		chars = decodehex(in->charshex);
		return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
		    long, id, id, id, BOOL, unsigned short))objc_msgSend)(CLS("NSEvent"),
		    sel_registerName("keyEventWithType:location:modifierFlags:timestamp:"
		    "windowNumber:context:characters:charactersIgnoringModifiers:isARepeat:keyCode:"),
		    in->type, in->point, flags, in->time, window, 0, chars, chars, NO,
		    (unsigned short)in->keycode);
	}
	return 0;
}

static unsigned inputdepth;
static void dropinput(unsigned **p) { --**p; }

static void
deliverinput(id entry, struct mak4_status_input in)
{
	static const struct { unsigned long type; const char *sel; } dispatch[] = {
		{LEFTDOWN, "mouseDown:"}, {LEFTUP, "mouseUp:"}, {LEFTDRAGGED, "mouseDragged:"},
		{MOVED, "mouseMoved:"}, {RIGHTDOWN, "rightMouseDown:"}, {RIGHTUP, "rightMouseUp:"},
		{RIGHTDRAGGED, "rightMouseDragged:"}, {OTHERDOWN, "otherMouseDown:"},
		{OTHERUP, "otherMouseUp:"}, {OTHERDRAGGED, "otherMouseDragged:"},
		{ENTERED, "mouseEntered:"}, {EXITED, "mouseExited:"},
		{KEYDOWN, "keyDown:"}, {KEYUP, "keyUp:"}, {FLAGSCHANGED, "flagsChanged:"},
	};
	Entry *d = data(entry);
	id root = d->root, view, event, previous;
	double x = in.point.x - d->drawnOrigin.x, y = in.point.y - d->drawnOrigin.y;
	long window;
	const char *sel = "scrollWheel:";
	CGRect bounds, cellrect;
	CGSize cell;
	size_t i;

	if (!isfinite(x) || !isfinite(y)) return;
	cell = d->cell.width > 0 ? d->cell : d->panelSlot.size;
	cellrect = (CGRect){CGPointZero, cell};
	if (!(in.flags & COMMAND) && cell.width > 0 && cell.height > 0 &&
	    CGRectContainsPoint(cellrect, in.point) &&
	    (in.type == LEFTDOWN || in.type == LEFTUP ||
	    in.type == LEFTDRAGGED || in.type == RIGHTDOWN ||
	    in.type == RIGHTUP || in.type == RIGHTDRAGGED ||
	    in.type == OTHERDOWN || in.type == OTHERUP ||
	    in.type == OTHERDRAGGED || in.type == MOVED)) {
		bounds = mb_bounds(root);
		if (bounds.size.width > 1)
			x = x < CGRectGetMinX(bounds) ? CGRectGetMinX(bounds) :
			    x > CGRectGetMaxX(bounds) - 1 ?
			    CGRectGetMaxX(bounds) - 1 : x;
		if (bounds.size.height > 1)
			y = y < CGRectGetMinY(bounds) + 1 ?
			    CGRectGetMinY(bounds) + 1 :
			    y > CGRectGetMaxY(bounds) ?
			    CGRectGetMaxY(bounds) : y;
	}
	view = mak4_status_model_hit(root, x, y);
	if (!mak4_status_model_input(root, &x, &y)) return;
	in.point = CGPointMake(x, y);
	window = d->original ? MSG(long, d->original, "windowNumber") : 0;
	if (window < 0)
		window = 0;
	if (mak4_status_navigate(root, in.type, in.keycode, in.flags, window,
	    ^(id ev) { setcurrentevent(ev); }) || !(event = makeevent(entry, &in)))
		return;
	if (in.type == LEFTDOWN || in.type == RIGHTDOWN || in.type == OTHERDOWN) {
		++hostpresses;
		objc_storeWeak(&pressedentry, entry);
		trace(format("raster-down/w%ld/t%.3f/%s", window, in.time,
		    view ? object_getClassName(view) : "nil"));
	}
	previous = MSG(id, NSApp, "currentEvent");
	if (previous) CFRetain(previous);
	setcurrentevent(event);
	if ((in.type == LEFTDOWN || in.type == RIGHTDOWN) && present(entry, 0))
		;
	else if (d->button && (in.type == LEFTDOWN || in.type == LEFTUP ||
	    in.type == RIGHTDOWN || in.type == RIGHTUP || in.type == ENTERED || in.type == EXITED))
		buttoninput(entry, in.type, event);
	else if (inputdepth > 0 && !d->button && (in.type == LEFTUP || in.type == LEFTDRAGGED ||
	    in.type == RIGHTUP || in.type == RIGHTDRAGGED || in.type == OTHERUP || in.type == OTHERDRAGGED))
		MSG2(void, NSApp, "postEvent:atStart:", id, event, BOOL, NO);
	else {
		if (in.type == ENTERED || in.type == EXITED) {
			d->hovered = in.type == ENTERED;
			setactive(entry, d->hovered || d->open);
		}
		for (i = 0; i < LEN(dispatch); i++)
			if (dispatch[i].type == in.type) { sel = dispatch[i].sel; break; }
		if (in.type == LEFTDOWN || in.type == RIGHTDOWN || in.type == OTHERDOWN) {
			unsigned *depthp __attribute__((cleanup(dropinput))) = &inputdepth;
			++inputdepth;
			MSG1(void, view, sel, id, event);
		} else
			MSG1(void, (in.type == ENTERED || in.type == EXITED) ? root : view, sel, id, event);
	}
	setcurrentevent(previous);
	if (previous) CFRelease(previous);
}

static void cancelinput(id entry) {
	Entry *d = data(entry);
	d->pressedButton = 0; d->hovered = NO;
	if (mb_weak(&pressedentry) == entry) objc_storeWeak(&pressedentry, 0);
	setactive(entry, d->open);
}

static void setpopup(Entry *d, id placement) {
	id popup = mak4_get(placement, "popup");
	d->popupEdge = mak4_kind(popup, "NSNumber") ? mak4_double(popup) : NAN;
	d->popupSpacing = mak4_double(mak4_get(placement, "popupSpacing"));
}

static id findslot(id frames, uint64_t wid, int u64) {
	for (unsigned long i = 0; i < mak4_count(frames); i++) {
		id frame = mak4_at(frames, i), w = mak4_get(frame, "window");
		uint64_t val = u64 ? MSG(unsigned long long, w, "unsignedLongLongValue") :
		    (uint64_t)MSG(long, w, "integerValue");
		if (val == wid) return frame;
	}
	return 0;
}

static void
placeraster(id entry, id frames)
{
	Entry *d = data(entry);
	id frame, cellvalue;
	CGFloat scale;
	CGSize cell;

	d->slotVisible = NO;
	if ((frame = findslot(frames, itemidentity(entry), 1))) {
		scale = mak4_double(mak4_get(frame, "scale"));
		if (isfinite(scale) && scale > 0 && scale != d->slotScale) {
			d->slotScale = scale;
			d->dirty = YES;
		}
		cellvalue = mak4_get(frame, "cell");
		cell = mak4_kind(cellvalue, "NSString") ? NSSizeFromString(cellvalue) : CGSizeZero;
		if (isfinite(cell.width) && isfinite(cell.height) && cell.width > 0 && cell.height > 0 &&
		    !CGSizeEqualToSize(cell, d->cell)) {
			d->cell = cell;
			d->dirty = YES;
		}
		d->pixelBound = d->raster;
		d->slotVisible = MSG(BOOL, mak4_get(frame, "visible"), "boolValue");
		setslot(entry, NSRectFromString(mak4_get(frame, "frame")));
		setpopup(d, frame);
		if (!d->scene)
			setpaneldrawn(entry, MSG(BOOL, mak4_get(frame, "drawn"), "boolValue"));
	}
	if (!d->slotVisible)
		cancelinput(entry);
	if (!d->scene)
		mak4_status_model_show(d->root, d->slotVisible);
	if (d->dirty)
		schedulelayout();
}

static void
applysourcelayout(id frames)
{
	id copy;
	unsigned long i;

	if (!installed)
		return;
	copy = MSG(id, entries, "copy");
	for (i = 0; i < mak4_count(copy); i++)
		placeraster(mak4_at(copy, i), frames);
	CFRelease(copy);
	mak4_status_banner_publish_slots();
}

static void resetpixels(int unbind) {
	for (unsigned long i = 0; i < mak4_count(entries); i++) {
		Entry *d = data(mak4_at(entries, i));
		if (!d->raster) continue;
		dropsurface(&d->pixels);
		dropsurface(&d->released);
		d->dirty = YES;
		if (unbind) d->pixelBound = NO;
	}
}

static void republish(void) { announcedwidth = -1; mak4_assign(&publishedsurfaces, 0); schedulelayout(); }
static void transportcall(const char *verb, const char *argument) { mak4_menubar_status_call(verb, argument); }

static int pressscene(id entry, int secondary) {
	++hostpresses;
	objc_storeWeak(&pressedentry, entry);
	if (!mak4_status_scene_press(data(entry)->root, secondary)) {
		if (mb_weak(&pressedentry) == entry) objc_storeWeak(&pressedentry, 0);
		return 0;
	}
	return 1;
}

static const char *
remoteax(const char *argument)
{
	id parts = mak4_status_accessibility_request(argument), copy, entry, view, item, held;
	const char *reply = "ERROR: no accessible status item.\n";
	unsigned long i;
	long winnum;

	if (!parts) return "ERROR: malformed accessibility action.\n";
	if (!installed) return reply;
	copy = MSG(id, entries, "copy");
	for (i = 0; i < mak4_count(copy); i++) {
		entry = mak4_at(copy, i);
		item = itemof(entry);
		if ((!data(entry)->raster && !data(entry)->scene) || !slotshown(entry) ||
		    !MSG1(BOOL, format("%llu", (unsigned long long)itemidentity(entry)),
		    "isEqual:", id, mak4_at(parts, 0)))
			continue;
		if (data(entry)->scene) {
			if (mak4_count(parts) == 1 && pressscene(entry, 0))
				reply = "PASS: accessibility press delivered.\n";
			break;
		}
		if (!item || !MSG(BOOL, item, "isVisible")) continue;
		view = controlview(data(entry));
		reply = "ERROR: accessibility action unavailable.\n";
		objc_storeWeak(&pressedentry, entry);
		held = entry;
		winnum = data(entry)->original ?
		    MSG(long, data(entry)->original, "windowNumber") : 0;
		if (winnum < 0)
			winnum = 0;
		if (mak4_status_accessibility_request_context(view, MSG(id, item, "menu") != 0,
		    parts, winnum, ^(id ev) { setcurrentevent(ev); }, ^BOOL { return present(held, 0); }))
			reply = "PASS: accessibility press delivered.\n";
		break;
	}
	CFRelease(copy);
	return reply;
}

static const char *
releasedpixels(const char *argument)
{
	unsigned long long identity, surface;
	Entry *d;

	if (sscanf(argument, "%llu %llu", &identity, &surface) != 2)
		return "ERROR: malformed remote-pixels-released.\n";
	for (unsigned long i = 0; installed && i < mak4_count(entries); i++) {
		id entry = mak4_at(entries, i);
		d = data(entry);
		if (!d->raster || itemidentity(entry) != identity || !d->released ||
		    IOSurfaceGetID(d->released) != surface)
			continue;
		mak4_status_canvas_recycle(&d->canvas, d->released);
		dropsurface(&d->released);
		++pixelrecycled;
		return "PASS: released frame recycled.\n";
	}
	return "PASS: released frame not held.\n";
}

static const char *
sceneinput(id entry, const struct mak4_status_input *in)
{
	Entry *d = data(entry);
	CGRect cell = {CGPointZero, d->cell};
	int button, previous = d->pressedButton;

	if (!d->slotVisible) return "ERROR: status item is not visible.\n";
	switch (in->type) {
	case LEFTDOWN: case RIGHTDOWN:
		d->pressedButton = in->type == LEFTDOWN ? 1 : 2;
		break;
	case LEFTUP: case RIGHTUP:
		button = in->type == LEFTUP ? 1 : 2;
		d->pressedButton = 0;
		if (button == previous && CGRectContainsPoint(cell, in->point) && !pressscene(entry, button == 2))
			return "ERROR: scene action unavailable.\n";
		break;
	}
	return "PASS: scene input delivered.\n";
}

static const char *
remoteinput(const char *argument)
{
	id entry, item;
	struct mak4_status_input in;

	if (!mak4_status_input_parse(argument, &in)) return "ERROR: malformed remote-input.\n";
	for (unsigned long i = 0; installed && i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		if ((!data(entry)->raster && !data(entry)->scene) || itemidentity(entry) != in.identity)
			continue;
		if (data(entry)->scene) return sceneinput(entry, &in);
		item = itemof(entry);
		if (!item || !MSG(BOOL, item, "isVisible") || !slotshown(entry))
			return "ERROR: status item is not visible.\n";
		deliverinput(entry, in);
		return "PASS: input delivered.\n";
	}
	return "ERROR: no such raster item.\n";
}

static const char *
retrypixels(const char *command, const char *argument)
{
	int all = !strcmp(command, "remote-pixels-retry-all");
	unsigned long long identity = strtoull(argument, NULL, 10);

	for (unsigned long i = 0; installed && i < mak4_count(entries); i++) {
		id entry = mak4_at(entries, i);
		Entry *d = data(entry);
		if (!d->raster || (!all && itemidentity(entry) != identity)) continue;
		dropsurface(&d->pixels);
		d->dirty = YES;
		republish();
		if (!all) break;
	}
	return "PASS: rejected status frame scheduled for publication.\n";
}

static void sharedproxies(void) {
	const void *key = sel_registerName("mak4MenubarStatusProxies");
	id shared;
	if (proxies) return;
	if (!(shared = mb_assoc(NSApp, key))) {
		shared = MSG(id, CLS("NSMutableSet"), "set");
		mb_setassoc(NSApp, key, shared);
	}
	mak4_assign(&proxies, shared);
}

static void
watchhost(void)
{
	if (!pixeltransport) {
		watchpanel("org.mak4.panel.status-layout", ^(id note) {
			if (!pixeltransport) applypanellayout(MSG(id, note, "object"));
		});
		watchpanel("org.mak4.panel.source-layout", ^(id note) {
			id object = MSG(id, note, "object"), layout;
			if (pixeltransport || !mak4_kind(object, "NSString")) return;
			layout = mak4_remote_decode(object);
			if (mak4_kind(layout, "NSDictionary") &&
			    MSG1(BOOL, mak4_get(layout, "port"), "isEqual:", id, mak4_remote_own_port()) &&
			    mak4_kind(mak4_get(layout, "frames"), "NSArray"))
				applysourcelayout(mak4_get(layout, "frames"));
		});
	}
	watchpanel("org.mak4.panel.status-request", ^(id note) {
		(void)note;
		if (!installed) return;
		dropport(&pixelhost);
		mak4_status_retry_cancel(&pixelretry);
		resetpixels(1);
		republish();
	});
}

static const char *
set(const char *path)
{
	struct mak4_panel_config panel;
	const char *error;
	void (^live)(void);
	id file, parsed, first, background, value, ns_center, ws_center;

	file = MSG1(id, STR(path ? path : ""), "stringByAppendingPathComponent:", id, STR("bar.json"));
	parsed = mak4_surface_read(file, 0);
	if ((error = mak4_surface_validate_owner(parsed, 0))) return error;
	live = (void (^)(void))mb_assoc(NSApp, retirekey());
	if (live && live != retireblock) live();
	if (live && live != retireblock && mb_assoc(NSApp, retirekey()) == (id)live)
		return "ERROR: previous status runtime could not restore its items.\n";
	if (!restore(1)) return "ERROR: native status restoration failed.\n";
	panel = mak4_surface_config(parsed);
	if (!mak4_work_area_notifications(panel.location == MAK4_PANEL_LOCATION_TOP ? panel.thickness : 0))
		return "ERROR: native notification work area unavailable.\n";
	mak4_assign(&configuration, parsed);
	mak4_assign(&entries, mb_arr());
	sharedproxies();
	if ((first = MSG(id, mb_screens(), "firstObject")))
		height = mak4_surface_for(parsed, MSG(CGRect, first, "frame"),
		    mak4_native_fullscreen(mak4_screen_display(first)), 1).thickness;
	hostcustom = MSG(BOOL, mak4_get(parsed, "customViews"), "boolValue");
	value = mak4_get(parsed, "windowlessButtons");
	hostbuttons = value ? MSG(BOOL, value, "boolValue") : 1;
	panelright = announcedwidth = -1;
	panelvisible = paneloverview = 0;
	panelspace = 0;
	watchhost();
	mb_hook_admit(&monitorhook, "NSEvent", "addGlobalMonitorForEventsMatchingMask:handler:",
	    monitorencoding, 1, 0, (IMP)addglobalmonitor);
	mb_hook_admit(&popuphook, "NSStatusItem", "popUpStatusItemMenu:",
	    "v24@0:8@16", 0, 0, (IMP)popupstatusitemmenu);
	mak4_status_views_hook(&rastercalls);
	mak4_status_registration_hook();
	mb_hook_admit(&backgroundhook, "NSStatusItem", "drawStatusBarBackgroundInRect:withHighlight:",
	    "v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48", 0, 0, (IMP)itembackground);
	background = mak4_get(parsed, "background");
	if (mak4_kind(background, "NSArray") && mak4_count(background) == 3)
		mak4_popup_material_install(mak4_double(mak4_at(background, 0)),
		    mak4_double(mak4_at(background, 1)), mak4_double(mak4_at(background, 2)), 0.7);
	if (hostcustom && hookmodules()) {
		mb_addhook_install(&modulekeyhook, objc_getClass(moduleclassname),
		    "canBecomeKeyWindow", "B16@0:8", (IMP)modulecanbecomekey);
		modulestate = "on";
		mak4_assign(&modules, MSG(id, CLS("NSMapTable"), "weakToWeakObjectsMapTable"));
		mak4_assign(&moduleanchors, mb_weakmap());
	} else if (hostcustom)
		modulestate = "unavailable";
	mak4_status_banner_install(bannerlocal, bannerwalkslots);
	installed = 1;
	if (hostbuttons && !restrictedowner()) mak4_status_lifecycle_hook(schedulelayout, hostcustom);
	mb_setassoc(NSApp, retirekey(), (id)retireblock);
	ns_center = mb_nc();
	ws_center = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"), "notificationCenter");
	addobs(&observers, ns_center, NSApplicationDidChangeScreenParametersNotification, 0, 0,
	    ^(id n) { (void)n; if (installed) { scenesdirty = 1; schedulelayout(); } });
	addobs(&observers, ws_center, NSWorkspaceActiveSpaceDidChangeNotification, 0, 0,
	    ^(id n) { (void)n; if (installed) { scenesdirty = 1; schedulelayout(); } });
	mak4_assign(&rejected, mb_weakset());
	observenewitems();
	mak4_status_banner_retire_guard(1);
	mak4_status_agent_retire();
	mak4_status_banner_retire_guard(0);
	adopt();
	layout();
	return NULL;
}

struct Call { const char *command, *argument, *reply; char *owned; };

static void
answer(void *context)
{
	struct Call *c = context;
	const char *command = c->command, *argument = c->argument, *error;
	id frames;
	void *pool = objc_autoreleasePoolPush();

	if (pending == 2) {
		if (!mak4_unload_rearm(&pending)) {
			c->reply = "ERROR: status runtime unloading.\n";
			objc_autoreleasePoolPop(pool);
			return;
		}
		if (!control || !CFMessagePortIsValid(control)) {
			if (control) CFRelease(control);
			control = mak4_menu_control_listen((const void *)&mak4_menubar_status_call,
			    mak4_menubar_status_call);
		}
	}
	if (!strncmp(command, "remote-", 7) && strcmp(command, "remote-capability") &&
	    pixeltransport && !mak4_status_owner_receiving(pixeltransport))
		c->reply = "ERROR: direct status session requires its control capability.\n";
	else if (!strcmp(command, "remote-transport-retry")) {
		if (installed) schedulelayout();
		c->reply = "PASS: owner publication retry scheduled.\n";
	} else if (!strcmp(command, "remote-pixels-retry") || !strcmp(command, "remote-pixels-retry-all"))
		c->reply = retrypixels(command, argument);
	else if (!strcmp(command, "remote-capability")) {
		if (!mak4_status_owner_replace(&pixeltransport, argument,
		    mb_utf8(mak4_remote_own_port()), ^(const char *verb, const char *value) {
			transportcall(verb, value);
		}))
			c->reply = "ERROR: status capability handshake failed.\n";
		else {
			mak4_status_retry_cancel(&pixelretry);
			resetpixels(1);
			if (installed) republish();
			c->reply = "PASS: status pixel and control capabilities bound.\n";
		}
	} else if (!strcmp(command, "remote-status-layout")) {
		applypanellayout(STR(argument));
		c->reply = "PASS: panel layout applied.\n";
	} else if (!strcmp(command, "remote-ax"))
		c->reply = remoteax(argument);
	else if (!strcmp(command, "remote-input"))
		c->reply = remoteinput(argument);
	else if (!strcmp(command, "remote-pixels-released"))
		c->reply = releasedpixels(argument);
	else if (!strcmp(command, "remote-layout")) {
		frames = mak4_remote_decode(STR(argument));
		if (!mak4_kind(frames, "NSArray")) c->reply = "ERROR: malformed source layout.\n";
		else { applysourcelayout(frames); c->reply = "PASS: source layout applied.\n"; }
	} else if (!strcmp(command, "inspect"))
		c->reply = c->owned = inventory();
	else if (!strcmp(command, "restore")) {
		c->reply = restore(0) ?
		    "PASS: status preview removed; native status items restored.\n" :
		    "ERROR: native status restoration failed; windowless items retained.\n";
		retire();
	} else if (!strcmp(command, "refresh")) {
		if (!installed) c->reply = "ERROR: status preview off.\n";
		else { adopt(); layout(); c->reply = c->owned = statusline(); }
	} else if (!strcmp(command, "set") && (error = set(argument)))
		c->reply = error;
	else if (!strcmp(command, "verify") || !strcmp(command, "set"))
		c->reply = c->owned = statusline();
	else
		c->reply = "ERROR: unknown status preview command.\n";
	objc_autoreleasePoolPop(pool);
}

const char *
mak4_menubar_status_call(const char *command, const char *argument)
{
	struct Call c = {command, argument ? argument : "", NULL, NULL};
	const char *reply;

	if (mak4_mainthread()) answer(&c);
	else dispatch_sync_f(dispatch_get_main_queue(), &c, answer);
	reply = mak4_command_reply("status", c.reply ? c.reply : "ERROR: status runtime returned no reply.\n");
	free(c.owned);
	return reply;
}

static int disposeproxies(void) {
	char prefix[128];
	void *pool;
	id all, type;
	Class *list;
	unsigned long total, i;
	size_t n, count = 0, j;
	if (keptclasses) return 0;
	if (!proxies) return 1;
	pool = objc_autoreleasePoolPush();
	n = (size_t)snprintf(prefix, sizeof(prefix), "%s_", TEXT(MAK4_STATUS_CLASS));
	all = MSG(id, proxies, "allObjects");
	total = mak4_count(all);
	list = total ? malloc(total * sizeof(*list)) : NULL;
	if (total && !list) {
		objc_autoreleasePoolPop(pool);
		return 0;
	}
	for (i = 0; i < total; i++) {
		type = mak4_at(all, i);
		if (!strncmp(class_getName((Class)type), prefix, n)) {
			list[count++] = (Class)type;
			MSG1(void, proxies, "removeObject:", id, type);
		}
	}
	mak4_assign(&proxies, 0);
	/* Release all (__NSArrayI_Transfer) before freeing any Class pair. */
	objc_autoreleasePoolPop(pool);
	for (j = 0; j < count; j++)
		objc_disposeClassPair(list[j]);
	free(list);
	return 1;
}

static int ready(void) {
	if (installed || tracking.depth || wrappers) return 0;
	unhookall(1);
	if (modulehook.hooked || modulekeyhook.hooked || popuphook.method ||
	    monitorhook.method || backgroundhook.method || !mak4_native_events_remove())
		return 0;
	if (!mak4_status_entry_clear() || !mak4_status_views_clear() ||
	    !mak4_status_agent_ready() || !mak4_status_banner_ready() ||
	    !mak4_status_model_ready() || !disposeproxies())
		return 0;
	mak4_status_lifecycle_clear();
	mak4_assign(&observers, 0);
	mak4_assign(&recentpresses, 0);
	mak4_assign(&recentevents, 0);
	return 1;
}

static void retire(void) {
	if (installed && !restore(0)) return;
	mak4_unload_later((const void *)&mak4_menubar_status_call, control, mak4_calls(), ready, &pending);
}

__attribute__((constructor)) static void listen(void) {
	control = mak4_menu_control_listen((const void *)&listen, mak4_menubar_status_call);
}
