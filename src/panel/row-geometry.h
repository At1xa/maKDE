#ifndef MAK4_ROW_GEOMETRY_H
#define MAK4_ROW_GEOMETRY_H

struct mak4_row_widths { double menu, tasks, status, clock; };
struct mak4_row_slot { double x, width; };
struct mak4_row_layout {
	int fits;
	double required;
	struct mak4_row_slot menu, tasks, status, clock;
};

struct mak4_row_cache {
	int valid, clock_fits;
	double available, minimum_tasks, required;
	struct mak4_row_widths requested;
	struct mak4_row_layout layout;
};

#ifdef __cplusplus
extern "C" {
#endif
/* Plasma's horizontal applet area uses 4 pt smallSpacing between present slots. */
struct mak4_row_layout mak4_row_layout(double width,
    struct mak4_row_widths requested);
const struct mak4_row_cache *mak4_row_get(struct mak4_row_cache *cache,
    double available, struct mak4_row_widths requested, double minimum_tasks);
#ifdef __cplusplus
}
#endif
#endif
