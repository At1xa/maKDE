#include <math.h>
#include <stddef.h>

#include "tray-grid.h"

static double
round_pixel(double value)
{
	return floor(value + 0.5);
}

struct TrayGridMetrics
tray_grid_metrics_cfg(int thickness, size_t count, struct TrayGridConfig cfg)
{
	int sp = cfg.icon_spacing < 0 ? 0 :
	         cfg.icon_spacing > 2 ? 2 :
	                                cfg.icon_spacing;
	int pad = sp * TRAY_SMALL_SPACING;
	int icon = TRAY_ICON;
	size_t rows;

	if (cfg.scale_to_fit) {
		rows = 1;
		if (thickness > TRAY_ICON + TRAY_SMALL_SPACING)
			icon = thickness - TRAY_SMALL_SPACING;
	} else {
		rows = thickness > 0 ?
		               (size_t)(thickness /
		                        (TRAY_ICON + TRAY_SMALL_SPACING)) :
		               0;
		if (rows > count)
			rows = count;
		if (!rows)
			rows = 1;
	}
	return (struct TrayGridMetrics){
		.rows = rows,
		.columns = count / rows + (count % rows != 0),
		.cellWidth = thickness < TRAY_ICON ? TRAY_ICON : icon + pad,
		.cellHeight = thickness / (int)rows,
		.iconSize = icon
	};
}

struct TrayGridMetrics
tray_grid_metrics(int thickness, size_t count)
{
	return tray_grid_metrics_cfg(
		thickness, count,
		(struct TrayGridConfig){ TRAY_ICON_SPACING, 0 });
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
tray_grid_cfg(struct TrayGridItem *items, size_t count, size_t expander,
              int thickness, struct TrayGridConfig cfg)
{
	struct TrayGridMetrics metrics;
	size_t i, row = 0;
	int expanded = expander < count;
	double grid, width, right, inset, exp_w;

	if (!count || thickness <= 0)
		return 0;
	metrics = tray_grid_metrics_cfg(thickness, count - expanded, cfg);
	exp_w = cfg.scale_to_fit ? metrics.iconSize : TRAY_ICON;
	grid = measure_columns(items, count, expander, metrics);
	width = grid + (expanded ? exp_w : 0) + TRAY_SMALL_SPACING;
	if (expanded) {
		/* Plasma divides spare space in proportion to the two sizes.
		 */
		double base = grid > 0 ? grid : 1;
		double cut = round_pixel(grid + TRAY_SMALL_SPACING * base /
		                                        (base + exp_w));
		double x = round_pixel(cut + (width - cut - exp_w) / 2);

		inset = round_pixel((cut - grid) / 2);
		items[expander] = (struct TrayGridItem){
			items[expander].length, x - width, 0, exp_w, thickness
		};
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

double
tray_grid(struct TrayGridItem *items, size_t count, size_t expander,
          int thickness)
{
	return tray_grid_cfg(items, count, expander, thickness,
	                     (struct TrayGridConfig){ TRAY_ICON_SPACING, 0 });
}
