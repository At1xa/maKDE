#include <Block.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <math.h>
#include <objc/message.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../image.h"
#include "../lru.h"
#include "../menubar/popup-anchor-shm.h"
#include "../menubar/popup-place.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "source-layout.h"
#include "global-menu-widget.h"
#include "view-util.h"

#define GLOBAL_TITLE_CACHE_SIZE 32

extern id NSFontAttributeName;
extern const id kCAGravityResize;

/* One menu title belonging to the active remote MenuBarAgent owner. */
struct global_menu_item {
	CFStringRef title;
	CGRect rect;
	double text_height;
	long index;
	int enabled;
	id layer;
	CGImageRef images[2];
};

struct global_menu {
	id font, foreground, highlight, owner_titles, port, tracking_area;
	double left, scale, offset, owner_height, closed_ev_ts;
	long closed, rendered_hover, rendered_open;
	struct global_menu_item *items;
	size_t count;
	pid_t owner;
	long window, open, hover;
	int has_owner, dirty_all, compact;
	void (^popup_prepare)(pid_t, uint64_t);
	BOOL (^status_command)(id, const char *, id);
};

/* A rendered menu title, shared by every view that draws the same text. */
struct global_title_entry {
	CFStringRef title;
	size_t pixel_width;
	double scale, text_height;
	int capped;
	void *font;
	CGColorRef color;
	CGImageRef image;
};

static struct runtime_class global_menu_view_type;
static struct global_title_entry global_title_cache[GLOBAL_TITLE_CACHE_SIZE];
static size_t global_title_cache_count;
static volatile struct mkd_ws_popup_anchor *shared_anchor_shm;
/* Only the clicked view may switch titles. Other Spaces can display the
 * same owner's titles and receive layout updates during tracking. */
static id hover_owner, hover_gmon, hover_lmon;
static uint64_t click_id, switch_gen;
static long inflight_idx = -1, pending_idx = -1, confirmed_idx = -1;
static int pending_source;
static dispatch_source_t inflight_tmr;
static int (*test_send_hook)(id, const char *, const char *, void *);
static void *test_send_ctx;

static void global_menu_hover_stop(id view);
static void global_menu_hover_start(id view);
static void global_menu_open_item(id view, long index, int source);

static inline struct global_menu *
global_menu_data(id view)
{
	return mkd_class_data(view, global_menu_view_type.offset);
}

static id
global_menu_font(struct global_menu *s)
{
	if (s->font)
		return s->font;
	return MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14);
}

/* Frees the item images; all also frees titles and layers. */
static void
global_menu_free_items(struct global_menu_item *items, size_t count, int all)
{
	size_t i;

	for (i = 0; i < count; i++) {
		struct global_menu_item *it = &items[i];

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
		if (it->layer) {
			MV(it->layer, "removeFromSuperlayer");
			CFRelease(it->layer);
		}
	}
	if (all)
		free(items);
}

static void
global_menu_drop_items(struct global_menu *s, int all)
{
	global_menu_free_items(s->items, s->count, all);
	s->dirty_all = 1;
	if (all) {
		s->items = 0;
		s->count = 0;
		s->rendered_hover = -1;
		s->rendered_open = -1;
	}
}

static long
global_menu_item_at_point(const struct global_menu *s, CGPoint pt)
{
	size_t i;

	for (i = 0; i < s->count; i++)
		if (CGRectContainsPoint(s->items[i].rect, pt))
			return (long)i;
	return -1;
}

static id
global_menu_view_init(id self, SEL cmd, CGRect frame)
{
	struct global_menu *s;

	self = MSUPER1(id, self, CLS("NSView"), cmd, CGRect, frame);
	if (!self)
		return 0;
	mkd_view_enable_layer(self);
	s = global_menu_data(self);
	s->open = -1;
	s->hover = -1;
	s->closed = -1;
	s->rendered_hover = -1;
	s->rendered_open = -1;
	return self;
}

static BOOL
global_menu_view_shows_owner(id self, SEL cmd)
{
	(void)cmd;
	return global_menu_data(self)->has_owner != 0;
}

static id
global_menu_view_hit_test(id self, SEL cmd, CGPoint point)
{
	struct global_menu *s = global_menu_data(self);
	CGPoint p;

	(void)cmd;
	p = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint, point, id,
	         MID(self, "superview"));
	return global_menu_item_at_point(s, p) >= 0 ? self : 0;
}

static CGFloat
global_menu_view_content_left(id self, SEL cmd)
{
	(void)cmd;
	return global_menu_data(self)->left;
}

static CGFloat
global_menu_view_menu_end(id self, SEL cmd)
{
	struct global_menu *s = global_menu_data(self);

	(void)cmd;
	if (!s->count)
		return 0;
	return CGRectGetMaxX(s->items[s->count - 1].rect);
}

static void
global_menu_view_set_content_left(id self, SEL cmd, CGFloat left)
{
	(void)cmd;
	global_menu_data(self)->left = left;
}

static void
global_menu_view_set_frame_size(id self, SEL cmd, CGSize size)
{
	double previous = mkd_bounds(self).size.height;

	MSUPER1(void, self, CLS("NSView"), cmd, CGSize, size);
	if (size.height == previous)
		return;
	global_menu_drop_items(global_menu_data(self), 0);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static int
global_title_entry_matches(const struct global_title_entry *e,
                           CFStringRef title, size_t pixel_width, double scale,
                           double height, const void *font, CGColorRef color)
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
global_title_entry_release(struct global_title_entry *e)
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
mkd_global_menu_widget_trim_caches(void)
{
	size_t i;

	for (i = 0; i < global_title_cache_count; i++)
		global_title_entry_release(&global_title_cache[i]);
	global_title_cache_count = 0;
}

static void
global_title_cache_add(CFStringRef title, size_t pixel_width, double scale,
                       double text_height, double height, const void *font,
                       CGColorRef color, CGImageRef image)
{
	struct global_title_entry tmp;

	if (global_title_cache_count == GLOBAL_TITLE_CACHE_SIZE) {
		global_title_entry_release(&global_title_cache[0]);
		mkd_lru_shift(global_title_cache, sizeof(tmp),
		              GLOBAL_TITLE_CACHE_SIZE);
		global_title_cache_count--;
	}
	global_title_cache[global_title_cache_count++] =
		(struct global_title_entry){ title,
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
global_menu_render_title(struct global_menu *s, struct global_menu_item *it,
                         int hi, double scale)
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
	struct global_title_entry tmp;

	if (it->images[hi] || !pw || h <= 0)
		return it->images[hi];
	if (hi && s->highlight)
		color = s->highlight;
	else if (s->foreground)
		color = s->foreground;
	else
		color = MC("NSColor", "whiteColor");
	font = global_menu_font(s);
	cgcolor = MSG(CGColorRef, color, "CGColor");
	for (i = it->title ? global_title_cache_count : 0; i-- > 0;) {
		struct global_title_entry *e = &global_title_cache[i];

		if (!global_title_entry_matches(e, it->title, pw, scale, h,
		                                font, cgcolor))
			continue;
		it->text_height = e->text_height;
		it->images[hi] = CGImageRetain(e->image);
		mkd_lru_promote(global_title_cache, sizeof(tmp),
		                global_title_cache_count, i, &tmp);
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
		global_title_cache_add(title, pw, scale, th, h, font, cgcolor,
		                       it->images[hi]);
	return it->images[hi];
}

static void
global_menu_view_cancel_menu(id self, SEL cmd)
{
	(void)cmd;
	global_menu_hover_stop(self);
}

static void
global_menu_view_backing_changed(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	global_menu_data(self)->dirty_all = 1;
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
global_menu_view_clear(id self, SEL cmd)
{
	struct global_menu *s = global_menu_data(self);

	(void)cmd;
	global_menu_hover_stop(self);
	s->has_owner = 0;
	s->owner = 0;
	s->open = -1;
	mkd_assign(&s->owner_titles, 0);
	mkd_assign(&s->port, 0);
	if (s->count) {
		global_menu_drop_items(s, 1);
		s->hover = -1;
		MV(self, "updateTrackingAreas");
		MV1(self, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
global_menu_view_dealloc(id self, SEL cmd)
{
	struct global_menu *s = global_menu_data(self);

	global_menu_hover_stop(self);
	mkd_assign_block(&s->popup_prepare, 0);
	mkd_assign_block(&s->status_command, 0);
	global_menu_drop_items(s, 1);
	mkd_assign(&s->tracking_area, 0);
	mkd_assign(&s->font, 0);
	mkd_assign(&s->foreground, 0);
	mkd_assign(&s->highlight, 0);
	mkd_assign(&s->owner_titles, 0);
	mkd_assign(&s->port, 0);
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
global_menu_view_update_tracking_areas(id self, SEL cmd)
{
	struct global_menu *s = global_menu_data(self);

	if (s->count && !s->tracking_area) {
		mkd_assign(&s->tracking_area,
		           mkd_view_add_tracking_area(self, CGRectZero,
		                                      0x683UL, 0));
	} else if (!s->count && s->tracking_area) {
		MV1(self, "removeTrackingArea:", id, s->tracking_area);
		mkd_assign(&s->tracking_area, 0);
	}
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
global_menu_update_item_layer(struct global_menu *s, id root, size_t i,
                              double scale)
{
	struct global_menu_item *it = &s->items[i];
	int hi = it->enabled &&
	         ((long)i == s->hover ||
	          (s->compact ? s->open >= 0 : (long)i == s->open));
	CGImageRef image = global_menu_render_title(s, it, hi, scale);
	double th =
		it->text_height > 0 ? it->text_height : it->rect.size.height;
	CGRect frame = CGRectMake(
		it->rect.origin.x,
		it->rect.origin.y + round((it->rect.size.height - th) * 0.5),
		it->rect.size.width, th);
	float op = it->enabled ? 1.0f : 0.45f;
	id layer, grav;

	if (!it->layer) {
		layer = mkd_view_make_layer();
		MV1(root, "addSublayer:", id, layer);
		it->layer = (id)CFRetain(layer);
	}
	mkd_set_frame_if(it->layer, frame);
	if (MID(it->layer, "contents") != (id)image)
		MV1(it->layer, "setContents:", id, (id)image);
	grav = MID(it->layer, "contentsGravity");
	if (grav != kCAGravityResize && !mkd_eq(grav, kCAGravityResize))
		MV1(it->layer, "setContentsGravity:", id, kCAGravityResize);
	if (MD(it->layer, "contentsScale") != scale)
		MV1(it->layer, "setContentsScale:", CGFloat, scale);
	if (MSG(float, it->layer, "opacity") != op)
		MV1(it->layer, "setOpacity:", float, op);
}

static void
global_menu_view_update_layer(id self, SEL cmd)
{
	struct global_menu *s = global_menu_data(self);
	id root;
	double scale;
	size_t i;

	(void)cmd;
	if (!(root = MID(self, "layer")))
		return;
	scale = mkd_backing_scale(self, 0);
	if (s->scale != scale) {
		global_menu_drop_items(s, 0);
		s->scale = scale;
	}
	if (!s->dirty_all && s->hover == s->rendered_hover &&
	    s->open == s->rendered_open)
		return;
	mkd_tx_begin();
	if (s->dirty_all || s->compact) {
		for (i = 0; i < s->count; i++)
			global_menu_update_item_layer(s, root, i, scale);
	} else {
		long cand[4] = { s->rendered_hover, s->rendered_open, s->hover,
		                 s->open };
		int j, k, dup;

		for (j = 0; j < 4; j++) {
			if (cand[j] < 0 || (size_t)cand[j] >= s->count)
				continue;
			dup = 0;
			for (k = 0; k < j; k++)
				if (cand[k] == cand[j])
					dup = 1;
			if (!dup)
				global_menu_update_item_layer(
					s, root, (size_t)cand[j], scale);
		}
	}
	mkd_tx_commit();
	s->dirty_all = 0;
	s->rendered_hover = s->hover;
	s->rendered_open = s->open;
}

static void
global_menu_view_refresh(id view)
{
	MV1(view, "setNeedsDisplay:", BOOL, YES);
}

static double
global_menu_title_width(id title, CFDictionaryRef attrs)
{
	double width = 0;

	if (title)
		width = MSG1(CGSize, title, "sizeWithAttributes:", id,
		             (id)attrs)
		                .width;
	return ceil(width) + 12;
}

static CFDictionaryRef
global_menu_font_attrs(struct global_menu *s)
{
	const void *k = NSFontAttributeName, *f = global_menu_font(s);

	return CFDictionaryCreate(0, &k, &f, 1, &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
}

static CFStringRef
global_menu_compact_label(id titles)
{
	size_t i, n = mkd_count(titles);

	for (i = 0; i < n; i++) {
		id title = mkd_get(mkd_at(titles, i), "title");
		const char *utf8 =
			mkd_kind(title, "NSString") ? mkd_utf8(title) : NULL;

		if (!utf8 || !*utf8 || !strcmp(utf8, "\xef\xa3\xbf"))
			continue;
		return (CFStringRef)title;
	}
	return CFSTR("Menu");
}

/* Replaces the menu titles from the owner's remote menu publication. */
static void
global_menu_view_fill(id view, id titles, double offset, double height)
{
	struct global_menu *s = global_menu_data(view);
	CFDictionaryRef attrs = NULL;
	double x = offset, w;
	struct global_menu_item *old = s->items;
	size_t old_count = s->count;
	unsigned long i, n;
	id root;

	s->has_owner = 0;
	s->hover = -1;
	s->open = -1;
	s->rendered_hover = -1;
	s->rendered_open = -1;
	s->dirty_all = 1;
	mkd_assign(&s->owner_titles, 0);
	mkd_assign(&s->port, 0);
	s->items = 0;
	s->count = 0;
	n = mkd_count(titles);
	root = MID(view, "layer");
	if (n && s->compact && (s->items = calloc(1, sizeof(*s->items)))) {
		struct global_menu_item *it = &s->items[0];
		CFStringRef label = global_menu_compact_label(titles);
		id t0 = mkd_at(titles, 0);
		double tw = mkd_double(mkd_get(t0, "width"));
		double x0 = s->left > 0.0 ?
		                    s->left :
		                    (tw > 0.0 ? mkd_double(mkd_get(t0, "x")) +
		                                        offset :
		                                offset);

		s->count = 1;
		if (root)
			mkd_tx_begin();
		it->title = CFRetain(label);
		it->enabled = 1;
		if (old_count && old[0].layer) {
			it->layer = old[0].layer;
			old[0].layer = 0;
		} else if (root) {
			id layer = mkd_view_make_layer();

			MV1(root, "addSublayer:", id, layer);
			it->layer = (id)CFRetain(layer);
		}
		attrs = global_menu_font_attrs(s);
		w = global_menu_title_width((id)label, attrs);
		it->rect = CGRectMake(x0, 0, w, height);
		it->index = 0;
		if (root)
			mkd_tx_commit();
	} else if (n && (s->items = calloc(n, sizeof(*s->items)))) {
		s->count = n;
		if (root)
			mkd_tx_begin();
		for (i = 0; i < n; i++) {
			id t = mkd_at(titles, i);
			id title = mkd_get(t, "title");
			id enabled = mkd_get(t, "enabled");
			struct global_menu_item *it = &s->items[i];
			double tw;

			it->title = CFRetain(title ? title : STR(""));
			it->enabled = enabled ? mkd_flag(enabled) : 1;
			if (i < old_count && old[i].layer) {
				it->layer = old[i].layer;
				old[i].layer = 0;
			} else if (root) {
				id layer = mkd_view_make_layer();

				MV1(root, "addSublayer:", id, layer);
				it->layer = (id)CFRetain(layer);
			}
			tw = mkd_double(mkd_get(t, "width"));
			if (tw > 0.0) {
				it->rect = CGRectMake(
					mkd_double(mkd_get(t, "x")) + offset,
					0, tw, height);
			} else {
				if (!attrs)
					attrs = global_menu_font_attrs(s);
				w = global_menu_title_width(title, attrs);
				it->rect = CGRectMake(x, 0, w, height);
				x += w;
			}
			it->index = (long)i;
		}
		if (root)
			mkd_tx_commit();
	}
	global_menu_free_items(old, old_count, 1);
	if (!s->count && old_count)
		MV1(view, "setNeedsDisplay:", BOOL, YES);
	if (attrs)
		CFRelease(attrs);
}

static void
global_menu_view_show_owner_titles(id self, SEL cmd, id titles, id port,
                                   long window, long open, CGFloat offset)
{
	struct global_menu *s = global_menu_data(self);
	id superview = MID(self, "superview"), w;
	double h = superview ? mkd_bounds(superview).size.height : 0;
	CGPoint pointer;

	(void)cmd;
	if (s->has_owner &&
	    (s->owner_titles == titles || mkd_eq(s->owner_titles, titles)) &&
	    (s->port == port || mkd_eq(s->port, port)) &&
	    s->window == window && s->offset == offset &&
	    s->owner_height == h) {
		if (hover_owner != self && s->open != open) {
			s->open = open;
			global_menu_view_refresh(self);
		}
		return;
	}
	if (hover_owner == self && open < 0)
		open = s->open;
	global_menu_view_fill(self, titles, offset, h);
	mkd_assign_copy(&s->owner_titles, titles);
	mkd_assign_copy(&s->port, port);
	s->has_owner = 1;
	s->window = window;
	s->open = open;
	if (open < 0 ||
	    (size_t)open >= (s->compact ? mkd_count(titles) : s->count))
		global_menu_hover_stop(self);
	else if (hover_owner == self && inflight_idx < 0)
		confirmed_idx = open;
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
	s->hover = global_menu_item_at_point(s, pointer);
	MV(self, "updateTrackingAreas");
	global_menu_view_refresh(self);
}

static void
global_menu_view_set_popup_prepare(id self, SEL cmd, id block)
{
	(void)cmd;
	mkd_assign_block(&global_menu_data(self)->popup_prepare, block);
}

static void
global_menu_view_set_status_command(id self, SEL cmd, id block)
{
	(void)cmd;
	mkd_assign_block(&global_menu_data(self)->status_command, block);
}

static int
global_menu_send(const struct global_menu *s, const char *verb,
                 const char *arg)
{
	if (test_send_hook)
		return test_send_hook(s->port, verb, arg, test_send_ctx);
	if (s->status_command)
		return s->status_command(s->port, verb, STR(arg)) != NO;
	return mkd_remote_command(s->port, verb, STR(arg));
}

static void
global_menu_view_set_style(id view, id *field, id value)
{
	if (*field == value || mkd_eq(*field, value))
		return;
	mkd_assign(field, value);
	global_menu_drop_items(global_menu_data(view), 0);
	global_menu_view_refresh(view);
}

static void
global_menu_view_set_font(id self, SEL cmd, id font)
{
	struct global_menu *s = global_menu_data(self);

	(void)cmd;
	if (s->font == font || mkd_eq(s->font, font))
		return;
	s->owner_height = -1;
	global_menu_view_set_style(self, &s->font, font);
	if (s->has_owner && s->owner_titles) {
		id t = (id)CFRetain(s->owner_titles);
		id p = s->port ? (id)CFRetain(s->port) : nil;
		long w = s->window, o = s->open;
		double off = s->offset;

		global_menu_view_show_owner_titles(
			self,
			MKD_SEL("showOwnerTitles:port:window:open:offset:"), t,
			p, w, o, off);
		CFRelease(t);
		if (p)
			CFRelease(p);
	}
}

static void
global_menu_view_set_compact_view(id self, SEL cmd, BOOL on)
{
	struct global_menu *s = global_menu_data(self);
	int v = on != 0;

	(void)cmd;
	if (s->compact == v)
		return;
	s->compact = v;
	s->owner_height = -1;
	if (s->has_owner && s->owner_titles) {
		id t = (id)CFRetain(s->owner_titles);
		id p = s->port ? (id)CFRetain(s->port) : nil;
		long w = s->window, o = s->open;
		double off = s->offset;

		global_menu_view_show_owner_titles(
			self,
			MKD_SEL("showOwnerTitles:port:window:open:offset:"), t,
			p, w, o, off);
		CFRelease(t);
		if (p)
			CFRelease(p);
	}
}

static void
global_menu_view_set_foreground(id self, SEL cmd, id color)
{
	(void)cmd;
	global_menu_view_set_style(self, &global_menu_data(self)->foreground,
	                           color);
}

static void
global_menu_view_set_highlighted_text(id self, SEL cmd, id color)
{
	(void)cmd;
	global_menu_view_set_style(self, &global_menu_data(self)->highlight,
	                           color);
}

static long
global_menu_event_index(id self, id event)
{
	CGPoint pt = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	                  MSG(CGPoint, event, "locationInWindow"), id, 0);

	return global_menu_item_at_point(global_menu_data(self), pt);
}

static void
global_menu_cancel_inflight_tmr(void)
{
	dispatch_source_t t = inflight_tmr;

	if (!t)
		return;
	inflight_tmr = NULL;
	dispatch_source_cancel(t);
	dispatch_release(t);
}

static void
global_menu_reset_switch_state(void)
{
	global_menu_cancel_inflight_tmr();
	inflight_idx = -1;
	pending_idx = -1;
	confirmed_idx = -1;
	pending_source = 0;
}

static void
global_menu_watchdog_fire(void)
{
	long next;
	int nsrc;

	global_menu_cancel_inflight_tmr();
	if (!hover_owner || inflight_idx < 0)
		return;
	inflight_idx = -1;
	if (pending_idx >= 0) {
		next = pending_idx;
		nsrc = pending_source;
		pending_idx = -1;
		pending_source = 0;
		global_menu_open_item(hover_owner, next, nsrc);
	}
}

static void
global_menu_arm_inflight_tmr(uint64_t gen)
{
	dispatch_source_t t;

	global_menu_cancel_inflight_tmr();
	if (test_send_hook)
		return;
	t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                           dispatch_get_main_queue());
	if (!t)
		return;
	inflight_tmr = t;
	dispatch_source_set_event_handler(t, ^{
	  if (inflight_tmr != t)
		  return;
	  if (switch_gen == gen)
		  global_menu_watchdog_fire();
	  else
		  global_menu_cancel_inflight_tmr();
	});
	dispatch_source_set_timer(
		t, dispatch_time(DISPATCH_TIME_NOW, 250LL * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER, 10LL * NSEC_PER_MSEC);
	dispatch_resume(t);
}

static void
global_menu_hover_stop(id view)
{
	struct global_menu *s;

	if (!view || view != hover_owner)
		return;
	s = global_menu_data(view);
	hover_owner = nil;
	global_menu_reset_switch_state();
	s->closed = s->open;
	s->open = -1;
	if (!test_send_hook)
		mkd_ws_popup_anchor_disarm(shared_anchor_shm);
	if (hover_gmon) {
		MV1(CLS("NSEvent"), "removeMonitor:", id, hover_gmon);
		mkd_assign(&hover_gmon, nil);
	}
	if (hover_lmon) {
		MV1(CLS("NSEvent"), "removeMonitor:", id, hover_lmon);
		mkd_assign(&hover_lmon, nil);
	}
}

void
mkd_global_menu_anchor_disarm(pid_t pid)
{
	id view = hover_owner;

	if (view && global_menu_data(view)->owner == pid) {
		global_menu_hover_stop(view);
		MV1(view, "setNeedsDisplay:", BOOL, YES);
	}
}

static int
global_menu_slot_anchor(id view, id win, CGRect rect,
                        struct mkd_popup_anchor *out, double *primary_h)
{
	id screens;

	if (!mkd_popup_rect_anchor(view, rect, mkd_panel_popup_edge(win),
	                           mkd_panel_popup_spacing(win), out))
		return 0;
	screens = mkd_screens();
	if (!mkd_count(screens))
		return 0;
	*primary_h = CGRectGetMaxY(mkd_frame(mkd_at(screens, 0)));
	return 1;
}

static void
global_menu_open_item(id view, long index, int source)
{
	struct global_menu *s = global_menu_data(view);
	struct global_menu_item *anchor_it;
	struct mkd_popup_anchor a;
	id win = MID(view, "window"), layer, ctx;
	CGRect pf;
	double height = 0.0;
	size_t n_real;
	uint32_t context;
	uint64_t gen;
	int sent;
	char buf[192];

	n_real = s->compact ? mkd_count(s->owner_titles) : s->count;
	if (s->owner <= 0 || !win || index < 0 || (size_t)index >= n_real ||
	    !s->count)
		return;
	if (s->compact) {
		id en = mkd_get(mkd_at(s->owner_titles, (size_t)index),
		                "enabled");

		if (en && !mkd_flag(en))
			return;
		anchor_it = &s->items[0];
	} else {
		if (!s->items[index].enabled || s->items[index].index < 0)
			return;
		anchor_it = &s->items[index];
	}
	if (source) {
		if (hover_owner != view)
			return;
		if (inflight_idx >= 0) {
			if (s->open != index) {
				s->open = index;
				MV1(view, "setNeedsDisplay:", BOOL, YES);
			}
			pending_idx = index;
			pending_source = source;
			return;
		}
		if (s->open == index && confirmed_idx == index)
			return;
	}
	if (!global_menu_slot_anchor(view, win, anchor_it->rect, &a, &height))
		return;
	if (a.screen.size.width <= 0.0 || a.screen.size.height <= 0.0 ||
	    !isfinite(a.slot.origin.x) || !isfinite(a.edge) ||
	    a.slot.origin.x < a.screen.origin.x - 100.0 ||
	    a.slot.origin.x > CGRectGetMaxX(a.screen) + 100.0)
		return;
	if (!source) {
		global_menu_hover_stop(hover_owner);
		inflight_idx = -1;
		pending_idx = -1;
		confirmed_idx = -1;
		s->closed = -1;
		s->closed_ev_ts = 0.0;
		click_id++;
		if (s->popup_prepare)
			s->popup_prepare(s->owner, click_id);
		global_menu_hover_start(view);
	}
	gen = ++switch_gen;
	pf = mkd_frame(win);
	layer = MID(view, "layer");
	ctx = layer ? MID(layer, "context") : nil;
	context = ctx ? MSG(uint32_t, ctx, "contextId") : 0;
	if (!test_send_hook) {
		if (!shared_anchor_shm)
			shared_anchor_shm = mkd_ws_popup_anchor_map(1);
		mkd_ws_popup_anchor_arm(
			shared_anchor_shm, s->owner, a.top, a.slot.origin.x,
			height - a.edge, a.spacing, a.screen.origin.x,
			height - CGRectGetMaxY(a.screen), a.screen.size.width,
			a.screen.size.height, pf.origin.x,
			height - CGRectGetMaxY(pf), pf.size.width,
			pf.size.height, source != 0, 60000000000ULL,
			(uint64_t)MKD_POPUP_HOLD_MS * 1000000ULL);
	}
	s->open = index;
	inflight_idx = index;
	snprintf(buf, sizeof(buf),
	         "%d %ld %.2f %.2f %.2f %.2f %u %d %llu %llu", s->owner, index,
	         a.slot.origin.x, height - CGRectGetMaxY(a.slot),
	         a.slot.size.width, a.slot.size.height, context, source,
	         (unsigned long long)click_id, (unsigned long long)gen);
	global_menu_arm_inflight_tmr(gen);
	sent = global_menu_send(s, "remote-open", buf);
	if (!sent) {
		if (!source) {
			global_menu_hover_stop(view);
		} else {
			inflight_idx = -1;
			global_menu_cancel_inflight_tmr();
			s->open = confirmed_idx;
		}
	}
	MV1(view, "setNeedsDisplay:", BOOL, YES);
}

void
mkd_global_menu_ack(pid_t pid, uint64_t serial, uint64_t gen, int ok)
{
	struct global_menu *s;
	long done_idx, next;
	int nsrc;

	if (!hover_owner || serial != click_id || gen != switch_gen)
		return;
	s = global_menu_data(hover_owner);
	if (s->owner != pid)
		return;
	global_menu_cancel_inflight_tmr();
	done_idx = inflight_idx;
	inflight_idx = -1;
	if (ok && done_idx >= 0) {
		confirmed_idx = done_idx;
	} else if (!ok && pending_idx < 0) {
		if (confirmed_idx < 0) {
			global_menu_hover_stop(hover_owner);
			return;
		}
		s->open = confirmed_idx;
		MV1(hover_owner, "setNeedsDisplay:", BOOL, YES);
	}
	if (pending_idx >= 0) {
		next = pending_idx;
		nsrc = pending_source;
		pending_idx = -1;
		pending_source = 0;
		if (next != confirmed_idx || !ok)
			global_menu_open_item(hover_owner, next, nsrc);
	}
}

void
mkd_global_menu_set_send_hook_for_test(int (*fn)(id, const char *,
                                                 const char *, void *),
                                       void *ctx)
{
	test_send_hook = fn;
	test_send_ctx = ctx;
}

void
mkd_global_menu_open_for_test(id view, long index, int source)
{
	global_menu_open_item(view, index, source);
}

void
mkd_global_menu_watchdog_for_test(void)
{
	global_menu_watchdog_fire();
}

int
mkd_global_menu_state_for_test(id view, long *open_out, long *inflight_out,
                               long *pending_out, long *confirmed_out)
{
	struct global_menu *s = view ? global_menu_data(view) : NULL;

	if (open_out)
		*open_out = s ? s->open : -1;
	if (inflight_out)
		*inflight_out = inflight_idx;
	if (pending_out)
		*pending_out = pending_idx;
	if (confirmed_out)
		*confirmed_out = confirmed_idx;
	return view && hover_owner == view;
}

void
mkd_global_menu_navigate(pid_t pid, uint64_t serial, long direction)
{
	struct global_menu *s;
	long count, next, step, k;

	if (!hover_owner || serial != click_id)
		return;
	s = global_menu_data(hover_owner);
	count = (long)(s->compact ? mkd_count(s->owner_titles) : s->count);
	if (s->owner != pid || s->open < 0 || !count)
		return;
	step = direction ? 1 : count - 1;
	next = s->open;
	for (k = 0; k < count; k++) {
		next = (next + step) % count;
		if (s->compact) {
			id en = mkd_get(mkd_at(s->owner_titles, (size_t)next),
			                "enabled");
			if (!en || mkd_flag(en))
				break;
		} else if (s->items[next].enabled) {
			break;
		}
	}
	if (s->compact) {
		id en = mkd_get(mkd_at(s->owner_titles, (size_t)next),
		                "enabled");
		if (en && !mkd_flag(en))
			return;
	} else if (!s->items[next].enabled) {
		return;
	}
	global_menu_open_item(hover_owner, next, 3);
}

static void
global_menu_hover_track(void)
{
	id self = hover_owner, win;
	struct global_menu *s;
	CGPoint scr, wpt, pt;
	long hit;

	if (!self)
		return;
	s = global_menu_data(self);
	if (s->open < 0 || s->window > 0) {
		global_menu_hover_stop(self);
		return;
	}
	if (s->compact)
		return;
	win = MID(self, "window");
	if (!win || !mkd_visible(win))
		return;
	scr = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	if (!CGRectContainsPoint(mkd_frame(win), scr)) {
		if (s->hover >= 0) {
			s->hover = -1;
			MV1(self, "setNeedsDisplay:", BOOL, YES);
		}
		return;
	}
	if (!MB(win, "isOnActiveSpace"))
		return;
	wpt = MSG1(CGPoint, win, "convertPointFromScreen:", CGPoint, scr);
	pt = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint, wpt, id,
	          nil);
	hit = global_menu_item_at_point(s, pt);
	if (hit != s->hover) {
		s->hover = hit;
		MV1(self, "setNeedsDisplay:", BOOL, YES);
	}
	if (hit >= 0)
		global_menu_open_item(self, hit, 2);
}

static void
global_menu_hover_start(id self)
{
	unsigned long mask = (1UL << 5) | (1UL << 6);
	id mon;

	hover_owner = self;
	if (test_send_hook)
		return;
	if (!hover_gmon &&
	    (mon = MSG2(id, CLS("NSEvent"),
	                "addGlobalMonitorForEventsMatchingMask:handler:",
	                unsigned long, mask, void (^)(id), ^(id ev) {
			  (void)ev;
			  global_menu_hover_track();
			})))
		mkd_assign(&hover_gmon, mon);
	if (!hover_lmon &&
	    (mon = MSG2(id, CLS("NSEvent"),
	                "addLocalMonitorForEventsMatchingMask:handler:",
	                unsigned long, mask, id (^)(id), ^id(id ev) {
			  global_menu_hover_track();
			  return ev;
			})))
		mkd_assign(&hover_lmon, mon);
}

static void
global_menu_view_mouse_moved(id self, SEL cmd, id event)
{
	struct global_menu *s = global_menu_data(self);
	long idx = global_menu_event_index(self, event);

	(void)cmd;
	if (s->hover == idx)
		return;
	s->hover = idx;
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
global_menu_view_mouse_exited(id self, SEL cmd, id event)
{
	struct global_menu *s = global_menu_data(self);

	(void)cmd;
	(void)event;
	if (s->hover < 0)
		return;
	s->hover = -1;
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
global_menu_view_compact_action(id self, SEL cmd, id sender)
{
	long idx = ML(sender, "tag");

	(void)cmd;
	global_menu_open_item(self, idx, 0);
}

static void
global_menu_show_compact_popup(id self, const struct global_menu_item *it)
{
	struct global_menu *s = global_menu_data(self);
	size_t i, n = mkd_count(s->owner_titles);
	id menu;

	if (!n)
		return;
	menu = MSG1(id, MID(CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            STR(""));
	MV1(menu, "setAutoenablesItems:", BOOL, NO);
	for (i = 0; i < n; i++) {
		id t = mkd_at(s->owner_titles, i);
		id title = mkd_get(t, "title");
		id en = mkd_get(t, "enabled");
		id mi;

		if (!mkd_kind(title, "NSString") || !mkd_length(title))
			title = STR("Menu");
		mi = MSG3(id, MID(CLS("NSMenuItem"), "alloc"),
		          "initWithTitle:action:keyEquivalent:", id, title,
		          SEL, MKD_SEL("compactMenuAction:"), id, STR(""));
		MV1(mi, "setTarget:", id, self);
		MV1(mi, "setTag:", long, (long)i);
		MV1(mi, "setEnabled:", BOOL, en ? mkd_flag(en) : YES);
		MV1(menu, "addItem:", id, mi);
		CFRelease(mi);
	}
	if (s->popup_prepare)
		s->popup_prepare(s->owner, ++click_id);
	MSG3(BOOL, menu, "popUpMenuPositioningItem:atLocation:inView:", id,
	     nil, CGPoint, CGPointMake(it->rect.origin.x, 0.0), id, self);
	CFRelease(menu);
}

static void
global_menu_view_mouse_down(id self, SEL cmd, id event)
{
	struct global_menu *s = global_menu_data(self);
	struct global_menu_item *it;
	CGPoint pt;
	double ev_ts;
	size_t i;

	(void)cmd;
	pt = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint,
	          MSG(CGPoint, event, "locationInWindow"), id, 0);
	ev_ts = MD(event, "timestamp");
	for (i = 0; i < s->count; i++) {
		it = &s->items[i];
		if (!CGRectContainsPoint(it->rect, pt) || !it->enabled)
			continue;
		if (s->compact) {
			if (hover_owner == self && s->open >= 0) {
				s->closed_ev_ts = ev_ts;
				mkd_global_menu_anchor_disarm(s->owner);
				global_menu_send(s, "remote-close", "");
			} else {
				global_menu_show_compact_popup(self, it);
			}
			return;
		}
		if (hover_owner == self && it->index == s->open) {
			s->closed_ev_ts = ev_ts;
			mkd_global_menu_anchor_disarm(s->owner);
			global_menu_send(s, "remote-close", "");
		} else if (s->closed != it->index || ev_ts <= 0.0 ||
		           s->closed_ev_ts <= 0.0 ||
		           fabs(ev_ts - s->closed_ev_ts) >= 0.005) {
			global_menu_open_item(self, (long)i, 0);
		}
		return;
	}
}

static pid_t
global_menu_view_owner(id self, SEL cmd)
{
	(void)cmd;
	return global_menu_data(self)->owner;
}

static void
global_menu_view_set_owner(id self, SEL cmd, pid_t owner)
{
	struct global_menu *s = global_menu_data(self);

	(void)cmd;
	if (s->owner != owner) {
		s->owner = owner;
		s->open = -1;
		s->closed = -1;
		s->closed_ev_ts = 0.0;
		global_menu_hover_stop(self);
	}
}

Class
mkd_global_menu_widget_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithFrame:", (IMP)global_menu_view_init, NULL },
		{ "hitTest:", (IMP)global_menu_view_hit_test, NULL },
		{ "acceptsFirstMouse:", (IMP)mkd_view_accepts_first_mouse,
		  NULL },
		{ "setFrameSize:", (IMP)global_menu_view_set_frame_size,
		  NULL },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "isAccessibilityElement", (IMP)mkd_view_return_no, "B@:" },
		{ "showsOwner", (IMP)global_menu_view_shows_owner, "B@:" },
		{ "dealloc", (IMP)global_menu_view_dealloc, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)global_menu_view_backing_changed, "v@:" },
		{ "updateTrackingAreas",
		  (IMP)global_menu_view_update_tracking_areas, "v@:" },
		{ "updateLayer", (IMP)global_menu_view_update_layer, "v@:" },
		{ "cancelMenu", (IMP)global_menu_view_cancel_menu, "v@:" },
		{ "clear", (IMP)global_menu_view_clear, "v@:" },
		{ "mouseEntered:", (IMP)global_menu_view_mouse_moved, "v@:@" },
		{ "mouseMoved:", (IMP)global_menu_view_mouse_moved, "v@:@" },
		{ "mouseExited:", (IMP)global_menu_view_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)global_menu_view_mouse_down, "v@:@" },
		{ "setFont:", (IMP)global_menu_view_set_font, "v@:@" },
		{ "setCompactView:", (IMP)global_menu_view_set_compact_view,
		  "v@:B" },
		{ "compactMenuAction:", (IMP)global_menu_view_compact_action,
		  "v@:@" },
		{ "setForeground:", (IMP)global_menu_view_set_foreground,
		  "v@:@" },
		{ "setHighlightedText:",
		  (IMP)global_menu_view_set_highlighted_text, "v@:@" },
		{ "setPopupPrepare:", (IMP)global_menu_view_set_popup_prepare,
		  "v@:@?" },
		{ "setStatusCommand:",
		  (IMP)global_menu_view_set_status_command, "v@:@?" },
		{ "owner", (IMP)global_menu_view_owner, "i@:" },
		{ "setOwner:", (IMP)global_menu_view_set_owner, "v@:i" },
		{ "contentLeft", (IMP)global_menu_view_content_left, "d@:" },
		{ "menuEnd", (IMP)global_menu_view_menu_end, "d@:" },
		{ "setContentLeft:", (IMP)global_menu_view_set_content_left,
		  "v@:d" },
		{ "showOwnerTitles:port:window:open:offset:",
		  (IMP)global_menu_view_show_owner_titles, "v@:@@qqd" }
	};

	if (!global_menu_view_type.type)
		global_menu_view_type.type =
			mkd_define_class("NSView", "MKDGlobalMenuWidget",
			                 sizeof(struct global_menu), methods,
			                 sizeof(methods) / sizeof(*methods),
			                 &global_menu_view_type.offset);
	return global_menu_view_type.type;
}
