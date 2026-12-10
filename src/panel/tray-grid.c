#include <math.h>
#include <stddef.h>

#include "tray-grid.h"

#define QR(f) floor((f) + 0.5)

struct TrayGridMetrics
tray_grid_metrics(int t, size_t n)
{
	size_t r = t > 0 ? (size_t)t / (TRAY_ICON + TRAY_SMALL_SPACING) : 0;
	r = r > n ? n : r;
	r = r ? r : 1;
	return (struct TrayGridMetrics){ r, n / r + (n % r != 0),
	                                 t < TRAY_ICON ? TRAY_ICON :
	                                                 TRAY_ICON + 8,
	                                 t / (int)r };
}
double
tray_grid(struct TrayGridItem *it, size_t cnt, size_t exp, int t)
{
	double grid = 0, col = 0, cell, rt, w, cut, gx, ex = 0, ew, ch, base;
	size_t i, j, k, n, rows, first = 0;
	struct TrayGridMetrics m;
	if (!cnt || t <= 0)
		return 0;
	n = cnt - (exp < cnt), m = tray_grid_metrics(t, n), rows = m.rows,
	ch = m.cellHeight;
	for (i = k = 0; i < cnt; ++i)
		if (i != exp) {
			if (k++ % rows == 0)
				grid += col, col = 0;
			cell = it[i].length;
			it[i].width = isfinite(cell) && cell > m.cellWidth ?
			                      cell :
			                      m.cellWidth;
			if (it[i].width > col)
				col = it[i].width;
		}
	grid += col, ew = exp < cnt ? TRAY_ICON : 0, w = grid + ew + 4;
	if (ew > 0)
		base = grid > 0 ? grid : 1,
		cut = QR(grid + 4 * base / (base + ew)),
		gx = QR((cut - grid) / 2), ex = QR(cut + (w - cut - ew) / 2);
	else
		gx = QR((w - grid) / 2);
	for (rt = -w + gx + grid, col = 0, i = k = 0; i < cnt; ++i)
		if (i != exp) {
			if ((cell = it[i].width) > col)
				col = cell;
			it[i].y = t - (k % rows + 1) * ch;
			if (++k % rows == 0 || k == n) {
				for (j = first; j <= i; ++j)
					if (j != exp)
						it[j].x = rt - col,
						it[j].width = col,
						it[j].height = ch;
				rt -= col, col = 0, first = i + 1;
			}
		}
	if (ew > 0)
		it[exp] = (struct TrayGridItem){ it[exp].length, -w + ex, 0,
		                                 ew, t };
	return w;
}
