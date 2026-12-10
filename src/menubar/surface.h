/* Surface config, raster LRU, panel artwork cache, backdrop material.
 * Requires CoreGraphics, stddef.h, objc/runtime.h and panel-geometry.h. */
#define MAK4_RASTER_ENTRIES 64
#define MAK4_RASTER_BUDGET (64UL * 1024 * 1024)
struct mak4_frame_assets;
struct mak4_panel_assets {
	char *dir;
	const char *side;
	struct mak4_frame_assets *assets;
	unsigned refs;
};
struct mak4_surface {
	CGRect window, frame, content;
	unsigned borders;
	CGFloat thickness;
	struct mak4_panel_geometry geometry;
};
struct mak4_blur {
	int strength, saturation, noise;
	struct mak4_contrast contrast;
};
struct mak4_raster_key {
	const char *directory;
	unsigned side, borders, mask;
	double width, height, scale;
};
struct mak4_raster_entry {
	struct mak4_raster_key key;
	CGImageRef image;
	size_t bytes;
};
struct mak4_raster_cache {
	struct mak4_raster_entry entries[MAK4_RASTER_ENTRIES];
	size_t count, bytes;
};
struct mak4_panel_shadow_assets {
	CGImageRef tiles[8];
	double sizes[8][2];
	int hints[4];
};
#define mak4_panel_assets_frame(a) ((a) ? (a)->assets : 0)
#define mak4_panel_assets_side(a) ((a) ? (a)->side : 0)
#define mak4_panel_image(d, l, b, w, h, s, e, n) \
        mak4_panel_render((d), (l), (b), (w), (h), (s), 0, (e), (n))
#define mak4_surface_layout(c, s, f) \
        mak4_surface_lcfg(mak4_surface_config(c), (s), (f))
id mak4_surface_read(id, unsigned long);
id mak4_surface_configuration(id, unsigned long);
const char *mak4_surface_validate(id);
const char *mak4_surface_validate_owner(id, int);
struct mak4_panel_config mak4_surface_config(id);
struct mak4_surface mak4_surface_lcfg(struct mak4_panel_config, CGRect,
                                      struct mak4_panel_insets);
struct mak4_blur mak4_surface_blur(id);
struct mak4_surface mak4_surface_for(id, CGRect, int, double);
id mak4_surface_color(id, id);
CGImageRef mak4_raster_get(struct mak4_raster_cache *,
                           const struct mak4_raster_key *);
int mak4_raster_put(struct mak4_raster_cache *, const struct mak4_raster_key *,
                    CGImageRef, size_t, size_t);
void mak4_raster_clear(struct mak4_raster_cache *);
#pragma GCC visibility push(hidden)
struct mak4_panel_assets *mak4_panel_assets_retain(const char *, const char *,
                                                   char *, size_t);
void mak4_panel_assets_release(struct mak4_panel_assets *);
int mak4_panel_margins_err(const char *, const char *, double[4], char *,
                           size_t);
CGImageRef mak4_panel_render(const char *, const char *, unsigned, double,
                             double, double, unsigned, char *, size_t);
CGImageRef mak4_panel_mask(const char *, const char *, unsigned, double,
                           double, double, char *, size_t);
CGImageRef mak4_panel_stretch_mask(const char *, const char *, unsigned,
                                   double, double, double, char *, size_t);
int mak4_panel_shadow(const char *, struct mak4_panel_shadow_assets *, char *,
                      size_t);
void mak4_panel_shadow_release(struct mak4_panel_shadow_assets *);
void mak4_panel_cache_clear(void);
void mak4_panel_cache_usage(size_t *, size_t *);
#pragma GCC visibility pop
int mak4_panel_material_install(id);
int mak4_panel_material_configure(id, int, struct mak4_contrast, CGImageRef,
                                  CGSize, CGFloat);
int mak4_panel_material_resize(id, CGSize);
int mak4_panel_material_owned(id);
void mak4_panel_material_set_enabled(id, int);
void mak4_panel_material_set_scale(id, double);
void mak4_panel_material_refresh(id);
