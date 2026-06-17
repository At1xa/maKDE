#include <math.h>

#include "task-geometry.h"

/* Plasma 6.4.6 layoutmetrics.js preferredMinLauncherWidth, icons-only. */
double
mak4_task_maximum_width(double height, struct mak4_task_insets m)
{
	return height + m.left + m.right;
}

static double
minimum_margin(double margin, double available)
{
	return available < 16 && available > 0 ?
	    floor((margin * (16 / available)) / 3) : margin;
}

double
mak4_task_minimum_width(double height, struct mak4_task_insets m)
{
	double base = fmin(height, 48), available;

	if (base <= 0)
		return 0;
	available = base - m.top - m.bottom;
	return base + m.left + m.right - minimum_margin(m.top, available) -
	    minimum_margin(m.bottom, available);
}

static double
icon_margin(double size, double total, double margin)
{
	if (size <= 0)
		return margin;
	return size - total < 16 ? ceil(margin * (16 / size) / 2) : margin;
}

/* Kirigami IconSizes::roundedIconSize. */
int
mak4_task_rounded_icon_size(int size)
{
	return size < 16 ? size : size < 22 ? 16 : size < 32 ? 22 :
	    size < 48 ? 32 : size < 64 ? 48 : size;
}

struct mak4_task_rect
mak4_task_icon_box(double width, double height, double minimum,
    struct mak4_task_insets m)
{
	double top, bottom, box_width, box_height;

	top = icon_margin(height, m.top + m.bottom, m.top);
	bottom = icon_margin(height, m.top + m.bottom, m.bottom);
	box_width = fmax(0, fmin(minimum, height) -
	    icon_margin(width, m.left + m.right, m.left) -
	    icon_margin(width, m.left + m.right, m.right));
	box_height = fmax(0, height - top - bottom);
	return (struct mak4_task_rect){(width - box_width) / 2, top,
	    box_width, box_height};
}

struct mak4_task_icon
mak4_task_icon(double width, double height, double minimum,
    struct mak4_task_insets m, double scale)
{
	struct mak4_task_rect box;
	double size;

	box = mak4_task_icon_box(width, height, minimum, m);
	size = round(mak4_task_rounded_icon_size(
	    (int)fmin(box.width, box.height)) * scale) / scale;
	return (struct mak4_task_icon){(width - size) / 2,
	    box.y + (box.height - size) / 2, size};
}

/* Kickoff fills the containment inset, capped at Kirigami's huge icon size. */
struct mak4_task_launcher
mak4_task_launcher(double height, double inset, double scale)
{
	double side, size, top;

	side = fmin(64, fmax(0, height - 2 * inset));
	size = round(mak4_task_rounded_icon_size((int)side) * scale) / scale;
	top = inset + (height - 2 * inset - side) / 2;
	return (struct mak4_task_launcher){{0, top, side, side},
	    {(side - size) / 2, top + (side - size) / 2, size}};
}

int
mak4_task_badge_visible(struct mak4_task_rect box)
{
	return box.height >= 16;
}

double
mak4_task_badge_height(struct mak4_task_icon icon)
{
	return round(icon.size * 0.45);
}

double
mak4_task_badge_width(double height, double content_width)
{
	return fmax(height, round(content_width + height / 4));
}

struct mak4_task_badge_geometry
mak4_task_badge_geometry(struct mak4_task_rect box, double height,
    double width)
{
	double offset = round(fmax(2, box.width / 32));
	double right = box.x + box.width;

	return (struct mak4_task_badge_geometry){
		{right - width, box.y + offset, width, height},
		{right - width - offset, box.y, width + offset * 2,
		    height + offset * 2}
	};
}
