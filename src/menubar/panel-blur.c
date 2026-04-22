#include "panel-blur.h"

static const double blur_sigma[16] = {
	0, 2.01, 2.61, 6.97, 8.23, 14.79, 18.09, 21.51,
	24.64, 27.85, 43.65, 52.38, 61.63, 71.02, 80.08, 89.54
};

double
mak4_panel_blur_sigma(int strength)
{
	if (strength < 0 || strength >= 16)
		return 0;
	return blur_sigma[strength];
}

struct mak4_color_matrix
mak4_panel_saturation_matrix(double saturation)
{
	static const double l[3] = {0.2126, 0.7152, 0.0722};
	struct mak4_color_matrix out = {{0}};
	int row, col;

	for (row = 0; row < 3; row++)
		for (col = 0; col < 3; col++)
			out.m[row * 5 + col] = (float)((1.0 - saturation) *
			    l[col] + (row == col ? saturation : 0.0));
	out.m[18] = 1.0f;
	return out;
}
