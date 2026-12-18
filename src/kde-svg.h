struct kde_svg;
struct kde_cli {
	const char *data_dir, *colors, *scheme_colors, *accent, *pos[3];
	int solid, npos;
};
struct kde_svg *kde_svg_open_css(const char *, const char *);
struct kde_svg *kde_svg_open_icon(const char *, const char *);
void kde_svg_init_threads(void);
struct kde_svg *kde_svg_open_theme_layered(const char *, const char *,
                                           const char *, const char *,
                                           const char *, const char *);
void kde_svg_close(struct kde_svg *);
int kde_svg_has(const struct kde_svg *, const char *);
int kde_svg_bounds(const struct kde_svg *, const char *, struct kde_rect *);
int kde_svg_paint(const struct kde_svg *, cairo_t *, const char *,
                  struct kde_rect);
int kde_svg_render_png(const struct kde_svg *, const char *, int, int,
                       const char *, int, const struct kde_rect *);
int kde_svg_render_png_bounds(const struct kde_svg *, const char *,
                              struct kde_rect, int, int, const char *, int,
                              const struct kde_rect *);
int kde_svg_render_doc_png(const struct kde_svg *, int, const char *, char *,
                           size_t);
int kde_svg_render_icon(const char *, const char *, int, const char *, char *,
                        size_t);
double kde_svg_hint(const struct kde_svg *, const char *, const char *,
                    const char *, int, double);
void kde_svg_write_hints(FILE *, const struct kde_svg *, const char *,
                         const char *, const char *, const char *, double);
int kde_svg_export_piece(const struct kde_svg *, FILE *, const char *,
                         const char *, const char *, int, int, int);
void kde_svg_export_frame(const struct kde_svg *, FILE *, const char *,
                          const char *, const char *, int, int, int);
int kde_svg_cli(int, char **, int, const char *, struct kde_cli *);
