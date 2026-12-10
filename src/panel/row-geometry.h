struct mak4_row_widths {
	double menu, tasks, status, clock;
};
struct mak4_row_slot {
	double x, width;
};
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
struct mak4_row_layout mak4_row_layout(double, struct mak4_row_widths);
const struct mak4_row_cache *mak4_row_get(struct mak4_row_cache *, double,
                                          struct mak4_row_widths, double);
