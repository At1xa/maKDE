#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "ax-menu-view.h"
#include "menu-actions.h"

/* AppKit / QuartzCore constants. */
enum {
	REDRAW_ON_DISPLAY = 1,
	TRACK_OPTS = 0x01 | 0x80
};

extern id NSFontAttributeName;
extern const id kCAGravityResize;

struct ax_data {
	struct mak4_menu_actions *actions;
	id font;
	id foreground;
	id highlighted_text;
	id panel_assets;
	CGFloat content_left;
	id items;
	id item_layers;
	id normal_images;
	id highlight_images;
	CGFloat cached_scale;
	id owner;
	id port;
	long source_window;
	long open;
	long hovered;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class ax_class;
static ptrdiff_t ax_offset;

static struct ax_data *
ax_state(id self)
{
	return (struct ax_data *)((char *)self + ax_offset);
}

static id
no_menu_layer_actions(void)
{
	static id actions;
	static const char *const keys[] = { "contents", "contentsScale",
	                                    "frame",    "bounds",
	                                    "position", "hidden",
	                                    "opacity" };
	id null_action, dict;
	size_t i;

	if (!actions) {
		null_action = MSG(id, CLS("NSNull"), "null");
		dict = MSG(id, CLS("NSMutableDictionary"), "new");
		for (i = 0; i < sizeof(keys) / sizeof(*keys); i++)
			mak4_put(dict, keys[i], null_action);
		actions = MSG(id, dict, "copy");
		CFRelease(dict);
	}
	return actions;
}

static id
ax_init_frame(id self, SEL cmd, CGRect frame)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct ax_data *s;

	self = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
		&super, cmd, frame);
	if (!self)
		return nil;
	MSG1(void, self, "setWantsLayer:", BOOL, YES);
	MSG1(void, self, "setLayerContentsRedrawPolicy:", long,
	     REDRAW_ON_DISPLAY);
	s = ax_state(self);
	s->items = MSG(id, CLS("NSMutableArray"), "new");
	s->item_layers = MSG(id, CLS("NSMutableArray"), "new");
	s->normal_images = MSG(id, CLS("NSMutableArray"), "new");
	s->highlight_images = MSG(id, CLS("NSMutableArray"), "new");
	s->hovered = -1;
	s->open = -1;
	if (!(s->actions = mak4_menu_actions_create(NULL))) {
		CFRelease(self);
		return nil;
	}
	return self;
}

static void
ax_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct ax_data *s = ax_state(self);

	mak4_menu_actions_free(s->actions);
	s->actions = NULL;
	mak4_assign(&s->font, nil);
	mak4_assign(&s->foreground, nil);
	mak4_assign(&s->highlighted_text, nil);
	mak4_assign(&s->panel_assets, nil);
	mak4_assign(&s->items, nil);
	mak4_assign(&s->item_layers, nil);
	mak4_assign(&s->normal_images, nil);
	mak4_assign(&s->highlight_images, nil);
	mak4_assign(&s->owner, nil);
	mak4_assign(&s->port, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static BOOL
ax_no(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
ax_yes(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
ax_accepts_first_mouse(id self, SEL cmd, id event)
{
	(void)self;
	(void)cmd;
	(void)event;
	return YES;
}

static BOOL
ax_shows_owner(id self, SEL cmd)
{
	(void)cmd;
	return ax_state(self)->owner != nil;
}

static id
ax_menu_items(id self, SEL cmd)
{
	(void)cmd;
	return ax_state(self)->items;
}

static void
ax_cancel_menu(id self, SEL cmd)
{
	(void)cmd;
	mak4_menu_actions_cancel(ax_state(self)->actions);
}

static void
ax_finish_menu_work(id self, SEL cmd)
{
	(void)cmd;
	mak4_menu_actions_wait(ax_state(self)->actions,
	                       dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC));
}

static void
ax_invalidate_images(id self)
{
	struct ax_data *s = ax_state(self);

	MSG(void, s->normal_images, "removeAllObjects");
	MSG(void, s->highlight_images, "removeAllObjects");
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static id
ax_get_font(id self, SEL cmd)
{
	(void)cmd;
	return ax_state(self)->font;
}

static void
ax_set_font(id self, SEL cmd, id font)
{
	struct ax_data *s = ax_state(self);

	(void)cmd;
	if (s->font == font ||
	    (s->font && MSG1(BOOL, s->font, "isEqual:", id, font)))
		return;
	mak4_assign(&s->font, font);
	ax_invalidate_images(self);
}

static id
ax_get_fg(id self, SEL cmd)
{
	(void)cmd;
	return ax_state(self)->foreground;
}

static void
ax_set_fg(id self, SEL cmd, id fg)
{
	struct ax_data *s = ax_state(self);

	(void)cmd;
	if (s->foreground == fg ||
	    (s->foreground && MSG1(BOOL, s->foreground, "isEqual:", id, fg)))
		return;
	mak4_assign(&s->foreground, fg);
	ax_invalidate_images(self);
}

static id
ax_get_hi(id self, SEL cmd)
{
	(void)cmd;
	return ax_state(self)->highlighted_text;
}

static void
ax_set_hi(id self, SEL cmd, id hi)
{
	struct ax_data *s = ax_state(self);

	(void)cmd;
	if (s->highlighted_text == hi ||
	    (s->highlighted_text &&
	     MSG1(BOOL, s->highlighted_text, "isEqual:", id, hi)))
		return;
	mak4_assign(&s->highlighted_text, hi);
	ax_invalidate_images(self);
}

static id
ax_get_assets(id self, SEL cmd)
{
	(void)cmd;
	return ax_state(self)->panel_assets;
}

static void
ax_set_assets(id self, SEL cmd, id assets)
{
	id copy = assets ? MSG(id, assets, "copy") : nil;

	(void)cmd;
	mak4_assign(&ax_state(self)->panel_assets, copy);
	if (copy)
		CFRelease(copy);
}

static CGFloat
ax_get_content_left(id self, SEL cmd)
{
	(void)cmd;
	return ax_state(self)->content_left;
}

static void
ax_set_content_left(id self, SEL cmd, CGFloat left)
{
	(void)cmd;
	ax_state(self)->content_left = left;
}

static void
ax_set_frame_size(id self, SEL cmd, CGSize size)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	CGFloat prev = MSG(CGRect, self, "bounds").size.height;

	((void (*)(struct objc_super *, SEL, CGSize))objc_msgSendSuper)(
		&super, cmd, size);
	if (size.height != prev)
		ax_invalidate_images(self);
}

static void
ax_backing_changed(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };

	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static CGRect
item_rect(id item)
{
	id rv = mak4_get(item, "rect");

	return rv ? MSG(CGRect, rv, "rectValue") : CGRectZero;
}

static id
ax_hit_test(id self, SEL cmd, CGPoint point)
{
	struct ax_data *s = ax_state(self);
	CGPoint local = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	                     point, id, MSG(id, self, "superview"));
	unsigned long i, n = mak4_count(s->items);

	(void)cmd;
	for (i = 0; i < n; i++) {
		if (CGRectContainsPoint(item_rect(mak4_at(s->items, i)),
		                        local))
			return self;
	}
	return nil;
}

static CGFloat
ax_menu_end(id self, SEL cmd)
{
	id last = MSG(id, ax_state(self)->items, "lastObject");

	(void)cmd;
	return last ? CGRectGetMaxX(item_rect(last)) : 0.0;
}

static void
ax_clear(id self, SEL cmd)
{
	struct ax_data *s = ax_state(self);
	unsigned long i, n;

	(void)cmd;
	mak4_menu_actions_cancel(s->actions);
	mak4_assign(&s->owner, nil);
	mak4_assign(&s->port, nil);
	s->open = -1;
	if (!mak4_count(s->items) && !mak4_count(s->item_layers))
		return;
	MSG(void, s->items, "removeAllObjects");
	n = mak4_count(s->item_layers);
	for (i = 0; i < n; i++)
		MSG(void, mak4_at(s->item_layers, i), "removeFromSuperlayer");
	MSG(void, s->item_layers, "removeAllObjects");
	MSG(void, s->normal_images, "removeAllObjects");
	MSG(void, s->highlight_images, "removeAllObjects");
	s->hovered = -1;
	MSG(void, self, "updateTrackingAreas");
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_show_owner_titles(id self, SEL cmd, id titles, id port, long window,
                     long open, CGFloat offset)
{
	struct ax_data *s = ax_state(self);
	id sup = MSG(id, self, "superview");
	CGFloat height = sup ? MSG(CGRect, sup, "bounds").size.height : 0.0;
	id key_vals[6], key, pcopy, win, t, entry, enabled, title;
	unsigned long i, n;
	int same;
	CGPoint pointer;
	CGRect rect;

	(void)cmd;
	key_vals[0] = titles ? titles : MSG(id, CLS("NSArray"), "array");
	key_vals[1] = port ? port : STR("");
	key_vals[2] = mak4_integer(window);
	key_vals[3] = mak4_integer(open);
	key_vals[4] = mak4_number(offset);
	key_vals[5] = mak4_number(height);
	key = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
	           key_vals, unsigned long, 6);
	if (s->owner && MSG1(BOOL, s->owner, "isEqual:", id, key))
		return;
	if (s->owner) {
		same = 1;
		for (i = 0; same && i < 6; i++)
			same = i == 3 || MSG1(BOOL, mak4_at(s->owner, i),
			                      "isEqual:", id, key_vals[i]);
		if (same) {
			s->open = open;
			mak4_assign(&s->owner, key);
			MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
			return;
		}
	}
	ax_clear(self, NULL);
	n = mak4_count(titles);
	for (i = 0; i < n; i++) {
		t = mak4_at(titles, i);
		rect = CGRectMake(mak4_double(mak4_get(t, "x")) + offset, 0,
		                  mak4_double(mak4_get(t, "width")), height);
		title = mak4_get(t, "title");
		enabled = mak4_get(t, "enabled");
		entry = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(entry, "index",
		         MSG1(id, CLS("NSNumber"),
		              "numberWithUnsignedLong:", unsigned long, i));
		mak4_put(entry, "title", title ? title : STR(""));
		mak4_put(entry, "enabled",
		         enabled ? enabled : mak4_boolean(1));
		mak4_put(entry, "rect",
		         MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect,
		              rect));
		MSG1(void, s->items, "addObject:", id, entry);
		CFRelease(entry);
	}
	mak4_assign(&s->owner, key);
	pcopy = port ? MSG(id, port, "copy") : nil;
	mak4_assign(&s->port, pcopy);
	if (pcopy)
		CFRelease(pcopy);
	s->source_window = window;
	s->open = open;
	win = MSG(id, self, "window");
	pointer = win ? MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	                     MSG(CGPoint, win,
	                         "mouseLocationOutsideOfEventStream"),
	                     id, nil) :
	                CGPointMake(-1, -1);
	n = mak4_count(s->items);
	for (i = 0; i < n; i++) {
		if (CGRectContainsPoint(item_rect(mak4_at(s->items, i)),
		                        pointer))
			s->hovered = (long)i;
	}
	MSG(void, self, "updateTrackingAreas");
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_show_items(id self, SEL cmd, id items)
{
	struct ax_data *s = ax_state(self);
	double x = s->content_left, width;
	CGFloat height = MSG(CGRect, self, "bounds").size.height;
	id font = s->font ? s->font :
	                    MSG1(id, CLS("NSFont"),
	                         "menuBarFontOfSize:", CGFloat, 14.0);
	id copy = items ? MSG(id, items, "copy") : nil;
	id item, title, local;
	const void *k = NSFontAttributeName, *v = font;
	CFDictionaryRef attrs;
	unsigned long i, n;
	CGRect rect;

	(void)cmd;
	ax_clear(self, NULL);
	attrs = CFDictionaryCreate(NULL, &k, &v, 1,
	                           &kCFTypeDictionaryKeyCallBacks,
	                           &kCFTypeDictionaryValueCallBacks);
	n = mak4_count(copy);
	for (i = 0; i < n; i++) {
		item = mak4_at(copy, i);
		title = mak4_get(item, "title");
		width = ceil(title ? MSG1(CGSize, title,
		                          "sizeWithAttributes:", id, (id)attrs)
		                             .width :
		                     0.0) +
		        12.0;
		local = MSG(id, item, "mutableCopy");
		rect = CGRectMake(x, 0, width, height);
		mak4_put(local, "rect",
		         MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect,
		              rect));
		MSG1(void, s->items, "addObject:", id, local);
		CFRelease(local);
		x += width;
	}
	if (attrs)
		CFRelease(attrs);
	if (copy)
		CFRelease(copy);
	MSG(void, self, "updateTrackingAreas");
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_update_tracking_areas(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct ax_data *s = ax_state(self);
	id areas = MSG(id, self, "trackingAreas"), area, raw, info;
	unsigned long i, n = mak4_count(areas);

	for (i = 0; i < n; i++) {
		area = mak4_at(areas, i);
		if (MSG(id, area, "owner") == self)
			MSG1(void, self, "removeTrackingArea:", id, area);
	}
	n = mak4_count(s->items);
	for (i = 0; i < n; i++) {
		info = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(info, "index",
		         MSG1(id, CLS("NSNumber"),
		              "numberWithUnsignedLong:", unsigned long, i));
		raw = MSG(id, CLS("NSTrackingArea"), "alloc");
		area = MSG4(id, raw,
		            "initWithRect:options:owner:userInfo:", CGRect,
		            item_rect(mak4_at(s->items, i)), unsigned long,
		            TRACK_OPTS, id, self, id, info);
		MSG1(void, self, "addTrackingArea:", id, area);
		CFRelease(area);
		CFRelease(info);
	}
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static long
event_area_index(id event)
{
	id area = MSG(id, event, "trackingArea");
	id info = area ? MSG(id, area, "userInfo") : nil;
	id idx = mak4_get(info, "index");

	return idx ? MSG(long, idx, "integerValue") : 0;
}

static void
ax_mouse_entered(id self, SEL cmd, id event)
{
	(void)cmd;
	ax_state(self)->hovered = event_area_index(event);
	MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
}

static void
ax_mouse_exited(id self, SEL cmd, id event)
{
	struct ax_data *s = ax_state(self);

	(void)cmd;
	if (s->hovered == event_area_index(event)) {
		s->hovered = -1;
		MSG1(void, self, "setNeedsDisplay:", BOOL, YES);
	}
}

static id
ax_image_for_item(id self, unsigned long index, int highlighted, CGFloat scale)
{
	struct ax_data *s = ax_state(self);
	id cache = highlighted ? s->highlight_images : s->normal_images;
	id null_obj = MSG(id, CLS("NSNull"), "null");
	id cached, item, font, fg, color, title;
	CGRect rect;
	size_t pw, ph;
	CGColorSpaceRef cs;
	CGContextRef ctx;
	const void *keys[2], *vals[2];
	CFDictionaryRef attrs;
	CFAttributedStringRef astr;
	CTLineRef line;
	CGFloat ascent = 0, descent = 0;
	CGImageRef img;

	while (mak4_count(cache) < mak4_count(s->items))
		MSG1(void, cache, "addObject:", id, null_obj);
	cached = mak4_at(cache, index);
	if (cached != null_obj)
		return cached;
	item = mak4_at(s->items, index);
	rect = item_rect(item);
	pw = (size_t)ceil(rect.size.width * scale);
	ph = (size_t)ceil(rect.size.height * scale);
	if (!pw || !ph)
		return nil;
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	ctx = CGBitmapContextCreate(
		NULL, pw, ph, 8, pw * 4, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	if (!ctx)
		return nil;
	font = s->font ? s->font :
	                 MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat,
	                      14.0);
	fg = s->foreground ? s->foreground :
	                     MSG(id, CLS("NSColor"), "whiteColor");
	color = highlighted && s->highlighted_text ? s->highlighted_text : fg;
	keys[0] = kCTFontAttributeName;
	keys[1] = kCTForegroundColorAttributeName;
	vals[0] = (const void *)font;
	vals[1] = (const void *)MSG(CGColorRef, color, "CGColor");
	attrs = CFDictionaryCreate(NULL, keys, vals, 2,
	                           &kCFTypeDictionaryKeyCallBacks,
	                           &kCFTypeDictionaryValueCallBacks);
	title = mak4_get(item, "title");
	astr = CFAttributedStringCreate(
		NULL, (CFStringRef)(title ? title : STR("")), attrs);
	if (attrs)
		CFRelease(attrs);
	line = CTLineCreateWithAttributedString(astr);
	CFRelease(astr);
	CTLineGetTypographicBounds(line, &ascent, &descent, NULL);
	CGContextScaleCTM(ctx, scale, scale);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(
		ctx, 6.0,
		round((rect.size.height - ascent - descent) / 2.0 + descent));
	CTLineDraw(line, ctx);
	CFRelease(line);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (!img)
		return nil;
	MSG2(void, cache, "replaceObjectAtIndex:withObject:", unsigned long,
	     index, id, (id)img);
	CFRelease(img);
	return mak4_at(cache, index);
}

static void
ax_update_layer(id self, SEL cmd)
{
	struct ax_data *s = ax_state(self);
	id root = MSG(id, self, "layer"), win, scr, layer, item;
	CGFloat scale;
	unsigned long i, n;
	int enabled, highlighted;

	(void)cmd;
	if (!root)
		return;
	win = MSG(id, self, "window");
	scale = win ? MSG(CGFloat, win, "backingScaleFactor") : 0.0;
	if (scale <= 0) {
		scr = MSG(id, CLS("NSScreen"), "mainScreen");
		scale = scr ? MSG(CGFloat, scr, "backingScaleFactor") : 0.0;
	}
	if (scale <= 0)
		scale = 2.0;
	if (s->cached_scale != scale) {
		MSG(void, s->normal_images, "removeAllObjects");
		MSG(void, s->highlight_images, "removeAllObjects");
		s->cached_scale = scale;
	}
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	n = mak4_count(s->items);
	while (mak4_count(s->item_layers) > n) {
		MSG(void, MSG(id, s->item_layers, "lastObject"),
		    "removeFromSuperlayer");
		MSG(void, s->item_layers, "removeLastObject");
	}
	while (mak4_count(s->item_layers) < n) {
		layer = MSG(id, CLS("CALayer"), "layer");
		MSG1(void, layer, "setActions:", id, no_menu_layer_actions());
		MSG1(void, layer, "setContentsGravity:", id, kCAGravityResize);
		MSG1(void, root, "addSublayer:", id, layer);
		MSG1(void, s->item_layers, "addObject:", id, layer);
	}
	for (i = 0; i < n; i++) {
		item = mak4_at(s->items, i);
		enabled = mak4_flag(mak4_get(item, "enabled"));
		highlighted = enabled &&
		              ((long)i == s->hovered || (long)i == s->open);
		layer = mak4_at(s->item_layers, i);
		MSG1(void, layer, "setFrame:", CGRect, item_rect(item));
		MSG1(void, layer, "setContents:", id,
		     ax_image_for_item(self, i, highlighted, scale));
		MSG1(void, layer, "setContentsScale:", CGFloat, scale);
		MSG1(void, layer, "setOpacity:", float,
		     enabled ? 1.0f : 0.45f);
	}
	MSG(void, CLS("CATransaction"), "commit");
}

static void
ax_mouse_down(id self, SEL cmd, id event)
{
	struct ax_data *s = ax_state(self);
	CGPoint point = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	                     MSG(CGPoint, event, "locationInWindow"), id, nil);
	unsigned long i, n = mak4_count(s->items);
	id item, idx;
	char buf[96];

	(void)cmd;
	for (i = 0; i < n; i++) {
		item = mak4_at(s->items, i);
		if (!CGRectContainsPoint(item_rect(item), point) ||
		    !mak4_flag(mak4_get(item, "enabled")))
			continue;
		if ((idx = mak4_get(item, "index"))) {
			snprintf(buf, sizeof(buf), "%ld %ld %.6f",
			         s->source_window,
			         MSG(long, idx, "integerValue"),
			         MSG(double, event, "timestamp"));
			mak4_remote_command(s->port, "remote-open", STR(buf));
		} else {
			mak4_menu_actions_press(
				s->actions,
				(AXUIElementRef)mak4_get(item, "element"));
		}
		return;
	}
}

static Class
init_ax_class(void *stub, uintptr_t arg)
{
	Class type;

	(void)stub;
	(void)arg;
	if (ax_class)
		return ax_class;
	if ((type = objc_lookUpClass("MAK4AXMenuView"))) {
		ax_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		ax_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSView"),
	                              "MAK4AXMenuView", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct ax_data),
	                     "{Mak4AXMenuView=}") ||
	    !mak4_class_method(type, "initWithFrame:", (IMP)ax_init_frame,
	                       NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)ax_dealloc, NULL) ||
	    !mak4_class_method(type, "isOpaque", (IMP)ax_no, NULL) ||
	    !mak4_class_method(type, "wantsUpdateLayer", (IMP)ax_yes, NULL) ||
	    !mak4_class_method(type, "isAccessibilityElement", (IMP)ax_no,
	                       NULL) ||
	    !mak4_class_method(type, "acceptsFirstMouse:",
	                       (IMP)ax_accepts_first_mouse, NULL) ||
	    !mak4_class_method(type, "showsOwner", (IMP)ax_shows_owner,
	                       "B@:") ||
	    !mak4_class_method(type, "menuItems", (IMP)ax_menu_items, "@@:") ||
	    !mak4_class_method(type, "_items", (IMP)ax_menu_items, "@@:") ||
	    !mak4_class_method(type, "cancelMenu", (IMP)ax_cancel_menu,
	                       "v@:") ||
	    !mak4_class_method(type, "finishMenuWork",
	                       (IMP)ax_finish_menu_work, "v@:") ||
	    !mak4_class_method(type, "font", (IMP)ax_get_font, "@@:") ||
	    !mak4_class_method(type, "setFont:", (IMP)ax_set_font, "v@:@") ||
	    !mak4_class_method(type, "foreground", (IMP)ax_get_fg, "@@:") ||
	    !mak4_class_method(type, "setForeground:", (IMP)ax_set_fg,
	                       "v@:@") ||
	    !mak4_class_method(type, "highlightedText", (IMP)ax_get_hi,
	                       "@@:") ||
	    !mak4_class_method(type, "setHighlightedText:", (IMP)ax_set_hi,
	                       "v@:@") ||
	    !mak4_class_method(type, "panelAssets", (IMP)ax_get_assets,
	                       "@@:") ||
	    !mak4_class_method(type, "setPanelAssets:", (IMP)ax_set_assets,
	                       "v@:@") ||
	    !mak4_class_method(type, "contentLeft", (IMP)ax_get_content_left,
	                       "d@:") ||
	    !mak4_class_method(type, "setContentLeft:",
	                       (IMP)ax_set_content_left, "v@:d") ||
	    !mak4_class_method(type, "setFrameSize:", (IMP)ax_set_frame_size,
	                       NULL) ||
	    !mak4_class_method(type, "viewDidChangeBackingProperties",
	                       (IMP)ax_backing_changed, NULL) ||
	    !mak4_class_method(type, "hitTest:", (IMP)ax_hit_test, NULL) ||
	    !mak4_class_method(type, "menuEnd", (IMP)ax_menu_end, "d@:") ||
	    !mak4_class_method(type, "clear", (IMP)ax_clear, "v@:") ||
	    !mak4_class_method(type,
	                       "showOwnerTitles:port:window:open:offset:",
	                       (IMP)ax_show_owner_titles, "v@:@@qqd") ||
	    !mak4_class_method(type, "showItems:", (IMP)ax_show_items,
	                       "v@:@") ||
	    !mak4_class_method(type, "updateTrackingAreas",
	                       (IMP)ax_update_tracking_areas, NULL) ||
	    !mak4_class_method(type, "mouseEntered:", (IMP)ax_mouse_entered,
	                       NULL) ||
	    !mak4_class_method(type, "mouseExited:", (IMP)ax_mouse_exited,
	                       NULL) ||
	    !mak4_class_method(type, "updateLayer", (IMP)ax_update_layer,
	                       NULL) ||
	    !mak4_class_method(type, "mouseDown:", (IMP)ax_mouse_down, NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	ax_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	ax_class = type;
	return type;
}

Class
mak4_ax_menu_view_class(void)
{
	return init_ax_class(NULL, 0);
}

const struct objc_class_stub mak4_ax_menu_view_stub __asm(
	"_OBJC_CLASS_$_MAK4AXMenuView") = { 1, init_ax_class };
