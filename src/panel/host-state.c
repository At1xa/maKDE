#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include "../objc.h"
#include "../util.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/spaces.h"
#include "space-state.h"
#include "host-state.h"

void
mkd_host_record_coverage(struct mkd_coverage_pass *pass, uint64_t space,
                          CGRect region, const void *list, int covered)
{
	if (pass->count < sizeof(pass->results) / sizeof(*pass->results))
		pass->results[pass->count++] =
			(struct mkd_coverage_result){ space, region, list,
			                               covered };
}

const struct mkd_coverage_result *
mkd_host_find_coverage(const struct mkd_coverage_pass *pass, uint64_t space,
                        CGRect region, const void *list)
{
	size_t i;

	for (i = 0; i < pass->count; i++) {
		const struct mkd_coverage_result *result = &pass->results[i];

		if (result->space == space && result->list == list &&
		    CGRectEqualToRect(result->region, region))
			return result;
	}
	return NULL;
}

static ssize_t
menu_index(const struct mkd_host_state *s, pid_t pid)
{
	size_t i;

	for (i = 0; s && i < s->menu_count; i++)
		if (s->menus[i].pid == pid)
			return (ssize_t)i;
	return -1;
}

static ssize_t
status_index(const struct mkd_host_state *s, pid_t pid)
{
	size_t i;

	for (i = 0; s && i < s->status_count; i++)
		if (s->statuses[i].pid == pid)
			return (ssize_t)i;
	return -1;
}

static void *
grow_array(void *items, size_t *capacity, size_t size)
{
	size_t next = *capacity ? *capacity * 2 : 16;

	if (next < *capacity || next > SIZE_MAX / size)
		return NULL;
	items = realloc(items, next * size);
	if (items)
		*capacity = next;
	return items;
}

void
mkd_host_state_clear(struct mkd_host_state *s)
{
	if (!s)
		return;
	free(s->menus);
	free(s->statuses);
	*s = (struct mkd_host_state){ 0 };
}

int
mkd_host_menu_end_has(const struct mkd_host_state *s, pid_t pid)
{
	return menu_index(s, pid) >= 0;
}

int
mkd_host_menu_end_get(const struct mkd_host_state *s, pid_t pid, double *end)
{
	ssize_t i = menu_index(s, pid);

	if (i < 0)
		return 0;
	if (end)
		*end = s->menus[i].end;
	return 1;
}

int
mkd_host_menu_end_set(struct mkd_host_state *s, pid_t pid, double end)
{
	struct mkd_host_menu_end *menus;
	ssize_t i = menu_index(s, pid);

	if (!s)
		return 0;
	if (i >= 0) {
		if (s->menus[i].end == end)
			return 0;
		s->menus[i].end = end;
		return 1;
	}
	if (s->menu_count == s->menu_cap) {
		menus = grow_array(s->menus, &s->menu_cap, sizeof(*menus));
		if (!menus)
			return 0;
		s->menus = menus;
	}
	s->menus[s->menu_count++] = (struct mkd_host_menu_end){ pid, end };
	return 1;
}

int
mkd_host_menu_end_erase(struct mkd_host_state *s, pid_t pid)
{
	ssize_t i = menu_index(s, pid);

	if (i < 0)
		return 0;
	s->menu_count--;
	memmove(s->menus + i, s->menus + i + 1,
	        (s->menu_count - i) * sizeof(*s->menus));
	return 1;
}

int
mkd_host_status_has(const struct mkd_host_state *s, pid_t pid)
{
	return status_index(s, pid) >= 0;
}

void
mkd_host_status_register(struct mkd_host_state *s, pid_t pid)
{
	struct mkd_host_status_entry *entries;
	ssize_t i = status_index(s, pid);

	if (!s)
		return;
	if (i >= 0) {
		s->statuses[i].valid = 0;
		return;
	}
	if (s->status_count == s->status_cap) {
		entries = grow_array(s->statuses, &s->status_cap,
		                     sizeof(*entries));
		if (!entries)
			return;
		s->statuses = entries;
	}
	s->statuses[s->status_count++] =
		(struct mkd_host_status_entry){ .pid = pid };
}

void
mkd_host_status_remove(struct mkd_host_state *s, pid_t pid)
{
	ssize_t i = status_index(s, pid);

	if (i < 0)
		return;
	s->status_count--;
	memmove(s->statuses + i, s->statuses + i + 1,
	        (s->status_count - i) * sizeof(*s->statuses));
}

void
mkd_host_status_invalidate(struct mkd_host_state *s, pid_t pid)
{
	ssize_t i = status_index(s, pid);

	if (i >= 0)
		s->statuses[i].valid = 0;
}

int
mkd_host_status_message(const struct mkd_host_status_entry *entry,
                         struct mkd_status_layout layout, char *msg,
                         size_t cap)
{
	const struct mkd_status_layout *sent = &entry->sent;
	int n;

	if (entry->valid && sent->parent == layout.parent &&
	    sent->thickness == layout.thickness &&
	    sent->visible == layout.visible &&
	    sent->overview == layout.overview)
		return 0;
	n = snprintf(msg, cap, "%d 0.00 0.00 %d.00 %d %llu %d", entry->pid,
	             layout.thickness, layout.visible,
	             (unsigned long long)layout.parent, layout.overview);
	return n > 0 && (size_t)n < cap;
}

void
mkd_host_status_mark_sent(struct mkd_host_state *s, size_t index, pid_t pid,
                           struct mkd_status_layout layout)
{
	/* Delivery can reenter the host and change the owner list. */
	if (index >= s->status_count || s->statuses[index].pid != pid)
		return;
	s->statuses[index].sent = layout;
	s->statuses[index].valid = 1;
}

void
mkd_host_status_state_dir_for(const char *name, char *out, size_t cap)
{
	char tmp[PATH_MAX];
	if (out && cap)
		snprintf(out, cap, "%s/makde/%s", mkd_tmpdir(tmp, sizeof(tmp)),
		         (name && *name) ? name : "panel");
}
int
mkd_host_disposable_owner(pid_t pid)
{
	static const char key[] = "MKD_PANEL_CHANNEL=";
	int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid }, argc = 0, i, found = 0;
	size_t size = 0;
	char *args, *p, *end;

	if (sysctl(mib, 3, NULL, &size, NULL, 0) || size < sizeof(argc) ||
	    !(args = calloc(1, size + 1)))
		return 0;
	if (!sysctl(mib, 3, args, &size, NULL, 0) && size >= sizeof(argc)) {
		memcpy(&argc, args, sizeof(argc));
		p = args + sizeof(argc);
		end = args + size;
		/* Skip exec_path, padding NULs, and argc argv strings. */
		while (p < end && *p)
			p++;
		while (p < end && !*p)
			p++;
		for (i = 0; i < argc && p < end; i++) {
			while (p < end && *p)
				p++;
			if (p < end)
				p++;
		}
		while (p < end && *p) {
			if ((size_t)(end - p) >= sizeof(key) - 1 &&
			    !memcmp(p, key, sizeof(key) - 1)) {
				found = 1;
				break;
			}
			while (p < end && *p)
				p++;
			if (p < end)
				p++;
		}
	}
	free(args);
	return found;
}
void
mkd_host_poses(const struct mkd_docking *docking,
                const struct mkd_space_target *targets, size_t count,
                struct mkd_panel_motion motion, double now, int floating,
                double *out)
{
	double val = mkd_panel_motion_value(motion, now);
	size_t i;

	for (i = 0; i < count; i++) {
		char key[48];
		if (!floating || targets[i].fullscreen) {
			out[i] = 0.0;
			continue;
		}
		mkd_space_key(&targets[i], key);
		out[i] = mkd_docking_current(docking, key) ? val :
		         mkd_docking_saved(docking, key)   ? 0.0 :
		                                             1.0;
	}
}

uint64_t
mkd_update_request(struct mkd_update_schedule *s, int kind,
                   int coverage_changed)
{
	s->coverage_dirty |= coverage_changed != 0;
	if (s->pending[kind])
		return 0;
	if (!++s->serial)
		++s->serial;
	return s->pending[kind] = s->serial;
}

int
mkd_update_begin(struct mkd_update_schedule *s, int kind, uint64_t ticket)
{
	if (ticket && s->pending[kind] != ticket)
		return 0;
	s->pending[kind] = 0;
	return 1;
}

void
mkd_update_invalidate(struct mkd_update_schedule *s)
{
	s->coverage_dirty = 1;
}

int
mkd_update_coverage(struct mkd_update_schedule *s)
{
	int d = s->coverage_dirty;

	s->coverage_dirty = 0;
	return d;
}

void
mkd_update_cancel(struct mkd_update_schedule *s)
{
	int k;

	for (k = 0; k < MKD_UPDATE_COUNT; k++)
		s->pending[k] = 0;
	s->coverage_dirty = 0;
}
