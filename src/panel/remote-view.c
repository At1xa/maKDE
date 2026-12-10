#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "../menubar/popup-anchor.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "remote-view.h"
#include "tray-accessibility.h"
#include "tray-applets.h"
#include "tray-expander.h"

/* AppKit / QuartzCore constants. */
enum {
	REDRAW_ON_DISPLAY = 1,
	EV_LEFT_DOWN = 1,
	EV_LEFT_UP = 2,
	EV_RIGHT_DOWN = 3,
	EV_RIGHT_UP = 4,
	EV_LEFT_DRAG = 6,
	EV_RIGHT_DRAG = 7,
	EV_KEY_DOWN = 10,
	EV_KEY_UP = 11,
	EV_FLAGS_CHANGED = 12,
	EV_SCROLL = 22,
	EV_OTHER_DOWN = 25,
	EV_OTHER_UP = 26,
	EV_OTHER_DRAG = 27,
	TRACK_OPTS = 0x01 | 0x02 | 0x80 | 0x200,
	UTF8_ENCODING = 4
};

typedef struct __TISInputSource *TISInputSourceRef;
extern const CFStringRef kTISPropertyInputSourceCategory;
extern const CFStringRef kTISCategoryKeyboardInputSource;
extern const CFStringRef kTISPropertyInputSourceIsSelectCapable;
extern const CFStringRef kTISPropertyLocalizedName;
extern CFArrayRef TISCreateInputSourceList(CFDictionaryRef properties,
                                           Boolean includeAllInstalled);
extern TISInputSourceRef TISCopyCurrentKeyboardInputSource(void);
extern void *TISGetInputSourceProperty(TISInputSourceRef inputSource,
                                       CFStringRef propertyKey);
extern OSStatus TISSelectInputSource(TISInputSourceRef inputSource);
extern const id kCAGravityCenter, kCAGravityResize;

struct rv_slot {
	uint64_t gen;
	id obj;
};

struct rv_data {
	TrayCell *cell;
	uint64_t token;
	pid_t owner;
	long source_window;
	id port;
	BOOL (^status_command)(const char *, id);
	id pixels;
	CGFloat pixels_scale;
	int raster;
	int interactive;
	CGFloat (^popup_edge)(void);
	id applet;
	id applet_icon;
	id applet_label;
	id applet_color;
	int applet_hovered;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class rv_class;
static ptrdiff_t rv_offset;
static struct rv_slot *rv_slots;
static size_t rv_slot_cap;
static uint64_t rv_next_gen;

static struct rv_data *
rv_state(id self)
{
	return (struct rv_data *)((char *)self + rv_offset);
}

static uint64_t
rv_token_register(id obj)
{
	size_t i, next_cap;
	struct rv_slot *grown;

	for (i = 0; i < rv_slot_cap; i++) {
		if (!rv_slots[i].obj) {
			rv_slots[i].gen = ++rv_next_gen;
			rv_slots[i].obj = obj;
			return rv_slots[i].gen;
		}
	}
	next_cap = rv_slot_cap ? rv_slot_cap * 2 : 16;
	grown = realloc(rv_slots, next_cap * sizeof(*grown));
	if (!grown)
		return 0;
	for (i = rv_slot_cap; i < next_cap; i++) {
		grown[i].gen = 0;
		grown[i].obj = nil;
	}
	rv_slots = grown;
	i = rv_slot_cap;
	rv_slot_cap = next_cap;
	rv_slots[i].gen = ++rv_next_gen;
	rv_slots[i].obj = obj;
	return rv_slots[i].gen;
}

static void
rv_token_clear(uint64_t token)
{
	size_t i;

	if (!token)
		return;
	for (i = 0; i < rv_slot_cap; i++) {
		if (rv_slots[i].gen == token) {
			rv_slots[i].gen = 0;
			rv_slots[i].obj = nil;
			return;
		}
	}
}

static id
rv_token_get(uint64_t token)
{
	size_t i;

	if (!token)
		return nil;
	for (i = 0; i < rv_slot_cap; i++) {
		if (rv_slots[i].gen == token)
			return rv_slots[i].obj;
	}
	return nil;
}

static void
assign_copy(id *field, id value)
{
	id copy = value ? MSG(id, value, "copy") : nil;

	mak4_assign(field, copy);
	if (copy)
		CFRelease(copy);
}

static void
assign_block(void *field, void *block)
{
	void **slot = field;
	void *copy = block ? Block_copy(block) : NULL;

	if (*slot)
		Block_release(*slot);
	*slot = copy;
}

static int
str_eq(id s, const char *lit)
{
	return s && MSG1(BOOL, s, "isEqual:", id, STR(lit));
}

static const char *
utf8(id s)
{
	return s ? MSG(const char *, s, "UTF8String") : NULL;
}

static id
opt_str(id v)
{
	return mak4_kind(v, "NSString") ? v : nil;
}

id
mak4_panel_tray_applet(id item)
{
	id applet = mak4_get(item, "applet");

	if (!mak4_kind(applet, "NSString"))
		return nil;
	return tray_applets_known(utf8(applet)) ||
	                       mak4_kind(mak4_get(item, "icon"), "NSString") ?
	               applet :
	               nil;
}

static id
rv_init_frame(id self, SEL cmd, CGRect frame)
{
	struct objc_super super = { self, mak4_tray_accessible_view_class() };

	self = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
		&super, cmd, frame);
	if (self) {
		rv_state(self)->token = rv_token_register(self);
		MSG1(void, self, "setWantsLayer:", BOOL, YES);
		MSG1(void, self, "setLayerContentsRedrawPolicy:", long,
		     REDRAW_ON_DISPLAY);
	}
	return self;
}

static void
rv_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_tray_accessible_view_class() };
	struct rv_data *s = rv_state(self);

	rv_token_clear(s->token);
	s->token = 0;
	tray_cell_free(s->cell);
	s->cell = NULL;
	mak4_assign(&s->port, nil);
	assign_block(&s->status_command, NULL);
	mak4_assign(&s->pixels, nil);
	assign_block(&s->popup_edge, NULL);
	mak4_assign(&s->applet, nil);
	mak4_assign(&s->applet_icon, nil);
	mak4_assign(&s->applet_label, nil);
	mak4_assign(&s->applet_color, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static BOOL
rv_no(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
rv_yes(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static void
rv_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static void
rv_forget_cell(id self)
{
	struct rv_data *s = rv_state(self);
	id layer = MSG(id, self, "layer");

	tray_cell_free(s->cell);
	s->cell = NULL;
	tray_expander_clear(layer);
	if (!s->pixels && layer)
		MSG1(void, layer, "setContents:", id, nil);
}

static pid_t
rv_get_owner(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->owner;
}

static void
rv_set_owner(id self, SEL cmd, pid_t owner)
{
	(void)cmd;
	rv_state(self)->owner = owner;
}

static long
rv_get_source_window(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->source_window;
}

static void
rv_set_source_window(id self, SEL cmd, long win)
{
	(void)cmd;
	rv_state(self)->source_window = win;
}

static id
rv_get_port(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->port;
}

static void
rv_set_port(id self, SEL cmd, id port)
{
	(void)cmd;
	assign_copy(&rv_state(self)->port, port);
}

static BOOL (^rv_get_status_cmd(id self, SEL cmd))(const char *, id)
{
	(void)cmd;
	return rv_state(self)->status_command;
}

static void
rv_set_status_cmd(id self, SEL cmd, BOOL (^block)(const char *, id))
{
	(void)cmd;
	assign_block(&rv_state(self)->status_command, block);
}

static BOOL
rv_send_status_cmd(id self, SEL cmd, const char *verb, id argument)
{
	struct rv_data *s = rv_state(self);
	BOOL (^cb)(const char *, id);
	BOOL ok;

	(void)cmd;
	if (s->status_command) {
		cb = Block_copy(s->status_command);
		ok = cb(verb, argument);
		Block_release(cb);
		return ok;
	}
	return mak4_remote_command(s->port, verb, argument) != 0;
}

static id
rv_get_pixels(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->pixels;
}

static void
rv_set_pixels(id self, SEL cmd, id pixels)
{
	struct rv_data *s = rv_state(self);
	id layer;

	(void)cmd;
	if (s->pixels == pixels)
		return;
	mak4_assign(&s->pixels, pixels);
	rv_forget_cell(self);
	if (pixels)
		MSG1(void, self, "setWantsLayer:", BOOL, YES);
	layer = MSG(id, self, "layer");
	if (layer) {
		MSG1(void, layer, "setContents:", id, pixels);
		MSG1(void, layer, "setContentsGravity:", id, kCAGravityCenter);
		MSG1(void, layer, "setContentsScale:", CGFloat,
		     s->pixels_scale > 0 ? s->pixels_scale : 1.0);
	}
}

static CGFloat
rv_get_pixels_scale(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->pixels_scale;
}

static void
rv_set_pixels_scale(id self, SEL cmd, CGFloat scale)
{
	struct rv_data *s = rv_state(self);
	id layer;

	(void)cmd;
	if (s->pixels_scale == scale)
		return;
	s->pixels_scale = scale;
	if (s->pixels && !s->applet && (layer = MSG(id, self, "layer")))
		MSG1(void, layer, "setContentsScale:", CGFloat,
		     scale > 0 ? scale : 1.0);
}

static int
rv_takes_input(struct rv_data *s)
{
	return s->raster || s->interactive;
}

static int
rv_local_keyboard(struct rv_data *s)
{
	return !mak4_length(s->port) && str_eq(s->applet, "keyboard");
}

static BOOL rv_show_input_sources(id self, SEL cmd);

static void
rv_update_input(id self)
{
	struct rv_data *s = rv_state(self);
	uint64_t token = s->token;

	MSG(void, self, "updateTrackingAreas");
	if (rv_takes_input(s)) {
		BOOL (^press)(void) = ^BOOL {
		  id v = rv_token_get(token);
		  struct rv_data *vs;

		  if (!v)
			  return NO;
		  vs = rv_state(v);
		  if (rv_local_keyboard(vs))
			  return rv_show_input_sources(v, NULL);
		  return rv_send_status_cmd(
			  v, NULL, "remote-ax",
			  MSG(id, mak4_integer(vs->source_window),
			      "stringValue"));
		};
		BOOL (^req)(id) = ^BOOL(id identity) {
		  id v = rv_token_get(token);

		  return v &&
			 rv_send_status_cmd(v, NULL, "remote-ax",
			                    mak4_tray_accessibility_command(
						    rv_state(v)->source_window,
						    identity));
		};

		MSG1(void, self, "setTrayPress:", BOOL (^)(void), press);
		MSG1(void, self, "setTrayControlRequest:", BOOL (^)(id), req);
	} else {
		MSG1(void, self, "setTrayPress:", void *, NULL);
		MSG1(void, self, "setTrayControlRequest:", void *, NULL);
	}
}

static BOOL
rv_get_raster(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->raster != 0;
}

static void
rv_set_raster(id self, SEL cmd, BOOL raster)
{
	struct rv_data *s = rv_state(self);
	int had_input = rv_takes_input(s);

	(void)cmd;
	if (s->raster != (raster != 0)) {
		s->raster = raster != 0;
		if (had_input != rv_takes_input(s))
			rv_update_input(self);
	}
}

static BOOL
rv_get_interactive(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->interactive != 0;
}

static void
rv_set_interactive(id self, SEL cmd, BOOL interactive)
{
	struct rv_data *s = rv_state(self);
	int had_input = rv_takes_input(s);

	(void)cmd;
	if (s->interactive != (interactive != 0)) {
		s->interactive = interactive != 0;
		if (had_input != rv_takes_input(s))
			rv_update_input(self);
	}
}

static CGFloat (^rv_get_popup_edge(id self, SEL cmd))(void)
{
	(void)cmd;
	return rv_state(self)->popup_edge;
}

static void
rv_set_popup_edge(id self, SEL cmd, CGFloat (^block)(void))
{
	(void)cmd;
	assign_block(&rv_state(self)->popup_edge, block);
}

static id
rv_get_applet(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->applet;
}

static void
rv_set_applet(id self, SEL cmd, id applet)
{
	struct rv_data *s = rv_state(self);

	(void)cmd;
	if (s->applet == applet ||
	    (s->applet && MSG1(BOOL, s->applet, "isEqual:", id, applet)))
		return;
	assign_copy(&s->applet, applet);
	rv_forget_cell(self);
}

static id
rv_get_applet_icon(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->applet_icon;
}

static void
rv_set_applet_icon(id self, SEL cmd, id icon)
{
	(void)cmd;
	assign_copy(&rv_state(self)->applet_icon, icon);
}

static id
rv_get_applet_label(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->applet_label;
}

static void
rv_set_applet_label(id self, SEL cmd, id label)
{
	(void)cmd;
	assign_copy(&rv_state(self)->applet_label, label);
}

static id
rv_get_applet_color(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->applet_color;
}

static void
rv_set_applet_color(id self, SEL cmd, id color)
{
	(void)cmd;
	mak4_assign(&rv_state(self)->applet_color, color);
}

static BOOL
rv_get_applet_hovered(id self, SEL cmd)
{
	(void)cmd;
	return rv_state(self)->applet_hovered != 0;
}

static void
rv_set_applet_hovered(id self, SEL cmd, BOOL hovered)
{
	(void)cmd;
	rv_state(self)->applet_hovered = hovered != 0;
}

static const char *
rv_applet_shown(id self, SEL cmd)
{
	struct rv_data *s = rv_state(self);

	(void)cmd;
	if (str_eq(s->applet, "controlcenter"))
		return str_eq(s->applet_icon, "arrow-up") ? "arrow-up" :
		                                            "arrow-down";
	if (s->cell)
		return tray_cell_icon(s->cell);
	return s->applet_icon ? utf8(s->applet_icon) : "";
}

static BOOL
rv_has_applet_layer(id self, SEL cmd)
{
	struct rv_data *s = rv_state(self);
	id layer;

	(void)cmd;
	if (!s->applet || !(layer = MSG(id, self, "layer")))
		return NO;
	return MSG(id, layer, "contents") != nil ||
	       (str_eq(s->applet, "controlcenter") &&
	        mak4_count(MSG(id, layer, "sublayers")) > 0);
}

static void
rv_configure_tray_item(id self, SEL cmd, id item, id pixels)
{
	struct rv_data *s = rv_state(self);
	id v;

	(void)cmd;
	v = mak4_get(item, "pid");
	s->owner = v ? MSG(int, v, "intValue") : 0;
	v = mak4_get(item, "window");
	s->source_window = v ? MSG(long, v, "integerValue") : 0;
	assign_copy(&s->port, opt_str(mak4_get(item, "port")));
	rv_set_pixels_scale(self, NULL, mak4_double(mak4_get(item, "scale")));
	rv_set_raster(self, NULL, mak4_flag(mak4_get(item, "raster")));
	rv_set_interactive(self, NULL,
	                   mak4_flag(mak4_get(item, "interactive")));
	rv_set_applet(self, NULL, mak4_panel_tray_applet(item));
	assign_copy(&s->applet_icon,
	            s->applet ? opt_str(mak4_get(item, "icon")) : nil);
	if (s->applet && tray_applets_known(utf8(s->applet)) &&
	    !str_eq(s->applet, "controlcenter"))
		assign_copy(&s->applet_icon, nil);
	assign_copy(&s->applet_label,
	            s->applet_icon ? opt_str(mak4_get(item, "label")) : nil);
	rv_set_pixels(self, NULL, s->raster && !s->applet ? pixels : nil);
	mak4_tray_accessibility_metadata(self, item);
}

static void
rv_draw_applet(id self, SEL cmd)
{
	struct rv_data *s = rv_state(self);
	CGRect bounds;
	CGFloat scale, win_scale;
	CGImageRef image;
	CGColorRef color;
	id win, layer;

	(void)cmd;
	bounds = MSG(CGRect, self, "bounds");
	if (!s->applet || CGRectIsEmpty(bounds))
		return;
	win = MSG(id, self, "window");
	win_scale = win ? MSG(CGFloat, win, "backingScaleFactor") : 0;
	scale = win_scale > 0 ? win_scale :
	                        (s->pixels_scale > 0 ? s->pixels_scale : 1.0);
	if (str_eq(s->applet, "controlcenter")) {
		MSG1(void, self, "setWantsLayer:", BOOL, YES);
		layer = MSG(id, self, "layer");
		if (layer && MSG(id, layer, "contents"))
			MSG1(void, layer, "setContents:", id, nil);
		tray_expander_show(
			layer, bounds.size.width, bounds.size.height, scale,
			str_eq(s->applet_icon, "arrow-up"), s->applet_hovered);
		return;
	}
	if (!s->cell && !(s->cell = tray_cell_new()))
		return;
	color = s->applet_color ? MSG(CGColorRef, s->applet_color, "CGColor") :
	                          NULL;
	image = tray_cell_draw(s->cell, utf8(s->applet), utf8(s->applet_icon),
	                       utf8(s->applet_label), bounds.size.width,
	                       bounds.size.height, scale, s->applet_hovered,
	                       color);
	if (!image)
		return;
	MSG1(void, self, "setWantsLayer:", BOOL, YES);
	layer = MSG(id, self, "layer");
	if (layer) {
		MSG1(void, layer, "setContents:", id, (id)image);
		MSG1(void, layer, "setContentsGravity:", id, kCAGravityResize);
		MSG1(void, layer, "setContentsScale:", CGFloat, scale);
	}
	CGImageRelease(image);
}

static BOOL
rv_accepts_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static BOOL
rv_accepts_first_responder(id self, SEL cmd)
{
	(void)cmd;
	return rv_takes_input(rv_state(self)) != 0;
}

static id
rv_hit_test(id self, SEL cmd, CGPoint point)
{
	(void)cmd;
	return rv_takes_input(rv_state(self)) &&
	                       CGRectContainsPoint(MSG(CGRect, self, "frame"),
	                                           point) ?
	               self :
	               nil;
}

static void
rv_select_input_source(id self, SEL cmd, id item)
{
	(void)self;
	(void)cmd;
	TISSelectInputSource(
		(TISInputSourceRef)MSG(id, item, "representedObject"));
}

static void
log_exception(id exc, void *ctx)
{
	const char *where = ctx;
	id reason = exc ? MSG(id, exc, "reason") : nil;
	const char *text = utf8(reason);

	fprintf(stderr, "Panel exception (%s): %s\n", where,
	        text ? text : "unknown");
}

struct input_sources_ctx {
	id self;
	BOOL result;
};

static void
show_input_sources_body(void *ctx)
{
	struct input_sources_ctx *c = ctx;
	id self = c->self;
	struct rv_data *s = rv_state(self);
	const void *keys[2] = { kTISPropertyInputSourceCategory,
	                        kTISPropertyInputSourceIsSelectCapable };
	const void *vals[2] = { kTISCategoryKeyboardInputSource,
	                        kCFBooleanTrue };
	CFDictionaryRef filter;
	id sources __attribute__((cleanup(mak4_releasing))) = nil;
	id current __attribute__((cleanup(mak4_releasing))) = nil;
	id menu __attribute__((cleanup(mak4_releasing))) = nil;
	id win, scr, source, title, item;
	unsigned long i, n;
	CGRect bounds, slot, sframe;
	CGSize msize;
	CGFloat edge;

	filter = CFDictionaryCreate(NULL, keys, vals, 2,
	                            &kCFTypeDictionaryKeyCallBacks,
	                            &kCFTypeDictionaryValueCallBacks);
	if (filter) {
		sources = (id)TISCreateInputSourceList(filter, false);
		CFRelease(filter);
	}
	current = (id)TISCopyCurrentKeyboardInputSource();
	win = MSG(id, self, "window");
	scr = win ? MSG(id, win, "screen") : nil;
	if (!mak4_count(sources) || !scr || !s->popup_edge)
		return;
	menu = MSG(id, CLS("NSMenu"), "new");
	n = mak4_count(sources);
	for (i = 0; i < n; i++) {
		source = mak4_at(sources, i);
		title = (id)TISGetInputSourceProperty(
			(TISInputSourceRef)source, kTISPropertyLocalizedName);
		if (!mak4_length(title))
			continue;
		item = MSG3(id, menu,
		            "addItemWithTitle:action:keyEquivalent:", id,
		            title, SEL, sel_registerName("selectInputSource:"),
		            id, STR(""));
		MSG1(void, item, "setTarget:", id, self);
		MSG1(void, item, "setRepresentedObject:", id, source);
		MSG1(void, item, "setState:", long,
		     current &&MSG1(BOOL, source, "isEqual:", id, current) ?
		             1 :
		             0);
	}
	if (!MSG(long, menu, "numberOfItems"))
		return;
	bounds = MSG(CGRect, self, "bounds");
	slot = MSG1(CGRect, win, "convertRectToScreen:", CGRect,
	            MSG2(CGRect, self, "convertRect:toView:", CGRect, bounds,
	                 id, nil));
	mak4_popup_menu_prepare(menu);
	msize = MSG(CGSize, menu, "size");
	edge = s->popup_edge();
	sframe = MSG(CGRect, scr, "frame");
	c->result =
		mak4_popup_menu_present(
			menu, CGRectGetMidX(slot) - msize.width / 2.0, edge,
			CGRectGetMidY(slot) >= CGRectGetMidY(sframe)) != 0;
}

static void
log_sources_exception(id exc, void *ctx)
{
	(void)ctx;
	log_exception(exc, "showInputSources");
}

static BOOL
rv_show_input_sources(id self, SEL cmd)
{
	struct input_sources_ctx ctx = { self, NO };

	(void)cmd;
	if (mak4_try_catch(show_input_sources_body, &ctx,
	                   log_sources_exception))
		return NO;
	return ctx.result;
}

static void
rv_update_tracking_areas(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_tray_accessible_view_class() };
	id areas = MSG(id, self, "trackingAreas"), area, raw;
	unsigned long i, n = mak4_count(areas);

	for (i = 0; i < n; i++) {
		area = mak4_at(areas, i);
		if (MSG(id, area, "owner") == self)
			MSG1(void, self, "removeTrackingArea:", id, area);
	}
	if (rv_takes_input(rv_state(self))) {
		raw = MSG(id, CLS("NSTrackingArea"), "alloc");
		area = MSG4(id, raw,
		            "initWithRect:options:owner:userInfo:", CGRect,
		            CGRectZero, unsigned long, TRACK_OPTS, id, self,
		            id, nil);
		MSG1(void, self, "addTrackingArea:", id, area);
		CFRelease(area);
	}
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
hex_characters(id event, char out[129])
{
	unsigned long type = MSG(unsigned long, event, "type");
	id chars, data;
	const unsigned char *bytes;
	unsigned long i, n;

	out[0] = '-';
	out[1] = '\0';
	if (type != EV_KEY_DOWN && type != EV_KEY_UP)
		return;
	chars = MSG(id, event, "characters");
	if (!mak4_length(chars))
		return;
	data = MSG1(id, chars, "dataUsingEncoding:", unsigned long,
	            UTF8_ENCODING);
	n = data ? MSG(unsigned long, data, "length") : 0;
	if (!n)
		return;
	bytes = MSG(const unsigned char *, data, "bytes");
	if (n > 64)
		n = 64;
	for (i = 0; i < n; i++)
		snprintf(out + i * 2, 3, "%02x", bytes[i]);
}

struct forward_ctx {
	id self;
	id event;
};

static void
forward_body(void *ctx)
{
	struct forward_ctx *c = ctx;
	id self = c->self, event = c->event;
	struct rv_data *s = rv_state(self);
	CGPoint point;
	double dy = 0, dx = 0, ts;
	long clicks = 1, button = 0;
	unsigned keycode = 0;
	unsigned long type, mods;
	char hex[129], arg[320];

	if (!rv_takes_input(s))
		return;
	point = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	             MSG(CGPoint, event, "locationInWindow"), id, nil);
	type = MSG(unsigned long, event, "type");
	if (rv_local_keyboard(s)) {
		if (type == EV_LEFT_UP &&
		    CGRectContainsPoint(MSG(CGRect, self, "bounds"), point))
			rv_show_input_sources(self, NULL);
		return;
	}
	switch (type) {
	case EV_SCROLL:
		if (MSG(BOOL, event, "hasPreciseScrollingDeltas")) {
			dy = MSG(CGFloat, event, "scrollingDeltaY");
			dx = MSG(CGFloat, event, "scrollingDeltaX");
		} else {
			dy = MSG(CGFloat, event, "deltaY");
			dx = MSG(CGFloat, event, "deltaX");
		}
		break;
	case EV_LEFT_DOWN:
	case EV_LEFT_UP:
	case EV_RIGHT_DOWN:
	case EV_RIGHT_UP:
	case EV_OTHER_DOWN:
	case EV_OTHER_UP:
		clicks = MSG(long, event, "clickCount");
		button = MSG(long, event, "buttonNumber");
		break;
	case EV_LEFT_DRAG:
	case EV_RIGHT_DRAG:
	case EV_OTHER_DRAG:
		button = MSG(long, event, "buttonNumber");
		break;
	case EV_KEY_DOWN:
	case EV_KEY_UP:
	case EV_FLAGS_CHANGED:
		keycode = MSG(unsigned short, event, "keyCode");
		break;
	default:
		break;
	}
	ts = MSG(double, event, "timestamp");
	mods = MSG(unsigned long, event, "modifierFlags");
	hex_characters(event, hex);
	snprintf(arg, sizeof(arg),
	         "%ld %lu %.3f %.3f %.6f %.3f %.3f %ld %ld %lu %u %s",
	         s->source_window, type, point.x, point.y, ts, dy, dx, clicks,
	         button, mods, keycode, hex);
	rv_send_status_cmd(self, NULL, "remote-input", STR(arg));
}

static void
log_forward_exception(id exc, void *ctx)
{
	(void)ctx;
	log_exception(exc, "remote forward");
}

static void
rv_forward(id self, SEL cmd, id event)
{
	struct forward_ctx ctx = { self, event };

	(void)cmd;
	mak4_try_catch(forward_body, &ctx, log_forward_exception);
}

static void
rv_hover_changed(id self, BOOL hovered, id event)
{
	struct rv_data *s = rv_state(self);

	if (s->applet) {
		s->applet_hovered = hovered != 0;
		rv_draw_applet(self, NULL);
	}
	rv_forward(self, NULL, event);
}

static void
rv_mouse_entered(id self, SEL cmd, id event)
{
	(void)cmd;
	rv_hover_changed(self, YES, event);
}

static void
rv_mouse_exited(id self, SEL cmd, id event)
{
	(void)cmd;
	rv_hover_changed(self, NO, event);
}

static Class
init_rv_class(void *stub, uintptr_t arg)
{
	static const char *const fwd_sels[] = { "mouseDown:",
	                                        "mouseUp:",
	                                        "mouseDragged:",
	                                        "mouseMoved:",
	                                        "rightMouseDown:",
	                                        "rightMouseUp:",
	                                        "rightMouseDragged:",
	                                        "otherMouseDown:",
	                                        "otherMouseUp:",
	                                        "otherMouseDragged:",
	                                        "scrollWheel:",
	                                        "keyDown:",
	                                        "keyUp:",
	                                        "flagsChanged:" };
	Class type, parent;
	size_t i;

	(void)stub;
	(void)arg;
	if (rv_class)
		return rv_class;
	if ((type = objc_lookUpClass("MAK4RemoteSurfaceView"))) {
		rv_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		rv_class = type;
		return type;
	}
	parent = mak4_tray_accessible_view_class();
	if (!parent)
		return Nil;
	type = objc_allocateClassPair(parent, "MAK4RemoteSurfaceView", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct rv_data),
	                     "{Mak4RemoteSurfaceView=}") ||
	    !mak4_class_method(type, "initWithFrame:", (IMP)rv_init_frame,
	                       NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)rv_dealloc, NULL) ||
	    !mak4_class_method(type, "isOpaque", (IMP)rv_no, NULL) ||
	    !mak4_class_method(type, "wantsUpdateLayer", (IMP)rv_yes, NULL) ||
	    !mak4_class_method(type, "updateLayer", (IMP)rv_update_layer,
	                       NULL) ||
	    !mak4_class_method(type, "owner", (IMP)rv_get_owner, "i@:") ||
	    !mak4_class_method(type, "setOwner:", (IMP)rv_set_owner, "v@:i") ||
	    !mak4_class_method(type, "sourceWindow", (IMP)rv_get_source_window,
	                       "q@:") ||
	    !mak4_class_method(type, "setSourceWindow:",
	                       (IMP)rv_set_source_window, "v@:q") ||
	    !mak4_class_method(type, "port", (IMP)rv_get_port, "@@:") ||
	    !mak4_class_method(type, "setPort:", (IMP)rv_set_port, "v@:@") ||
	    !mak4_class_method(type, "statusCommand", (IMP)rv_get_status_cmd,
	                       "@?@:") ||
	    !mak4_class_method(type, "setStatusCommand:",
	                       (IMP)rv_set_status_cmd, "v@:@?") ||
	    !mak4_class_method(type, "sendStatusCommand:argument:",
	                       (IMP)rv_send_status_cmd, "B@:*@") ||
	    !mak4_class_method(type, "pixels", (IMP)rv_get_pixels, "@@:") ||
	    !mak4_class_method(type, "setPixels:", (IMP)rv_set_pixels,
	                       "v@:@") ||
	    !mak4_class_method(type, "pixelsScale", (IMP)rv_get_pixels_scale,
	                       "d@:") ||
	    !mak4_class_method(type, "setPixelsScale:",
	                       (IMP)rv_set_pixels_scale, "v@:d") ||
	    !mak4_class_method(type, "raster", (IMP)rv_get_raster, "B@:") ||
	    !mak4_class_method(type, "setRaster:", (IMP)rv_set_raster,
	                       "v@:B") ||
	    !mak4_class_method(type, "interactive", (IMP)rv_get_interactive,
	                       "B@:") ||
	    !mak4_class_method(type, "setInteractive:",
	                       (IMP)rv_set_interactive, "v@:B") ||
	    !mak4_class_method(type, "popupEdge", (IMP)rv_get_popup_edge,
	                       "@?@:") ||
	    !mak4_class_method(type, "setPopupEdge:", (IMP)rv_set_popup_edge,
	                       "v@:@?") ||
	    !mak4_class_method(type, "applet", (IMP)rv_get_applet, "@@:") ||
	    !mak4_class_method(type, "setApplet:", (IMP)rv_set_applet,
	                       "v@:@") ||
	    !mak4_class_method(type, "appletIcon", (IMP)rv_get_applet_icon,
	                       "@@:") ||
	    !mak4_class_method(type, "setAppletIcon:", (IMP)rv_set_applet_icon,
	                       "v@:@") ||
	    !mak4_class_method(type, "appletLabel", (IMP)rv_get_applet_label,
	                       "@@:") ||
	    !mak4_class_method(type, "setAppletLabel:",
	                       (IMP)rv_set_applet_label, "v@:@") ||
	    !mak4_class_method(type, "appletColor", (IMP)rv_get_applet_color,
	                       "@@:") ||
	    !mak4_class_method(type, "setAppletColor:",
	                       (IMP)rv_set_applet_color, "v@:@") ||
	    !mak4_class_method(type, "appletHovered",
	                       (IMP)rv_get_applet_hovered, "B@:") ||
	    !mak4_class_method(type, "setAppletHovered:",
	                       (IMP)rv_set_applet_hovered, "v@:B") ||
	    !mak4_class_method(type, "appletShown", (IMP)rv_applet_shown,
	                       "r*@:") ||
	    !mak4_class_method(type, "configureTrayItem:pixels:",
	                       (IMP)rv_configure_tray_item, "v@:@@") ||
	    !mak4_class_method(type, "hasAppletLayer",
	                       (IMP)rv_has_applet_layer, "B@:") ||
	    !mak4_class_method(type, "drawApplet", (IMP)rv_draw_applet,
	                       "v@:") ||
	    !mak4_class_method(type, "acceptsFirstMouse:",
	                       (IMP)rv_accepts_first_mouse, NULL) ||
	    !mak4_class_method(type, "acceptsFirstResponder",
	                       (IMP)rv_accepts_first_responder, NULL) ||
	    !mak4_class_method(type, "hitTest:", (IMP)rv_hit_test, NULL) ||
	    !mak4_class_method(type, "selectInputSource:",
	                       (IMP)rv_select_input_source, "v@:@") ||
	    !mak4_class_method(type, "showInputSources",
	                       (IMP)rv_show_input_sources, "B@:") ||
	    !mak4_class_method(type, "updateTrackingAreas",
	                       (IMP)rv_update_tracking_areas, NULL) ||
	    !mak4_class_method(type, "forward:", (IMP)rv_forward, "v@:@") ||
	    !mak4_class_method(type, "mouseEntered:", (IMP)rv_mouse_entered,
	                       NULL) ||
	    !mak4_class_method(type, "mouseExited:", (IMP)rv_mouse_exited,
	                       NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	for (i = 0; i < sizeof(fwd_sels) / sizeof(*fwd_sels); i++) {
		if (!mak4_class_method(type, fwd_sels[i], (IMP)rv_forward,
		                       NULL)) {
			objc_disposeClassPair(type);
			return Nil;
		}
	}
	objc_registerClassPair(type);
	rv_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	rv_class = type;
	return type;
}

Class
mak4_remote_surface_view_class(void)
{
	return init_rv_class(NULL, 0);
}

const struct objc_class_stub mak4_remote_surface_view_stub __asm(
	"_OBJC_CLASS_$_MAK4RemoteSurfaceView") = { 1, init_rv_class };
