#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "../image.h"
#include "../lru.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "ax-menu-view.h"
#include "composition-cache.h"

#define AX_TITLE_CACHE_SIZE 32

extern id NSFontAttributeName;
extern const id kCAGravityResize;

struct runtime_class {
	Class type;
	ptrdiff_t offset;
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

static struct runtime_class ax_menu_view_type;
static struct ax_title_entry ax_title_cache[AX_TITLE_CACHE_SIZE];
static size_t ax_title_cache_count;

static inline struct ax_menu *
ax_menu_data(id view)
{
	return mkd_class_data(view, ax_menu_view_type.offset);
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
	  q = dispatch_queue_create("org.makde.menu-actions",
		                    dispatch_queue_attr_make_with_qos_class(
					    DISPATCH_QUEUE_SERIAL,
					    QOS_CLASS_USER_INTERACTIVE, 0));
	});
	return q;
}

static void
set_layer_image(id layer, id image, id gravity, double scale)
{
	MV1(layer, "setContents:", id, image);
	MV1(layer, "setContentsGravity:", id, gravity);
	MV1(layer, "setContentsScale:", CGFloat, scale);
}

static CFArrayRef
ax_copy_children(AXUIElementRef element)
{
	CFTypeRef children = 0;

	if (!AXUIElementCopyAttributeValue(element, kAXChildrenAttribute,
	                                   &children) &&
	    children && CFGetTypeID(children) == CFArrayGetTypeID())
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
	unsigned long i, n = mkd_count(areas);

	for (i = 0; i < n; i++) {
		area = mkd_at(areas, i);
		if (MID(area, "owner") == view)
			MV1(view, "removeTrackingArea:", id, area);
	}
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
	  CFArrayRef children = ax_copy_children(pressed);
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
	double previous = mkd_bounds(self).size.height;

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
ax_title_entry_release(struct ax_title_entry *e)
{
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
}

void
mkd_ax_menu_view_trim_caches(void)
{
	size_t i;

	for (i = 0; i < ax_title_cache_count; i++)
		ax_title_entry_release(&ax_title_cache[i]);
	ax_title_cache_count = 0;
}

static void
ax_title_cache_add(CFStringRef title, size_t pixel_width, double scale,
                   double text_height, double height, const void *font,
                   CGColorRef color, CGImageRef image)
{
	struct ax_title_entry tmp;

	if (ax_title_cache_count == AX_TITLE_CACHE_SIZE) {
		ax_title_entry_release(&ax_title_cache[0]);
		mkd_lru_shift(ax_title_cache, sizeof(tmp),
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
		mkd_lru_promote(ax_title_cache, sizeof(tmp),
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
	if (!ph || !(ctx = mkd_bitmap_ctx(pw, ph, 0, 0))) {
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
	mkd_assign(&s->owner_titles, 0);
	mkd_assign(&s->port, 0);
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

	mkd_assign_block(&s->popup_prepare, 0);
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
	mkd_assign(&s->font, 0);
	mkd_assign(&s->foreground, 0);
	mkd_assign(&s->highlight, 0);
	mkd_assign(&s->owner_titles, 0);
	mkd_assign(&s->port, 0);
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
		mkd_put(info, "index", mkd_num_u(i));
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
	scale = mkd_backing_scale(self, 0);
	if (s->scale != scale) {
		ax_menu_drop_items(s, 0);
		s->scale = scale;
	}
	mkd_tx_begin();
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
			MV1(layer, "setActions:", id, mkd_no_layer_actions());
			MV1(root, "addSublayer:", id, layer);
			it->layer = (id)CFRetain(layer);
		}
		mkd_set_frame_if(it->layer, frame);
		set_layer_image(it->layer, (id)image, kCAGravityResize, scale);
		MV1(it->layer, "setOpacity:", float,
		    it->enabled ? 1.0f : 0.45f);
	}
	mkd_tx_commit();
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
	mkd_assign(&s->owner_titles, 0);
	mkd_assign(&s->port, 0);
	s->items = 0;
	s->count = 0;
	n = mkd_count(titles);
	if (n && (s->items = calloc(n, sizeof(*s->items)))) {
		s->count = n;
		for (i = 0; i < n; i++) {
			id t = mkd_at(titles, i);
			id title = mkd_get(t, "title");
			id enabled = mkd_get(t, "enabled");
			id element = own ? 0 : mkd_get(t, "element");
			struct ax_menu_item *it = &s->items[i];

			it->title = CFRetain(title ? title : STR(""));
			it->element =
				element ? (AXUIElementRef)CFRetain(element) :
					  0;
			it->enabled = enabled ? mkd_flag(enabled) : 1;
			if (i < old_count && old[i].layer) {
				it->layer = old[i].layer;
				old[i].layer = 0;
			}
			if (own) {
				it->rect = CGRectMake(
					mkd_double(mkd_get(t, "x")) + offset,
					0, mkd_double(mkd_get(t, "width")),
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
	double h = superview ? mkd_bounds(superview).size.height : 0;
	unsigned long i;
	CGPoint pointer;

	(void)cmd;
	if (s->has_owner &&
	    (s->owner_titles == titles || mkd_eq(s->owner_titles, titles)) &&
	    (s->port == port || mkd_eq(s->port, port)) &&
	    s->window == window && s->offset == offset &&
	    s->owner_height == h) {
		if (s->open != open) {
			s->open = open;
			ax_menu_view_refresh(self);
		}
		return;
	}
	ax_menu_view_fill(self, titles, 1, offset, h);
	mkd_assign_copy(&s->owner_titles, titles);
	mkd_assign_copy(&s->port, port);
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
	mkd_assign_block(&ax_menu_data(self)->popup_prepare, block);
}

static void
ax_menu_view_set_style(id view, id *field, id value)
{
	if (*field == value || mkd_eq(*field, value))
		return;
	mkd_assign(field, value);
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

	return mkd_int(mkd_get(area ? MID(area, "userInfo") : 0, "index"));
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
			mkd_remote_command(s->port, "remote-open", STR(buf));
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
	ax_menu_view_fill(self, items, 0, 0, mkd_bounds(self).size.height);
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
mkd_ax_menu_view_class(void)
{
	static const struct mkd_method_desc methods[] = {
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

	if (!ax_menu_view_type.type)
		ax_menu_view_type.type = mkd_define_class(
			"NSView", "MKDAXMenuView", sizeof(struct ax_menu),
			methods, sizeof(methods) / sizeof(*methods),
			&ax_menu_view_type.offset);
	return ax_menu_view_type.type;
}
