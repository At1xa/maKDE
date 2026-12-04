#include <math.h>

#include "panel-blur.h"

static const double blur_sigma[16] = { 0,     2.01,  2.61,  6.97,
                                       8.23,  14.79, 18.09, 21.51,
                                       24.64, 27.85, 43.65, 52.38,
                                       61.63, 71.02, 80.08, 89.54 };

double
mak4_panel_blur_sigma(int strength)
{
	if (strength < 0 || strength >= 16)
		return 0;
	return blur_sigma[strength];
}

int
mak4_panel_contrast_is_identity(struct mak4_contrast c)
{
	if (!c.enabled)
		return 1;
	return fabs(c.contrast - 1.0) < 1e-6 &&
	       fabs(c.intensity - 1.0) < 1e-6 &&
	       fabs(c.saturation - 1.0) < 1e-6;
}

/* KWin 6.4 ContrastEffect::colorMatrix(contrast, intensity, saturation). */
struct mak4_color_matrix
mak4_panel_contrast_matrix(double contrast, double intensity,
                           double saturation)
{
	static const double l[3] = { 0.2126, 0.7152, 0.0722 };
	struct mak4_color_matrix out = { { 0 } };
	int row, col;

	for (row = 0; row < 3; row++) {
		for (col = 0; col < 3; col++)
			out.m[row * 5 + col] =
				(float)(intensity * contrast *
				        ((1.0 - saturation) * l[col] +
				         (row == col ? saturation : 0.0)));
		out.m[row * 5 + 3] =
			(float)(intensity * (1.0 - contrast) * 0.5);
	}
	out.m[18] = 1.0f;
	return out;
}

struct mak4_color_matrix
mak4_panel_saturation_matrix(double saturation)
{
	return mak4_panel_contrast_matrix(1.0, 1.0, saturation);
}
