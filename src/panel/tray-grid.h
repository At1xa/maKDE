#define TRAY_ICON 22
#define TRAY_SMALL_SPACING 4
#define TRAY_ICON_SPACING 2
struct TrayGridItem {
	double length, x, y, width, height;
};
struct TrayGridConfig {
	int icon_spacing, scale_to_fit;
};
struct TrayGridMetrics {
	size_t rows, columns;
	int cellWidth, cellHeight, iconSize;
};
struct TrayGridMetrics tray_grid_metrics_cfg(int, size_t,
                                             struct TrayGridConfig);
struct TrayGridMetrics tray_grid_metrics(int, size_t);
double tray_grid_cfg(struct TrayGridItem *, size_t, size_t, int,
                     struct TrayGridConfig);
double tray_grid(struct TrayGridItem *, size_t, size_t, int);
