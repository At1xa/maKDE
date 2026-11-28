/* Task button FrameSvg artwork, icon LRU cache, and badge rendering. */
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
#include "../raster-cache.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../text-line.h"
#include "dock-items.h"
#include "dock-menu-icons.h"
#include "icon-highlight.h"
#include "icon-task-manager.h"
#include "view-util.h"
#include "task-manager-internal.h"

struct margin_entry {
	char name[PIECE_NAME_MAX];
	struct insets insets;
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
static struct icon_entry icon_cache[ICON_LRU_CAP];
static size_t icon_cache_count, icon_cache_bytes;
static CFLocaleRef shared_badge_locale;
static CFNumberFormatterRef shared_badge_formatter;
static uint64_t shared_badge_locale_gen;
uint64_t task_cache_trim_gen;
static int shared_badge_locale_watched;

static void
badge_locale_changed(CFNotificationCenterRef c, void *o, CFNotificationName n,
                     const void *obj, CFDictionaryRef info)
{
	(void)c;
	(void)o;
	(void)n;
	(void)obj;
	(void)info;
	if (shared_badge_formatter) {
		CFRelease(shared_badge_formatter);
		shared_badge_formatter = NULL;
	}
	if (shared_badge_locale) {
		CFRelease(shared_badge_locale);
		shared_badge_locale = NULL;
	}
	shared_badge_locale_gen++;
}

static inline unsigned
artwork_slot(int top, unsigned state, int hover)
{
	return ((unsigned)!!top * ARTWORK_STATES + state) * 2 + !!hover;
}

struct insets
artwork_margins(const struct task_artwork *a, int top)
{
	struct insets none = { 0 };

	if (!a || !a->has_margins[!!top])
		return none;
	return a->margins[!!top];
}

/* Scale a margin down when the space it surrounds is under 16 points. */
double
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

double
frame_width(double height, struct insets m)
{
	return height + m.left + m.right;
}

void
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
void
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

struct task_artwork *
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

void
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

CGImageRef
artwork_image(struct task_artwork *a, int top, unsigned state, int hover,
              double w, double h, double scale)
{
	int piece;
	struct mkd_raster_key key;
	CGImageRef img;
	char err[256];
	const char *prefix;
	unsigned found;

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
	found = mkd_frame_assets_present_borders(a->assets[piece],
	                                         a->names[piece]);
	if ((img = mkd_frame_assets_render_borders(a->assets[piece],
	                                           a->names[piece], w, h,
	                                           scale, found, err, 256)))
		mkd_raster_put(&a->rasters, &key, img, 4 * 1024 * 1024, 16);
	return img;
}

CGRect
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

struct badge_colors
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

double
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
		if (!shared_badge_locale_watched) {
			shared_badge_locale_watched = 1;
			CFNotificationCenterAddObserver(
				CFNotificationCenterGetLocalCenter(),
				&shared_badge_locale_watched,
				badge_locale_changed,
				kCFLocaleCurrentLocaleDidChangeNotification,
				NULL,
				CFNotificationSuspensionBehaviorCoalesce);
		}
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

const struct badge *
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

static CGImageRef
url_icon_image(id url_string, double pt, double scale, int highlighted)
{
	Class icon_type = (Class)CLS("ISIcon");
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
		out = mkd_icon_render_square(cg, 0, pt, scale, 0, highlighted);
		CGImageRelease(cg);
		return out;
	}
	if (file)
		img = MSG1(id, ws, "iconForFile:", id, MID(url, "path"));
	if (!img && CLS("UTType") &&
	    (type = MSG1(id, CLS("UTType"), "typeWithFilenameExtension:", id,
	                 STR("webloc"))))
		img = MSG1(id, ws, "iconForContentType:", id, type);
	return mkd_icon_render_square(0, img, pt, scale, 0, highlighted);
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
	struct task_artwork *a;

	while (icon_cache_count > 0)
		icon_cache_remove(icon_cache_count - 1);
	for (a = open_artworks; a; a = a->next)
		mkd_raster_clear(&a->rasters);
	task_cache_trim_gen++;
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
		return mkd_icon_render_square(NULL, b->icon_image, pt, scale,
		                              0, highlighted);
	if (b->icon_dir && (source = directory_icon_image(
				    b->icon_dir, (size_t)(pt * scale)))) {
		image = mkd_icon_render_square(source, nil, pt, scale, 0,
		                               highlighted);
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
		entry.image =
			mkd_icon_render_square(plain, nil, pixels, 1, 0, 1);
	if (!entry.image) {
		pool = objc_autoreleasePoolPush();
		entry.image = render_icon(b, pt, scale, highlighted);
		objc_autoreleasePoolPop(pool);
	}
	if (entry.image && (entry.uid || entry.key))
		icon_cache_insert(entry);
	return entry.image;
}

/* The icon for a hover state, with the badge's mask cut out. */
CGImageRef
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

CGImageRef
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
