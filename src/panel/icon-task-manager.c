#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../dock/frame.h"
#include "../image.h"
#include "../lru.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/popup-place.h"
#include "../menubar/surface.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../text-line.h"
#include "dock-items.h"
#include "icon-highlight.h"
#include "icon-task-manager.h"
#include "view-util.h"

/* Event modifier flags: Control opens the menu, Command alone asks
 * the model for its alternate action. */
#define CONTROL_KEY_MASK (1UL << 18)
#define OPTION_COMMAND_MASK (3UL << 19)
#define COMMAND_KEY_MASK (1UL << 20)

extern id NSAccessibilityGroupRole;
extern const id kCAGravityResize, kCAFilterLanczos;

typedef void (^ErrorHandler)(id);

enum {
	ARTWORK_STATES = 5,
	ARTWORK_PIECES = 10,
	PIECE_NAME_MAX = 32
};

struct insets {
	double left, top, right, bottom;
};

/* Frame pieces of one artwork directory and edge, shared by reference. */
struct task_artwork {
	struct mkd_frame_assets *assets[ARTWORK_PIECES];
	char *dir, names[ARTWORK_PIECES][PIECE_NAME_MAX];
	int piece_for_slot[2 * ARTWORK_PIECES], open_failed[ARTWORK_PIECES],
		has_margins[2], top;
	size_t count;
	struct insets margins[2];
	struct mkd_raster_cache rasters;
	struct task_artwork *next;
	unsigned refs;
};

struct badge_colors {
	double text[3], background[3], highlight[3];
};

struct badge {
	CGRect rect;
	CTLineRef line;
	CGPathRef mask, outer, border;
	double width, ascent, descent;
};

/* The inputs of a button's frame images; compared with memcmp. */
struct frame_key {
	uint64_t artwork_revision;
	unsigned state;
	int top, valid;
	double width, height, scale;
};

/* Field by field: the padding after valid holds no defined value. */
static int
frame_key_equal(const struct frame_key *a, const struct frame_key *b)
{
	return a->valid && b->valid &&
	       a->artwork_revision == b->artwork_revision &&
	       a->state == b->state && a->top == b->top &&
	       a->width == b->width && a->height == b->height &&
	       a->scale == b->scale;
}

struct task_button {
	struct frame_key frame_key;
	id owner, item_id, icon_image, icon_url, icon_dir, badge_value,
		tracking_area, badge_drawn_text, layers[3];
	CGRect icon_rect, icon_box, badge_frame;
	struct badge_colors colors;
	struct badge badge;
	CFStringRef badge_cached_label, badge_cached_text;
	uint64_t badge_locale_gen, cache_trim_gen;
	CGFloat scale;
	int active, hovered, menu_open, badge_rendered;
	size_t pending_modifiers;
	CGImageRef frame_images[2], icon_images[2], badge_image;
};

struct task_applet {
	struct badge_colors colors;
	id model, buttons, ordered_buttons, assets_dir, colors_file, items,
		active_pid, finder_icon, finder_icon_dir;
	struct task_artwork *artwork;
	mkd_wbox weak;
	uint64_t artwork_revision;
	size_t task_count;
	int has_launcher, top;
	CGFloat rendering_scale, launcher_inset;
	ErrorHandler activation_failed;
	BOOL (^popup_open)(id, double);
	void (^popup_prepare)(id);
};

struct margin_entry {
	char name[PIECE_NAME_MAX];
	struct insets insets;
};

/* Per-applet sizes shared by each button's layout. */
struct layout_metrics {
	double height, width, scale, icon_size;
	CGRect icon_box;
};

enum {
	ICON_IMAGE,
	ICON_DIRECTORY,
	ICON_URL,
	ICON_LRU_CAP = 64,
	ICON_LRU_BYTES = 2 * 1024 * 1024
};

struct icon_entry {
	int kind, highlighted;
	uint64_t uid;
	id key;
	double points, scale;
	size_t bytes;
	CGImageRef image;
};

static struct task_artwork *open_artworks;
static Class task_button_type, task_applet_type;
static ptrdiff_t task_button_offset, task_applet_offset;
static struct icon_entry icon_cache[ICON_LRU_CAP];
static size_t icon_cache_count, icon_cache_bytes;
static CFLocaleRef shared_badge_locale;
static CFNumberFormatterRef shared_badge_formatter;
static uint64_t shared_badge_locale_gen, cache_trim_gen;

static inline struct task_button *
button_data(id button)
{
	return mkd_class_data(button, task_button_offset);
}

static inline struct task_applet *
applet_data(id applet)
{
	return mkd_class_data(applet, task_applet_offset);
}

static void
release_ref(CFTypeRef ref)
{
	if (ref)
		CFRelease(ref);
}

static void
clear_image(CGImageRef *image)
{
	CGImageRelease(*image);
	*image = NULL;
}

/* Index of the piece for an edge, state and hover in piece_for_slot. */
static inline unsigned
artwork_slot(int top, unsigned state, int hover)
{
	return ((unsigned)!!top * ARTWORK_STATES + state) * 2 + !!hover;
}

static struct insets
artwork_margins(const struct task_artwork *a, int top)
{
	struct insets none = { 0 };

	if (!a || !a->has_margins[!!top])
		return none;
	return a->margins[!!top];
}

/* Scale a margin down when the space it surrounds is under 16 points. */
static double
minimum_margin(double margin, double available)
{
	if (available < 16 && available > 0)
		return floor((margin * (16 / available)) / 3);
	return margin;
}

static double
icon_margin(double size, double margins, double margin)
{
	if (size <= 0)
		return margin;
	if (size - margins < 16)
		return ceil(margin * (16 / size) / 2);
	return margin;
}

static double
frame_width(double height, struct insets m)
{
	return height + m.left + m.right;
}

static int
is_finder(id item)
{
	return mkd_eq(mkd_get(item, "bundleIdentifier"),
	               (id)CFSTR("com.apple.finder"));
}

static int
is_item_active(const struct task_applet *s, id item)
{
	if (!s->active_pid)
		return mkd_flag(mkd_get(item, "active"));
	return MSG(int, s->active_pid, "intValue") > 0 &&
	       mkd_has(mkd_get(item, "pids"), s->active_pid);
}

static void
badge_locale_clear(struct task_button *b)
{
	release_ref(b->badge_cached_label);
	b->badge_cached_label = NULL;
	release_ref(b->badge_cached_text);
	b->badge_cached_text = NULL;
	b->badge_locale_gen = 0;
}

static void
badge_clear(struct badge *badge)
{
	release_ref(badge->line);
	release_ref(badge->mask);
	release_ref(badge->outer);
	release_ref(badge->border);
	memset(badge, 0, sizeof(*badge));
}

/* Forget the rendered icon and badge, and with badge the badge layout. */
static void
drop_rendered(struct task_button *b, int badge)
{
	clear_image(&b->icon_images[0]);
	clear_image(&b->icon_images[1]);
	clear_image(&b->badge_image);
	b->badge_frame = CGRectZero;
	b->badge_rendered = 0;
	if (badge) {
		badge_clear(&b->badge);
		mkd_assign(&b->badge_drawn_text, 0);
	}
}

struct task_manifest_ctx {
	char (*names)[PIECE_NAME_MAX];
	size_t cap, n;
	struct margin_entry *margins;
	size_t margin_cap, nm;
};
static int
task_manifest_cb(const struct mkd_manifest_entry *ent, void *raw)
{
	struct task_manifest_ctx *c = raw;
	size_t len;

	if (ent->kind == MKD_MANIFEST_MARGINS) {
		if (c->nm < c->margin_cap &&
		    strlen(ent->name) < PIECE_NAME_MAX) {
			strcpy(c->margins[c->nm].name, ent->name);
			c->margins[c->nm].insets =
				(struct insets){ ent->vals[0], ent->vals[1],
				                 ent->vals[2], ent->vals[3] };
			c->nm++;
		}
		return 0;
	}
	if (ent->kind != MKD_MANIFEST_PIECE ||
	    !strncmp(ent->name, "mask-", 5) || c->n >= c->cap)
		return 0;
	len = strlen(ent->name);
	if (!strcmp(ent->name, "center")) {
		c->names[c->n++][0] = 0;
	} else if (len > 7 && len - 7 < PIECE_NAME_MAX &&
	           !strcmp(ent->name + len - 7, "-center")) {
		memcpy(c->names[c->n], ent->name, len - 7);
		c->names[c->n++][len - 7] = 0;
	}
	return 0;
}
static int
scan_manifest(const char *dir, char names[][PIECE_NAME_MAX], size_t cap,
              size_t *center_count, struct margin_entry *margins,
              size_t margin_cap, size_t *margin_count)
{
	struct task_manifest_ctx c = { names, cap, 0, margins, margin_cap, 0 };

	*center_count = 0;
	*margin_count = 0;
	if (mkd_frame_manifest_walk(dir, task_manifest_cb, &c) < 0 && !c.n &&
	    !c.nm)
		return 0;
	*center_count = c.n;
	*margin_count = c.nm;
	return 1;
}

/* Name the best available center piece for slot into out. */
static int
pick_center(int top, unsigned slot, char (*avail)[PIECE_NAME_MAX],
            size_t navail, char out[PIECE_NAME_MAX])
{
	static const char *const states[ARTWORK_STATES] = {
		"", "normal", "focus", "minimized", "attention"
	};
	const char *edge = top ? "north-" : "south-";
	const char *base = states[slot / 2 % ARTWORK_STATES];
	const char *candidates[3];
	char hover[24];
	size_t count = 0, i, j;
	unsigned k;

	if (slot % 2) {
		snprintf(hover, sizeof(hover), "%s-hover",
		         *base ? base : "launcher");
		candidates[count++] = hover;
		if (*base)
			candidates[count++] = "hover";
	}
	candidates[count++] = base;
	for (j = 0; j < count; j++) {
		for (k = 0; k < 2; k++) {
			snprintf(out, PIECE_NAME_MAX, "%s%s", k ? "" : edge,
			         candidates[j]);
			for (i = 0; i < navail; i++)
				if (!strcmp(avail[i], out))
					return 1;
		}
	}
	return 0;
}

static struct task_artwork *
artwork_open(const char *dir, int top)
{
	struct task_artwork *a;
	char avail[64][PIECE_NAME_MAX], name[PIECE_NAME_MAX];
	struct margin_entry margins[64];
	unsigned slot, start;
	size_t i, navail = 0, nm = 0;
	int piece;

	if (!dir || !*dir)
		return 0;
	top = !!top;
	for (a = open_artworks; a; a = a->next) {
		if (a->top == top && !strcmp(a->dir, dir)) {
			a->refs++;
			return a;
		}
	}
	if (!scan_manifest(dir, avail, 64, &navail, margins, 64, &nm) ||
	    !navail) {
		fprintf(stderr, "Task artwork (%s): Missing piece manifest\n",
		        dir);
		return (struct task_artwork *)0;
	}
	if (!(a = calloc(1, sizeof(*a))) || !(a->dir = strdup(dir))) {
		free(a);
		return (struct task_artwork *)0;
	}
	a->top = top;
	memset(a->piece_for_slot, -1, sizeof(a->piece_for_slot));
	start = (unsigned)(top * ARTWORK_PIECES);
	for (slot = start; slot < start + ARTWORK_PIECES; slot++) {
		if (!pick_center(top, slot, avail, navail, name))
			continue;
		for (i = 0; i < a->count && strcmp(a->names[i], name); i++)
			;
		if (i == a->count && a->count < ARTWORK_PIECES)
			strcpy(a->names[a->count++], name);
		if (i < a->count)
			a->piece_for_slot[slot] = (int)i;
	}
	if ((piece = a->piece_for_slot[artwork_slot(top, 1, 0)]) >= 0) {
		for (i = 0; i < nm; i++) {
			if (!strcmp(margins[i].name, a->names[piece])) {
				a->margins[top] = margins[i].insets;
				a->has_margins[top] = 1;
			}
		}
	}
	a->refs = 1;
	a->next = open_artworks;
	open_artworks = a;
	return a;
}

static void
artwork_close(struct task_artwork *a)
{
	struct task_artwork **p = &open_artworks;
	size_t i;

	if (!a || --a->refs)
		return;
	while (*p && *p != a)
		p = &(*p)->next;
	if (*p == a)
		*p = a->next;
	mkd_raster_clear(&a->rasters);
	for (i = 0; i < a->count; i++)
		if (a->assets[i])
			mkd_frame_assets_close(a->assets[i]);
	free(a->dir);
	free(a);
}

static CGImageRef
artwork_image(struct task_artwork *a, int top, unsigned state, int hover,
              double w, double h, double scale)
{
	static const char *const edges[4] = { "top", "bottom", "left",
	                                      "right" };
	static const unsigned borders[4] = { MKD_BORDER_TOP,
	                                     MKD_BORDER_BOTTOM,
	                                     MKD_BORDER_LEFT,
	                                     MKD_BORDER_RIGHT };
	int piece, i;
	struct mkd_raster_key key;
	CGImageRef img;
	char name[160], err[256];
	const char *prefix;
	unsigned found = 0;

	if (!a || state >= ARTWORK_STATES ||
	    (piece = a->piece_for_slot[artwork_slot(top, state, hover)]) < 0)
		return 0;
	key = (struct mkd_raster_key){ "", piece, 0, 0, w, h, scale };
	if ((img = mkd_raster_get(&a->rasters, &key)))
		return img;
	if (!a->assets[piece]) {
		prefix = a->names[piece];
		if (a->open_failed[piece])
			return 0;
		if (!(a->assets[piece] = mkd_frame_assets_open_prefixes(
			      a->dir, &prefix, 1, err, sizeof(err)))) {
			a->open_failed[piece] = 1;
			fprintf(stderr, "Task artwork (%s): %s\n", a->dir,
			        err);
			return (CGImageRef)0;
		}
	}
	for (i = 0; i < 4; i++)
		if (snprintf(name, 160, "%s-%s", a->names[piece], edges[i]) <
		            160 &&
		    mkd_frame_assets_find(a->assets[piece], name))
			found |= borders[i];
	if ((img = mkd_frame_assets_render_borders(a->assets[piece],
	                                           a->names[piece], w, h,
	                                           scale, found, err, 256)))
		mkd_raster_put(&a->rasters, &key, img, 4 * 1024 * 1024, 16);
	return img;
}

static CGRect
icon_box(double w, double h, double min, struct insets m)
{
	double top = icon_margin(h, m.top + m.bottom, m.top);
	double bottom = icon_margin(h, m.top + m.bottom, m.bottom);
	double width = fmax(
		0, fmin(min, h) - icon_margin(w, m.left + m.right, m.left) -
			   icon_margin(w, m.left + m.right, m.right));

	return CGRectMake((w - width) / 2, top, width,
	                  fmax(0, h - top - bottom));
}

static double *
badge_color_for_key(struct badge_colors *c, const char *key)
{
	if (!strcmp(key, "text"))
		return c->text;
	if (!strcmp(key, "background"))
		return c->background;
	if (!strcmp(key, "highlight"))
		return c->highlight;
	return 0;
}

static struct badge_colors
load_badge_colors(const char *path)
{
	struct badge_colors c = { { 0, 0, 0 },
	                          { 61 / 255., 174 / 255., 233 / 255. },
	                          { 230 / 255., 231 / 255., 232 / 255. } };
	FILE *f;
	char line[128], key[32];
	int r, g, b;
	double *color;

	if (!path || !(f = fopen(path, "r")))
		return c;
	while (fgets(line, 128, f)) {
		if (sscanf(line, "%31[a-z]=%d,%d,%d", key, &r, &g, &b) != 4 ||
		    !(color = badge_color_for_key(&c, key)))
			continue;
		color[0] = r / 255.;
		color[1] = g / 255.;
		color[2] = b / 255.;
	}
	fclose(f);
	return c;
}

static CTLineRef
badge_line(CFStringRef text, double px, const double rgb[3],
           struct badge *badge)
{
	CGColorRef color = CGColorCreateSRGB(rgb[0], rgb[1], rgb[2], 1);
	CTLineRef line;
	CGFloat ascent;
	CGFloat descent;

	if (!color)
		return 0;
	line = mkd_text_line(text, 0, color, px);
	CGColorRelease(color);
	if (line) {
		badge->width =
			CTLineGetTypographicBounds(line, &ascent, &descent, 0);
		badge->ascent = ascent;
		badge->descent = descent;
	}
	return line;
}

static CGPathRef
pill_path(CGRect rect, double inset)
{
	CGRect r = CGRectInset(rect, inset, inset);
	double radius = fmin(r.size.width, r.size.height) / 2;

	return CGPathCreateWithRoundedRect(r, radius, radius, 0);
}

static double
task_icon_size(CGRect box)
{
	double size = floor(fmin(box.size.width, box.size.height));

	if (size < 16 || size >= 64)
		return size;
	if (size < 22)
		return 16;
	if (size < 32)
		return 22;
	if (size < 48)
		return 32;
	return 48;
}

/* A numeric label in the current locale, capped, else NULL. */
static CFStringRef
badge_number_text(CFStringRef label)
{
	char buf[32];
	const char *digits;
	long long n;

	if (CFStringGetLength(label) >= 20 ||
	    !CFStringGetCString(label, buf, 32, kCFStringEncodingASCII))
		return 0;
	digits = buf + (buf[0] == '-');
	if (!*digits || strspn(digits, "0123456789") != strlen(digits))
		return 0;
	n = strtoll(buf, 0, 10);
	if (n < 0)
		return CFRetain(CFSTR("\xe2\x80\x94"));
	if (n > 9999)
		return CFRetain(CFSTR("9,999+"));
	if (!shared_badge_formatter && shared_badge_locale)
		shared_badge_formatter =
			CFNumberFormatterCreate(0, shared_badge_locale, 1);
	if (!shared_badge_formatter)
		return 0;
	return CFNumberFormatterCreateStringWithValue(
		0, shared_badge_formatter, kCFNumberLongLongType, &n);
}

/* The badge value as displayed, cached per label and shared locale. */
static CFStringRef
badge_display_text(struct task_button *b)
{
	CFStringRef label = (CFStringRef)b->badge_value, text, saved;

	if (!label || !CFStringGetLength(label)) {
		badge_locale_clear(b);
		return 0;
	}
	if (!shared_badge_locale) {
		shared_badge_locale = CFLocaleCopyCurrent();
		if (!shared_badge_locale)
			return 0;
		shared_badge_locale_gen++;
	}
	if (b->badge_locale_gen != shared_badge_locale_gen) {
		badge_locale_clear(b);
		b->badge_locale_gen = shared_badge_locale_gen;
	}
	if (b->badge_cached_text && b->badge_cached_label &&
	    CFEqual(b->badge_cached_label, label))
		return b->badge_cached_text;
	if (!(text = badge_number_text(label)))
		text = CFRetain(label);
	if (!(saved = CFStringCreateCopy(0, label))) {
		CFRelease(text);
		return 0;
	}
	release_ref(b->badge_cached_label);
	b->badge_cached_label = NULL;
	release_ref(b->badge_cached_text);
	b->badge_cached_text = NULL;
	b->badge_cached_label = saved;
	b->badge_cached_text = text;
	return text;
}

static const struct badge *
badge_reset(struct task_button *b, CFStringRef text)
{
	badge_clear(&b->badge);
	mkd_assign_copy(&b->badge_drawn_text, (id)text);
	drop_rendered(b, 0);
	return &b->badge;
}

static const struct badge *
button_badge(struct task_button *b)
{
	double h = round(task_icon_size(b->icon_box) * 0.45);
	CFStringRef text = badge_display_text(b);
	struct badge next = { 0 };
	double w, offset, right, px;

	if ((id)text == b->badge_drawn_text ||
	    (text && mkd_eq((id)text, b->badge_drawn_text)))
		return &b->badge;
	if (!text || !CFStringGetLength(text) ||
	    b->icon_box.size.height < 16 || h <= 0)
		return badge_reset(b, text);
	if (!(next.line = badge_line(text, 100, b->colors.text, &next)))
		return &b->badge;
	if (next.ascent + next.descent <= 0) {
		CFRelease(next.line);
		return badge_reset(b, text);
	}
	px = fmax(5, 100 * fmin(36, round(h)) / (next.ascent + next.descent));
	CFRelease(next.line);
	if (!(next.line = badge_line(text, px, b->colors.text, &next)))
		return &b->badge;
	w = fmax(h, round(next.width + h / 4));
	right = CGRectGetMaxX(b->icon_box);
	offset = round(fmax(2, b->icon_box.size.width / 32));
	next.rect = CGRectMake(right - w, b->icon_box.origin.y + offset, w, h);
	next.mask =
		pill_path(CGRectMake(right - w - offset, b->icon_box.origin.y,
		                     w + offset * 2, h + offset * 2),
		          0);
	next.outer = pill_path(next.rect, 0);
	next.border = pill_path(next.rect, 0.5);
	if (!next.mask || !next.outer || !next.border) {
		badge_clear(&next);
		return &b->badge;
	}
	badge_clear(&b->badge);
	b->badge = next;
	mkd_assign_copy(&b->badge_drawn_text, (id)text);
	drop_rendered(b, 0);
	return &b->badge;
}

static int
objects_equal(id a, id b)
{
	return a == b || (a && b && mkd_eq(a, b));
}

static id
push_graphics_context(CGContextRef ctx)
{
	id type = CLS("NSGraphicsContext");
	id context = MSG2(id, type, "graphicsContextWithCGContext:flipped:",
	                  CGContextRef, ctx, BOOL, NO);

	MV(type, "saveGraphicsState");
	MV1(type, "setCurrentContext:", id, context);
	return context;
}

/* Smallest themed PNG covering px, else the largest. */
static CGImageRef
directory_icon_image(id dir, size_t px)
{
	static const int sizes[] = { 16, 22, 32, 48, 64, 128, 256, 512 };
	const char *base = mkd_fsrep(dir);
	char path[PATH_MAX], best[PATH_MAX];
	size_t i;

	if (!base || !*base)
		return 0;
	best[0] = 0;
	for (i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		if (snprintf(path, sizeof(path), "%s/%d.png", base,
		             sizes[i]) >= (int)sizeof(path) ||
		    access(path, R_OK) != 0)
			continue;
		strcpy(best, path);
		if ((size_t)sizes[i] >= px)
			break;
	}
	return best[0] ? mkd_image_load(best) : 0;
}

/* Dock block 0x10000da48 on a (pt * scale)-pixel square bitmap: copy
 * compositing (its private kCGCompositeCopy is the public copy blend mode),
 * CTM scaled by scale, CGContextDrawImage into {0, 0, pt, pt}.
 * NSImage sources draw into the same point rect. */
static CGImageRef
render_dock_icon(CGImageRef cg, id ns, double pt, double scale,
                 int highlighted)
{
	size_t px = (size_t)(pt * scale);
	CGContextRef ctx;
	CGImageRef out;

	if ((!cg && !ns) || !px || !(ctx = mkd_image_rgba_ctx(0, px, px)))
		return 0;
	CGContextSaveGState(ctx);
	CGContextSetBlendMode(ctx, kCGBlendModeCopy);
	CGContextScaleCTM(ctx, scale, scale);
	if (cg) {
		CGContextDrawImage(ctx, CGRectMake(0, 0, pt, pt), cg);
	} else {
		push_graphics_context(ctx);
		MSG4(void, ns,
		     "drawInRect:fromRect:operation:fraction:", CGRect,
		     CGRectMake(0, 0, pt, pt), CGRect, CGRectZero, size_t, 1,
		     CGFloat, 1.0);
		MV(CLS("NSGraphicsContext"), "restoreGraphicsState");
	}
	CGContextRestoreGState(ctx);
	if (highlighted)
		mkd_icon_highlight(CGBitmapContextGetData(ctx), px * px);
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return out;
}

static Class
task_isicon_class(void)
{
	static Class cls;
	static int loaded;

	if (!loaded) {
		cls = objc_getClass("ISIcon");
		loaded = 1;
	}
	return cls;
}

static CGImageRef
url_icon_image(id url_string, double pt, double scale, int highlighted)
{
	Class icon_type = task_isicon_class();
	id url = 0, icon = 0, ws, img = 0, type;
	int file;
	CGImageRef cg = 0, out;

	if (url_string && mkd_length(url_string))
		url = MSG1(id, CLS("NSURL"), "URLWithString:", id, url_string);
	ws = mkd_ws();
	file = url && MB(url, "isFileURL");
	/* Rebuild file URLs from the path so a bundle gets its directory
	 * URL: "file:///X.app" without the slash yields other 1x art. */
	if (file)
		url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
		           MID(url, "path"));
	if (icon_type && file)
		icon = MSG1(id, MID((id)icon_type, "alloc"),
		            "initWithURL:", id, url);
	else if (icon_type)
		icon = MSG1(id, MID((id)icon_type, "alloc"),
		            "initWithType:", id,
		            STR("com.apple.web-internet-location"));
	if (icon) {
		cg = mkd_isicon_image(icon, pt, scale);
		CFRelease(icon);
	}
	if (cg) {
		out = render_dock_icon(cg, 0, pt, scale, highlighted);
		CGImageRelease(cg);
		return out;
	}
	if (file)
		img = MSG1(id, ws, "iconForFile:", id, MID(url, "path"));
	if (!img && CLS("UTType") &&
	    (type = MSG1(id, CLS("UTType"), "typeWithFilenameExtension:", id,
	                 STR("webloc"))))
		img = MSG1(id, ws, "iconForContentType:", id, type);
	return render_dock_icon(0, img, pt, scale, highlighted);
}

static id
button_init_with_frame(id self, SEL cmd, CGRect frame)
{
	id cell;

	if (!(self = MSUPER1(id, self, objc_getClass("NSButton"), cmd, CGRect,
	                     frame)))
		return 0;
	MV1(self, "setWantsLayer:", BOOL, YES);
	MV1(self, "setBordered:", BOOL, NO);
	MV1(self, "setLayerContentsRedrawPolicy:", long, 1);
	MV1(self, "setFocusRingType:", size_t, 1);
	MV1(self, "setTitle:", id, STR(""));
	MV1(self, "setImage:", id, 0);
	if ((cell = MID(self, "cell")))
		MV1(cell, "setHighlightsBy:", size_t, 0);
	return self;
}

static void
button_dealloc(id self, SEL cmd)
{
	struct task_button *b = button_data(self);
	id *fields[9] = { &b->item_id,   &b->icon_image,  &b->icon_url,
	                  &b->icon_dir,  &b->badge_value, &b->tracking_area,
	                  &b->layers[0], &b->layers[1],   &b->layers[2] };
	int i;

	objc_destroyWeak(&b->owner);
	clear_image(&b->frame_images[0]);
	clear_image(&b->frame_images[1]);
	drop_rendered(b, 1);
	badge_locale_clear(b);
	for (i = 0; i < 9; i++)
		mkd_assign(fields[i], 0);
	MSUPER(void, self, objc_getClass("NSButton"), cmd);
}

static int
button_ensure_layers(id self)
{
	struct task_button *b = button_data(self);
	id root = MID(self, "layer");
	id layer;
	int i, created = 0;

	if (!root)
		return 0;
	for (i = 0; i < 3; i++) {
		if (b->layers[i])
			continue;
		layer = mkd_view_make_layer();
		MV1(layer, "setContentsGravity:", id, kCAGravityResize);
		MV1(layer, "setMinificationFilter:", id, kCAFilterLanczos);
		MV1(root, "addSublayer:", id, layer);
		mkd_assign(&b->layers[i], layer);
		created = 1;
	}
	return created;
}

static void
button_update_tracking_areas(id self, SEL cmd)
{
	struct task_button *b = button_data(self);

	if (!b->tracking_area)
		mkd_assign(&b->tracking_area,
		           mkd_view_add_tracking_area(self, CGRectZero,
		                                      0x281UL, 0));
	MSUPER(void, self, objc_getClass("NSButton"), cmd);
}

static uint64_t
image_uid(id img)
{
	static const char uid_key = 0;
	static uint64_t next_uid;
	id v;

	if (!img)
		return 0;
	if ((v = mkd_assoc(img, &uid_key)))
		return MSG(uint64_t, v, "unsignedLongLongValue");
	mkd_setassoc(img, &uid_key,
	              MSG1(id, CLS("NSNumber"), "numberWithUnsignedLongLong:",
	                   uint64_t, ++next_uid));
	return next_uid;
}

static int
same_source(const struct icon_entry *a, const struct icon_entry *b)
{
	if (a->kind != b->kind)
		return 0;
	if (a->kind == ICON_IMAGE)
		return a->uid == b->uid;
	return objects_equal(a->key, b->key);
}

static void
icon_cache_remove(size_t i)
{
	icon_cache_bytes -= icon_cache[i].bytes;
	mkd_rel(icon_cache[i].key);
	CGImageRelease(icon_cache[i].image);
	mkd_lru_shift(&icon_cache[i], sizeof(*icon_cache),
	              icon_cache_count - i);
	icon_cache_count--;
}

void
mkd_icon_task_manager_trim_caches(void)
{
	while (icon_cache_count > 0)
		icon_cache_remove(icon_cache_count - 1);
	cache_trim_gen++;
	release_ref(shared_badge_formatter);
	shared_badge_formatter = NULL;
	release_ref(shared_badge_locale);
	shared_badge_locale = NULL;
}

static void
icon_cache_insert(struct icon_entry entry)
{
	size_t i = 0;

	if (entry.bytes > ICON_LRU_BYTES)
		return;
	/* Retain both hover states, but only at the current size. */
	while (i < icon_cache_count) {
		if ((icon_cache[i].points != entry.points ||
		     icon_cache[i].scale != entry.scale) &&
		    same_source(&icon_cache[i], &entry))
			icon_cache_remove(i);
		else
			i++;
	}
	while (icon_cache_count == ICON_LRU_CAP ||
	       icon_cache_bytes + entry.bytes > ICON_LRU_BYTES)
		icon_cache_remove(0);
	if (entry.key)
		entry.key = mkd_copy(entry.key);
	entry.image = CGImageRetain(entry.image);
	icon_cache[icon_cache_count++] = entry;
	icon_cache_bytes += entry.bytes;
}

static CGImageRef
render_icon(const struct task_button *b, double pt, CGFloat scale,
            int highlighted)
{
	CGImageRef source, image;

	if (b->icon_image)
		return render_dock_icon(NULL, b->icon_image, pt, scale,
		                        highlighted);
	if (b->icon_dir && (source = directory_icon_image(
				    b->icon_dir, (size_t)(pt * scale)))) {
		image = render_dock_icon(source, nil, pt, scale, highlighted);
		CGImageRelease(source);
		return image;
	}
	if (!b->icon_url)
		return NULL;
	return url_icon_image(b->icon_url, pt, scale, highlighted);
}

static CGImageRef
shared_icon_image(struct task_button *b, double pt, CGFloat scale,
                  int highlighted)
{
	size_t i, pixels = (size_t)(pt * scale);
	struct icon_entry hit, entry = { 0 };
	CGImageRef plain = NULL, image;
	void *pool;

	if (b->icon_image) {
		entry.kind = ICON_IMAGE;
		entry.uid = image_uid(b->icon_image);
	} else if (b->icon_dir) {
		entry.kind = ICON_DIRECTORY;
		entry.key = b->icon_dir;
	} else {
		entry.kind = ICON_URL;
		entry.key = b->icon_url;
	}
	entry.points = pt;
	entry.scale = scale;
	entry.highlighted = !!highlighted;
	entry.bytes = pixels * pixels * 4;
	for (i = icon_cache_count; i-- > 0;) {
		if (icon_cache[i].points != pt ||
		    icon_cache[i].scale != scale ||
		    !same_source(&icon_cache[i], &entry))
			continue;
		if (icon_cache[i].highlighted == entry.highlighted) {
			image = CGImageRetain(icon_cache[i].image);
			mkd_lru_promote(icon_cache, sizeof(hit),
			                 icon_cache_count, i, &hit);
			return image;
		}
		if (highlighted)
			plain = icon_cache[i].image;
	}
	/* Reuse the unbadged raster on the first hover. */
	if (plain)
		entry.image = render_dock_icon(plain, nil, pixels, 1, 1);
	if (!entry.image) {
		pool = objc_autoreleasePoolPush();
		entry.image = render_icon(b, pt, scale, highlighted);
		objc_autoreleasePoolPop(pool);
	}
	if (entry.image && (entry.uid || entry.key))
		icon_cache_insert(entry);
	return entry.image;
}

static CGFloat
button_scale(const struct task_button *b)
{
	return b->scale > 0 ? b->scale : 2;
}

/* The icon for a hover state, with the badge's mask cut out. */
static CGImageRef
button_icon_image(struct task_button *b, int highlighted)
{
	unsigned slot = !!highlighted;
	CGFloat scale = button_scale(b);
	double pt = b->icon_rect.size.width;
	size_t px = (size_t)(pt * scale);
	CGContextRef ctx;
	const struct badge *badge;
	CGImageRef base;

	if ((!b->icon_image && !b->icon_dir && !b->icon_url) || pt <= 0 || !px)
		return 0;
	if (b->icon_images[slot]) {
		if (CGImageGetWidth(b->icon_images[slot]) == px)
			return b->icon_images[slot];
		clear_image(&b->icon_images[slot]);
	}
	if (!(base = shared_icon_image(b, pt, scale, highlighted)))
		return 0;
	badge = button_badge(b);
	if (!badge->line || !(ctx = mkd_frame_context(px, px))) {
		b->icon_images[slot] = base;
		return base;
	}
	CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)px, (CGFloat)px),
	                   base);
	CGImageRelease(base);
	CGContextSaveGState(ctx);
	CGContextTranslateCTM(ctx, 0, (CGFloat)px);
	CGContextScaleCTM(ctx, scale, -scale);
	CGContextTranslateCTM(ctx, -b->icon_rect.origin.x,
	                      -b->icon_rect.origin.y);
	CGContextSetBlendMode(ctx, kCGBlendModeDestinationOut);
	CGContextAddPath(ctx, badge->mask);
	CGContextSetGrayFillColor(ctx, 0, 1);
	CGContextFillPath(ctx);
	CGContextRestoreGState(ctx);
	b->icon_images[slot] = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return b->icon_images[slot];
}

static CGImageRef
button_badge_image(struct task_button *b)
{
	const struct badge *badge = button_badge(b);
	CGFloat scale = button_scale(b);
	const double *bg = b->colors.background, *hi = b->colors.highlight;
	CGRect frame;
	CGFloat text_x, text_y;
	size_t pw, ph;
	CGContextRef ctx;

	if (b->badge_rendered)
		return b->badge_image;
	b->badge_rendered = 1;
	if (!badge->line)
		return 0;
	frame = CGRectIntegral(CGRectInset(badge->rect, -1, -1));
	pw = (size_t)lround(frame.size.width * scale);
	ph = (size_t)lround(frame.size.height * scale);
	if (!pw || !ph || !(ctx = mkd_frame_context(pw, ph)))
		return 0;
	CGContextTranslateCTM(ctx, 0, (CGFloat)ph);
	CGContextScaleCTM(ctx, scale, -scale);
	CGContextTranslateCTM(ctx, -frame.origin.x, -frame.origin.y);
	CGContextAddPath(ctx, badge->outer);
	CGContextSetRGBFillColor(ctx, bg[0], bg[1], bg[2], 1);
	CGContextFillPath(ctx);
	CGContextAddPath(ctx, badge->outer);
	CGContextSetRGBFillColor(ctx, hi[0], hi[1], hi[2], 0.3);
	CGContextFillPath(ctx);
	CGContextAddPath(ctx, badge->border);
	CGContextSetRGBStrokeColor(ctx, hi[0], hi[1], hi[2], 1);
	CGContextSetLineWidth(ctx, 1);
	CGContextStrokePath(ctx);
	text_x = badge->rect.origin.x +
	         (badge->rect.size.width - badge->width) / 2;
	text_y = badge->rect.origin.y +
	         (badge->rect.size.height - badge->ascent - badge->descent) /
	                 2 +
	         badge->ascent;
	CGContextTranslateCTM(ctx, text_x, text_y);
	CGContextScaleCTM(ctx, 1, -1);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 0, 0);
	CTLineDraw(badge->line, ctx);
	b->badge_frame = frame;
	b->badge_image = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return b->badge_image;
}

static void
layer_slot_update(id sub, CGRect frame, CGImageRef img, CGFloat scale)
{
	BOOL hidden = !img;

	if (!CGRectEqualToRect(MRECT(sub, "frame"), frame))
		MV1(sub, "setFrame:", CGRect, frame);
	if (MID(sub, "contents") != (id)img)
		MV1(sub, "setContents:", id, (id)img);
	if (MD(sub, "contentsScale") != scale)
		MV1(sub, "setContentsScale:", CGFloat, scale);
	if (MB(sub, "isHidden") != hidden)
		MV1(sub, "setHidden:", BOOL, hidden);
}

static void
button_update_layer(id self, SEL cmd)
{
	struct task_button *b = button_data(self);
	CGFloat scale = button_scale(b);
	CGImageRef images[3];
	CGRect frames[3];
	int i, hl = b->hovered || b->menu_open;

	(void)cmd;
	if (b->cache_trim_gen != cache_trim_gen && !hl) {
		clear_image(&b->frame_images[1]);
		clear_image(&b->icon_images[1]);
		b->cache_trim_gen = cache_trim_gen;
	}
	images[0] = b->frame_images[hl];
	images[1] = button_icon_image(b, hl);
	images[2] = button_badge(b)->line ? button_badge_image(b) : 0;
	frames[0] = mkd_bounds(self);
	frames[1] = b->icon_rect;
	frames[2] = b->badge_frame;
	button_ensure_layers(self);
	mkd_tx_begin();
	for (i = 0; i < 3; i++) {
		if (!b->layers[i])
			continue;
		layer_slot_update(b->layers[i], frames[i], images[i], scale);
	}
	mkd_tx_commit();
}

static int
is_task_button(id button)
{
	return button && task_button_type &&
	       MSG1(BOOL, button, "isKindOfClass:", id, (id)task_button_type);
}

id
mkd_icon_task_button_popup(id btn, struct mkd_popup_anchor *anchor_out)
{
	struct task_button *b;
	id owner, win, screen = nil, number, model, menu = nil;
	uint32_t display = 0;

	if (!is_task_button(btn))
		return 0;
	b = button_data(btn);
	if (!(owner = objc_loadWeakRetained(&b->owner)))
		return 0;
	model = applet_data(owner)->model;
	win = MID(btn, "window");
	if (win)
		screen = MID(win, "screen");
	if (screen && (number = mkd_get(MID(screen, "deviceDescription"),
	                                 "NSScreenNumber")))
		display = MSG(unsigned int, number, "unsignedIntValue");
	if (model && display &&
	    mkd_responds(model, "contextMenuForItem:displayID:"))
		menu = MSG2(id, model, "contextMenuForItem:displayID:", id,
		            b->item_id, uint32_t, display);
	else if (model)
		menu = MSG1(id, model, "contextMenuForItem:", id, b->item_id);
	if (menu &&
	    (!ML(menu, "numberOfItems") ||
	     (anchor_out && !mkd_popup_view_anchor(btn, NAN, 0, anchor_out))))
		menu = nil;
	CFRelease(owner);
	return menu;
}

static void
button_run_popup_prepare(id self)
{
	struct task_button *b = button_data(self);
	id owner = objc_loadWeakRetained(&b->owner);
	void (^prepare)(id) = NULL;

	if (!owner)
		return;
	if (applet_data(owner)->popup_prepare)
		prepare = Block_copy(applet_data(owner)->popup_prepare);
	CFRelease(owner);
	if (prepare) {
		prepare(self);
		Block_release(prepare);
	}
}

static BOOL
button_show_menu(id self, id event, const char *tag)
{
	__block BOOL ok = NO;

	mkd_try_log(tag, ^{
	  struct task_button *b = button_data(self);
	  struct mkd_popup_anchor anchor;
	  id owner, menu;
	  BOOL (^open_popup)(id, double) = NULL;

	  if (!event && !MB(self, "isEnabled"))
		  return;
	  if ((owner = objc_loadWeakRetained(&b->owner))) {
		  if (applet_data(owner)->popup_open)
			  open_popup =
				  Block_copy(applet_data(owner)->popup_open);
		  CFRelease(owner);
	  }
	  if (open_popup) {
		  ok = open_popup(self, event ? MD(event, "timestamp") : 0.0);
		  Block_release(open_popup);
		  return;
	  }
	  memset(&anchor, 0, sizeof(anchor));
	  if (!(menu = mkd_icon_task_button_popup(self, &anchor)))
		  return;
	  ok = mkd_popup_menu_present_anchored(menu, &anchor) != 0;
	});
	return ok;
}

/* Run fn with next as the pending modifiers, then leave rest. */
static void
button_with_modifiers(struct task_button *b, size_t next, size_t rest,
                      void (^fn)(void))
{
	b->pending_modifiers = next;
	mkd_try_rethrow(fn, ^{
	  b->pending_modifiers = rest;
	});
}

static BOOL
button_accessibility_show_menu(id self, SEL cmd)
{
	(void)cmd;
	return button_show_menu(self, 0, "task accessibilityPerformShowMenu");
}

static BOOL
button_accessibility_press(id self, SEL cmd)
{
	struct task_button *b = button_data(self);
	__block BOOL ok = NO;

	(void)cmd;
	if (!MB(self, "isEnabled"))
		return NO;
	button_run_popup_prepare(self);
	button_with_modifiers(b, 0, b->pending_modifiers, ^{
	  ok = MSG2(BOOL, self, "sendAction:to:", SEL,
		    MSG(SEL, self, "action"), id, MID(self, "target"));
	});
	return ok;
}

static BOOL
button_is_accessibility_selected(id self, SEL cmd)
{
	(void)cmd;
	return button_data(self)->active != 0;
}

static CGRect
button_icon_rect(id self, SEL cmd)
{
	(void)cmd;
	return button_data(self)->icon_rect;
}

static void
button_layout(id self, SEL cmd)
{
	(void)cmd;
	if (button_ensure_layers(self))
		MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
button_detach(id button)
{
	button_data(button)->menu_open = 0;
	MV1(button, "setEnabled:", BOOL, NO);
	MV1(button, "setTarget:", id, 0);
	MV1(button, "setAction:", SEL, 0);
}

static void
button_set_icon_source(id button, id img, id dir, id url)
{
	struct task_button *b = button_data(button);

	if (b->icon_image == img && objects_equal(b->icon_dir, dir) &&
	    objects_equal(b->icon_url, url))
		return;
	mkd_assign(&b->icon_image, img);
	mkd_assign_copy(&b->icon_dir, dir);
	mkd_assign_copy(&b->icon_url, url);
	clear_image(&b->icon_images[0]);
	clear_image(&b->icon_images[1]);
	MV1(button, "setNeedsDisplay:", BOOL, YES);
}

static void
button_set_badge_value(id button, id value)
{
	struct task_button *b = button_data(button);

	if (value == b->badge_value ||
	    (value && mkd_eq(value, b->badge_value)))
		return;
	mkd_assign_copy(&b->badge_value, value);
	drop_rendered(b, 0);
	MV1(button, "setNeedsDisplay:", BOOL, YES);
}

static void
button_set_icon_image(id self, SEL cmd, id img)
{
	(void)cmd;
	button_set_icon_source(self, img, 0, 0);
}

static void
button_set_badge_text(id self, SEL cmd, id text)
{
	(void)cmd;
	button_set_badge_value(self, text);
}

static void
button_right_mouse_down(id self, SEL cmd, id event)
{
	(void)cmd;
	button_show_menu(self, event, "task rightMouseDown");
}

static void
button_ensure_hover_frame(id self)
{
	struct task_button *b = button_data(self);
	const struct frame_key *key = &b->frame_key;
	id owner;

	if (b->cache_trim_gen != cache_trim_gen) {
		clear_image(&b->frame_images[1]);
		clear_image(&b->icon_images[1]);
		b->cache_trim_gen = cache_trim_gen;
	}
	if (!b->frame_images[1] && key->valid && key->state < ARTWORK_STATES &&
	    (owner = objc_loadWeakRetained(&b->owner))) {
		b->frame_images[1] = artwork_image(
			applet_data(owner)->artwork, key->top, key->state, 1,
			key->width, key->height, key->scale);
		CFRelease(owner);
	}
}

static void
button_mouse_entered(id self, SEL cmd, id event)
{
	struct task_button *b = button_data(self);

	(void)cmd;
	(void)event;
	if (b->hovered)
		return;
	b->hovered = 1;
	button_ensure_hover_frame(self);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
button_mouse_exited(id self, SEL cmd, id event)
{
	struct task_button *b = button_data(self);

	(void)cmd;
	(void)event;
	if (!b->hovered)
		return;
	b->hovered = 0;
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
button_super_with_modifiers(id self, SEL cmd, id event, size_t next,
                            size_t rest)
{
	button_with_modifiers(button_data(self), next, rest, ^{
	  MSUPER1(void, self, objc_getClass("NSButton"), cmd, id, event);
	});
}

static void
button_mouse_down(id self, SEL cmd, id event)
{
	size_t mods = MSG(size_t, event, "modifierFlags");

	if (mods & CONTROL_KEY_MASK) {
		button_show_menu(self, event, "task rightMouseDown");
		return;
	}
	button_run_popup_prepare(self);
	button_super_with_modifiers(self, cmd, event, mods, 0);
}

static void
button_perform_click(id self, SEL cmd, id sender)
{
	button_super_with_modifiers(self, cmd, sender, 0,
	                            button_data(self)->pending_modifiers);
}

static void
button_sync_colors(id button, const struct badge_colors *colors)
{
	struct task_button *b = button_data(button);

	if (!memcmp(&b->colors, colors, sizeof(*colors)))
		return;
	b->colors = *colors;
	drop_rendered(b, 1);
	MV1(button, "setNeedsDisplay:", BOOL, YES);
}

static void
button_set_string_if_changed(id button, SEL getter, SEL setter, id value)
{
	id current = MSG_SEL(id, button, getter);

	if (current != value && !mkd_eq(current, value))
		MSG1_SEL(void, button, setter, id, value);
}

Class
mkd_icon_task_button_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithFrame:", (IMP)button_init_with_frame, NULL },
		{ "dealloc", (IMP)button_dealloc, NULL },
		{ "iconRect", (IMP)button_icon_rect, MKD_ENC_RECT "@:" },
		{ "setIconImage:", (IMP)button_set_icon_image, "v@:@" },
		{ "setBadgeText:", (IMP)button_set_badge_text, "v@:@" },
		{ "mouseEntered:", (IMP)button_mouse_entered, "v@:@" },
		{ "mouseExited:", (IMP)button_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)button_mouse_down, "v@:@" },
		{ "performClick:", (IMP)button_perform_click, "v@:@" },
		{ "rightMouseDown:", (IMP)button_right_mouse_down, "v@:@" },
		{ "updateTrackingAreas", (IMP)button_update_tracking_areas,
		  NULL },
		{ "isFlipped", (IMP)mkd_view_return_yes, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "isAccessibilitySelected",
		  (IMP)button_is_accessibility_selected, "B@:" },
		{ "layout", (IMP)button_layout, NULL },
		{ "updateLayer", (IMP)button_update_layer, NULL },
		{ "acceptsFirstMouse:", (IMP)mkd_view_accepts_first_mouse,
		  NULL },
		{ "accessibilityPerformShowMenu",
		  (IMP)button_accessibility_show_menu, "B@:" },
		{ "accessibilityPerformPress", (IMP)button_accessibility_press,
		  "B@:" }
	};

	if (!task_button_type)
		task_button_type =
			mkd_define_class("NSButton", "MKDIconTaskButton",
			                 sizeof(struct task_button), methods,
			                 sizeof(methods) / sizeof(*methods),
			                 &task_button_offset);
	return task_button_type;
}

static id
applet_init_with_assets(id self, SEL cmd, id dir, id model)
{
	struct task_applet *s;

	(void)cmd;
	if (!(self = MSUPER1(id, self, objc_getClass("NSView"),
	                     MKD_SEL("initWithFrame:"), CGRect,
	                     CGRectMake(0, 0, 0, 24))))
		return 0;
	mkd_view_enable_layer(self);
	s = applet_data(self);
	s->weak = mkd_wbox_new(self);
	s->colors = load_badge_colors(0);
	s->top = 1;
	s->artwork = artwork_open(mkd_fsrep(dir), s->top);
	mkd_assign_copy(&s->assets_dir, dir);
	mkd_assign(&s->model, model);
	s->buttons = MC("NSMutableDictionary", "new");
	mkd_assign(&s->items, MC("NSArray", "array"));
	MV1(self, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(self, "setAccessibilityLabel:", id, STR("Applications"));
	return self;
}

static id
applet_button_for_item(struct task_applet *s, id item)
{
	id key = mkd_get(item, "id");

	return key ? MSG1(id, s->buttons, "objectForKey:", id, key) : 0;
}

static void
button_sync_icon(id button, id item, id finder_icon, id finder_icon_dir)
{
	id url = mkd_get(item, "url");
	int finder = is_finder(item);

	if (!url)
		url = STR("");
	if (finder && finder_icon)
		button_set_icon_source(button, finder_icon, 0, 0);
	else if (finder && finder_icon_dir)
		button_set_icon_source(button, 0, finder_icon_dir, url);
	else
		button_set_icon_source(button, 0, 0, url);
}

static void
applet_sync_finder_icons(struct task_applet *s)
{
	size_t i, n = mkd_count(s->items);
	id item, button;

	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		if (is_finder(item) &&
		    (button = applet_button_for_item(s, item)))
			button_sync_icon(button, item, s->finder_icon,
			                 s->finder_icon_dir);
	}
}

static id
applet_assets_directory(id self, SEL cmd)
{
	(void)cmd;
	return applet_data(self)->assets_dir;
}

static id
applet_items(id self, SEL cmd)
{
	(void)cmd;
	return applet_data(self)->items;
}

static id
applet_task_buttons(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	return s->ordered_buttons ? s->ordered_buttons :
	                            MC("NSArray", "array");
}

static void
applet_set_launcher_inset(id self, SEL cmd, CGFloat inset)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (s->launcher_inset == inset)
		return;
	s->launcher_inset = inset;
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_set_rendering_scale(id self, SEL cmd, CGFloat scale)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if ((scale != 0 && scale != 1 && scale != 2) ||
	    s->rendering_scale == scale)
		return;
	s->rendering_scale = scale;
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_reload_artwork(id self, id dir, int top)
{
	struct task_applet *s = applet_data(self);
	struct task_artwork *artwork = artwork_open(mkd_fsrep(dir), top);

	s->top = top;
	if (dir != s->assets_dir)
		mkd_assign_copy(&s->assets_dir, dir);
	artwork_close(s->artwork);
	s->artwork = artwork;
	s->artwork_revision++;
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
applet_set_top_edge(id self, SEL cmd, BOOL top)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (s->top != (top != 0))
		applet_reload_artwork(self, s->assets_dir, top != 0);
}

static void
applet_set_frame_size(id self, SEL cmd, CGSize size)
{
	MSUPER1(void, self, objc_getClass("NSView"), cmd, CGSize, size);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static id
applet_create_button(id self, id item_id)
{
	struct task_applet *s = applet_data(self);
	Class type = mkd_icon_task_button_class();
	id button;

	if (!type)
		return 0;
	button = MSG1(id, MID((id)type, "alloc"), "initWithFrame:", CGRect,
	              CGRectZero);
	mkd_assign_copy(&button_data(button)->item_id, item_id);
	objc_initWeak(&button_data(button)->owner, self);
	MV1(button, "setTarget:", id, self);
	MV1(button, "setAction:", SEL, MKD_SEL("openTask:"));
	mkd_set(s->buttons, item_id, button);
	MV1(self, "addSubview:", id, button);
	CFRelease(button);
	return button;
}

static void
applet_set_items(id self, SEL cmd, id items)
{
	struct task_applet *s = applet_data(self);
	id keep, keys, item, role, item_id, button, label, ordered;
	size_t i, n;

	(void)cmd;
	if (s->items && mkd_eq(s->items, items))
		return;
	mkd_assign_copy(&s->items, items);
	s->has_launcher = 0;
	s->task_count = 0;
	keep = MC("NSMutableSet", "new");
	n = mkd_count(s->items);
	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		if (is_finder(item))
			s->has_launcher = 1;
		else
			s->task_count++;
		if ((role = mkd_get(item, "role")) &&
		    mkd_eq(role, (id)CFSTR("spacer")))
			continue;
		item_id = mkd_get(item, "id");
		mkd_add(keep, item_id);
		if (!(button = MSG1(id, s->buttons, "objectForKey:", id,
		                    item_id)) &&
		    !(button = applet_create_button(self, item_id)))
			continue;
		button_set_badge_value(button, mkd_get(item, "badge"));
		button_sync_colors(button, &s->colors);
		button_data(button)->active = is_item_active(s, item);
		label = mkd_get(item, "label");
		button_set_string_if_changed(
			button, MKD_SEL("accessibilityLabel"),
			MKD_SEL("setAccessibilityLabel:"), label);
		button_set_string_if_changed(button, MKD_SEL("toolTip"),
		                             MKD_SEL("setToolTip:"), label);
		button_sync_icon(button, item, s->finder_icon,
		                 s->finder_icon_dir);
	}
	keys = mkd_copy(MID(s->buttons, "allKeys"));
	n = mkd_count(keys);
	for (i = 0; i < n; i++) {
		item_id = mkd_at(keys, i);
		if (mkd_has(keep, item_id))
			continue;
		button = MSG1(id, s->buttons, "objectForKey:", id, item_id);
		button_detach(button);
		MV(button, "removeFromSuperview");
		mkd_del(s->buttons, item_id);
	}
	CFRelease(keys);
	CFRelease(keep);
	ordered = mkd_arr();
	n = mkd_count(s->items);
	for (i = 0; i < n; i++)
		if ((button = applet_button_for_item(s, mkd_at(s->items, i))))
			mkd_add(ordered, button);
	mkd_assign_copy(&s->ordered_buttons, ordered);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_set_activation_failed(id self, SEL cmd, id handler)
{
	(void)cmd;
	mkd_assign_block(&applet_data(self)->activation_failed, handler);
}

static void
applet_set_popup_open(id self, SEL cmd, id handler)
{
	(void)cmd;
	mkd_assign_block(&applet_data(self)->popup_open, handler);
}

static void
applet_set_popup_prepare(id self, SEL cmd, id handler)
{
	(void)cmd;
	mkd_assign_block(&applet_data(self)->popup_prepare, handler);
}

static void
applet_set_menu_open_button(id self, SEL cmd, id button)
{
	struct task_applet *s = applet_data(self);
	size_t i, n = mkd_count(s->ordered_buttons);

	(void)cmd;
	for (i = 0; i < n; i++) {
		id btn = mkd_at(s->ordered_buttons, i);
		struct task_button *b = button_data(btn);
		int open = btn == button;

		if (b->menu_open == open)
			continue;
		b->menu_open = open;
		if (open)
			button_ensure_hover_frame(btn);
		MV1(btn, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
applet_set_assets_directory(id self, SEL cmd, id dir)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (!s->assets_dir || !mkd_eq(s->assets_dir, dir))
		applet_reload_artwork(self, dir, s->top);
}

static void
applet_set_active_pid(id self, SEL cmd, id pid)
{
	struct task_applet *s = applet_data(self);
	size_t i, n;
	id item, button;

	(void)cmd;
	if (s->active_pid == pid ||
	    (s->active_pid && mkd_eq(s->active_pid, pid)))
		return;
	mkd_assign_copy(&s->active_pid, pid);
	n = mkd_count(s->items);
	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		if ((button = applet_button_for_item(s, item)))
			button_data(button)->active = is_item_active(s, item);
	}
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_set_finder_icon(id self, SEL cmd, id icon)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	mkd_assign(&s->finder_icon, icon);
	applet_sync_finder_icons(s);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
applet_set_finder_icon_directory(id self, SEL cmd, id dir)
{
	struct task_applet *s = applet_data(self);

	(void)cmd;
	if (objects_equal(s->finder_icon_dir, dir))
		return;
	mkd_assign_copy(&s->finder_icon_dir, dir);
	applet_sync_finder_icons(s);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
applet_set_colors_file(id self, SEL cmd, id path)
{
	struct task_applet *s = applet_data(self);
	size_t i, n;
	id buttons;

	(void)cmd;
	mkd_assign_copy(&s->colors_file, path);
	s->colors = load_badge_colors(mkd_fsrep(path));
	buttons = MID(s->buttons, "allValues");
	n = mkd_count(buttons);
	for (i = 0; i < n; i++)
		button_sync_colors(mkd_at(buttons, i), &s->colors);
}

/* Width of the launcher slot plus its gap, or 0 without a launcher. */
static double
applet_launcher_width(id self)
{
	struct task_applet *s = applet_data(self);
	double h = mkd_bounds(self).size.height;
	double slot;
	double width;
	struct insets m;

	if (!s->has_launcher)
		return 0;
	slot = fmax(0, h - fmax(0, s->launcher_inset) * 2);
	if (s->artwork) {
		m = artwork_margins(s->artwork, s->top);
		width = frame_width(h, m);
		slot = fmax(slot, icon_box(width, h, width, m).size.width);
	}
	return slot + 4;
}

static CGSize
applet_intrinsic_content_size(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	double h = mkd_bounds(self).size.height;
	double width = 0;

	(void)cmd;
	if (s->artwork)
		width = applet_launcher_width(self) +
		        frame_width(h, artwork_margins(s->artwork, s->top)) *
		                (double)s->task_count;
	return CGSizeMake(width, h);
}

static CGFloat
applet_rendering_scale(id self, SEL cmd)
{
	(void)cmd;
	return applet_data(self)->rendering_scale;
}

static CGFloat
applet_minimum_content_width(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	double h, height, available;
	struct insets m;

	(void)cmd;
	h = mkd_bounds(self).size.height;
	height = fmin(h, 48);
	if (!s->artwork || height <= 0)
		return 0;
	m = artwork_margins(s->artwork, s->top);
	available = height - m.top - m.bottom;
	return applet_launcher_width(self) +
	       fmax(0, height + m.left + m.right -
	                       minimum_margin(m.top, available) -
	                       minimum_margin(m.bottom, available)) *
	               (double)s->task_count;
}

static unsigned
item_frame_state(id item, int active, int finder)
{
	if (finder)
		return UINT_MAX;
	if (mkd_flag(mkd_get(item, "attention")))
		return 4;
	if (!mkd_flag(mkd_get(item, "running")))
		return 0;
	if (mkd_flag(mkd_get(item, "hidden")) ||
	    mkd_flag(mkd_get(item, "minimized")))
		return 3;
	if (active)
		return 2;
	return 1;
}

static unsigned
button_frame_state(const struct task_button *b, id item, int finder)
{
	return item_frame_state(item, b->active, finder);
}

static void
applet_layout_button(struct task_applet *s, const struct layout_metrics *lm,
                     id button, id item, int finder, double x, double slot)
{
	struct task_button *b = button_data(button);
	double h = lm->height;
	double offset = finder ? (slot - lm->width) / 2 : 0;
	unsigned state = button_frame_state(b, item, finder);
	struct frame_key key = {
		s->artwork_revision, state, s->top, 1, slot, h, lm->scale
	};
	/* Native icons paint about four fifths of the Dock canvas. */
	double side = finder ? lm->icon_size :
	                       fmin(round(lm->icon_size * 1.25),
	                            floor(fmin(slot, h)));
	CGRect icon_rect =
		CGRectMake((slot - side) / 2,
		           fmin(h - side, fmax(0, CGRectGetMidY(lm->icon_box) -
		                                          side / 2)),
		           side, side);
	CGRect box = CGRectOffset(lm->icon_box, offset, 0);

	mkd_set_frame_if(button, CGRectMake(x, 0, slot, h));
	if (!frame_key_equal(&b->frame_key, &key)) {
		clear_image(&b->frame_images[0]);
		clear_image(&b->frame_images[1]);
		if (!finder) {
			b->frame_images[0] =
				artwork_image(s->artwork, s->top, state, 0,
				              slot, h, lm->scale);
			if (b->hovered || b->menu_open)
				b->frame_images[1] = artwork_image(
					s->artwork, s->top, state, 1, slot, h,
					lm->scale);
		}
		b->frame_key = key;
		MV1(button, "setNeedsDisplay:", BOOL, YES);
	}
	if (!CGRectEqualToRect(b->icon_box, box) ||
	    !CGRectEqualToRect(b->icon_rect, icon_rect)) {
		b->icon_box = box;
		b->icon_rect = icon_rect;
		drop_rendered(b, 1);
		MV1(button, "setNeedsDisplay:", BOOL, YES);
	}
	if (b->scale != lm->scale) {
		b->scale = lm->scale;
		drop_rendered(b, 0);
		MV1(button, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
applet_layout(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	struct layout_metrics lm;
	struct insets m;
	CGRect bounds = mkd_bounds(self);
	double x = 0, launcher, slot;
	size_t i, n;
	id item, button;
	int finder;

	MSUPER(void, self, objc_getClass("NSView"), cmd);
	lm.height = bounds.size.height;
	if (!s->artwork || lm.height <= 0)
		return;
	m = artwork_margins(s->artwork, s->top);
	lm.width = frame_width(lm.height, m);
	launcher = applet_launcher_width(self);
	if (s->task_count)
		lm.width =
			fmin(lm.width, fmax(0, bounds.size.width - launcher) /
			                       (double)s->task_count);
	lm.scale = mkd_backing_scale(self, s->rendering_scale);
	if (lm.scale != 1 && lm.scale != 2)
		lm.scale = 2;
	lm.icon_box = icon_box(lm.width, lm.height, lm.width, m);
	lm.icon_size = task_icon_size(lm.icon_box);
	n = mkd_count(s->items);
	for (i = 0; i < n; i++) {
		item = mkd_at(s->items, i);
		button = applet_button_for_item(s, item);
		finder = is_finder(item);
		slot = finder ? launcher - 4 : lm.width;
		if (button)
			applet_layout_button(s, &lm, button, item, finder, x,
			                     slot);
		x += finder ? launcher : lm.width;
	}
}

static void
applet_open_task(id self, SEL cmd, id button)
{
	struct task_applet *s = applet_data(self);
	id item_id = button_data(button)->item_id;
	mkd_wbox weak = s->weak;
	ErrorHandler completion = ^(id err) {
	  id owner = mkd_wbox_load(weak);

	  if (err && owner && applet_data(owner)->activation_failed)
		  applet_data(owner)->activation_failed(err);
	  mkd_rel(owner);
	};

	(void)cmd;
	if (!item_id ||
	    MSG1(id, s->buttons, "objectForKey:", id, item_id) != button ||
	    !s->model)
		return;
	MSG3(void, s->model, "performAction:item:completion:", size_t,
	     (button_data(button)->pending_modifiers & OPTION_COMMAND_MASK) ==
	             COMMAND_KEY_MASK,
	     id, item_id, ErrorHandler, completion);
}

void
mkd_icon_task_button_activate(id btn, unsigned long mods)
{
	struct task_button *b;
	id owner;

	if (!is_task_button(btn) || !MB(btn, "isEnabled"))
		return;
	b = button_data(btn);
	if (!(owner = objc_loadWeakRetained(&b->owner)))
		return;
	button_with_modifiers(b, (size_t)mods, 0, ^{
	  applet_open_task(owner, NULL, btn);
	});
	CFRelease(owner);
}

static void
applet_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static void
applet_view_did_change_backing_properties(id self, SEL cmd)
{
	MSUPER(void, self, objc_getClass("NSView"), cmd);
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
applet_dealloc(id self, SEL cmd)
{
	struct task_applet *s = applet_data(self);
	id buttons = s->buttons ? MID(s->buttons, "allValues") : 0;
	id *fields[9] = {
		&s->model,      &s->buttons,     &s->ordered_buttons,
		&s->assets_dir, &s->colors_file, &s->items,
		&s->active_pid, &s->finder_icon, &s->finder_icon_dir
	};
	size_t i, n = mkd_count(buttons);

	artwork_close(s->artwork);
	s->artwork = 0;
	for (i = 0; i < n; i++)
		button_detach(mkd_at(buttons, i));
	for (i = 0; i < 9; i++)
		mkd_assign(fields[i], 0);
	mkd_assign_block(&s->activation_failed, 0);
	mkd_assign_block(&s->popup_open, 0);
	mkd_assign_block(&s->popup_prepare, 0);
	if (s->weak) {
		mkd_rel((id)s->weak);
		s->weak = 0;
	}
	MSUPER(void, self, objc_getClass("NSView"), cmd);
}

void
mkd_icon_task_manager_mirror_to_layer(id applet, id container,
                                      pid_t active_pid)
{
	struct task_applet *s;
	id pid_obj, subs, item, button, sub;
	size_t i, n, need = 0, have;
	int k;

	if (!applet || !container || !task_applet_type ||
	    !MSG1(BOOL, applet, "isKindOfClass:", id, (id)task_applet_type))
		return;
	s = applet_data(applet);
	pid_obj = active_pid > 0 ? mkd_integer(active_pid) : 0;
	n = mkd_count(s->items);
	mkd_tx_begin();
	subs = MID(container, "sublayers");
	have = mkd_count(subs);
	for (i = 0; i < n; i++) {
		struct task_button *b;
		CGRect bf, frames[3];
		CGImageRef images[3];
		CGFloat scale;
		int finder, active, own_frame = 0;
		unsigned state;

		item = mkd_at(s->items, i);
		if (!(button = applet_button_for_item(s, item)))
			continue;
		b = button_data(button);
		bf = mkd_frame(button);
		scale = button_scale(b);
		finder = is_finder(item);
		active = pid_obj ?
		                 mkd_has(mkd_get(item, "pids"), pid_obj) != 0 :
		                 mkd_flag(mkd_get(item, "active")) != 0;
		state = item_frame_state(item, active, finder);
		if (!finder && s->artwork) {
			struct frame_key want = {
				s->artwork_revision, state,          s->top, 1,
				bf.size.width,       bf.size.height, scale
			};

			if (b->frame_images[0] &&
			    frame_key_equal(&b->frame_key, &want)) {
				images[0] = b->frame_images[0];
			} else {
				images[0] = artwork_image(
					s->artwork, s->top, state, 0,
					bf.size.width, bf.size.height, scale);
				own_frame = images[0] != 0;
			}
		} else {
			images[0] = 0;
		}
		images[1] = button_icon_image(b, 0);
		images[2] = button_badge(b)->line ? button_badge_image(b) : 0;
		frames[0] = bf;
		frames[1] = CGRectMake(bf.origin.x + b->icon_rect.origin.x,
		                       bf.origin.y + bf.size.height -
		                               CGRectGetMaxY(b->icon_rect),
		                       b->icon_rect.size.width,
		                       b->icon_rect.size.height);
		frames[2] = CGRectMake(bf.origin.x + b->badge_frame.origin.x,
		                       bf.origin.y + bf.size.height -
		                               CGRectGetMaxY(b->badge_frame),
		                       b->badge_frame.size.width,
		                       b->badge_frame.size.height);
		for (k = 0; k < 3; k++) {
			if (need < have) {
				sub = mkd_at(subs, need);
			} else {
				sub = mkd_view_make_layer();
				MV1(sub, "setContentsGravity:", id,
				    kCAGravityResize);
				MV1(sub, "setMinificationFilter:", id,
				    kCAFilterLanczos);
				MV1(container, "addSublayer:", id, sub);
			}
			layer_slot_update(sub, frames[k], images[k], scale);
			need++;
		}
		if (own_frame)
			CGImageRelease(images[0]);
	}
	if (have > need) {
		while (have > need) {
			have--;
			MV(mkd_at(subs, have), "removeFromSuperlayer");
		}
	}
	mkd_tx_commit();
}

Class
mkd_icon_task_manager_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "initWithAssets:model:", (IMP)applet_init_with_assets,
		  "@@:@@" },
		{ "isOpaque", (IMP)mkd_view_return_no, "B@:" },
		{ "wantsUpdateLayer", (IMP)mkd_view_return_yes, "B@:" },
		{ "dealloc", (IMP)applet_dealloc, "v@:" },
		{ "updateLayer", (IMP)applet_update_layer, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)applet_view_did_change_backing_properties, "v@:" },
		{ "accessibilityChildren", (IMP)applet_task_buttons, "@@:" },
		{ "taskButtons", (IMP)applet_task_buttons, "@@:" },
		{ "assetsDirectory", (IMP)applet_assets_directory, "@@:" },
		{ "items", (IMP)applet_items, "@@:" },
		{ "setAssetsDirectory:", (IMP)applet_set_assets_directory,
		  "v@:@" },
		{ "setMenuOpenButton:", (IMP)applet_set_menu_open_button,
		  "v@:@" },
		{ "setActivePID:", (IMP)applet_set_active_pid, "v@:@" },
		{ "setFinderIcon:", (IMP)applet_set_finder_icon, "v@:@" },
		{ "setFinderIconDirectory:",
		  (IMP)applet_set_finder_icon_directory, "v@:@" },
		{ "setColorsFile:", (IMP)applet_set_colors_file, "v@:@" },
		{ "setActivationFailed:", (IMP)applet_set_activation_failed,
		  "v@:@?" },
		{ "setPopupOpen:", (IMP)applet_set_popup_open, "v@:@?" },
		{ "setPopupPrepare:", (IMP)applet_set_popup_prepare, "v@:@?" },
		{ "setItems:", (IMP)applet_set_items, "v@:@" },
		{ "renderingScale", (IMP)applet_rendering_scale, "d@:" },
		{ "minimumContentWidth", (IMP)applet_minimum_content_width,
		  "d@:" },
		{ "setRenderingScale:", (IMP)applet_set_rendering_scale,
		  "v@:d" },
		{ "setLauncherInset:", (IMP)applet_set_launcher_inset,
		  "v@:d" },
		{ "setTopEdge:", (IMP)applet_set_top_edge, "v@:B" },
		{ "intrinsicContentSize", (IMP)applet_intrinsic_content_size,
		  NULL },
		{ "setFrameSize:", (IMP)applet_set_frame_size, NULL },
		{ "layout", (IMP)applet_layout, NULL },
		{ "openTask:", (IMP)applet_open_task, "v@:@" }
	};

	if (!task_applet_type)
		task_applet_type =
			mkd_define_class("NSView", "MKDIconTaskManager",
			                 sizeof(struct task_applet), methods,
			                 sizeof(methods) / sizeof(*methods),
			                 &task_applet_offset);
	return task_applet_type;
}
