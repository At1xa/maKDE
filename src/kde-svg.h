/*
 * Shared KDE Plasma/Aurorae SVG loading, KColorScheme recolouring,
 * and librsvg/cairo rendering.
 * Prerequisites: <stddef.h>, <stdio.h>, <cairo.h>.
 */

struct kde_rect {
	double x, y, w, h;
};

struct kde_rgb {
	int r, g, b;
};

struct kde_svg;

int kde_svg_parse_color(const char *spec, struct kde_rgb *out);
void kde_svg_resolve_tray_colors(const char *plasma_colors,
                                 const char *scheme_colors,
                                 const char *accent_spec, struct kde_rgb *text,
                                 struct kde_rgb *background,
                                 struct kde_rgb *highlight);
char *kde_svg_stylesheet_layered(const char *plasma_colors,
                                 const char *scheme_colors,
                                 const char *accent_spec);
struct kde_svg *kde_svg_open_theme(const char *input, const char *rel_path,
                                   const char *data_dir,
                                   const char *colors_override, int full_sets);
struct kde_svg *
kde_svg_open_theme_layered(const char *input, const char *rel_path,
                           const char *data_dir, const char *plasma_colors,
                           const char *scheme_colors, const char *accent_spec,
                           int full_sets);
struct kde_svg *kde_svg_open_css(const char *svg_path, const char *css);
struct kde_svg *kde_svg_open_icon(const char *svg_path, const char *css);
void kde_svg_close(struct kde_svg *svg);
void kde_svg_init_threads(void);

char *kde_stylesheet(const char *colors_path, int full_sets);
int kde_ini_get(const char *path, const char *group, const char *key,
                char *out, size_t cap);

int kde_svg_has(const struct kde_svg *svg, const char *id);
int kde_svg_bounds(const struct kde_svg *svg, const char *id,
                   struct kde_rect *out);
int kde_svg_paint(const struct kde_svg *svg, cairo_t *cr, const char *id,
                  struct kde_rect dst);
int kde_svg_render_png(const struct kde_svg *svg, const char *id, int w, int h,
                       const char *out_path, int mirror_h,
                       const struct kde_rect *target);
int kde_svg_render_doc_png(const struct kde_svg *svg, int size_px,
                           const char *png_out, char *err, size_t err_cap);
int kde_svg_render_icon(const char *svg_path, const char *css, int size_px,
                        const char *png_out, char *err, size_t err_cap);

double kde_svg_hint(const struct kde_svg *svg, const char *pfx,
                    const char *edge, const char *kind, int vertical,
                    double dflt);
void kde_svg_write_hints(FILE *tsv, const struct kde_svg *svg, const char *row,
                         const char *label, const char *pfx, const char *kind,
                         double dflt);
void kde_svg_export_piece(const struct kde_svg *svg, FILE *tsv,
                          const char *out_dir, const char *out_id,
                          const char *src_id, int w, int h, int mirror_h);
