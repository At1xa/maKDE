#include <math.h>
#include <stddef.h>

#include "../src/menubar/panel-appearance.h"
#include "check.h"

static int
near(double a, double b)
{
	return fabs(a - b) < 1e-9;
}

static struct mak4_panel_appearance
appearance(int mode)
{
	struct mak4_panel_appearance a = { MAK4_PANEL_ADAPTIVE, 0, 0, 1, 0 };

	a.mode = mode;
	return a;
}

/*
 * Cubic Bezier for Panel.qml easing names; both control points' x are
 * 1/3 and 2/3, so parameter t is the x coordinate.
 */
static double
bezier(const double c[4], double t)
{
	double u = 1 - t;

	return 3 * u * u * t * c[1] + 3 * u * t * t * c[3] + t * t * t;
}

int
main(void)
{
	struct mak4_panel_appearance a;
	struct mak4_panel_appearance_state s, nc;
	int matched = 1;
	double t;

	check_section("Opacity mode setting");
	check_that(mak4_panel_opacity_mode(NULL, 1) == MAK4_PANEL_ADAPTIVE,
	           "the default opacity mode is Adaptive");
	check_that(mak4_panel_opacity_mode("adaptive", 1) ==
	                   MAK4_PANEL_ADAPTIVE,
	           "adaptive names Adaptive");
	check_that(mak4_panel_opacity_mode("opaque", 1) == MAK4_PANEL_OPAQUE,
	           "opaque names Opaque");
	check_that(mak4_panel_opacity_mode("translucent", 1) ==
	                   MAK4_PANEL_TRANSLUCENT,
	           "translucent names Translucent");
	check_that(
		mak4_panel_opacity_mode("opaque", 0) == MAK4_PANEL_TRANSLUCENT,
		"a theme without adaptive transparency vetoes to Translucent");

	check_section("Docked");
	a = appearance(MAK4_PANEL_ADAPTIVE);
	s = mak4_panel_appearance_resolve(a);
	check_that(!s.opaque && !s.floatPanel,
	           "a docked uncovered adaptive panel is translucent");
	a.screenCovered = 1;
	s = mak4_panel_appearance_resolve(a);
	check_that(s.opaque && s.opaqueApplets && !s.floatPanel,
	           "a docked covered adaptive panel is opaque");
	check_that(mak4_panel_appearance_resolve(appearance(MAK4_PANEL_OPAQUE))
	                   .opaque,
	           "a docked opaque panel is opaque");
	check_that(!mak4_panel_appearance_resolve(
			    appearance(MAK4_PANEL_TRANSLUCENT))
	                    .opaque,
	           "a docked translucent panel is never opaque");
	a = appearance(MAK4_PANEL_TRANSLUCENT);
	a.screenCovered = 1;
	check_that(!mak4_panel_appearance_resolve(a).opaque,
	           "covering a translucent panel does not make it opaque");

	check_section("Floating");
	a = appearance(MAK4_PANEL_ADAPTIVE);
	a.floating = 1;
	s = mak4_panel_appearance_resolve(a);
	check_that(!s.opaque && s.floatPanel && s.floatingApplets,
	           "an uncovered floating adaptive panel floats, translucent");
	a = appearance(MAK4_PANEL_OPAQUE);
	a.floating = 1;
	s = mak4_panel_appearance_resolve(a);
	check_that(s.opaque && s.opaqueApplets && s.floatPanel,
	           "an uncovered floating opaque panel floats, opaque");
	a = appearance(MAK4_PANEL_TRANSLUCENT);
	a.floating = 1;
	s = mak4_panel_appearance_resolve(a);
	check_that(
		!s.opaque && s.floatPanel,
		"an uncovered floating translucent panel floats, translucent");
	a = appearance(MAK4_PANEL_ADAPTIVE);
	a.floating = 1;
	a.screenCovered = 1;
	s = mak4_panel_appearance_resolve(a);
	check_that(s.opaque && !s.floatPanel,
	           "a covered floating adaptive panel docks and turns opaque");
	a = appearance(MAK4_PANEL_TRANSLUCENT);
	a.floating = 1;
	a.screenCovered = 1;
	s = mak4_panel_appearance_resolve(a);
	check_that(!s.opaque && !s.floatPanel,
	           "a covered floating translucent panel docks, still "
	           "translucent");

	a = appearance(MAK4_PANEL_ADAPTIVE);
	a.floating = 1;
	a.floatingApplets = 1;
	check_that(mak4_panel_appearance_resolve(a).floatingApplets,
	           "a floating panel floats its applets");
	a = appearance(MAK4_PANEL_ADAPTIVE);
	a.floatingApplets = 1;
	check_that(
		mak4_panel_appearance_resolve(a).floatingApplets,
		"a docked panel with floatingApplets set still floats them");
	a = appearance(MAK4_PANEL_OPAQUE);
	check_that(!mak4_panel_appearance_resolve(a).floatingApplets,
	           "the default docked panel does not float applets");

	a = appearance(MAK4_PANEL_OPAQUE);
	a.compositing = 0;
	nc = mak4_panel_appearance_resolve(a);
	check_that(!nc.opaque && !nc.opaqueApplets && !nc.floatPanel,
	           "without compositing the panel cannot be opaque");

	check_section("Padding and curves");
	check_that(mak4_panel_floating_padding(MAK4_PANEL_FLOATING_PADDING,
	                                       0) == 0,
	           "docked padding is gone");
	check_that(mak4_panel_floating_padding(MAK4_PANEL_FLOATING_PADDING,
	                                       1) == 8,
	           "settled floating padding is 8");
	check_that(mak4_panel_floating_padding(MAK4_PANEL_FLOATING_PADDING,
	                                       0.5) == 4,
	           "half floating is 4 px");
	check_that(mak4_panel_floating_padding(MAK4_PANEL_FLOATING_PADDING,
	                                       0.4) == 3,
	           "3.2 px rounds to 3");

	check_that(near(mak4_panel_opacity_at(0, 1, 0), 0) &&
	                   near(mak4_panel_opacity_at(0, 1, 1), 1),
	           "opacity reaches both ends");
	check_that(near(mak4_panel_opacity_at(0, 1, 0.5), 0.875),
	           "OutCubic is 0.875 at the midpoint");
	check_that(near(mak4_panel_opacity_at(1, 0, 0.5), 0.125),
	           "OutCubic on the way back is still ease-out");
	check_that(near(mak4_panel_floatingness_at(0, 1, 0.5), 0.875),
	           "floating eases out");
	check_that(near(mak4_panel_floatingness_at(1, 0, 0.5), 0.875),
	           "docking eases in: 1 - 0.5^3 from the docked end");
	check_that(near(mak4_panel_floating_padding(
				MAK4_PANEL_FLOATING_PADDING,
				mak4_panel_floatingness_at(0, 1, 0.5)),
	                7),
	           "mid-float padding rounds 7");
	for (t = 0; t <= 1.0; t += 0.05) {
		matched = matched && near(mak4_panel_opacity_at(0, 1, t),
		                          bezier(mak4_panel_out_cubic, t));
		matched = matched && near(mak4_panel_floatingness_at(1, 0, t),
		                          1 - bezier(mak4_panel_in_cubic, t));
	}
	check_that(matched,
	           "the Core Animation control points are the same curves");
	check_that(MAK4_PANEL_LONG_DURATION == 200 &&
	                   MAK4_PANEL_SHORT_DURATION == 100,
	           "Kirigami long/short durations are 200/100 ms");

	return check_finish("Panel appearance");
}
