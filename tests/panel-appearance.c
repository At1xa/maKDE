#include "helpers.h"
#include <math.h>
#include "../src/menubar/panel-appearance.h"
#include "check.h"

static int near(double a, double b) { return fabs(a - b) < 1e-9; }
static double bezier(const double c[4], double t) {
	double u = 1 - t;
	return 3 * u * u * t * c[1] + 3 * u * t * t * c[3] + t * t * t;
}

int main(void) {
	static const struct { const char *name; int adaptive, want; const char *desc; } modes[] = {
		{NULL, 1, MAK4_PANEL_ADAPTIVE, "the default opacity mode is Adaptive"},
		{"adaptive", 1, MAK4_PANEL_ADAPTIVE, "adaptive names Adaptive"},
		{"opaque", 1, MAK4_PANEL_OPAQUE, "opaque names Opaque"},
		{"translucent", 1, MAK4_PANEL_TRANSLUCENT, "translucent names Translucent"},
		{"opaque", 0, MAK4_PANEL_TRANSLUCENT, "a theme without adaptive transparency vetoes to Translucent"},
	};
	static const struct {
		struct mak4_panel_appearance in;
		int opaque, opaqueApplets, floatPanel, floatingApplets;
		const char *desc;
	} states[] = {
		{{MAK4_PANEL_ADAPTIVE, 0, 0, 1, 0}, 0, -1, 0, -1, "a docked uncovered adaptive panel is translucent"},
		{{MAK4_PANEL_ADAPTIVE, 0, 1, 1, 0}, 1, 1, 0, -1, "a docked covered adaptive panel is opaque"},
		{{MAK4_PANEL_OPAQUE, 0, 0, 1, 0}, 1, -1, -1, 0, "a docked opaque panel is opaque and does not float applets"},
		{{MAK4_PANEL_TRANSLUCENT, 0, 0, 1, 0}, 0, -1, -1, -1, "a docked translucent panel is never opaque"},
		{{MAK4_PANEL_TRANSLUCENT, 0, 1, 1, 0}, 0, -1, -1, -1, "covering a translucent panel does not make it opaque"},
		{{MAK4_PANEL_ADAPTIVE, 1, 0, 1, 0}, 0, -1, 1, 1, "an uncovered floating adaptive panel floats, translucent"},
		{{MAK4_PANEL_OPAQUE, 1, 0, 1, 0}, 1, 1, 1, -1, "an uncovered floating opaque panel floats, opaque"},
		{{MAK4_PANEL_TRANSLUCENT, 1, 0, 1, 0}, 0, -1, 1, -1, "an uncovered floating translucent panel floats, translucent"},
		{{MAK4_PANEL_ADAPTIVE, 1, 1, 1, 0}, 1, -1, 0, -1, "a covered floating adaptive panel docks and turns opaque"},
		{{MAK4_PANEL_TRANSLUCENT, 1, 1, 1, 0}, 0, -1, 0, -1, "a covered floating translucent panel docks, still translucent"},
		{{MAK4_PANEL_ADAPTIVE, 1, 0, 1, 1}, -1, -1, -1, 1, "a floating panel floats its applets"},
		{{MAK4_PANEL_ADAPTIVE, 0, 0, 1, 1}, -1, -1, -1, 1, "a docked panel with floatingApplets set still floats them"},
		{{MAK4_PANEL_OPAQUE, 0, 0, 0, 0}, 0, 0, 0, -1, "without compositing the panel cannot be opaque"},
	};
	static const struct { double f; int want; const char *desc; } pads[] = {
		{0, 0, "docked padding is gone"}, {1, 8, "settled floating padding is 8"},
		{0.5, 4, "half floating is 4 px"}, {0.4, 3, "3.2 px rounds to 3"},
	};
	int matched = 1;

	check_section("Opacity mode setting");
	for (size_t i = 0; i < TEST_LEN(modes); i++)
		check_that(mak4_panel_opacity_mode(modes[i].name, modes[i].adaptive) == modes[i].want, modes[i].desc);
	check_section("Docked and Floating");
	for (size_t i = 0; i < TEST_LEN(states); i++) {
		struct mak4_panel_appearance_state s = mak4_panel_appearance_resolve(states[i].in);
		int ok = (states[i].opaque < 0 || s.opaque == states[i].opaque) &&
		    (states[i].opaqueApplets < 0 || s.opaqueApplets == states[i].opaqueApplets) &&
		    (states[i].floatPanel < 0 || s.floatPanel == states[i].floatPanel) &&
		    (states[i].floatingApplets < 0 || s.floatingApplets == states[i].floatingApplets);
		check_that(ok, states[i].desc);
	}
	check_section("Padding and curves");
	for (size_t i = 0; i < TEST_LEN(pads); i++)
		check_that(mak4_panel_floating_padding(MAK4_PANEL_FLOATING_PADDING, pads[i].f) == pads[i].want, pads[i].desc);
	check_that(near(mak4_panel_opacity_at(0, 1, 0), 0) && near(mak4_panel_opacity_at(0, 1, 1), 1), "opacity reaches both ends");
	check_that(near(mak4_panel_opacity_at(0, 1, 0.5), 0.875), "OutCubic is 0.875 at the midpoint");
	check_that(near(mak4_panel_opacity_at(1, 0, 0.5), 0.125), "OutCubic on the way back is still ease-out");
	check_that(near(mak4_panel_floatingness_at(0, 1, 0.5), 0.875), "floating eases out");
	check_that(near(mak4_panel_floatingness_at(1, 0, 0.5), 0.875), "docking eases in: 1 - 0.5^3 from the docked end");
	check_that(near(mak4_panel_floating_padding(MAK4_PANEL_FLOATING_PADDING, mak4_panel_floatingness_at(0, 1, 0.5)), 7),
	    "mid-float padding rounds 7");
	for (double t = 0; t <= 1.0; t += 0.05) {
		matched &= near(mak4_panel_opacity_at(0, 1, t), bezier(mak4_panel_out_cubic, t));
		matched &= near(mak4_panel_floatingness_at(1, 0, t), 1 - bezier(mak4_panel_in_cubic, t));
	}
	check_that(matched, "the Core Animation control points are the same curves");
	check_that(MAK4_PANEL_LONG_DURATION == 200 && MAK4_PANEL_SHORT_DURATION == 100, "Kirigami long/short durations are 200/100 ms");
	return check_finish("Panel appearance");
}
