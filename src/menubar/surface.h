/* Surface config, raster LRU, panel artwork cache, backdrop material.
 * Requires CoreGraphics, stddef.h, objc/runtime.h and panel-geometry.h. */
#define MKD_RASTER_ENTRIES 64
#define MKD_RASTER_BUDGET (64UL * 1024 * 1024)
struct mkd_frame_assets;
struct mkd_panel_assets {
	char *dir;
	const char *side;
	struct mkd_frame_assets *assets;
	unsigned refs;
};
struct mkd_surface {
	CGRect window, frame, content;
	unsigned borders;
	CGFloat thickness;
	struct mkd_panel_geometry geometry;
};
struct mkd_blur {
	int strength, saturation, noise;
	struct mkd_contrast contrast;
};
struct mkd_raster_key {
	const char *directory;
	unsigned side, borders, mask;
	double width, height, scale;
};
struct mkd_raster_entry {
	struct mkd_raster_key key;
	CGImageRef image;
	size_t bytes;
};
struct mkd_raster_cache {
	struct mkd_raster_entry entries[MKD_RASTER_ENTRIES];
	size_t count, bytes;
};
struct mkd_panel_shadow_assets {
	CGImageRef tiles[8];
	double sizes[8][2];
	int hints[4];
};
#define mkd_panel_assets_frame(a) ((a) ? (a)->assets : 0)
#define mkd_panel_assets_side(a) ((a) ? (a)->side : 0)
#define mkd_panel_image(d, l, b, w, h, s, e, n) \
        mkd_panel_render((d), (l), (b), (w), (h), (s), 0, (e), (n))
#define mkd_surface_layout(c, s, f) \
        mkd_surface_lcfg(mkd_surface_config(c), (s), (f))
id mkd_surface_read(id, unsigned long);
id mkd_surface_configuration(id, unsigned long);
const char *mkd_surface_validate(id);
const char *mkd_surface_validate_owner(id, int);
struct mkd_panel_config mkd_surface_config(id);
struct mkd_surface mkd_surface_lcfg(struct mkd_panel_config, CGRect,
                                      struct mkd_panel_insets);
struct mkd_blur mkd_surface_blur(id);
struct mkd_surface mkd_surface_for(id, CGRect, int, double);
id mkd_surface_color(id, id);
int mkd_surface_rgb(id, double[3]);
id mkd_surface_font(id);
id mkd_surface_bold_font(id);
CGImageRef mkd_raster_get(struct mkd_raster_cache *,
                           const struct mkd_raster_key *);
int mkd_raster_put(struct mkd_raster_cache *, const struct mkd_raster_key *,
                    CGImageRef, size_t, size_t);
void mkd_raster_clear(struct mkd_raster_cache *);
#pragma GCC visibility push(hidden)
struct mkd_panel_assets *mkd_panel_assets_retain(const char *, const char *,
                                                   char *, size_t);
void mkd_panel_assets_release(struct mkd_panel_assets *);
int mkd_panel_margins_err(const char *, const char *, double[4], char *,
                           size_t);
CGImageRef mkd_panel_render(const char *, const char *, unsigned, double,
                             double, double, unsigned, char *, size_t);
CGImageRef mkd_panel_mask(const char *, const char *, unsigned, double,
                           double, double, char *, size_t);
CGImageRef mkd_panel_stretch_mask(const char *, const char *, unsigned,
                                   double, double, double, char *, size_t);
int mkd_panel_shadow(const char *, struct mkd_panel_shadow_assets *, char *,
                      size_t);
void mkd_panel_shadow_release(struct mkd_panel_shadow_assets *);
void mkd_panel_cache_clear(void);
void mkd_panel_cache_usage(size_t *, size_t *);
#pragma GCC visibility pop
int mkd_panel_material_install(id);
int mkd_panel_material_configure(id, int, struct mkd_contrast, CGImageRef,
                                  CGSize, CGFloat);
int mkd_panel_material_resize(id, CGSize);
int mkd_panel_material_owned(id);
void mkd_panel_material_set_enabled(id, int);
void mkd_panel_material_set_scale(id, double);
void mkd_panel_material_refresh(id);
