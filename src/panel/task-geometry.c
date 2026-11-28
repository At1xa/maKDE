#include <math.h>
#include "task-geometry.h"

double mak4_task_maximum_width(double h, struct mak4_task_insets m) { return h + m.left + m.right; }
double mak4_task_launcher_width(double h, double inset) { return fmax(0, h - 2 * inset); }
int mak4_task_badge_visible(struct mak4_task_rect box) { return box.height >= 16; }
double mak4_task_badge_height(struct mak4_task_icon icon) { return round(icon.size * 0.45); }
double mak4_task_badge_width(double h, double cw) { return fmax(h, round(cw + h / 4)); }
int mak4_task_rounded_icon_size(int s) { return s < 16 ? s : s < 22 ? 16 : s < 32 ? 22 : s < 48 ? 32 : s < 64 ? 48 : s; }
static double min_margin(double m, double avail) { return avail < 16 && avail > 0 ? floor((m * (16 / avail)) / 3) : m; }
static double icon_margin(double s, double tot, double m) { return s <= 0 ? m : (s - tot < 16 ? ceil(m * (16 / s) / 2) : m); }

double mak4_task_minimum_width(double h, struct mak4_task_insets m) {
	double base = fmin(h, 48), avail;
	if (base <= 0) return 0;
	avail = base - m.top - m.bottom;
	return fmax(0, base + m.left + m.right - min_margin(m.top, avail) - min_margin(m.bottom, avail));
}

struct mak4_task_rect mak4_task_icon_box(double w, double h, double min, struct mak4_task_insets m) {
	double top = icon_margin(h, m.top + m.bottom, m.top), bot = icon_margin(h, m.top + m.bottom, m.bottom);
	double bw = fmax(0, fmin(min, h) - icon_margin(w, m.left + m.right, m.left) - icon_margin(w, m.left + m.right, m.right));
	return (struct mak4_task_rect){(w - bw) / 2, top, bw, fmax(0, h - top - bot)};
}

struct mak4_task_icon mak4_task_icon(double w, double h, double min, struct mak4_task_insets m, double scale) {
	struct mak4_task_rect box = mak4_task_icon_box(w, h, min, m);
	double s = scale > 0 ? scale : 1, sz = round(mak4_task_rounded_icon_size((int)fmin(box.width, box.height)) * s) / s;
	return (struct mak4_task_icon){(w - sz) / 2, box.y + (box.height - sz) / 2, sz};
}

struct mak4_task_badge_geometry mak4_task_badge_geometry(struct mak4_task_rect box, double h, double w) {
	double off = round(fmax(2, box.width / 32)), right = box.x + box.width;
	return (struct mak4_task_badge_geometry){
		{right - w, box.y + off, w, h}, {right - w - off, box.y, w + off * 2, h + off * 2}
	};
}
