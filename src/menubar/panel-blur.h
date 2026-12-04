#ifndef MAK4_PANEL_BLUR_H
#define MAK4_PANEL_BLUR_H

struct mak4_color_matrix {
	float m[20];
};

struct mak4_contrast {
	int enabled;
	double contrast, intensity, saturation;
};

double mak4_panel_blur_sigma(int strength);
int mak4_panel_contrast_is_identity(struct mak4_contrast c);
struct mak4_color_matrix mak4_panel_contrast_matrix(double contrast,
    double intensity, double saturation);
struct mak4_color_matrix mak4_panel_saturation_matrix(double saturation);

#endif
