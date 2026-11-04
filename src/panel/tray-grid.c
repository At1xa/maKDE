/*
 * Plasma 6.8.2 system tray in a horizontal panel:
 * applets/systemtray/qml/main.qml with main.xml defaults, sized by
 * Qt 6.10 GridLayout (qgridlayoutengine.cpp).
 */
#include <math.h>
#include <stddef.h>

#include "tray-grid.h"

/* Qt's qround: a half-pixel position moves right. */
static double
qround(double f)
{
	return floor(f + 0.5);
}

/* Gives items first..last one column; returns its left edge. */
static double
placecolumn(struct TrayGridItem *items, size_t first, size_t last,
    size_t expander, double right, double column, double height)
{
	size_t i;

	for (i = first; i <= last; ++i) {
		if (i == expander)
			continue;
		items[i].x = right - column;
		items[i].width = column;
		items[i].height = height;
	}
	return right - column;
}

double
tray_grid(struct TrayGridItem *items, size_t count, size_t expander,
    int thickness)
{
	double grid, column, cell, right, width, cut, gridx, expanderx;
	double expanderwidth, cellheight, base;
	size_t i, k, n, rows, first;
	struct TrayGridMetrics metrics;

	if (!count || thickness <= 0)
		return 0;
	n = count - (expander < count);
	metrics = tray_grid_metrics(thickness, n);
	rows = metrics.rows;
	cellheight = metrics.cellHeight;

	grid = column = 0;
	/* Placement only overwrites cells whose normalized width was read. */
	for (i = k = 0; i < count; ++i) {
		if (i == expander)
			continue;
		if (k++ % rows == 0) {
			grid += column;
			column = 0;
		}
		cell = items[i].length;
		items[i].width = isfinite(cell) && cell > metrics.cellWidth ?
		    cell : metrics.cellWidth;
		if (items[i].width > column)
			column = items[i].width;
	}
	grid += column;

	/*
	 * mainLayout holds the grid and the expander's column and is
	 * smallSpacing narrower than the tray. Neither fills, so Qt gives the
	 * surplus to both in proportion to their widths (an empty grid counts
	 * as 1) and centres each in its cell.
	 */
	expanderwidth = expander < count ? TRAY_ICON : 0;
	width = grid + expanderwidth + TRAY_SMALL_SPACING;
	if (expanderwidth > 0) {
		base = grid > 0 ? grid : 1;
		cut = qround(grid +
		    TRAY_SMALL_SPACING * base / (base + expanderwidth));
		gridx = qround((cut - grid) / 2);
		expanderx = qround(cut + (width - cut - expanderwidth) / 2);
	} else {
		gridx = qround((width - grid) / 2);
		expanderx = 0;
	}

	/* Columns run from the clock; cells fill each column from the top. */
	right = -width + gridx + grid;
	column = 0;
	first = 0;
	for (i = k = 0; i < count; ++i) {
		if (i == expander)
			continue;
		if ((cell = items[i].width) > column)
			column = cell;
		items[i].y = thickness - (k % rows + 1) * cellheight;
		if (++k % rows == 0 || k == n) {
			right = placecolumn(items, first, i, expander, right,
			    column, cellheight);
			column = 0;
			first = i + 1;
		}
	}
	if (expanderwidth > 0) {
		items[expander].x = -width + expanderx;
		items[expander].y = 0;
		items[expander].width = expanderwidth;
		items[expander].height = thickness;
	}
	return width;
}
