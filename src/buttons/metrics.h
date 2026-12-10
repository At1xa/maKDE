#define MAK4_BUTTON_NATIVE_SIZE 14
#define MAK4_BUTTON_LOGICAL_SIZE 22
static inline double
mak4_button_contents_scale(double px, double bw, double bh, double bs)
{
	double s = bw < bh ? bw : bh;
	double t = (s > 0.0 ? s : 14.0) * (22.0 / 14.0);
	return px > 0.0 && t > 0.0 ? px / t : (bs > 1.0 ? 2.0 : 1.0);
}
