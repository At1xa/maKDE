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
#include "status-slot.h"
#include "hosted-panel.h"
#include "status-registration.h"
#include "status-lifecycle.h"
#include "status-model.h"
#include "status-contract.h"
#include "status-scene.h"
#include "status-order.h"
#include "status-accessibility.h"
#include "status-navigation.h"
#include "status-ax-target.h"
#include "status-transport.h"
#include "../panel/icon-highlight.h"
#include "../panel/tray-grid.h"

#ifndef MAK4_STATUS_CLASS
#define MAK4_STATUS_CLASS MAK4StatusView
#endif
#define TEXT_INNER(a) #a
#define TEXT(a) TEXT_INNER(a)

/* NSEvent types, masks and modifier flags. */
enum {
	LEFTDOWN = 1, LEFTUP = 2, RIGHTDOWN = 3, RIGHTUP = 4, MOVED = 5,
	LEFTDRAGGED = 6, RIGHTDRAGGED = 7, ENTERED = 8, EXITED = 9,
	KEYDOWN = 10, KEYUP = 11, FLAGSCHANGED = 12, SCROLLWHEEL = 22,
	OTHERUP = 26, OTHERDRAGGED = 27,
	APPDEFINED = 15, OTHERDOWN = 25
};
#define MASK(type) (1ULL << (type))
#define SHIFT (1UL << 17)
#define CONTROL (1UL << 18)
#define OPTION (1UL << 19)
#define COMMAND (1UL << 20)
#define NUMERICPAD (1UL << 21)
#define HELP (1UL << 22)
#define FUNCTION (1UL << 23)
#define DRAGEXCLUDED (SHIFT | CONTROL | OPTION | NUMERICPAD | HELP | FUNCTION)
#define LEN(a) (sizeof(a) / sizeof(*(a)))

extern id NSApp;
id NSStringFromRect(CGRect rect);

typedef struct Mak4StatusEntry Entry;

static Entry *
data(id entry)
{
	return mak4_status_entry_data(entry);
}


static int
empty(CGRect r)
{
	return r.size.width <= 0 || r.size.height <= 0;
}

static CGPoint
mouselocation(void)
{
	return MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
}

static id
screens(void)
{
	return MSG(id, CLS("NSScreen"), "screens");
}

static id
format(const char *fmt, ...)
	__attribute__((format(printf, 1, 2)));

/* A printf-formatted string, autoreleased. */
static id
format(const char *fmt, ...)
{
	char text[512];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	return STR(text);
}

/* State, owned by the image (released on retirement). */
static id entries;		/* NSMutableArray of entries */
static id observers;		/* NSMutableArray of local tokens */
static id proxies;		/* NSMutableSet: button subclasses, shared */
static id configuration;
static CGFloat height;		/* the panel frame's thickness */
static int installed, layoutpending, laying;
static dispatch_source_t scenetimer;
static int scenesdirty;
static unsigned long generation;
static unsigned long layouts, presents, unsupported, drags, skipped;
static unsigned long observing, keptclasses, customs;
static int hostcustom;		/* bar.json customViews */
static int hostbuttons = 1;	/* bar.json windowlessButtons */
static id publishedsurfaces;
static mach_port_t pixelhost = MACH_PORT_NULL;
static struct mak4_status_owner *pixeltransport;
static struct mak4_status_retry pixelretry;
static unsigned long pixelrenders, pixelpublishes, pixelunchanged;
static unsigned long pixelfailures;
/* Frames the receiver released and the canvas wrote again. */
static unsigned long pixelrecycled;
static kern_return_t pixellastresult = KERN_SUCCESS;
static CGFloat panelright = -1, panely, panelheight, announcedwidth = -1;
static int panelvisible, paneloverview;
static uint64_t panelspace;
static id panelobservers;	/* NSMutableArray of {center, token} pairs */
static id inertclocks;		/* NSMutableArray of dictionaries */
static id inertscenes;		/* NSMutableDictionary: scene -> replicas */
static id dragmonitor;		/* app-local; while a custom view is hosted */
/* The custom item whose Cmd-press in its host started a native drag. Its
 * view never saw that press, so the rest of the gesture goes where it goes
 * natively, to the native window. */
static id draggingentry;	/* weak */
/* The custom item whose host took the last ordinary left press, until a
 * module popup is placed for it or another press happens. */
static id pressedentry;		/* weak */
static id modules;	/* NSMapTable: weak popup window -> weak entry */
/* The native requested top and source root's screen y before bounding, so
 * restore can undo the vertical placement. */
static id moduleanchors;	/* NSMapTable: weak window -> NSValue */
static unsigned long bounded, sourcecontexts, traypublishes;
static unsigned long moduleplacements;
static const char *modulestate = "off";
/* 1 while an unload is scheduled, 2 once committed (unload.h). */
static int pending;
static CFMessagePortRef control;

/* Press diagnostics for the status command. */
static unsigned long hostpresses;
static id recentpresses;	/* NSMutableArray of strings */
/* Bounded main-thread trace; an observation, not proof of success. */
static id recentevents;

static id
weakget(id *location)
{
	id object = objc_loadWeakRetained(location);

	return object ? MSG(id, object, "autorelease") : 0;
}

static void
bounded24(id *list, id text, unsigned long limit)
{
	if (!*list)
		*list = MSG(id, MSG(id, CLS("NSMutableArray"), "alloc"), "init");
	MSG1(void, *list, "addObject:", id, text);
	if (mak4_count(*list) > limit)
		MSG1(void, *list, "removeObjectAtIndex:", unsigned long, 0);
}

static void
trace(id event)
{
	bounded24(&recentevents, event, 24);
}

/* A popup runs a nested loop that services the main queue, so restore and
 * set can arrive while it tracks. Hosts released meanwhile stay alive until
 * the popup and its event dispatch return. */
struct Popup {
	id entry, menu;		/* owned */
};
#define POPUPS 16
static struct {
	struct Popup popups[POPUPS];	/* innermost last */
	int count;
	id closing;		/* NSMutableArray of windows */
	int depth, woken;
} tracking;
/* Wakes the popup loop so it sees a cancel; tagged to be found later. */
static const short wakesubtype = 0x4d34;

static id
wakeevent(void)
{
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	    long, id, short, long, long))objc_msgSend)(CLS("NSEvent"),
	    sel_registerName("otherEventWithType:location:modifierFlags:"
	    "timestamp:windowNumber:context:subtype:data1:data2:"), APPDEFINED,
	    CGPointZero, 0, 0, 0, 0, wakesubtype, (long)&tracking, 0);
}

static int
iswake(id event)
{
	return MSG(short, event, "subtype") == wakesubtype &&
	    MSG(long, event, "data1") == (long)&tracking;
}

/* A wake event the loop did not consume makes the next tracking session
 * of the menu ignore its own cancel: drop ours and put any other
 * application-defined events back in order. */
static void
dropwake(void)
{
	id others = MSG(id, CLS("NSMutableArray"), "array"), event;
	unsigned long i;

	while ((event = MSG4(id, NSApp,
	    "nextEventMatchingMask:untilDate:inMode:dequeue:", unsigned long long,
	    MASK(APPDEFINED), id, 0, id, (id)kCFRunLoopDefaultMode, BOOL, YES)))
		if (!iswake(event))
			MSG1(void, others, "addObject:", id, event);
	for (i = mak4_count(others); i > 0; i--)
		MSG2(void, NSApp, "postEvent:atStart:", id, mak4_at(others, i - 1), BOOL,
		    YES);
}

/* Calls a private object getter only when its runtime encoding matches. */
static id
getter(id object, const char *name)
{
	SEL selector;
	Method method;

	if (!object)
		return 0;
	selector = sel_registerName(name);
	method = class_getInstanceMethod(object_getClass(object), selector);
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8"))
		return 0;
	return ((id (*)(id, SEL))objc_msgSend)(object, selector);
}

/* The same for a private BOOL getter: -1 when unverified. */
static int
flag(id object, const char *name)
{
	SEL selector;
	Method method;

	if (!object)
		return -1;
	selector = sel_registerName(name);
	method = class_getInstanceMethod(object_getClass(object), selector);
	if (!method || strcmp(method_getTypeEncoding(method), "B16@0:8"))
		return -1;
	return ((BOOL (*)(id, SEL))objc_msgSend)(object, selector);
}

static int
flagor(id object, const char *name, int fallback)
{
	int value = flag(object, name);

	return value < 0 ? fallback : value;
}

static id
itemof(id entry)
{
	return mak4_status_entry_item(data(entry));
}

static Ivar
activeivar(void)
{
	static Ivar active;

	if (!active)
		active = class_getInstanceVariable(objc_getClass("NSStatusItem"),
		    "_activeItem");
	return active;
}

/* NSStatusItemReplicant::parentItem (0x18456f014) identifies the source. */
static int
replicaitem(id item)
{
	Class type = objc_getClass("NSStatusItemReplicant");
	Ivar active = activeivar();

	return mak4_kind(item, "NSStatusItem") &&
	    ((active && object_getIvar(item, active)) ||
	    (type && MSG1(BOOL, item, "isKindOfClass:", Class, type)));
}

static id
logicalitem(id item)
{
	Ivar active = activeivar();
	id parent;
	unsigned depth;

	for (depth = 0; item && replicaitem(item) && depth < 8; ++depth) {
		parent = active ? object_getIvar(item, active) : nil;
		if (!parent)
			parent = getter(item, "parentItem");
		if (!mak4_kind(parent, "NSStatusItem") || parent == item)
			return 0;
		item = parent;
	}
	return replicaitem(item) ? 0 : item;
}

static void schedulelayout(void);
static void unhost(id entry);
static void setactive(id entry, int active);
static const char *text(id string);

static uint64_t
itemidentity(id entry)
{
	Entry *d = data(entry);

	return d->identity ? d->identity : (uint64_t)(d->original ?
	    MSG(long, d->original, "windowNumber") : 0);
}

static const void *
closedkey(void)
{
	return sel_registerName("mak4MenubarStatusClosedItems");
}

static void
tracepress(id panel, id event, double lastpointer)
{
	unsigned long type = MSG(unsigned long, event, "type");
	CGPoint at = MSG(CGPoint, event, "locationInWindow");
	id content = MSG(id, panel, "contentView"), hit;

	trace(format("%s/w%ld/t%.3f/x%.1f/y%.1f/c%ld/pointerMs%.1f",
	    type == LEFTDOWN ? "down" : "up", MSG(long, panel, "windowNumber"),
	    MSG(double, event, "timestamp"), at.x, at.y,
	    MSG(long, event, "clickCount"), lastpointer ?
	    1000 * (MSG(double, event, "timestamp") - lastpointer) : -1));
	if (type != LEFTDOWN)
		return;
	++hostpresses;
	hit = MSG1(id, content, "hitTest:", CGPoint, MSG2(CGPoint,
	    MSG(id, content, "superview"), "convertPoint:fromView:", CGPoint, at,
	    id, 0));
	bounded24(&recentpresses, format("%s/key%d/active%d/clicks%ld",
	    hit ? object_getClassName(hit) : "none",
	    MSG(BOOL, panel, "isKeyWindow"), MSG(BOOL, NSApp, "isActive"),
	    MSG(long, event, "clickCount")), 6);
}

/* Popovers anchored to a hosted item are child windows of its host. On
 * restore, move the open ones with the root so they stay attached and open,
 * as when a native status window moves. */
static void
carry(id from, id to, CGPoint before, CGPoint after)
{
	id children = MSG(id, MSG(id, from, "childWindows"), "copy"), child;
	CGRect frame;
	unsigned long i;

	for (i = 0; i < mak4_count(children); i++) {
		child = mak4_at(children, i);
		if (!MSG(BOOL, child, "isVisible"))
			continue;
		MSG1(void, from, "removeChildWindow:", id, child);
		frame = MSG(CGRect, child, "frame");
		MSG1(void, child, "setFrameOrigin:", CGPoint, CGPointMake(
		    CGRectGetMinX(frame) + after.x - before.x,
		    CGRectGetMinY(frame) + after.y - before.y));
		MSG2(void, to, "addChildWindow:ordered:", id, child, long, 1);
	}
	CFRelease(children);
}

static id
hosted(id button)
{
	unsigned long i;
	id entry;

	if (!button)
		return 0;
	for (i = 0; i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		if (data(entry)->button == button && (data(entry)->raster ||
		    MSG(id, button, "window") == data(entry)->host))
			return entry;
	}
	return 0;
}

/* The native class under our proxy, also after restore or when KVO
 * subclassed the proxy. */
static Class
base(id object)
{
	Class type;

	for (type = object_getClass(object); type;
	    type = class_getSuperclass(type))
		if (proxies && MSG1(BOOL, proxies, "containsObject:", id,
		    (id)type))
			return class_getSuperclass(type);
	return object_getClass(object);
}

static void
forward(id self, SEL selector, id argument)
{
	((void (*)(id, SEL, id))class_getMethodImplementation(base(self),
	    selector))(self, selector, argument);
}

/* A raster root's popover anchor: the columns its pixels are drawn in, the
 * cell's full height. */
static CGRect
drawnslot(id entry)
{
	Entry *d = data(entry);
	CGRect slot = d->panelSlot;

	if (empty(slot))
		return slot;
	slot.origin.x += d->drawnOrigin.x;
	slot.size.width = MSG(CGRect, d->root, "bounds").size.width;
	return slot;
}

/* Converted items for status-views.c, which answers AppKit for their
 * windowless views. */
static id
rasterowner(id view)
{
	unsigned long i;
	id entry;

	if (!installed)
		return 0;
	for (; view; view = MSG(id, view, "superview"))
		if (objc_getAssociatedObject(view,
		    sel_registerName("mak4WindowlessTray")))
			for (i = 0; i < mak4_count(entries); i++) {
				entry = mak4_at(entries, i);
				if (data(entry)->raster && data(entry)->root == view)
					return entry;
			}
	return 0;
}

static unsigned long displayrequests, rastermarks;

static id
rasterroot(id view, CGRect *slot)
{
	id entry;

	++displayrequests;
	entry = rasterowner(view);
	if (entry && slot)
		*slot = drawnslot(entry);
	return entry ? data(entry)->root : 0;
}

static void
rastermark(id root)
{
	id entry = rasterowner(root);

	if (!entry)
		return;
	data(entry)->dirty = YES;
	++rastermarks;
	schedulelayout();
}

static const struct StatusViewCalls rastercalls = {rasterroot, rastermark};

/* A view naming a system applet (mak4TrayApplet) is drawn by the panel when
 * the host says so (icons.cpp); a plain button names its applet as an
 * associated object instead. */
static id
viewstring(id root, const char *name)
{
	SEL selector = sel_registerName(name);
	id value;

	value = MSG1(BOOL, root, "respondsToSelector:", SEL, selector) ?
	    ((id (*)(id, SEL))objc_msgSend)(root, selector) :
	    objc_getAssociatedObject(root, selector);
	return mak4_kind(value, "NSString") ? value : 0;
}

static void
setpaneldrawn(id entry, BOOL drawn)
{
	Entry *d = data(entry);
	SEL selector = sel_registerName("mak4PanelDraws:");

	if (d->panelDrawn == drawn)
		return;
	d->panelDrawn = drawn;
	/* The last published frame is kept only to compare the next one. */
	if (drawn && d->pixels) {
		CFRelease(d->pixels);
		d->pixels = NULL;
	}
	if (MSG1(BOOL, d->root, "respondsToSelector:", SEL, selector))
		((void (*)(id, SEL, BOOL))objc_msgSend)(d->root, selector, drawn);
	if (!drawn) {
		d->dirty = YES;
		schedulelayout();
	}
}

static void
setslot(id entry, CGRect frame)
{
	Entry *d = data(entry);

	if (empty(frame))
		return;
	d->panelSlot = frame;
	if (d->lifecycle)
		mak4_status_lifecycle_place(itemof(entry), frame);
	mak4_hosted_panel_frame(d->host, frame);
	if (d->raster && !d->scene)
		mak4_status_views_slot(d->root, drawnslot(entry));
}

/* StatusNotifierItem.qml binds Icon.active to the pointer. A native status
 * button gets that Kirigami highlight as a copy drawn above it, instead of
 * AppKit's selection box. */
static int
owntray(id entry)
{
	return flagor(getter(itemof(entry), "view"), "mak4OwnTrayView", 0);
}

static void
setactive(id entry, int active)
{
	Entry *d = data(entry);
	id button, container, rep;
	CGRect bounds;
	size_t width, height;
	CGColorSpaceRef space;
	CGContextRef context;
	CGImageRef image;

	/* A windowless button carries Icon.active in its next render. */
	if (d->raster) {
		if (d->button && d->highlighted != active) {
			d->highlighted = active;
			d->dirty = YES;
			schedulelayout();
		}
		return;
	}
	/* Owned tray views draw Icon.active themselves (icons.cpp). */
	button = d->button ? d->button : d->root;
	container = d->container;
	if (!button || !container || button == container || owntray(entry))
		return;
	if (!active) {
		MSG1(void, d->active, "setHidden:", BOOL, YES);
		return;
	}
	bounds = MSG(CGRect, button, "bounds");
	rep = MSG1(id, button, "bitmapImageRepForCachingDisplayInRect:", CGRect,
	    bounds);
	if (!rep)
		return;
	MSG2(void, button, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
	    bounds, id, rep);
	width = MSG(long, rep, "pixelsWide");
	height = MSG(long, rep, "pixelsHigh");
	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(NULL, width, height, 8, width * 4, space,
	    kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(space);
	if (!context)
		return;
	CGContextDrawImage(context, CGRectMake(0, 0, width, height),
	    MSG(CGImageRef, rep, "CGImage"));
	mak4_icon_highlight((uint8_t *)CGBitmapContextGetData(context),
	    width * height, 0.7);
	image = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	if (!image)
		return;
	MSG1(void, container, "setWantsLayer:", BOOL, YES);
	if (!d->active) {
		mak4_assign(&d->active, MSG(id, CLS("CALayer"), "layer"));
		MSG1(void, d->active, "setZPosition:", CGFloat, 1);
	}
	if (MSG(id, d->active, "superlayer") != MSG(id, container, "layer"))
		MSG1(void, MSG(id, container, "layer"), "addSublayer:", id,
		    d->active);
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	MSG1(void, d->active, "setFrame:", CGRect, MSG2(CGRect, button,
	    "convertRect:toView:", CGRect, bounds, id, container));
	MSG1(void, d->active, "setContents:", id, (id)image);
	CGImageRelease(image);
	MSG1(void, d->active, "setContentsScale:", CGFloat, width /
	    (bounds.size.width > 1 ? bounds.size.width : 1));
	MSG1(void, d->active, "setHidden:", BOOL, NO);
	MSG(void, CLS("CATransaction"), "commit");
}

static void
hostpointer(id host, id event)
{
	unsigned long i;
	id entry, own, container;
	Entry *d;
	BOOL inside;

	for (i = 0; i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		d = data(entry);
		if (d->host != host)
			continue;
		container = d->container;
		inside = CGRectContainsPoint(MSG2(CGRect, container,
		    "convertRect:toView:", CGRect, MSG(CGRect, container,
		    "bounds"), id, 0), MSG(CGPoint, event, "locationInWindow"));
		if (inside == d->hovered)
			return;
		d->hovered = inside;
		/* Owned tray views draw Icon.active from their tracking
		 * area; the forwarded pointer drives it. */
		if (owntray(entry)) {
			own = getter(itemof(entry), "view");
			MSG1(void, own, inside ? "mouseEntered:" : "mouseExited:",
			    id, event);
		} else if (!d->open)
			setactive(entry, inside);
		return;
	}
}

/* A press anywhere on the panel while an item's menu tracks closes it at
 * once instead of through AppKit's outside-press fade. */
static int
panelpress(CGPoint point)
{
	id list = screens();
	CGRect frame;
	unsigned long i;

	for (i = 0; i < mak4_count(list); i++) {
		frame = MSG(CGRect, mak4_at(list, i), "frame");
		if (CGRectContainsPoint(frame, point))
			return point.y >= CGRectGetMaxY(frame) - panelheight -
			    2 * MAK4_PANEL_FLOATING_GAP - 1;
	}
	return 0;
}

static CGPoint
eventpoint(id event)
{
	id window = MSG(id, event, "window"), first;
	CGEventRef cg;
	CGPoint global;

	if (window)
		return MSG1(CGPoint, window, "convertPointToScreen:", CGPoint,
		    MSG(CGPoint, event, "locationInWindow"));
	if ((cg = MSG(CGEventRef, event, "CGEvent"))) {
		global = CGEventGetLocation(cg);
		first = MSG(id, screens(), "firstObject");
		return CGPointMake(global.x, CGRectGetMaxY(MSG(CGRect, first,
		    "frame")) - global.y);
	}
	return mouselocation();
}

static int
traydown(id owner, id event)
{
	(void)owner;
	if (!tracking.depth || !tracking.count || !panelpress(eventpoint(event)))
		return 0;
	mak4_native_events_cancel(tracking.popups[0].menu);
	return 1;
}

static int
traypassive(id owner, id event)
{
	(void)owner;
	(void)event;
	return 0;
}

static int
slotshown(id entry)
{
	Entry *d = data(entry);

	return d->raster || d->scene ? d->slotVisible :
	    d->host && MSG(BOOL, d->host, "isVisible");
}

static id
slotscreen(id entry)
{
	id list = screens(), screen;
	unsigned long i;

	for (i = 0; i < mak4_count(list); i++)
		if (CGRectIntersectsRect(MSG(CGRect, mak4_at(list, i), "frame"),
		    data(entry)->panelSlot))
			return mak4_at(list, i);
	screen = data(entry)->host ? MSG(id, data(entry)->host, "screen") : 0;
	return screen ? screen : MSG(id, CLS("NSScreen"), "mainScreen");
}

struct Presented {
	id entry;
	int hooked, entered;
};

/* The finish of present(), also while an exception unwinds. */
static void
presented(struct Presented *p)
{
	Entry *d = data(p->entry);
	id closing, popped;
	unsigned long i;

	if (p->hooked)
		mak4_native_events_remove();
	d->open = NO;
	d->hovered = CGRectContainsPoint(d->panelSlot, mouselocation());
	setactive(p->entry, d->hovered);
	if (tracking.count) {
		tracking.count--;
		popped = tracking.popups[tracking.count].entry;
		mak4_assign(&tracking.popups[tracking.count].menu, 0);
		tracking.popups[tracking.count].entry = 0;
		if (popped)
			CFRelease(popped);
	}
	if (tracking.depth == 1) {
		/* Draining wake events services the main queue, so restore and
		 * set can run here; the depth still counts this popup, which
		 * keeps their closes deferred. */
		while (tracking.woken) {
			tracking.woken = 0;
			dropwake();
		}
		closing = tracking.closing;
		tracking.closing = 0;
		for (i = 0; i < mak4_count(closing); i++) {
			MSG1(void, mak4_at(closing, i), "orderOut:", id, 0);
			MSG(void, mak4_at(closing, i), "close");
		}
		/* The host may still dispatch this event; drop it later. */
		if (closing && mak4_count(closing)) {
			dispatch_group_enter(mak4_calls());
			dispatch_async(dispatch_get_main_queue(), ^{
				CFRelease(closing);
				dispatch_group_leave(mak4_calls());
			});
		} else if (closing)
			CFRelease(closing);
	}
	--tracking.depth;
	CFRelease(p->entry);
	if (p->entered)
		dispatch_group_leave(mak4_calls());
}

/* Presents the item's real menu (or the one it pops up itself) from the
 * rehosted item, in screen coordinates; a raster item has no window and
 * presents from its panel slot. */
static int
present(id entry, id popped)
{
	static const struct Mak4NativeEventCalls calls = {
	    traypassive, traypassive, NULL, NULL, traydown};
	Entry *d = data(entry);
	id menu = popped ? popped : MSG(id, itemof(entry), "menu"), source;
	CGRect rect, bar, screen;
	CGPoint anchor;
	int top;

	if (!menu || !(d->host || d->raster) || tracking.count >= POPUPS)
		return 0;
	mak4_popup_menu_prepare(menu);
	source = d->button ? d->button : d->root;
	rect = d->host ? MSG1(CGRect, d->host, "convertRectToScreen:", CGRect,
	    MSG2(CGRect, source, "convertRect:toView:", CGRect, MSG(CGRect,
	    source, "bounds"), id, 0)) : d->panelSlot;
	bar = d->panelSlot;
	screen = MSG(CGRect, slotscreen(entry), "frame");
	top = CGRectGetMidY(bar) >= CGRectGetMidY(screen);
	anchor = mak4_popup_menu_location(menu, CGRectGetMinX(rect), top ?
	    CGRectGetMinY(bar) : CGRectGetMaxY(bar), top);
	if (!isnan(d->popupEdge))
		anchor = mak4_popup_menu_location(menu, CGRectGetMinX(rect),
		    d->popupEdge, top);
	trace(format("present/%s/edge%g/pad%g/at%g/h%g/popped%d",
	    MSG(const char *, MSG(id, itemof(entry), "autosaveName") ?
	    MSG(id, itemof(entry), "autosaveName") : STR(""), "UTF8String"),
	    d->popupEdge, mak4_popup_menu_top_padding(menu), anchor.y,
	    MSG(CGSize, menu, "size").height, popped != 0));
	++presents;
	++tracking.depth;
	tracking.popups[tracking.count].entry = (id)CFRetain(entry);
	tracking.popups[tracking.count].menu = 0;
	mak4_assign(&tracking.popups[tracking.count].menu, menu);
	tracking.count++;
	d->open = YES;
	setactive(entry, 1);
	{
		struct Presented p __attribute__((cleanup(presented))) =
		    {(id)CFRetain(entry), 0, 1};

		/* The nested loop runs main-queue work, an unload step too:
		 * the group holds it back until tracking returns. */
		dispatch_group_enter(mak4_calls());
		p.hooked = tracking.depth == 1 &&
		    mak4_native_events_install(&calls);
		MSG3(BOOL, menu, "popUpMenuPositioningItem:atLocation:inView:", id,
		    0, CGPoint, anchor, id, 0);
	}
	return 1;
}

/* Cmd-drag reordering is the native window's own: -[NSStatusBarWindow
 * sendEvent:] takes a left press with Command and none of DRAGEXCLUDED,
 * starts the item's drag and has WindowServer drag that window under the
 * cursor (verified disassembly, macOS 14.5). */
static int
draggesture(id event)
{
	unsigned long flags = MSG(unsigned long, event, "modifierFlags");

	return MSG(unsigned long, event, "type") == LEFTDOWN &&
	    (flags & COMMAND) && !(flags & DRAGEXCLUDED);
}

enum { STARTED, REFUSED, CLICK };

/* A host mouse event at the same point of the item in its native window,
 * where the placeholder stands for the root. */
static id
retarget(id entry, id event)
{
	Entry *d = data(entry);
	CGPoint point;

	point = MSG2(CGPoint, d->root, "convertPoint:fromView:", CGPoint,
	    MSG(CGPoint, event, "locationInWindow"), id, 0);
	if (MSG(BOOL, d->root, "isFlipped") != MSG(BOOL, d->placeholder,
	    "isFlipped"))
		point.y = MSG(CGRect, d->root, "bounds").size.height - point.y;
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	    long, id, long, long, float))objc_msgSend)(CLS("NSEvent"),
	    sel_registerName("mouseEventWithType:location:modifierFlags:"
	    "timestamp:windowNumber:context:eventNumber:clickCount:pressure:"),
	    MSG(unsigned long, event, "type"), MSG2(CGPoint, d->placeholder,
	    "convertPoint:toView:", CGPoint, point, id, 0),
	    MSG(unsigned long, event, "modifierFlags"),
	    MSG(double, event, "timestamp"), MSG(long, d->original,
	    "windowNumber"), 0, MSG(long, event, "eventNumber"),
	    MSG(long, event, "clickCount"), MSG(float, event, "pressure"));
}

static void nativeframe(id entry);

/* Hands a Cmd-press in a host to the native status window, only while the
 * press is inside the native window's vertical span: WindowServer follows
 * the real cursor, and outside the native bar it counts as dragged out,
 * which removes items that allow removal. */
static int
nativedrag(id entry, id event)
{
	Entry *d = data(entry);
	id item = itemof(entry);
	CGPoint cursor;
	int dragging = item ? flag(item, "_isDragging") : -1;

	if (dragging != 0)
		return REFUSED;
	nativeframe(entry);
	cursor = MSG1(CGPoint, MSG(id, event, "window"), "convertPointToScreen:",
	    CGPoint, MSG(CGPoint, event, "locationInWindow"));
	if (empty(d->native) || cursor.y < CGRectGetMinY(d->native) ||
	    cursor.y > CGRectGetMaxY(d->native))
		return REFUSED;
	MSG1(void, d->original, "sendEvent:", id, retarget(entry, event));
	/* Not draggable: native passed the press to its content, here the
	 * empty placeholder, so the host handles it as the click it is. */
	if (!flagor(item, "_isDragging", 0))
		return CLICK;
	++drags;
	return STARTED;
}

static void
proxymousedown(id self, SEL selector, id event)
{
	id entry = hosted(self);

	if (entry) {
		if (draggesture(event))
			switch (nativedrag(entry, event)) {
			case STARTED:
				return;
			case REFUSED:
				++unsupported;
				return;
			}
		if (present(entry, 0))
			return;
	}
	forward(self, selector, event);
}

static void
proxyrightmousedown(id self, SEL selector, id event)
{
	id entry = hosted(self);

	if (entry && present(entry, 0))
		return;
	forward(self, selector, event);
}

static void
proxyperformclick(id self, SEL selector, id sender)
{
	id entry = hosted(self);

	if (entry && present(entry, 0))
		return;
	forward(self, selector, sender);
}

/* Like KVO, the proxy reports the native class. */
static Class
proxyclass(id self, SEL selector)
{
	(void)selector;
	return base(self);
}

/* AppKit highlights a status button while the item's own menu tracks; on
 * the panel that is Icon.active, never AppKit's selection. */
static void
proxyhighlight(id self, SEL selector, BOOL on)
{
	id entry = hosted(self);

	if (entry) {
		data(entry)->open = on;
		setactive(entry, on || data(entry)->hovered);
		on = NO;
	}
	((void (*)(id, SEL, BOOL))class_getMethodImplementation(base(self),
	    selector))(self, selector, on);
}

static void
proxysetframe(id self, SEL selector, CGRect frame)
{
	id entry = hosted(self);

	if (entry && !data(entry)->raster)
		frame = MSG(CGRect, data(entry)->container, "bounds");
	((void (*)(id, SEL, CGRect))class_getMethodImplementation(base(self),
	    selector))(self, selector, frame);
}

static void
proxysetframesize(id self, SEL selector, CGSize size)
{
	id entry = hosted(self);

	if (entry && !data(entry)->raster)
		size = MSG(CGRect, data(entry)->container, "bounds").size;
	((void (*)(id, SEL, CGSize))class_getMethodImplementation(base(self),
	    selector))(self, selector, size);
}

static void
proxysetframeorigin(id self, SEL selector, CGPoint point)
{
	id entry = hosted(self);

	if (entry && !data(entry)->raster)
		point = CGPointZero;
	((void (*)(id, SEL, CGPoint))class_getMethodImplementation(base(self),
	    selector))(self, selector, point);
}

static const char *
viewencoding(const char *name)
{
	return method_getTypeEncoding(class_getInstanceMethod(
	    objc_getClass("NSView"), sel_registerName(name)));
}

/* One scoped subclass per native button class; menu-less buttons fall
 * through to it. */
static Class
proxyfor(Class type)
{
	char name[256];
	Class proxy;

	snprintf(name, sizeof(name), "%s_%s", TEXT(MAK4_STATUS_CLASS),
	    class_getName(type));
	proxy = objc_getClass(name);
	if (!proxy) {
		if (!(proxy = objc_allocateClassPair(type, name, 0)))
			return Nil;
		class_addMethod(proxy, sel_registerName("mouseDown:"),
		    (IMP)proxymousedown, "v24@0:8@16");
		class_addMethod(proxy, sel_registerName("rightMouseDown:"),
		    (IMP)proxyrightmousedown, "v24@0:8@16");
		class_addMethod(proxy, sel_registerName("performClick:"),
		    (IMP)proxyperformclick, "v24@0:8@16");
		class_addMethod(proxy, sel_registerName("setFrame:"),
		    (IMP)proxysetframe, viewencoding("setFrame:"));
		class_addMethod(proxy, sel_registerName("setFrameSize:"),
		    (IMP)proxysetframesize, viewencoding("setFrameSize:"));
		class_addMethod(proxy, sel_registerName("setFrameOrigin:"),
		    (IMP)proxysetframeorigin, viewencoding("setFrameOrigin:"));
		class_addMethod(proxy, sel_registerName("class"),
		    (IMP)proxyclass, "#16@0:8");
		class_addMethod(proxy, sel_registerName("highlight:"),
		    (IMP)proxyhighlight, "v20@0:8B16");
		class_addMethod(proxy, sel_registerName("setHighlighted:"),
		    (IMP)proxyhighlight, "v20@0:8B16");
		objc_registerClassPair(proxy);
	}
	if (class_getSuperclass(proxy) != type)
		return Nil;
	MSG1(void, proxies, "addObject:", id, (id)proxy);
	return proxy;
}

/* NSControl mouseDown: highlights the cell and the item's menu runs inside
 * that tracking; on the panel the request becomes Icon.active (setactive).
 * Legacy custom views draw their selection through this call: on the panel
 * it is Icon.active instead. */
static struct mak4_hook backgroundhook;

static void
itembackground(id self, SEL selector, CGRect rect, BOOL highlight)
{
	unsigned long i;
	id entry;

	if (installed)
		for (i = 0; i < mak4_count(entries); i++) {
			entry = mak4_at(entries, i);
			if (itemof(entry) != self)
				continue;
			if (data(entry)->open != highlight) {
				data(entry)->open = highlight;
				setactive(entry, highlight || data(entry)->hovered);
			}
			highlight = NO;
			break;
		}
	((void (*)(id, SEL, CGRect, BOOL))backgroundhook.original)(self,
	    selector, rect, highlight);
}

static void
hookbackgrounds(void)
{
	Method method;

	if (backgroundhook.method)
		return;
	method = class_getInstanceMethod(objc_getClass("NSStatusItem"),
	    sel_registerName("drawStatusBarBackgroundInRect:withHighlight:"));
	if (!method || strcmp(method_getTypeEncoding(method),
	    "v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48"))
		return;
	mak4_hook_install(&backgroundhook, method, (IMP)itembackground);
}

static void
unhookbackgrounds(void)
{
	mak4_hook_remove(&backgroundhook);
}

static Class
cellbase(id cell)
{
	Class type = object_getClass(cell);

	return proxies && MSG1(BOOL, proxies, "containsObject:", id, (id)type) ?
	    class_getSuperclass(type) : type;
}

static Class
proxycellclass(id self, SEL selector)
{
	(void)selector;
	return cellbase(self);
}

static void
proxycellhighlight(id self, SEL selector, BOOL on, CGRect frame, id view)
{
	id entry = hosted(view);

	if (entry) {
		data(entry)->open = on;
		setactive(entry, on || data(entry)->hovered);
		on = NO;
	}
	((void (*)(id, SEL, BOOL, CGRect, id))class_getMethodImplementation(
	    cellbase(self), selector))(self, selector, on, frame, view);
}

static Class
cellproxyfor(Class type)
{
	SEL highlight = sel_registerName("highlight:withFrame:inView:");
	Method native = class_getInstanceMethod(type, highlight);
	char name[256];
	Class proxy;

	if (!native)
		return Nil;
	snprintf(name, sizeof(name), "%s_%s", TEXT(MAK4_STATUS_CLASS),
	    class_getName(type));
	proxy = objc_getClass(name);
	if (!proxy) {
		if (!(proxy = objc_allocateClassPair(type, name, 0)))
			return Nil;
		class_addMethod(proxy, highlight, (IMP)proxycellhighlight,
		    method_getTypeEncoding(native));
		class_addMethod(proxy, sel_registerName("class"),
		    (IMP)proxycellclass, "#16@0:8");
		objc_registerClassPair(proxy);
	}
	if (class_getSuperclass(proxy) != type)
		return Nil;
	MSG1(void, proxies, "addObject:", id, (id)proxy);
	return proxy;
}

/* The status item behind a native window, or 0 when its content is not
 * the known layout. With repair, a bare proxy left on an unhosted button
 * gets its native class back first. */
static id
nativeitem(id window, id *button, int repair)
{
	Class rootclass = objc_getClass("NSStatusBarContentView");
	Class buttonclass = objc_getClass("NSStatusBarButton");
	id root = MSG(id, window, "contentView"), wrapper, candidate, item;

	if (!rootclass || !buttonclass || !root ||
	    object_getClass(root) != rootclass ||
	    mak4_count(MSG(id, root, "subviews")) != 1)
		return 0;
	wrapper = MSG(id, MSG(id, root, "subviews"), "firstObject");
	if (object_getClass(wrapper) != objc_getClass("NSView") ||
	    mak4_count(MSG(id, wrapper, "subviews")) != 1)
		return 0;
	candidate = MSG(id, MSG(id, wrapper, "subviews"), "firstObject");
	if (repair && MSG1(BOOL, candidate, "isKindOfClass:", Class,
	    buttonclass) && proxies && MSG1(BOOL, proxies, "containsObject:", id,
	    (id)object_getClass(candidate)))
		object_setClass(candidate,
		    class_getSuperclass(object_getClass(candidate)));
	if (!MSG1(BOOL, candidate, "isKindOfClass:", Class, buttonclass) ||
	    object_getClass(candidate) != MSG(Class, candidate, "class"))
		return 0;
	item = getter(candidate, "_statusItem");
	if (!mak4_kind(item, "NSStatusItem"))
		item = getter(window, "statusItem");
	if (!mak4_kind(item, "NSStatusItem") || MSG(id, item, "button") != candidate)
		return 0;
	if (MSG(id, item, "view"))
		return 0;
	*button = candidate;
	return item;
}

/* A custom-view item (item.view, such as Control Center's SwiftUI items)
 * inside the native root. */
static id
customitem(id window)
{
	Class rootclass = objc_getClass("NSStatusBarContentView");
	id root = MSG(id, window, "contentView"), item, candidate;

	item = getter(window, "statusItem");
	if (!mak4_kind(item, "NSStatusItem"))
		return 0;
	if (!rootclass || (MSG(BOOL, item, "isVisible") &&
	    (!root || object_getClass(root) != rootclass)))
		return 0;
	candidate = MSG(id, item, "view");
	return candidate && candidate != root &&
	    ((root && MSG1(BOOL, candidate, "isDescendantOf:", id, root)) ||
	    (!MSG(BOOL, item, "isVisible") &&
	    (!MSG(id, candidate, "window") ||
	    MSG(id, candidate, "window") == window))) ? item : 0;
}

/* Cmd-drag of a custom view goes to its native window like a button's.
 * Only events in our own hosts are consumed. */
static void
watchdrags(void)
{
	id (^handler)(id);

	if (dragmonitor)
		return;
	handler = ^id(id event) {
		id window = MSG(id, event, "window"), entry;
		unsigned long type = MSG(unsigned long, event, "type"), i;

		if (!window)
			return event;
		entry = weakget(&draggingentry);
		if (entry && window == data(entry)->host && type != LEFTDOWN) {
			/* The native drag completes on this release. */
			if (type == LEFTUP)
				objc_storeWeak(&draggingentry, 0);
			return retarget(entry, event);
		}
		if (type != LEFTDOWN)
			return event;
		objc_storeWeak(&pressedentry, 0);
		for (i = 0; i < mak4_count(entries); i++) {
			entry = mak4_at(entries, i);
			if (data(entry)->button || data(entry)->host != window)
				continue;
			if (draggesture(event))
				switch (nativedrag(entry, event)) {
				case STARTED:
					objc_storeWeak(&draggingentry, entry);
					return 0;
				case REFUSED:
					++unsupported;
					return 0;
				}
			objc_storeWeak(&pressedentry, entry);
			return event;
		}
		return event;
	};
	dragmonitor = MSG2(id, CLS("NSEvent"),
	    "addLocalMonitorForEventsMatchingMask:handler:", unsigned long long,
	    MASK(LEFTDOWN) | MASK(LEFTDRAGGED) | MASK(LEFTUP), id (^)(id),
	    handler);
	if (dragmonitor)
		CFRetain(dragmonitor);
}

/* Control Center opens a custom item's module popup
 * (ControlCenterApp.ModuleWindow) below the item's window through the public
 * -[NSWindow setFrameTopLeftPoint:] (REA + live probes, including 26B131); the
 * popup placed right after a press in a custom host is placed as every panel
 * popup. Kept after restore while a later wrapper calls through it. */
static const char *const moduleclassname = "ControlCenterApp.ModuleWindow";
static const char *const topleftencoding = "v32@0:8{CGPoint=dd}16";
static struct {
	Class type;
	IMP original;	/* the class's own implementation; 0 when ours is added */
	int added, hooked;
} modulehook;
static const char replacedkey = 0; /* a module placed again once laid out */

/* The frame Control Center places a module from: the source window's, or
 * for a windowless raster item the root's own bounds. */
static CGRect
placementframe(id entry)
{
	Entry *d = data(entry);

	return d->raster ? MSG(CGRect, d->root, "bounds") :
	    MSG(CGRect, d->host, "frame");
}

static int
anchored(id entry, CGPoint point)
{
	Entry *d;

	if (!entry)
		return 0;
	d = data(entry);
	if (!(d->raster || d->host))
		return 0;
	return slotshown(entry) && MSG1(BOOL, entries, "containsObject:", id,
	    entry) && point.y >= CGRectGetMinY(d->panelSlot) - 8 &&
	    point.y <= CGRectGetMaxY(d->panelSlot);
}

static void
expanderopen(id entry, BOOL open)
{
	Entry *d;

	if (!entry)
		return;
	d = data(entry);
	if (d->applet && !strcmp(d->applet, "controlcenter") && d->open != open) {
		d->open = open;
		schedulelayout();
	}
}

static CGPoint
boundmodule(id window, CGPoint point, int fresh)
{
	id pressed = weakget(&pressedentry), known, remote, entry, info, later;
	CGRect native, screen, source;
	CGPoint requested;
	struct PopupMargin margin;
	CGFloat edge;
	int laidout, top;
	Entry *d;

	/* Switching items re-places the open module before the new one; the
	 * press belongs to the window placed for the first time. */
	known = pressed && fresh ? 0 : MSG1(id, modules, "objectForKey:", id,
	    window);
	if (pressed && data(pressed)->scene && slotshown(pressed) &&
	    (!known || known == pressed)) {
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
	if (remote && point.y >= CGRectGetMinY(native) - 8 &&
	    point.y <= CGRectGetMaxY(native)) {
		point.x += data(remote)->panelSlot.origin.x - native.origin.x;
		point.y += data(remote)->panelSlot.origin.y - native.origin.y;
	}
	entry = known ? 0 : pressed;
	if (anchored(entry, point)) {
		objc_storeWeak(&pressedentry, 0);
		MSG2(void, modules, "setObject:forKey:", id, entry, id, window);
		/* The icon runtime follows the actual module window. */
		info = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		mak4_put(info, "expander", mak4_boolean(MSG1(BOOL, MSG(id, itemof(entry),
		    "autosaveName"), "isEqual:", id, STR("BentoBox"))));
		MSG3(void, MSG(id, CLS("NSNotificationCenter"), "defaultCenter"),
		    "postNotificationName:object:userInfo:", id,
		    STR("org.mak4.tray.popup-window"), id, window, id, info);
	} else {
		entry = known;
		if (!anchored(entry, point))
			return point;
	}
place:
	d = data(entry);
	source = d->panelSlot;
	MSG2(void, moduleanchors, "setObject:forKey:", id, MSG1(id,
	    CLS("NSValue"), "valueWithPoint:", CGPoint, CGPointMake(point.y,
	    CGRectGetMinY(source))), id, window);
	screen = MSG(CGRect, slotscreen(entry), "frame");
	/* Placed as every panel popup (popup_place). The window is
	 * transparent around its content. */
	margin = mak4_popup_content(window, &laidout);
	top = CGRectGetMidY(d->panelSlot) >= CGRectGetMidY(screen);
	edge = !isnan(d->popupEdge) ? d->popupEdge : top ?
	    CGRectGetMinY(d->panelSlot) : CGRectGetMaxY(d->panelSlot);
	requested = point;
	point = popup_place(d->panelSlot, edge, screen, MSG(CGRect, window,
	    "frame").size, margin, d->popupSpacing);
	if (!CGPointEqualToPoint(point, requested))
		++bounded;
	trace(format("place/edge%g/margin%g,%g/%g,%g->%g,%g", edge, margin.left,
	    margin.top, requested.x, requested.y, point.x, point.y));
	/* SwiftUI lays the content out after the first placement; place once
	 * more then. */
	if (!laidout && !objc_getAssociatedObject(window, &replacedkey)) {
		objc_setAssociatedObject(window, &replacedkey, mak4_boolean(1),
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		later = (id)CFRetain(window);
		dispatch_group_enter(mak4_calls());
		dispatch_async(dispatch_get_main_queue(), ^{
			CGRect frame;

			if (MSG(BOOL, later, "isVisible")) {
				frame = MSG(CGRect, later, "frame");
				MSG1(void, later, "setFrameTopLeftPoint:", CGPoint,
				    CGPointMake(CGRectGetMinX(frame),
				    CGRectGetMaxY(frame)));
			}
			CFRelease(later);
			dispatch_group_leave(mak4_calls());
		});
	}
	return point;
}

static void
modulesettopleft(id self, SEL selector, CGPoint point)
{
	/* Read before calling out, so a restore during the call cannot change
	 * what this call runs. */
	IMP next = modulehook.original ? modulehook.original :
	    class_getMethodImplementation(class_getSuperclass(modulehook.type),
	    selector);
	id pressed;
	int fresh;

	++moduleplacements;
	trace(format("place/w%ld/t%.3f/press%lu/at%g,%g",
	    MSG(long, self, "windowNumber"), mak4_uptime(), hostpresses, point.x,
	    point.y));
	/* The first placement after a press is that item's module. */
	fresh = installed && modules && !MSG1(id, modules, "objectForKey:", id,
	    self);
	if (fresh && (pressed = weakget(&pressedentry)) && !data(pressed)->scene)
		MSG2(void, modules, "setObject:forKey:", id, pressed, id, self);
	if (installed && modules)
		point = boundmodule(self, point, fresh);
	((void (*)(id, SEL, CGPoint))next)(self, selector, point);
}

/* Global monitors see only other processes' events; hosted, a press on an
 * owner's item lands in the panel host first. Control Center's module
 * monitor (0x10015c75c, mask 0x200000a) dismisses the open module on any
 * press whose window is not the module, so presses on this process's
 * hosted items stay local, as they are natively. */
static struct mak4_hook monitorhook;
static const char *const monitorencoding = "@32@0:8Q16@?24";
/* Wrapped handlers call into this image for as long as their monitors
 * live: the image stays while any was made. */
static unsigned long wrappers;

static int
ownsglobalpress(id event)
{
	unsigned long type = MSG(unsigned long, event, "type"), i;
	id window, list, screen = 0, entry;
	CGPoint point;
	CGRect frame;
	Entry *d;

	if (!installed || (type != LEFTDOWN && type != RIGHTDOWN &&
	    type != OTHERDOWN))
		return 0;
	window = MSG(id, event, "window");
	point = MSG(CGPoint, event, "locationInWindow");
	if (window)
		point = MSG1(CGPoint, window, "convertPointToScreen:", CGPoint,
		    point);
	list = screens();
	for (i = 0; i < mak4_count(list); i++)
		if (CGRectContainsPoint(MSG(CGRect, mak4_at(list, i), "frame"), point)) {
			screen = mak4_at(list, i);
			break;
		}
	/* The panel holds the top edge; nothing below it can be an item. */
	if (!screen)
		return 0;
	frame = MSG(CGRect, screen, "frame");
	if (point.y < CGRectGetMaxY(frame) - panelheight -
	    2 * MAK4_PANEL_FLOATING_GAP - 1)
		return 0;
	for (i = 0; i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		d = data(entry);
		if (CGRectContainsPoint(d->panelSlot, point) && (d->raster ?
		    d->slotVisible : d->host && MSG(BOOL, d->host, "isVisible") &&
		    !MSG(BOOL, d->host, "ignoresMouseEvents")))
			return 1;
	}
	return 0;
}

static id
addglobalmonitor(id self, SEL selector, unsigned long long mask, id handler)
{
	IMP next = monitorhook.original;
	void (^original)(id) = handler ? (void (^)(id))MSG(id, handler, "copy") :
	    NULL;
	void (^wrapped)(id) = NULL;
	id token;

	if (original) {
		wrappers++;
		wrapped = ^(id event) {
			if (!ownsglobalpress(event))
				original(event);
		};
	}
	token = ((id (*)(id, SEL, unsigned long long, id))next)(self, selector,
	    mask, (id)wrapped);
	return token;
}

/* -[NSStatusItem popUpStatusItemMenu:] anchors the menu to the item's
 * original status window, clipped to 0x0 without native menu-bar outputs:
 * a hosted item's own menu opens from its panel slot instead. */
static struct mak4_hook popuphook;

static void
popupstatusitemmenu(id self, SEL selector, id menu)
{
	unsigned long i;
	id entry;

	if (installed && menu)
		for (i = 0; i < mak4_count(entries); i++) {
			entry = mak4_at(entries, i);
			if (itemof(entry) == self && slotshown(entry) &&
			    present(entry, menu))
				return;
		}
	((void (*)(id, SEL, id))popuphook.original)(self, selector, menu);
}

static void
hookpopups(void)
{
	Method method;

	if (popuphook.method)
		return;
	method = class_getInstanceMethod(objc_getClass("NSStatusItem"),
	    sel_registerName("popUpStatusItemMenu:"));
	if (!method || strcmp(method_getTypeEncoding(method), "v24@0:8@16"))
		return;
	mak4_hook_install(&popuphook, method, (IMP)popupstatusitemmenu);
}

static void
unhookpopups(void)
{
	mak4_hook_remove(&popuphook);
}

static void
hookmonitors(void)
{
	Method method;

	if (monitorhook.method)
		return;
	method = class_getClassMethod(objc_getClass("NSEvent"),
	    sel_registerName("addGlobalMonitorForEventsMatchingMask:handler:"));
	if (!method || strcmp(method_getTypeEncoding(method), monitorencoding))
		return;
	mak4_hook_install(&monitorhook, method, (IMP)addglobalmonitor);
}

/* Monitors added meanwhile keep their wrapper; it passes every event once
 * this build is off. */
static void
unhookmonitors(void)
{
	mak4_hook_remove(&monitorhook);
}

/* With Apple's bar a module takes key focus; on the panel modules behave
 * like the Global Menu's popups and leave the front window focused. Control
 * Center still dismisses a never-key module on outside presses
 * (0x10015c75c). */
static struct {
	Class type;
	IMP original;
	int added, hooked;
} modulekeyhook;

static BOOL
modulecanbecomekey(id self, SEL selector)
{
	IMP next;

	if (installed)
		return NO;
	next = modulekeyhook.original ? modulekeyhook.original :
	    class_getMethodImplementation(class_getSuperclass(modulekeyhook.type),
	    selector);
	return ((BOOL (*)(id, SEL))next)(self, selector);
}

static void
hookmodulekey(Class type)
{
	SEL selector = sel_registerName("canBecomeKeyWindow");
	Method own, inherited;

	if (modulekeyhook.hooked || !type)
		return;
	own = class_getInstanceMethod(type, selector);
	inherited = class_getInstanceMethod(class_getSuperclass(type), selector);
	if (!own || strcmp(method_getTypeEncoding(own), "B16@0:8"))
		return;
	modulekeyhook.type = type;
	if (own == inherited) {
		if (!class_addMethod(type, selector, (IMP)modulecanbecomekey,
		    "B16@0:8"))
			return;
		modulekeyhook.added = 1;
	} else
		modulekeyhook.original = method_setImplementation(own,
		    (IMP)modulecanbecomekey);
	modulekeyhook.hooked = 1;
}

/*
 * An added method cannot be removed. Off for good, it is pointed at the
 * superclass's implementation, which it forwarded to anyway, so nothing in
 * the class points into this image; refused while a later wrapper sits on
 * top of ours.
 */
static int
detachadded(Class type, const char *name, IMP ours)
{
	SEL selector = sel_registerName(name);
	Method method = class_getInstanceMethod(type, selector);

	if (!method || method_getImplementation(method) != ours)
		return 0;
	method_setImplementation(method, class_getMethodImplementation(
	    class_getSuperclass(type), selector));
	return 1;
}

static void
unhookmodulekey(int final)
{
	Method method;

	if (!modulekeyhook.hooked)
		return;
	if (modulekeyhook.added) {
		if (final && detachadded(modulekeyhook.type, "canBecomeKeyWindow",
		    (IMP)modulecanbecomekey))
			modulekeyhook.hooked = modulekeyhook.added = 0;
		return;
	}
	method = class_getInstanceMethod(modulekeyhook.type,
	    sel_registerName("canBecomeKeyWindow"));
	if (method_getImplementation(method) != (IMP)modulecanbecomekey)
		return;
	method_setImplementation(method, modulekeyhook.original);
	modulekeyhook.hooked = 0;
}

/* Hooks only the named class, and only when its method is NSWindow's
 * public setter with the expected encoding. */
static int
hookmodules(void)
{
	SEL selector = sel_registerName("setFrameTopLeftPoint:");
	Class type = objc_getClass(moduleclassname), window;
	Method basemethod, method;

	if (modulehook.hooked)
		return 1;
	window = objc_getClass("NSWindow");
	basemethod = class_getInstanceMethod(window, selector);
	method = type ? class_getInstanceMethod(type, selector) : NULL;
	if (!type || !basemethod || !method ||
	    !MSG1(BOOL, (id)type, "isSubclassOfClass:", Class, window) ||
	    (modulehook.type && modulehook.type != type) ||
	    strcmp(method_getTypeEncoding(basemethod), topleftencoding) ||
	    strcmp(method_getTypeEncoding(method), topleftencoding))
		return 0;
	modulehook.type = type;
	if (method == class_getInstanceMethod(class_getSuperclass(type),
	    selector)) {
		if (!class_addMethod(type, selector, (IMP)modulesettopleft,
		    topleftencoding))
			return 0;
		modulehook.added = 1;
	} else {
		/* Its own implementation (or another build's wrapper). */
		modulehook.original = method_getImplementation(method);
		method_setImplementation(method, (IMP)modulesettopleft);
	}
	modulehook.hooked = 1;
	return 1;
}

static void
unhookmodules(int final)
{
	Method method;

	objc_storeWeak(&pressedentry, 0);
	mak4_assign(&modules, 0);
	mak4_assign(&moduleanchors, 0);
	if (!modulehook.hooked)
		return;
	if (modulehook.added) {
		if (final && detachadded(modulehook.type, "setFrameTopLeftPoint:",
		    (IMP)modulesettopleft))
			modulehook.hooked = modulehook.added = 0;
		return;
	}
	/* Someone wrapped ours meanwhile: stay in their chain, forwarding. */
	method = class_getInstanceMethod(modulehook.type,
	    sel_registerName("setFrameTopLeftPoint:"));
	if (method_getImplementation(method) != (IMP)modulesettopleft)
		return;
	method_setImplementation(method, modulehook.original);
	modulehook.hooked = 0;
}

/* Bounded, read-only inventory for reverse engineering custom owners: no
 * titles, accessibility values or app content, and no view moves. */
static id
viewtree(id view, unsigned depth, unsigned *remaining)
{
	id children, subviews, tree;
	unsigned long i;

	if (!view || !*remaining)
		return MSG(id, CLS("NSDictionary"), "dictionary");
	--*remaining;
	children = MSG(id, CLS("NSMutableArray"), "array");
	subviews = MSG(id, view, "subviews");
	for (i = 0; depth < 6 && i < mak4_count(subviews) && *remaining; i++)
		MSG1(void, children, "addObject:", id, viewtree(mak4_at(subviews, i),
		    depth + 1, remaining));
	tree = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(tree, "class", STR(object_getClassName(view)));
	mak4_put(tree, "frame", NSStringFromRect(MSG(CGRect, view, "frame")));
	mak4_put(tree, "children", children);
	mak4_put(tree, "truncated", mak4_boolean(mak4_count(children) < mak4_count(subviews)));
	return tree;
}

static id
textof(id string)
{
	return string ? string : STR("");
}

/* The native injector reply is 4 KiB: the JSON stays complete, omitting
 * windows explicitly. Owned C string. */
static char *
inventory(void)
{
	id windows = MSG(id, CLS("NSMutableArray"), "array");
	id identities = MSG(id, CLS("NSMutableArray"), "array");
	id appwindows = MSG(id, NSApp, "windows"), window, button, item, root;
	id record, identity, logical, report, json, text, entry, view;
	Class windowclass = objc_getClass("NSStatusBarWindow");
	unsigned long i, k, total, identitycount;
	unsigned remaining;
	int standard;
	char *result;
	const char *body;

	for (i = 0; i < mak4_count(appwindows); i++) {
		window = mak4_at(appwindows, i);
		if (!windowclass || !MSG1(BOOL, window, "isKindOfClass:", Class,
		    windowclass))
			continue;
		button = 0;
		item = getter(window, "statusItem");
		standard = nativeitem(window, &button, 0) != 0;
		root = MSG(id, window, "contentView");
		for (k = 0; k < mak4_count(entries); k++) {
			entry = mak4_at(entries, k);
			if (data(entry)->original != window)
				continue;
			root = data(entry)->root;
			standard = data(entry)->button != 0;
			item = itemof(entry);
		}
		remaining = 128;
		record = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		mak4_put(record, "windowClass", STR(object_getClassName(window)));
		mak4_put(record, "visible", mak4_boolean(MSG(BOOL, window, "isVisible")));
		mak4_put(record, "standard", mak4_boolean(standard));
		mak4_put(record, "viewTree", viewtree(root, 0, &remaining));
		if (mak4_kind(item, "NSStatusItem")) {
			logical = logicalitem(item);
			identity = MSG(id, CLS("NSMutableDictionary"), "dictionary");
			mak4_put(identity, "window", mak4_integer(MSG(long, window,
			    "windowNumber")));
			mak4_put(identity, "class", STR(object_getClassName(item)));
			mak4_put(identity, "replica", mak4_boolean(replicaitem(item)));
			mak4_put(identity, "logicalName", textof(logical ? MSG(id, logical,
			    "autosaveName") : 0));
			MSG1(void, identities, "addObject:", id, identity);
			mak4_put(record, "autosaveName", textof(MSG(id, item,
			    "autosaveName")));
			mak4_put(record, "hasMenu", mak4_boolean(MSG(id, item, "menu") != 0));
			view = MSG(id, item, "view");
			mak4_put(record, "customViewClass", view ?
			    STR(object_getClassName(view)) : STR(""));
		}
		MSG1(void, windows, "addObject:", id, record);
	}
	total = mak4_count(windows);
	identitycount = mak4_count(identities);
	report = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(report, "windows", windows);
	mak4_put(report, "logicalItems", identities);
	for (;;) {
		mak4_put(report, "omittedWindows", mak4_integer(total - mak4_count(windows)));
		mak4_put(report, "omittedLogicalItems", mak4_integer(identitycount -
		    mak4_count(identities)));
		/* NSJSONWritingSortedKeys. */
		json = MSG3(id, CLS("NSJSONSerialization"),
		    "dataWithJSONObject:options:error:", id, report, unsigned long,
		    2, id *, NULL);
		if (!json || MSG(unsigned long, json, "length") <= 3800)
			break;
		if (mak4_count(windows))
			MSG(void, windows, "removeLastObject");
		else if (mak4_count(identities))
			MSG(void, identities, "removeLastObject");
		else
			break;
	}
	text = json ? MSG(id, MSG2(id, MSG(id, CLS("NSString"), "alloc"),
	    "initWithData:encoding:", id, json, unsigned long, 4),
	    "autorelease") : 0;
	body = text ? MSG(const char *, text, "UTF8String") : "{}";
	if (asprintf(&result, "PASS: native status inventory; views "
	    "unchanged.\n%s\n", body) < 0)
		return NULL;
	return result;
}

static void
watch(id entry, id name, id object, void (^callback)(void))
{
	id *weak = calloc(1, sizeof(*weak)), token;
	void (^copied)(void) = (void (^)(void))MSG(id, (id)callback, "copy");
	void (^observer)(id);

	if (!weak)
		abort();
	objc_storeWeak(weak, entry);
	observer = ^(id note) {
		id strong = objc_loadWeakRetained(weak);

		(void)note;
		if (installed && strong && MSG1(BOOL, entries, "containsObject:",
		    id, strong))
			copied();
		if (strong)
			CFRelease(strong);
	};
	token = MSG4(id, MSG(id, CLS("NSNotificationCenter"), "defaultCenter"),
	    "addObserverForName:object:queue:usingBlock:", id, name, id, object,
	    id, 0, void (^)(id), observer);
	MSG1(void, data(entry)->observers, "addObject:", id, token);
	/* The weak cell and copied block live as long as the observer. */
	objc_setAssociatedObject(token, sel_registerName("mak4StatusWeak"),
	    MSG(id, MSG2(id, MSG(id, CLS("NSValue"), "alloc"),
	    "initWithBytes:objCType:", void *, &weak, const char *, "^v"),
	    "autorelease"), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	objc_setAssociatedObject(token, sel_registerName("mak4StatusBlock"),
	    (id)copied, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG(void, (id)copied, "release");
	++observing;
}

/* Stops an entry's observers and frees their weak cells. */
static void
unwatch(id entry)
{
	id center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter"), token;
	id cell;
	id *weak;
	unsigned long i;

	for (i = 0; i < mak4_count(data(entry)->observers); i++) {
		token = mak4_at(data(entry)->observers, i);
		MSG1(void, center, "removeObserver:", id, token);
		cell = objc_getAssociatedObject(token,
		    sel_registerName("mak4StatusWeak"));
		weak = NULL;
		if (cell)
			MSG1(void, cell, "getValue:", void *, &weak);
		if (weak) {
			objc_storeWeak(weak, 0);
			free(weak);
		}
		objc_setAssociatedObject(token, sel_registerName("mak4StatusWeak"),
		    0, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		objc_setAssociatedObject(token,
		    sel_registerName("mak4StatusBlock"), 0,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	observing -= mak4_count(data(entry)->observers);
	mak4_assign(&data(entry)->observers, 0);
}

extern id NSWindowWillCloseNotification, NSViewFrameDidChangeNotification;
extern id NSWindowDidMoveNotification, NSWindowDidResizeNotification;
extern id NSWindowDidChangeScreenNotification;

static void
watchclose(id entry, id window)
{
	watch(entry, NSWindowWillCloseNotification, window, ^{
		mak4_status_registration_closed(window, itemof(entry));
		unhost(entry);
		MSG1(void, window, "orderOut:", id, 0);
	});
}

static void
watchframes(id entry, id window)
{
	id names[3] = {NSWindowDidMoveNotification,
	    NSWindowDidResizeNotification, NSWindowDidChangeScreenNotification};
	int i;

	watch(entry, NSViewFrameDidChangeNotification, data(entry)->root, ^{
		if (!laying)
			schedulelayout();
	});
	for (i = 0; window && i < 3; i++)
		watch(entry, names[i], window, ^{
			schedulelayout();
		});
}

static void
lifecycleadded(id entry)
{
	MSG1(void, entries, "addObject:", id, entry);
	watchframes(entry, 0);
}

static void
lifecycleremoved(id entry)
{
	unhost(entry);
}

static struct Mak4StatusEntry *
lifecycledata(id entry)
{
	return data(entry);
}

static const struct Mak4StatusLifecycleCalls lifecyclecalls = {
	proxyfor, cellproxyfor, lifecycleadded, lifecycleremoved,
	mak4_status_entry_create, lifecycledata
};

/* Owners without either transport retain hosted sources. */
static int
restrictedowner(void)
{
	return !mak4_status_transport_available(pixeltransport,
	    MSG(const char *, mak4_remote_own_port(), "UTF8String"),
	    MSG(const char *, mak4_remote_channel(
	    "org.mak4.panel.status-pixels"), "UTF8String"));
}

/* Every constraint of root's ancestors that names root. */
static id
rootconstraints(id root, id from)
{
	id constraints = MSG(id, CLS("NSMutableArray"), "array"), list, c;
	id ancestor;
	unsigned long i;

	for (ancestor = from; ancestor; ancestor = MSG(id, ancestor,
	    "superview")) {
		list = MSG(id, ancestor, "constraints");
		for (i = 0; i < mak4_count(list); i++) {
			c = mak4_at(list, i);
			if (MSG(id, c, "firstItem") == root ||
			    MSG(id, c, "secondItem") == root)
				MSG1(void, constraints, "addObject:", id, c);
		}
	}
	return constraints;
}

static void
saveroot(id entry, id window, id item, id root, id button, Class proxy)
{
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
	d->savedTranslates = MSG(BOOL, root,
	    "translatesAutoresizingMaskIntoConstraints");
	mak4_assign(&d->observers, MSG(id, CLS("NSMutableArray"), "array"));
	d->native = CGRectZero;
}

static void
proxycell(id entry, id button)
{
	Entry *d = data(entry);
	id cell = MSG(id, button, "cell");

	d->cellClass = cell ? object_getClass(cell) : Nil;
	d->cellProxy = cell ? cellproxyfor(d->cellClass) : Nil;
	if (d->cellProxy)
		object_setClass(cell, d->cellProxy);
}

/* A plain button, drawn by the panel with no window. The root is its
 * wrapper, the view AppKit sizes to the item's length (verified own-process,
 * AppKit 14.5). Its weak 22 pt height gets a required twin, and the bar's
 * appearance stays on it, so template images tint as natively. */
static void
hostbutton(id entry, id window, id item, id button, Class proxy)
{
	Entry *d = data(entry);
	id root = MSG(id, button, "superview"), constraints, appearance, anchor;
	CGFloat h;

	saveroot(entry, window, item, root, button, proxy);
	d->raster = YES;
	d->dirty = YES;
	mak4_assign(&d->nativeParent, MSG(id, root, "superview"));
	constraints = rootconstraints(root, MSG(id, root, "superview"));
	mak4_assign(&d->nativeConstraints, constraints);
	appearance = MSG(id, root, "effectiveAppearance");
	MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id,
	    constraints);
	CFRetain(root);
	MSG(void, root, "removeFromSuperview");
	MSG1(void, root, "setAppearance:", id, appearance);
	h = d->savedFrame.size.height > 0 ? d->savedFrame.size.height : 22;
	anchor = MSG(id, root, "heightAnchor");
	mak4_assign(&d->buttonHeight, MSG1(id, anchor, "constraintEqualToConstant:",
	    CGFloat, h));
	MSG1(void, d->buttonHeight, "setActive:", BOOL, YES);
	MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, YES);
	object_setClass(button, proxy);
	proxycell(entry, button);
	objc_setAssociatedObject(root, sel_registerName("mak4WindowlessTray"),
	    mak4_boolean(1), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG1(void, entries, "addObject:", id, entry);
	d->retired = mak4_status_registration_retire(item);
	watchframes(entry, window);
	watchclose(entry, window);
	CFRelease(root);
}

static void
retirescenereplicas(id replicas)
{
	unsigned long i, n = mak4_count(replicas);

	for (i = 0; i < n; i++)
		mak4_status_scene_retire_window(mak4_at(replicas, i));
}

static void
restorescenereplicas(id replicas)
{
	unsigned long i, n = mak4_count(replicas);

	for (i = 0; i < n; i++)
		mak4_status_scene_restore_window(mak4_at(replicas, i));
}

static void
hostinertscene(id name, id replicas)
{
	id old, win;
	unsigned long j;

	if (!inertscenes)
		inertscenes = MSG(id, MSG(id, CLS("NSMutableDictionary"), "alloc"),
		    "init");
	old = MSG1(id, inertscenes, "objectForKey:", id, name);
	for (j = 0; j < mak4_count(old); j++) {
		win = mak4_at(old, j);
		if (!MSG1(BOOL, replicas, "containsObject:", id, win))
			mak4_status_scene_restore_window(win);
	}
	MSG2(void, inertscenes, "setObject:forKey:", id, replicas, id, name);
	retirescenereplicas(replicas);
}

static void
inertscenesback(void)
{
	id keys, name;
	unsigned long i;

	keys = inertscenes ? MSG(id, inertscenes, "allKeys") : 0;
	for (i = 0; i < mak4_count(keys); i++) {
		name = mak4_at(keys, i);
		restorescenereplicas(MSG1(id, inertscenes, "objectForKey:", id,
		    name));
	}
	mak4_assign(&inertscenes, 0);
}

static void
hostsceneclock(id name, id replicas)
{
	id clock, old, record, win;
	unsigned long i, j;

	if (!inertclocks)
		inertclocks = MSG(id, MSG(id, CLS("NSMutableArray"), "alloc"),
		    "init");
	for (i = 0; i < mak4_count(inertclocks); i++) {
		clock = mak4_at(inertclocks, i);
		if (!MSG1(BOOL, mak4_get(clock, "scene"), "isEqual:", id, name))
			continue;
		old = mak4_get(clock, "windows");
		for (j = 0; j < mak4_count(old); j++) {
			win = mak4_at(old, j);
			if (!MSG1(BOOL, replicas, "containsObject:", id, win))
				mak4_status_scene_restore_window(win);
		}
		mak4_put(clock, "windows", replicas);
		retirescenereplicas(replicas);
		return;
	}
	record = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(record, "scene", name);
	mak4_put(record, "windows", replicas);
	retirescenereplicas(replicas);
	MSG1(void, inertclocks, "addObject:", id, record);
	++skipped;
}

static void
hostclock(id window, id logical)
{
	id clock, record;
	unsigned long i;
	int saved = 0, retired = 0;

	if (!inertclocks)
		inertclocks = MSG(id, MSG(id, CLS("NSMutableArray"), "alloc"),
		    "init");
	for (i = 0; i < mak4_count(inertclocks); i++) {
		clock = mak4_at(inertclocks, i);
		if (mak4_get(clock, "window") == window)
			saved = 1;
		if (logical && mak4_get(clock, "item") == logical)
			retired = 1;
	}
	if (!saved) {
		record = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		mak4_put(record, "window", window);
		if (!retired && logical && mak4_kind(logical, "NSSceneStatusItem")) {
			if (mak4_status_lifecycle_inert(logical))
				mak4_put(record, "item", logical);
		} else if (!retired && logical &&
		    mak4_status_registration_retire(logical)) {
			mak4_put(record, "item", logical);
			mak4_status_lifecycle_inert(logical);
		}
		MSG1(void, inertclocks, "addObject:", id, record);
	}
	++skipped;
}

static int
isclock(id window, id logical)
{
	unsigned long i;

	if (logical && MSG1(BOOL, MSG(id, logical, "autosaveName"), "isEqual:",
	    id, STR("Clock")))
		return 1;
	for (i = 0; logical && i < mak4_count(inertclocks); i++)
		if (logicalitem(getter(mak4_get(mak4_at(inertclocks, i), "window"),
		    "statusItem")) == logical)
			return 1;
	(void)window;
	return 0;
}

static void
hostraster(id entry, id window, id item, id root, Class proxy)
{
	Entry *d = data(entry);

	saveroot(entry, window, item, root, 0, proxy);
	d->raster = YES;
	d->dirty = YES;
	mak4_assign(&d->nativeParent, MSG(id, root, "superview"));
	mak4_assign(&d->nativeConstraints, rootconstraints(root, root));
	MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id,
	    d->nativeConstraints);
	CFRetain(root);
	MSG(void, root, "removeFromSuperview");
	MSG1(void, root, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
	    YES);
	MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, YES);
	objc_setAssociatedObject(root, sel_registerName("mak4WindowlessTray"),
	    mak4_boolean(1), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG1(void, entries, "addObject:", id, entry);
	/* Drawn by the panel, the item leaves WindowServer's status bar. */
	d->retired = mak4_status_registration_retire(item);
	watchframes(entry, window);
	watchclose(entry, window);
	CFRelease(root);
}

/* NSWindowCollectionBehavior: CanJoinAllSpaces | FullScreenAuxiliary |
 * Stationary | IgnoresCycle. NSViewWidthSizable | MinYMargin | MaxYMargin.
 * Status level: NSStatusWindowLevel + 3. */
#define SOURCEBEHAVIOR (1UL << 0 | 1UL << 8 | 1UL << 4 | 1UL << 6)
#define SOURCEMASK (2UL | 8UL | 32UL)
#define STATUSLEVEL (25 + 3)

static void
hostsource(id entry, id window, id item, id root, id button, Class proxy,
    int own, int windowed)
{
	static const struct Mak4HostedPanelCalls calls = {hostpointer,
	    tracepress};
	Entry *d = data(entry);
	id panel, content, container, placeholder;
	CGRect frame;

	saveroot(entry, window, item, root, button, proxy);
	frame = CGRectMake(0, 0, MSG(CGRect, root, "frame").size.width, height);
	if (!(panel = mak4_hosted_panel_create(frame, &calls)))
		mak4_raise(STR("NSMallocException"), "Cannot create hosted status panel");
	MSG1(void, panel, "setIdentifier:", id, STR("mak4.status-preview"));
	MSG1(void, panel, "setLevel:", long, STATUSLEVEL);
	MSG1(void, panel, "setOpaque:", BOOL, NO);
	MSG1(void, panel, "setBackgroundColor:", id, MSG(id, CLS("NSColor"),
	    "clearColor"));
	MSG1(void, panel, "setHidesOnDeactivate:", BOOL, NO);
	MSG1(void, panel, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, panel, "setHasShadow:", BOOL, NO);
	MSG1(void, panel, "setAcceptsMouseMovedEvents:", BOOL, YES);
	MSG1(void, panel, "setCollectionBehavior:", unsigned long,
	    SOURCEBEHAVIOR);
	content = 0;
	if (!button) {
		content = windowed ? root : getter(window, "itemContentView");
		if (!content)
			content = root;
	}
	mak4_hosted_panel_content(panel, content);
	container = mak4_status_slot_create(frame, button, content);
	if (!container)
		mak4_raise(STR("NSMallocException"), "Cannot create status slot view");
	MSG1(void, panel, "setContentView:", id, container);
	mak4_assign(&d->host, panel);
	mak4_assign(&d->container, container);
	/* A container keeps the host at the bar height; as a direct content
	 * view AppKit forces 24 pt. */
	placeholder = MSG1(id, MSG(id, CLS("NSView"), "alloc"), "initWithFrame:",
	    CGRect, MSG(CGRect, root, "frame"));
	mak4_assign(&d->placeholder, placeholder);
	CFRelease(placeholder);
	CFRetain(root);
	if (own || windowed) {
		mak4_assign(&d->nativeParent, MSG(id, root, "superview"));
		mak4_assign(&d->nativeConstraints, rootconstraints(root, root));
		MSG1(void, CLS("NSLayoutConstraint"), "deactivateConstraints:", id,
		    d->nativeConstraints);
		MSG(void, root, "removeFromSuperview");
		MSG1(void, d->nativeParent, "addSubview:", id, d->placeholder);
		MSG1(void, root, "setTranslatesAutoresizingMaskIntoConstraints:",
		    BOOL, YES);
	} else
		MSG1(void, window, "setContentView:", id, d->placeholder);
	MSG1(void, container, "addSubview:", id, root);
	/* Width stays flexible: item length changes reach the root through
	 * the host's constraint pass, which widens it by autoresizing. */
	MSG1(void, root, "setAutoresizingMask:", unsigned long, SOURCEMASK);
	MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, YES);
	CFRelease(root);
	if (button) {
		object_setClass(button, proxy);
		proxycell(entry, button);
	} else {
		++customs;
		watchdrags();
	}
	MSG1(void, entries, "addObject:", id, entry);
	/* Item length changes resize the root in place; window moves come
	 * from WindowServer, and item.visible changes move it too. */
	watchframes(entry, window);
	watchclose(entry, window);
}

static void
host(id window)
{
	id button = 0, item, logical, closed, entry, owned, wrapper, root;
	Class proxy;
	int own, windowed, candidate, rasterize;

	if (MSG(long, window, "windowNumber") == 0 ||
	    mak4_status_model_context(window))
		return;
	item = getter(window, "statusItem");
	if (!mak4_kind(item, "NSStatusItem") ||
	    getter(item, "_window") != window)
		return;
	if (!mak4_status_contract())
		return;
	if (!replicaitem(item) && (mak4_kind(item, "NSSceneStatusItem") ||
	    mak4_kind(item, "NSLocalStatusItem")) &&
	    !MSG1(BOOL, mak4_status_native_items(), "containsObject:", id, item))
		return;
	item = nativeitem(window, &button, 1);
	proxy = item ? proxyfor(object_getClass(button)) : Nil;
	if (!item && hostcustom)
		item = customitem(window);
	if (!proxy && (button || !item)) {
		++skipped;
		return;
	}
	/* The panel draws its own clock. Apple's stays inert, including its
	 * per-Space replicas, and leaves WindowServer's status bar. */
	logical = logicalitem(item);
	if (isclock(window, logical)) {
		hostclock(window, logical);
		return;
	}
	/* Replicas have distinct identities and often empty autosave names. */
	if (replicaitem(item)) {
		++skipped;
		return;
	}
	/* A closed native window can stay retained and visible after its root
	 * is restored; removed items are remembered weakly across builds. */
	closed = objc_getAssociatedObject(window, closedkey());
	if (closed && MSG1(BOOL, closed, "containsObject:", id, item))
		return;
	if (!(entry = mak4_status_entry_create()))
		mak4_raise(STR("NSMallocException"), "Cannot create status entry");
	owned = getter(item, "view");
	wrapper = button ? MSG(id, button, "superview") : 0;
	if (hostbuttons && button && proxy && !owned &&
	    mak4_status_views_hooked() && !restrictedowner() && wrapper &&
	    MSG(id, wrapper, "superview") &&
	    mak4_count(MSG(id, wrapper, "subviews")) == 1 &&
	    MSG(id, MSG(id, wrapper, "subviews"), "firstObject") == button) {
		if (mak4_status_lifecycle_retire(item))
			return;
		if (!MSG(BOOL, window, "isVisible"))
			return;
		hostbutton(entry, window, item, button, proxy);
		return;
	}
	own = flagor(owned, "mak4OwnTrayView", 0);
	windowed = owned && mak4_status_requires_window(owned);
	/* The panel draws owned views that declare it and third-party custom
	 * views. */
	candidate = own ? flagor(owned, "mak4WindowlessTrayView", 0) :
	    hostcustom && !button && owned;
	rasterize = candidate && mak4_status_views_hooked() && !restrictedowner();
	if (rasterize && mak4_status_lifecycle_retire(item))
		return;
	if (!MSG(BOOL, window, "isVisible"))
		return;
	rasterize = rasterize && !windowed;
	root = own || rasterize || windowed ? owned :
	    MSG(id, window, "contentView");
	if (rasterize)
		hostraster(entry, window, item, root, proxy);
	else
		hostsource(entry, window, item, root, button, proxy, own,
		    windowed);
}

/* Windows host() turned down this installation; weak. */
static id rejected;
static unsigned long autoadopted;

static int
known(id window)
{
	unsigned long i;

	for (i = 0; i < mak4_count(entries); i++)
		if (data(mak4_at(entries, i))->original == window)
			return 1;
	return 0;
}

/* Hidden items also need their native backing retired. */
static void
adoptwindow(id window)
{
	Class windowclass = objc_getClass("NSStatusBarWindow");
	unsigned long before;

	if (!windowclass || !MSG1(BOOL, window, "isKindOfClass:", Class,
	    windowclass) ||
	    (rejected && MSG1(BOOL, rejected, "containsObject:", id, window)) ||
	    known(window))
		return;
	before = mak4_count(entries);
	host(window);
	if (mak4_count(entries) == before) {
		if (MSG(BOOL, window, "isVisible"))
			MSG1(void, rejected, "addObject:", id, window);
	} else {
		++autoadopted;
		schedulelayout();
	}
}

/* Only this process's own native status windows; never a global scan. */
static void
adopt(void)
{
	Class windowclass = objc_getClass("NSStatusBarWindow");
	id windows, window, native, item;
	unsigned long i;

	if (!windowclass)
		return;
	scenesdirty = 1;
	skipped = 0;
	MSG(void, rejected, "removeAllObjects");
	native = mak4_status_native_items();
	for (i = 0; i < mak4_count(native); i++) {
		item = mak4_at(native, i);
		if (replicaitem(item))
			continue;
		window = getter(item, "_window");
		if (window && !known(window))
			host(window);
	}
	windows = MSG(id, MSG(id, NSApp, "windows"), "copy");
	for (i = 0; i < mak4_count(windows); i++) {
		window = mak4_at(windows, i);
		if (MSG1(BOOL, window, "isKindOfClass:", Class, windowclass) &&
		    !known(window))
			host(window);
	}
	CFRelease(windows);
}

static void
restoreconstraints(Entry *d)
{
	if (d->nativeConstraints)
		MSG1(void, CLS("NSLayoutConstraint"), "activateConstraints:", id,
		    d->nativeConstraints);
}

static void
unhostraster(id entry)
{
	Entry *d = data(entry);
	id root = d->root, button = d->button, cell, item = itemof(entry);
	int owns;

	if (d->retired) {
		mak4_status_registration_restore(item);
		d->retired = NO;
	}
	if (root)
		setpaneldrawn(entry, NO);
	if (!root)
		return;
	MSG1(void, root, "setAppearance:", id, d->savedAppearance);
	if (button) {
		MSG1(void, d->buttonHeight, "setActive:", BOOL, NO);
		mak4_assign(&d->buttonHeight, 0);
		d->highlighted = NO;
		d->pressedButton = 0;
		if (object_getClass(button) == d->proxy)
			object_setClass(button, d->buttonClass);
		else
			++keptclasses;
		cell = MSG(id, button, "cell");
		if (d->cellProxy && cell && object_getClass(cell) == d->cellProxy)
			object_setClass(cell, d->cellClass);
		objc_setAssociatedObject(root,
		    sel_registerName("mak4WindowlessTray"), 0,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL,
		    d->savedPosts);
		MSG1(void, root, "setTranslatesAutoresizingMaskIntoConstraints:",
		    BOOL, d->savedTranslates);
		if (d->nativeParent && MSG(id, root, "superview") != d->nativeParent)
			MSG1(void, d->nativeParent, "addSubview:", id, root);
		restoreconstraints(d);
		return;
	}
	owns = item && getter(item, "view") == root;
	objc_setAssociatedObject(root, sel_registerName("mak4WindowlessTray"), 0,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	if (owns && d->nativeParent)
		MSG1(void, d->nativeParent, "addSubview:", id, root);
	MSG1(void, root, "setFrame:", CGRect, d->savedFrame);
	MSG1(void, root, "setAutoresizingMask:", unsigned long, d->savedMask);
	MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL,
	    d->savedPosts);
	MSG1(void, root, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
	    d->savedTranslates);
	if (owns)
		restoreconstraints(d);
}

static void
reopenmodules(id entry, id panel, CGPoint hostedorigin, int children)
{
	Entry *d = data(entry);
	id open = MSG(id, CLS("NSMutableArray"), "array"), keys, window, value;
	CGRect native, rootframe = MSG(CGRect, d->root, "frame"), frame;
	CGPoint anchor;
	CGFloat top;
	unsigned long i;

	keys = modules ? MSG(id, MSG(id, modules, "keyEnumerator"), "allObjects") :
	    0;
	for (i = 0; i < mak4_count(keys); i++) {
		window = mak4_at(keys, i);
		if (MSG(BOOL, window, "isVisible") && MSG1(id, modules,
		    "objectForKey:", id, window) == entry)
			MSG1(void, open, "addObject:", id, window);
	}
	if (!children && !mak4_count(open))
		return;
	/* NSWindow.frame of a status window can be stale; ask once. */
	nativeframe(entry);
	native = empty(d->native) ? MSG(CGRect, d->original, "frame") : d->native;
	carry(panel, d->original, hostedorigin, CGPointMake(CGRectGetMinX(native) +
	    CGRectGetMinX(rootframe), CGRectGetMinY(native) +
	    CGRectGetMinY(rootframe)));
	for (i = 0; i < mak4_count(open); i++) {
		window = mak4_at(open, i);
		value = MSG1(id, moduleanchors, "objectForKey:", id, window);
		if (value)
			CFRetain(value);
		MSG1(void, modules, "removeObjectForKey:", id, window);
		MSG1(void, moduleanchors, "removeObjectForKey:", id, window);
		if (!value)
			continue;
		anchor = MSG(CGPoint, value, "pointValue");
		CFRelease(value);
		/* Only reverse our vertical source displacement. */
		top = anchor.x + CGRectGetMinY(native) + CGRectGetMinY(rootframe) -
		    anchor.y;
		frame = MSG(CGRect, window, "frame");
		MSG1(void, window, "setFrameTopLeftPoint:", CGPoint,
		    CGPointMake(CGRectGetMinX(frame), top));
	}
}

static void
unhost(id entry)
{
	Entry *d;
	id root, panel, cell, button;
	CGPoint hostedorigin;
	CGRect frame, buttonframe;
	CGSize size;
	int children, i;

	if (!entries || !MSG1(BOOL, entries, "containsObject:", id, entry))
		return;
	CFRetain(entry);
	d = data(entry);
	unwatch(entry);
	if (d->raster || d->scene) {
		if (!d->scene)
			unhostraster(entry);
		else
			restorescenereplicas(d->replicas);
		MSG1(void, entries, "removeObject:", id, entry);
		CFRelease(entry);
		return;
	}
	button = d->button;
	/* Someone else (KVO) subclassed the proxy: keep its isa, the proxy
	 * forwards when unhosted. */
	if (!button) {
		if (!--customs && dragmonitor) {
			MSG1(void, CLS("NSEvent"), "removeMonitor:", id, dragmonitor);
			mak4_assign(&dragmonitor, 0);
			objc_storeWeak(&draggingentry, 0);
			objc_storeWeak(&pressedentry, 0);
		}
	} else if (object_getClass(button) == d->proxy)
		object_setClass(button, d->buttonClass);
	else
		++keptclasses;
	cell = button ? MSG(id, button, "cell") : 0;
	if (cell && d->cellProxy && object_getClass(cell) == d->cellProxy)
		object_setClass(cell, d->cellClass);
	MSG(void, d->active, "removeFromSuperlayer");
	mak4_assign(&d->active, 0);
	root = d->root;
	MSG1(void, root, "setPostsFrameChangedNotifications:", BOOL, d->savedPosts);
	MSG1(void, root, "setAutoresizingMask:", unsigned long, d->savedMask);
	panel = d->host ? (id)CFRetain(d->host) : 0;
	mak4_assign(&d->host, 0);
	/* Popovers anchored to the item are children of the host. */
	children = panel && mak4_count(MSG(id, panel, "childWindows"));
	hostedorigin = panel ? MSG1(CGRect, panel, "convertRectToScreen:", CGRect,
	    MSG2(CGRect, root, "convertRect:toView:", CGRect, MSG(CGRect, root,
	    "bounds"), id, 0)).origin : CGPointZero;
	if (MSG(id, root, "superview") == d->container) {
		size = MSG(CGRect, root, "frame").size;
		CFRetain(root);
		if (d->nativeParent) {
			MSG(void, root, "removeFromSuperview");
			MSG(void, d->placeholder, "removeFromSuperview");
			MSG1(void, d->nativeParent, "addSubview:", id, root);
			MSG1(void, root,
			    "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
			    d->savedTranslates);
		} else
			MSG1(void, d->original, "setContentView:", id, root);
		CFRelease(root);
		/* Keep a length the item set while hosted. */
		frame = d->nativeParent ? d->savedFrame : CGRectMake(
		    d->savedFrame.origin.x, d->savedFrame.origin.y, size.width,
		    d->savedFrame.size.height);
		if (!CGRectEqualToRect(MSG(CGRect, root, "frame"), frame))
			MSG1(void, root, "setFrame:", CGRect, frame);
		if (d->nativeParent)
			restoreconstraints(d);
		if (button) {
			buttonframe = d->savedButtonFrame;
			buttonframe.size.width += MSG(CGRect, root, "frame").size.width -
			    d->savedFrame.size.width;
			MSG1(void, button, "setFrame:", CGRect, buttonframe);
		}
	}
	if (panel)
		reopenmodules(entry, panel, hostedorigin, children);
	if (tracking.depth && panel) {
		if (!tracking.closing)
			tracking.closing = MSG(id, MSG(id, CLS("NSMutableArray"),
			    "alloc"), "init");
		MSG1(void, tracking.closing, "addObject:", id, panel);
		/* The menu this entry presented, at any nesting level. */
		for (i = 0; i < tracking.count; i++) {
			if (tracking.popups[i].entry != entry)
				continue;
			MSG(void, tracking.popups[i].menu,
			    "cancelTrackingWithoutAnimation");
			/* Rehosting in the same turn can leave the loop asleep. */
			if (!tracking.woken) {
				tracking.woken = 1;
				MSG2(void, NSApp, "postEvent:atStart:", id, wakeevent(),
				    BOOL, NO);
			}
		}
	} else if (panel) {
		MSG1(void, panel, "orderOut:", id, 0);
		MSG(void, panel, "close");
	}
	if (panel)
		CFRelease(panel);
	MSG1(void, entries, "removeObject:", id, entry);
	CFRelease(entry);
}

/* NSWindow.frame of a status window can be stale; WindowServer owns its
 * real position. One query for exactly this window. */
static void
nativeframe(id entry)
{
	Entry *d = data(entry);
	long number = d->original ? MSG(long, d->original, "windowNumber") : 0;
	const void *value = (const void *)(uintptr_t)number;
	CFArrayRef ids, list;
	CFDictionaryRef info;
	CFBooleanRef onscreen;
	CGRect bounds;
	double primary;
	CFIndex i;

	d->native = CGRectZero;
	if (number <= 0)
		return;
	ids = CFArrayCreate(NULL, &value, 1, NULL);
	list = CGWindowListCreateDescriptionFromArray(ids);
	CFRelease(ids);
	if (!list)
		return;
	primary = CGRectGetMaxY(MSG(CGRect, MSG(id, screens(), "firstObject"),
	    "frame"));
	for (i = 0; i < CFArrayGetCount(list); i++) {
		info = CFArrayGetValueAtIndex(list, i);
		onscreen = CFDictionaryGetValue(info, kCGWindowIsOnscreen);
		if (!onscreen || !CFBooleanGetValue(onscreen) ||
		    !CGRectMakeWithDictionaryRepresentation(CFDictionaryGetValue(
		    info, kCGWindowBounds), &bounds))
			continue;
		d->native = CGRectMake(bounds.origin.x, primary - bounds.origin.y -
		    bounds.size.height, bounds.size.width, bounds.size.height);
	}
	CFRelease(list);
}

/* A source window takes its whole cell, its content centred in it. */
static void
placesource(id entry, CGRect frame, CGSize size)
{
	Entry *d = data(entry);
	id ownview = getter(itemof(entry), "view"), wrapper;
	CGFloat innerheight;
	CGRect inner, buttonframe;
	int own = flagor(ownview, "mak4OwnTrayView", 0);

	if (!CGRectEqualToRect(MSG(CGRect, d->host, "frame"), frame))
		MSG2(void, d->host, "setFrame:display:", CGRect, frame, BOOL, NO);
	/* Standard status buttons own their whole KDE slot; custom native
	 * view trees keep their measured height. */
	innerheight = d->button || own ? frame.size.height : size.height;
	inner = CGRectMake(round((frame.size.width - size.width) / 2),
	    round((frame.size.height - innerheight) / 2), size.width,
	    innerheight);
	if (!CGRectEqualToRect(MSG(CGRect, d->root, "frame"), inner))
		MSG1(void, d->root, "setFrame:", CGRect, inner);
	if (own && ownview != d->root) {
		wrapper = MSG(id, ownview, "superview");
		if (wrapper != d->root)
			MSG1(void, wrapper, "setFrame:", CGRect, CGRectMake(
			    (size.width - 22) / 2, 0, 22, innerheight));
		MSG1(void, ownview, "setFrame:", CGRect, CGRectMake(0, 0, 22,
		    innerheight));
	}
	/* Only a button that is the slot's direct child takes the full slot;
	 * a wrapped one keeps its own frame. */
	if (d->button) {
		buttonframe = MSG(id, d->button, "superview") == d->root ?
		    CGRectMake(0, 0, size.width, innerheight) : d->savedButtonFrame;
		if (!CGRectEqualToRect(MSG(CGRect, d->button, "frame"), buttonframe))
			MSG1(void, d->button, "setFrame:", CGRect, buttonframe);
	}
}

static void
postdistributed(const char *name, id object)
{
	MSG4(void, MSG(id, CLS("NSDistributedNotificationCenter"),
	    "defaultCenter"), "postNotificationName:object:userInfo:"
	    "deliverImmediately:", id, mak4_remote_channel(name), id, object, id,
	    0, BOOL, YES);
}

static void
announcewidth(CGFloat width)
{
	id message;
	kern_return_t result;

	if (width == announcedwidth)
		return;
	message = format("%d %.2f", (int)getpid(), (double)width);
	result = mak4_status_owner_message(pixeltransport, "status",
	    MSG(const char *, message, "UTF8String"));
	if (result == MACH_SEND_TIMED_OUT)
		return;
	announcedwidth = width;
	if (result != KERN_SUCCESS)
		postdistributed("org.mak4.panel.status", message);
}

static id
publishedframe(id entry, CGFloat x, CGFloat y, CGSize size, CGFloat cellh,
    CGFloat scale)
{
	Entry *d = data(entry);
	id surface = MSG(id, CLS("NSMutableDictionary"), "dictionary"), view;
	id applet, icon, label, item = itemof(entry);
	double position;

	mak4_put(surface, "window", MSG1(id, CLS("NSNumber"),
	    "numberWithUnsignedLongLong:", unsigned long long, itemidentity(entry)));
	mak4_put(surface, "sequence", MSG1(id, CLS("NSNumber"),
	    "numberWithUnsignedLongLong:", unsigned long long,
	    mak4_status_entry_sequence(entry)));
	mak4_put(surface, "port", mak4_remote_own_port());
	mak4_put(surface, "raster", mak4_boolean(d->raster));
	mak4_put(surface, "scale", mak4_number(scale));
	mak4_put(surface, "x", mak4_number(x - panelright));
	mak4_put(surface, "y", mak4_number(y - panely));
	mak4_put(surface, "width", mak4_number(size.width));
	mak4_put(surface, "height", mak4_number(cellh));
	mak4_put(surface, "length", mak4_number(d->applet || owntray(entry) ?
	    22 : size.width));
	if (d->scene) {
		if (d->applet) {
			mak4_put(surface, "applet", STR(d->applet));
			mak4_put(surface, "interactive", mak4_boolean(1));
			if (d->open && !strcmp(d->applet, "controlcenter"))
				mak4_put(surface, "icon", STR("arrow-up"));
		}
		view = mak4_status_scene_item(d->root);
		label = getter(view, "accessibilityLabel");
		mak4_put(surface, "axLabel", mak4_kind(label, "NSString") ?
		    label : d->scene);
		mak4_put(surface, "axEnabled", mak4_boolean(view != nil));
		mak4_put(surface, "position", mak4_number(-CGRectGetMaxX(MSG(CGRect,
		    d->original, "frame"))));
		return surface;
	}
	view = d->button ? d->button : d->root;
	MSG1(void, surface, "addEntriesFromDictionary:", id,
	    mak4_status_accessibility(view, item && MSG(id, item, "menu")));
	position = mak4_status_preferred_position(item);
	if (isfinite(position))
		mak4_put(surface, "position", mak4_number(position));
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
	IOSurfaceRef surface;
	IOSurfaceRef previous;
	int published = 0;
	id foreground = mak4_get(configuration, "text");

	if (mak4_count(foreground) == 3)
		mak4_status_render_appearance(d->root,
		    MSG(double, mak4_at(foreground, 0), "doubleValue"), MSG(double, mak4_at(foreground, 1), "doubleValue"),
		    MSG(double, mak4_at(foreground, 2), "doubleValue"));
	mak4_status_views_rendering(1);
	surface = mak4_status_render_cached(&d->canvas,
	    d->scene ? nil : d->root, d->button ? d->button : d->root,
	    frame.size.width, frame.size.height, scale, d->highlighted,
	    d->pixels);
	mak4_status_views_rendering(0);
	++pixelrenders;
	++d->renders;
	if (!surface) {
		++pixelfailures;
		return;
	}
	previous = d->pixels ? (IOSurfaceRef)CFRetain(d->pixels) : NULL;
	pixellastresult = pixeltransport ?
	    mak4_status_owner_publish(pixeltransport, itemidentity(entry), surface,
	    &d->pixels, &published) :
	    mak4_status_publish_pixels(MSG(const char *, mak4_remote_channel(
	    "org.mak4.panel.status-pixels"), "UTF8String"), &pixelhost,
	    itemidentity(entry), surface, &d->pixels, &published);
	if (pixellastresult == KERN_SUCCESS) {
		d->dirty = NO;
		if (published) {
			++pixelpublishes;
			++d->publishes;
			/* The receiver holds the replaced frame until it acks. */
			if (previous && previous != d->pixels) {
				if (d->released)
					CFRelease(d->released);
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
	if (previous)
		CFRelease(previous);
}

static id
rastersurface(id entry, CGFloat x, CGFloat y, CGSize size, CGFloat cellh)
{
	Entry *d = data(entry);
	CGSize cell = d->cell.width > 0 ? d->cell : CGSizeMake(size.width, cellh);
	CGRect frame = CGRectMake(0, 0, cell.width, cell.height);
	CGFloat scale = d->slotScale > 0 ? d->slotScale : MSG(CGFloat,
	    d->original, "backingScaleFactor");
	CGPoint origin;

	if (scale <= 0)
		scale = 1;
	if (d->scene) {
		if (d->dirty && d->pixelBound)
			renderframe(entry, frame, scale);
		return publishedframe(entry, x, y, size, cellh, scale);
	}
	/* A windowless button keeps the size its constraints give it and is
	 * drawn centred in the cell; a custom view keeps its width; an owned
	 * view is the whole cell. */
	if (d->button) {
		if (!CGSizeEqualToSize(d->rendered, frame.size)) {
			d->rendered = frame.size;
			d->dirty = YES;
		}
	} else if (mak4_status_content_place(d->root, size, cell, owntray(entry)))
		d->dirty = YES;
	/* Where the render centres the drawn view, as root coordinates in the
	 * cell. A parentless root keeps a zero origin. */
	origin = mak4_status_content_origin(d->root, d->button ? d->button :
	    d->root, cell, scale);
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

static id
sourcesurface(id entry, CGFloat x, CGFloat y, CGSize size, CGFloat cellh,
    unsigned long index)
{
	Entry *d = data(entry);
	id ownview = getter(itemof(entry), "view"), content, surface, layer;
	CGRect frame;
	CGFloat length;
	double position;
	uint32_t live, context;
	int placed = d->nativeInput && !empty(d->panelSlot);
	int own = flagor(ownview, "mak4OwnTrayView", 0);

	/* A placed source takes its whole host cell. */
	frame = placed ? d->panelSlot : CGRectMake(-20000 - (CGFloat)index * 1000,
	    -20000, size.width, cellh);
	if (!placed)
		frame.size = CGSizeMake(size.width, cellh);
	placesource(entry, frame, size);
	MSG1(void, d->host, "setAlphaValue:", CGFloat, 1);
	/* The live context keeps updating; only a new or hidden source needs
	 * one. NSWindowOcclusionStateVisible is 2. */
	layer = MSG(id, MSG(id, d->host, "contentView"), "layer");
	live = MSG(unsigned int, MSG1(id, MSG1(id, layer, "valueForKey:", id,
	    STR("context")), "valueForKey:", id, STR("contextId")),
	    "unsignedIntValue");
	if (!d->context || live != d->context || (!d->nativeInput &&
	    (!MSG(BOOL, d->host, "isVisible") ||
	    !(MSG(unsigned long, d->host, "occlusionState") & 2)))) {
		++sourcecontexts;
		d->context = mak4_remote_context(d->host);
	}
	context = d->context;
	if (d->nativeInput)
		MSG1(void, d->host, "setIgnoresMouseEvents:", BOOL, !d->slotVisible);
	/* The tray cell holds the item's content: its own view, or the wrapper
	 * AppKit sizes to its length. */
	content = own ? ownview : ownview ? ownview :
	    MSG(id, d->button, "superview") != d->root ?
	    MSG(id, d->button, "superview") : d->button;
	length = own ? 22 : content ? MSG(CGRect, content, "frame").size.width :
	    size.width;
	if (!context)
		return 0;
	surface = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(surface, "window", mak4_integer(MSG(long, d->host, "windowNumber")));
	mak4_put(surface, "context", mak4_integer(context));
	mak4_put(surface, "port", mak4_remote_own_port());
	mak4_put(surface, "x", mak4_number(x - panelright));
	mak4_put(surface, "y", mak4_number(y - panely));
	mak4_put(surface, "width", mak4_number(size.width));
	mak4_put(surface, "height", mak4_number(cellh));
	mak4_put(surface, "length", mak4_number(length));
	mak4_put(surface, "sequence", MSG1(id, CLS("NSNumber"),
	    "numberWithUnsignedLongLong:", unsigned long long,
	    mak4_status_entry_sequence(entry)));
	position = mak4_status_preferred_position(itemof(entry));
	if (isfinite(position))
		mak4_put(surface, "position", mak4_number(position));
	return surface;
}

static void
publishtray(id surfaces)
{
	id body = MSG(id, CLS("NSMutableDictionary"), "dictionary"), message;
	kern_return_t result;

	mak4_put(body, "pid", mak4_integer(getpid()));
	mak4_put(body, "surfaces", surfaces);
	message = mak4_remote_encode(body);
	if (publishedsurfaces && MSG1(BOOL, publishedsurfaces, "isEqual:", id,
	    message))
		return;
	result = mak4_status_owner_message(pixeltransport, "tray",
	    MSG(const char *, message, "UTF8String"));
	if (result == MACH_SEND_TIMED_OUT)
		return;
	mak4_assign(&publishedsurfaces, message);
	++traypublishes;
	if (result != KERN_SUCCESS)
		mak4_remote_publish("tray", message);
}

static void
panellayout(id *shown, size_t n)
{
	struct Mak4StatusOrder *order;
	struct TrayGridMetrics grid;
	struct mak4_space_target targets[64], active = {0};
	id surfaces = MSG(id, CLS("NSMutableArray"), "array"), surface, topology;
	CGFloat total = 0, x, y, cellh;
	CGSize size;
	size_t i, found;
	unsigned long index = 0;
	int owngrid, rasteronly;

	/* A windowless button's width is its wrapper's, which AppKit's
	 * constraints resolve on request. */
	for (i = 0; i < n; i++)
		if (data(shown[i])->raster && data(shown[i])->button)
			MSG(void, data(shown[i])->root, "layoutSubtreeIfNeeded");
	/* Apple's order from the clock (status-order.c). */
	if (n && (order = calloc(n, sizeof(*order)))) {
		for (i = 0; i < n; i++)
			order[i] = (struct Mak4StatusOrder){
			    mak4_status_preferred_position(itemof(shown[i])),
			    mak4_status_entry_sequence(shown[i]), i, shown[i]};
		mak4_status_order(order, n);
		for (i = 0; i < n; i++)
			shown[i] = order[i].value;
		free(order);
	}
	owngrid = n > 0;
	for (i = 0; i < n; i++)
		owngrid = owngrid && (owntray(shown[i]) || data(shown[i])->applet);
	grid = tray_grid_metrics((int)lround(panelheight), n);
	if (owngrid)
		total = grid.columns * grid.cellWidth;
	else
		for (i = 0; i < n; i++)
			total += (owntray(shown[i]) || data(shown[i])->applet) ?
			    grid.cellWidth :
			    MSG(CGRect, data(shown[i])->root, "frame").size.width;
	announcewidth(total);
	x = panelright;
	rasteronly = n > 0;
	for (i = 0; i < n; i++)
		rasteronly = rasteronly &&
		    (data(shown[i])->raster || data(shown[i])->scene);
	if (!rasteronly) {
		topology = mak4_native_managed_displays();
		found = mak4_space_targets(topology, targets, LEN(targets));
		for (i = 0; i < found && i < LEN(targets); i++)
			if (mak4_space_current(&targets[i], topology)) {
				active = targets[i];
				break;
			}
	}
	/* A destination-tagged layout must arrive before moving this live
	 * view; such a pass keeps the published surfaces. */
	if (panelright < 0)
		for (i = 0; i < n; i++) {
			MSG1(void, data(shown[i])->host, "orderOut:", id, 0);
			data(shown[i])->context = 0;
		}
	if (panelright < 0 || (!rasteronly && (!active.space ||
	    (panelspace && panelspace != active.parent))))
		return;
	for (i = 0; i < n; i++) {
		size = MSG(CGRect, data(shown[i])->root, "frame").size;
		if (owntray(shown[i]) || data(shown[i])->applet)
			size.width = grid.cellWidth;
		cellh = owngrid ? grid.cellHeight : panelheight;
		if (owngrid) {
			size.width = grid.cellWidth;
			x = panelright - (index / grid.rows + 1) * grid.cellWidth;
		} else
			x -= size.width;
		y = owngrid ? panely + panelheight -
		    (index % grid.rows + 1) * cellh : panely;
		++index;
		if (data(shown[i])->applet) {
			data(shown[i])->dirty = NO;
			surface = publishedframe(shown[i], x, y, size, cellh, 1);
		} else if (data(shown[i])->raster)
			surface = rastersurface(shown[i], x, y, size, cellh);
		else
			surface = sourcesurface(shown[i], x, y, size, cellh, index);
		if (surface)
			MSG1(void, surfaces, "addObject:", id, surface);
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
	id windows, names, name, copy, entry, window, root, replicas, clock;
	const char *identifier, *applet;
	Entry *d;
	unsigned long i, j;
	int found;

	scenesdirty = 0;
	windows = mak4_status_scene_windows();
	found = 0;
	for (i = mak4_count(inertclocks); i > 0; i--) {
		clock = mak4_at(inertclocks, i - 1);
		name = mak4_get(clock, "scene");
		if (!name)
			continue;
		replicas = MSG1(id, windows, "objectForKey:", id, name);
		if (!replicas) {
			restorescenereplicas(mak4_get(clock, "windows"));
			MSG1(void, inertclocks, "removeObjectAtIndex:",
			    unsigned long, i - 1);
			continue;
		}
		hostsceneclock(name, replicas);
		MSG1(void, windows, "removeObjectForKey:", id, name);
	}
	names = inertscenes ? MSG(id, inertscenes, "allKeys") : 0;
	for (i = 0; i < mak4_count(names); i++) {
		name = mak4_at(names, i);
		replicas = MSG1(id, windows, "objectForKey:", id, name);
		if (!replicas) {
			restorescenereplicas(MSG1(id, inertscenes,
			    "objectForKey:", id, name));
			MSG1(void, inertscenes, "removeObjectForKey:", id, name);
			continue;
		}
		hostinertscene(name, replicas);
		MSG1(void, windows, "removeObjectForKey:", id, name);
	}
	copy = MSG(id, entries, "copy");
	for (i = 0; i < mak4_count(copy); i++) {
		entry = mak4_at(copy, i);
		d = data(entry);
		if (!d->scene)
			continue;
		replicas = MSG1(id, windows, "objectForKey:", id, d->scene);
		if (!replicas) {
			unhost(entry);
			continue;
		}
		for (j = 0; j < mak4_count(d->replicas); j++) {
			window = mak4_at(d->replicas, j);
			if (!MSG1(BOOL, replicas, "containsObject:", id,
			    window))
				mak4_status_scene_restore_window(window);
		}
		mak4_assign(&d->replicas, replicas);
		retirescenereplicas(replicas);
		window = mak4_status_scene_representative(replicas);
		root = MSG(id, window, "contentView");
		mak4_assign(&d->original, window);
		mak4_assign(&d->root, root);
		if (d->raster)
			found = d->dirty = YES;
		MSG1(void, windows, "removeObjectForKey:", id, d->scene);
	}
	CFRelease(copy);
	names = MSG(id, windows, "allKeys");
	for (i = 0; i < mak4_count(names); i++) {
		name = mak4_at(names, i);
		identifier = text(name);
		replicas = MSG1(id, windows, "objectForKey:", id, name);
		if (!strcmp(identifier, "com.apple.menuextra.clock")) {
			hostsceneclock(name, replicas);
			continue;
		}
		applet = mak4_status_scene_applet(identifier);
		if (!applet && mak4_status_scene_builtin(identifier)) {
			hostinertscene(name, replicas);
			continue;
		}
		window = mak4_status_scene_representative(replicas);
		if (!window)
			continue;
		entry = mak4_status_entry_create();
		if (!entry)
			continue;
		d = data(entry);
		mak4_assign(&d->scene, name);
		mak4_assign(&d->replicas, replicas);
		mak4_assign(&d->original, window);
		mak4_assign(&d->root, MSG(id, window, "contentView"));
		d->identity = MSG(unsigned long long, window, "windowNumber");
		d->applet = applet;
		retirescenereplicas(replicas);
		if (!applet)
			found = d->raster = d->dirty = YES;
		MSG1(void, entries, "addObject:", id, entry);
	}
	if (!found)
		stopscenetimer();
	else if (!scenetimer) {
		scenetimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,
		    0, 0, dispatch_get_main_queue());
		if (scenetimer) {
			dispatch_group_enter(mak4_calls());
			dispatch_source_set_cancel_handler(scenetimer, ^{
				dispatch_group_leave(mak4_calls());
			});
			dispatch_source_set_event_handler(scenetimer, ^{
				scenesdirty = 1;
				schedulelayout();
			});
			dispatch_source_set_timer(scenetimer,
			    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC),
			    NSEC_PER_SEC, NSEC_PER_SEC / 4);
			dispatch_resume(scenetimer);
		}
	}
}

static void
layout(void)
{
	id copy, entry, item, window, *shown;
	size_t n = 0;
	unsigned long i;
	Entry *d;

	layoutpending = 0;
	if (!installed)
		return;
	mak4_status_lifecycle_sync(entries, &lifecyclecalls);
	++layouts;
	laying = 1;
	if (scenesdirty)
		syncscenes();
	copy = MSG(id, entries, "copy");
	shown = calloc(mak4_count(copy) + 1, sizeof(*shown));
	if (!shown)
		abort();
	for (i = 0; i < mak4_count(copy); i++) {
		entry = mak4_at(copy, i);
		d = data(entry);
		if (d->scene) {
			shown[n++] = entry;
			continue;
		}
		item = itemof(entry);
		/* Released by the app without removeStatusItem:; its window
		 * normally closes first. */
		if (!item) {
			unhost(entry);
			continue;
		}
		mak4_status_model_show(d->root, d->slotVisible);
		if (d->raster && !d->button && getter(item, "view") != d->root) {
			window = d->original ? (id)CFRetain(d->original) : 0;
			unhost(entry);
			if (window) {
				host(window);
				CFRelease(window);
			}
			schedulelayout();
			continue;
		}
		if (!MSG(BOOL, item, "isVisible")) {
			MSG1(void, d->host, "orderOut:", id, 0);
			continue;
		}
		shown[n++] = entry;
	}
	panellayout(shown, n);
	free(shown);
	CFRelease(copy);
	laying = 0;
}

/* Bursts of frame and move notifications collapse into one pass. */
static void
schedulelayout(void)
{
	unsigned long scheduled;

	if (!mak4_mainthread()) {
		dispatch_group_enter(mak4_calls());
		dispatch_async(dispatch_get_main_queue(), ^{
			schedulelayout();
			dispatch_group_leave(mak4_calls());
		});
		return;
	}
	if (layoutpending)
		return;
	layoutpending = 1;
	scheduled = generation;
	dispatch_group_enter(mak4_calls());
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
		if (scheduled == generation)
			layout();
		dispatch_group_leave(mak4_calls());
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

/* Process-wide retire slot. Selectors are uniqued across images, so every
 * build sees the same key. */
static const void *
retirekey(void)
{
	return sel_registerName("mak4MenubarStatusRetire");
}

static void retire(void);

/* A newer build retires this one through the slot. */
static void (^const retireblock)(void) = ^{
	retire();
};

static void
unhookall(int final)
{
	unhookmodules(final);
	unhookmodulekey(final);
	unhookmonitors();
	unhookpopups();
	mak4_status_views_unhook();
	mak4_status_registration_unhook();
	unhookbackgrounds();
	mak4_popup_material_remove();
	modulestate = "off";
}

struct Unhosting {
	id entry;
};

static void
unhostwork(void *context)
{
	unhost(((struct Unhosting *)context)->entry);
}

static void
removepairs(id *pairs)
{
	unsigned long i;

	for (i = 0; *pairs && i + 1 < mak4_count(*pairs); i += 2) {
		MSG1(void, mak4_at(*pairs, i), "removeObserver:", id, mak4_at(*pairs, i + 1));
		--observing;
	}
	mak4_assign(pairs, 0);
}

static void
clocksback(void)
{
	id clock, item, windows;
	unsigned long i;

	for (i = 0; i < mak4_count(inertclocks); i++) {
		clock = mak4_at(inertclocks, i);
		/* A detached clock gets a fresh window, registered as it wakes;
		 * otherwise its retired registration is installed again. */
		if ((item = mak4_get(clock, "item"))) {
			mak4_status_registration_restore(item);
			mak4_status_lifecycle_active(item);
		}
		if ((windows = mak4_get(clock, "windows")))
			restorescenereplicas(windows);
	}
	mak4_assign(&inertclocks, 0);
}

static int
restore(int keepcache)
{
	id copy, entry, empty;
	struct Unhosting u;
	unsigned long i;
	int restored = 1;

	if (!mak4_status_lifecycle_unhook())
		return 0;
	mak4_work_area_notifications_restore();
	++generation;
	installed = 0;
	layoutpending = 0;
	scenesdirty = 0;
	stopscenetimer();
	removepairs(&observers);
	/* An owner callback can raise while an item goes back; the others and
	 * every hook still must. */
	copy = entries ? MSG(id, entries, "copy") : 0;
	for (i = 0; i < mak4_count(copy); i++) {
		u.entry = entry = mak4_at(copy, i);
		if (mak4_try(unhostwork, &u)) {
			fprintf(stderr, "Status restoration failed\n");
			MSG1(void, entries, "removeObject:", id, entry);
			restored = 0;
		}
	}
	if (copy)
		CFRelease(copy);
	if (MACH_PORT_VALID(pixelhost))
		mach_port_deallocate(mach_task_self(), pixelhost);
	pixelhost = MACH_PORT_NULL;
	mak4_status_retry_cancel(&pixelretry);
	clocksback();
	inertscenesback();
	mak4_status_agent_restore();
	removepairs(&panelobservers);
	if (announcedwidth >= 0) {
		if (pixeltransport)
			mak4_status_owner_message(pixeltransport, "status",
			    MSG(const char *, format("%d -1", (int)getpid()),
			    "UTF8String"));
		else
			postdistributed("org.mak4.panel.status", format("%d -1",
			    (int)getpid()));
	}
	if (configuration) {
		empty = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		mak4_put(empty, "pid", mak4_integer(getpid()));
		mak4_put(empty, "surfaces", MSG(id, CLS("NSArray"), "array"));
		if (pixeltransport)
			mak4_status_owner_message(pixeltransport, "tray",
			    MSG(const char *, mak4_remote_encode(empty),
			    "UTF8String"));
		else
			mak4_remote_publish("tray", mak4_remote_encode(empty));
	}
	mak4_assign(&publishedsurfaces, 0);
	announcedwidth = -1;
	panelright = -1;
	mak4_assign(&entries, 0);
	mak4_assign(&rejected, 0);
	mak4_assign(&configuration, 0);
	skipped = 0;
	hostcustom = 0;
	unhookall(0);
	if (!keepcache) {
		mak4_status_owner_stop(pixeltransport);
		pixeltransport = NULL;
		mak4_panel_cache_clear();
	}
	if (objc_getAssociatedObject(NSApp, retirekey()) == (id)retireblock)
		objc_setAssociatedObject(NSApp, retirekey(), 0,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	return restored;
}

static void
observe(id center, id name, id object, void (^callback)(id))
{
	id token = MSG4(id, center,
	    "addObserverForName:object:queue:usingBlock:", id, name, id, object,
	    id, 0, void (^)(id), callback);

	if (!observers)
		observers = MSG(id, MSG(id, CLS("NSMutableArray"), "alloc"), "init");
	MSG1(void, observers, "addObject:", id, center);
	MSG1(void, observers, "addObject:", id, token);
	++observing;
}

static void
watchpanel(const char *name, void (^callback)(id))
{
	id center = MSG(id, CLS("NSDistributedNotificationCenter"),
	    "defaultCenter"), token;

	token = MSG4(id, center, "addObserverForName:object:queue:usingBlock:",
	    id, mak4_remote_channel(name), id, 0, id, MSG(id,
	    CLS("NSOperationQueue"), "mainQueue"), void (^)(id), callback);
	if (!panelobservers)
		panelobservers = MSG(id, MSG(id, CLS("NSMutableArray"), "alloc"),
		    "init");
	MSG1(void, panelobservers, "addObject:", id, center);
	MSG1(void, panelobservers, "addObject:", id, token);
	++observing;
}

extern id NSWindowDidChangeOcclusionStateNotification;
extern id NSApplicationDidChangeScreenParametersNotification;
extern id NSWorkspaceActiveSpaceDidChangeNotification;

/* New items arrive as public window events (Darwin 23): DidResize while
 * AppKit creates and sizes the window, then DidChangeOcclusionState and
 * DidMove once WindowServer places it. Adoption waits for the run loop,
 * outside AppKit's item setup. */
static void
observenewitems(void)
{
	id names[3] = {NSWindowDidChangeOcclusionStateNotification,
	    NSWindowDidMoveNotification, NSWindowDidResizeNotification};
	unsigned long installation = generation;
	int i;

	if (!objc_getClass("NSStatusBarWindow"))
		return;
	observe(MSG(id, CLS("NSNotificationCenter"), "defaultCenter"),
	    NSWindowWillCloseNotification, 0, ^(id note) {
		if (installed && installation == generation)
			expanderopen(MSG1(id, modules, "objectForKey:", id,
			    MSG(id, note, "object")), NO);
	});
	for (i = 0; i < 3; i++)
		observe(MSG(id, CLS("NSNotificationCenter"), "defaultCenter"),
		    names[i], 0, ^(id note) {
			id window = MSG(id, note, "object"), held;
			Class type = objc_getClass("NSStatusBarWindow");

			if (!installed || installation != generation)
				return;
			if (MSG1(BOOL, window, "isKindOfClass:", Class,
			    modulehook.type) && !MSG(BOOL, window, "isVisible"))
				expanderopen(MSG1(id, modules, "objectForKey:", id,
				    window), NO);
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
			CFRunLoopPerformBlock(CFRunLoopGetMain(),
			    kCFRunLoopCommonModes, ^{
				if (installed && installation == generation)
					adoptwindow(held);
				CFRelease(held);
				dispatch_group_leave(mak4_calls());
			});
			CFRunLoopWakeUp(CFRunLoopGetMain());
		});
}

static id
joined(id list)
{
	return list ? MSG1(id, list, "componentsJoinedByString:", id, STR(",")) :
	    STR("");
}

static const char *
text(id string)
{
	return string ? MSG(const char *, string, "UTF8String") : "";
}

/* The status line; owned C string. */
static char *
statusline(void)
{
	id raster = MSG(id, CLS("NSMutableString"), "string"), frames, entry;
	id name, item;
	unsigned long i, rasters = 0, bound = 0, capable = 0, retireditems = 0;
	unsigned long inputs = 0, visible = 0, inert = 0, retiredclocks = 0;
	unsigned long lifecycleitems = 0;
	Entry *d;
	char *result;

	frames = MSG(id, CLS("NSMutableString"), "string");
	for (i = 0; i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		d = data(entry);
		item = itemof(entry);
		if (d->retired)
			++retireditems;
		if (d->lifecycle)
			++lifecycleitems;
		if (d->raster) {
			++rasters;
			name = item ? MSG(id, item, "autosaveName") : 0;
			MSG1(void, raster, "appendString:", id, format(" %s:%lu/%lu%s",
			    name && MSG(unsigned long, name, "length") ? text(name) :
			    text(format("%llu", (unsigned long long)itemidentity(entry))),
			    d->renders, d->publishes, d->panelDrawn ? "=panel" :
			    d->dirty ? "*" : ""));
		}
		if (d->pixelBound)
			++bound;
		if (flagor(d->root, "mak4WindowlessTrayView", 0))
			++capable;
		if (d->nativeInput) {
			++inputs;
			if (d->slotVisible && !MSG(BOOL, d->host, "ignoresMouseEvents"))
				++visible;
			MSG1(void, frames, "appendString:", id, format(" %ld=%s",
			    MSG(long, d->host, "windowNumber"),
			    text(NSStringFromRect(MSG(CGRect, d->host,
			    "frame")))));
		}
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
	    "bounded=%lu, sourceContexts=%lu, trayPublishes=%lu, observers=%lu, "
	    "lifecycleItems=%lu, lifecycleError=%s, recentEvents=%s.\n", installed ? "PASS:" : "ERROR:",
	    installed ? "on" : "off", mak4_count(entries), customs, rasters,
	    text(raster), retireditems, displayrequests, rastermarks,
	    pixelrenders, pixelpublishes, pixelunchanged, pixelfailures,
	    pixelrecycled, installed, bound, capable, installed ? restrictedowner() : 0,
	    (double)announcedwidth, pixeltransport != NULL, (int)pixellastresult,
	    inputs, visible, text(frames), inert, retiredclocks,
	    llround(panelright), (unsigned long long)panelspace, skipped,
	    autoadopted, layouts, hostpresses, moduleplacements,
	    text(joined(recentpresses)), presents, unsupported, drags,
	    keptclasses, modulestate, bounded, sourcecontexts, traypublishes,
	    observing, lifecycleitems, mak4_status_lifecycle_error(), text(joined(recentevents))) < 0)
		return NULL;
	return result;
}

/* The host's "PID RIGHT Y THICKNESS VISIBLE [SPACE OVERVIEW]" for this
 * owner: through its control port once the host knows it, by distributed
 * notification before. */
static void
applypanellayout(id object)
{
	id parts;
	unsigned long n;

	if (!mak4_kind(object, "NSString"))
		return;
	parts = MSG1(id, object, "componentsSeparatedByString:", id, STR(" "));
	n = mak4_count(parts);
	if (!installed || (n != 5 && n != 7) || MSG(int, mak4_at(parts, 0),
	    "intValue") != getpid())
		return;
	panelright = MSG(double, mak4_at(parts, 1), "doubleValue");
	panely = MSG(double, mak4_at(parts, 2), "doubleValue");
	panelheight = MSG(double, mak4_at(parts, 3), "doubleValue");
	panelvisible = MSG(BOOL, mak4_at(parts, 4), "boolValue");
	panelspace = n == 7 ? MSG(long long, mak4_at(parts, 5), "longLongValue") : 0;
	paneloverview = n == 7 ? MSG(BOOL, mak4_at(parts, 6), "boolValue") : 0;
	schedulelayout();
}

/* A windowless button never gets mouseDown: NSControl would track the press
 * in a loop waiting for this process's own release, which goes to the panel
 * instead. The press is judged as the button's cell would: Icon.active
 * while held, the action on the events its sendActionOn: mask names. */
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
		if (!d->hovered)
			d->pressedButton = 0;
		setactive(entry, d->hovered || d->open || d->pressedButton);
		return;
	}
	if (type == 22) {
		MSG1(void, button, "scrollWheel:", id, event);
		return;
	}
	if (!MSG(BOOL, button, "isEnabled"))
		return;
	which = type == LEFTDOWN || type == LEFTUP ? 1 : 2;
	down = type == LEFTDOWN || type == RIGHTDOWN;
	/* -[NSControl sendActionOn:] returns the mask it replaces. */
	mask = MSG1(long, button, "sendActionOn:", unsigned long long,
	    MASK(LEFTUP));
	MSG1(long, button, "sendActionOn:", unsigned long long, mask);
	if (down)
		d->pressedButton = which;
	else if (d->pressedButton == which)
		d->pressedButton = 0;
	else
		return;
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

	if (!hex || !*hex || !strcmp(hex, "-"))
		return STR("");
	n = strlen(hex);
	if (n % 2 != 0 || n / 2 > 64)
		return STR("");
	for (i = 0; i < n / 2; i++) {
		if (sscanf(hex + i * 2, "%2x", &byte) != 1)
			return STR("");
		out[i] = (unsigned char)byte;
	}
	out[n / 2] = 0;
	return MSG1(id, CLS("NSString"), "stringWithUTF8String:",
	    const char *, (const char *)out) ?: STR("");
}

static id
makeevent(id entry, const struct mak4_status_input *in)
{
	long window = MSG(long, data(entry)->original, "windowNumber");
	unsigned long flags = in->hasflags ? in->flags :
	    MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
	long clicks = in->clicks > 0 ? in->clicks : 1;
	CGEventRef scroll;
	id event, chars;

	switch (in->type) {
	case LEFTDOWN:
	case LEFTUP:
	case RIGHTDOWN:
	case RIGHTUP:
	case OTHERDOWN:
	case OTHERUP:
	case LEFTDRAGGED:
	case RIGHTDRAGGED:
	case OTHERDRAGGED:
	case MOVED:
		return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
		    double, long, id, long, long, float))objc_msgSend)(
		    CLS("NSEvent"), sel_registerName("mouseEventWithType:location:"
		    "modifierFlags:timestamp:windowNumber:context:eventNumber:"
		    "clickCount:pressure:"), in->type, in->point, flags,
		    in->time, window, 0, in->button, clicks,
		    in->type == LEFTDOWN || in->type == RIGHTDOWN ||
		    in->type == OTHERDOWN ? 1.0f : 0.0f);
	case ENTERED:
	case EXITED:
		return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
		    double, long, id, long, long, void *))objc_msgSend)(
		    CLS("NSEvent"), sel_registerName("enterExitEventWithType:"
		    "location:modifierFlags:timestamp:windowNumber:context:"
		    "eventNumber:trackingNumber:userData:"), in->type,
		    in->point, flags, in->time, window, 0, 0, 0, NULL);
	case SCROLLWHEEL:
		if (!(scroll = CGEventCreateScrollWheelEvent(NULL,
		    kCGScrollEventUnitLine, 2, 0, 0)))
			return 0;
		CGEventSetDoubleValueField(scroll,
		    kCGScrollWheelEventFixedPtDeltaAxis1, in->deltaY);
		CGEventSetDoubleValueField(scroll,
		    kCGScrollWheelEventFixedPtDeltaAxis2, in->deltaX);
		event = MSG1(id, CLS("NSEvent"), "eventWithCGEvent:",
		    CGEventRef, scroll);
		CFRelease(scroll);
		return event;
	case KEYDOWN:
	case KEYUP:
	case FLAGSCHANGED:
		chars = decodehex(in->charshex);
		return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
		    double, long, id, id, id, BOOL, unsigned short))objc_msgSend)(
		    CLS("NSEvent"), sel_registerName("keyEventWithType:location:"
		    "modifierFlags:timestamp:windowNumber:context:characters:"
		    "charactersIgnoringModifiers:isARepeat:keyCode:"),
		    in->type, in->point, flags, in->time, window, 0, chars,
		    chars, NO, (unsigned short)in->keycode);
	}
	return 0;
}

/* Input on a raster item's panel slot, in the root view's points with the
 * panel event's time, delivered as the item's window would: presses, drags,
 * moves and scrolling to the view under the point, crossings to the root. */
static void
deliverinput(id entry, struct mak4_status_input in)
{
	Entry *d = data(entry);
	id root = d->root, view, event, previous;
	double x, y;
	long window;

	in.point.x -= d->drawnOrigin.x;	/* cell to root */
	in.point.y -= d->drawnOrigin.y;
	if (!isfinite(in.point.x) || !isfinite(in.point.y))
		return;
	view = mak4_status_model_hit(root, in.point.x, in.point.y);
	x = in.point.x;
	y = in.point.y;
	if (!mak4_status_model_input(root, &x, &y))
		return;
	in.point = CGPointMake(x, y);
	window = MSG(long, d->original, "windowNumber");
	if (mak4_status_navigate(root, in.type, in.keycode, in.flags, window,
	    ^(id event) { mak4_hosted_current_event(event); }))
		return;
	if (!(event = makeevent(entry, &in)))
		return;
	if (in.type == LEFTDOWN || in.type == RIGHTDOWN ||
	    in.type == OTHERDOWN) {
		++hostpresses;
		objc_storeWeak(&pressedentry, entry);
		trace(format("raster-down/w%ld/t%.3f/%s", window, in.time,
		    view ? object_getClassName(view) : "nil"));
	}
	previous = MSG(id, NSApp, "currentEvent");
	if (previous)
		CFRetain(previous);
	mak4_hosted_current_event(event);
	/* An item with a menu opens it on a press, as a source-window item
	 * does (proxymousedown). */
	if ((in.type == LEFTDOWN || in.type == RIGHTDOWN) && present(entry, 0))
		;
	else if (d->button && (in.type == LEFTDOWN || in.type == LEFTUP ||
	    in.type == RIGHTDOWN || in.type == RIGHTUP ||
	    in.type == ENTERED || in.type == EXITED))
		buttoninput(entry, in.type, event);
	else
		switch (in.type) {
		case LEFTDOWN:
			MSG1(void, view, "mouseDown:", id, event);
			break;
		case LEFTUP:
			MSG1(void, view, "mouseUp:", id, event);
			break;
		case LEFTDRAGGED:
			MSG1(void, view, "mouseDragged:", id, event);
			break;
		case MOVED:
			MSG1(void, view, "mouseMoved:", id, event);
			break;
		case RIGHTDOWN:
			MSG1(void, view, "rightMouseDown:", id, event);
			break;
		case RIGHTUP:
			MSG1(void, view, "rightMouseUp:", id, event);
			break;
		case RIGHTDRAGGED:
			MSG1(void, view, "rightMouseDragged:", id, event);
			break;
		case OTHERDOWN:
			MSG1(void, view, "otherMouseDown:", id, event);
			break;
		case OTHERUP:
			MSG1(void, view, "otherMouseUp:", id, event);
			break;
		case OTHERDRAGGED:
			MSG1(void, view, "otherMouseDragged:", id, event);
			break;
		case ENTERED:
			MSG1(void, root, "mouseEntered:", id, event);
			break;
		case EXITED:
			MSG1(void, root, "mouseExited:", id, event);
			break;
		case KEYDOWN:
			MSG1(void, view, "keyDown:", id, event);
			break;
		case KEYUP:
			MSG1(void, view, "keyUp:", id, event);
			break;
		case FLAGSCHANGED:
			MSG1(void, view, "flagsChanged:", id, event);
			break;
		default:
			MSG1(void, view, "scrollWheel:", id, event);
		}
	mak4_hosted_current_event(previous);
	if (previous)
		CFRelease(previous);
}

CGRect NSRectFromString(id string);
CGSize NSSizeFromString(id string);

static void
cancelinput(id entry)
{
	Entry *d = data(entry);

	d->pressedButton = 0;
	d->hovered = NO;
	if (weakget(&pressedentry) == entry)
		objc_storeWeak(&pressedentry, 0);
	setactive(entry, d->open);
}

static void
setpopup(Entry *d, id placement)
{
	id popup = mak4_get(placement, "popup");

	d->popupEdge = mak4_kind(popup, "NSNumber") ? mak4_double(popup) : NAN;
	d->popupSpacing = mak4_double(mak4_get(placement, "popupSpacing"));
}

static void
placeraster(id entry, id frames)
{
	Entry *d = data(entry);
	id frame, cellvalue;
	CGFloat scale;
	CGSize cell;
	unsigned long i;

	d->slotVisible = NO;
	for (i = 0; i < mak4_count(frames); i++) {
		frame = mak4_at(frames, i);
		if (MSG(unsigned long long, mak4_get(frame, "window"),
		    "unsignedLongLongValue") != itemidentity(entry))
			continue;
		scale = mak4_double(mak4_get(frame, "scale"));
		if (isfinite(scale) && scale > 0 && scale != d->slotScale) {
			d->slotScale = scale;
			d->dirty = YES;
		}
		/* A host without cells leaves the owner's own sizes. */
		cellvalue = mak4_get(frame, "cell");
		cell = mak4_kind(cellvalue, "NSString") ? NSSizeFromString(cellvalue) :
		    CGSizeZero;
		if (isfinite(cell.width) && isfinite(cell.height) &&
		    cell.width > 0 && cell.height > 0 &&
		    !CGSizeEqualToSize(cell, d->cell)) {
			d->cell = cell;
			d->dirty = YES;
		}
		d->pixelBound = d->raster;
		d->slotVisible = MSG(BOOL, mak4_get(frame, "visible"), "boolValue");
		setslot(entry, NSRectFromString(mak4_get(frame, "frame")));
		setpopup(d, frame);
		if (!d->scene)
			setpaneldrawn(entry, MSG(BOOL, mak4_get(frame, "drawn"),
			    "boolValue"));
		break;
	}
	if (!d->slotVisible)
		cancelinput(entry);
	if (!d->scene)
		mak4_status_model_show(d->root, d->slotVisible);
	if (d->dirty)
		schedulelayout();
}

static void
placesourceentry(id entry, id frames)
{
	Entry *d = data(entry);
	id placement = 0, frame, ownview;
	unsigned long i;
	int own;

	d->nativeInput = YES;
	mak4_hosted_panel_input(d->host, YES);
	MSG1(void, d->host, "_setOcclusionStateIsVisible:", BOOL, YES);
	for (i = 0; i < mak4_count(frames); i++) {
		frame = mak4_at(frames, i);
		if (MSG(long, mak4_get(frame, "window"), "integerValue") ==
		    MSG(long, d->host, "windowNumber")) {
			placement = frame;
			break;
		}
	}
	d->slotVisible = placement && MSG(BOOL, mak4_get(placement, "visible"),
	    "boolValue");
	setpopup(d, placement);
	if (placement) {
		setslot(entry, NSRectFromString(mak4_get(placement, "frame")));
		ownview = getter(itemof(entry), "view");
		own = flagor(ownview, "mak4OwnTrayView", 0);
		placesource(entry, d->panelSlot, own ? d->panelSlot.size :
		    MSG(CGRect, d->root, "frame").size);
	}
	/* A source without a slot (hidden panel, other display) is off
	 * screen. */
	MSG1(void, d->host, "setIgnoresMouseEvents:", BOOL, !d->slotVisible);
	if (!d->slotVisible) {
		if (MSG(BOOL, d->host, "isVisible"))
			MSG1(void, d->host, "orderOut:", id, 0);
	} else if (!MSG(BOOL, d->host, "isVisible"))
		MSG(void, d->host, "orderFrontRegardless");
}

/* The host's slot for each item, from the control port or, for an owner
 * without one, a notification. */
static void
applysourcelayout(id frames)
{
	unsigned long i;
	id copy, entry;

	if (!installed)
		return;
	copy = MSG(id, entries, "copy");
	for (i = 0; i < mak4_count(copy); i++) {
		entry = mak4_at(copy, i);
		if (data(entry)->raster || data(entry)->scene)
			placeraster(entry, frames);
		else
			placesourceentry(entry, frames);
	}
	CFRelease(copy);
}

static void
resetpixels(int unbind)
{
	unsigned long i;
	Entry *d;

	for (i = 0; i < mak4_count(entries); i++) {
		d = data(mak4_at(entries, i));
		if (!d->raster)
			continue;
		if (d->pixels) {
			CFRelease(d->pixels);
			d->pixels = NULL;
		}
		/* A restarted receiver acknowledges nothing it held before. */
		if (d->released) {
			CFRelease(d->released);
			d->released = NULL;
		}
		d->dirty = YES;
		if (unbind)
			d->pixelBound = NO;
	}
}

static void
republish(void)
{
	announcedwidth = -1;
	mak4_assign(&publishedsurfaces, 0);
	schedulelayout();
}

const char *mak4_menubar_status_call(const char *command,
    const char *argument);

static void
transportcall(const char *verb, const char *argument)
{
	mak4_menubar_status_call(verb, argument);
}

static int
pressscene(id entry, int secondary)
{
	Entry *d = data(entry);

	++hostpresses;
	objc_storeWeak(&pressedentry, entry);
	if (!mak4_status_scene_press(d->root, secondary)) {
		if (weakget(&pressedentry) == entry)
			objc_storeWeak(&pressedentry, 0);
		return 0;
	}
	return 1;
}

static const char *
remoteax(const char *argument)
{
	id parts = mak4_status_accessibility_request(argument), copy, entry;
	id view, item, held;
	const char *reply = "ERROR: no accessible status item.\n";
	unsigned long i;

	if (!parts)
		return "ERROR: malformed accessibility action.\n";
	if (!installed)
		return reply;
	copy = MSG(id, entries, "copy");
	for (i = 0; i < mak4_count(copy); i++) {
		entry = mak4_at(copy, i);
		item = itemof(entry);
		if ((!data(entry)->raster && !data(entry)->scene) ||
		    !slotshown(entry) || !MSG1(BOOL, format("%llu",
		    (unsigned long long)itemidentity(entry)), "isEqual:", id,
		    mak4_at(parts, 0)))
			continue;
		if (data(entry)->scene) {
			if (mak4_count(parts) == 1 && pressscene(entry, 0))
				reply = "PASS: accessibility press delivered.\n";
			break;
		}
		if (!item || !MSG(BOOL, item, "isVisible"))
			continue;
		view = data(entry)->button ? data(entry)->button : data(entry)->root;
		reply = "ERROR: accessibility action unavailable.\n";
		objc_storeWeak(&pressedentry, entry);
		held = entry;
		if (mak4_status_accessibility_request_context(view,
		    MSG(id, item, "menu") != 0, parts, MSG(long,
		    data(entry)->original, "windowNumber"), ^(id event) {
			mak4_hosted_current_event(event);
		}, ^BOOL {
			return present(held, 0);
		}))
			reply = "PASS: accessibility press delivered.\n";
		break;
	}
	CFRelease(copy);
	return reply;
}

/* "IDENTITY SURFACE": the host no longer holds that published frame, the
 * IOSurface ID of a frame since replaced, so it can be written again. */
static const char *
releasedpixels(const char *argument)
{
	unsigned long long identity, surface;
	unsigned long i;
	id entry;
	Entry *d;

	if (sscanf(argument, "%llu %llu", &identity, &surface) != 2)
		return "ERROR: malformed remote-pixels-released.\n";
	for (i = 0; installed && i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		d = data(entry);
		if (!d->raster || itemidentity(entry) != identity || !d->released ||
		    IOSurfaceGetID(d->released) != surface)
			continue;
		mak4_status_canvas_recycle(&d->canvas, d->released);
		CFRelease(d->released);
		d->released = NULL;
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

	if (!d->slotVisible)
		return "ERROR: status item is not visible.\n";
	switch (in->type) {
	case LEFTDOWN:
	case RIGHTDOWN:
		d->pressedButton = in->type == LEFTDOWN ? 1 : 2;
		break;
	case LEFTUP:
	case RIGHTUP:
		button = in->type == LEFTUP ? 1 : 2;
		d->pressedButton = 0;
		if (button == previous && CGRectContainsPoint(cell, in->point) &&
		    !pressscene(entry, button == 2))
			return "ERROR: scene action unavailable.\n";
		break;
	}
	return "PASS: scene input delivered.\n";
}

/* "WINDOW TYPE X Y TIMESTAMP DELTAY [DELTAX CLICKS BUTTON FLAGS KEYCODE CHARS]" */
static const char *
remoteinput(const char *argument)
{
	id entry, item;
	unsigned long i;
	struct mak4_status_input in;

	if (!mak4_status_input_parse(argument, &in))
		return "ERROR: malformed remote-input.\n";
	for (i = 0; installed && i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		if ((!data(entry)->raster && !data(entry)->scene) ||
		    itemidentity(entry) != in.identity)
			continue;
		if (data(entry)->scene)
			return sceneinput(entry, &in);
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
	unsigned long i;
	id entry;
	Entry *d;

	for (i = 0; installed && i < mak4_count(entries); i++) {
		entry = mak4_at(entries, i);
		d = data(entry);
		if (!d->raster || (!all && itemidentity(entry) != identity))
			continue;
		if (d->pixels) {
			CFRelease(d->pixels);
			d->pixels = NULL;
		}
		d->dirty = YES;
		republish();
		if (!all)
			break;
	}
	return "PASS: rejected status frame scheduled for publication.\n";
}

static void
sharedproxies(void)
{
	/* Shared so a build can recognise and repair proxies an earlier build
	 * left behind. */
	const void *key = sel_registerName("mak4MenubarStatusProxies");
	id shared;

	if (proxies)
		return;
	if (!(shared = objc_getAssociatedObject(NSApp, key))) {
		shared = MSG(id, CLS("NSMutableSet"), "set");
		objc_setAssociatedObject(NSApp, key, shared,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	mak4_assign(&proxies, shared);
}

static void
watchhost(void)
{
	if (!pixeltransport) {
		watchpanel("org.mak4.panel.status-layout", ^(id note) {
			if (!pixeltransport)
				applypanellayout(MSG(id, note, "object"));
		});
		/* An owner without a control port hears its slots here
		 * (panel-host.mm postSourceLayouts). */
		watchpanel("org.mak4.panel.source-layout", ^(id note) {
			id object = MSG(id, note, "object"), layout;

			if (pixeltransport || !mak4_kind(object, "NSString"))
				return;
			layout = mak4_remote_decode(object);
			if (mak4_kind(layout, "NSDictionary") && MSG1(BOOL,
			    mak4_get(layout, "port"), "isEqual:", id,
			    mak4_remote_own_port()) && mak4_kind(mak4_get(layout, "frames"),
			    "NSArray"))
				applysourcelayout(mak4_get(layout, "frames"));
		});
	}
	/* A (re)started panel host asks every owner for its width again. */
	watchpanel("org.mak4.panel.status-request", ^(id note) {
		(void)note;
		if (!installed)
			return;
		if (MACH_PORT_VALID(pixelhost))
			mach_port_deallocate(mach_task_self(), pixelhost);
		pixelhost = MACH_PORT_NULL;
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
	id file, parsed, first, background, value;

	file = MSG1(id, STR(path ? path : ""), "stringByAppendingPathComponent:",
	    id, STR("bar.json"));
	parsed = mak4_surface_read(file, 0);
	if ((error = mak4_surface_validate_owner(parsed, 0)))
		return error;
	live = (void (^)(void))objc_getAssociatedObject(NSApp, retirekey());
	if (live && live != retireblock)
		live();
	if (live && live != retireblock && objc_getAssociatedObject(NSApp,
	    retirekey()) == (id)live)
		return "ERROR: previous status runtime could not restore its "
		    "items.\n";
	if (!restore(1))
		return "ERROR: native status restoration failed.\n";
	panel = mak4_surface_config(parsed);
	if (!mak4_work_area_notifications(
	    panel.location == MAK4_PANEL_LOCATION_TOP ? panel.thickness : 0))
		return "ERROR: native notification work area unavailable.\n";
	mak4_assign(&configuration, parsed);
	mak4_assign(&entries, MSG(id, CLS("NSMutableArray"), "array"));
	sharedproxies();
	if ((first = MSG(id, screens(), "firstObject")))
		height = mak4_surface_for(parsed, MSG(CGRect, first, "frame"),
		    mak4_native_fullscreen(mak4_screen_display(first)),
		    1).thickness;
	hostcustom = MSG(BOOL, mak4_get(parsed, "customViews"), "boolValue");
	value = mak4_get(parsed, "windowlessButtons");
	hostbuttons = value ? MSG(BOOL, value, "boolValue") : 1;
	panelright = -1;
	announcedwidth = -1;
	panelvisible = 0;
	panelspace = 0;
	paneloverview = 0;
	watchhost();
	hookmonitors();
	hookpopups();
	mak4_status_views_hook(&rastercalls);
	mak4_status_registration_hook();
	hookbackgrounds();
	/* Popups over KWin's blur take the panel's body: the theme
	 * background at Oxygen's 70%. */
	background = mak4_get(parsed, "background");
	if (mak4_kind(background, "NSArray") && mak4_count(background) == 3)
		mak4_popup_material_install(mak4_double(mak4_at(background, 0)),
		    mak4_double(mak4_at(background, 1)), mak4_double(mak4_at(background, 2)), 0.7);
	if (hostcustom && hookmodules()) {
		hookmodulekey(objc_getClass(moduleclassname));
		modulestate = "on";
		mak4_assign(&modules, MSG(id, CLS("NSMapTable"),
		    "weakToWeakObjectsMapTable"));
		mak4_assign(&moduleanchors, MSG(id, CLS("NSMapTable"),
		    "weakToStrongObjectsMapTable"));
	} else if (hostcustom)
		modulestate = "unavailable";
	installed = 1;
	if (hostbuttons && !restrictedowner())
		mak4_status_lifecycle_hook(schedulelayout, hostcustom);
	objc_setAssociatedObject(NSApp, retirekey(), (id)retireblock,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	observe(MSG(id, CLS("NSNotificationCenter"), "defaultCenter"),
	    NSApplicationDidChangeScreenParametersNotification, 0, ^(id note) {
		(void)note;
		if (installed) {
			scenesdirty = 1;
			schedulelayout();
		}
	});
	observe(MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	    "notificationCenter"), NSWorkspaceActiveSpaceDidChangeNotification,
	    0, ^(id note) {
		(void)note;
		if (installed) {
			scenesdirty = 1;
			schedulelayout();
		}
	});
	mak4_assign(&rejected, MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"));
	observenewitems();
	mak4_status_agent_retire();
	adopt();
	layout();
	return NULL;
}

struct Call {
	const char *command, *argument, *reply;
	char *owned;
};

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
			if (control)
				CFRelease(control);
			control = mak4_menu_control_listen(
			    (const void *)&mak4_menubar_status_call,
			    mak4_menubar_status_call);
		}
	}
	if (!strncmp(command, "remote-", 7) &&
	    strcmp(command, "remote-capability") && pixeltransport &&
	    !mak4_status_owner_receiving(pixeltransport))
		c->reply = "ERROR: direct status session requires its control "
		    "capability.\n";
	else if (!strcmp(command, "remote-transport-retry")) {
		if (installed)
			schedulelayout();
		c->reply = "PASS: owner publication retry scheduled.\n";
	} else if (!strcmp(command, "remote-pixels-retry") ||
	    !strcmp(command, "remote-pixels-retry-all"))
		c->reply = retrypixels(command, argument);
	else if (!strcmp(command, "remote-capability")) {
		if (!mak4_status_owner_replace(&pixeltransport, argument,
		    text(mak4_remote_own_port()), ^(const char *verb,
		    const char *value) {
			transportcall(verb, value);
		}))
			c->reply = "ERROR: status capability handshake failed.\n";
		else {
			mak4_status_retry_cancel(&pixelretry);
			resetpixels(1);
			if (installed)
				republish();
			c->reply = "PASS: status pixel and control capabilities "
			    "bound.\n";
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
		if (!mak4_kind(frames, "NSArray"))
			c->reply = "ERROR: malformed source layout.\n";
		else {
			applysourcelayout(frames);
			c->reply = "PASS: source layout applied.\n";
		}
	} else if (!strcmp(command, "inspect"))
		c->reply = c->owned = inventory();
	else if (!strcmp(command, "restore")) {
		c->reply = restore(0) ? "PASS: status preview removed; native "
		    "status items restored.\n" : "ERROR: native status restoration "
		    "failed; windowless items retained.\n";
		retire();
	} else if (!strcmp(command, "refresh")) {
		if (!installed)
			c->reply = "ERROR: status preview off.\n";
		else {
			adopt();
			layout();
			c->reply = c->owned = statusline();
		}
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

	if (mak4_mainthread())
		answer(&c);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &c, answer);
	reply = mak4_command_reply("status", c.reply ? c.reply :
	    "ERROR: status runtime returned no reply.\n");
	free(c.owned);
	return reply;
}

/* Disposes this build's proxy classes; zero while one is still in use. */
static int
disposeproxies(void)
{
	char prefix[128];
	id all, type;
	unsigned long i;
	size_t n;

	if (keptclasses)
		return 0;
	if (!proxies)
		return 1;
	n = (size_t)snprintf(prefix, sizeof(prefix), "%s_",
	    TEXT(MAK4_STATUS_CLASS));
	all = MSG(id, proxies, "allObjects");
	for (i = 0; i < mak4_count(all); i++) {
		type = mak4_at(all, i);
		if (strncmp(class_getName((Class)type), prefix, n))
			continue;
		MSG1(void, proxies, "removeObject:", id, type);
		objc_disposeClassPair((Class)type);
	}
	mak4_assign(&proxies, 0);
	return 1;
}

/*
 * The image's last changes before it unloads, on the main queue: nothing may
 * point into it. It stays while the runtime is on again, a popup tracks, a
 * wrapped global monitor or a wrapped module hook can still call it, or
 * objects of its classes live on.
 */
static int
ready(void)
{
	if (installed || tracking.depth || wrappers || dragmonitor)
		return 0;
	unhookall(1);
	if (modulehook.hooked || modulekeyhook.hooked || popuphook.method ||
	    monitorhook.method || backgroundhook.method ||
	    !mak4_native_events_remove())
		return 0;
	if (!mak4_status_entry_clear() || !mak4_status_slot_clear() ||
	    !mak4_hosted_panel_clear() || !mak4_status_views_clear() ||
	    !mak4_status_agent_ready() || !disposeproxies())
		return 0;
	mak4_status_lifecycle_clear();
	mak4_assign(&observers, 0);
	mak4_assign(&recentpresses, 0);
	mak4_assign(&recentevents, 0);
	return 1;
}

/* Off for good: unload once its calls drain. */
static void
retire(void)
{
	if (installed && !restore(0))
		return;
	mak4_unload_later((const void *)&mak4_menubar_status_call, control,
	    mak4_calls(), ready, &pending);
}

__attribute__((constructor)) static void
listen(void)
{
	control = mak4_menu_control_listen((const void *)&listen,
	    mak4_menubar_status_call);
}
