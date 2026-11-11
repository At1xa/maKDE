#ifndef MAK4_BUTTONS_METRICS_H
#define MAK4_BUTTONS_METRICS_H

/* macOS 26/27 _NSThemeWidget bounds are 14x14 pt (spaced 23 pt apart), with
 * native SwiftUI.ImageLayer occupying a 22x22 pt canvas (-4,-4 to 18,18)
 * around the 14 pt button circle. */
#define MAK4_BUTTON_NATIVE_SIZE 14
#define MAK4_BUTTON_LOGICAL_SIZE 22

static inline double
mak4_button_contents_scale(double img_px, double bounds_w, double bounds_h,
    double backing_scale)
{
	double btn_side, target_pt;

	if (img_px <= 0.0)
		return backing_scale > 1.0 ? 2.0 : 1.0;
	btn_side = bounds_w < bounds_h ? bounds_w : bounds_h;
	if (btn_side <= 0.0)
		btn_side = (double)MAK4_BUTTON_NATIVE_SIZE;
	target_pt = btn_side *
	    ((double)MAK4_BUTTON_LOGICAL_SIZE / (double)MAK4_BUTTON_NATIVE_SIZE);
	if (target_pt <= 0.0)
		return backing_scale > 1.0 ? 2.0 : 1.0;
	return img_px / target_pt;
}

#endif
