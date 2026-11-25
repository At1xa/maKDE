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
	for (i = 0; state && i < state->menu_count; i++)
		if (state->menus[i].pid == pid)
			return (ssize_t)i;
	return -1;
}

static ssize_t
find_status(const struct mak4_host_state *state, pid_t pid)
{
	size_t i;
	for (i = 0; state && i < state->status_count; i++)
		if (state->statuses[i].pid == pid)
			return (ssize_t)i;
	return -1;
}

static int
grow_array(void **buf, size_t *cap, size_t count, size_t elem)
{
	size_t next;
	void *grown;
	if (count < *cap)
		return 1;
	next = *cap ? *cap * 2 : 16;
	if (!(grown = realloc(*buf, next * elem)))
		return 0;
	*buf = grown;
	*cap = next;
	return 1;
}

static void
erase_elem(void *buf, size_t *count, ssize_t idx, size_t elem)
{
	char *base = buf;
	if ((size_t)idx + 1 < *count)
		memmove(base + (size_t)idx * elem, base + ((size_t)idx + 1) * elem,
		    (*count - 1 - (size_t)idx) * elem);
	(*count)--;
}

int mak4_host_menu_end_has(const struct mak4_host_state *s, pid_t pid) { return find_menu(s, pid) >= 0; }
int mak4_host_status_has(const struct mak4_host_state *s, pid_t pid) { return find_status(s, pid) >= 0; }

int
mak4_host_menu_end_get(const struct mak4_host_state *state, pid_t pid, double *end)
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
	ssize_t idx;

	if (!state)
		return 0;
	idx = find_menu(state, pid);
	if (idx >= 0) {
		if (state->menus[idx].end == end)
			return 0;
		state->menus[idx].end = end;
		return 1;
	}
	if (!grow_array((void **)&state->menus, &state->menu_cap, state->menu_count,
	    sizeof(*state->menus)))
		return 0;
	state->menus[state->menu_count++] = (struct mak4_host_menu_end){pid, end};
	return 1;
}

void
mak4_host_menu_end_erase(struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_menu(state, pid);
	if (idx >= 0)
		erase_elem(state->menus, &state->menu_count, idx, sizeof(*state->menus));
}

void
mak4_host_status_add(struct mak4_host_state *state, pid_t pid)
{
	if (!state || find_status(state, pid) >= 0 ||
	    !grow_array((void **)&state->statuses, &state->status_cap, state->status_count,
	    sizeof(*state->statuses)))
		return;
	state->statuses[state->status_count++] = (struct mak4_host_status_entry){pid, NULL};
}

void
mak4_host_status_remove(struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_status(state, pid);
	if (idx < 0)
		return;
	free(state->statuses[idx].sent);
	erase_elem(state->statuses, &state->status_count, idx, sizeof(*state->statuses));
}

void
mak4_host_status_invalidate(struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_status(state, pid);
	if (idx >= 0) {
		free(state->statuses[idx].sent);
		state->statuses[idx].sent = NULL;
	}
}

const char *
mak4_host_status_sent(const struct mak4_host_state *state, pid_t pid)
{
	ssize_t idx = find_status(state, pid);
	return (idx >= 0 && state->statuses[idx].sent) ? state->statuses[idx].sent : "";
}

void
mak4_host_status_mark_sent(struct mak4_host_state *state, pid_t pid, const char *message)
{
	ssize_t idx = find_status(state, pid);
	char *copy;
	if (idx < 0 || !message || !(copy = strdup(message)))
		return;
	free(state->statuses[idx].sent);
	state->statuses[idx].sent = copy;
}

int
mak4_host_disposable_owner(pid_t pid)
{
	static const char needle[] = "\0MAK4_PANEL_CHANNEL=";
	int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid}, found = 0;
	size_t size = 0, i;
	char *args;

	if (sysctl(mib, 3, NULL, &size, NULL, 0) != 0 || size < sizeof(int) ||
	    !(args = calloc(1, size)))
		return 0;
	if (sysctl(mib, 3, args, &size, NULL, 0) == 0 && size >= sizeof(needle) - 1)
		for (i = 0; i + sizeof(needle) - 1 <= size; i++)
			if (!memcmp(args + i, needle, sizeof(needle) - 1)) {
				found = 1;
				break;
			}
	free(args);
	return found;
}

void
mak4_host_status_state_dir_for(const char *name, char *out, size_t cap)
{
	const char *tmp = getenv("TMPDIR");
	const char *base = (tmp && *tmp) ? tmp : "/tmp";
	size_t len = strlen(base);

	if (!out || !cap)
		return;
	while (len > 1 && base[len - 1] == '/')
		len--;
	snprintf(out, cap, "%.*s/mak4/%s", (int)len, base, (name && *name) ? name : "panel");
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
		out[i] = mak4_docking_current(docking, key) ? val :
		    mak4_docking_saved(docking, key) ? 0.0 : 1.0;
	}
}
