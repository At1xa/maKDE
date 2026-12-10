/* Plasma 6 panel geometry, appearance, blur/contrast math and plasmarc. */
#define MAK4_PANEL_BOTTOM 2
#define MAK4_PANEL_LOCATION_TOP 0
#define MAK4_PANEL_LOCATION_BOTTOM 1
#define MAK4_PANEL_FILL 0
#define MAK4_PANEL_FLOATING_GAP 8
#define MAK4_PANEL_LARGE_SPACING 8
#define MAK4_PANEL_ADAPTIVE 0
#define MAK4_PANEL_LONG_DURATION 200
struct mak4_panel_rect {
	int x, y, w, h;
};
struct mak4_panel_insets {
	int left, top, right, bottom;
};
struct mak4_panel_size {
	double w, h;
};
struct mak4_panel_rectf {
	double x, y, w, h;
};
struct mak4_panel_continuous {
	struct mak4_panel_rectf window, frame;
	unsigned borders;
};
struct mak4_panel_config {
	int location, thickness, length, align, offset, minLength, maxLength,
		floating;
	double floatingness;
};
struct mak4_panel_geometry {
	struct mak4_panel_rect window, frame;
	unsigned borders;
	struct mak4_panel_insets content;
};
struct mak4_panel_shadow_tile {
	struct mak4_panel_rectf dest, crop;
};
struct mak4_panel_shadow {
	struct mak4_panel_shadow_tile tiles[8];
	struct mak4_panel_insets padding;
};
struct mak4_panel_motion {
	double from, target, started;
};
struct mak4_panel_appearance {
	int mode, floating, screenCovered, compositing, floatingApplets;
};
struct mak4_panel_appearance_state {
	int opaque, floatPanel, opaqueApplets, floatingApplets;
};
struct mak4_color_matrix {
	float m[20];
};
struct mak4_contrast {
	int enabled;
	double contrast, intensity, saturation;
};
struct mak4_panel_theme {
	int blurBehind, adaptiveTransparency, contrastEnabled;
	double contrast, intensity, saturation;
};
extern const double mak4_panel_out_cubic[4], mak4_panel_bsig[16];
#define mak4_panel_saturation_matrix(s) mak4_panel_contrast_matrix(1, 1, (s))
#define mak4_panel_blur_sigma(s) \
        ((s) < 0 || (s) > 15 ? 0. : mak4_panel_bsig[s])
#define mak4_panel_motion_active(m, t) \
        ((m).from != (m).target && (t) < (m).started + .2)
#define mak4_panel_motion_settle(m, d) \
        ((m)->from = (m)->target = !(d), (m)->started = 0)
#define mak4_panel_geometry_popup_edge(l, g, f)               \
        (!(l) ? (g).window.y + (g).window.h +                 \
                         ((f) ? 8 - (g).content.bottom : 0) : \
                (g).window.y + ((f) ? (g).content.top - 8 : 0))
#define mak4_panel_layout_continuous(c, s, l, f, m) \
        ((void)(f), mak4_panel_lcore((c), (s), (l), (m), 0, 0))
#define mak4_panel_shadow_layout_continuous(g, t, in) \
        mak4_panel_score(g, t, in, 0)
#define MAK4_PR_(r) { (r).x, (r).y, (r).w, (r).h }
#define mak4_panel_shadow_layout(g, t, in)                            \
        mak4_panel_score(                                             \
                (struct mak4_panel_continuous){ MAK4_PR_((g).window), \
                                                MAK4_PR_((g).frame),  \
                                                (g).borders },        \
                (t), (in), 1)
#define mak4_panel_opacity_mode(n, a)                       \
        (!(a) || ((n) && !strcmp((n), "translucent")) ? 2 : \
         (n) && !strcmp((n), "opaque")                ? 1 : \
                                                        0)
#define mak4_panel_contrast_is_identity(c)                                   \
        (!(c).enabled ||                                                     \
         (fabs((c).contrast - 1) < 1e-6 && fabs((c).intensity - 1) < 1e-6 && \
          fabs((c).saturation - 1) < 1e-6))
struct mak4_panel_continuous mak4_panel_lcore(struct mak4_panel_config,
                                              struct mak4_panel_rect, int, int,
                                              int, int *);
struct mak4_panel_geometry mak4_panel_layout(struct mak4_panel_config,
                                             struct mak4_panel_rect, int,
                                             struct mak4_panel_insets, int);
struct mak4_panel_shadow mak4_panel_score(struct mak4_panel_continuous,
                                          const struct mak4_panel_size[8],
                                          struct mak4_panel_insets, int);
double mak4_panel_motion_value(struct mak4_panel_motion, double);
static inline void
mak4_panel_motion_retarget(struct mak4_panel_motion *m, int d, double t)
{
	m->from = mak4_panel_motion_value(*m, t);
	m->target = !d;
	m->started = t;
}
struct mak4_panel_appearance_state
	mak4_panel_appearance_resolve(struct mak4_panel_appearance);
struct mak4_color_matrix mak4_panel_contrast_matrix(double, double, double);
struct mak4_panel_theme mak4_panel_theme_read(const char *);
