/* Internal shared state between icon-task-manager.c and task-artwork.c.
 * Requires CoreFoundation, CoreGraphics, CoreText, objc/runtime, stddef,
 * stdint, ../dock/frame.h, ../raster-cache.h. */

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

struct frame_key {
	uint64_t artwork_revision;
	unsigned state;
	int top, valid;
	double width, height, scale;
};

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

extern uint64_t task_cache_trim_gen;

static inline void
release_ref(CFTypeRef ref)
{
	if (ref)
		CFRelease(ref);
}

static inline void
clear_image(CGImageRef *image)
{
	if (*image) {
		CGImageRelease(*image);
		*image = 0;
	}
}

static inline CGFloat
button_scale(const struct task_button *b)
{
	return b->scale > 0 ? b->scale : 2;
}

static inline int
objects_equal(id a, id b)
{
	return a == b || (a && b && mkd_eq(a, b));
}

struct insets artwork_margins(const struct task_artwork *a, int top);
double minimum_margin(double margin, double available);
double frame_width(double height, struct insets m);
struct task_artwork *artwork_open(const char *dir, int top);
void artwork_close(struct task_artwork *a);
CGImageRef artwork_image(struct task_artwork *a, int top, unsigned state,
                         int hover, double width, double height, double scale);
CGRect icon_box(double w, double h, double min, struct insets m);
struct badge_colors load_badge_colors(const char *path);
double task_icon_size(CGRect box);
void badge_locale_clear(struct task_button *b);
void drop_rendered(struct task_button *b, int badge);
const struct badge *button_badge(struct task_button *b);
CGImageRef button_icon_image(struct task_button *b, int highlighted);
CGImageRef button_badge_image(struct task_button *b);
