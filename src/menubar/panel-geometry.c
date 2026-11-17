#include <math.h>

#include "panel-appearance.h"
#include "panel-geometry.h"

static const double motion_duration = MAK4_PANEL_LONG_DURATION / 1000.0;
const struct mak4_panel_config mak4_panel_default_config = {
	MAK4_PANEL_LOCATION_TOP, 24, MAK4_PANEL_FILL, MAK4_PANEL_ALIGN_CENTER,
	0, 0, 0, 0, 1
};

static int
min(int a, int b)
{
	return a < b ? a : b;
}

static int
max(int a, int b)
{
	return a > b ? a : b;
}

static int
clamp(int value, int low, int high)
{
	return min(max(value, low), high);
}

struct mak4_panel_geometry
mak4_panel_layout(struct mak4_panel_config c, struct mak4_panel_rect screen,
    int content_length, struct mak4_panel_insets fixed, int minimum_drawing)
{
	struct mak4_panel_geometry g = {0};
	int low = max(20, minimum_drawing);
	int thick = clamp(c.thickness, low, max(low, screen.h / 2));
	double floating = c.floatingness < 0 ? 0 :
	    c.floatingness > 1 ? 1 : c.floatingness;
	int gap = c.floating ?
	    (int)round(MAK4_PANEL_FLOATING_GAP * floating) : 0;
	int total = thick + 2 * gap;
	int offset = c.align == MAK4_PANEL_ALIGN_CENTER ? 0 : max(0, c.offset);
	int max_size = max(10, screen.w - offset);
	int min_length = clamp(c.minLength > 0 ? c.minLength : screen.w,
	    10, max_size);
	int max_length = clamp(c.maxLength > 0 ? c.maxLength : screen.w,
	    10, max_size);
	int length = screen.w, current_offset, spacing, left, top;
	unsigned b = MAK4_PANEL_ALL_BORDERS;

	if (c.length == MAK4_PANEL_FIT) {
		length = max(total, min(screen.w, content_length + 2 * gap));
	} else if (c.length == MAK4_PANEL_CUSTOM) {
		low = max(10, min_length);
		length = clamp(content_length + 2 * gap, low,
		    max(low, min(max_length, screen.w - offset)));
	}
	g.window = (struct mak4_panel_rect){0, 0, length, total};
	current_offset = c.length == MAK4_PANEL_CUSTOM ? offset : 0;
	if (c.align == MAK4_PANEL_ALIGN_CENTER)
		g.window.x = screen.x + (screen.w - 1) / 2 + current_offset -
		    (length - 1) / 2;
	else if (c.align == MAK4_PANEL_ALIGN_RIGHT)
		g.window.x = screen.x + screen.w - current_offset - length;
	else
		g.window.x = screen.x + current_offset;
	g.window.y = c.location == MAK4_PANEL_LOCATION_TOP ? screen.y :
	    screen.y + screen.h - total;
	g.frame = (struct mak4_panel_rect){gap, gap, length - 2 * gap, thick};
	if (!gap)
		b &= ~(c.location == MAK4_PANEL_LOCATION_TOP ?
		    MAK4_PANEL_TOP : MAK4_PANEL_BOTTOM);
	left = g.window.x + g.frame.x;
	top = g.window.y + g.frame.y;
	if (left <= screen.x)
		b &= ~MAK4_PANEL_LEFT;
	if (left + g.frame.w >= screen.x + screen.w)
		b &= ~MAK4_PANEL_RIGHT;
	if (top <= screen.y)
		b &= ~MAK4_PANEL_TOP;
	if (top + g.frame.h >= screen.y + screen.h)
		b &= ~MAK4_PANEL_BOTTOM;
	g.borders = b;
	spacing = max(1, thick - 22) / 2;
	g.content = (struct mak4_panel_insets){
	    gap + min(spacing, fixed.left + 4), gap + min(spacing, fixed.top),
	    gap + min(spacing, fixed.right + 4),
	    gap + min(spacing, fixed.bottom)};
	return g;
}

int
mak4_panel_geometry_popup_edge(int location, struct mak4_panel_geometry g,
    int floating_applets)
{
	if (location == MAK4_PANEL_LOCATION_TOP)
		return g.window.y + g.window.h +
		    (floating_applets ? 8 - g.content.bottom : 0);
	return g.window.y + (floating_applets ? g.content.top - 8 : 0);
}

static double
maximum(double a, double b, double c)
{
	double value = a < b ? b : a;

	return value < c ? c : value;
}

static int
padding(unsigned borders, unsigned side, int hint, double tile, int extra)
{
	return borders & side ? (hint >= 0 ? hint : (int)tile) + extra : 0;
}

static struct mak4_panel_rectf
corner(struct mak4_panel_size size, double x, double y, double empty_x,
    double empty_y)
{
	if (size.w <= 0 || size.h <= 0)
		return (struct mak4_panel_rectf){empty_x, empty_y, 0, 0};
	return (struct mak4_panel_rectf){x, y, size.w, size.h};
}

/* KWin splits overlapping shadow corners evenly along each axis. */
static void
horizontal(struct mak4_panel_rectf *left, struct mak4_panel_rectf *right)
{
	double end, start, half, x;

	if (left->x + left->w <= right->x)
		return;
	end = fmin(left->x + left->w, right->x + right->w);
	start = fmax(left->x, right->x);
	half = (end - start) / 2;
	left->w = end - half - left->x;
	x = start + half;
	right->w = right->x + right->w - x;
	right->x = x;
}

static void
vertical(struct mak4_panel_rectf *top, struct mak4_panel_rectf *bottom)
{
	double end, start, half, y;

	if (top->y + top->h <= bottom->y)
		return;
	end = fmin(top->y + top->h, bottom->y + bottom->h);
	start = fmax(top->y, bottom->y);
	half = (end - start) / 2;
	top->h = end - half - top->y;
	y = start + half;
	bottom->h = bottom->y + bottom->h - y;
	bottom->y = y;
}

struct mak4_panel_shadow
mak4_panel_shadow_layout(struct mak4_panel_geometry g,
    const struct mak4_panel_size tiles[8], struct mak4_panel_insets hints)
{
	static const unsigned sides[8] = {
	    MAK4_PANEL_TOP, MAK4_PANEL_TOP | MAK4_PANEL_RIGHT,
	    MAK4_PANEL_RIGHT,
	    MAK4_PANEL_BOTTOM | MAK4_PANEL_RIGHT, MAK4_PANEL_BOTTOM,
	    MAK4_PANEL_BOTTOM | MAK4_PANEL_LEFT, MAK4_PANEL_LEFT,
	    MAK4_PANEL_TOP | MAK4_PANEL_LEFT};
	struct mak4_panel_shadow out = {0};
	struct mak4_panel_size s[8] = {{0}};
	struct mak4_panel_rectf outer, tl, tr, br, bl;
	struct mak4_panel_rectf top, right, bottom, left;
	double r, b, ml, mt, mr, mb;
	unsigned borders = g.borders;
	int i;

	for (i = 0; i < 8; i++)
		if ((borders & sides[i]) == sides[i])
			s[i] = tiles[i];
	out.padding = (struct mak4_panel_insets){
	    padding(borders, MAK4_PANEL_LEFT, hints.left,
	    tiles[6].w, -g.frame.x),
	    padding(borders, MAK4_PANEL_TOP, hints.top,
	    tiles[0].h, -g.frame.y),
	    padding(borders, MAK4_PANEL_RIGHT, hints.right, tiles[2].w,
	    -(g.window.w - g.frame.x - g.frame.w)),
	    padding(borders, MAK4_PANEL_BOTTOM, hints.bottom, tiles[4].h,
	    -(g.window.h - g.frame.y - g.frame.h))};
	outer = (struct mak4_panel_rectf){-(double)out.padding.left,
	    -(double)out.padding.top,
	    g.window.w + (double)(out.padding.left + out.padding.right),
	    g.window.h + (double)(out.padding.top + out.padding.bottom)};
	r = outer.x + outer.w;
	b = outer.y + outer.h;
	ml = maximum(s[7].w, s[6].w, s[5].w);
	mt = maximum(s[7].h, s[0].h, s[1].h);
	mr = maximum(s[1].w, s[2].w, s[3].w);
	mb = maximum(s[3].h, s[4].h, s[5].h);
	tl = corner(s[7], outer.x, outer.y, outer.x + ml, outer.y + mt);
	tr = corner(s[1], r - s[1].w, outer.y, r - mr, outer.y + mt);
	br = corner(s[3], r - s[3].w, b - s[3].h, r - mr, b - mb);
	bl = corner(s[5], outer.x, b - s[5].h, outer.x + ml, b - mb);
	horizontal(&tl, &tr);
	horizontal(&bl, &br);
	vertical(&tl, &bl);
	vertical(&tr, &br);
	top = (struct mak4_panel_rectf){tl.x + tl.w, outer.y,
	    tr.x - (tl.x + tl.w), s[0].h};
	right = (struct mak4_panel_rectf){r - s[2].w, tr.y + tr.h, s[2].w,
	    br.y - (tr.y + tr.h)};
	bottom = (struct mak4_panel_rectf){bl.x + bl.w, b - s[4].h,
	    br.x - (bl.x + bl.w), s[4].h};
	left = (struct mak4_panel_rectf){outer.x, tl.y + tl.h, s[6].w,
	    bl.y - (tl.y + tl.h)};
	horizontal(&left, &right);
	vertical(&top, &bottom);
	out.tiles[7] = (struct mak4_panel_shadow_tile){tl, {0, 0, tl.w, tl.h}};
	out.tiles[1] = (struct mak4_panel_shadow_tile){tr,
	    {s[1].w - tr.w, 0, tr.w, tr.h}};
	out.tiles[3] = (struct mak4_panel_shadow_tile){br,
	    {s[3].w - br.w, s[3].h - br.h, br.w, br.h}};
	out.tiles[5] = (struct mak4_panel_shadow_tile){bl,
	    {0, s[5].h - bl.h, bl.w, bl.h}};
	out.tiles[0] = (struct mak4_panel_shadow_tile){top,
	    {0, 0, s[0].w, top.h}};
	out.tiles[2] = (struct mak4_panel_shadow_tile){right,
	    {s[2].w - right.w, 0, right.w, s[2].h}};
	out.tiles[4] = (struct mak4_panel_shadow_tile){bottom,
	    {0, s[4].h - bottom.h, s[4].w, bottom.h}};
	out.tiles[6] = (struct mak4_panel_shadow_tile){left,
	    {0, 0, left.w, s[6].h}};
	return out;
}

double
mak4_panel_motion_value(struct mak4_panel_motion motion, double now)
{
	return mak4_panel_floatingness_at(motion.from, motion.target,
	    (now - motion.started) / motion_duration);
}

void
mak4_panel_motion_retarget(struct mak4_panel_motion *motion, int docked,
    double now)
{
	motion->from = mak4_panel_motion_value(*motion, now);
	motion->target = docked ? 0 : 1;
	motion->started = now;
}

int
mak4_panel_motion_active(struct mak4_panel_motion motion, double now)
{
	return motion.from != motion.target &&
	    now < motion.started + motion_duration;
}

void
mak4_panel_motion_settle(struct mak4_panel_motion *motion, int docked)
{
	motion->from = motion->target = docked ? 0 : 1;
	motion->started = 0;
}
