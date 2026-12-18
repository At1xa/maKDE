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
#include "../menubar/popup-place.h"
#include "../menubar/popup-anchor-shm.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "composition-cache.h"
#include "global-menu-widget.h"
#include "view-util.h"

#define AX_TITLE_CACHE_SIZE 32

extern id NSFontAttributeName;
extern const id kCAGravityResize;

/* One menu title belonging to the active remote MenuBarAgent owner. */
struct ax_menu_item {
	CFStringRef title;
	CGRect rect;
	double text_height;
	long index;
	int enabled;
	id layer;
	CGImageRef images[2];
};

struct ax_menu {
	id font, foreground, highlight, owner_titles, port;
	double left, scale, offset, owner_height, closed_ev_ts;
	long closed;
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
static volatile struct mkd_ws_popup_anchor *shared_anchor_shm;
/* Only the clicked view may switch titles. Other Spaces can display the
 * same owner's titles and receive layout updates during tracking. */
static id hover_owner, hover_gmon, hover_lmon;
static uint64_t click_id;

static void ax_menu_hover_stop(id view);
static void ax_menu_hover_start(id view);

static inline struct ax_menu *
ax_menu_data(id view)
{
	return mkd_class_data(view, ax_menu_view_type.offset);
}

static id
ax_menu_font(struct ax_menu *s)
{
	if (s->font)
		return s->font;
	return MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14);
}

/* Frees the item images; all also frees titles and layers. */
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

	self = MSUPER1(id, self, objc_getClass("NSView"), cmd, CGRect, frame);
	if (!self)
		return 0;
	mkd_view_enable_layer(self);
	s = ax_menu_data(self);
	s->open = -1;
	s->hover = -1;
	s->closed = -1;
	return self;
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
mkd_global_menu_widget_trim_caches(void)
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
	ax_menu_hover_stop(self);
}

static void
ax_menu_view_finish_menu_work(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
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
	ax_menu_hover_stop(self);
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

	ax_menu_hover_stop(self);
	mkd_assign_block(&s->popup_prepare, 0);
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
	id info;
	size_t i;

	mkd_view_remove_own_tracking_areas(self);
	for (i = 0; i < s->count; i++) {
		info = MC("NSMutableDictionary", "new");
		mkd_put(info, "index", mkd_num_u(i));
		mkd_view_add_tracking_area(self, s->items[i].rect, 0x481,
		                           info);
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
			layer = mkd_view_make_layer();
			MV1(root, "addSublayer:", id, layer);
			it->layer = (id)CFRetain(layer);
		}
		mkd_set_frame_if(it->layer, frame);
		mkd_view_set_layer_image(it->layer, (id)image,
		                         kCAGravityResize, scale);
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

static CFDictionaryRef
ax_menu_font_attrs(struct ax_menu *s)
{
	const void *k = NSFontAttributeName, *f = ax_menu_font(s);

	return CFDictionaryCreate(0, &k, &f, 1, &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
}

/* Replaces the menu titles from the owner's remote menu publication. */
static void
ax_menu_view_fill(id view, id titles, double offset, double height)
{
	struct ax_menu *s = ax_menu_data(view);
	CFDictionaryRef attrs = NULL;
	double x = offset, w;
	struct ax_menu_item *old = s->items;
	size_t old_count = s->count;
	unsigned long i, n;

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
			struct ax_menu_item *it = &s->items[i];
			double tw;

			it->title = CFRetain(title ? title : STR(""));
			it->enabled = enabled ? mkd_flag(enabled) : 1;
			if (i < old_count && old[i].layer) {
				it->layer = old[i].layer;
				old[i].layer = 0;
			}
			tw = mkd_double(mkd_get(t, "width"));
			if (tw > 0.0) {
				it->rect = CGRectMake(
					mkd_double(mkd_get(t, "x")) + offset,
					0, tw, height);
			} else {
				if (!attrs)
					attrs = ax_menu_font_attrs(s);
				w = ax_menu_title_width(title, attrs);
				it->rect = CGRectMake(x, 0, w, height);
				x += w;
			}
			it->index = (long)i;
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
		if (hover_owner != self && s->open != open) {
			s->open = open;
			ax_menu_view_refresh(self);
		}
		return;
	}
	if (hover_owner == self)
		open = s->open;
	ax_menu_view_fill(self, titles, offset, h);
	mkd_assign_copy(&s->owner_titles, titles);
	mkd_assign_copy(&s->port, port);
	s->has_owner = 1;
	s->window = window;
	s->open = open;
	if (open < 0 || (size_t)open >= s->count)
		ax_menu_hover_stop(self);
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
	struct ax_menu *s = ax_menu_data(self);

	(void)cmd;
	if (s->font == font || mkd_eq(s->font, font))
		return;
	s->owner_height = -1;
	ax_menu_view_set_style(self, &s->font, font);
	if (s->has_owner && s->owner_titles) {
		id t = (id)CFRetain(s->owner_titles);
		id p = s->port ? (id)CFRetain(s->port) : nil;
		long w = s->window, o = s->open;
		double off = s->offset;

		ax_menu_view_show_owner_titles(
			self,
			sel_registerName("showOwnerTitles:port:window:open:"
			                 "offset:"),
			t, p, w, o, off);
		CFRelease(t);
		if (p)
			CFRelease(p);
	}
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
ax_menu_hover_stop(id view)
{
	struct ax_menu *s;

	if (!view || view != hover_owner)
		return;
	s = ax_menu_data(view);
	hover_owner = nil;
	s->closed = s->open;
	s->open = -1;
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

	if (view && ax_menu_data(view)->owner == pid) {
		ax_menu_hover_stop(view);
		MV1(view, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
ax_menu_open_item(id view, long index, int source)
{
	struct ax_menu *s = ax_menu_data(view);
	struct mkd_popup_anchor a;
	id win = MID(view, "window"), primary, layer, ctx;
	CGRect pf;
	double height;
	uint32_t context;
	char buf[160];

	if (s->owner <= 0 || !win || index < 0 || (size_t)index >= s->count ||
	    !s->items[index].enabled || s->items[index].index < 0 ||
	    (source && (hover_owner != view || s->open == index)) ||
	    !mkd_popup_rect_anchor(view, s->items[index].rect,
	                           mkd_panel_popup_edge(win),
	                           mkd_panel_popup_spacing(win), &a))
		return;
	if (a.screen.size.width <= 0.0 || a.screen.size.height <= 0.0 ||
	    !isfinite(a.slot.origin.x) || !isfinite(a.edge) ||
	    a.slot.origin.x < a.screen.origin.x - 100.0 ||
	    a.slot.origin.x > CGRectGetMaxX(a.screen) + 100.0)
		return;
	primary = MID(mkd_screens(), "firstObject");
	if (!primary)
		return;
	if (!source) {
		ax_menu_hover_stop(hover_owner);
		s->closed = -1;
		s->closed_ev_ts = 0.0;
		click_id++;
		if (s->popup_prepare)
			s->popup_prepare(s->owner, click_id);
		ax_menu_hover_start(view);
	}
	height = CGRectGetMaxY(mkd_frame(primary));
	pf = mkd_frame(win);
	layer = MID(view, "layer");
	ctx = layer ? MID(layer, "context") : nil;
	context = ctx ? MSG(uint32_t, ctx, "contextId") : 0;
	if (!shared_anchor_shm)
		shared_anchor_shm = mkd_ws_popup_anchor_map(1);
	mkd_ws_popup_anchor_arm(
		shared_anchor_shm, s->owner, a.top, a.slot.origin.x,
		height - a.edge, a.spacing, a.screen.origin.x,
		height - CGRectGetMaxY(a.screen), a.screen.size.width,
		a.screen.size.height, pf.origin.x, height - CGRectGetMaxY(pf),
		pf.size.width, pf.size.height, source != 0, 60000000000ULL,
		(uint64_t)MKD_POPUP_HOLD_MS * 1000000ULL);
	s->open = index;
	snprintf(buf, sizeof(buf), "%d %ld %.2f %.2f %.2f %.2f %u %d %llu",
	         s->owner, index, a.slot.origin.x,
	         height - CGRectGetMaxY(a.slot), a.slot.size.width,
	         a.slot.size.height, context, source,
	         (unsigned long long)click_id);
	if (!mkd_remote_command(s->port, "remote-open", STR(buf)))
		ax_menu_hover_stop(view);
	MV1(view, "setNeedsDisplay:", BOOL, YES);
}

void
mkd_global_menu_navigate(pid_t pid, uint64_t serial, long direction)
{
	struct ax_menu *s;
	long count, next;

	if (!hover_owner || serial != click_id)
		return;
	s = ax_menu_data(hover_owner);
	count = (long)s->count;
	if (s->owner != pid || s->open < 0 || !count)
		return;
	next = (s->open + (direction ? 1 : count - 1)) % count;
	ax_menu_open_item(hover_owner, next, 3);
}

static void
ax_menu_hover_track(void)
{
	id self = hover_owner, win;
	struct ax_menu *s;
	CGPoint scr, wpt, pt;
	size_t i;
	long hit = -1;

	if (!self)
		return;
	s = ax_menu_data(self);
	if (s->open < 0 || s->window > 0) {
		ax_menu_hover_stop(self);
		return;
	}
	win = MID(self, "window");
	if (!win || !mkd_visible(win) || !MB(win, "isOnActiveSpace"))
		return;
	scr = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	wpt = MSG1(CGPoint, win, "convertPointFromScreen:", CGPoint, scr);
	pt = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint, wpt, id,
	          nil);
	for (i = 0; i < s->count; i++) {
		if (CGRectContainsPoint(s->items[i].rect, pt)) {
			hit = (long)i;
			break;
		}
	}
	if (hit != s->hover) {
		s->hover = hit;
		MV1(self, "setNeedsDisplay:", BOOL, YES);
	}
	if (hit >= 0)
		ax_menu_open_item(self, hit, 2);
}

static void
ax_menu_hover_start(id self)
{
	unsigned long mask = (1UL << 5) | (1UL << 6);
	id mon;

	hover_owner = self;
	if (!hover_gmon &&
	    (mon = MSG2(id, CLS("NSEvent"),
	                "addGlobalMonitorForEventsMatchingMask:handler:",
	                unsigned long, mask, void (^)(id), ^(id ev) {
			  (void)ev;
			  ax_menu_hover_track();
			})))
		mkd_assign(&hover_gmon, mon);
	if (!hover_lmon &&
	    (mon = MSG2(id, CLS("NSEvent"),
	                "addLocalMonitorForEventsMatchingMask:handler:",
	                unsigned long, mask, id (^)(id), ^id(id ev) {
			  ax_menu_hover_track();
			  return ev;
			})))
		mkd_assign(&hover_lmon, mon);
}

static void
ax_menu_view_mouse_entered(id self, SEL cmd, id event)
{
	struct ax_menu *s = ax_menu_data(self);
	long idx = ax_menu_tracking_index(event);

	(void)cmd;
	s->hover = idx;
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
		if (hover_owner == self && it->index == s->open) {
			s->closed_ev_ts = ev_ts;
			mkd_global_menu_anchor_disarm(s->owner);
			mkd_remote_command(s->port, "remote-close", STR(""));
		} else if (s->closed != it->index || ev_ts <= 0.0 ||
		           s->closed_ev_ts <= 0.0 ||
		           fabs(ev_ts - s->closed_ev_ts) >= 0.005) {
			ax_menu_open_item(self, (long)i, 0);
		}
		return;
	}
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
	struct ax_menu *s = ax_menu_data(self);

	(void)cmd;
	if (s->owner != owner) {
		s->owner = owner;
		s->open = -1;
		s->closed = -1;
		s->closed_ev_ts = 0.0;
		ax_menu_hover_stop(self);
	}
}

Class
mkd_global_menu_widget_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithFrame:", (IMP)ax_menu_view_init, NULL },
		{ "hitTest:", (IMP)ax_menu_view_hit_test, NULL },
		{ "acceptsFirstMouse:", (IMP)mkd_view_accepts_first_mouse,
		  NULL },
		{ "setFrameSize:", (IMP)ax_menu_view_set_frame_size, NULL },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "isAccessibilityElement", (IMP)mkd_view_return_no, "B@:" },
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
		ax_menu_view_type.type =
			mkd_define_class("NSView", "MKDGlobalMenuWidget",
			                 sizeof(struct ax_menu), methods,
			                 sizeof(methods) / sizeof(*methods),
			                 &ax_menu_view_type.offset);
	return ax_menu_view_type.type;
}
