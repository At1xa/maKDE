#ifndef MAK4_PANEL_BLUR_H
#define MAK4_PANEL_BLUR_H

struct mak4_color_matrix {
	float m[20];
};

double mak4_panel_blur_sigma(int strength);
struct mak4_color_matrix mak4_panel_saturation_matrix(double saturation);

#endif
