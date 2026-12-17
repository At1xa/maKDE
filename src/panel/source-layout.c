#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "composition-cache.h"
#include "retired-keys.h"
#include "source-layout-state.h"
#include "source-layout.h"

extern id NSStringFromRect(CGRect);
extern id NSStringFromSize(CGSize);

static inline int
is_geometry_value(id value)
{
	return mkd_kind(value, "NSValue") && !mkd_kind(value, "NSNumber");
}

struct runtime_class {
	Class type;
	ptrdiff_t offset;
};

struct source_layouts {
	id sent;
	uint64_t generation;
};

struct composition_cache {
	id children, tray, color;
	double edge, spacing;
	CGRect area;
};

static struct runtime_class source_layouts_type, composition_cache_type;

static Class
define_class(struct runtime_class *rc, const char *super_name,
             const char *name, size_t size,
             const struct mkd_method_desc *methods, size_t count)
{
	if (!rc->type)
		rc->type = mkd_define_class(super_name, name, size, methods,
		                             count, &rc->offset);
	return rc->type;
}

static inline struct source_layouts *
source_layouts_data(id layouts)
{
	return mkd_class_data(layouts, source_layouts_type.offset);
}

static inline struct composition_cache *
composition_cache_data(id cache)
{
	return mkd_class_data(cache, composition_cache_type.offset);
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
mkd_retired_set_keys(CFDictionaryRef retired, CFSetRef current)
{
	return retired_keys(retired, current, 1);
}

CFDictionaryRef
mkd_layout_placement(CFTypeRef window, CFTypeRef frame, CFTypeRef scale,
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
mkd_layout_has_window(CFArrayRef placements, CFTypeRef window)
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
	mkd_assign(&source_layouts_data(self)->sent, 0);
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
		mkd_del(s->sent, port);
	s->generation++;
}

/* The frames of a layout as strings, for the wire. */
static id
source_layout_wire(id frames)
{
	id wire = MC("NSMutableArray", "new"), frame, encoded, v;
	unsigned long j, n = mkd_count(frames);

	for (j = 0; j < n; j++) {
		frame = mkd_at(frames, j);
		encoded = MID(frame, "mutableCopy");
		v = mkd_get(frame, "frame");
		if (is_geometry_value(v))
			mkd_put(encoded, "frame",
			         NSStringFromRect(MRECT(v, "rectValue")));
		v = mkd_get(frame, "cell");
		if (is_geometry_value(v))
			mkd_put(
				encoded, "cell",
				NSStringFromSize(MSG(CGSize, v, "sizeValue")));
		mkd_add(wire, encoded);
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
	n = mkd_count(keys);
	for (i = 0; i < n && generation == s->generation; i++) {
		port = mkd_at(keys, i);
		frames = MSG1(id, layouts, "objectForKey:", id, port);
		if (mkd_eq(MSG1(id, s->sent, "objectForKey:", id, port),
		            frames))
			continue;
		copy = MSG2(id, MID(CLS("NSArray"), "alloc"),
		            "initWithArray:copyItems:", id, frames, BOOL, YES);
		wire = source_layout_wire(frames);
		if (send && send(port, wire) && generation == s->generation &&
		    copy)
			mkd_set(s->sent, port, copy);
		CFRelease(wire);
		mkd_rel(copy);
	}
}

Class
mkd_source_layouts_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "dealloc", (IMP)source_layouts_dealloc, "v@:" },
		{ "clear", (IMP)source_layouts_clear, "v@:" },
		{ "forgetPort:", (IMP)source_layouts_forget_port, "v@:@" },
		{ "publish:sender:", (IMP)source_layouts_publish, "v@:@@?" }
	};

	return define_class(&source_layouts_type, "NSObject",
	                    "MKDSourceLayouts", sizeof(struct source_layouts),
	                    methods, sizeof(methods) / sizeof(*methods));
}

static void
composition_cache_dealloc(id self, SEL cmd)
{
	struct composition_cache *s = composition_cache_data(self);

	mkd_assign(&s->children, 0);
	mkd_assign(&s->tray, 0);
	mkd_assign(&s->color, 0);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static struct composition_cache *
composition_cache_get(id panel, int create)
{
	static const struct mkd_method_desc methods[] = {
		{ "dealloc", (IMP)composition_cache_dealloc, NULL }
	};
	SEL key = sel_registerName("mkdCompositionCache");
	id box;
	Class type;

	if (!panel)
		return 0;
	if (!(box = mkd_assoc(panel, key)) && create) {
		type = define_class(&composition_cache_type, "NSObject",
		                    "MKDCompositionCache_",
		                    sizeof(struct composition_cache), methods,
		                    1);
		if (!type || !(box = MID(MID((id)type, "alloc"), "init")))
			return 0;
		composition_cache_data(box)->edge = NAN;
		mkd_setassoc(panel, key, box);
		CFRelease(box);
	}
	return composition_cache_data(box);
}

int
mkd_panel_tray_changed(id panel, id tray, CGRect area, id color)
{
	struct composition_cache *s = composition_cache_get(panel, 1);

	if (!s)
		return 1;
	if (s->tray && (s->tray == tray || mkd_eq(s->tray, tray)) &&
	    CGRectEqualToRect(s->area, area) &&
	    (s->color == color || mkd_eq(s->color, color)))
		return 0;
	mkd_assign(&s->tray, tray);
	s->area = area;
	mkd_assign(&s->color, color);
	return 1;
}

id
mkd_panel_child(id panel, id key, id (^create)(void))
{
	struct composition_cache *s = composition_cache_get(panel, 0);
	id child = s && s->children ?
	                   MSG1(id, s->children, "objectForKey:", id, key) :
	                   0;
	id subs;
	unsigned long i, n;

	if (child && MID(child, "superview") == panel &&
	    mkd_eq(MID(child, "identifier"), key))
		return child;
	if (s && s->children)
		mkd_del(s->children, key);
	subs = MID(panel, "subviews");
	for (i = 0, n = mkd_count(subs); i < n; i++) {
		id sub = mkd_at(subs, i);
		if (mkd_eq(MID(sub, "identifier"), key)) {
			if ((s = composition_cache_get(panel, 1))) {
				if (!s->children)
					s->children = MC("NSMutableDictionary",
					                 "new");
				mkd_set(s->children, key, sub);
			}
			return sub;
		}
	}
	if (create && (child = create()) &&
	    (s = composition_cache_get(panel, 1))) {
		if (!s->children)
			s->children = MC("NSMutableDictionary", "new");
		MV1(child, "setIdentifier:", id, key);
		MV1(panel, "addSubview:", id, child);
		mkd_set(s->children, key, child);
	}
	return child;
}

void
mkd_panel_transfer_children(id from_panel, id to_panel, const char *prefix)
{
	struct composition_cache *fs, *ts;
	id keys, pfx, key, child, old;
	unsigned long i, n;

	if (!from_panel || !to_panel || from_panel == to_panel)
		return;
	fs = composition_cache_get(from_panel, 0);
	if (!fs || !fs->children)
		return;
	pfx = prefix ? STR(prefix) : 0;
	keys = mkd_copy(MID(fs->children, "allKeys"));
	n = mkd_count(keys);
	ts = composition_cache_get(to_panel, 1);
	for (i = 0; i < n; i++) {
		key = mkd_at(keys, i);
		if (pfx && !MSG1(BOOL, key, "hasPrefix:", id, pfx))
			continue;
		if (!(child = MSG1(id, fs->children, "objectForKey:", id,
		                   key)))
			continue;
		CFRetain(child);
		mkd_del(fs->children, key);
		if (ts) {
			if (!ts->children)
				ts->children =
					MC("NSMutableDictionary", "new");
			old = MSG1(id, ts->children, "objectForKey:", id, key);
			if (old && old != child) {
				if (MID(old, "superview") == to_panel)
					MV(old, "removeFromSuperview");
				mkd_del(ts->children, key);
			}
		}
		if (MID(child, "superview") != to_panel) {
			if (MID(child, "superview"))
				MV(child, "removeFromSuperview");
			MV1(to_panel, "addSubview:", id, child);
		}
		if (ts)
			mkd_set(ts->children, key, child);
		CFRelease(child);
	}
	CFRelease(keys);
}

void
mkd_panel_remove_children(id panel, id want)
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
		if (mkd_has(want, key) ||
		    !(child = MSG1(id, s->children, "objectForKey:", id, key)))
			continue;
		CFRetain(child);
		if (MID(child, "superview") == panel)
			MV(child, "removeFromSuperview");
		if (MSG1(id, s->children, "objectForKey:", id, key) == child)
			mkd_del(s->children, key);
		CFRelease(child);
	}
	CFRelease(retired);
}

void
mkd_panel_popup_set(id window, CGFloat edge, CGFloat spacing)
{
	struct composition_cache *s = composition_cache_get(window, 1);

	if (!s)
		return;
	s->edge = edge;
	s->spacing = spacing;
}

CGFloat
mkd_panel_popup_edge(id window)
{
	struct composition_cache *s = composition_cache_get(window, 0);

	return s ? s->edge : NAN;
}

CGFloat
mkd_panel_popup_spacing(id window)
{
	struct composition_cache *s = composition_cache_get(window, 0);

	return s ? s->spacing : 0;
}
