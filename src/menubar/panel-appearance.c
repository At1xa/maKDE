#include <math.h>
#include <string.h>

#include "panel-appearance.h"

/* Plasma 6.4.6 Panel.qml and panelview.cpp use these Kirigami curves. */
const double mak4_panel_out_cubic[4] = {1.0 / 3, 1, 2.0 / 3, 1};
const double mak4_panel_in_cubic[4] = {1.0 / 3, 0, 2.0 / 3, 0};

int
mak4_panel_opacity_mode(const char *name, int adaptive_transparency)
{
	if (!adaptive_transparency)
		return MAK4_PANEL_TRANSLUCENT;
	if (name && !strcmp(name, "opaque"))
		return MAK4_PANEL_OPAQUE;
	if (name && !strcmp(name, "translucent"))
		return MAK4_PANEL_TRANSLUCENT;
	return MAK4_PANEL_ADAPTIVE;
}

struct mak4_panel_appearance_state
mak4_panel_appearance_resolve(struct mak4_panel_appearance a)
{
	struct mak4_panel_appearance_state state = {0};

	if (a.mode < MAK4_PANEL_ADAPTIVE || a.mode > MAK4_PANEL_TRANSLUCENT)
		return state;
	state.floatPanel = a.floating && !a.screenCovered;
	state.floatingApplets = state.floatPanel ||
	    (a.floatingApplets && !a.floating);
	state.opaque = a.compositing && (a.mode == MAK4_PANEL_OPAQUE ||
	    (a.mode == MAK4_PANEL_ADAPTIVE && a.screenCovered));
	state.opaqueApplets = state.opaque;
	return state;
}

int
mak4_panel_floating_padding(int fixed, double floatingness)
{
	return (int)lround(fixed * floatingness);
}

static double
progress(double t)
{
	return t < 0 ? 0 : t > 1 ? 1 : t;
}

static double
out_cubic(double t)
{
	return 1 - pow(1 - progress(t), 3);
}

double
mak4_panel_opacity_at(double from, double to, double t)
{
	return from + (to - from) * out_cubic(t);
}

double
mak4_panel_floatingness_at(double from, double to, double t)
{
	t = progress(t);
	return from + (to - from) * (from > to ? t * t * t : out_cubic(t));
}
