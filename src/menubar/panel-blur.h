#ifndef MAK4_PANEL_BLUR_H
#define MAK4_PANEL_BLUR_H

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_color_matrix {
	float m[20];
};

double mak4_panel_blur_sigma(int strength);
struct mak4_color_matrix mak4_panel_saturation_matrix(double saturation);

#ifdef __cplusplus
}
#endif

#endif
