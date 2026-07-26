#ifndef MAK4_TRAY_GRID_H
#define MAK4_TRAY_GRID_H

/* Requires stddef.h. */

/*
 * length: content width; content up to a cell wide takes one cell.
 * x, y, width, height: the cell, from the tray's right and bottom edges.
 */
struct TrayGridItem {
	double length;
	double x, y, width, height;
};

#ifdef __cplusplus
extern "C" {
#endif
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
