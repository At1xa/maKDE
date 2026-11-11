/*
 * The Global Menu runtime in an application with a menu bar. The panel host
 * draws each Space's titles (panel-host.mm) from what this publishes; every
 * Space target is a windowless source (menu-sources.c) whose view keeps the
 * model and opens the menus at the slot the host pushes. A press on a drawn
 * title comes back as remote-open.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../objc.h"
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "command-reply.h"
#include "menu-accessibility.h"
#include "menu-control.h"
#include "menu-input.h"
#include "menu-model.h"
#include "menu-session.h"
#include "menu-sources.h"
#include "menu-view.h"
#include "native-events.h"
#include "native-titles.h"
#include "panel-geometry.h"
#include "panel-image.h"
#include "popup-anchor.h"
#include "popup-hold.h"
#include "popup-menu.h"
#include "remote.h"
#include "spaces.h"
#include "surface.h"
#include "work-area.h"
#include "../panel/applet-hover.h"

#define TARGETS 64
#define KEY 48
#define REPLY 2048

extern id NSApp, NSMallocException, NSInternalInconsistencyException;
extern id NSWindowDidEnterFullScreenNotification;
extern id NSWindowDidExitFullScreenNotification;
extern id NSApplicationDidBecomeActiveNotification;
extern id NSApplicationDidResignActiveNotification;
extern id NSApplicationDidChangeScreenParametersNotification;
extern id NSWorkspaceActiveSpaceDidChangeNotification;
extern id NSMenuDidAddItemNotification, NSMenuDidRemoveItemNotification;
extern id NSMenuDidChangeItemNotification;
CGRect NSRectFromString(id string);

static struct mak4_menu_sources sources;
static id views;		/* one windowless view per source, owned */
static char spacekey[TARGETS * KEY];
static CFMutableArrayRef observers; /* center, token, center, token... */
static id configuration, font, foreground, model, published;
static CGFloat height, start;
static int installed, flushpending, overview;
static unsigned long rebuilds, lines, observing, attributed;
/* 1 while an unload is scheduled, 2 once committed (unload.h). */
static int pending;
static CFMessagePortRef control;
/* A panel press's timeline (systemUptime, as the press event's timestamp):
 * delivered when its queued open starts, prepared when the menu is handed
 * to AppKit. */
static struct {
	double pressed, delivered, deliveryms, preparems, totalms, maxms;
	unsigned long opens;
} timing = {-1, 0, -1, -1, -1, 0, 0};

const char *mak4_menubar_bar_call(const char *command, const char *argument);
static void publish(int retiring);
static void schedule(void);
static void layout(void);
static void restore(int keepcache);

static void
assign(id *field, id value)
{
	if (value)
		CFRetain(value);
	if (*field)
		CFRelease(*field);
	*field = value;
}

static void
fail(const char *reason)
{
	MSG(void, MSG3(id, CLS("NSException"),
	    "exceptionWithName:reason:userInfo:", id,
	    NSInternalInconsistencyException, id, STR(reason), id, 0), "raise");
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

static int
kind(id object, const char *name)
{
	return object && MSG1(BOOL, object, "isKindOfClass:", id, CLS(name));
}

static id
get(id dictionary, const char *key)
{
	return MSG1(id, dictionary, "objectForKey:", id, STR(key));
}

static void
put(id dictionary, const char *key, id value)
{
	MSG2(void, dictionary, "setObject:forKey:", id, value, id, STR(key));
}

static id
number(double value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, value);
}

static id
integer(long value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithLong:", long, value);
}

static double
uptime(void)
{
	return MSG(double, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	    "systemUptime");
}

static int
active(void)
{
	return MSG(BOOL, NSApp, "isActive");
}

static void
retiretitles(int on)
{
	if (!on)
		mak4_native_titles_restore();
	else if (!mak4_native_titles_start())
		fail("Native title producer retirement unavailable; integrated "
		    "replacement cannot start.");
}

static struct Mak4MenuView *
data(id view)
{
	return mak4_menu_view_data(view);
}

static const struct Mak4MenuEntry *
entryat(id view, long index)
{
	if (!view || !data(view)->entries || index < 0)
		return NULL;
	return mak4_menu_model_entry(data(view)->entries, (unsigned long)index);
}

/* A remote view's slot on the host's panel; empty when not shown. */
static CGRect
hostedframe(id view)
{
	const struct mak4_menu_source *source = view && data(view)->remote ?
	    mak4_menu_sources_find(&sources, data(view)->source) : NULL;

	return source ? source->slot : CGRectZero;
}

static CGFloat
popupedge(id view)
{
	const struct mak4_menu_source *source = view && data(view)->remote ?
	    mak4_menu_sources_find(&sources, data(view)->source) : NULL;

	return source ? source->popup : NAN;
}

static id
axlabel(id view, long index)
{
	const struct Mak4MenuEntry *entry = entryat(view, index);

	return entry ? entry->title : 0;
}

static int
axenabled(id view, long index)
{
	const struct Mak4MenuEntry *entry = entryat(view, index);

	return entry && MSG(BOOL, entry->item, "isEnabled");
}

static int
axselected(id view, long index)
{
	return mak4_menu_session_selected(view, index);
}

/* Sources are windowless: they belong to every Space the host shows. */
static int
axactive(id view)
{
	(void)view;
	return 1;
}

static int
axgeometry(id view, long index, struct Mak4MenuAXGeometry *geometry)
{
	const struct Mak4MenuEntry *entry = entryat(view, index);

	if (!entry)
		return 0;
	geometry->rect = entry->rect;
	geometry->remote = data(view)->remote;
	geometry->slot = hostedframe(view);
	return 1;
}

static void
axopen(id view, long index)
{
	MSG1(void, view, "openIndex:", long, index);
}

static int
axcancel(id view, long index)
{
	if (!axselected(view, index) || !mak4_menu_session.menu)
		return 0;
	mak4_menu_session_cancel(1);
	return 1;
}

static const struct Mak4MenuAXCalls axcalls = {
	axlabel, axenabled, axselected, axactive, axgeometry, axopen, axcancel
};

static void track(id view, long index);
static void
sessionpublish(void)
{
	publish(0);
}

static const struct Mak4MenuSessionCalls sessioncalls = {
	track, sessionpublish, mak4_native_events_cancel
};

static void
viewobserver(int delta)
{
	observing += delta;
}

static void
noclock(CGContextRef context, CGRect bounds, CGRect dirty)
{
	(void)context;
	(void)bounds;
	(void)dirty;
}

static void
viewpress(id view, long index, double timestamp)
{
	mak4_menu_session_press(view, index, timestamp, &sessioncalls);
}

static void
viewopen(id view, long index)
{
	mak4_menu_session_open(view, index, &sessioncalls);
}

static const struct Mak4MenuViewCalls viewcalls = {
	schedule, viewobserver, noclock, axselected, axactive, hostedframe,
	viewpress, viewopen
};

static void
readinput(struct Mak4MenuInput *state)
{
	state->panels = 0;
	state->views = views;
	state->model = model;
	state->sources = &sources;
	state->integrated = 1;
	state->height = height;
}

static CGFloat
menuend(void)
{
	return mak4_menu_model_end(model, start);
}

/* Runs while an exception unwinds too (-fexceptions), as @finally did. */
static void
presented(int *on)
{
	if (!*on)
		return;
	mak4_native_events_remove();
	mak4_menu_session_presentation_end();
}

static void
releasing(id *object)
{
	if (*object)
		CFRelease(*object);
}

static void
popup(id view, CGRect rect, id source)
{
	id snapshot, shown, menu, window;
	CGRect screen, slot;
	CGPoint anchor;
	CGFloat padding, edge;
	double now;
	int top, remote = data(view)->remote;
	int on __attribute__((cleanup(presented))) = 0;

	MSG(void, source, "update");
	snapshot = MSG(id, source, "copy");
	shown = mak4_popup_menu_create(source, snapshot);
	CFRelease(snapshot);
	if (!shown)
		fail("Cannot create popup menu");
	menu = mak4_popup_menu_display(shown);
	mak4_menu_session_present(shown, source, menu);
	MSG(void, menu, "update");
	/* The location is the content frame's top-left; offset by the padding
	 * so the window edge, not the first item, meets the bar. menu.size is
	 * the padded window size. */
	screen = data(view)->screenFrame;
	window = MSG(id, view, "window");
	if (screen.size.width <= 0 || screen.size.height <= 0) {
		id s = window ? MSG(id, window, "screen") : 0;

		screen = MSG(CGRect, s ? s : MSG(id, CLS("NSScreen"), "mainScreen"),
		    "frame");
	}
	padding = mak4_popup_menu_top_padding(menu);
	slot = hostedframe(view);
	edge = popupedge(view);
	top = CGRectGetMidY(remote ? slot : MSG(CGRect, window, "frame")) >=
	    CGRectGetMidY(screen);
	anchor = CGPointMake(CGRectGetMinX(rect), CGRectGetMinY(rect) - padding);
	if (!top)
		anchor.y = CGRectGetMaxY(rect) + MSG(CGSize, menu, "size").height -
		    padding;
	if (remote) {
		anchor.x += slot.origin.x;
		anchor.y += slot.origin.y;
		if (!isnan(edge))
			anchor = mak4_popup_menu_location(menu, anchor.x, edge, top);
	}
	mak4_menu_input_configure(readinput);
	mak4_native_events_install(&mak4_menu_input_events);
	on = 1;
	if (timing.pressed >= 0) {
		now = uptime();
		timing.deliveryms = (timing.delivered - timing.pressed) * 1000;
		timing.preparems = (now - timing.delivered) * 1000;
		timing.totalms = (now - timing.pressed) * 1000;
		if (timing.totalms > timing.maxms)
			timing.maxms = timing.totalms;
		timing.opens++;
		timing.pressed = -1;
	}
	MSG3(BOOL, menu, "popUpMenuPositioningItem:atLocation:inView:", id, 0,
	    CGPoint, anchor, id, remote ? 0 : view);
}

/* Leaves the image's call group, exceptions included. */
static void
leave(int *entered)
{
	if (*entered)
		dispatch_group_leave(mak4_calls());
}

static void
track(id view, long index)
{
	/* A nested tracking loop runs main-queue work, an unload step
	 * included: the group holds it back until tracking returns. */
	int entered __attribute__((cleanup(leave))) = 0;
	/* Held locally: opening a dynamic menu can rebuild entries. */
	id held __attribute__((cleanup(releasing))) = 0;
	const struct Mak4MenuEntry *entry;
	id item, source, menu;
	CGRect rect;
	long position;

	dispatch_group_enter(mak4_calls());
	entered = 1;
	held = data(view)->entries ? (id)CFRetain(data(view)->entries) : 0;
	entry = held ? mak4_menu_model_entry(held, (unsigned long)index) : NULL;
	if (!entry || (!data(view)->remote && !MSG(id, view, "window")))
		return;
	item = entry->item;
	rect = entry->rect;
	MSG(void, MSG(id, NSApp, "mainMenu"), "update");
	if (!MSG(BOOL, item, "isEnabled"))
		return;
	MSG1(void, view, "setHovered:", long, index);
	MSG1(void, view, "setNeedsDisplayInRect:", CGRect, rect);
	if ((source = MSG(id, item, "submenu")))
		popup(view, rect, source);
	else if ((menu = MSG(id, item, "menu"))) {
		/* Through NSMenu, so action observers still fire. */
		position = MSG1(long, menu, "indexOfItem:", id, item);
		if (position >= 0)
			MSG1(void, menu, "performActionForItemAtIndex:", long,
			    position);
	}
}

static unsigned long
length(id string)
{
	return string ? MSG(unsigned long, string, "length") : 0;
}

/* A menu item's title source: its attributed title, the application name
 * for the application menu, or its title. */
static id
titlesource(id item, int first)
{
	id attributed = MSG(id, item, "attributedTitle"), title, name;

	if (length(attributed))
		return attributed;
	title = MSG(id, item, "title");
	if (first && MSG(id, item, "submenu")) {
		name = MSG(id, MSG(id, CLS("NSRunningApplication"),
		    "currentApplication"), "localizedName");
		if (name)
			return name;
	}
	return title ? title : STR("");
}

/* The app's own menus; the Apple menu is out of scope. */
static id
represented(void)
{
	id items = MSG(id, MSG(id, NSApp, "mainMenu"), "itemArray");

	return items ? items : MSG(id, CLS("NSArray"), "array");
}

static int
current(void)
{
	id items, item, application;
	unsigned long i, n = 0;
	const struct Mak4MenuEntry *entry;

	if (!model)
		return 0;
	items = represented();
	application = MSG(id, MSG(id, MSG(id, NSApp, "mainMenu"), "itemArray"),
	    "firstObject");
	for (i = 0; i < count(items); i++) {
		item = at(items, i);
		if (MSG(BOOL, item, "isHidden"))
			continue;
		entry = mak4_menu_model_entry(model, n);
		if (!entry || entry->item != item || !MSG1(BOOL, entry->source,
		    "isEqual:", id, titlesource(item, item == application)))
			return 0;
		n++;
	}
	return n == mak4_menu_model_count(model);
}

static void
build(void)
{
	id prepared;
	unsigned long i;

	prepared = mak4_menu_model_create(represented(), titlesource, font,
	    foreground, mak4_applet_hover_foreground(foreground), start, height);
	if (!prepared)
		fail("Cannot build menu model");
	for (i = 0; i < mak4_menu_model_count(prepared); i++)
		if (kind(mak4_menu_model_entry(prepared, i)->source,
		    "NSAttributedString"))
			attributed++;
	lines += mak4_menu_model_count(prepared);
	rebuilds++;
	assign(&model, prepared);
}

static void
announce(int retiring)
{
	CFStringRef object;

	publish(retiring);
	object = CFStringCreateWithFormat(NULL, NULL, CFSTR("%d %.2f"),
	    (int)getpid(), retiring ? -1.0 : (double)menuend());
	if (!object)
		return;
	mak4_remote_announce((id)object);
	CFRelease(object);
}

static id
titles(void)
{
	id result = MSG(id, CLS("NSMutableArray"), "array"), title;
	const struct Mak4MenuEntry *entry;
	unsigned long i;

	for (i = 0; i < mak4_menu_model_count(model); i++) {
		entry = mak4_menu_model_entry(model, i);
		title = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		put(title, "title", entry->title ? entry->title : STR(""));
		put(title, "x", number(CGRectGetMinX(entry->rect)));
		put(title, "width", number(entry->rect.size.width));
		put(title, "enabled", MSG1(id, CLS("NSNumber"), "numberWithBool:",
		    BOOL, MSG(BOOL, entry->item, "isEnabled")));
		MSG1(void, result, "addObject:", id, title);
	}
	return result;
}

/* The panel draws each Space's titles from these entries (panel-host.mm). */
static void
publish(int retiring)
{
	const struct mak4_menu_source *source;
	id list = MSG(id, CLS("NSMutableArray"), "array"), surface, view, body;
	id shown, message;
	CGRect slot;
	unsigned long i;
	double width = ceil(menuend());

	shown = retiring || !model ? MSG(id, CLS("NSArray"), "array") : titles();
	for (i = 0; !retiring && i < count(views); i++) {
		view = at(views, i);
		if (!(source = mak4_menu_sources_find(&sources, data(view)->source)))
			continue;
		slot = hostedframe(view);
		surface = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		put(surface, "window", integer(source->id));
		put(surface, "port", mak4_remote_own_port());
		put(surface, "target", STR(source->key));
		put(surface, "width", number(width > 1 ? width : 1));
		put(surface, "height", number(slot.size.width <= 0 ||
		    slot.size.height <= 0 ? MSG(CGRect, view, "frame").size.height :
		    slot.size.height));
		put(surface, "inset", number(start));
		put(surface, "titles", shown);
		put(surface, "open", integer(mak4_menu_session.view == view ?
		    mak4_menu_session.index : -1));
		MSG1(void, list, "addObject:", id, surface);
	}
	body = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	put(body, "pid", integer(getpid()));
	put(body, "end", number(retiring ? -1 : menuend()));
	put(body, "surfaces", list);
	message = mak4_remote_encode(body);
	if (published && MSG1(BOOL, published, "isEqual:", id, message))
		return;
	assign(&published, message);
	mak4_remote_publish("menu", message);
}

static void
adoptall(void)
{
	unsigned long i;

	for (i = 0; i < count(views); i++)
		MSG1(void, at(views, i), "adopt:", id, model);
}

static void
flush(void)
{
	int rebuilt;

	flushpending = 0;
	if (!installed)
		return;
	rebuilt = !current();
	if (rebuilt)
		build();
	adoptall();
	if (rebuilt) {
		publish(0);
		if (active())
			announce(0);
	}
	/* A rebuilt menu bar may bring new views. */
	retiretitles(1);
}

/* Apps that rebuild menus post one notification per item; collapse them
 * into one pass. */
static void
schedule(void)
{
	if (!MSG(BOOL, CLS("NSThread"), "isMainThread")) {
		dispatch_group_enter(mak4_calls());
		dispatch_async(dispatch_get_main_queue(), ^{
			schedule();
			dispatch_group_leave(mak4_calls());
		});
		return;
	}
	if (flushpending)
		return;
	flushpending = 1;
	dispatch_group_enter(mak4_calls());
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
		flush();
		dispatch_group_leave(mak4_calls());
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static size_t
targets(struct mak4_space_target *found, char *signature)
{
	char key[KEY];
	size_t n, i;

	n = mak4_space_targets(0, found, TARGETS);
	if (n > TARGETS)
		n = TARGETS;
	*signature = 0;
	for (i = 0; i < n; i++) {
		mak4_space_key(&found[i], key);
		strcat(signature, key);
		strcat(signature, ";");
	}
	return n;
}

static void
visibility(int on)
{
	struct mak4_space_target found[TARGETS];
	char signature[sizeof(spacekey)];

	if (targets(found, signature) && strcmp(signature, spacekey)) {
		layout();
		return;
	}
	if (on) {
		retiretitles(1);
		announce(0);
	}
}

/* A source's open menu closes; -openIndex: releases the view once tracking
 * returns. */
static void
dispose(id view)
{
	MSG(void, view, "detach");
	mak4_menu_session_dispose(view, 0);
}

static struct mak4_surface
surfacefor(CGRect screen, int fullscreen)
{
	return mak4_surface_for(configuration, screen, fullscreen, 1);
}

/* One windowless view per Space target, keyed through menu-sources.c so the
 * host's slots and source ids survive a relayout. */
static void
layoutsources(const struct mak4_space_target *found, size_t n)
{
	const char *names[TARGETS];
	char keys[TARGETS][KEY];
	CGRect screens[TARGETS];
	const struct mak4_menu_source *source;
	struct mak4_surface surface;
	id previous, view, candidate;
	unsigned long i, k;
	double width = ceil(menuend());

	for (i = 0; i < n; i++) {
		mak4_space_key(&found[i], keys[i]);
		names[i] = keys[i];
		screens[i] = found[i].frame;
	}
	/* In the owner app: on allocation failure the previous sources stay. */
	if (mak4_menu_sources_sync(&sources, names, screens, n) < 0)
		return;
	previous = views ? views : MSG(id, CLS("NSMutableArray"), "array");
	CFRetain(previous);
	assign(&views, MSG(id, CLS("NSMutableArray"), "array"));
	for (i = 0; i < sources.n; i++) {
		source = &sources.v[i];
		surface = surfacefor(found[i].frame, found[i].fullscreen);
		view = 0;
		for (k = 0; k < count(previous); k++) {
			candidate = at(previous, k);
			if (data(candidate)->source == source->id) {
				view = candidate;
				break;
			}
		}
		if (view) {
			CFRetain(view);
			MSG1(void, previous, "removeObjectIdenticalTo:", id, view);
			MSG(id, view, "autorelease");
		} else {
			view = mak4_menu_view_create(CGRectZero, &viewcalls, &axcalls);
			if (!view)
				fail("Cannot create menu view");
			data(view)->remote = YES;
			data(view)->source = source->id;
		}
		MSG1(void, view, "setFrame:", CGRect, CGRectMake(0, 0,
		    width > 1 ? width : 1, surface.frame.size.height));
		data(view)->screenFrame = source->screen;
		MSG1(void, view, "adopt:", id, model);
		MSG1(void, views, "addObject:", id, view);
	}
	for (k = 0; k < count(previous); k++)
		dispose(at(previous, k));
	CFRelease(previous);
}

static void
layout(void)
{
	struct mak4_space_target found[TARGETS];
	struct mak4_surface s;
	id first, name, chosen = 0, text;
	CGFloat size = 14;
	size_t n;

	n = targets(found, spacekey);
	/* Plasma's applet area starts at the content inset, the same on every
	 * display. */
	first = MSG(id, MSG(id, CLS("NSScreen"), "screens"), "firstObject");
	if (first) {
		s = surfacefor(MSG(CGRect, first, "frame"),
		    mak4_native_fullscreen(mak4_screen_display(first)));
		height = s.thickness;
		start = CGRectGetMinX(s.content) - CGRectGetMinX(s.frame);
	}
	if ((text = get(configuration, "fontSize")))
		size = MSG(double, text, "doubleValue");
	size = size < 8 ? 8 : size > 32 ? 32 : size;
	if ((name = get(configuration, "font")))
		chosen = MSG2(id, CLS("NSFont"), "fontWithName:size:", id, name,
		    CGFloat, size);
	if (!chosen)
		chosen = MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat,
		    size);
	assign(&font, chosen);
	assign(&foreground, mak4_surface_color(get(configuration, "text"),
	    MSG(id, CLS("NSColor"), "whiteColor")));
	build();
	layoutsources(found, n);
	visibility(active());
}

/* Process-wide retire slot. Selectors are uniqued across images, so every
 * build sees the same key. */
static const void *
retirekey(void)
{
	return sel_registerName("mak4MenubarBarRetire");
}

static void retire(void);

/* A newer build retires this one through the slot. */
static void (^const retireblock)(void) = ^{
	retire();
};

static void
unobserve(void)
{
	CFIndex i, n;

	if (!observers)
		return;
	n = CFArrayGetCount(observers);
	for (i = 0; i + 1 < n; i += 2)
		MSG1(void, (id)CFArrayGetValueAtIndex(observers, i),
		    "removeObserver:", id, (id)CFArrayGetValueAtIndex(observers,
		    i + 1));
	observing -= (unsigned long)(n / 2);
	CFRelease(observers);
	observers = NULL;
}

static void
restore(int keepcache)
{
	unsigned long i;

	mak4_popup_hold_remove();
	if (installed)
		announce(1);
	mak4_work_area_reserve(0);
	retiretitles(0);
	installed = 0;
	mak4_native_events_remove();
	unobserve();
	for (i = 0; i < count(views); i++)
		dispose(at(views, i));
	assign(&views, 0);
	mak4_menu_sources_free(&sources);
	spacekey[0] = 0;
	assign(&configuration, 0);
	assign(&model, 0);
	assign(&font, 0);
	assign(&foreground, 0);
	overview = 0;
	if (!keepcache)
		mak4_panel_cache_clear();
	if (objc_getAssociatedObject(NSApp, retirekey()) == (id)retireblock)
		objc_setAssociatedObject(NSApp, retirekey(), 0,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

/*
 * The image's last changes before it unloads, on the main queue: nothing
 * may point into it. It stays while the runtime is on again, a menu is
 * open, or objects of its classes live on.
 */
static int
ready(void)
{
	if (installed || mak4_menu_session.view)
		return 0;
	return mak4_popup_hold_remove() && mak4_native_events_remove() &&
	    mak4_menu_view_clear() && mak4_menu_ax_clear() &&
	    mak4_menu_model_clear() && mak4_popup_menu_clear();
}

/* Off for good: restore the owner, then unload once its calls drain. */
static void
retire(void)
{
	restore(0);
	mak4_unload_later((const void *)&mak4_menubar_bar_call, control,
	    mak4_calls(), ready, &pending);
}

static void
observe(id center, id name, id object, void (^callback)(id))
{
	id token;

	token = MSG4(id, center, "addObserverForName:object:queue:usingBlock:",
	    id, name, id, object, id, MSG(id, CLS("NSOperationQueue"),
	    "mainQueue"), void (^)(id), ^(id note) {
		if (installed)
			callback(note);
	});
	CFArrayAppendValue(observers, center);
	CFArrayAppendValue(observers, token);
	observing++;
}

static id
local(void)
{
	return MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
}

static id
workspace(void)
{
	return MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	    "notificationCenter");
}

static id
distributed(void)
{
	return MSG(id, CLS("NSDistributedNotificationCenter"), "defaultCenter");
}

static int
equal(id object, const char *text)
{
	return object && MSG1(BOOL, object, "isEqual:", id, STR(text));
}

static void
watch(void)
{
	id names[3] = {NSMenuDidAddItemNotification,
	    NSMenuDidRemoveItemNotification, NSMenuDidChangeItemNotification};
	int i;

	observers = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	observe(local(), NSWindowDidEnterFullScreenNotification, 0, ^(id note) {
		(void)note;
		if (active())
			visibility(1);
	});
	observe(local(), NSWindowDidExitFullScreenNotification, 0, ^(id note) {
		(void)note;
		if (active())
			visibility(1);
	});
	observe(local(), NSApplicationDidBecomeActiveNotification, 0,
	    ^(id note) {
		(void)note;
		visibility(1);
	});
	observe(local(), NSApplicationDidResignActiveNotification, 0,
	    ^(id note) {
		(void)note;
		visibility(0);
	});
	observe(local(), NSApplicationDidChangeScreenParametersNotification, 0,
	    ^(id note) {
		(void)note;
		layout();
		retiretitles(1);
	});
	observe(workspace(), NSWorkspaceActiveSpaceDidChangeNotification, 0,
	    ^(id note) {
		(void)note;
		retiretitles(1);
		visibility(active());
	});
	observe(distributed(), STR("org.mak4.panel.menu-request"), 0,
	    ^(id note) {
		(void)note;
		assign(&published, 0);
		publish(0);
		if (active())
			visibility(1);
	});
	observe(distributed(), STR("org.mak4.panel.overview"), 0, ^(id note) {
		id object = MSG(id, note, "object");

		if (!equal(object, "0") && !equal(object, "1"))
			return;
		overview = equal(object, "1");
		if (overview)
			mak4_menu_session_cancel(0);
	});
	for (i = 0; i < 3; i++)
		observe(local(), names[i], 0, ^(id note) {
			if (MSG(id, note, "object") == MSG(id, NSApp, "mainMenu"))
				schedule();
		});
}

/* Everything a menu surface checks before changing any view. */
static const char *
validate(id config)
{
	const char *error;
	id assets, owner, value;
	double m[4];

	if (!kind(config, "NSDictionary"))
		return "ERROR: missing or invalid bar.json.\n";
	if ((value = get(config, "font")) && !kind(value, "NSString"))
		return "ERROR: invalid font.\n";
	if ((error = mak4_surface_validate(config)))
		return error;
	assets = get(config, "panelAssets");
	owner = get(config, "backgroundOwner");
	if (assets && (!kind(assets, "NSString") || !length(assets)))
		return "ERROR: invalid panelAssets.\n";
	if (owner && (!kind(owner, "NSString") || !length(owner)))
		return "ERROR: invalid backgroundOwner.\n";
	if (assets && !mak4_panel_margins(MSG(const char *, assets,
	    "UTF8String"), equal(get(config, "location"), "bottom") ? "bottom" :
	    "top", m))
		return "ERROR: Oxygen panel: unreadable panel assets.\n";
	if (!MSG(BOOL, get(config, "integrated"), "boolValue"))
		return "ERROR: the Global Menu runs only in an integrated panel.\n";
	return NULL;
}

static const char *
set(const char *path)
{
	struct mak4_panel_config panel;
	const char *error;
	void (^live)(void);
	id file, bytes, parsed;

	file = MSG1(id, STR(path ? path : ""), "stringByAppendingPathComponent:",
	    id, STR("bar.json"));
	bytes = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, file);
	parsed = bytes ? MSG3(id, CLS("NSJSONSerialization"),
	    "JSONObjectWithData:options:error:", id, bytes, unsigned long, 0,
	    id *, NULL) : 0;
	if ((error = validate(parsed)))
		return error;
	live = (void (^)(void))objc_getAssociatedObject(NSApp, retirekey());
	if (live && live != retireblock)
		live();
	if (!mak4_native_titles_admitted(1))
		return "ERROR: native title producer retirement unavailable; "
		    "integrated replacement not applied.\n";
	restore(1);
	if (!mak4_native_titles_start())
		return "ERROR: native title producer retirement unavailable; "
		    "native titles left intact.\n";
	assign(&configuration, parsed);
	installed = 1;
	/* Windows keep clear of the panel's thickness, as under a Plasma
	 * panel. */
	panel = mak4_surface_config(parsed);
	mak4_work_area_reserve(panel.location == MAK4_PANEL_LOCATION_TOP ?
	    panel.thickness : 0);
	objc_setAssociatedObject(NSApp, retirekey(), (id)retireblock,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	watch();
	retiretitles(1);
	layout();
	return NULL;
}

static id
sourceview(uint32_t id)
{
	unsigned long i;

	for (i = 0; i < count(views); i++)
		if (data(at(views, i))->source == id)
			return at(views, i);
	return 0;
}

/* A press on a title the panel draws ("WINDOW INDEX TIMESTAMP"), judged
 * like mouseDown: tracking may already have acted on the same press, which
 * opened or closed a menu after the press's timestamp. The same title closes
 * its open menu, another opens through openIndex. */
static const char *
remoteopen(const char *argument)
{
	long long source;
	long index;
	double pressed;
	id view;

	const char *second, *third;

	if (!(second = strchr(argument, ' ')) ||
	    !(third = strchr(second + 1, ' ')) || strchr(third + 1, ' '))
		return "ERROR: malformed remote-open.\n";
	source = strtoll(argument, NULL, 10);
	index = strtol(second + 1, NULL, 10);
	pressed = strtod(third + 1, NULL);
	view = installed && source > 0 && source <= UINT32_MAX ?
	    sourceview((uint32_t)source) : 0;
	if (!view)
		return "ERROR: no such menu source.\n";
	CFRetain(view);
	dispatch_group_enter(mak4_calls());
	mak4_menu_defer(^{
		struct Mak4MenuSession *s = &mak4_menu_session;

		if (s->view && pressed < s->openedAt) {
		} else if (mak4_menu_session_closed(view, index, pressed)) {
		} else if (s->view == view && s->index == index)
			mak4_menu_session_cancel(1);
		else {
			timing.pressed = pressed;
			timing.delivered = uptime();
			MSG1(void, view, "openIndex:", long, index);
		}
		CFRelease(view);
		dispatch_group_leave(mak4_calls());
	});
	return "PASS: menu opening.\n";
}

/* The slot of each source the host shows ([{window, frame}], screen
 * points); a source not listed has no slot to anchor its popups. */
static const char *
remotelayout(const char *argument)
{
	id frames = mak4_remote_decode(STR(argument)), frame, window, rect, edge;
	long long source;
	unsigned long i;

	if (!kind(frames, "NSArray"))
		return "ERROR: malformed source layout.\n";
	if (!installed)
		return "PASS: source layout applied.\n";
	mak4_menu_sources_unplace(&sources);
	for (i = 0; i < count(frames); i++) {
		frame = at(frames, i);
		if (!kind(frame, "NSDictionary"))
			continue;
		window = get(frame, "window");
		rect = get(frame, "frame");
		edge = get(frame, "popup");
		if (!kind(window, "NSNumber") || !kind(rect, "NSString"))
			continue;
		source = MSG(long long, window, "longLongValue");
		if (source <= 0 || source > UINT32_MAX)
			continue;
		mak4_menu_sources_place(&sources, (uint32_t)source,
		    NSRectFromString(rect), kind(edge, "NSNumber") ?
		    MSG(double, edge, "doubleValue") : NAN);
	}
	return "PASS: source layout applied.\n";
}

static void
verify(char *reply, size_t size)
{
	struct Mak4NativeEventCounts events = mak4_native_events_counts();
	struct Mak4PopupHold hold = mak4_popup_hold_status();
	id main = MSG(id, CLS("NSScreen"), "mainScreen");

	snprintf(reply, size, "%s menu preview %s, sources=%zu, rebuilds=%lu, "
	    "lines=%lu, observers=%lu, mouseEvents=%lu, keyEvents=%lu, "
	    "workArea=%lld, integrated=%d, menuEnd=%lld, attributedTitles=%lu, "
	    "active=%d, overview=%d, managedSpace=%llu, tileSpace=%llu, "
	    "wallSpace=%llu, nativeTitlesRetired=%d, nativeTitleWindows=%lu, "
	    "retiredTitleWindows=%lu, blockedTitleCreates=%lu, "
	    "retiredTitlePublications=%lu, opens=%lu, menuSwitches=%lu, "
	    "switchShown=%lu, switchEarly=%lu, closesHeld=%lu, "
	    "openDeliveryMs=%f, openPrepareMs=%f, openTotalMs=%f, "
	    "openMaxMs=%f, fullScreen=%d.\n",
	    installed ? "PASS:" : "ERROR:", installed ? "on" : "off", sources.n,
	    rebuilds, lines, observing, events.mouse, events.key,
	    llround(mak4_work_area_reserved()), installed,
	    llround(menuend()), attributed, active(), overview,
	    (unsigned long long)mak4_native_space(),
	    (unsigned long long)mak4_native_fullscreen_space(main, "tileSpaceID"),
	    (unsigned long long)mak4_native_fullscreen_space(main, "wallSpaceID"),
	    mak4_native_titles_active(), mak4_native_titles_windows(),
	    mak4_native_titles_retired(), mak4_native_titles_blocked(),
	    mak4_native_titles_publications(), timing.opens, hold.switches,
	    hold.shown, hold.early, hold.count, timing.deliveryms,
	    timing.preparems, timing.totalms, timing.maxms,
	    mak4_native_fullscreen(mak4_screen_display(main)));
}

struct Call {
	const char *command, *argument, *reply;
	char text[REPLY];
};

static void
answer(void *context)
{
	struct Call *c = context;
	const char *error;
	void *pool = objc_autoreleasePoolPush();

	if (pending == 2) {
		if (!mak4_unload_rearm(&pending)) {
			c->reply = "ERROR: menu runtime unloading.\n";
			objc_autoreleasePoolPop(pool);
			return;
		}
		if (!control || !CFMessagePortIsValid(control)) {
			if (control)
				CFRelease(control);
			control = mak4_menu_control_listen(
			    (const void *)&mak4_menubar_bar_call,
			    mak4_menubar_bar_call);
		}
	}
	if (!strcmp(c->command, "remote-open"))
		c->reply = remoteopen(c->argument);
	else if (!strcmp(c->command, "remote-layout"))
		c->reply = remotelayout(c->argument);
	else if (!strcmp(c->command, "restore")) {
		retire();
		snprintf(c->text, sizeof(c->text), "PASS: menu preview removed; "
		    "native title lifecycle restored, nativeTitleWindows=%lu.\n",
		    mak4_native_titles_windows());
		c->reply = c->text;
	} else if (!strcmp(c->command, "set") &&
	    (error = set(c->argument))) {
		c->reply = error;
	} else if (!strcmp(c->command, "verify") ||
	    !strcmp(c->command, "set")) {
		verify(c->text, sizeof(c->text));
		c->reply = c->text;
	} else
		c->reply = "ERROR: unknown menu preview command.\n";
	objc_autoreleasePoolPop(pool);
}

const char *
mak4_menubar_bar_call(const char *command, const char *argument)
{
	struct Call c = {command, argument ? argument : "", NULL, {0}};

	if (MSG(BOOL, CLS("NSThread"), "isMainThread"))
		answer(&c);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &c, answer);
	return mak4_command_reply("bar", c.reply);
}

__attribute__((constructor)) static void
listen(void)
{
	control = mak4_menu_control_listen((const void *)&listen,
	    mak4_menubar_bar_call);
}
