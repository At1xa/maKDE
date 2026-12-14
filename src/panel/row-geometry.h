struct mkd_row_widths {
	double menu, tasks, status, clock;
};
struct mkd_row_slot {
	double x, width;
};
struct mkd_row_layout {
	int fits;
	double required;
	struct mkd_row_slot menu, tasks, status, clock;
};
struct mkd_row_cache {
	int valid, clock_fits;
	double available, minimum_tasks, required;
	struct mkd_row_widths requested;
	struct mkd_row_layout layout;
};
struct mkd_row_layout mkd_row_layout(double, struct mkd_row_widths);
const struct mkd_row_cache *mkd_row_get(struct mkd_row_cache *, double,
                                          struct mkd_row_widths, double);
