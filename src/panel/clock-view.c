/* MKDPanelClockView and shared clock image LRU cache. */
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/message.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../dock/frame.h"
#include "../lru.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "clock.h"
#include "clock-view.h"
#include "view-util.h"

enum {
	CLOCK_IMAGE_SLOTS = 2
};

extern const id kCAGravityResize;

/* MKDPanelClockView: draws the preview's clock renderer into its layer. */
struct clock_view {
	struct mkd_clock_renderer *renderer;
	double rendering_scale, cached_scale, cached_content_height,
		cached_content_bottom, applied_scale;
	unsigned long generation, cached_generation, image_rev, applied_rev;
	uint64_t view_id;
	CGImageRef image;
	id cached_time, cached_date, applied_layer;
	CGSize cached_size;
	int actions_set;
};

/* Clock images shared by every preview, most recently used last. */
struct clock_image_entry {
	CGSize size;
	double scale, content_height, content_bottom;
	id time_text, date_text;
	void *font;
	CGColorRef foreground;
	CGImageRef image;
};

static Class clock_view_type;
static ptrdiff_t clock_view_offset;
static uint64_t next_clock_view_id;
static struct clock_image_entry clock_images[CLOCK_IMAGE_SLOTS];
static size_t clock_image_count;

static inline struct clock_view *
clock_view_data(id view)
{
	return mkd_class_data(view, clock_view_offset);
}

static id
layer_view_init_with_frame(id self, SEL cmd, CGRect frame)
{
	self = MSUPER1(id, self, CLS("NSView"), cmd, CGRect, frame);
	if (!self)
		return self;
	mkd_view_enable_layer(self);
	return self;
}

static id
clock_view_hit_test(id self, SEL cmd, CGPoint point)
{
	(void)self;
	(void)cmd;
	(void)point;
	return (id)0;
}

static void
clock_view_set_frame_size(id self, SEL cmd, CGSize size)
{
	MSUPER1(void, self, CLS("NSView"), cmd, CGSize, size);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
clock_image_free(struct clock_image_entry *e)
{
	if (e->time_text)
		CFRelease(e->time_text);
	if (e->date_text)
		CFRelease(e->date_text);
	if (e->font)
		CFRelease(e->font);
	if (e->foreground)
		CGColorRelease(e->foreground);
	if (e->image)
		CGImageRelease(e->image);
}

static void
clock_image_cache_clear(void)
{
	size_t i;

	for (i = 0; i < clock_image_count; i++)
		clock_image_free(&clock_images[i]);
	memset(clock_images, 0, sizeof(clock_images));
	clock_image_count = 0;
}

void
mkd_clock_view_trim_caches(void)
{
	clock_image_cache_clear();
}

static int
clock_image_matches(const struct clock_image_entry *e,
                    const struct mkd_clock_renderer *r, CGSize size,
                    double scale, id time_text, id date_text)
{
	if (!CGSizeEqualToSize(e->size, size) || e->scale != scale)
		return 0;
	if (e->content_height != r->contentHeight ||
	    e->content_bottom != r->contentBottom)
		return 0;
	if (!mkd_eq(e->time_text, time_text) ||
	    !mkd_eq(e->date_text, date_text))
		return 0;
	if (e->font != r->font &&
	    !(e->font && r->font && CFEqual(e->font, r->font)))
		return 0;
	return e->foreground == r->foreground ||
	       (e->foreground && r->foreground &&
	        CGColorEqualToColor(e->foreground, r->foreground));
}

/* A retained cached image for these inputs, or NULL. */
static CGImageRef
clock_image_lookup(const struct mkd_clock_renderer *r, CGSize size,
                   double scale, id time_text, id date_text)
{
	struct clock_image_entry tmp;
	CGImageRef image;
	size_t i;

	for (i = clock_image_count; i-- > 0;) {
		if (!clock_image_matches(&clock_images[i], r, size, scale,
		                         time_text, date_text))
			continue;
		image = CGImageRetain(clock_images[i].image);
		mkd_lru_promote(clock_images, sizeof(tmp), clock_image_count,
		                 i, &tmp);
		return image;
	}
	return 0;
}

static void
clock_image_store(const struct mkd_clock_renderer *r, CGSize size,
                  double scale, id time_text, id date_text, CGImageRef image)
{
	struct clock_image_entry *e;

	if (!image)
		return;
	if (clock_image_count == CLOCK_IMAGE_SLOTS) {
		clock_image_free(&clock_images[0]);
		mkd_lru_shift(clock_images, sizeof(*e), CLOCK_IMAGE_SLOTS);
		clock_image_count--;
	}
	e = &clock_images[clock_image_count];
	clock_image_count++;
	e->size = size;
	e->scale = scale;
	e->content_height = r->contentHeight;
	e->content_bottom = r->contentBottom;
	e->time_text = 0;
	if (time_text)
		e->time_text =
			(id)CFStringCreateCopy(0, (CFStringRef)time_text);
	e->date_text = 0;
	if (date_text)
		e->date_text =
			(id)CFStringCreateCopy(0, (CFStringRef)date_text);
	e->font = 0;
	if (r->font)
		e->font = (void *)CFRetain(r->font);
	e->foreground = 0;
	if (r->foreground)
		e->foreground = CGColorRetain(r->foreground);
	e->image = CGImageRetain(image);
}

static void
clock_view_forget_image(struct clock_view *v)
{
	if (v->image) {
		CGImageRelease(v->image);
		v->image = 0;
		v->image_rev++;
	}
	mkd_assign(&v->cached_time, 0);
	mkd_assign(&v->cached_date, 0);
}

static void
clock_view_dealloc(id self, SEL cmd)
{
	clock_view_forget_image(clock_view_data(self));
	MSUPER(void, self, CLS("NSView"), cmd);
}

static void
clock_view_did_change_backing_properties(id self, SEL cmd)
{
	MSUPER(void, self, CLS("NSView"), cmd);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static int
clock_view_image_is_current(const struct clock_view *v, CGSize size,
                            double scale, id time_text, id date_text)
{
	const struct mkd_clock_renderer *r = v->renderer;

	return v->image && CGSizeEqualToSize(v->cached_size, size) &&
	       v->cached_scale == scale &&
	       v->cached_generation == v->generation &&
	       v->cached_content_height == r->contentHeight &&
	       v->cached_content_bottom == r->contentBottom &&
	       mkd_eq(v->cached_time, time_text) &&
	       mkd_eq(v->cached_date, date_text);
}

/* Draws the clock into a new bitmap of bounds at scale, or returns NULL. */
static CGImageRef
render_clock_image(const struct mkd_clock_renderer *r, CGRect bounds,
                   double scale)
{
	CGContextRef ctx;
	CGImageRef image;
	size_t width, height;

	width = (size_t)ceil(bounds.size.width * scale);
	height = (size_t)ceil(bounds.size.height * scale);
	if (!width || !height)
		return 0;
	if (!(ctx = mkd_frame_context(width, height)))
		return 0;
	CGContextScaleCTM(ctx, scale, scale);
	mkd_clock_draw(r, ctx, bounds, bounds, 0);
	image = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return image;
}

static void
clock_view_refresh_image(struct clock_view *v, CGRect bounds, double scale,
                         id time_text, id date_text)
{
	const struct mkd_clock_renderer *r = v->renderer;

	if (v->image) {
		CGImageRelease(v->image);
		v->image = 0;
	}
	v->image = clock_image_lookup(r, bounds.size, scale, time_text,
	                              date_text);
	if (!v->image) {
		v->image = render_clock_image(r, bounds, scale);
		clock_image_store(r, bounds.size, scale, time_text, date_text,
		                  v->image);
	}
	mkd_assign_copy(&v->cached_time, time_text);
	mkd_assign_copy(&v->cached_date, date_text);
	v->cached_size = bounds.size;
	v->cached_scale = scale;
	v->cached_generation = v->generation;
	v->cached_content_height = r->contentHeight;
	v->cached_content_bottom = r->contentBottom;
	v->image_rev++;
}

static void
clock_view_update_layer(id self, SEL cmd)
{
	struct clock_view *v = clock_view_data(self);
	id layer, time_text, date_text;
	CGRect bounds;
	double scale;

	(void)cmd;
	if (!(layer = MID(self, "layer")))
		return;
	if (v->applied_layer != layer) {
		v->applied_layer = layer;
		v->actions_set = 0;
		v->applied_rev = 0;
		v->applied_scale = 0;
	}
	bounds = mkd_bounds(self);
	if (!v->renderer || !v->renderer->enabled || mkd_empty_rect(bounds)) {
		int had = v->image != 0 || v->applied_rev != 0;
		clock_view_forget_image(v);
		if (had) {
			mkd_tx_begin();
			MV1(layer, "setContents:", id, 0);
			mkd_tx_commit();
			v->applied_rev = 0;
		}
		return;
	}
	scale = mkd_backing_scale(self, v->rendering_scale);
	if (v->renderer->timeText)
		time_text = (id)v->renderer->timeText;
	else
		time_text = STR("");
	if (v->renderer->dateText)
		date_text = (id)v->renderer->dateText;
	else
		date_text = STR("");
	if (!clock_view_image_is_current(v, bounds.size, scale, time_text,
	                                 date_text))
		clock_view_refresh_image(v, bounds, scale, time_text,
		                         date_text);
	if (v->actions_set && v->applied_rev == v->image_rev &&
	    v->applied_scale == scale)
		return;
	mkd_tx_begin();
	if (!v->actions_set) {
		MV1(layer, "setActions:", id, mkd_no_layer_actions());
		v->actions_set = 1;
	}
	mkd_view_set_layer_image(layer, (id)v->image, kCAGravityResize, scale);
	mkd_tx_commit();
	v->applied_rev = v->image_rev;
	v->applied_scale = scale;
}

Class
mkd_panel_clock_view_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithFrame:", (IMP)layer_view_init_with_frame, NULL },
		{ "hitTest:", (IMP)clock_view_hit_test, NULL },
		{ "isAccessibilityElement", (IMP)mkd_view_return_no, "B@:" },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "setFrameSize:", (IMP)clock_view_set_frame_size, NULL },
		{ "dealloc", (IMP)clock_view_dealloc, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)clock_view_did_change_backing_properties, "v@:" },
		{ "updateLayer", (IMP)clock_view_update_layer, "v@:" }
	};

	if (!clock_view_type)
		clock_view_type =
			mkd_define_class("NSView", "MKDPanelClockView",
			                  sizeof(struct clock_view), methods,
			                  sizeof(methods) / sizeof(*methods),
			                  &clock_view_offset);
	return clock_view_type;
}

void
mkd_clock_view_setup(id view, struct mkd_clock_renderer *renderer,
                     double scale)
{
	struct clock_view *v = clock_view_data(view);

	v->view_id = ++next_clock_view_id;
	v->renderer = renderer;
	v->rendering_scale = scale;
}

void
mkd_clock_view_set_renderer(id view, struct mkd_clock_renderer *renderer)
{
	clock_view_data(view)->renderer = renderer;
}

void
mkd_clock_view_set_scale(id view, double scale)
{
	clock_view_data(view)->rendering_scale = scale;
}

double
mkd_clock_view_scale(id view)
{
	return clock_view_data(view)->rendering_scale;
}

void
mkd_clock_view_bump(id view)
{
	clock_view_data(view)->generation++;
}

uint64_t
mkd_clock_view_id(id view)
{
	return clock_view_data(view)->view_id;
}

unsigned long
mkd_clock_view_rev(id view)
{
	return clock_view_data(view)->image_rev;
}
