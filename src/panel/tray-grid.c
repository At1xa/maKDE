#include <math.h>
#include <stddef.h>

#include "tray-grid.h"

static double
round_pixel(double value)
{
	return floor(value + 0.5);
}

struct TrayGridMetrics
tray_grid_metrics(int thickness, size_t count)
{
	size_t rows = thickness > 0 ?
	                      thickness / (TRAY_ICON + TRAY_SMALL_SPACING) :
	                      0;

	if (rows > count)
		rows = count;
	if (!rows)
		rows = 1;
	return (struct TrayGridMetrics){
		.rows = rows,
		.columns = count / rows + (count % rows != 0),
		.cellWidth = thickness < TRAY_ICON ? TRAY_ICON : TRAY_ICON + 8,
		.cellHeight = thickness / (int)rows
	};
}

/* The expander spans the panel and consumes no grid row. */
static double
measure_columns(struct TrayGridItem *items, size_t count, size_t expander,
                struct TrayGridMetrics metrics)
{
	size_t first, i = 0, row;
	double grid = 0;

	while (i < count) {
		double width = metrics.cellWidth;

		first = i;
		for (row = 0; i < count && row < metrics.rows; i++) {
			double length = items[i].length;

			if (i == expander)
				continue;
			if (isfinite(length) && length > width)
				width = length;
			row++;
		}
		if (!row)
			break;
		grid += width;
		for (; first < i; first++)
			items[first].width = width;
	}
	return grid;
}

double
tray_grid(struct TrayGridItem *items, size_t count, size_t expander,
          int thickness)
{
	struct TrayGridMetrics metrics;
	size_t i, row = 0;
	int expanded = expander < count;
	double grid, width, right, inset;

	if (!count || thickness <= 0)
		return 0;
	metrics = tray_grid_metrics(thickness, count - expanded);
	grid = measure_columns(items, count, expander, metrics);
	width = grid + (expanded ? TRAY_ICON : 0) + TRAY_SMALL_SPACING;
	if (expanded) {
		/* Plasma divides spare space in proportion to the two sizes.
		 */
		double base = grid > 0 ? grid : 1;
		double cut = round_pixel(grid + TRAY_SMALL_SPACING * base /
		                                        (base + TRAY_ICON));
		double x = round_pixel(cut + (width - cut - TRAY_ICON) / 2);

		inset = round_pixel((cut - grid) / 2);
		items[expander] =
			(struct TrayGridItem){ items[expander].length,
			                       x - width, 0, TRAY_ICON,
			                       thickness };
	} else {
		inset = round_pixel((width - grid) / 2);
	}
	right = -width + inset + grid;
	for (i = 0; i < count; i++) {
		if (i == expander)
			continue;
		if (!row)
			right -= items[i].width;
		items[i].x = right;
		items[i].height = metrics.cellHeight;
		items[i].y = thickness - (row + 1) * metrics.cellHeight;
		if (++row == metrics.rows)
			row = 0;
	}
	return width;
}
