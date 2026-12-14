/* Requires stddef.h, stdint.h, sys/types.h, docking.h, panel-geometry.h and
 * spaces.h. */

struct mak4_host_menu_end {
	pid_t pid;
	double end;
};

/* Borrow window lists for one synchronous measurement only. */
struct mak4_coverage_result {
	uint64_t space;
	CGRect region;
	const void *list;
	int covered;
};

struct mak4_coverage_pass {
	struct mak4_coverage_result results[8];
	size_t count;
};

void mak4_host_record_coverage(struct mak4_coverage_pass *pass, uint64_t space,
                               CGRect region, const void *list, int covered);
const struct mak4_coverage_result *
mak4_host_find_coverage(const struct mak4_coverage_pass *pass, uint64_t space,
                        CGRect region, const void *list);

struct mak4_status_layout {
	uint64_t parent;
	int thickness, visible, overview;
};

struct mak4_host_status_entry {
	pid_t pid;
	int valid;
	struct mak4_status_layout sent;
};

struct mak4_host_state {
	struct mak4_host_menu_end *menus;
	size_t menu_count, menu_cap;
	struct mak4_host_status_entry *statuses;
	size_t status_count, status_cap;
};

void mak4_host_state_clear(struct mak4_host_state *state);

int mak4_host_menu_end_has(const struct mak4_host_state *state, pid_t pid);
int mak4_host_menu_end_get(const struct mak4_host_state *state, pid_t pid,
                           double *end);
int mak4_host_menu_end_set(struct mak4_host_state *state, pid_t pid,
                           double end);
int mak4_host_menu_end_erase(struct mak4_host_state *state, pid_t pid);

int mak4_host_status_has(const struct mak4_host_state *state, pid_t pid);
void mak4_host_status_register(struct mak4_host_state *state, pid_t pid);
void mak4_host_status_remove(struct mak4_host_state *state, pid_t pid);
void mak4_host_status_invalidate(struct mak4_host_state *state, pid_t pid);
int mak4_host_status_message(const struct mak4_host_status_entry *entry,
                             struct mak4_status_layout layout, char *msg,
                             size_t cap);
void mak4_host_status_mark_sent(struct mak4_host_state *state, size_t index,
                                pid_t pid, struct mak4_status_layout layout);

int mak4_host_disposable_owner(pid_t pid);
void mak4_host_status_state_dir_for(const char *name, char *out, size_t cap);
void mak4_host_poses(const struct mak4_docking *docking,
                     const struct mak4_space_target *targets, size_t count,
                     struct mak4_panel_motion motion, double now, int floating,
                     double *out);
