#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include "../objc.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/spaces.h"
#include "docking.h"
#include "host-state.h"

void mak4_host_state_clear(struct mak4_host_state *s) {
	size_t i;
	if (!s) return;
	free(s->menus);
	for (i = 0; i < s->status_count; i++) free(s->statuses[i].sent);
	free(s->statuses);
	memset(s, 0, sizeof(*s));
}

static ssize_t find_menu(const struct mak4_host_state *s, pid_t pid) {
	for (size_t i = 0; s && i < s->menu_count; i++) if (s->menus[i].pid == pid) return (ssize_t)i;
	return -1;
}

static ssize_t find_status(const struct mak4_host_state *s, pid_t pid) {
	for (size_t i = 0; s && i < s->status_count; i++) if (s->statuses[i].pid == pid) return (ssize_t)i;
	return -1;
}

static int grow_array(void **buf, size_t *cap, size_t count, size_t elem) {
	size_t next; void *grown;
	if (count < *cap) return 1;
	next = *cap ? *cap * 2 : 16;
	if (!(grown = realloc(*buf, next * elem))) return 0;
	*buf = grown; *cap = next;
	return 1;
}

static void erase_elem(void *buf, size_t *count, ssize_t idx, size_t elem) {
	char *base = buf;
	if ((size_t)idx + 1 < *count)
		memmove(base + (size_t)idx * elem, base + ((size_t)idx + 1) * elem, (*count - 1 - (size_t)idx) * elem);
	(*count)--;
}

int mak4_host_menu_end_has(const struct mak4_host_state *s, pid_t pid) { return find_menu(s, pid) >= 0; }
int mak4_host_status_has(const struct mak4_host_state *s, pid_t pid) { return find_status(s, pid) >= 0; }

int mak4_host_menu_end_get(const struct mak4_host_state *s, pid_t pid, double *end) {
	ssize_t i = find_menu(s, pid);
	if (i < 0) return 0;
	if (end) *end = s->menus[i].end;
	return 1;
}

int mak4_host_menu_end_set(struct mak4_host_state *s, pid_t pid, double end) {
	ssize_t i;
	if (!s) return 0;
	if ((i = find_menu(s, pid)) >= 0) {
		if (s->menus[i].end == end) return 0;
		s->menus[i].end = end;
		return 1;
	}
	if (!grow_array((void **)&s->menus, &s->menu_cap, s->menu_count, sizeof(*s->menus))) return 0;
	s->menus[s->menu_count++] = (struct mak4_host_menu_end){pid, end};
	return 1;
}

void mak4_host_menu_end_erase(struct mak4_host_state *s, pid_t pid) {
	ssize_t i = find_menu(s, pid);
	if (i >= 0) erase_elem(s->menus, &s->menu_count, i, sizeof(*s->menus));
}

void mak4_host_status_add(struct mak4_host_state *s, pid_t pid) {
	if (!s || find_status(s, pid) >= 0 ||
	    !grow_array((void **)&s->statuses, &s->status_cap, s->status_count, sizeof(*s->statuses)))
		return;
	s->statuses[s->status_count++] = (struct mak4_host_status_entry){pid, NULL};
}

void mak4_host_status_remove(struct mak4_host_state *s, pid_t pid) {
	ssize_t i = find_status(s, pid);
	if (i < 0) return;
	free(s->statuses[i].sent);
	erase_elem(s->statuses, &s->status_count, i, sizeof(*s->statuses));
}

void mak4_host_status_invalidate(struct mak4_host_state *s, pid_t pid) {
	ssize_t i = find_status(s, pid);
	if (i >= 0) { free(s->statuses[i].sent); s->statuses[i].sent = NULL; }
}

const char *mak4_host_status_sent(const struct mak4_host_state *s, pid_t pid) {
	ssize_t i = find_status(s, pid);
	return (i >= 0 && s->statuses[i].sent) ? s->statuses[i].sent : "";
}

void mak4_host_status_mark_sent(struct mak4_host_state *s, pid_t pid, const char *msg) {
	ssize_t i = find_status(s, pid);
	char *copy;
	if (i < 0 || !msg || !(copy = strdup(msg))) return;
	free(s->statuses[i].sent);
	s->statuses[i].sent = copy;
}

int mak4_host_disposable_owner(pid_t pid) {
	static const char needle[] = "\0MAK4_PANEL_CHANNEL=";
	int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid}, found = 0;
	size_t size = 0, i;
	char *args;
	if (sysctl(mib, 3, NULL, &size, NULL, 0) != 0 || size < sizeof(int) || !(args = calloc(1, size))) return 0;
	if (sysctl(mib, 3, args, &size, NULL, 0) == 0 && size >= sizeof(needle) - 1)
		for (i = 0; i + sizeof(needle) - 1 <= size; i++)
			if (!memcmp(args + i, needle, sizeof(needle) - 1)) { found = 1; break; }
	free(args);
	return found;
}

void mak4_host_status_state_dir_for(const char *name, char *out, size_t cap) {
	const char *tmp = getenv("TMPDIR"), *base = (tmp && *tmp) ? tmp : "/tmp";
	size_t len = strlen(base);
	if (!out || !cap) return;
	while (len > 1 && base[len - 1] == '/') len--;
	snprintf(out, cap, "%.*s/mak4/%s", (int)len, base, (name && *name) ? name : "panel");
}

void
mak4_host_poses(const struct mak4_docking *docking,
                const struct mak4_space_target *targets, size_t count,
                struct mak4_panel_motion motion, double now, int floating,
                double *out)
{
	double val = mak4_panel_motion_value(motion, now);
	size_t i;

	for (i = 0; i < count; i++) {
		char key[48];
		if (!floating || targets[i].fullscreen) {
			out[i] = 0.0;
			continue;
		}
		mak4_space_key(&targets[i], key);
		out[i] = mak4_docking_current(docking, key) ? val :
		         mak4_docking_saved(docking, key)   ? 0.0 :
		                                              1.0;
	}
}
