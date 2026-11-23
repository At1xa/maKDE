#ifndef MAK4_PANEL_HOST_STATE_H
#define MAK4_PANEL_HOST_STATE_H

#include <stddef.h>
#include <sys/types.h>

#include "../menubar/panel-geometry.h"
#include "../menubar/spaces.h"
#include "docking.h"

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_host_menu_end {
	pid_t pid;
	double end;
};

struct mak4_host_status_entry {
	pid_t pid;
	char *sent;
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
void mak4_host_menu_end_erase(struct mak4_host_state *state, pid_t pid);

int mak4_host_status_has(const struct mak4_host_state *state, pid_t pid);
void mak4_host_status_add(struct mak4_host_state *state, pid_t pid);
void mak4_host_status_remove(struct mak4_host_state *state, pid_t pid);
void mak4_host_status_invalidate(struct mak4_host_state *state, pid_t pid);
const char *mak4_host_status_sent(const struct mak4_host_state *state,
    pid_t pid);
void mak4_host_status_mark_sent(struct mak4_host_state *state, pid_t pid,
    const char *message);

int mak4_host_disposable_owner(pid_t pid);
void mak4_host_status_state_dir(char *out, size_t cap);
void mak4_host_status_state_dir_for(const char *name, char *out, size_t cap);
void mak4_host_poses(const struct mak4_docking *docking,
    const struct mak4_space_target *targets, size_t count,
    struct mak4_panel_motion motion, double now, double *out);

#ifdef __cplusplus
}
#endif
#endif
