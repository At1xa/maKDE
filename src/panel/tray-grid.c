#include <math.h>
#include <stddef.h>
#include "tray-grid.h"

static double qround(double f) { return floor(f + 0.5); }

static double placecolumn(struct TrayGridItem *items, size_t first, size_t last, size_t exp, double right, double col, double h) {
	for (size_t i = first; i <= last; ++i) {
		if (i == exp) continue;
		items[i].x = right - col; items[i].width = col; items[i].height = h;
	}
	return right - col;
}

double tray_grid(struct TrayGridItem *items, size_t count, size_t expander, int thickness) {
	double grid = 0, col = 0, cell, right, w, cut, gridx, expx, expw, cellh, base;
	size_t i, k, n, rows, first = 0;
	struct TrayGridMetrics m;

	if (!count || thickness <= 0) return 0;
	n = count - (expander < count);
	m = tray_grid_metrics(thickness, n);
	rows = m.rows; cellh = m.cellHeight;
	for (i = k = 0; i < count; ++i) {
		if (i == expander) continue;
		if (k++ % rows == 0) { grid += col; col = 0; }
		cell = items[i].length;
		items[i].width = isfinite(cell) && cell > m.cellWidth ? cell : m.cellWidth;
		if (items[i].width > col) col = items[i].width;
	}
	grid += col;
	expw = expander < count ? TRAY_ICON : 0;
	w = grid + expw + TRAY_SMALL_SPACING;
	if (expw > 0) {
		base = grid > 0 ? grid : 1;
		cut = qround(grid + TRAY_SMALL_SPACING * base / (base + expw));
		gridx = qround((cut - grid) / 2);
		expx = qround(cut + (w - cut - expw) / 2);
	} else { gridx = qround((w - grid) / 2); expx = 0; }
	right = -w + gridx + grid; col = 0;
	for (i = k = 0; i < count; ++i) {
		if (i == expander) continue;
		if ((cell = items[i].width) > col) col = cell;
		items[i].y = thickness - (k % rows + 1) * cellh;
		if (++k % rows == 0 || k == n) { right = placecolumn(items, first, i, expander, right, col, cellh); col = 0; first = i + 1; }
	}
	if (expw > 0) { items[expander].x = -w + expx; items[expander].y = 0; items[expander].width = expw; items[expander].height = thickness; }
	return w;
}
