struct vec;
struct kde_rgb {
	int r, g, b;
};
struct kde_rect {
	double x, y, w, h;
};
void kde_ini_walk(const char *,
                  int (*)(const char *, const char *, const char *, void *),
                  void *);
int kde_ini_get_buf(const char *, const char *, const char *, char *, size_t);
int kde_ini_get(const char *, const char *, const char *, char *, size_t);
int kde_parse_color(const char *, struct kde_rgb *);
char *kde_read_gz(const char *, size_t, size_t *);
char *kde_data_dir(const char *);
char *kde_find_color_scheme(const char *, const char *);
char *kde_resolve_color_path(const char *, const char *);
void kde_theme_chain(const char *, const char *, struct vec *);
char *kde_pick_theme_colors(const struct vec *, int);
char *kde_stylesheet(const char *, const char *, const char *, const char *,
                     const char *);
void kde_resolve_tray_colors(const char *, const char *, const char *,
                             struct kde_rgb *, struct kde_rgb *,
                             struct kde_rgb *);
const char *kde_svg_find_attr(const char *, const char *, const char *,
                              const char **, const char **);
const char *kde_svg_root_tag(const char *, size_t, const char **);
char *kde_svg_apply_css(const char *, size_t, const char *, int, size_t *);
char *kde_svg_strip_qt4(const char *, size_t, size_t *);
char *kde_svg_normalize_images(const char *, size_t, size_t *);
char *kde_svg_patch_viewport(const char *, size_t, struct kde_rect,
                             struct kde_rect, size_t *);
char *mak4_resolve_icon_table(const char *, const char *, const char *const *,
                              size_t);
