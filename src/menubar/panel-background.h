/* Requires CoreGraphics, objc/runtime.h, objc.h, panel-geometry.h, spaces.h
 * and surface.h. */
enum {
	MKD_PANEL_BG_SHADOW_LAYERS = 8,
	MKD_PANEL_BG_LEVEL = kCGStatusWindowLevel + 1,
	MKD_PANEL_BG_MENU_LEVEL = kCGStatusWindowLevel + 2,
	MKD_PANEL_BG_STATUS_LEVEL = kCGStatusWindowLevel + 3
};

struct mkd_panel_bg;

void mkd_panel_bg_set_docked(BOOL docked);
double mkd_panel_bg_floatingness(void);
void mkd_panel_bg_set_floatingness(double floatingness);
struct mkd_panel_bg *mkd_panel_bg_new(void);
void mkd_panel_bg_free(struct mkd_panel_bg *bg);
id mkd_panel_bg_windows(struct mkd_panel_bg *bg);
id mkd_panel_bg_regions(struct mkd_panel_bg *bg);
void mkd_panel_bg_add_target(struct mkd_panel_bg *bg,
                              const struct mkd_space_target *target);
CGRect mkd_panel_bg_base_frame(struct mkd_panel_bg *bg, size_t index);
const CGRect *mkd_panel_bg_base_frames(struct mkd_panel_bg *bg,
                                        size_t *count_out);
CGRect mkd_panel_bg_panel_frame(struct mkd_panel_bg *bg, size_t index);
void mkd_panel_bg_set_poses(struct mkd_panel_bg *bg, const double *poses,
                             size_t count);
BOOL mkd_panel_bg_update_poses(struct mkd_panel_bg *bg, const double *poses,
                                size_t count);
id mkd_panel_bg_content_in_panel(struct mkd_panel_bg *bg, id panel);
BOOL mkd_panel_bg_matches(const struct mkd_panel_bg *bg,
                          const struct mkd_space_target *targets, size_t count,
                          id hosts);
BOOL mkd_panel_bg_update(struct mkd_panel_bg *bg, id config,
                         const struct mkd_space_target *targets, size_t count,
                         id hosts, BOOL update_appearance, id *error);
void mkd_panel_bg_apply_appearance(struct mkd_panel_bg *bg, id config);
void mkd_panel_bg_apply_appearance_full(
	struct mkd_panel_bg *bg, id config, id coverage, id indices,
	BOOL (^covered)(CGRect, uint64_t), BOOL animate);
void mkd_panel_bg_clear(struct mkd_panel_bg *bg);
double mkd_panel_bg_panel_opacity(struct mkd_panel_bg *bg);
id mkd_panel_bg_color(id config);
const char *mkd_panel_bg_location(id config);
struct mkd_panel_insets mkd_panel_bg_fixed_margins(id config, id *error);
id mkd_panel_bg_presentation_config(id config, BOOL fullscreen);
struct mkd_surface mkd_panel_bg_surface(id config, id screen, BOOL fullscreen);
CGRect mkd_panel_bg_initial_frame(id config, id screen, BOOL fullscreen);
CGRect mkd_panel_bg_coverage_region(id config, id screen, BOOL fullscreen);
id mkd_panel_bg_validate(id config);
void mkd_panel_bg_animate_opacity(id translucent, id opaque, double target,
                                   BOOL animate);
void mkd_panel_bg_set_visible(id panel, BOOL visible);
