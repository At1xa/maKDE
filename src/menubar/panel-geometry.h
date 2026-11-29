#ifndef MAK4_PANEL_GEOMETRY_H
#define MAK4_PANEL_GEOMETRY_H

enum {
	MAK4_PANEL_TOP = 1, MAK4_PANEL_BOTTOM = 2,
	MAK4_PANEL_LEFT = 4, MAK4_PANEL_RIGHT = 8,
	MAK4_PANEL_ALL_BORDERS = 15
};
enum { MAK4_PANEL_LOCATION_TOP, MAK4_PANEL_LOCATION_BOTTOM };
enum { MAK4_PANEL_FILL, MAK4_PANEL_FIT, MAK4_PANEL_CUSTOM };
enum { MAK4_PANEL_FLOATING_GAP = 8, MAK4_PANEL_LARGE_SPACING = 8 };
enum {
	MAK4_PANEL_ALIGN_LEFT, MAK4_PANEL_ALIGN_CENTER, MAK4_PANEL_ALIGN_RIGHT
};
enum {
	MAK4_SHADOW_TOP, MAK4_SHADOW_TOP_RIGHT, MAK4_SHADOW_RIGHT,
	MAK4_SHADOW_BOTTOM_RIGHT, MAK4_SHADOW_BOTTOM, MAK4_SHADOW_BOTTOM_LEFT,
	MAK4_SHADOW_LEFT, MAK4_SHADOW_TOP_LEFT
};
struct mak4_panel_rect { int x, y, w, h; };
struct mak4_panel_insets { int left, top, right, bottom; };
struct mak4_panel_size { double w, h; };
struct mak4_panel_rectf { double x, y, w, h; };
struct mak4_panel_continuous {
	struct mak4_panel_rectf window, frame;
	unsigned borders;
};
struct mak4_panel_config {
	int location, thickness, length, align, offset, minLength, maxLength;
	int floating;
	double floatingness;
};
struct mak4_panel_geometry {
	struct mak4_panel_rect window, frame;
	unsigned borders;
	struct mak4_panel_insets content;
};
struct mak4_panel_shadow_tile { struct mak4_panel_rectf dest, crop; };
struct mak4_panel_shadow {
	struct mak4_panel_shadow_tile tiles[8];
	struct mak4_panel_insets padding;
};
struct mak4_panel_motion { double from, target, started; };

extern const struct mak4_panel_config mak4_panel_default_config;
struct mak4_panel_geometry mak4_panel_layout(struct mak4_panel_config config,
    struct mak4_panel_rect screen, int content_length,
    struct mak4_panel_insets fixed, int minimum_drawing);
struct mak4_panel_continuous mak4_panel_layout_continuous(
    struct mak4_panel_config config, struct mak4_panel_rect screen,
    int content_length, struct mak4_panel_insets fixed,
    int minimum_drawing);
int mak4_panel_geometry_popup_edge(int location,
    struct mak4_panel_geometry geometry, int floating_applets);
struct mak4_panel_shadow mak4_panel_shadow_layout(
    struct mak4_panel_geometry geometry,
    const struct mak4_panel_size tiles[8], struct mak4_panel_insets hints);
struct mak4_panel_shadow mak4_panel_shadow_layout_continuous(
    struct mak4_panel_continuous geometry,
    const struct mak4_panel_size tiles[8], struct mak4_panel_insets hints);
double mak4_panel_motion_value(struct mak4_panel_motion motion, double now);
void mak4_panel_motion_retarget(struct mak4_panel_motion *motion,
    int docked, double now);
int mak4_panel_motion_active(struct mak4_panel_motion motion, double now);
void mak4_panel_motion_settle(struct mak4_panel_motion *motion, int docked);
#endif
