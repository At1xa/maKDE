/* Requires stddef.h, stdint.h, sys/types.h, space-state.h, panel-geometry.h
 * and spaces.h. */

struct mkd_host_menu_end {
	pid_t pid;
	double end;
};

/* Borrow window lists for one synchronous measurement only. */
struct mkd_coverage_result {
	uint64_t space;
	CGRect region;
	const void *list;
	int covered;
};

struct mkd_coverage_pass {
	struct mkd_coverage_result results[8];
	size_t count;
};

void mkd_host_record_coverage(struct mkd_coverage_pass *pass, uint64_t space,
                               CGRect region, const void *list, int covered);
const struct mkd_coverage_result *
mkd_host_find_coverage(const struct mkd_coverage_pass *pass, uint64_t space,
                        CGRect region, const void *list);

struct mkd_status_layout {
	uint64_t parent;
	int thickness, visible, overview;
};

struct mkd_host_status_entry {
	pid_t pid;
	int valid;
	struct mkd_status_layout sent;
};

struct mkd_host_state {
	struct mkd_host_menu_end *menus;
	size_t menu_count, menu_cap;
	struct mkd_host_status_entry *statuses;
	size_t status_count, status_cap;
};

void mkd_host_state_clear(struct mkd_host_state *state);

int mkd_host_menu_end_has(const struct mkd_host_state *state, pid_t pid);
int mkd_host_menu_end_get(const struct mkd_host_state *state, pid_t pid,
                           double *end);
int mkd_host_menu_end_set(struct mkd_host_state *state, pid_t pid,
                           double end);
int mkd_host_menu_end_erase(struct mkd_host_state *state, pid_t pid);

int mkd_host_status_has(const struct mkd_host_state *state, pid_t pid);
void mkd_host_status_register(struct mkd_host_state *state, pid_t pid);
void mkd_host_status_remove(struct mkd_host_state *state, pid_t pid);
void mkd_host_status_invalidate(struct mkd_host_state *state, pid_t pid);
int mkd_host_status_message(const struct mkd_host_status_entry *entry,
                             struct mkd_status_layout layout, char *msg,
                             size_t cap);
void mkd_host_status_mark_sent(struct mkd_host_state *state, size_t index,
                                pid_t pid, struct mkd_status_layout layout);

int mkd_host_disposable_owner(pid_t pid);
void mkd_host_status_state_dir_for(const char *name, char *out, size_t cap);
void mkd_host_poses(const struct mkd_docking *docking,
                    const struct mkd_space_target *targets, size_t count,
                    struct mkd_panel_motion motion, double now, int floating,
                    double *out);

enum {
	MKD_UPDATE_MEASURE,
	MKD_UPDATE_FRAMES,
	MKD_UPDATE_COUNT
};
struct mkd_update_schedule {
	uint64_t serial, pending[MKD_UPDATE_COUNT];
	int coverage_dirty;
};
uint64_t mkd_update_request(struct mkd_update_schedule *schedule, int kind,
                            int coverage_changed);
/* A zero ticket consumes synchronous work and invalidates its callback. */
int mkd_update_begin(struct mkd_update_schedule *schedule, int kind,
                     uint64_t ticket);
void mkd_update_invalidate(struct mkd_update_schedule *schedule);
int mkd_update_coverage(struct mkd_update_schedule *schedule);
void mkd_update_cancel(struct mkd_update_schedule *schedule);
