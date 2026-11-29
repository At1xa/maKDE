#include <math.h>

#include "panel-appearance.h"
#include "panel-geometry.h"

static const double motion_duration = MAK4_PANEL_LONG_DURATION / 1000.0;
const struct mak4_panel_config mak4_panel_default_config = {
	MAK4_PANEL_LOCATION_TOP, 24, MAK4_PANEL_FILL, MAK4_PANEL_ALIGN_CENTER, 0, 0, 0, 0, 1
};

static int min_i(int a, int b) { return a < b ? a : b; }
static int max_i(int a, int b) { return a > b ? a : b; }
static int clamp_i(int v, int lo, int hi) { return min_i(max_i(v, lo), hi); }

struct mak4_panel_geometry mak4_panel_layout(struct mak4_panel_config c, struct mak4_panel_rect screen,
    int content_length, struct mak4_panel_insets fixed, int minimum_drawing) {
	struct mak4_panel_geometry g = {0};
	int low = max_i(20, minimum_drawing);
	int thick = clamp_i(c.thickness, low, max_i(low, screen.h / 2));
	double floating = c.floatingness < 0 ? 0 : c.floatingness > 1 ? 1 : c.floatingness;
	int gap = c.floating ? (int)round(MAK4_PANEL_FLOATING_GAP * floating) : 0;
	int total = thick + 2 * gap, offset = c.align == MAK4_PANEL_ALIGN_CENTER ? 0 : max_i(0, c.offset);
	int max_size = max_i(10, screen.w - offset);
	int min_len = clamp_i(c.minLength > 0 ? c.minLength : screen.w, 10, max_size);
	int max_len = clamp_i(c.maxLength > 0 ? c.maxLength : screen.w, 10, max_size);
	int length = screen.w, cur_off, spacing, left, top;
	unsigned b = MAK4_PANEL_ALL_BORDERS;

	if (c.length == MAK4_PANEL_FIT) length = max_i(total, min_i(screen.w, content_length + 2 * gap));
	else if (c.length == MAK4_PANEL_CUSTOM) {
		low = max_i(10, min_len);
		length = clamp_i(content_length + 2 * gap, low, max_i(low, min_i(max_len, screen.w - offset)));
	}
	g.window = (struct mak4_panel_rect){0, 0, length, total};
	cur_off = c.length == MAK4_PANEL_CUSTOM ? offset : 0;
	if (c.align == MAK4_PANEL_ALIGN_CENTER) g.window.x = screen.x + (screen.w - 1) / 2 + cur_off - (length - 1) / 2;
	else if (c.align == MAK4_PANEL_ALIGN_RIGHT) g.window.x = screen.x + screen.w - cur_off - length;
	else g.window.x = screen.x + cur_off;
	g.window.y = c.location == MAK4_PANEL_LOCATION_TOP ? screen.y : screen.y + screen.h - total;
	g.frame = (struct mak4_panel_rect){gap, gap, length - 2 * gap, thick};
	if (!gap) b &= ~(c.location == MAK4_PANEL_LOCATION_TOP ? MAK4_PANEL_TOP : MAK4_PANEL_BOTTOM);
	left = g.window.x + g.frame.x; top = g.window.y + g.frame.y;
	if (left <= screen.x) b &= ~MAK4_PANEL_LEFT;
	if (left + g.frame.w >= screen.x + screen.w) b &= ~MAK4_PANEL_RIGHT;
	if (top <= screen.y) b &= ~MAK4_PANEL_TOP;
	if (top + g.frame.h >= screen.y + screen.h) b &= ~MAK4_PANEL_BOTTOM;
	g.borders = b;
	spacing = max_i(1, thick - 22) / 2;
	g.content = (struct mak4_panel_insets){
	    gap + min_i(spacing, fixed.left + 4), gap + min_i(spacing, fixed.top),
	    gap + min_i(spacing, fixed.right + 4), gap + min_i(spacing, fixed.bottom)};
	return g;
}

struct mak4_panel_continuous
mak4_panel_layout_continuous(struct mak4_panel_config c,
    struct mak4_panel_rect screen, int content_length,
    struct mak4_panel_insets fixed, int minimum_drawing)
{
	struct mak4_panel_continuous g = {0};
	int low = max_i(20, minimum_drawing);
	int thick = clamp_i(c.thickness, low, max_i(low, screen.h / 2));
	double floating = c.floatingness < 0 ? 0 :
	    c.floatingness > 1 ? 1 : c.floatingness;
	double gap = c.floating ? MAK4_PANEL_FLOATING_GAP * floating : 0.0;
	double total = thick + 2.0 * gap;
	int offset = c.align == MAK4_PANEL_ALIGN_CENTER ? 0 : max_i(0, c.offset);
	int max_size = max_i(10, screen.w - offset);
	int min_len = clamp_i(c.minLength > 0 ? c.minLength : screen.w,
	    10, max_size);
	int max_len = clamp_i(c.maxLength > 0 ? c.maxLength : screen.w,
	    10, max_size);
	double length = screen.w;
	double cur_off, left, top;
	unsigned b = MAK4_PANEL_ALL_BORDERS;

	(void)fixed;
	if (c.length == MAK4_PANEL_FIT) {
		length = fmax(total, fmin((double)screen.w,
		    content_length + 2.0 * gap));
	} else if (c.length == MAK4_PANEL_CUSTOM) {
		double lo = max_i(10, min_len);
		length = fmin(fmax(content_length + 2.0 * gap, lo),
		    fmax(lo, fmin((double)max_len, (double)(screen.w - offset))));
	}
	g.window = (struct mak4_panel_rectf){0, 0, length, total};
	cur_off = c.length == MAK4_PANEL_CUSTOM ? (double)offset : 0.0;
	if (c.align == MAK4_PANEL_ALIGN_CENTER)
		g.window.x = screen.x + (screen.w - length) / 2.0 + cur_off;
	else if (c.align == MAK4_PANEL_ALIGN_RIGHT)
		g.window.x = screen.x + screen.w - cur_off - length;
	else
		g.window.x = screen.x + cur_off;
	g.window.y = c.location == MAK4_PANEL_LOCATION_TOP ?
	    (double)screen.y : screen.y + screen.h - total;
	g.frame = (struct mak4_panel_rectf){
	    gap, gap, length - 2.0 * gap, (double)thick};
	if (gap <= 1e-9)
		b &= ~(c.location == MAK4_PANEL_LOCATION_TOP ?
		    MAK4_PANEL_TOP : MAK4_PANEL_BOTTOM);
	left = g.window.x + g.frame.x;
	top = g.window.y + g.frame.y;
	if (left <= screen.x + 1e-9)
		b &= ~MAK4_PANEL_LEFT;
	if (left + g.frame.w >= screen.x + screen.w - 1e-9)
		b &= ~MAK4_PANEL_RIGHT;
	if (top <= screen.y + 1e-9)
		b &= ~MAK4_PANEL_TOP;
	if (top + g.frame.h >= screen.y + screen.h - 1e-9)
		b &= ~MAK4_PANEL_BOTTOM;
	g.borders = b;
	return g;
}

int mak4_panel_geometry_popup_edge(int location, struct mak4_panel_geometry g, int floating_applets) {
	if (location == MAK4_PANEL_LOCATION_TOP) return g.window.y + g.window.h + (floating_applets ? 8 - g.content.bottom : 0);
	return g.window.y + (floating_applets ? g.content.top - 8 : 0);
}

static double max3(double a, double b, double c) { double v = a < b ? b : a; return v < c ? c : v; }
static int padding(unsigned b, unsigned s, int h, double t, int e) { return b & s ? (h >= 0 ? h : (int)t) + e : 0; }

static struct mak4_panel_rectf corner(struct mak4_panel_size s, double x, double y, double ex, double ey) {
	return (s.w <= 0 || s.h <= 0) ? (struct mak4_panel_rectf){ex, ey, 0, 0} : (struct mak4_panel_rectf){x, y, s.w, s.h};
}

static void split_axis(double *a0, double *as, double *b0, double *bs) {
	double end, start, half, x;
	if (*a0 + *as <= *b0) return;
	end = fmin(*a0 + *as, *b0 + *bs); start = fmax(*a0, *b0); half = (end - start) / 2; x = start + half;
	*as = end - half - *a0;
	*bs = *b0 + *bs - x;
	*b0 = x;
}

static double paddingf(unsigned b, unsigned s, int h, double t, double e) {
	return b & s ? (h >= 0 ? (double)h : t) + e : 0.0;
}

static void shadow_tiles(struct mak4_panel_shadow *out, unsigned borders,
    struct mak4_panel_rectf outer, const struct mak4_panel_size tiles[8]) {
	static const unsigned sides[8] = {
		MAK4_PANEL_TOP, MAK4_PANEL_TOP | MAK4_PANEL_RIGHT, MAK4_PANEL_RIGHT, MAK4_PANEL_BOTTOM | MAK4_PANEL_RIGHT,
		MAK4_PANEL_BOTTOM, MAK4_PANEL_BOTTOM | MAK4_PANEL_LEFT, MAK4_PANEL_LEFT, MAK4_PANEL_TOP | MAK4_PANEL_LEFT
	};
	struct mak4_panel_size s[8] = {{0}};
	struct mak4_panel_rectf tl, tr, br, bl, top, right, bottom, left;
	double r, b, ml, mt, mr, mb;
	int i;

	for (i = 0; i < 8; i++) if ((borders & sides[i]) == sides[i]) s[i] = tiles[i];
	r = outer.x + outer.w; b = outer.y + outer.h;
	ml = max3(s[7].w, s[6].w, s[5].w); mt = max3(s[7].h, s[0].h, s[1].h);
	mr = max3(s[1].w, s[2].w, s[3].w); mb = max3(s[3].h, s[4].h, s[5].h);
	tl = corner(s[7], outer.x, outer.y, outer.x + ml, outer.y + mt);
	tr = corner(s[1], r - s[1].w, outer.y, r - mr, outer.y + mt);
	br = corner(s[3], r - s[3].w, b - s[3].h, r - mr, b - mb);
	bl = corner(s[5], outer.x, b - s[5].h, outer.x + ml, b - mb);
	split_axis(&tl.x, &tl.w, &tr.x, &tr.w); split_axis(&bl.x, &bl.w, &br.x, &br.w);
	split_axis(&tl.y, &tl.h, &bl.y, &bl.h); split_axis(&tr.y, &tr.h, &br.y, &br.h);
	top = (struct mak4_panel_rectf){tl.x + tl.w, outer.y, tr.x - (tl.x + tl.w), s[0].h};
	right = (struct mak4_panel_rectf){r - s[2].w, tr.y + tr.h, s[2].w, br.y - (tr.y + tr.h)};
	bottom = (struct mak4_panel_rectf){bl.x + bl.w, b - s[4].h, br.x - (bl.x + bl.w), s[4].h};
	left = (struct mak4_panel_rectf){outer.x, tl.y + tl.h, s[6].w, bl.y - (tl.y + tl.h)};
	split_axis(&left.x, &left.w, &right.x, &right.w); split_axis(&top.y, &top.h, &bottom.y, &bottom.h);
	out->tiles[7] = (struct mak4_panel_shadow_tile){tl, {0, 0, tl.w, tl.h}};
	out->tiles[1] = (struct mak4_panel_shadow_tile){tr, {s[1].w - tr.w, 0, tr.w, tr.h}};
	out->tiles[3] = (struct mak4_panel_shadow_tile){br, {s[3].w - br.w, s[3].h - br.h, br.w, br.h}};
	out->tiles[5] = (struct mak4_panel_shadow_tile){bl, {0, s[5].h - bl.h, bl.w, bl.h}};
	out->tiles[0] = (struct mak4_panel_shadow_tile){top, {0, 0, s[0].w, top.h}};
	out->tiles[2] = (struct mak4_panel_shadow_tile){right, {s[2].w - right.w, 0, right.w, s[2].h}};
	out->tiles[4] = (struct mak4_panel_shadow_tile){bottom, {0, s[4].h - bottom.h, s[4].w, bottom.h}};
	out->tiles[6] = (struct mak4_panel_shadow_tile){left, {0, 0, left.w, s[6].h}};
}

struct mak4_panel_shadow mak4_panel_shadow_layout(struct mak4_panel_geometry g,
    const struct mak4_panel_size tiles[8], struct mak4_panel_insets hints) {
	struct mak4_panel_shadow out = {0};
	struct mak4_panel_rectf outer;
	unsigned borders = g.borders;

	out.padding = (struct mak4_panel_insets){
	    padding(borders, MAK4_PANEL_LEFT, hints.left, tiles[6].w, -g.frame.x),
	    padding(borders, MAK4_PANEL_TOP, hints.top, tiles[0].h, -g.frame.y),
	    padding(borders, MAK4_PANEL_RIGHT, hints.right, tiles[2].w, -(g.window.w - g.frame.x - g.frame.w)),
	    padding(borders, MAK4_PANEL_BOTTOM, hints.bottom, tiles[4].h, -(g.window.h - g.frame.y - g.frame.h))};
	outer = (struct mak4_panel_rectf){-(double)out.padding.left, -(double)out.padding.top,
	    g.window.w + (double)(out.padding.left + out.padding.right),
	    g.window.h + (double)(out.padding.top + out.padding.bottom)};
	shadow_tiles(&out, borders, outer, tiles);
	return out;
}

struct mak4_panel_shadow mak4_panel_shadow_layout_continuous(
    struct mak4_panel_continuous g, const struct mak4_panel_size tiles[8],
    struct mak4_panel_insets hints) {
	struct mak4_panel_shadow out = {0};
	struct mak4_panel_rectf outer;
	unsigned borders = g.borders;
	double pad_l = paddingf(borders, MAK4_PANEL_LEFT, hints.left,
	    tiles[6].w, -g.frame.x);
	double pad_t = paddingf(borders, MAK4_PANEL_TOP, hints.top,
	    tiles[0].h, -g.frame.y);
	double pad_r = paddingf(borders, MAK4_PANEL_RIGHT, hints.right,
	    tiles[2].w, -(g.window.w - g.frame.x - g.frame.w));
	double pad_b = paddingf(borders, MAK4_PANEL_BOTTOM, hints.bottom,
	    tiles[4].h, -(g.window.h - g.frame.y - g.frame.h));

	out.padding = (struct mak4_panel_insets){
	    (int)lround(pad_l), (int)lround(pad_t),
	    (int)lround(pad_r), (int)lround(pad_b)};
	outer = (struct mak4_panel_rectf){-pad_l, -pad_t,
	    g.window.w + pad_l + pad_r, g.window.h + pad_t + pad_b};
	shadow_tiles(&out, borders, outer, tiles);
	return out;
}

double mak4_panel_motion_value(struct mak4_panel_motion m, double now) {
	return mak4_panel_floatingness_at(m.from, m.target, (now - m.started) / motion_duration);
}
void mak4_panel_motion_retarget(struct mak4_panel_motion *m, int docked, double now) {
	m->from = mak4_panel_motion_value(*m, now); m->target = docked ? 0 : 1; m->started = now;
}
int mak4_panel_motion_active(struct mak4_panel_motion m, double now) {
	return m.from != m.target && now < m.started + motion_duration;
}
void mak4_panel_motion_settle(struct mak4_panel_motion *m, int docked) {
	m->from = m->target = docked ? 0 : 1; m->started = 0;
}
