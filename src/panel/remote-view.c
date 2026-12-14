#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../image.h"
#include "../lru.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/popup-place.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "ax-menu-view.h"
#include "composition-cache.h"
#include "fade-sources.h"
#include "menu-query.h"
#include "remote-view.h"
#include "retired-keys.h"
#include "source-layout-state.h"
#include "source-layout.h"
#include "tray-accessibility.h"
#include "tray-applets.h"
#include "tray-expander.h"

#define AX_TITLE_CACHE_SIZE 32

typedef struct __TISInputSource *TISInputSourceRef;

extern const CFStringRef kTISPropertyInputSourceCategory;
extern const CFStringRef kTISCategoryKeyboardInputSource;
extern const CFStringRef kTISPropertyInputSourceIsSelectCapable;
extern const CFStringRef kTISPropertyLocalizedName;
extern const CFStringRef kTISNotifyEnabledKeyboardInputSourcesChanged;
extern CFArrayRef TISCreateInputSourceList(CFDictionaryRef, Boolean);
extern TISInputSourceRef TISCopyCurrentKeyboardInputSource(void);
extern void *TISGetInputSourceProperty(TISInputSourceRef, CFStringRef);
extern OSStatus TISSelectInputSource(TISInputSourceRef);
extern id NSFontAttributeName;
extern id NSStringFromRect(CGRect);
extern id NSStringFromSize(CGSize);
extern const id kCAGravityCenter, kCAGravityResize;

/* A runtime class this file defines and the offset of its data ivar. */
struct runtime_class {
	Class type;
	ptrdiff_t offset;
};

struct fade_window {
	uint32_t window;
	pid_t pid;
};

struct fade_sources {
	struct fade_window *declared, *accepted;
	size_t declared_count, accepted_count;
	int retry, pending;
};

/* The layouts last sent to each port; generation cancels a publish. */
struct source_layouts {
	id sent;
	uint64_t generation;
};

struct composition_cache {
	id children, tray, color;
	double edge, spacing;
	CGRect area;
};

struct mak4_menu_query {
	int stop, refs;
	void (^done)(CFArrayRef);
};

/*
 * Accessibility presses run on a serial queue. pressed is the menu-bar item
 * last pressed and sent whether the press reached it, so a cancel knows
 * whether an open menu needs closing.
 */
struct menu_actions {
	pthread_mutex_t lock;
	dispatch_queue_t queue;
	dispatch_group_t group;
	AXUIElementRef pressed;
	uint64_t generation;
	int sent;
};

/* One menu title; index is the owner's menu index, or -1 for an AX item. */
struct ax_menu_item {
	CFStringRef title;
	AXUIElementRef element;
	CGRect rect;
	double text_height;
	long index;
	int enabled;
	id layer;
	CGImageRef images[2];
};

struct ax_menu {
	struct menu_actions *actions;
	id font, foreground, highlight, owner_titles, port;
	double left, scale, offset, owner_height;
	struct ax_menu_item *items;
	size_t count;
	pid_t owner;
	long window, open, hover;
	int has_owner;
	void (^popup_prepare)(pid_t, uint64_t);
};

struct remote_view {
	TrayCell *cell;
	mak4_wbox weak;
	pid_t owner;
	long window;
	id port, pixels, applet, icon, label, color;
	double scale;
	int raster, interactive, hover, bottom, active;
	BOOL (^status_command)(const char *, id);
	void (^popup_prepare)(pid_t, uint64_t);
	BOOL (^popup_open)(id, double);
};

/* A rendered menu title, shared by every view that draws the same text. */
struct ax_title_entry {
	CFStringRef title;
	size_t pixel_width;
	double scale, text_height;
	int capped;
	void *font;
	CGColorRef color;
	CGImageRef image;
};

static struct runtime_class fade_sources_type;
static struct runtime_class source_layouts_type;
static struct runtime_class composition_cache_type;
static struct runtime_class ax_menu_view_type;
static struct runtime_class remote_view_type;
static CFArrayRef input_source_cache;
static int input_source_observed;
static struct ax_title_entry ax_title_cache[AX_TITLE_CACHE_SIZE];
static size_t ax_title_cache_count;

static Class
define_class(struct runtime_class *rc, const char *super_name,
             const char *name, size_t size,
             const struct mak4_method_desc *methods, size_t count)
{
	if (!rc->type)
		rc->type = mak4_define_class(super_name, name, size, methods,
		                             count, &rc->offset);
	return rc->type;
}

static inline struct fade_sources *
fade_sources_data(id sources)
{
	return mak4_class_data(sources, fade_sources_type.offset);
}

static inline struct source_layouts *
source_layouts_data(id layouts)
{
	return mak4_class_data(layouts, source_layouts_type.offset);
}

static inline struct composition_cache *
composition_cache_data(id cache)
{
	return mak4_class_data(cache, composition_cache_type.offset);
}

static inline struct ax_menu *
ax_menu_data(id view)
{
	return mak4_class_data(view, ax_menu_view_type.offset);
}

static inline struct remote_view *
remote_view_data(id view)
{
	return mak4_class_data(view, remote_view_type.offset);
}

static inline id
string_or_nil(id value)
{
	return mak4_kind(value, "NSString") ? value : 0;
}

/* An NSValue that wraps a geometry struct rather than a number. */
static inline int
is_geometry_value(id value)
{
	return mak4_kind(value, "NSValue") && !mak4_kind(value, "NSNumber");
}

static inline int
remote_view_takes_input(const struct remote_view *s)
{
	return s->raster || s->interactive;
}

static inline int
remote_view_is_keyboard(const struct remote_view *s)
{
	return !mak4_length(s->port) && mak4_eqs(s->applet, "keyboard");
}

static inline int
remote_view_arrow_up(const struct remote_view *s)
{
	return s->icon ? mak4_eqs(s->icon, "arrow-up") : s->bottom;
}

static id
ax_menu_font(const struct ax_menu *s)
{
	if (s->font)
		return s->font;
	return MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14);
}

static dispatch_queue_t
menu_action_queue(void)
{
	static dispatch_queue_t q;
	static dispatch_once_t once;

	dispatch_once(&once, ^{
	  q = dispatch_queue_create("org.mak4.menu-actions",
		                    dispatch_queue_attr_make_with_qos_class(
					    DISPATCH_QUEUE_SERIAL,
					    QOS_CLASS_USER_INTERACTIVE, 0));
	});
	return q;
}

static void
input_sources_changed(CFNotificationCenterRef center, void *observer,
                      CFNotificationName name, const void *object,
                      CFDictionaryRef info)
{
	(void)center;
	(void)observer;
	(void)name;
	(void)object;
	(void)info;
	if (input_source_cache)
		CFRelease(input_source_cache);
	input_source_cache = 0;
}

static CFArrayRef
input_sources(void)
{
	const void *keys[2] = { kTISPropertyInputSourceCategory,
	                        kTISPropertyInputSourceIsSelectCapable };
	const void *values[2] = { kTISCategoryKeyboardInputSource,
	                          kCFBooleanTrue };
	CFDictionaryRef filter;

	if (!input_source_observed) {
		input_source_observed = 1;
		CFNotificationCenterAddObserver(
			CFNotificationCenterGetDistributedCenter(),
			&input_source_observed, input_sources_changed,
			kTISNotifyEnabledKeyboardInputSourcesChanged, 0, 4);
	}
	if (input_source_cache)
		return input_source_cache;
	filter = CFDictionaryCreate(0, keys, values, 2,
	                            &kCFTypeDictionaryKeyCallBacks,
	                            &kCFTypeDictionaryValueCallBacks);
	if (filter) {
		input_source_cache = TISCreateInputSourceList(filter, false);
		CFRelease(filter);
	}
	return input_source_cache;
}

static double
window_scale(id view)
{
	id w = MID(view, "window");

	return w ? MD(w, "backingScaleFactor") : 0;
}

static void
set_layer_image(id layer, id image, id gravity, double scale)
{
	MV1(layer, "setContents:", id, image);
	MV1(layer, "setContentsGravity:", id, gravity);
	MV1(layer, "setContentsScale:", CGFloat, scale);
}

static CFArrayRef
ax_copy_children(AXUIElementRef element, mak4_menu_attribute attr)
{
	CFTypeRef children = 0;

	if (!attr(element, kAXChildrenAttribute, &children) && children &&
	    CFGetTypeID(children) == CFArrayGetTypeID())
		return (CFArrayRef)children;
	if (children)
		CFRelease(children);
	return 0;
}

static BOOL
view_accepts_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static BOOL
view_wants_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
view_is_opaque(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static void
view_enable_layer(id view)
{
	MV1(view, "setWantsLayer:", BOOL, YES);
	MV1(view, "setLayerContentsRedrawPolicy:", long, 1);
}

static void
remove_own_tracking_areas(id view)
{
	id areas = MID(view, "trackingAreas"), area;
	unsigned long i, n = mak4_count(areas);

	for (i = 0; i < n; i++) {
		area = mak4_at(areas, i);
		if (MID(area, "owner") == view)
			MV1(view, "removeTrackingArea:", id, area);
	}
}

static void
fade_sources_dealloc(id self, SEL cmd)
{
	struct fade_sources *s = fade_sources_data(self);

	free(s->declared);
	free(s->accepted);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static uint32_t
positive_id(id value, uint32_t limit)
{
	double number;

	if (!mak4_kind(value, "NSNumber"))
		return 0;
	number = mak4_double(value);
	if (!(number > 0 && number <= limit) || floor(number) != number)
		return 0;
	return (uint32_t)number;
}

static int
compare_window(const void *a, const void *b)
{
	const struct fade_window *left = a, *right = b;

	return (left->window > right->window) - (left->window < right->window);
}

static uint32_t
hosted_window(id item)
{
	id raster;

	if (!mak4_kind(item, "NSDictionary"))
		return 0;
	raster = mak4_get(item, "raster");
	if (raster && (!mak4_kind(raster, "NSNumber") || mak4_flag(raster)))
		return 0;
	if (!positive_id(mak4_get(item, "context"), UINT32_MAX))
		return 0;
	return positive_id(mak4_get(item, "window"), UINT32_MAX);
}

static size_t
unique_windows(struct fade_window *items, size_t count)
{
	size_t i, next, used = 0;

	if (count < 2)
		return count;
	qsort(items, count, sizeof(*items), compare_window);
	for (i = 0; i < count; i = next) {
		int conflict = 0;

		for (next = i + 1;
		     next < count && items[next].window == items[i].window;
		     next++)
			if (items[next].pid != items[i].pid)
				conflict = 1;
		if (!conflict)
			items[used++] = items[i];
	}
	return used;
}

static int
collect_windows(id groups, struct fade_window **items, size_t *count)
{
	id keys = MID(groups, "allKeys");
	size_t i, j, capacity = 0, used = 0, n = mak4_count(keys);

	for (i = 0; i < n; i++) {
		id key = mak4_at(keys, i),
		   group = MSG1(id, groups, "objectForKey:", id, key);
		pid_t pid = (pid_t)positive_id(key, INT_MAX);
		size_t length;

		if (!pid || !mak4_kind(group, "NSArray"))
			continue;
		length = mak4_count(group);
		for (j = 0; j < length; j++) {
			uint32_t window = hosted_window(mak4_at(group, j));

			if (!window)
				continue;
			if (used == capacity) {
				struct fade_window *grown;

				capacity = capacity ? capacity * 2 : 16;
				if (capacity > SIZE_MAX / sizeof(**items))
					return 0;
				grown = realloc(*items,
				                capacity * sizeof(**items));
				if (!grown)
					return 0;
				*items = grown;
			}
			(*items)[used++] = (struct fade_window){ window, pid };
		}
	}
	*count = unique_windows(*items, used);
	return 1;
}

/* CoreGraphics takes raw window IDs, without CFNumber wrappers. */
static CFArrayRef
window_snapshot(const struct fade_window *items, size_t count)
{
	CFMutableArrayRef ids = CFArrayCreateMutable(NULL, count, NULL);
	CFArrayRef snapshot;
	size_t i;

	if (!ids)
		return NULL;
	for (i = 0; i < count; i++)
		CFArrayAppendValue(ids,
		                   (const void *)(uintptr_t)items[i].window);
	snapshot = CGWindowListCreateDescriptionFromArray(ids);
	CFRelease(ids);
	return snapshot;
}

static size_t
verify_owners(struct fade_window *items, size_t count, CFArrayRef snapshot,
              struct fade_window *accepted, int *retry)
{
	CFIndex i, n = CFArrayGetCount(snapshot);
	size_t j, used = 0;

	for (i = 0; i < n; i++) {
		id info = (id)CFArrayGetValueAtIndex(snapshot, i);
		struct fade_window key, *match;
		pid_t pid;

		key.window = positive_id(mak4_get_key(info, kCGWindowNumber),
		                         UINT32_MAX);
		match = bsearch(&key, items, count, sizeof(*items),
		                compare_window);
		if (!match)
			continue;
		pid = (pid_t)positive_id(mak4_get_key(info, kCGWindowOwnerPID),
		                         INT_MAX);
		if (pid)
			accepted[match - items] =
				(struct fade_window){ key.window, pid };
	}
	for (j = 0; j < count; j++) {
		if (!accepted[j].pid)
			*retry = 1;
		else if (accepted[j].pid == items[j].pid)
			accepted[used++] = items[j];
	}
	return used;
}

/* A failed query can keep a previously verified pair, never add one. */
static size_t
retain_verified(const struct fade_sources *state, struct fade_window *items,
                size_t count, struct fade_window *accepted)
{
	size_t i, j = 0, used = 0;

	for (i = 0; i < count && j < state->accepted_count; i++) {
		while (j < state->accepted_count &&
		       state->accepted[j].window < items[i].window)
			j++;
		if (j < state->accepted_count &&
		    state->accepted[j].window == items[i].window &&
		    state->accepted[j].pid == items[i].pid)
			accepted[used++] = items[i];
	}
	return used;
}

id
mak4_fade_sources_create(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "dealloc", (IMP)fade_sources_dealloc, NULL }
	};
	Class type =
		define_class(&fade_sources_type, "NSObject", "MAK4FadeSources",
		             sizeof(struct fade_sources), methods, 1);

	return type ? mak4_ar(MID(MID((id)type, "alloc"), "init")) : nil;
}

void
mak4_fade_sources_set_pending(id sources, int pending)
{
	if (sources)
		fade_sources_data(sources)->pending = pending != 0;
}

int
mak4_fade_sources_update(id sources, id groups)
{
	struct fade_sources *state;
	struct fade_window *items = NULL, *accepted = NULL;
	size_t count = 0, used = 0, i;
	int retry = 0;

	if (!sources)
		return 0;
	state = fade_sources_data(sources);
	if (!collect_windows(groups, &items, &count))
		goto failed;
	if (!state->retry && count == state->declared_count &&
	    (!count ||
	     !memcmp(items, state->declared, count * sizeof(*items)))) {
		free(items);
		return state->pending;
	}
	if (count) {
		CFArrayRef snapshot;

		accepted = calloc(count, sizeof(*accepted));
		if (!accepted)
			goto failed;
		snapshot = window_snapshot(items, count);
		if (snapshot) {
			used = verify_owners(items, count, snapshot, accepted,
			                     &retry);
			CFRelease(snapshot);
		} else {
			retry = 1;
			used = retain_verified(state, items, count, accepted);
		}
	}
	if (used != state->accepted_count)
		state->pending = 1;
	for (i = 0; !state->pending && i < used; i++)
		if (accepted[i].window != state->accepted[i].window)
			state->pending = 1;
	free(state->declared);
	free(state->accepted);
	state->declared = items;
	state->declared_count = count;
	state->accepted = accepted;
	state->accepted_count = used;
	state->retry = retry;
	return state->pending;
failed:
	free(items);
	state->retry = 1;
	return state->pending;
}

id
mak4_fade_sources_windows(id sources, uint64_t space)
{
	struct fade_sources *state;
	CFMutableStringRef message;
	size_t i;

	if (!sources || !(message = CFStringCreateMutable(NULL, 0)))
		return nil;
	state = fade_sources_data(sources);
	for (i = 0; space && i < state->accepted_count; i++)
		CFStringAppendFormat(message, NULL, CFSTR("%u %llu\n"),
		                     state->accepted[i].window,
		                     (unsigned long long)space);
	return mak4_ar((id)message);
}

/* The keys of retired missing from current, a set or a dictionary. */
static CFArrayRef
retired_keys(CFDictionaryRef retired, CFTypeRef current, int set)
{
	CFIndex i, n = retired ? CFDictionaryGetCount(retired) : 0;
	const void **keys;
	CFMutableArrayRef out = 0;
	int kept;

	if (!n || !(keys = malloc((size_t)n * sizeof(*keys))))
		return 0;
	CFDictionaryGetKeysAndValues(retired, keys, 0);
	for (i = 0; i < n; i++) {
		if (current) {
			if (set)
				kept = CFSetContainsValue(current, keys[i]);
			else
				kept = CFDictionaryContainsKey(current,
				                               keys[i]);
			if (kept)
				continue;
		}
		if (!out && !(out = CFArrayCreateMutable(
				      0, 0, &kCFTypeArrayCallBacks)))
			break;
		CFArrayAppendValue(out, keys[i]);
	}
	free(keys);
	return out;
}

CFArrayRef
mak4_retired_set_keys(CFDictionaryRef retired, CFSetRef current)
{
	return retired_keys(retired, current, 1);
}

CFDictionaryRef
mak4_layout_placement(CFTypeRef window, CFTypeRef frame, CFTypeRef scale,
                      CFTypeRef spacing, CFTypeRef popup, CFTypeRef cell,
                      int visible, int drawn)
{
	const void *keys[8] = { CFSTR("window"), CFSTR("frame"),
	                        CFSTR("visible"), CFSTR("scale") };
	const void *values[8] = { window, frame,
	                          visible ? kCFBooleanTrue : kCFBooleanFalse,
	                          scale };
	CFIndex n = 4;

	if (spacing) {
		keys[n] = CFSTR("popupSpacing");
		values[n] = spacing;
		n++;
	}
	if (popup) {
		keys[n] = CFSTR("popup");
		values[n] = popup;
		n++;
	}
	if (cell) {
		keys[n] = CFSTR("cell");
		values[n] = cell;
		n++;
	}
	if (drawn || !visible) {
		keys[n] = CFSTR("drawn");
		values[n] = drawn ? kCFBooleanTrue : kCFBooleanFalse;
		n++;
	}
	return CFDictionaryCreate(0, keys, values, n,
	                          &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
}

int
mak4_layout_has_window(CFArrayRef placements, CFTypeRef window)
{
	CFIndex i, n = CFArrayGetCount(placements);
	CFTypeRef w;

	for (i = 0; i < n; i++) {
		w = CFDictionaryGetValue(CFArrayGetValueAtIndex(placements, i),
		                         CFSTR("window"));
		if (w && CFEqual(w, window))
			return 1;
	}
	return 0;
}

static void
source_layouts_clear(id self, SEL cmd)
{
	struct source_layouts *s = source_layouts_data(self);

	(void)cmd;
	if (s->sent)
		MV(s->sent, "removeAllObjects");
	s->generation++;
}

static void
source_layouts_dealloc(id self, SEL cmd)
{
	mak4_assign(&source_layouts_data(self)->sent, 0);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static void
source_layouts_forget_port(id self, SEL cmd, id port)
{
	struct source_layouts *s = source_layouts_data(self);

	(void)cmd;
	if (!port)
		return;
	if (s->sent)
		mak4_del(s->sent, port);
	s->generation++;
}

/* The frames of a layout as strings, for the wire. */
static id
source_layout_wire(id frames)
{
	id wire = MC("NSMutableArray", "new"), frame, encoded, v;
	unsigned long j, n = mak4_count(frames);

	for (j = 0; j < n; j++) {
		frame = mak4_at(frames, j);
		encoded = MID(frame, "mutableCopy");
		v = mak4_get(frame, "frame");
		if (is_geometry_value(v))
			mak4_put(encoded, "frame",
			         NSStringFromRect(MRECT(v, "rectValue")));
		v = mak4_get(frame, "cell");
		if (is_geometry_value(v))
			mak4_put(
				encoded, "cell",
				NSStringFromSize(MSG(CGSize, v, "sizeValue")));
		mak4_add(wire, encoded);
		CFRelease(encoded);
	}
	return wire;
}

static void
source_layouts_publish(id self, SEL cmd, id layouts, BOOL (^send)(id, id))
{
	struct source_layouts *s = source_layouts_data(self);
	CFArrayRef retired;
	CFIndex ri, rc;
	uint64_t generation;
	id keys, port, frames, wire, copy;
	unsigned long i, n;

	(void)cmd;
	if (!s->sent)
		s->sent = MC("NSMutableDictionary", "new");
	if ((retired = retired_keys((CFDictionaryRef)s->sent,
	                            (CFDictionaryRef)layouts, 0))) {
		rc = CFArrayGetCount(retired);
		for (ri = 0; ri < rc; ri++) {
			port = (id)CFArrayGetValueAtIndex(retired, ri);
			if (!layouts ||
			    !MSG1(id, layouts, "objectForKey:", id, port))
				source_layouts_forget_port(self, 0, port);
		}
		CFRelease(retired);
	}
	generation = ++s->generation;
	keys = layouts ? MID(layouts, "allKeys") : 0;
	n = mak4_count(keys);
	for (i = 0; i < n && generation == s->generation; i++) {
		port = mak4_at(keys, i);
		frames = MSG1(id, layouts, "objectForKey:", id, port);
		if (mak4_eq(MSG1(id, s->sent, "objectForKey:", id, port),
		            frames))
			continue;
		copy = MSG2(id, MID(CLS("NSArray"), "alloc"),
		            "initWithArray:copyItems:", id, frames, BOOL, YES);
		wire = source_layout_wire(frames);
		if (send && send(port, wire) && generation == s->generation &&
		    copy)
			mak4_set(s->sent, port, copy);
		CFRelease(wire);
		mak4_rel(copy);
	}
}

Class
mak4_source_layouts_class(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "dealloc", (IMP)source_layouts_dealloc, "v@:" },
		{ "clear", (IMP)source_layouts_clear, "v@:" },
		{ "forgetPort:", (IMP)source_layouts_forget_port, "v@:@" },
		{ "publish:sender:", (IMP)source_layouts_publish, "v@:@@?" }
	};

	return define_class(&source_layouts_type, "NSObject",
	                    "MAK4SourceLayouts", sizeof(struct source_layouts),
	                    methods, sizeof(methods) / sizeof(*methods));
}

static void
composition_cache_dealloc(id self, SEL cmd)
{
	struct composition_cache *s = composition_cache_data(self);

	mak4_assign(&s->children, 0);
	mak4_assign(&s->tray, 0);
	mak4_assign(&s->color, 0);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static struct composition_cache *
composition_cache_get(id panel, int create)
{
	static const struct mak4_method_desc methods[] = {
		{ "dealloc", (IMP)composition_cache_dealloc, NULL }
	};
	SEL key = sel_registerName("mak4CompositionCache");
	id box;
	Class type;

	if (!panel)
		return 0;
	if (!(box = mak4_assoc(panel, key)) && create) {
		type = define_class(&composition_cache_type, "NSObject",
		                    "MAK4CompositionCache_",
		                    sizeof(struct composition_cache), methods,
		                    1);
		if (!type || !(box = MID(MID((id)type, "alloc"), "init")))
			return 0;
		composition_cache_data(box)->edge = NAN;
		mak4_setassoc(panel, key, box);
		CFRelease(box);
	}
	return composition_cache_data(box);
}

int
mak4_panel_tray_changed(id panel, id tray, CGRect area, id color)
{
	struct composition_cache *s = composition_cache_get(panel, 1);

	if (!s)
		return 1;
	if (s->tray && (s->tray == tray || mak4_eq(s->tray, tray)) &&
	    CGRectEqualToRect(s->area, area) &&
	    (s->color == color || mak4_eq(s->color, color)))
		return 0;
	mak4_assign(&s->tray, tray);
	s->area = area;
	mak4_assign(&s->color, color);
	return 1;
}

id
mak4_panel_child(id panel, id key, id (^create)(void))
{
	struct composition_cache *s = composition_cache_get(panel, 0);
	id child = s && s->children ?
	                   MSG1(id, s->children, "objectForKey:", id, key) :
	                   0;

	if (child && MID(child, "superview") == panel &&
	    mak4_eq(MID(child, "identifier"), key))
		return child;
	if (s && s->children)
		mak4_del(s->children, key);
	if (create && (child = create()) &&
	    (s = composition_cache_get(panel, 1))) {
		if (!s->children)
			s->children = MC("NSMutableDictionary", "new");
		MV1(child, "setIdentifier:", id, key);
		MV1(panel, "addSubview:", id, child);
		mak4_set(s->children, key, child);
	}
	return child;
}

void
mak4_panel_remove_children(id panel, id want)
{
	struct composition_cache *s = composition_cache_get(panel, 0);
	CFArrayRef retired;
	CFIndex i, n;
	id key, child;

	if (!s || !s->children)
		return;
	if (!(retired = retired_keys((CFDictionaryRef)s->children,
	                             (CFSetRef)want, 1)))
		return;
	n = CFArrayGetCount(retired);
	for (i = 0; i < n; i++) {
		key = (id)CFArrayGetValueAtIndex(retired, i);
		if (mak4_has(want, key) ||
		    !(child = MSG1(id, s->children, "objectForKey:", id, key)))
			continue;
		CFRetain(child);
		if (MID(child, "superview") == panel)
			MV(child, "removeFromSuperview");
		if (MSG1(id, s->children, "objectForKey:", id, key) == child)
			mak4_del(s->children, key);
		CFRelease(child);
	}
	CFRelease(retired);
}

void
mak4_panel_popup_set(id window, CGFloat edge, CGFloat spacing)
{
	struct composition_cache *s = composition_cache_get(window, 1);

	if (!s)
		return;
	s->edge = edge;
	s->spacing = spacing;
}

CGFloat
mak4_panel_popup_edge(id window)
{
	struct composition_cache *s = composition_cache_get(window, 0);

	return s ? s->edge : NAN;
}

CGFloat
mak4_panel_popup_spacing(id window)
{
	struct composition_cache *s = composition_cache_get(window, 0);

	return s ? s->spacing : 0;
}

static void
menu_query_release(struct mak4_menu_query *q)
{
	if (__atomic_sub_fetch(&q->refs, 1, __ATOMIC_ACQ_REL))
		return;
	if (q->done)
		Block_release(q->done);
	free(q);
}

/* Appends a menu-bar item unless it is untitled or the Apple menu. */
static void
menu_query_add(CFMutableArrayRef items, AXUIElementRef element,
               CFTypeRef title, CFTypeRef enabled)
{
	const void *keys[] = { CFSTR("element"), CFSTR("title"),
	                       CFSTR("enabled") };
	const void *values[3];
	CFDictionaryRef item;

	if (!title || CFGetTypeID(title) != CFStringGetTypeID() ||
	    !CFStringGetLength(title) || CFEqual(title, CFSTR("Apple")))
		return;
	values[0] = element;
	values[1] = title;
	if (enabled && CFGetTypeID(enabled) == CFBooleanGetTypeID())
		values[2] = enabled;
	else
		values[2] = kCFBooleanTrue;
	item = CFDictionaryCreate(0, keys, values, 3,
	                          &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
	if (!item)
		abort();
	CFArrayAppendValue(items, item);
	CFRelease(item);
}

static CFMutableArrayRef
menu_query_collect(pid_t pid, mak4_menu_attribute attr)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFMutableArrayRef items =
		CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
	CFTypeRef bar = 0, title, enabled;
	CFArrayRef children = 0, attrs = 0, values;
	CFIndex i, n;
	const void *names[] = { kAXTitleAttribute, kAXEnabledAttribute };

	if (attr == AXUIElementCopyAttributeValue)
		attrs = CFArrayCreate(0, names, 2, &kCFTypeArrayCallBacks);
	if (!items)
		abort();
	AXUIElementSetMessagingTimeout(app, .5);
	if (!attr(app, kAXMenuBarAttribute, &bar) && bar)
		children = ax_copy_children((AXUIElementRef)bar, attr);
	n = children ? CFArrayGetCount(children) : 0;
	for (i = 0; i < n; i++) {
		AXUIElementRef el =
			(AXUIElementRef)CFArrayGetValueAtIndex(children, i);

		values = 0;
		title = 0;
		enabled = 0;
		if (attrs &&
		    !AXUIElementCopyMultipleAttributeValues(el, attrs, 0,
		                                            &values) &&
		    values && CFArrayGetCount(values) == 2) {
			title = CFArrayGetValueAtIndex(values, 0);
			enabled = CFArrayGetValueAtIndex(values, 1);
		} else {
			if (values)
				CFRelease(values);
			values = 0;
			attr(el, kAXTitleAttribute, &title);
			attr(el, kAXEnabledAttribute, &enabled);
		}
		menu_query_add(items, el, title, enabled);
		if (values) {
			CFRelease(values);
		} else {
			if (title)
				CFRelease(title);
			if (enabled)
				CFRelease(enabled);
		}
	}
	if (attrs)
		CFRelease(attrs);
	if (children)
		CFRelease(children);
	if (bar)
		CFRelease(bar);
	CFRelease(app);
	return items;
}

struct mak4_menu_query *
mak4_menu_query_start(pid_t pid, mak4_menu_attribute attr,
                      void (^done)(CFArrayRef))
{
	struct mak4_menu_query *q = calloc(1, sizeof(*q));
	dispatch_queue_t queue =
		dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);

	if (!q)
		abort();
	q->refs = 2;
	q->done = done ? Block_copy(done) : 0;
	dispatch_async(queue, ^{
	  CFMutableArrayRef items = menu_query_collect(pid, attr);

	  dispatch_async(dispatch_get_main_queue(), ^{
	    if (!__atomic_load_n(&q->stop, __ATOMIC_ACQUIRE) && q->done)
		    q->done(items);
	    CFRelease(items);
	    menu_query_release(q);
	  });
	});
	return q;
}

void
mak4_menu_query_stop(struct mak4_menu_query *q)
{
	if (q && !__atomic_exchange_n(&q->stop, 1, __ATOMIC_ACQ_REL))
		menu_query_release(q);
}

/* Closes the menu the last press opened, if the press was sent. */
static void
menu_actions_cancel(struct menu_actions *a)
{
	AXUIElementRef pressed;
	int sent;

	if (!a)
		return;
	pthread_mutex_lock(&a->lock);
	a->generation++;
	pressed = a->pressed;
	a->pressed = 0;
	sent = a->sent;
	a->sent = 0;
	pthread_mutex_unlock(&a->lock);
	if (!pressed)
		return;
	if (!sent) {
		CFRelease(pressed);
		return;
	}
	dispatch_group_async(a->group, a->queue, ^{
	  CFArrayRef children =
		  ax_copy_children(pressed, AXUIElementCopyAttributeValue);
	  CFIndex i, n = children ? CFArrayGetCount(children) : 0;

	  for (i = 0; i < n; i++)
		  AXUIElementPerformAction(
			  (AXUIElementRef)CFArrayGetValueAtIndex(children, i),
			  kAXCancelAction);
	  if (children)
		  CFRelease(children);
	  CFRelease(pressed);
	});
}

static void
menu_actions_press(struct menu_actions *a, AXUIElementRef el)
{
	uint64_t generation;

	menu_actions_cancel(a);
	pthread_mutex_lock(&a->lock);
	a->pressed = (AXUIElementRef)CFRetain(el);
	a->sent = 0;
	generation = a->generation;
	pthread_mutex_unlock(&a->lock);
	CFRetain(el);
	dispatch_group_async(a->group, a->queue, ^{
	  AXError err;
	  int go;

	  pthread_mutex_lock(&a->lock);
	  go = generation == a->generation;
	  if (go)
		  a->sent = 1;
	  pthread_mutex_unlock(&a->lock);
	  if (go) {
		  AXUIElementSetMessagingTimeout(el, 1);
		  err = AXUIElementPerformAction(el, kAXPressAction);
		  if (err)
			  fprintf(stderr,
				  "Global menu accessibility "
				  "press failed: %d\n",
				  err);
	  }
	  CFRelease(el);
	});
}

/* Frees the item images; all also frees titles, elements and layers. */
static void
ax_menu_free_items(struct ax_menu_item *items, size_t count, int all)
{
	size_t i;

	for (i = 0; i < count; i++) {
		struct ax_menu_item *it = &items[i];

		if (it->images[0]) {
			CGImageRelease(it->images[0]);
			it->images[0] = 0;
		}
		if (it->images[1]) {
			CGImageRelease(it->images[1]);
			it->images[1] = 0;
		}
		it->text_height = 0;
		if (!all)
			continue;
		if (it->title)
			CFRelease(it->title);
		if (it->element)
			CFRelease(it->element);
		if (it->layer) {
			MV(it->layer, "removeFromSuperlayer");
			CFRelease(it->layer);
		}
	}
	if (all)
		free(items);
}

static void
ax_menu_drop_items(struct ax_menu *s, int all)
{
	ax_menu_free_items(s->items, s->count, all);
	if (all) {
		s->items = 0;
		s->count = 0;
	}
}

static id
ax_menu_view_init(id self, SEL cmd, CGRect frame)
{
	struct ax_menu *s;
	struct menu_actions *a;

	self = MSUPER1(id, self, objc_getClass("NSView"), cmd, CGRect, frame);
	if (!self)
		return 0;
	view_enable_layer(self);
	s = ax_menu_data(self);
	s->open = -1;
	s->hover = -1;
	if (!(a = calloc(1, sizeof(*a)))) {
		CFRelease(self);
		return 0;
	}
	pthread_mutex_init(&a->lock, NULL);
	a->queue = menu_action_queue();
	a->group = dispatch_group_create();
	s->actions = a;
	return self;
}

static BOOL
ax_menu_view_is_accessibility_element(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
ax_menu_view_shows_owner(id self, SEL cmd)
{
	(void)cmd;
	return ax_menu_data(self)->has_owner != 0;
}

static id
ax_menu_view_foreground(id self, SEL cmd)
{
	(void)cmd;
	return ax_menu_data(self)->foreground;
}

static id
ax_menu_view_hit_test(id self, SEL cmd, CGPoint point)
{
	struct ax_menu *s = ax_menu_data(self);
	CGPoint p;
	size_t i;

	(void)cmd;
	p = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint, point, id,
	         MID(self, "superview"));
	for (i = 0; i < s->count; i++)
		if (CGRectContainsPoint(s->items[i].rect, p))
			return self;
	return 0;
}

static CGFloat
ax_menu_view_content_left(id self, SEL cmd)
{
	(void)cmd;
	return ax_menu_data(self)->left;
}

static CGFloat
ax_menu_view_menu_end(id self, SEL cmd)
{
	struct ax_menu *s = ax_menu_data(self);

	(void)cmd;
	if (!s->count)
		return 0;
	return CGRectGetMaxX(s->items[s->count - 1].rect);
}

static void
ax_menu_view_set_content_left(id self, SEL cmd, CGFloat left)
{
	(void)cmd;
	ax_menu_data(self)->left = left;
}

static void
ax_menu_view_set_frame_size(id self, SEL cmd, CGSize size)
{
	double previous = mak4_bounds(self).size.height;

	MSUPER1(void, self, CLS("NSView"), cmd, CGSize, size);
	if (size.height == previous)
		return;
	ax_menu_drop_items(ax_menu_data(self), 0);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static int
ax_title_entry_matches(const struct ax_title_entry *e, CFStringRef title,
                       size_t pixel_width, double scale, double height,
                       const void *font, CGColorRef color)
{
	if (e->pixel_width != pixel_width || e->scale != scale)
		return 0;
	if (!(e->capped ? e->text_height == height : e->text_height <= height))
		return 0;
	if (CFStringCompare(e->title, title, 0))
		return 0;
	if (e->font != font && !(e->font && font && CFEqual(e->font, font)))
		return 0;
	return e->color == color ||
	       (e->color && color && CGColorEqualToColor(e->color, color));
}

static void
ax_title_cache_add(CFStringRef title, size_t pixel_width, double scale,
                   double text_height, double height, const void *font,
                   CGColorRef color, CGImageRef image)
{
	struct ax_title_entry tmp, *e;

	if (ax_title_cache_count == AX_TITLE_CACHE_SIZE) {
		e = &ax_title_cache[0];
		if (e->title)
			CFRelease(e->title);
		if (e->font)
			CFRelease(e->font);
		if (e->color)
			CGColorRelease(e->color);
		if (e->image) {
			CGImageRelease(e->image);
			e->image = 0;
		}
		mak4_lru_shift(ax_title_cache, sizeof(tmp),
		               AX_TITLE_CACHE_SIZE);
		ax_title_cache_count--;
	}
	ax_title_cache[ax_title_cache_count++] =
		(struct ax_title_entry){ title,
		                         pixel_width,
		                         scale,
		                         text_height,
		                         text_height >= height,
		                         font ? (void *)CFRetain(font) : 0,
		                         CGColorRetain(color),
		                         CGImageRetain(image) };
}

/* The title image of an item, highlighted or not, rendered on demand. */
static CGImageRef
ax_menu_render_title(struct ax_menu *s, struct ax_menu_item *it, int hi,
                     double scale)
{
	double h = it->rect.size.height, th;
	size_t pw = (size_t)ceil(it->rect.size.width * scale), ph, i;
	CGContextRef ctx;
	id color;
	const void *font, *keys[2], *values[2];
	CGColorRef cgcolor;
	CFIndex nk = 0;
	CFDictionaryRef attrs;
	CFAttributedStringRef text;
	CFStringRef title;
	CTLineRef line;
	CGFloat ascent = 0, descent = 0;
	struct ax_title_entry tmp;

	if (hi && s->highlight)
		color = s->highlight;
	else if (s->foreground)
		color = s->foreground;
	else
		color = MC("NSColor", "whiteColor");
	font = ax_menu_font(s);
	cgcolor = MSG(CGColorRef, color, "CGColor");
	if (it->images[hi] || !pw || h <= 0)
		return it->images[hi];
	for (i = it->title ? ax_title_cache_count : 0; i-- > 0;) {
		struct ax_title_entry *e = &ax_title_cache[i];

		if (!ax_title_entry_matches(e, it->title, pw, scale, h, font,
		                            cgcolor))
			continue;
		it->text_height = e->text_height;
		it->images[hi] = CGImageRetain(e->image);
		mak4_lru_promote(ax_title_cache, sizeof(tmp),
		                 ax_title_cache_count, i, &tmp);
		return it->images[hi];
	}
	if (font) {
		keys[nk] = kCTFontAttributeName;
		values[nk] = font;
		nk++;
	}
	if (cgcolor) {
		keys[nk] = kCTForegroundColorAttributeName;
		values[nk] = cgcolor;
		nk++;
	}
	attrs = CFDictionaryCreate(0, keys, values, nk,
	                           &kCFTypeDictionaryKeyCallBacks,
	                           &kCFTypeDictionaryValueCallBacks);
	text = CFAttributedStringCreate(0, it->title, attrs);
	if (attrs)
		CFRelease(attrs);
	line = CTLineCreateWithAttributedString(text);
	CFRelease(text);
	CTLineGetTypographicBounds(line, &ascent, &descent, 0);
	th = fmin(h, ceil(ascent + descent) + 4.0);
	ph = (size_t)ceil(th * scale);
	if (!ph || !(ctx = mak4_bitmap_ctx(pw, ph, 0, 0))) {
		CFRelease(line);
		return (CGImageRef)0;
	}
	it->text_height = th;
	CGContextScaleCTM(ctx, scale, scale);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(
		ctx, 6, round((th - ascent - descent) / 2.0 + descent));
	CTLineDraw(line, ctx);
	CFRelease(line);
	it->images[hi] = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (it->title && it->images[hi] && cgcolor &&
	    (title = CFStringCreateCopy(0, it->title)))
		ax_title_cache_add(title, pw, scale, th, h, font, cgcolor,
		                   it->images[hi]);
	return it->images[hi];
}

static void
ax_menu_view_cancel_menu(id self, SEL cmd)
{
	(void)cmd;
	menu_actions_cancel(ax_menu_data(self)->actions);
}

static void
ax_menu_view_finish_menu_work(id self, SEL cmd)
{
	struct ax_menu *s = ax_menu_data(self);

	(void)cmd;
	if (s->actions)
		dispatch_group_wait(
			s->actions->group,
			dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC));
}

static void
ax_menu_view_backing_changed(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_menu_view_clear(id self, SEL cmd)
{
	struct ax_menu *s = ax_menu_data(self);

	(void)cmd;
	menu_actions_cancel(s->actions);
	s->has_owner = 0;
	s->owner = 0;
	s->open = -1;
	mak4_assign(&s->owner_titles, 0);
	mak4_assign(&s->port, 0);
	if (s->count) {
		ax_menu_drop_items(s, 1);
		s->hover = -1;
		MV(self, "updateTrackingAreas");
		MV1(self, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
ax_menu_view_dealloc(id self, SEL cmd)
{
	struct ax_menu *s = ax_menu_data(self);
	struct menu_actions *a = s->actions;
	id *fields[] = { &s->font, &s->foreground, &s->highlight,
	                 &s->owner_titles, &s->port };
	size_t i;

	mak4_assign_block(&s->popup_prepare, 0);
	s->actions = 0;
	if (a) {
		menu_actions_cancel(a);
		dispatch_group_notify(a->group, a->queue, ^{
		  pthread_mutex_destroy(&a->lock);
		  dispatch_release(a->group);
		  free(a);
		});
	}
	ax_menu_drop_items(s, 1);
	for (i = 0; i < 5; i++)
		mak4_assign(fields[i], 0);
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
ax_menu_view_update_tracking_areas(id self, SEL cmd)
{
	struct ax_menu *s = ax_menu_data(self);
	id area, info;
	size_t i;

	remove_own_tracking_areas(self);
	for (i = 0; i < s->count; i++) {
		info = MC("NSMutableDictionary", "new");
		mak4_put(info, "index", mak4_num_u(i));
		area = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
		            "initWithRect:options:owner:userInfo:", CGRect,
		            s->items[i].rect, unsigned long, 0x81, id, self,
		            id, info);
		MV1(self, "addTrackingArea:", id, area);
		CFRelease(area);
		CFRelease(info);
	}
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
ax_menu_view_update_layer(id self, SEL cmd)
{
	struct ax_menu *s = ax_menu_data(self);
	id root, layer;
	double scale;
	size_t i;

	(void)cmd;
	if (!(root = MID(self, "layer")))
		return;
	scale = mak4_backing_scale(self, 0);
	if (s->scale != scale) {
		ax_menu_drop_items(s, 0);
		s->scale = scale;
	}
	mak4_tx_begin();
	for (i = 0; i < s->count; i++) {
		struct ax_menu_item *it = &s->items[i];
		int hi = it->enabled &&
		         ((long)i == s->hover || (long)i == s->open);
		CGImageRef image = ax_menu_render_title(s, it, hi, scale);
		double th = it->text_height > 0 ? it->text_height :
		                                  it->rect.size.height;
		CGRect frame = CGRectMake(
			it->rect.origin.x,
			it->rect.origin.y +
				round((it->rect.size.height - th) * 0.5),
			it->rect.size.width, th);

		if (!it->layer) {
			layer = MC("CALayer", "layer");
			MV1(layer, "setActions:", id, mak4_no_layer_actions());
			MV1(root, "addSublayer:", id, layer);
			it->layer = (id)CFRetain(layer);
		}
		mak4_set_frame_if(it->layer, frame);
		set_layer_image(it->layer, (id)image, kCAGravityResize, scale);
		MV1(it->layer, "setOpacity:", float,
		    it->enabled ? 1.0f : 0.45f);
	}
	mak4_tx_commit();
}

static void
ax_menu_view_refresh(id view)
{
	MV1(view, "setNeedsDisplay:", BOOL, YES);
	if (MID(view, "layer"))
		ax_menu_view_update_layer(view,
		                          sel_registerName("updateLayer"));
}

static double
ax_menu_title_width(id title, CFDictionaryRef attrs)
{
	double width = 0;

	if (title)
		width = MSG1(CGSize, title, "sizeWithAttributes:", id,
		             (id)attrs)
		                .width;
	return ceil(width) + 12;
}

/*
 * Replaces the items with titles: the owner's own menus placed at their
 * x and width (own), or accessibility menus laid out from left.
 */
static void
ax_menu_view_fill(id view, id titles, int own, double offset, double height)
{
	struct ax_menu *s = ax_menu_data(view);
	const void *key = NSFontAttributeName, *font = ax_menu_font(s);
	CFDictionaryRef attrs =
		own ? 0 :
		      CFDictionaryCreate(0, &key, &font, 1,
		                         &kCFTypeDictionaryKeyCallBacks,
		                         &kCFTypeDictionaryValueCallBacks);
	double x = s->left, w;
	struct ax_menu_item *old = s->items;
	size_t old_count = s->count;
	unsigned long i, n;

	menu_actions_cancel(s->actions);
	s->has_owner = 0;
	s->hover = -1;
	s->open = -1;
	mak4_assign(&s->owner_titles, 0);
	mak4_assign(&s->port, 0);
	s->items = 0;
	s->count = 0;
	n = mak4_count(titles);
	if (n && (s->items = calloc(n, sizeof(*s->items)))) {
		s->count = n;
		for (i = 0; i < n; i++) {
			id t = mak4_at(titles, i);
			id title = mak4_get(t, "title");
			id enabled = mak4_get(t, "enabled");
			id element = own ? 0 : mak4_get(t, "element");
			struct ax_menu_item *it = &s->items[i];

			it->title = CFRetain(title ? title : STR(""));
			it->element =
				element ? (AXUIElementRef)CFRetain(element) :
					  0;
			it->enabled = enabled ? mak4_flag(enabled) : 1;
			if (i < old_count && old[i].layer) {
				it->layer = old[i].layer;
				old[i].layer = 0;
			}
			if (own) {
				it->rect = CGRectMake(
					mak4_double(mak4_get(t, "x")) + offset,
					0, mak4_double(mak4_get(t, "width")),
					height);
				it->index = (long)i;
			} else {
				w = ax_menu_title_width(title, attrs);
				it->rect = CGRectMake(x, 0, w, height);
				it->index = -1;
				x += w;
			}
		}
	}
	ax_menu_free_items(old, old_count, 1);
	if (!s->count && old_count)
		MV1(view, "setNeedsDisplay:", BOOL, YES);
	if (attrs)
		CFRelease(attrs);
}

static void
ax_menu_view_show_owner_titles(id self, SEL cmd, id titles, id port,
                               long window, long open, CGFloat offset)
{
	struct ax_menu *s = ax_menu_data(self);
	id superview = MID(self, "superview"), w;
	double h = superview ? mak4_bounds(superview).size.height : 0;
	unsigned long i;
	CGPoint pointer;

	(void)cmd;
	if (s->has_owner &&
	    (s->owner_titles == titles || mak4_eq(s->owner_titles, titles)) &&
	    (s->port == port || mak4_eq(s->port, port)) &&
	    s->window == window && s->offset == offset &&
	    s->owner_height == h) {
		if (s->open != open) {
			s->open = open;
			ax_menu_view_refresh(self);
		}
		return;
	}
	ax_menu_view_fill(self, titles, 1, offset, h);
	mak4_assign_copy(&s->owner_titles, titles);
	mak4_assign_copy(&s->port, port);
	s->has_owner = 1;
	s->window = window;
	s->open = open;
	s->offset = offset;
	s->owner_height = h;
	w = MID(self, "window");
	if (w)
		pointer = MSG2(
			CGPoint, self, "convertPoint:fromView:", CGPoint,
			MSG(CGPoint, w, "mouseLocationOutsideOfEventStream"),
			id, 0);
	else
		pointer = CGPointMake(-1, -1);
	for (i = 0; i < s->count; i++)
		if (CGRectContainsPoint(s->items[i].rect, pointer))
			s->hover = (long)i;
	MV(self, "updateTrackingAreas");
	ax_menu_view_refresh(self);
}

static void
ax_menu_view_set_panel_assets(id self, SEL cmd, id assets)
{
	(void)self;
	(void)cmd;
	(void)assets;
}

static void
ax_menu_view_set_popup_prepare(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&ax_menu_data(self)->popup_prepare, block);
}

static void
ax_menu_view_set_style(id view, id *field, id value)
{
	if (*field == value || mak4_eq(*field, value))
		return;
	mak4_assign(field, value);
	ax_menu_drop_items(ax_menu_data(view), 0);
	ax_menu_view_refresh(view);
}

static void
ax_menu_view_set_font(id self, SEL cmd, id font)
{
	(void)cmd;
	ax_menu_view_set_style(self, &ax_menu_data(self)->font, font);
}

static void
ax_menu_view_set_foreground(id self, SEL cmd, id color)
{
	(void)cmd;
	ax_menu_view_set_style(self, &ax_menu_data(self)->foreground, color);
}

static void
ax_menu_view_set_highlighted_text(id self, SEL cmd, id color)
{
	(void)cmd;
	ax_menu_view_set_style(self, &ax_menu_data(self)->highlight, color);
}

static long
ax_menu_tracking_index(id event)
{
	id area = MID(event, "trackingArea");

	return mak4_int(mak4_get(area ? MID(area, "userInfo") : 0, "index"));
}

static void
ax_menu_view_mouse_entered(id self, SEL cmd, id event)
{
	struct ax_menu *s = ax_menu_data(self);

	(void)cmd;
	s->hover = ax_menu_tracking_index(event);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_menu_view_mouse_exited(id self, SEL cmd, id event)
{
	struct ax_menu *s = ax_menu_data(self);
	long index = ax_menu_tracking_index(event);

	(void)cmd;
	if (s->hover != index)
		return;
	s->hover = -1;
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_menu_view_mouse_down(id self, SEL cmd, id event)
{
	struct ax_menu *s = ax_menu_data(self);
	struct ax_menu_item *it;
	CGPoint pt;
	char buf[96];
	size_t i;

	(void)cmd;
	pt = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	          MSG(CGPoint, event, "locationInWindow"), id, 0);
	for (i = 0; i < s->count; i++) {
		it = &s->items[i];
		if (!CGRectContainsPoint(it->rect, pt) || !it->enabled)
			continue;
		if (s->popup_prepare) {
			void (^prepare)(pid_t, uint64_t) =
				Block_copy(s->popup_prepare);

			prepare(s->owner,
			        (uint64_t)(it->index >= 0 ? it->index :
			                                    (long)i));
			Block_release(prepare);
		}
		if (it->index >= 0) {
			snprintf(buf, sizeof(buf), "%ld %ld %.6f", s->window,
			         it->index, MD(event, "timestamp"));
			mak4_remote_command(s->port, "remote-open", STR(buf));
		} else if (s->actions && it->element) {
			menu_actions_press(s->actions, it->element);
		}
		return;
	}
}

static void
ax_menu_view_show_items(id self, SEL cmd, id items)
{
	(void)cmd;
	ax_menu_view_fill(self, items, 0, 0, mak4_bounds(self).size.height);
	MV(self, "updateTrackingAreas");
	ax_menu_view_refresh(self);
}

static pid_t
ax_menu_view_owner(id self, SEL cmd)
{
	(void)cmd;
	return ax_menu_data(self)->owner;
}

static void
ax_menu_view_set_owner(id self, SEL cmd, pid_t owner)
{
	(void)cmd;
	ax_menu_data(self)->owner = owner;
}

Class
mak4_ax_menu_view_class(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "initWithFrame:", (IMP)ax_menu_view_init, NULL },
		{ "hitTest:", (IMP)ax_menu_view_hit_test, NULL },
		{ "acceptsFirstMouse:", (IMP)view_accepts_first_mouse, NULL },
		{ "setFrameSize:", (IMP)ax_menu_view_set_frame_size, NULL },
		{ "isOpaque", (IMP)view_is_opaque, "B@:" },
		{ "wantsUpdateLayer", (IMP)view_wants_update_layer, "B@:" },
		{ "isAccessibilityElement",
		  (IMP)ax_menu_view_is_accessibility_element, "B@:" },
		{ "showsOwner", (IMP)ax_menu_view_shows_owner, "B@:" },
		{ "dealloc", (IMP)ax_menu_view_dealloc, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)ax_menu_view_backing_changed, "v@:" },
		{ "updateTrackingAreas",
		  (IMP)ax_menu_view_update_tracking_areas, "v@:" },
		{ "updateLayer", (IMP)ax_menu_view_update_layer, "v@:" },
		{ "cancelMenu", (IMP)ax_menu_view_cancel_menu, "v@:" },
		{ "finishMenuWork", (IMP)ax_menu_view_finish_menu_work,
		  "v@:" },
		{ "clear", (IMP)ax_menu_view_clear, "v@:" },
		{ "mouseEntered:", (IMP)ax_menu_view_mouse_entered, "v@:@" },
		{ "mouseExited:", (IMP)ax_menu_view_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)ax_menu_view_mouse_down, "v@:@" },
		{ "setFont:", (IMP)ax_menu_view_set_font, "v@:@" },
		{ "setForeground:", (IMP)ax_menu_view_set_foreground, "v@:@" },
		{ "setHighlightedText:",
		  (IMP)ax_menu_view_set_highlighted_text, "v@:@" },
		{ "setPanelAssets:", (IMP)ax_menu_view_set_panel_assets,
		  "v@:@" },
		{ "showItems:", (IMP)ax_menu_view_show_items, "v@:@" },
		{ "setPopupPrepare:", (IMP)ax_menu_view_set_popup_prepare,
		  "v@:@?" },
		{ "owner", (IMP)ax_menu_view_owner, "i@:" },
		{ "setOwner:", (IMP)ax_menu_view_set_owner, "v@:i" },
		{ "foreground", (IMP)ax_menu_view_foreground, "@@:" },
		{ "contentLeft", (IMP)ax_menu_view_content_left, "d@:" },
		{ "menuEnd", (IMP)ax_menu_view_menu_end, "d@:" },
		{ "setContentLeft:", (IMP)ax_menu_view_set_content_left,
		  "v@:d" },
		{ "showOwnerTitles:port:window:open:offset:",
		  (IMP)ax_menu_view_show_owner_titles, "v@:@@qqd" }
	};

	return define_class(&ax_menu_view_type, "NSView", "MAK4AXMenuView",
	                    sizeof(struct ax_menu), methods,
	                    sizeof(methods) / sizeof(*methods));
}

id
mak4_panel_tray_applet(id item)
{
	id applet = mak4_get(item, "applet");

	if (!mak4_kind(applet, "NSString"))
		return 0;
	if (tray_applets_known(mak4_cstr(applet)) ||
	    mak4_kind(mak4_get(item, "icon"), "NSString"))
		return applet;
	return 0;
}

static id
remote_view_init(id self, SEL cmd, CGRect frame)
{
	self = MSUPER1(id, self, mak4_tray_accessible_view_class(), cmd,
	               CGRect, frame);
	if (!self)
		return 0;
	view_enable_layer(self);
	remote_view_data(self)->weak = mak4_wbox_new(self);
	return self;
}

static BOOL
remote_view_is_raster(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_data(self)->raster != 0;
}

static BOOL
remote_view_is_interactive(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_data(self)->interactive != 0;
}

static BOOL
remote_view_accepts_first_responder(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_takes_input(remote_view_data(self)) != 0;
}

static BOOL
remote_view_has_applet_layer(id self, SEL cmd)
{
	struct remote_view *s = remote_view_data(self);
	id layer;

	(void)cmd;
	if (!s->applet || !(layer = MID(self, "layer")))
		return NO;
	return MID(layer, "contents") != 0 ||
	       (mak4_eqs(s->applet, "controlcenter") &&
	        mak4_count(MID(layer, "sublayers")) > 0);
}

static id
remote_view_port(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_data(self)->port;
}

static id
remote_view_pixels(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_data(self)->pixels;
}

static id
remote_view_applet(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_data(self)->applet;
}

static id
remote_view_status_command(id self, SEL cmd)
{
	(void)cmd;
	return (id)remote_view_data(self)->status_command;
}

static id
remote_view_popup_prepare(id self, SEL cmd)
{
	(void)cmd;
	return (id)remote_view_data(self)->popup_prepare;
}

static id
remote_view_popup_open(id self, SEL cmd)
{
	(void)cmd;
	return (id)remote_view_data(self)->popup_open;
}

static id
remote_view_hit_test(id self, SEL cmd, CGPoint point)
{
	(void)cmd;
	if (remote_view_takes_input(remote_view_data(self)) &&
	    CGRectContainsPoint(mak4_frame(self), point))
		return self;
	return 0;
}

static pid_t
remote_view_owner(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_data(self)->owner;
}

static void
remote_view_set_owner(id self, SEL cmd, pid_t owner)
{
	(void)cmd;
	remote_view_data(self)->owner = owner;
}

static long
remote_view_source_window(id self, SEL cmd)
{
	(void)cmd;
	return remote_view_data(self)->window;
}

static void
remote_view_set_source_window(id self, SEL cmd, long window)
{
	(void)cmd;
	remote_view_data(self)->window = window;
}

static const char *
remote_view_applet_shown(id self, SEL cmd)
{
	struct remote_view *s = remote_view_data(self);

	(void)cmd;
	if (mak4_eqs(s->applet, "controlcenter"))
		return remote_view_arrow_up(s) ? "arrow-up" : "arrow-down";
	if (s->cell)
		return tray_cell_icon(s->cell);
	if (s->icon)
		return mak4_cstr(s->icon);
	return "";
}

static BOOL
remote_view_send(id view, const char *verb, id arg)
{
	struct remote_view *s = remote_view_data(view);

	if (s->status_command)
		return s->status_command(verb, arg);
	return mak4_remote_command(s->port, verb, arg) != 0;
}

static void
remote_view_prepare_popup(const struct remote_view *s)
{
	void (^prepare)(pid_t, uint64_t);

	if (!s->popup_prepare)
		return;
	prepare = Block_copy(s->popup_prepare);
	prepare(s->owner, (uint64_t)s->window);
	Block_release(prepare);
}

int
mak4_remote_view_is_local_keyboard(id view)
{
	if (!view || !remote_view_type.type ||
	    !MSG1(BOOL, view, "isKindOfClass:", id, (id)remote_view_type.type))
		return 0;
	return remote_view_is_keyboard(remote_view_data(view)) != 0;
}

id
mak4_remote_view_keyboard_popup(id view, struct mak4_popup_anchor *anchor_out)
{
	id sources, window, res;
	id __attribute__((cleanup(mak4_releasing))) current = 0;
	id __attribute__((cleanup(mak4_releasing))) menu = 0;
	unsigned long i, n;

	if (!mak4_remote_view_is_local_keyboard(view))
		return 0;
	sources = (id)input_sources();
	window = MID(view, "window");
	if (!mak4_count(sources) || !window)
		return 0;
	current = (id)TISCopyCurrentKeyboardInputSource();
	menu = MC("NSMenu", "new");
	n = mak4_count(sources);
	for (i = 0; i < n; i++) {
		id source = mak4_at(sources, i), item;
		id title = (id)TISGetInputSourceProperty(
			(TISInputSourceRef)source, kTISPropertyLocalizedName);

		if (!mak4_length(title))
			continue;
		item = MSG3(id, menu,
		            "addItemWithTitle:action:keyEquivalent:", id,
		            title, SEL, sel_registerName("selectInputSource:"),
		            id, STR(""));
		MV1(item, "setTarget:", id, view);
		MV1(item, "setRepresentedObject:", id, source);
		MV1(item, "setState:", long, mak4_eq(source, current) ? 1 : 0);
	}
	if (!ML(menu, "numberOfItems"))
		return 0;
	if (anchor_out &&
	    !mak4_popup_view_anchor(view, mak4_panel_popup_edge(window),
	                            mak4_panel_popup_spacing(window),
	                            anchor_out))
		return 0;
	res = mak4_ar(menu);
	menu = 0;
	return res;
}

static BOOL
remote_view_show_input_sources(id view, double timestamp)
{
	__block BOOL res = NO;

	mak4_try_log("showInputSources", ^{
	  struct remote_view *s = remote_view_data(view);
	  struct mak4_popup_anchor anchor;
	  id menu;

	  if (s->popup_open) {
		  BOOL (^open)(id, double) = Block_copy(s->popup_open);

		  res = open(view, timestamp);
		  Block_release(open);
		  return;
	  }
	  memset(&anchor, 0, sizeof(anchor));
	  if (!(menu = mak4_remote_view_keyboard_popup(view, &anchor)))
		  return;
	  res = mak4_popup_menu_present_anchored(menu, &anchor) != 0;
	});
	return res;
}

/* The tray's press (control nil) or accessibility control request. */
static BOOL
remote_view_accessibility_press(mak4_wbox weak, id control)
{
	id view = mak4_wbox_load(weak), cmd;
	struct remote_view *s;
	BOOL r;

	if (!view)
		return NO;
	s = remote_view_data(view);
	if (control)
		cmd = mak4_tray_accessibility_command(s->window, control);
	else
		cmd = MID(mak4_integer(s->window), "stringValue");
	if (!control && remote_view_is_keyboard(s)) {
		r = remote_view_show_input_sources(view, 0.0);
	} else {
		remote_view_prepare_popup(s);
		r = remote_view_send(view, "remote-ax", cmd);
	}
	CFRelease(view);
	return r;
}

static void
remote_view_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static void
remote_view_dealloc(id self, SEL cmd)
{
	struct remote_view *s = remote_view_data(self);
	id *fields[] = { &s->port, &s->pixels, &s->applet,
	                 &s->icon, &s->label,  &s->color };
	size_t i;

	MV1(self, "setTrayPress:", void *, 0);
	MV1(self, "setTrayControlRequest:", void *, 0);
	mak4_rel((id)s->weak);
	s->weak = NULL;
	tray_cell_free(s->cell);
	mak4_assign_block(&s->status_command, 0);
	mak4_assign_block(&s->popup_prepare, 0);
	mak4_assign_block(&s->popup_open, 0);
	for (i = 0; i < 6; i++)
		mak4_assign(fields[i], 0);
	MSUPER(void, self, mak4_tray_accessible_view_class(), cmd);
}

static void
remote_view_update_tracking_areas(id self, SEL cmd)
{
	id area;

	remove_own_tracking_areas(self);
	if (remote_view_takes_input(remote_view_data(self))) {
		area = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
		            "initWithRect:options:owner:userInfo:", CGRect,
		            CGRectZero, unsigned long, 0x281, id, self, id, 0);
		MV1(self, "addTrackingArea:", id, area);
		CFRelease(area);
	}
	MSUPER(void, self, mak4_tray_accessible_view_class(), cmd);
}

static void
remote_view_draw(id view)
{
	struct remote_view *s = remote_view_data(view);
	CGRect b;
	id layer;
	double wscale, scale;
	CGImageRef image;

	if (!s->applet)
		return;
	b = mak4_bounds(view);
	if (CGRectIsEmpty(b))
		return;
	wscale = window_scale(view);
	scale = wscale > 0 ? wscale : (s->scale > 0 ? s->scale : 1);
	if (mak4_eqs(s->applet, "controlcenter")) {
		MV1(view, "setWantsLayer:", BOOL, YES);
		layer = MID(view, "layer");
		if (layer && MID(layer, "contents"))
			MV1(layer, "setContents:", id, 0);
		tray_expander_show(layer, b.size.width, b.size.height, scale,
		                   remote_view_arrow_up(s), s->hover);
		return;
	}
	if (!s->cell)
		s->cell = tray_cell_new();
	if (!s->cell)
		return;
	image = tray_cell_draw(
		s->cell, mak4_cstr(s->applet), mak4_cstr(s->icon),
		mak4_cstr(s->label), b.size.width, b.size.height, scale,
		s->hover, s->color ? MSG(CGColorRef, s->color, "CGColor") : 0);
	if (!image)
		return;
	MV1(view, "setWantsLayer:", BOOL, YES);
	if ((layer = MID(view, "layer")))
		set_layer_image(layer, (id)image, kCAGravityResize, scale);
	CGImageRelease(image);
}

static void
remote_view_draw_applet(id self, SEL cmd)
{
	(void)cmd;
	remote_view_draw(self);
}

/* Hex of the first 64 UTF-8 bytes of a key event's characters. */
static void
event_characters_hex(id event, char hex[129])
{
	id data = mak4_ns_utf8(MID(event, "characters"));
	const unsigned char *bytes =
		data ? MSG(const unsigned char *, data, "bytes") : 0;
	unsigned long i, n = mak4_length(data);

	if (n > 64)
		n = 64;
	for (i = 0; i < n; i++)
		snprintf(hex + i * 2, 3, "%02x", bytes[i]);
}

/* Mouse-up events leave the main thread so a held menu cannot stall it. */
static void
remote_view_send_async(struct remote_view *s, const char *arg)
{
	CFStringRef message =
		CFStringCreateWithCString(0, arg, kCFStringEncodingUTF8);
	CFStringRef port =
		!s->status_command && s->port ?
			CFStringCreateCopy(0, (CFStringRef)s->port) :
			0;
	mak4_wbox weak =
		s->status_command && s->weak ? (void *)CFRetain(s->weak) : 0;

	if (!message || (!weak && !port)) {
		if (message)
			CFRelease(message);
		if (weak)
			CFRelease(weak);
		if (port)
			CFRelease(port);
		return;
	}
	dispatch_async(weak ? dispatch_get_main_queue() : menu_action_queue(),
	               ^{
			 id view = weak ? mak4_wbox_load(weak) : 0;

			 if (weak) {
				 if (view) {
					 remote_view_send(view, "remote-input",
					                  (id)message);
					 CFRelease(view);
				 }
				 CFRelease(weak);
			 } else {
				 mak4_remote_command((id)port, "remote-input",
				                     (id)message);
				 CFRelease(port);
			 }
			 CFRelease(message);
		       });
}

/* Keyboard applets open the input-source menu instead of forwarding. */
static void
remote_view_keyboard_event(id view, struct remote_view *s, id event,
                           unsigned long type, CGPoint pt)
{
	if (type == 1 && CGRectContainsPoint(mak4_bounds(view), pt))
		remote_view_show_input_sources(view, MD(event, "timestamp"));
	else if ((type == 3 || type == 25) &&
	         CGRectContainsPoint(mak4_bounds(view), pt))
		remote_view_prepare_popup(s);
}

static void
remote_view_forward_event(id view, id event)
{
	struct remote_view *s = remote_view_data(view);
	CGPoint pt;
	double dy = 0, dx = 0;
	long clicks = 1, button = 0;
	unsigned key = 0;
	unsigned long type;
	uint64_t mask;
	char hex[129] = "-", arg[320];
	int precise;

	if (!remote_view_takes_input(s))
		return;
	pt = MSG2(CGPoint, view, "convertPoint:fromView:", CGPoint,
	          MSG(CGPoint, event, "locationInWindow"), id, 0);
	type = MSG(unsigned long, event, "type");
	if (remote_view_is_keyboard(s)) {
		remote_view_keyboard_event(view, s, event, type, pt);
		return;
	}
	if (type == 5 && !s->active &&
	    !MSG(unsigned long, CLS("NSEvent"), "pressedMouseButtons"))
		return;
	if (type == 1 || type == 3 || type == 25)
		remote_view_prepare_popup(s);
	mask = type < 64 ? 1ULL << type : 0;
	if (mask & 0x0a0000caULL)
		s->active = 1;
	if (type == 9)
		s->active = 0;
	if (type == 22) {
		precise = MB(event, "hasPreciseScrollingDeltas");
		dy = MSG_SEL(double, event,
		             precise ? MAK4_SEL("scrollingDeltaY") :
		                       MAK4_SEL("deltaY"));
		dx = MSG_SEL(double, event,
		             precise ? MAK4_SEL("scrollingDeltaX") :
		                       MAK4_SEL("deltaX"));
	} else if (mask & 0x600001eULL) {
		clicks = ML(event, "clickCount");
		button = ML(event, "buttonNumber");
	} else if (mask & 0x80000c0ULL) {
		button = ML(event, "buttonNumber");
	} else if (mask & 0x1c00ULL) {
		key = MSG(unsigned short, event, "keyCode");
	}
	if (type == 10 || type == 11)
		event_characters_hex(event, hex);
	snprintf(arg, sizeof(arg),
	         "%ld %lu %.3f %.3f %.6f %.3f %.3f %ld %ld %lu %u %s",
	         s->window, type, pt.x, pt.y, MD(event, "timestamp"), dy, dx,
	         clicks, button, MSG(unsigned long, event, "modifierFlags"),
	         key, hex);
	if (type == 8 || type == 9) {
		remote_view_send_async(s, arg);
		return;
	}
	remote_view_send(view, "remote-input", STR(arg));
}

static void
remote_view_clear_applet(id view, struct remote_view *s)
{
	tray_cell_free(s->cell);
	s->cell = 0;
	tray_expander_clear(MID(view, "layer"));
}

static void
remote_view_set_top_edge(id self, SEL cmd, BOOL top)
{
	struct remote_view *s = remote_view_data(self);
	int bottom = !top;

	(void)cmd;
	if (s->bottom == bottom)
		return;
	s->bottom = bottom;
	if (s->applet && mak4_eqs(s->applet, "controlcenter"))
		remote_view_draw(self);
}

static void
remote_view_set_port(id self, SEL cmd, id port)
{
	(void)cmd;
	mak4_assign_copy(&remote_view_data(self)->port, port);
}

static void
remote_view_set_applet_color(id self, SEL cmd, id color)
{
	(void)cmd;
	mak4_assign(&remote_view_data(self)->color, color);
}

static void
remote_view_set_status_command(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&remote_view_data(self)->status_command, block);
}

static void
remote_view_set_popup_prepare(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&remote_view_data(self)->popup_prepare, block);
}

static void
remote_view_set_popup_open(id self, SEL cmd, id block)
{
	(void)cmd;
	mak4_assign_block(&remote_view_data(self)->popup_open, block);
}

static int
surface_fills_bounds(id view, id surface, double scale)
{
	CGRect b = mak4_bounds(view);

	if (mak4_empty_rect(b))
		return 0;
	return IOSurfaceGetWidth((IOSurfaceRef)surface) ==
	               (size_t)ceil(b.size.width * scale) &&
	       IOSurfaceGetHeight((IOSurfaceRef)surface) ==
	               (size_t)ceil(b.size.height * scale);
}

static void
remote_view_set_pixels(id self, SEL cmd, id pixels)
{
	struct remote_view *s = remote_view_data(self);
	double scale = s->scale > 0 ? s->scale : 1, wscale;
	id layer;

	(void)cmd;
	if (s->pixels == pixels)
		return;
	mak4_assign(&s->pixels, pixels);
	remote_view_clear_applet(self, s);
	if (pixels) {
		MV1(self, "setWantsLayer:", BOOL, YES);
		wscale = window_scale(self);
		if (wscale > 0 && (s->scale <= 0 ||
		                   surface_fills_bounds(self, pixels, wscale)))
			scale = wscale;
	}
	if ((layer = MID(self, "layer"))) {
		set_layer_image(layer, pixels, kCAGravityCenter, scale);
		MV1(layer, "setMasksToBounds:", BOOL, YES);
	}
}

static void
remote_view_select_input_source(id self, SEL cmd, id item)
{
	(void)self;
	(void)cmd;
	TISSelectInputSource(
		(TISInputSourceRef)MID(item, "representedObject"));
}

static void
remote_view_forward(id self, SEL cmd, id event)
{
	(void)cmd;
	mak4_try_log("remote forward", ^{
	  remote_view_forward_event(self, event);
	});
}

static void
remote_view_hover(id self, SEL cmd, id event, int entered)
{
	struct remote_view *s = remote_view_data(self);

	if (s->applet) {
		s->hover = entered;
		if (!s->hover)
			s->active = 0;
		remote_view_draw(self);
		if (!s->raster)
			return;
	}
	remote_view_forward(self, cmd, event);
}

static void
remote_view_mouse_entered(id self, SEL cmd, id event)
{
	remote_view_hover(self, cmd, event, 1);
}

static void
remote_view_mouse_exited(id self, SEL cmd, id event)
{
	remote_view_hover(self, cmd, event, 0);
}

static void
remote_view_configure(id self, SEL cmd, id item, id pixels)
{
	struct remote_view *s = remote_view_data(self);
	mak4_wbox weak = s->weak;
	int had = remote_view_takes_input(s);
	id pid, applet, icon, layer;
	double scale = mak4_double(mak4_get(item, "scale"));

	(void)cmd;
	pid = mak4_get(item, "pid");
	s->owner = pid ? MSG(int, pid, "intValue") : 0;
	s->window = mak4_int(mak4_get(item, "window"));
	mak4_assign_copy(&s->port, string_or_nil(mak4_get(item, "port")));
	if (s->scale != scale) {
		s->scale = scale;
		if (s->pixels && !s->applet && (layer = MID(self, "layer")))
			MV1(layer, "setContentsScale:", CGFloat,
			    scale > 0 ? scale : 1);
	}
	s->raster = mak4_flag(mak4_get(item, "raster"));
	s->interactive = mak4_flag(mak4_get(item, "interactive"));
	if (had != remote_view_takes_input(s)) {
		MV(self, "updateTrackingAreas");
		MV1(self, "setTrayPress:", BOOL(^)(void),
		    remote_view_takes_input(s) ?
		            ^BOOL {
			      return remote_view_accessibility_press(weak, 0);
			    } :
		            0);
		MV1(self, "setTrayControlRequest:", BOOL(^)(id),
		    remote_view_takes_input(s) ?
		            ^BOOL(id control) {
			      return remote_view_accessibility_press(weak,
			                                             control);
			    } :
		            0);
	}
	applet = mak4_panel_tray_applet(item);
	if (s->applet != applet && !mak4_eq(s->applet, applet)) {
		mak4_assign_copy(&s->applet, applet);
		remote_view_clear_applet(self, s);
		if (!s->pixels && (layer = MID(self, "layer")))
			MV1(layer, "setContents:", id, 0);
	}
	icon = 0;
	if (s->applet && (!tray_applets_known(mak4_cstr(s->applet)) ||
	                  mak4_eqs(s->applet, "controlcenter")))
		icon = string_or_nil(mak4_get(item, "icon"));
	mak4_assign_copy(&s->icon, icon);
	mak4_assign_copy(&s->label,
	                 s->icon ? string_or_nil(mak4_get(item, "label")) : 0);
	remote_view_set_pixels(self, sel_registerName("setPixels:"),
	                       s->raster && !s->applet ? pixels : 0);
	mak4_tray_accessibility_metadata(self, item);
}

Class
mak4_remote_surface_view_class(void)
{
	static const struct mak4_method_desc methods[] = {
		{ "initWithFrame:", (IMP)remote_view_init, NULL },
		{ "hitTest:", (IMP)remote_view_hit_test, NULL },
		{ "acceptsFirstMouse:", (IMP)view_accepts_first_mouse, NULL },
		{ "isOpaque", (IMP)view_is_opaque, "B@:" },
		{ "wantsUpdateLayer", (IMP)view_wants_update_layer, "B@:" },
		{ "acceptsFirstResponder",
		  (IMP)remote_view_accepts_first_responder, "B@:" },
		{ "raster", (IMP)remote_view_is_raster, "B@:" },
		{ "interactive", (IMP)remote_view_is_interactive, "B@:" },
		{ "hasAppletLayer", (IMP)remote_view_has_applet_layer, "B@:" },
		{ "dealloc", (IMP)remote_view_dealloc, "v@:" },
		{ "updateLayer", (IMP)remote_view_update_layer, "v@:" },
		{ "updateTrackingAreas",
		  (IMP)remote_view_update_tracking_areas, "v@:" },
		{ "drawApplet", (IMP)remote_view_draw_applet, "v@:" },
		{ "owner", (IMP)remote_view_owner, "i@:" },
		{ "setOwner:", (IMP)remote_view_set_owner, "v@:i" },
		{ "sourceWindow", (IMP)remote_view_source_window, "q@:" },
		{ "setSourceWindow:", (IMP)remote_view_set_source_window,
		  "v@:q" },
		{ "setTopEdge:", (IMP)remote_view_set_top_edge, "v@:B" },
		{ "port", (IMP)remote_view_port, "@@:" },
		{ "pixels", (IMP)remote_view_pixels, "@@:" },
		{ "applet", (IMP)remote_view_applet, "@@:" },
		{ "statusCommand", (IMP)remote_view_status_command, "@?@:" },
		{ "popupPrepare", (IMP)remote_view_popup_prepare, "@?@:" },
		{ "popupOpen", (IMP)remote_view_popup_open, "@?@:" },
		{ "setStatusCommand:", (IMP)remote_view_set_status_command,
		  "v@:@?" },
		{ "setPopupPrepare:", (IMP)remote_view_set_popup_prepare,
		  "v@:@?" },
		{ "setPopupOpen:", (IMP)remote_view_set_popup_open, "v@:@?" },
		{ "setPort:", (IMP)remote_view_set_port, "v@:@" },
		{ "setPixels:", (IMP)remote_view_set_pixels, "v@:@" },
		{ "setAppletColor:", (IMP)remote_view_set_applet_color,
		  "v@:@" },
		{ "selectInputSource:", (IMP)remote_view_select_input_source,
		  "v@:@" },
		{ "mouseEntered:", (IMP)remote_view_mouse_entered, "v@:@" },
		{ "mouseExited:", (IMP)remote_view_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)remote_view_forward, "v@:@" },
		{ "mouseUp:", (IMP)remote_view_forward, "v@:@" },
		{ "mouseDragged:", (IMP)remote_view_forward, "v@:@" },
		{ "mouseMoved:", (IMP)remote_view_forward, "v@:@" },
		{ "rightMouseDown:", (IMP)remote_view_forward, "v@:@" },
		{ "rightMouseUp:", (IMP)remote_view_forward, "v@:@" },
		{ "rightMouseDragged:", (IMP)remote_view_forward, "v@:@" },
		{ "otherMouseDown:", (IMP)remote_view_forward, "v@:@" },
		{ "otherMouseUp:", (IMP)remote_view_forward, "v@:@" },
		{ "otherMouseDragged:", (IMP)remote_view_forward, "v@:@" },
		{ "scrollWheel:", (IMP)remote_view_forward, "v@:@" },
		{ "keyDown:", (IMP)remote_view_forward, "v@:@" },
		{ "keyUp:", (IMP)remote_view_forward, "v@:@" },
		{ "flagsChanged:", (IMP)remote_view_forward, "v@:@" },
		{ "appletShown", (IMP)remote_view_applet_shown, "r*@:" },
		{ "configureTrayItem:pixels:", (IMP)remote_view_configure,
		  "v@:@@" }
	};
	Class parent;

	if (remote_view_type.type)
		return remote_view_type.type;
	if (!(parent = mak4_tray_accessible_view_class()))
		return 0;
	return define_class(&remote_view_type, class_getName(parent),
	                    "MAK4RemoteSurfaceView",
	                    sizeof(struct remote_view), methods,
	                    sizeof(methods) / sizeof(*methods));
}
