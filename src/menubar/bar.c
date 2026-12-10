/*
 * The Global Menu runtime in an application with a menu bar. The panel host
 * draws each Space's titles (panel-host.m) from what this publishes; every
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

#include "../objc-hook.h"
#include "../objc.h"
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "command-reply.h"
#include "mb-objc.h"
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
static id views; /* one windowless view per source, owned */
static char spacekey[TARGETS * KEY + 1];
static CFMutableArrayRef observers; /* center, token, center, token... */
static id configuration, font, foreground, model, published;
static CGFloat height, start;
static int installed, flushpending, overview;
static struct mak4_hook settitlehook;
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
} timing = { -1, 0, -1, -1, -1, 0, 0 };

const char *mak4_menubar_bar_call(const char *command, const char *argument);
static void publish(int retiring);
static void schedule(void);
static void layout(void);
static void restore(int keepcache);

static void
fail(const char *reason)
{
	mak4_raise(NSInternalInconsistencyException, reason);
}
static int
active(void)
{
	return MSG(BOOL, NSApp, "isActive");
}
static struct Mak4MenuView *
data(id view)
{
	return mak4_menu_view_data(view);
}
static void
retiretitles(int on)
{
	if (!on)
		mak4_native_titles_restore();
	else if (!mak4_native_titles_start())
		fail("Native title producer retirement unavailable; "
		     "integrated replacement cannot start.");
}
static const struct Mak4MenuEntry *
entryat(id view, long index)
{
	return view && data(view)->entries && index >= 0 ?
	               mak4_menu_model_entry(data(view)->entries,
	                                     (unsigned long)index) :
	               NULL;
}
static const struct mak4_menu_source *
rsrc(id view)
{
	return view && data(view)->remote ?
	               mak4_menu_sources_find(&sources, data(view)->source) :
	               NULL;
}
static CGRect
hostedframe(id view)
{
	const struct mak4_menu_source *s = rsrc(view);
	return s ? s->slot : CGRectZero;
}
static CGFloat
popupedge(id view)
{
	const struct mak4_menu_source *s = rsrc(view);
	return s ? s->popup : NAN;
}
static id
axlabel(id view, long index)
{
	const struct Mak4MenuEntry *e = entryat(view, index);
	return e ? e->title : 0;
}
static int
axenabled(id view, long index)
{
	const struct Mak4MenuEntry *e = entryat(view, index);
	return e && MSG(BOOL, e->item, "isEnabled");
}
static int
axselected(id view, long index)
{
	return mak4_menu_session_selected(view, index);
}
static int
axactive(id view)
{
	(void)view;
	return 1;
}
static void
axopen(id view, long index)
{
	MSG1(void, view, "openIndex:", long, index);
}
static int
axgeometry(id view, long index, struct Mak4MenuAXGeometry *g)
{
	const struct Mak4MenuEntry *e = entryat(view, index);
	if (!e)
		return 0;
	*g = (struct Mak4MenuAXGeometry){ .rect = e->rect,
	                                  .remote = data(view)->remote,
	                                  .slot = hostedframe(view) };
	return 1;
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
noclock(CGContextRef c, CGRect b, CGRect d)
{
	(void)c;
	(void)b;
	(void)d;
}
static void
viewpress(id view, long index, double ts)
{
	mak4_menu_session_press(view, index, ts, &sessioncalls);
}
static void
viewopen(id view, long index)
{
	mak4_menu_session_open(view, index, &sessioncalls);
}
static const struct Mak4MenuViewCalls viewcalls = { schedule,  viewobserver,
                                                    noclock,   axselected,
                                                    axactive,  hostedframe,
                                                    viewpress, viewopen };
static void
readinput(struct Mak4MenuInput *s)
{
	*s = (struct Mak4MenuInput){ .views = views,
	                             .model = model,
	                             .sources = &sources,
	                             .integrated = 1,
	                             .height = height };
}
static CGFloat
menuend(void)
{
	return mak4_menu_model_end(model, start);
}
static void
presented(int *on)
{
	if (*on) {
		mak4_native_events_remove();
		mak4_menu_session_presentation_end();
	}
}
static void
leave(int *entered)
{
	if (*entered)
		dispatch_group_leave(mak4_calls());
}

static void
popup(id view, CGRect rect, id source)
{
	id snapshot, shown, menu, window, s;
	CGRect screen, base;
	struct mak4_surface surf;
	struct mak4_panel_config panel;
	CGFloat edge, x;
	double now;
	int top, remote = data(view)->remote;
	int on __attribute__((cleanup(presented))) = 0;

	MSG(void, source, "update");
	snapshot = mb_copy(source);
	shown = mak4_popup_menu_create(source, snapshot);
	CFRelease(snapshot);
	if (!shown)
		fail("Cannot create popup menu");
	menu = mak4_popup_menu_display(shown);
	mak4_menu_session_present(shown, source, menu);
	screen = data(view)->screenFrame;
	window = MSG(id, view, "window");
	if (screen.size.width <= 0 || screen.size.height <= 0) {
		s = window ? MSG(id, window, "screen") : 0;
		screen = mb_frame(s ? s :
		                      MSG(id, CLS("NSScreen"), "mainScreen"));
	}
	base = remote ? hostedframe(view) : mb_frame(window);
	edge = remote ? popupedge(view) : NAN;
	if (CGRectIsNull(base) || CGRectIsEmpty(base)) {
		s = window ? MSG(id, window, "screen") : 0;
		if (!s)
			s = MSG(id, CLS("NSScreen"), "mainScreen");
		surf = mak4_surface_for(
			configuration, screen,
			s ? mak4_native_fullscreen(mak4_screen_display(s)) : 0,
			1);
		base = surf.frame;
		if (isnan(edge)) {
			panel = mak4_surface_config(configuration);
			edge = CGRectGetMaxY(screen) -
			       mak4_panel_geometry_popup_edge(
				       panel.location, surf.geometry, 0);
		}
	}
	top = CGRectGetMidY(base) >= CGRectGetMidY(screen);
	if (isnan(edge))
		edge = top ? CGRectGetMinY(base) : CGRectGetMaxY(base);
	x = CGRectGetMinX(rect) + base.origin.x;
	mak4_menu_input_configure(readinput);
	mak4_native_events_install(&mak4_menu_input_events);
	on = 1;
	if (timing.pressed >= 0) {
		now = mak4_uptime();
		timing.deliveryms = (timing.delivered - timing.pressed) * 1000;
		timing.preparems = (now - timing.delivered) * 1000;
		timing.totalms = (now - timing.pressed) * 1000;
		if (timing.totalms > timing.maxms)
			timing.maxms = timing.totalms;
		timing.opens++;
		timing.pressed = -1;
	}
	mak4_popup_menu_present(menu, x, edge, top);
}

static void
track(id view, long index)
{
	int entered __attribute__((cleanup(leave))) = 0;
	id held __attribute__((cleanup(mak4_releasing))) = 0, item, source,
		menu;
	const struct Mak4MenuEntry *entry;
	long position;

	dispatch_group_enter(mak4_calls());
	entered = 1;
	held = data(view)->entries ? (id)CFRetain(data(view)->entries) : 0;
	entry = held ? mak4_menu_model_entry(held, (unsigned long)index) :
	               NULL;
	if (!entry || (!data(view)->remote && !MSG(id, view, "window")))
		return;
	item = entry->item;
	MSG(void, MSG(id, NSApp, "mainMenu"), "update");
	if (!MSG(BOOL, item, "isEnabled"))
		return;
	MSG1(void, view, "setHovered:", long, index);
	MSG1(void, view, "setNeedsDisplayInRect:", CGRect, entry->rect);
	if ((source = MSG(id, item, "submenu")))
		popup(view, entry->rect, source);
	else if ((menu = MSG(id, item, "menu")) &&
	         (position = MSG1(long, menu, "indexOfItem:", id, item)) >= 0)
		MSG1(void, menu, "performActionForItemAtIndex:", long,
		     position);
}

static id
titlesource(id item, int first)
{
	id submenu = MSG(id, item, "submenu"), subtitle, attr, title, name;

	if (first && submenu) {
		name = MSG(id,
		           MSG(id, CLS("NSRunningApplication"),
		               "currentApplication"),
		           "localizedName");
		if (mak4_length(name))
			return name;
		name = MSG(id, MSG(id, CLS("NSProcessInfo"), "processInfo"),
		           "processName");
		if (mak4_length(name))
			return name;
	}
	subtitle = submenu ? MSG(id, submenu, "title") : 0;
	if (mak4_length(subtitle))
		return subtitle;
	attr = MSG(id, item, "attributedTitle");
	if (mak4_length(attr))
		return attr;
	title = MSG(id, item, "title");
	return title ? title : STR("");
}

static id
represented(void)
{
	id items = MSG(id, MSG(id, NSApp, "mainMenu"), "itemArray");
	return items ? items : MSG(id, CLS("NSArray"), "array");
}

static int
current(void)
{
	id items, item;
	unsigned long i, count, n = 0;
	int first;
	const struct Mak4MenuEntry *entry;
	if (!model)
		return 0;
	items = represented();
	count = mak4_count(items);
	for (i = 0; i < count; i++) {
		item = mak4_at(items, i);
		if (MSG(BOOL, item, "isHidden"))
			continue;
		first = n == 0;
		entry = mak4_menu_model_entry(model, n++);
		if (!entry || entry->item != item ||
		    !mb_eq(entry->source, titlesource(item, first)))
			return 0;
	}
	return n == mak4_menu_model_count(model);
}

static void
build(void)
{
	id prepared = mak4_menu_model_create(
		represented(), titlesource, font, foreground,
		mak4_applet_hover_foreground(foreground), start, height);
	unsigned long i, n;
	if (!prepared)
		fail("Cannot build menu model");
	n = mak4_menu_model_count(prepared);
	for (i = 0; i < n; i++)
		if (mak4_kind(mak4_menu_model_entry(prepared, i)->source,
		              "NSAttributedString"))
			attributed++;
	lines += n;
	rebuilds++;
	mak4_assign(&model, prepared);
}

static void
announce(int retiring)
{
	CFStringRef object;
	publish(retiring);
	if (!(object = CFStringCreateWithFormat(
		      NULL, NULL, CFSTR("%d %.2f"), (int)getpid(),
		      retiring ? -1.0 : (double)menuend())))
		return;
	mak4_remote_announce((id)object);
	CFRelease(object);
}

static id
titles(void)
{
	id result = mb_arr(), title;
	const struct Mak4MenuEntry *entry;
	unsigned long i, n = mak4_menu_model_count(model);
	for (i = 0; i < n; i++) {
		entry = mak4_menu_model_entry(model, i);
		title = mb_dict();
		mak4_put(title, "title",
		         entry->title ? entry->title : STR(""));
		mak4_put(title, "x", mak4_number(CGRectGetMinX(entry->rect)));
		mak4_put(title, "width", mak4_number(entry->rect.size.width));
		mak4_put(title, "enabled",
		         mak4_boolean(MSG(BOOL, entry->item, "isEnabled")));
		mb_add(result, title);
	}
	return result;
}

static void
publish(int retiring)
{
	const struct mak4_menu_source *source;
	id list = mb_arr(), surface, view, body, shown, message;
	CGRect slot;
	unsigned long i, n;
	double width = ceil(menuend());

	shown = retiring || !model ? MSG(id, CLS("NSArray"), "array") :
	                             titles();
	n = retiring ? 0 : mak4_count(views);
	for (i = 0; i < n; i++) {
		view = mak4_at(views, i);
		if (!(source = mak4_menu_sources_find(&sources,
		                                      data(view)->source)))
			continue;
		slot = hostedframe(view);
		surface = mb_dict();
		mak4_put(surface, "window", mak4_integer(source->id));
		mak4_put(surface, "port", mak4_remote_own_port());
		mak4_put(surface, "target", STR(source->key));
		mak4_put(surface, "width", mak4_number(width > 1 ? width : 1));
		mak4_put(surface, "height",
		         mak4_number(slot.size.width <= 0 ||
		                                     slot.size.height <= 0 ?
		                             mb_frame(view).size.height :
		                             slot.size.height));
		mak4_put(surface, "inset", mak4_number(start));
		mak4_put(surface, "titles", shown);
		mak4_put(surface, "open",
		         mak4_integer(mak4_menu_session.view == view ?
		                              mak4_menu_session.index :
		                              -1));
		mb_add(list, surface);
	}
	body = mb_dict();
	mak4_put(body, "pid", mak4_integer(getpid()));
	mak4_put(body, "end", mak4_number(retiring ? -1 : menuend()));
	mak4_put(body, "surfaces", list);
	message = mak4_remote_encode(body);
	if (mb_eq(published, message))
		return;
	mak4_assign(&published, message);
	mak4_remote_publish("menu", message);
}

static void
flush(void)
{
	int rebuilt;
	unsigned long i, n;
	flushpending = 0;
	if (!installed)
		return;
	if ((rebuilt = !current()))
		build();
	n = mak4_count(views);
	for (i = 0; i < n; i++)
		MSG1(void, mak4_at(views, i), "adopt:", id, model);
	if (rebuilt && active())
		announce(0);
	else
		publish(0);
	retiretitles(1);
}

static void
schedule(void)
{
	if (!mak4_mainthread()) {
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
	char key[KEY], *p = signature, *end = signature + sizeof(spacekey) - 1;
	size_t i, klen, n = mak4_space_targets(0, found, TARGETS);
	if (n > TARGETS)
		n = TARGETS;
	for (i = 0; i < n; i++) {
		mak4_space_key(&found[i], key);
		klen = strlen(key);
		if ((size_t)(end - p) < klen + 1)
			break;
		memcpy(p, key, klen);
		p += klen;
		*p++ = ';';
	}
	*p = 0;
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

static id
findview(id list, uint32_t source)
{
	unsigned long i, n = mak4_count(list);
	for (i = 0; i < n; i++)
		if (data(mak4_at(list, i))->source == source)
			return mak4_at(list, i);
	return 0;
}
static void
dispose(id view)
{
	MSG(void, view, "detach");
	mak4_menu_session_dispose(view, 0);
}

static void
layoutsources(const struct mak4_space_target *found, size_t n)
{
	const char *names[TARGETS];
	char keys[TARGETS][KEY];
	CGRect screens[TARGETS];
	id previous, view;
	double width = ceil(menuend());
	size_t i;
	unsigned long k;

	for (i = 0; i < n; i++) {
		mak4_space_key(&found[i], keys[i]);
		names[i] = keys[i];
		screens[i] = found[i].frame;
	}
	if (mak4_menu_sources_sync(&sources, names, screens, n) < 0)
		return;
	previous = views ? views : mb_arr();
	CFRetain(previous);
	mak4_assign(&views, mb_arr());
	for (i = 0; i < sources.n; i++) {
		const struct mak4_menu_source *source = &sources.v[i];
		struct mak4_surface surface = mak4_surface_for(
			configuration, found[i].frame, found[i].fullscreen, 1);
		if ((view = findview(previous, source->id))) {
			CFRetain(view);
			MSG1(void, previous, "removeObjectIdenticalTo:", id,
			     view);
			mb_ar(view);
		} else {
			if (!(view = mak4_menu_view_create(
				      CGRectZero, &viewcalls, &axcalls)))
				fail("Cannot create menu view");
			data(view)->remote = YES;
			data(view)->source = source->id;
		}
		mb_setframe(view, CGRectMake(0, 0, width > 1 ? width : 1,
		                             surface.frame.size.height));
		data(view)->screenFrame = source->screen;
		MSG1(void, view, "adopt:", id, model);
		mb_add(views, view);
	}
	for (k = 0; k < mak4_count(previous); k++)
		dispose(mak4_at(previous, k));
	CFRelease(previous);
}

static void
layout(void)
{
	struct mak4_space_target found[TARGETS];
	struct mak4_surface s;
	id first = MSG(id, mb_screens(), "firstObject"), name, chosen = 0,
	   text;
	CGFloat size = 14;
	size_t n = targets(found, spacekey);

	if (first) {
		s = mak4_surface_for(
			configuration, mb_frame(first),
			mak4_native_fullscreen(mak4_screen_display(first)), 1);
		height = s.thickness;
		start = CGRectGetMinX(s.content) - CGRectGetMinX(s.frame);
	}
	if ((text = mak4_get(configuration, "fontSize")))
		size = mb_doublev(text);
	size = size < 8 ? 8 : size > 32 ? 32 : size;
	if ((name = mak4_get(configuration, "font")))
		chosen = MSG2(id, CLS("NSFont"), "fontWithName:size:", id,
		              name, CGFloat, size);
	if (!chosen)
		chosen = MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat,
		              size);
	mak4_assign(&font, chosen);
	mak4_assign(&foreground,
	            mak4_surface_color(mak4_get(configuration, "text"),
	                               MSG(id, CLS("NSColor"), "whiteColor")));
	build();
	layoutsources(found, n);
	if (!active())
		publish(0);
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
	CFIndex i, n = observers ? CFArrayGetCount(observers) : 0;
	if (!observers)
		return;
	for (i = 0; i + 1 < n; i += 2)
		MSG1(void, (id)CFArrayGetValueAtIndex(observers, i),
		     "removeObserver:", id,
		     (id)CFArrayGetValueAtIndex(observers, i + 1));
	observing -= (unsigned long)(n / 2);
	CFRelease(observers);
	observers = NULL;
}

static void
restore(int keepcache)
{
	id *slots[] = { &views, &configuration, &model,
	                &font,  &foreground,    &published };
	unsigned long i;
	size_t j;
	mak4_popup_hold_remove();
	if (installed)
		announce(1);
	mak4_work_area_reserve(0);
	retiretitles(0);
	installed = overview = spacekey[0] = 0;
	mak4_native_events_remove();
	mak4_hook_remove(&settitlehook);
	unobserve();
	for (i = 0; i < mak4_count(views); i++)
		dispose(mak4_at(views, i));
	mak4_menu_sources_free(&sources);
	for (j = 0; j < sizeof(slots) / sizeof(*slots); j++)
		mak4_assign(slots[j], 0);
	if (!keepcache)
		mak4_panel_cache_clear();
	if (mb_assoc(NSApp, retirekey()) == (id)retireblock)
		mb_setassoc(NSApp, retirekey(), 0);
}

static int
ready(void)
{
	return !installed && !mak4_menu_session.view &&
	       mak4_popup_hold_remove() && mak4_native_events_remove() &&
	       mak4_hook_remove(&settitlehook) && mak4_menu_view_clear() &&
	       mak4_menu_ax_clear() && mak4_menu_model_clear() &&
	       mak4_popup_menu_clear() && mak4_native_titles_clear();
}

static void
menusettitle(id self, SEL cmd, id title)
{
	id main;

	((void (*)(id, SEL, id))settitlehook.original)(self, cmd, title);
	if (installed && NSApp && (main = MSG(id, NSApp, "mainMenu")) &&
	    MSG(id, self, "supermenu") == main)
		schedule();
}

static void
retire(void)
{
	restore(0);
	mak4_unload_later((const void *)&mak4_menubar_bar_call, control,
	                  mak4_calls(), ready, &pending);
}

static void
observe(id center, id name, void (^callback)(id))
{
	id token = mb_addobs(center, name, 0,
	                     MSG(id, CLS("NSOperationQueue"), "mainQueue"),
	                     ^(id note) {
			       if (installed)
				       callback(note);
			     });
	CFArrayAppendValue(observers, center);
	CFArrayAppendValue(observers, token);
	observing++;
}

static void
watch(void)
{
	id local = mb_nc(), workspace = mb_ws_nc(), distributed = mb_dnc();
	id names[3] = { NSMenuDidAddItemNotification,
	                NSMenuDidRemoveItemNotification,
	                NSMenuDidChangeItemNotification };
	int i;

	observers = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	observe(local, NSWindowDidEnterFullScreenNotification, ^(id n) {
	  (void)n;
	  visibility(active());
	});
	observe(local, NSWindowDidExitFullScreenNotification, ^(id n) {
	  (void)n;
	  visibility(active());
	});
	observe(local, NSApplicationDidBecomeActiveNotification, ^(id n) {
	  (void)n;
	  visibility(1);
	});
	observe(local, NSApplicationDidResignActiveNotification, ^(id n) {
	  (void)n;
	  visibility(0);
	});
	observe(local, NSApplicationDidChangeScreenParametersNotification,
	        ^(id n) {
		  (void)n;
		  layout();
		  retiretitles(1);
		});
	observe(workspace, NSWorkspaceActiveSpaceDidChangeNotification,
	        ^(id n) {
		  (void)n;
		  retiretitles(1);
		  visibility(active());
		});
	observe(distributed, STR("org.mak4.panel.menu-request"), ^(id n) {
	  (void)n;
	  mak4_assign(&published, 0);
	  if (active())
		  visibility(1);
	  else
		  publish(0);
	});
	observe(distributed, STR("org.mak4.panel.overview"), ^(id n) {
	  id object = MSG(id, n, "object");
	  if (!mb_eqs(object, "0") && !mb_eqs(object, "1"))
		  return;
	  if ((overview = mb_eqs(object, "1"))) {
		  mak4_menu_session_cancel(0);
	  } else {
		  retiretitles(1);
		  visibility(active());
	  }
	});
	for (i = 0; i < 3; i++)
		observe(local, names[i], ^(id n) {
		  if (MSG(id, n, "object") == MSG(id, NSApp, "mainMenu"))
			  schedule();
		});
	mb_hook_admit(&settitlehook, "NSMenu", "setTitle:", "v24@0:8@16", 0, 1,
	              (IMP)menusettitle);
}

static const char *
set(const char *path)
{
	struct mak4_panel_config panel;
	const char *error;
	void (^live)(void);
	id file = MSG1(id, STR(path ? path : ""),
	               "stringByAppendingPathComponent:", id, STR("bar.json"));
	id parsed = mak4_surface_read(file, 0);

	if ((error = mak4_surface_validate_owner(parsed, 1)))
		return error;
	if ((live = (void (^)(void))mb_assoc(NSApp, retirekey())) &&
	    live != retireblock)
		live();
	if (!mak4_native_titles_admitted(1))
		return "ERROR: native title producer retirement unavailable; "
		       "integrated replacement not applied.\n";
	restore(1);
	if (!mak4_native_titles_start())
		return "ERROR: native title producer retirement unavailable; "
		       "native titles left intact.\n";
	mak4_assign(&configuration, parsed);
	installed = 1;
	panel = mak4_surface_config(parsed);
	mak4_work_area_reserve(panel.location == MAK4_PANEL_LOCATION_TOP ?
	                               panel.thickness :
	                               0);
	mb_setassoc(NSApp, retirekey(), (id)retireblock);
	watch();
	retiretitles(1);
	layout();
	return NULL;
}

static const char *
remoteopen(const char *argument)
{
	const char *second, *third;
	long long source;
	long index;
	double pressed;
	id view;

	if (!(second = strchr(argument, ' ')) ||
	    !(third = strchr(second + 1, ' ')) || strchr(third + 1, ' '))
		return "ERROR: malformed remote-open.\n";
	source = strtoll(argument, NULL, 10);
	index = strtol(second + 1, NULL, 10);
	pressed = strtod(third + 1, NULL);
	if (!(view = installed && source > 0 && source <= UINT32_MAX ?
	                     findview(views, (uint32_t)source) :
	                     0))
		return "ERROR: no such menu source.\n";
	CFRetain(view);
	dispatch_group_enter(mak4_calls());
	mak4_menu_defer(^{
	  struct Mak4MenuSession *s = &mak4_menu_session;
	  if ((s->view && pressed < s->openedAt) ||
	      mak4_menu_session_closed(view, index, pressed)) {
	  } else if (s->view == view && s->index == index)
		  mak4_menu_session_cancel(1);
	  else {
		  timing.pressed = pressed;
		  timing.delivered = mak4_uptime();
		  MSG1(void, view, "openIndex:", long, index);
	  }
	  CFRelease(view);
	  dispatch_group_leave(mak4_calls());
	});
	return "PASS: menu opening.\n";
}

static const char *
remotelayout(const char *argument)
{
	id frames = mak4_remote_decode(STR(argument)), frame, window, rect,
	   edge;
	long long source;
	unsigned long i;

	if (!mak4_kind(frames, "NSArray"))
		return "ERROR: malformed source layout.\n";
	if (!installed)
		return "PASS: source layout applied.\n";
	mak4_menu_sources_unplace(&sources);
	for (i = 0; i < mak4_count(frames); i++) {
		frame = mak4_at(frames, i);
		if (!mak4_kind(frame, "NSDictionary"))
			continue;
		window = mak4_get(frame, "window");
		rect = mak4_get(frame, "frame");
		edge = mak4_get(frame, "popup");
		if (!mak4_kind(window, "NSNumber") ||
		    !mak4_kind(rect, "NSString"))
			continue;
		source = MSG(long long, window, "longLongValue");
		if (source > 0 && source <= UINT32_MAX)
			mak4_menu_sources_place(&sources, (uint32_t)source,
			                        NSRectFromString(rect),
			                        mak4_kind(edge, "NSNumber") ?
			                                mb_doublev(edge) :
			                                NAN);
	}
	return "PASS: source layout applied.\n";
}

static void
verify(char *reply, size_t size)
{
	struct Mak4NativeEventCounts events = mak4_native_events_counts();
	struct Mak4PopupHold hold = mak4_popup_hold_status();
	id main = MSG(id, CLS("NSScreen"), "mainScreen");

	snprintf(reply, size,
	         "%s menu preview %s, sources=%zu, rebuilds=%lu, "
	         "lines=%lu, observers=%lu, mouseEvents=%lu, keyEvents=%lu, "
	         "workArea=%lld, integrated=%d, menuEnd=%lld, "
	         "attributedTitles=%lu, "
	         "active=%d, overview=%d, managedSpace=%llu, tileSpace=%llu, "
	         "wallSpace=%llu, nativeTitlesRetired=%d, "
	         "nativeTitleWindows=%lu, "
	         "retiredTitleWindows=%lu, blockedTitleCreates=%lu, "
	         "retiredTitlePublications=%lu, opens=%lu, menuSwitches=%lu, "
	         "switchShown=%lu, switchEarly=%lu, closesHeld=%lu, "
	         "openDeliveryMs=%f, openPrepareMs=%f, openTotalMs=%f, "
	         "openMaxMs=%f, fullScreen=%d.\n",
	         installed ? "PASS:" : "ERROR:", installed ? "on" : "off",
	         sources.n, rebuilds, lines, observing, events.mouse,
	         events.key, llround(mak4_work_area_reserved()), installed,
	         llround(menuend()), attributed, active(), overview,
	         (unsigned long long)mak4_native_space(),
	         (unsigned long long)mak4_native_fullscreen_space(
			 main, "tileSpaceID"),
	         (unsigned long long)mak4_native_fullscreen_space(
			 main, "wallSpaceID"),
	         mak4_native_titles_active(), mak4_native_titles_windows(),
	         mak4_native_titles_retired(), mak4_native_titles_blocked(),
	         mak4_native_titles_publications(), timing.opens,
	         hold.switches, hold.shown, hold.early, hold.count,
	         timing.deliveryms, timing.preparems, timing.totalms,
	         timing.maxms,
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
		snprintf(c->text, sizeof(c->text),
		         "PASS: menu preview removed; "
		         "native title lifecycle restored, "
		         "nativeTitleWindows=%lu.\n",
		         mak4_native_titles_windows());
		c->reply = c->text;
	} else if (!strcmp(c->command, "set") && (error = set(c->argument))) {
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
	struct Call c = { command, argument ? argument : "", NULL, { 0 } };

	if (mak4_mainthread())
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
