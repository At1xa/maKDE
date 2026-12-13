/* Requires CoreGraphics, objc/runtime.h, objc.h, panel-geometry.h, spaces.h
 * and surface.h. */
enum {
	MAK4_PANEL_BG_SHADOW_LAYERS = 8,
	MAK4_PANEL_BG_LEVEL = kCGStatusWindowLevel + 1,
	MAK4_PANEL_BG_MENU_LEVEL = kCGStatusWindowLevel + 2,
	MAK4_PANEL_BG_STATUS_LEVEL = kCGStatusWindowLevel + 3
};

void mak4_panel_bg_set_docked(BOOL docked);
double mak4_panel_bg_floatingness(void);
void mak4_panel_bg_set_floatingness(double floatingness);
/* Autoreleased MAK4PanelBackground instance. */
id mak4_panel_bg_create(void);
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
