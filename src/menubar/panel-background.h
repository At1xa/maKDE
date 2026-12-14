/* Requires CoreGraphics, objc/runtime.h, objc.h, panel-geometry.h, spaces.h
 * and surface.h. */
enum {
	MAK4_PANEL_BG_SHADOW_LAYERS = 8,
	MAK4_PANEL_BG_LEVEL = kCGStatusWindowLevel + 1,
	MAK4_PANEL_BG_MENU_LEVEL = kCGStatusWindowLevel + 2,
	MAK4_PANEL_BG_STATUS_LEVEL = kCGStatusWindowLevel + 3
};

struct mak4_panel_bg;

void mak4_panel_bg_set_docked(BOOL docked);
double mak4_panel_bg_floatingness(void);
void mak4_panel_bg_set_floatingness(double floatingness);
struct mak4_panel_bg *mak4_panel_bg_new(void);
void mak4_panel_bg_free(struct mak4_panel_bg *bg);
id mak4_panel_bg_windows(struct mak4_panel_bg *bg);
id mak4_panel_bg_regions(struct mak4_panel_bg *bg);
void mak4_panel_bg_add_target(struct mak4_panel_bg *bg,
                              const struct mak4_space_target *target);
CGRect mak4_panel_bg_base_frame(struct mak4_panel_bg *bg, size_t index);
const CGRect *mak4_panel_bg_base_frames(struct mak4_panel_bg *bg,
                                        size_t *count_out);
CGRect mak4_panel_bg_panel_frame(struct mak4_panel_bg *bg, size_t index);
void mak4_panel_bg_set_poses(struct mak4_panel_bg *bg, const double *poses,
                             size_t count);
BOOL mak4_panel_bg_update_poses(struct mak4_panel_bg *bg, const double *poses,
                                size_t count);
id mak4_panel_bg_content_in_panel(struct mak4_panel_bg *bg, id panel);
BOOL mak4_panel_bg_update(struct mak4_panel_bg *bg, id config,
                          const struct mak4_space_target *targets,
                          size_t count, id hosts, BOOL update_appearance,
                          id *error);
void mak4_panel_bg_apply_appearance(struct mak4_panel_bg *bg, id config);
void mak4_panel_bg_apply_appearance_full(
	struct mak4_panel_bg *bg, id config, id coverage, id indices,
	BOOL (^covered)(CGRect, uint64_t), BOOL animate);
void mak4_panel_bg_clear(struct mak4_panel_bg *bg);
double mak4_panel_bg_panel_opacity(struct mak4_panel_bg *bg);
id mak4_panel_bg_color(id config);
const char *mak4_panel_bg_location(id config);
struct mak4_panel_insets mak4_panel_bg_fixed_margins(id config, id *error);
id mak4_panel_bg_presentation_config(id config, BOOL fullscreen);
struct mak4_surface mak4_panel_bg_surface(id config, id screen,
                                          BOOL fullscreen);
CGRect mak4_panel_bg_coverage_region(id config, id screen, BOOL fullscreen);
id mak4_panel_bg_validate(id config);
void mak4_panel_bg_animate_opacity(id translucent, id opaque, double target,
                                   BOOL animate);
void mak4_panel_bg_set_visible(id panel, BOOL visible);
