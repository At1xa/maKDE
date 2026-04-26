#ifndef MAK4_PANEL_APPEARANCE_H
#define MAK4_PANEL_APPEARANCE_H

enum {
	MAK4_PANEL_ADAPTIVE,
	MAK4_PANEL_OPAQUE,
	MAK4_PANEL_TRANSLUCENT
};
enum {
	MAK4_PANEL_FLOATING_PADDING = 8,
	MAK4_PANEL_LONG_DURATION = 200,
	MAK4_PANEL_SHORT_DURATION = 100
};
struct mak4_panel_appearance {
	int mode, floating, screenCovered, compositing, floatingApplets;
};
struct mak4_panel_appearance_state {
	int opaque, floatPanel, opaqueApplets, floatingApplets;
};

#ifdef __cplusplus
extern "C" {
#endif
extern const double mak4_panel_out_cubic[4], mak4_panel_in_cubic[4];
int mak4_panel_opacity_mode(const char *name, int adaptive_transparency);
struct mak4_panel_appearance_state mak4_panel_appearance_resolve(
    struct mak4_panel_appearance appearance);
int mak4_panel_floating_padding(int fixed, double floatingness);
double mak4_panel_opacity_at(double from, double to, double progress);
double mak4_panel_floatingness_at(double from, double to, double progress);
#ifdef __cplusplus
}
#endif
#endif
