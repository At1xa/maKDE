/* Plasma 6 panel geometry, appearance, blur/contrast math and plasmarc. */
#define MKD_PANEL_BOTTOM 2
#define MKD_PANEL_LOCATION_TOP 0
#define MKD_PANEL_LOCATION_BOTTOM 1
#define MKD_PANEL_FILL 0
#define MKD_PANEL_FLOATING_GAP 8
#define MKD_PANEL_LARGE_SPACING 8
#define MKD_PANEL_ADAPTIVE 0
#define MKD_PANEL_LONG_DURATION 200
struct mkd_panel_rect {
	int x, y, w, h;
};
struct mkd_panel_insets {
	int left, top, right, bottom;
};
struct mkd_panel_size {
	double w, h;
};
struct mkd_panel_rectf {
	double x, y, w, h;
};
struct mkd_panel_continuous {
	struct mkd_panel_rectf window, frame;
	unsigned borders;
};
struct mkd_panel_config {
	int location, thickness, length, align, offset, minLength, maxLength,
		floating;
	double floatingness;
};
struct mkd_panel_geometry {
	struct mkd_panel_rect window, frame;
	unsigned borders;
	struct mkd_panel_insets content;
};
struct mkd_panel_shadow_tile {
	struct mkd_panel_rectf dest, crop;
};
struct mkd_panel_shadow {
	struct mkd_panel_shadow_tile tiles[8];
	struct mkd_panel_insets padding;
};
struct mkd_panel_motion {
	double from, target, started;
};
struct mkd_panel_appearance {
	int mode, floating, screenCovered, compositing, floatingApplets;
};
struct mkd_panel_appearance_state {
	int opaque, floatPanel, opaqueApplets, floatingApplets;
};
struct mkd_color_matrix {
	float m[20];
};
struct mkd_contrast {
	int enabled;
	double contrast, intensity, saturation;
};
struct mkd_panel_theme {
	int blurBehind, adaptiveTransparency, contrastEnabled;
	double contrast, intensity, saturation;
};
extern const double mkd_panel_out_cubic[4], mkd_panel_bsig[16];
#define mkd_panel_saturation_matrix(s) mkd_panel_contrast_matrix(1, 1, (s))
#define mkd_panel_blur_sigma(s) \
        ((s) < 0 || (s) > 15 ? 0. : mkd_panel_bsig[s])
#define mkd_panel_motion_active(m, t) \
        ((m).from != (m).target && (t) < (m).started + .2)
#define mkd_panel_motion_settle(m, d) \
        ((m)->from = (m)->target = !(d), (m)->started = 0)
#define mkd_panel_geometry_popup_edge(l, g, f)               \
        (!(l) ? (g).window.y + (g).window.h +                 \
                         ((f) ? 8 - (g).content.bottom : 0) : \
                (g).window.y + ((f) ? (g).content.top - 8 : 0))
#define mkd_panel_layout_continuous(c, s, l, f, m) \
        ((void)(f), mkd_panel_lcore((c), (s), (l), (m), 0, 0))
#define mkd_panel_shadow_layout_continuous(g, t, in) \
        mkd_panel_score(g, t, in, 0)
#define MKD_PR_(r) { (r).x, (r).y, (r).w, (r).h }
#define mkd_panel_shadow_layout(g, t, in)                            \
        mkd_panel_score(                                             \
                (struct mkd_panel_continuous){ MKD_PR_((g).window), \
                                                MKD_PR_((g).frame),  \
                                                (g).borders },        \
                (t), (in), 1)
#define mkd_panel_opacity_mode(n, a)                       \
        (!(a) || ((n) && !strcmp((n), "translucent")) ? 2 : \
         (n) && !strcmp((n), "opaque")                ? 1 : \
                                                        0)
#define mkd_panel_contrast_is_identity(c)                                   \
        (!(c).enabled ||                                                     \
         (fabs((c).contrast - 1) < 1e-6 && fabs((c).intensity - 1) < 1e-6 && \
          fabs((c).saturation - 1) < 1e-6))
struct mkd_panel_continuous mkd_panel_lcore(struct mkd_panel_config,
                                              struct mkd_panel_rect, int, int,
                                              int, int *);
struct mkd_panel_geometry mkd_panel_layout(struct mkd_panel_config,
                                             struct mkd_panel_rect, int,
                                             struct mkd_panel_insets, int);
struct mkd_panel_shadow mkd_panel_score(struct mkd_panel_continuous,
                                          const struct mkd_panel_size[8],
                                          struct mkd_panel_insets, int);
double mkd_panel_motion_value(struct mkd_panel_motion, double);
static inline void
mkd_panel_motion_retarget(struct mkd_panel_motion *m, int d, double t)
{
	m->from = mkd_panel_motion_value(*m, t);
	m->target = !d;
	m->started = t;
}
struct mkd_panel_appearance_state
	mkd_panel_appearance_resolve(struct mkd_panel_appearance);
struct mkd_color_matrix mkd_panel_contrast_matrix(double, double, double);
struct mkd_panel_theme mkd_panel_theme_read(const char *);
