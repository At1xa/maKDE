#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>

#include "../objc.h"
#include "host-state.h"

void
mak4_host_state_clear(struct mak4_host_state *state)
{
	size_t i;

	if (!state)
		return;
	free(state->menus);
	for (i = 0; i < state->status_count; i++)
		free(state->statuses[i].sent);
	free(state->statuses);
	memset(state, 0, sizeof(*state));
}

static ssize_t
find_menu(const struct mak4_host_state *state, pid_t pid)
{
	size_t i;

	if (!state)
		return -1;
	for (i = 0; i < state->menu_count; i++)
		if (state->menus[i].pid == pid)
			return (ssize_t)i;
	return -1;
}

int
mak4_host_menu_end_has(const struct mak4_host_state *state, pid_t pid)
{
	return find_menu(state, pid) >= 0;
}

int
mak4_host_menu_end_get(const struct mak4_host_state *state, pid_t pid,
    double *end)
{
	ssize_t idx = find_menu(state, pid);

	if (idx < 0)
		return 0;
	if (end)
		*end = state->menus[idx].end;
	return 1;
}

int
mak4_host_menu_end_set(struct mak4_host_state *state, pid_t pid, double end)
{
	ssize_t idx = find_menu(state, pid);

	if (idx >= 0) {
		if (state->menus[idx].end == end)
			return 0;
		state->menus[idx].end = end;
		return 1;
	}
	if (state->menu_count == state->menu_cap) {
		size_t next = state->menu_cap ? state->menu_cap * 2 : 16;
		struct mak4_host_menu_end *grown = realloc(state->menus,
		    next * sizeof(*state->menus));
		if (!grown)
			return 0;
		state->menus = grown;
		state->menu_cap = next;
	}
	state->menus[state->menu_count].pid = pid;
	state->menus[state->menu_count].end = end;
	state->menu_count++;
	return 1;
}

void
mak4_host_menu_end_erase(struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_menu(state, pid);

	if (idx < 0)
		return;
	if ((size_t)idx + 1 < state->menu_count)
		memmove(&state->menus[idx], &state->menus[idx + 1],
		    (state->menu_count - 1 - (size_t)idx) *
		    sizeof(*state->menus));
	state->menu_count--;
}

static ssize_t
find_status(const struct mak4_host_state *state, pid_t pid)
{
	size_t i;

	if (!state)
		return -1;
	for (i = 0; i < state->status_count; i++)
		if (state->statuses[i].pid == pid)
			return (ssize_t)i;
	return -1;
}

int
mak4_host_status_has(const struct mak4_host_state *state, pid_t pid)
{
	return find_status(state, pid) >= 0;
}

void
mak4_host_status_add(struct mak4_host_state *state, pid_t pid)
{
	if (!state || find_status(state, pid) >= 0)
		return;
	if (state->status_count == state->status_cap) {
		size_t next = state->status_cap ? state->status_cap * 2 : 16;
		struct mak4_host_status_entry *grown = realloc(state->statuses,
		    next * sizeof(*state->statuses));
		if (!grown)
			return;
		state->statuses = grown;
		state->status_cap = next;
	}
	state->statuses[state->status_count].pid = pid;
	state->statuses[state->status_count].sent = NULL;
	state->status_count++;
}

void
mak4_host_status_remove(struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_status(state, pid);

	if (idx < 0)
		return;
	free(state->statuses[idx].sent);
	if ((size_t)idx + 1 < state->status_count)
		memmove(&state->statuses[idx], &state->statuses[idx + 1],
		    (state->status_count - 1 - (size_t)idx) *
		    sizeof(*state->statuses));
	state->status_count--;
}

void
mak4_host_status_invalidate(struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_status(state, pid);

	if (idx < 0)
		return;
	free(state->statuses[idx].sent);
	state->statuses[idx].sent = NULL;
}

const char *
mak4_host_status_sent(const struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_status(state, pid);

	return (idx >= 0 && state->statuses[idx].sent) ?
	    state->statuses[idx].sent : "";
}

void
mak4_host_status_mark_sent(struct mak4_host_state *state, pid_t pid,
    const char *message)
{
	ssize_t idx = find_status(state, pid);
	char *copy;

	if (idx < 0 || !message)
		return;
	copy = strdup(message);
	if (!copy)
		return;
	free(state->statuses[idx].sent);
	state->statuses[idx].sent = copy;
}

int
mak4_host_disposable_owner(pid_t pid)
{
	static const char needle[] = "\0MAK4_PANEL_CHANNEL=";
	int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid};
	size_t size = 0, i;
	char *args;
	int found = 0;

	if (sysctl(mib, 3, NULL, &size, NULL, 0) != 0 || size < sizeof(int))
		return 0;
	if (!(args = calloc(1, size)))
		return 0;
	if (sysctl(mib, 3, args, &size, NULL, 0) == 0 &&
	    size >= sizeof(needle) - 1) {
		for (i = 0; i + sizeof(needle) - 1 <= size; i++) {
			if (!memcmp(args + i, needle, sizeof(needle) - 1)) {
				found = 1;
				break;
			}
		}
	}
	free(args);
	return found;
}

void
mak4_host_status_state_dir_for(const char *name, char *out, size_t cap)
{
	const char *tmp = getenv("TMPDIR");
	const char *base = (tmp && *tmp) ? tmp : "/tmp";
	const char *dir = (name && *name) ? name : "panel";
	size_t len = strlen(base);

	if (!out || !cap)
		return;
	while (len > 1 && base[len - 1] == '/')
		len--;
	snprintf(out, cap, "%.*s/mak4/%s", (int)len, base, dir);
}

void
mak4_host_status_state_dir(char *out, size_t cap)
{
	mak4_host_status_state_dir_for("panel", out, cap);
}

void
mak4_host_poses(const struct mak4_docking *docking,
    const struct mak4_space_target *targets, size_t count,
    struct mak4_panel_motion motion, double now, double *out)
{
	double val = mak4_panel_motion_value(motion, now);
	size_t i;

	for (i = 0; i < count; i++) {
		char key[48];
		mak4_space_key(&targets[i], key);
		if (mak4_docking_current(docking, key))
			out[i] = val;
		else if (mak4_docking_saved(docking, key))
			out[i] = 0.0;
		else
			out[i] = 1.0;
	}
}
