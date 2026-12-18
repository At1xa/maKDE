#include <Block.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <QuartzCore/CATransform3D.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/popup-anchor.h"
#include "../menubar/popup-place.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "composition-cache.h"
#include "global-menu-widget.h"
#include "tray-accessibility.h"
#include "tray-applets.h"
#include "tray-item-view.h"
#include "view-util.h"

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
extern const id kCAGravityCenter, kCAGravityResize;

struct remote_view {
	TrayCell *cell;
	mkd_wbox weak;
	pid_t owner;
	long window;
	id port, pixels, applet, icon, label, color;
	double scale;
	int raster, interactive, hover, bottom, active;
	int press_state, release_pending;
	uint64_t press_gen;
	BOOL (^status_command)(const char *, id);
	void (^popup_prepare)(pid_t, uint64_t);
	BOOL (^popup_open)(id, double);
};

static struct runtime_class remote_view_type;
static CFArrayRef input_source_cache;
static int input_source_observed;

static inline struct remote_view *
remote_view_data(id view)
{
	return mkd_class_data(view, remote_view_type.offset);
}

static inline id
string_or_nil(id value)
{
	return mkd_kind(value, "NSString") ? value : 0;
}

static inline int
remote_view_takes_input(const struct remote_view *s)
{
	return s->raster || s->interactive;
}

static inline int
remote_view_is_keyboard(const struct remote_view *s)
{
	return !mkd_length(s->port) && mkd_eqs(s->applet, "keyboard");
}

static inline int
remote_view_arrow_up(const struct remote_view *s)
{
	return s->icon ? mkd_eqs(s->icon, "arrow-up") : s->bottom;
}

static dispatch_queue_t
remote_input_queue(void)
{
	static dispatch_queue_t q;
	static dispatch_once_t once;

	dispatch_once(&once, ^{
	  q = dispatch_queue_create("org.makde.remote-input",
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

void
mkd_tray_item_view_trim_caches(void)
{
	mkd_global_menu_widget_trim_caches();
	if (input_source_cache) {
		CFRelease(input_source_cache);
		input_source_cache = 0;
	}
}

static double
window_scale(id view)
{
	id w = MID(view, "window");

	return w ? MD(w, "backingScaleFactor") : 0;
}

id
mkd_panel_tray_widget(id item)
{
	id applet = mkd_get(item, "applet");

	if (!mkd_kind(applet, "NSString"))
		return 0;
	if (tray_applets_known(mkd_cstr(applet)) ||
	    mkd_kind(mkd_get(item, "icon"), "NSString"))
		return applet;
	return 0;
}

static id
remote_view_init(id self, SEL cmd, CGRect frame)
{
	self = MSUPER1(id, self, mkd_tray_accessible_view_class(), cmd,
	               CGRect, frame);
	if (!self)
		return 0;
	mkd_view_enable_layer(self);
	remote_view_data(self)->weak = mkd_wbox_new(self);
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
	       (mkd_eqs(s->applet, "controlcenter") &&
	        mkd_count(MID(layer, "sublayers")) > 0);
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
	    CGRectContainsPoint(mkd_frame(self), point))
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

static const char *
remote_view_applet_shown(id self, SEL cmd)
{
	struct remote_view *s = remote_view_data(self);

	(void)cmd;
	if (mkd_eqs(s->applet, "controlcenter"))
		return remote_view_arrow_up(s) ? "arrow-up" : "arrow-down";
	if (s->cell)
		return tray_cell_icon(s->cell);
	if (s->icon)
		return mkd_cstr(s->icon);
	return "";
}

static BOOL
remote_view_send(id view, const char *verb, id arg)
{
	struct remote_view *s = remote_view_data(view);

	if (s->status_command)
		return s->status_command(verb, arg);
	return mkd_remote_command(s->port, verb, arg) != 0;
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
mkd_tray_item_is_local_keyboard(id view)
{
	if (!view || !remote_view_type.type ||
	    !MSG1(BOOL, view, "isKindOfClass:", id, (id)remote_view_type.type))
		return 0;
	return remote_view_is_keyboard(remote_view_data(view)) != 0;
}

id
mkd_tray_item_keyboard_popup(id view, struct mkd_popup_anchor *anchor_out)
{
	id sources, window, res;
	id __attribute__((cleanup(mkd_releasing))) current = 0;
	id __attribute__((cleanup(mkd_releasing))) menu = 0;
	unsigned long i, n;

	if (!mkd_tray_item_is_local_keyboard(view))
		return 0;
	sources = (id)input_sources();
	window = MID(view, "window");
	if (!mkd_count(sources) || !window)
		return 0;
	current = (id)TISCopyCurrentKeyboardInputSource();
	menu = MC("NSMenu", "new");
	n = mkd_count(sources);
	for (i = 0; i < n; i++) {
		id source = mkd_at(sources, i), item;
		id title = (id)TISGetInputSourceProperty(
			(TISInputSourceRef)source, kTISPropertyLocalizedName);

		if (!mkd_length(title))
			continue;
		item = MSG3(id, menu,
		            "addItemWithTitle:action:keyEquivalent:", id,
		            title, SEL, MKD_SEL("selectInputSource:"), id,
		            STR(""));
		MV1(item, "setTarget:", id, view);
		MV1(item, "setRepresentedObject:", id, source);
		MV1(item, "setState:", long, mkd_eq(source, current) ? 1 : 0);
	}
	if (!ML(menu, "numberOfItems"))
		return 0;
	if (anchor_out &&
	    !mkd_popup_view_anchor(view, mkd_panel_popup_edge(window),
	                            mkd_panel_popup_spacing(window),
	                            anchor_out))
		return 0;
	res = mkd_ar(menu);
	menu = 0;
	return res;
}

static BOOL
remote_view_show_input_sources(id view, double timestamp)
{
	__block BOOL res = NO;

	mkd_try_log("showInputSources", ^{
	  struct remote_view *s = remote_view_data(view);
	  struct mkd_popup_anchor anchor;
	  id menu;

	  if (s->popup_open) {
		  BOOL (^open)(id, double) = Block_copy(s->popup_open);

		  res = open(view, timestamp);
		  Block_release(open);
		  return;
	  }
	  memset(&anchor, 0, sizeof(anchor));
	  if (!(menu = mkd_tray_item_keyboard_popup(view, &anchor)))
		  return;
	  res = mkd_popup_menu_present_anchored(menu, &anchor) != 0;
	});
	return res;
}

/* The tray's press (control nil) or accessibility control request. */
static BOOL
remote_view_accessibility_press(mkd_wbox weak, id control)
{
	id view = mkd_wbox_load(weak), cmd;
	struct remote_view *s;
	BOOL r;

	if (!view)
		return NO;
	s = remote_view_data(view);
	if (control)
		cmd = mkd_tray_accessibility_command(s->window, control);
	else
		cmd = MID(mkd_integer(s->window), "stringValue");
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

static CATransform3D
tray_item_scale_xform(id layer, CGSize sz, double s)
{
	CGPoint ap = layer ? MSG(CGPoint, layer, "anchorPoint") :
	                     CGPointMake(0.5, 0.5);
	CATransform3D t = { 0 };

	t.m11 = s;
	t.m22 = s;
	t.m33 = 1.0;
	t.m44 = 1.0;
	t.m41 = (1.0 - s) * (0.5 - ap.x) * sz.width;
	t.m42 = (1.0 - s) * (0.5 - ap.y) * sz.height;
	return t;
}

static id
tray_item_timing(float x1, float y1, float x2, float y2)
{
	static struct {
		float p[4];
		id tf;
	} cache[4];
	size_t i;

	for (i = 0; i < 4; i++) {
		if (cache[i].tf && cache[i].p[0] == x1 &&
		    cache[i].p[1] == y1 && cache[i].p[2] == x2 &&
		    cache[i].p[3] == y2)
			return cache[i].tf;
		if (!cache[i].tf) {
			id tf = MSG4(id, CLS("CAMediaTimingFunction"),
			             "functionWithControlPoints::::", float,
			             x1, float, y1, float, x2, float, y2);
			if (tf) {
				cache[i].p[0] = x1;
				cache[i].p[1] = y1;
				cache[i].p[2] = x2;
				cache[i].p[3] = y2;
				cache[i].tf = (id)CFRetain(tf);
			}
			return cache[i].tf;
		}
	}
	return MSG4(id, CLS("CAMediaTimingFunction"),
	            "functionWithControlPoints::::", float, x1, float, y1,
	            float, x2, float, y2);
}

static void
tray_item_anim_xform(id layer, CATransform3D from, CATransform3D to,
                     double dur, float x1, float y1, float x2, float y2)
{
	static id kp_xform, ak_press;
	id an, tf;

	if (!kp_xform)
		kp_xform = (id)CFStringCreateWithCString(
			NULL, "transform", kCFStringEncodingUTF8);
	if (!ak_press)
		ak_press = (id)CFStringCreateWithCString(
			NULL, "trayItemPress", kCFStringEncodingUTF8);
	an = MSG1(id, CLS("CABasicAnimation"), "animationWithKeyPath:", id,
	          kp_xform);
	tf = tray_item_timing(x1, y1, x2, y2);

	if (!an)
		return;
	MV1(an, "setFromValue:", id,
	    MSG1(id, CLS("NSValue"), "valueWithCATransform3D:", CATransform3D,
	         from));
	MV1(an, "setToValue:", id,
	    MSG1(id, CLS("NSValue"), "valueWithCATransform3D:", CATransform3D,
	         to));
	MV1(an, "setDuration:", double, dur);
	if (tf)
		MV1(an, "setTimingFunction:", id, tf);
	MV2(layer, "addAnimation:forKey:", id, an, id, ak_press);
}

static void
tray_item_press_grow(id view)
{
	struct remote_view *s = remote_view_data(view);
	id layer = MID(view, "layer"), pres;
	CATransform3D from;

	s->press_state = 0;
	s->release_pending = 0;
	s->press_gen++;
	if (!layer)
		return;
	pres = MID(layer, "presentationLayer");
	from = MSG(CATransform3D, pres ? pres : layer, "transform");
	mkd_tx_begin();
	MV1(layer, "setTransform:", CATransform3D, CATransform3DIdentity);
	tray_item_anim_xform(layer, from, CATransform3DIdentity, 0.15, 0.215f,
	                     0.61f, 0.355f, 1.0f);
	mkd_tx_commit();
}

static void
tray_item_press_step(id view, uint64_t gen, int pressed)
{
	struct remote_view *vs = remote_view_data(view);

	if (vs->press_gen != gen || vs->press_state != 1)
		return;
	if (vs->release_pending || !pressed)
		tray_item_press_grow(view);
	else
		vs->press_state = 2;
}

void
mkd_tray_item_step_press_timer(id view, int held)
{
	if (!view || !remote_view_type.type ||
	    !MSG1(BOOL, view, "isKindOfClass:", id, (id)remote_view_type.type))
		return;
	tray_item_press_step(view, remote_view_data(view)->press_gen,
	                     held != 0);
}

static void
tray_item_press_start(id view)
{
	struct remote_view *s = remote_view_data(view);
	id layer, pres;
	CATransform3D from, to;
	uint64_t gen;
	mkd_wbox weak;

	if (!remote_view_takes_input(s))
		return;
	if (s->applet && mkd_eqs(s->applet, "controlcenter"))
		return;
	if (!(layer = MID(view, "layer")))
		return;
	s->press_state = 1;
	s->release_pending = 0;
	gen = ++s->press_gen;
	pres = MID(layer, "presentationLayer");
	from = MSG(CATransform3D, pres ? pres : layer, "transform");
	to = tray_item_scale_xform(layer, mkd_bounds(view).size, 0.9);
	mkd_tx_begin();
	MV1(layer, "setTransform:", CATransform3D, to);
	tray_item_anim_xform(layer, from, to, 0.05, 0.165f, 0.84f, 0.44f,
	                     1.0f);
	mkd_tx_commit();
	if (!s->weak)
		return;
	weak = (mkd_wbox)CFRetain(s->weak);
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 50LL * NSEC_PER_MSEC),
	               dispatch_get_main_queue(), ^{
			 id v = mkd_wbox_load(weak);

			 if (v) {
				 int pressed =
					 (MSG(unsigned long, CLS("NSEvent"),
					      "pressedMouseButtons") &
					  7UL) != 0;

				 tray_item_press_step(v, gen, pressed);
				 CFRelease(v);
			 }
			 CFRelease(weak);
		       });
}

static void
tray_item_press_end(id view)
{
	struct remote_view *s = remote_view_data(view);

	if (s->press_state == 1)
		s->release_pending = 1;
	else if (s->press_state == 2)
		tray_item_press_grow(view);
}

static void
remote_view_dealloc(id self, SEL cmd)
{
	struct remote_view *s = remote_view_data(self);
	id *fields[] = { &s->port, &s->pixels, &s->applet,
	                 &s->icon, &s->label,  &s->color };
	size_t i;

	s->press_gen++;
	MV1(self, "setTrayPress:", void *, 0);
	MV1(self, "setTrayControlRequest:", void *, 0);
	mkd_rel((id)s->weak);
	s->weak = NULL;
	tray_cell_free(s->cell);
	mkd_assign_block(&s->status_command, 0);
	mkd_assign_block(&s->popup_prepare, 0);
	mkd_assign_block(&s->popup_open, 0);
	for (i = 0; i < 6; i++)
		mkd_assign(fields[i], 0);
	MSUPER(void, self, mkd_tray_accessible_view_class(), cmd);
}

static void
remote_view_update_tracking_areas(id self, SEL cmd)
{
	mkd_view_remove_own_tracking_areas(self);
	if (remote_view_takes_input(remote_view_data(self)))
		mkd_view_add_tracking_area(self, CGRectZero, 0x281, 0);
	MSUPER(void, self, mkd_tray_accessible_view_class(), cmd);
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
	b = mkd_bounds(view);
	if (CGRectIsEmpty(b))
		return;
	wscale = window_scale(view);
	scale = wscale > 0 ? wscale : (s->scale > 0 ? s->scale : 1);
	if (mkd_eqs(s->applet, "controlcenter")) {
		layer = MID(view, "layer");
		if (layer && MID(layer, "contents"))
			MV1(layer, "setContents:", id, 0);
		tray_expander_show(layer, b.size.width, b.size.height, scale,
		                   remote_view_arrow_up(s), 0);
		return;
	}
	if (!s->cell)
		s->cell = tray_cell_new();
	if (!s->cell)
		return;
	image = tray_cell_draw(
		s->cell, mkd_cstr(s->applet), mkd_cstr(s->icon),
		mkd_cstr(s->label), b.size.width, b.size.height, scale,
		s->hover, s->color ? MSG(CGColorRef, s->color, "CGColor") : 0);
	if (!image)
		return;
	if ((layer = MID(view, "layer")))
		mkd_view_set_layer_image(layer, (id)image, kCAGravityResize,
		                         scale);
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
	id data = mkd_ns_utf8(MID(event, "characters"));
	const unsigned char *bytes =
		data ? MSG(const unsigned char *, data, "bytes") : 0;
	unsigned long i, n = mkd_length(data);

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
	mkd_wbox weak =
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
	dispatch_async(weak ? dispatch_get_main_queue() : remote_input_queue(),
	               ^{
			 id view = weak ? mkd_wbox_load(weak) : 0;

			 if (weak) {
				 if (view) {
					 remote_view_send(view, "remote-input",
					                  (id)message);
					 CFRelease(view);
				 }
				 CFRelease(weak);
			 } else {
				 mkd_remote_command((id)port, "remote-input",
				                     (id)message);
				 CFRelease(port);
			 }
			 CFRelease(message);
		       });
}

enum remote_event_type {
	EV_LEFT_DOWN = 1,
	EV_LEFT_UP = 2,
	EV_RIGHT_DOWN = 3,
	EV_RIGHT_UP = 4,
	EV_MOUSE_MOVED = 5,
	EV_LEFT_DRAG = 6,
	EV_RIGHT_DRAG = 7,
	EV_MOUSE_ENTERED = 8,
	EV_MOUSE_EXITED = 9,
	EV_KEY_DOWN = 10,
	EV_KEY_UP = 11,
	EV_FLAGS_CHANGED = 12,
	EV_SCROLL_WHEEL = 22,
	EV_OTHER_DOWN = 25,
	EV_OTHER_UP = 26,
	EV_OTHER_DRAG = 27
};

#define EV_BIT(t) (1ULL << (t))

/* Keyboard applets open the input-source menu instead of forwarding. */
static void
remote_view_keyboard_event(id view, struct remote_view *s, id event,
                           unsigned long type, CGPoint pt)
{
	if (type == EV_LEFT_DOWN &&
	    CGRectContainsPoint(mkd_bounds(view), pt)) {
		tray_item_press_start(view);
		remote_view_show_input_sources(view, MD(event, "timestamp"));
		tray_item_press_end(view);
	} else if (type == EV_LEFT_UP || type == EV_RIGHT_UP ||
	           type == EV_OTHER_UP) {
		tray_item_press_end(view);
	} else if ((type == EV_RIGHT_DOWN || type == EV_OTHER_DOWN) &&
	           CGRectContainsPoint(mkd_bounds(view), pt)) {
		tray_item_press_start(view);
		remote_view_prepare_popup(s);
	}
}

static void
remote_view_forward_event(id view, id event)
{
	static const uint64_t EV_MASK_ACTIVATE =
		EV_BIT(EV_LEFT_DOWN) | EV_BIT(EV_RIGHT_DOWN) |
		EV_BIT(EV_LEFT_DRAG) | EV_BIT(EV_RIGHT_DRAG) |
		EV_BIT(EV_OTHER_DOWN) | EV_BIT(EV_OTHER_DRAG);
	static const uint64_t EV_MASK_BUTTON =
		EV_BIT(EV_LEFT_DOWN) | EV_BIT(EV_LEFT_UP) |
		EV_BIT(EV_RIGHT_DOWN) | EV_BIT(EV_RIGHT_UP) |
		EV_BIT(EV_OTHER_DOWN) | EV_BIT(EV_OTHER_UP);
	static const uint64_t EV_MASK_DRAG = EV_BIT(EV_LEFT_DRAG) |
	                                     EV_BIT(EV_RIGHT_DRAG) |
	                                     EV_BIT(EV_OTHER_DRAG);
	static const uint64_t EV_MASK_KEY = EV_BIT(EV_KEY_DOWN) |
	                                    EV_BIT(EV_KEY_UP) |
	                                    EV_BIT(EV_FLAGS_CHANGED);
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
	if (type == EV_MOUSE_MOVED && !s->active &&
	    !MSG(unsigned long, CLS("NSEvent"), "pressedMouseButtons"))
		return;
	if (type == EV_LEFT_DOWN || type == EV_RIGHT_DOWN ||
	    type == EV_OTHER_DOWN) {
		if (CGRectContainsPoint(mkd_bounds(view), pt))
			tray_item_press_start(view);
		remote_view_prepare_popup(s);
	} else if (type == EV_LEFT_UP || type == EV_RIGHT_UP ||
	           type == EV_OTHER_UP) {
		tray_item_press_end(view);
	}
	mask = type < 64 ? 1ULL << type : 0;
	if (mask & EV_MASK_ACTIVATE)
		s->active = 1;
	if (type == EV_MOUSE_EXITED) {
		s->active = 0;
		if (!(MSG(unsigned long, CLS("NSEvent"),
		          "pressedMouseButtons") &
		      7UL))
			tray_item_press_end(view);
	}
	if (type == EV_SCROLL_WHEEL) {
		precise = MB(event, "hasPreciseScrollingDeltas");
		dy = MSG_SEL(double, event,
		             precise ? MKD_SEL("scrollingDeltaY") :
		                       MKD_SEL("deltaY"));
		dx = MSG_SEL(double, event,
		             precise ? MKD_SEL("scrollingDeltaX") :
		                       MKD_SEL("deltaX"));
	} else if (mask & EV_MASK_BUTTON) {
		clicks = ML(event, "clickCount");
		button = ML(event, "buttonNumber");
	} else if (mask & EV_MASK_DRAG) {
		button = ML(event, "buttonNumber");
	} else if (mask & EV_MASK_KEY) {
		key = MSG(unsigned short, event, "keyCode");
	}
	if (type == EV_KEY_DOWN || type == EV_KEY_UP)
		event_characters_hex(event, hex);
	snprintf(arg, sizeof(arg),
	         "%ld %lu %.3f %.3f %.6f %.3f %.3f %ld %ld %lu %u %s",
	         s->window, type, pt.x, pt.y, MD(event, "timestamp"), dy, dx,
	         clicks, button, MSG(unsigned long, event, "modifierFlags"),
	         key, hex);
	if (type == EV_MOUSE_ENTERED || type == EV_MOUSE_EXITED) {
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
	if (s->applet && mkd_eqs(s->applet, "controlcenter"))
		remote_view_draw(self);
}

static void
remote_view_set_applet_color(id self, SEL cmd, id color)
{
	(void)cmd;
	mkd_assign(&remote_view_data(self)->color, color);
}

static void
remote_view_set_status_command(id self, SEL cmd, id block)
{
	(void)cmd;
	mkd_assign_block(&remote_view_data(self)->status_command, block);
}

static void
remote_view_set_popup_prepare(id self, SEL cmd, id block)
{
	(void)cmd;
	mkd_assign_block(&remote_view_data(self)->popup_prepare, block);
}

static void
remote_view_set_popup_open(id self, SEL cmd, id block)
{
	(void)cmd;
	mkd_assign_block(&remote_view_data(self)->popup_open, block);
}

static int
surface_fills_bounds(id view, id surface, double scale)
{
	CGRect b = mkd_bounds(view);

	if (mkd_empty_rect(b))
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
	mkd_assign(&s->pixels, pixels);
	remote_view_clear_applet(self, s);
	if (pixels) {
		wscale = window_scale(self);
		if (wscale > 0 && (s->scale <= 0 ||
		                   surface_fills_bounds(self, pixels, wscale)))
			scale = wscale;
	}
	if ((layer = MID(self, "layer"))) {
		mkd_view_set_layer_image(layer, pixels, kCAGravityCenter,
		                         scale);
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
	mkd_try_log("remote forward", ^{
	  remote_view_forward_event(self, event);
	});
}

static void
remote_view_set_frame_size(id self, SEL cmd, CGSize size)
{
	struct remote_view *s = remote_view_data(self);
	id layer;

	MSUPER1(void, self, mkd_tray_accessible_view_class(), cmd, CGSize,
	        size);
	if (s->press_state != 0 && (layer = MID(self, "layer"))) {
		CATransform3D tgt = tray_item_scale_xform(layer, size, 0.9);

		mkd_tx_begin();
		MV1(layer, "setTransform:", CATransform3D, tgt);
		mkd_tx_commit();
	}
}

static void
remote_view_hover(id self, SEL cmd, id event, int entered)
{
	struct remote_view *s = remote_view_data(self);

	if (!entered)
		tray_item_press_end(self);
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
	mkd_wbox weak = s->weak;
	int had = remote_view_takes_input(s);
	id pid, port, applet, icon, label, layer;
	double scale = mkd_double(mkd_get(item, "scale"));

	(void)cmd;
	pid = mkd_get(item, "pid");
	s->owner = pid ? MSG(int, pid, "intValue") : 0;
	s->window = mkd_int(mkd_get(item, "window"));
	port = string_or_nil(mkd_get(item, "port"));
	if (s->port != port && !mkd_eq(s->port, port))
		mkd_assign_copy(&s->port, port);
	if (s->scale != scale) {
		s->scale = scale;
		if (s->pixels && !s->applet && (layer = MID(self, "layer")))
			MV1(layer, "setContentsScale:", CGFloat,
			    scale > 0 ? scale : 1);
	}
	s->raster = mkd_flag(mkd_get(item, "raster"));
	s->interactive = mkd_flag(mkd_get(item, "interactive"));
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
	applet = mkd_panel_tray_widget(item);
	if (s->applet != applet && !mkd_eq(s->applet, applet)) {
		mkd_assign_copy(&s->applet, applet);
		remote_view_clear_applet(self, s);
		if (!s->pixels && (layer = MID(self, "layer")))
			MV1(layer, "setContents:", id, 0);
	}
	icon = 0;
	if (s->applet && (!tray_applets_known(mkd_cstr(s->applet)) ||
	                  mkd_eqs(s->applet, "controlcenter")))
		icon = string_or_nil(mkd_get(item, "icon"));
	if (s->icon != icon && !mkd_eq(s->icon, icon))
		mkd_assign_copy(&s->icon, icon);
	label = s->icon ? string_or_nil(mkd_get(item, "label")) : 0;
	if (s->label != label && !mkd_eq(s->label, label))
		mkd_assign_copy(&s->label, label);
	remote_view_set_pixels(self, MKD_SEL("setPixels:"),
	                       s->raster && !s->applet ? pixels : 0);
	mkd_tray_accessibility_metadata(self, item);
}

static void
copy_layer_visual(id src, id dst, const CGRect *frame)
{
	CGPoint ap = MSG(CGPoint, src, "anchorPoint"), pos;
	CGRect bnd;
	CATransform3D xform = MSG(CATransform3D, src, "transform");
	id contents = MID(src, "contents"), grav = MID(src, "contentsGravity"),
	   dgrav;
	CGFloat sc = MSG(CGFloat, src, "contentsScale");
	BOOL masks = MB(src, "masksToBounds"), hidden = MB(src, "isHidden");
	float op = MSG(float, src, "opacity");

	if (frame) {
		bnd = CGRectMake(0, 0, frame->size.width, frame->size.height);
		pos = CGPointMake(frame->origin.x + ap.x * frame->size.width,
		                  frame->origin.y + ap.y * frame->size.height);
	} else {
		bnd = MRECT(src, "bounds");
		pos = MSG(CGPoint, src, "position");
	}
	if (!CGPointEqualToPoint(MSG(CGPoint, dst, "anchorPoint"), ap))
		MV1(dst, "setAnchorPoint:", CGPoint, ap);
	if (!CGRectEqualToRect(MRECT(dst, "bounds"), bnd))
		MV1(dst, "setBounds:", CGRect, bnd);
	if (!CGPointEqualToPoint(MSG(CGPoint, dst, "position"), pos))
		MV1(dst, "setPosition:", CGPoint, pos);
	if (!CATransform3DEqualToTransform(
		    MSG(CATransform3D, dst, "transform"), xform))
		MV1(dst, "setTransform:", CATransform3D, xform);
	if (MID(dst, "contents") != contents)
		MV1(dst, "setContents:", id, contents);
	if (MSG(CGFloat, dst, "contentsScale") != sc)
		MV1(dst, "setContentsScale:", CGFloat, sc);
	dgrav = MID(dst, "contentsGravity");
	if (dgrav != grav && !mkd_eq(dgrav, grav))
		MV1(dst, "setContentsGravity:", id, grav);
	if (MB(dst, "masksToBounds") != masks)
		MV1(dst, "setMasksToBounds:", BOOL, masks);
	if (MB(dst, "isHidden") != hidden)
		MV1(dst, "setHidden:", BOOL, hidden);
	if (MSG(float, dst, "opacity") != op)
		MV1(dst, "setOpacity:", float, op);
}

void
mkd_tray_item_view_mirror_to_layer(id rv, id dst, CGRect frame)
{
	id src, ssubs, dsubs;
	unsigned long i, n, have;

	if (!rv || !dst || !(src = MID(rv, "layer")))
		return;
	mkd_tx_begin();
	copy_layer_visual(src, dst, &frame);
	ssubs = MID(src, "sublayers");
	n = mkd_count(ssubs);
	dsubs = MID(dst, "sublayers");
	have = mkd_count(dsubs);
	for (i = 0; i < n; i++) {
		id sl = mkd_at(ssubs, i), dl;
		if (i < have) {
			dl = mkd_at(dsubs, i);
		} else {
			dl = mkd_view_make_layer();
			MV1(dst, "addSublayer:", id, dl);
			dsubs = MID(dst, "sublayers");
			have = mkd_count(dsubs);
		}
		copy_layer_visual(sl, dl, NULL);
	}
	while (have > n) {
		have--;
		MV(mkd_at(dsubs, have), "removeFromSuperlayer");
	}
	mkd_tx_commit();
}

Class
mkd_tray_item_view_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithFrame:", (IMP)remote_view_init, NULL },
		{ "setFrameSize:", (IMP)remote_view_set_frame_size, NULL },
		{ "hitTest:", (IMP)remote_view_hit_test, NULL },
		{ "acceptsFirstMouse:", (IMP)mkd_view_accepts_first_mouse,
		  NULL },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "acceptsFirstResponder",
		  (IMP)remote_view_accepts_first_responder, "B@:" },
		{ "raster", (IMP)remote_view_is_raster, "B@:" },
		{ "interactive", (IMP)remote_view_is_interactive, "B@:" },
		{ "hasWidgetLayer", (IMP)remote_view_has_applet_layer, "B@:" },
		{ "dealloc", (IMP)remote_view_dealloc, "v@:" },
		{ "updateLayer", (IMP)remote_view_update_layer, "v@:" },
		{ "updateTrackingAreas",
		  (IMP)remote_view_update_tracking_areas, "v@:" },
		{ "drawApplet", (IMP)remote_view_draw_applet, "v@:" },
		{ "owner", (IMP)remote_view_owner, "i@:" },
		{ "setOwner:", (IMP)remote_view_set_owner, "v@:i" },
		{ "sourceWindow", (IMP)remote_view_source_window, "q@:" },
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
	if (!(parent = mkd_tray_accessible_view_class()))
		return 0;
	remote_view_type.type = mkd_define_class(
		class_getName(parent), "MKDTrayItemView",
		sizeof(struct remote_view), methods,
		sizeof(methods) / sizeof(*methods), &remote_view_type.offset);
	return remote_view_type.type;
}
