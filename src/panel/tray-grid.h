#define TRAY_ICON 22
#define TRAY_SMALL_SPACING 4
#define TRAY_ICON_SPACING 2
struct TrayGridItem {
	double length, x, y, width, height;
};
struct TrayGridMetrics {
	size_t rows, columns;
	int cellWidth, cellHeight;
};
struct TrayGridMetrics tray_grid_metrics(int, size_t);
double tray_grid(struct TrayGridItem *, size_t, size_t, int);
