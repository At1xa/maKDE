#ifndef MAK4_TRAY_GRID_H
#define MAK4_TRAY_GRID_H

/* Requires stddef.h. */
enum { TRAY_ICON = 22, TRAY_SMALL_SPACING = 4, TRAY_ICON_SPACING = 2 };

/*
 * length: content width; content up to a cell wide takes one cell.
 * x, y, width, height: the cell, from the tray's right and bottom edges.
 */
struct TrayGridItem {
	double length;
	double x, y, width, height;
};
struct TrayGridMetrics {
	size_t rows, columns;
	int cellWidth, cellHeight;
};

#ifdef __cplusplus
extern "C" {
#endif
struct TrayGridMetrics tray_grid_metrics(int thickness, size_t count);
/*
 * Cells for items ordered from the clock, the expander at index expander
 * (count or more: none), in a horizontal panel thickness points high.
 * Returns the tray's width.
 */
double tray_grid(struct TrayGridItem *items, size_t count, size_t expander,
    int thickness);
#ifdef __cplusplus
}
#endif
#endif
