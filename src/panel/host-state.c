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
#include "docking.h"
#include "host-state.h"

#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }
#define FM(s)                                                     \
        find_pid((s) ? (s)->menus : 0, (s) ? (s)->menu_count : 0, \
                 sizeof(*(s)->menus), pid)
#define FS(s)                                                          \
        find_pid((s) ? (s)->statuses : 0, (s) ? (s)->status_count : 0, \
                 sizeof(*(s)->statuses), pid)
static ssize_t
find_pid(const void *base, size_t n, size_t el, pid_t pid)
{
	const char *p = base;
	size_t i;
	for (i = 0; base && i < n; i++, p += el)
		if (*(const pid_t *)p == pid)
			return (ssize_t)i;
	return -1;
}
static int
grow_array(void **buf, size_t *cap, size_t count, size_t elem)
{
	size_t next = *cap ? *cap * 2 : 16;
	void *grown;
	if (count < *cap)
		return 1;
	if (!(grown = realloc(*buf, next * elem)))
		return 0;
	return *buf = grown, *cap = next, 1;
}
static void
erase_elem(void *buf, size_t *count, ssize_t idx, size_t elem)
{
	char *base = buf;
	if ((size_t)idx + 1 < *count)
		memmove(base + (size_t)idx * elem,
		        base + ((size_t)idx + 1) * elem,
		        (*count - 1 - (size_t)idx) * elem);
	(*count)--;
}
FN(void, mak4_host_state_clear, (struct mak4_host_state * s), size_t i;
   if (!s) return; free(s->menus);
   for (i = 0; i < s->status_count; i++) free(s->statuses[i].sent);
   free(s->statuses), memset(s, 0, sizeof(*s)))
FN(int, mak4_host_menu_end_has, (const struct mak4_host_state *s, pid_t pid),
   return FM(s) >= 0)
FN(int, mak4_host_status_has, (const struct mak4_host_state *s, pid_t pid),
   return FS(s) >= 0)
FN(int, mak4_host_menu_end_get,
   (const struct mak4_host_state *s, pid_t pid, double *end),
   ssize_t i = FM(s);
   return i < 0 ? 0 : (end ? (*end = s->menus[i].end) : 0, 1))
FN(int, mak4_host_menu_end_set,
   (struct mak4_host_state * s, pid_t pid, double end), ssize_t i;
   if (!s) return 0; if ((i = FM(s)) >= 0) return s->menus[i].end == end ?
                             0 :
                             (s->menus[i].end = end, 1);
   if (!grow_array((void **)&s->menus, &s->menu_cap, s->menu_count,
                   sizeof(*s->menus))) return 0;
   return s->menus[s->menu_count++] = (struct mak4_host_menu_end){ pid, end },
          1)
FN(void, mak4_host_menu_end_erase, (struct mak4_host_state * s, pid_t pid),
   ssize_t i = FM(s);
   if (i >= 0) erase_elem(s->menus, &s->menu_count, i, sizeof(*s->menus)))
FN(void, mak4_host_status_add, (struct mak4_host_state * s, pid_t pid),
   if (!s || FS(s) >= 0 ||
       !grow_array((void **)&s->statuses, &s->status_cap, s->status_count,
                   sizeof(*s->statuses))) return;
   s->statuses[s->status_count++] = (struct mak4_host_status_entry){ pid,
                                                                     NULL })
FN(void, mak4_host_status_remove, (struct mak4_host_state * s, pid_t pid),
   ssize_t i = FS(s);
   if (i >= 0) free(s->statuses[i].sent),
   erase_elem(s->statuses, &s->status_count, i, sizeof(*s->statuses)))
FN(void, mak4_host_status_invalidate, (struct mak4_host_state * s, pid_t pid),
   ssize_t i = FS(s);
   if (i >= 0) free(s->statuses[i].sent), s->statuses[i].sent = NULL)
FN(const char *, mak4_host_status_sent,
   (const struct mak4_host_state *s, pid_t pid), ssize_t i = FS(s);
   return (i >= 0 && s->statuses[i].sent) ? s->statuses[i].sent : "")
FN(void, mak4_host_status_mark_sent,
   (struct mak4_host_state * s, pid_t pid, const char *msg), ssize_t i = FS(s);
   char *copy; if (i < 0 || !msg || !(copy = strdup(msg))) return;
   free(s->statuses[i].sent), s->statuses[i].sent = copy)
FN(void, mak4_host_status_state_dir_for,
   (const char *name, char *out, size_t cap), char tmp[PATH_MAX];
   if (out && cap)
           snprintf(out, cap, "%s/mak4/%s", mak4_tmpdir(tmp, sizeof(tmp)),
                    (name && *name) ? name : "panel"))
int
mak4_host_disposable_owner(pid_t pid)
{
	static const char needle[] = "\0MAK4_PANEL_CHANNEL=";
	int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid }, found = 0;
	size_t size = 0, i;
	char *args;

	if (sysctl(mib, 3, NULL, &size, NULL, 0) || size < sizeof(int) ||
	    !(args = calloc(1, size)))
		return 0;
	if (!sysctl(mib, 3, args, &size, NULL, 0) &&
	    size >= sizeof(needle) - 1)
		for (i = 0; i + sizeof(needle) - 1 <= size; i++)
			if (!memcmp(args + i, needle, sizeof(needle) - 1)) {
				found = 1;
				break;
			}
	return free(args), found;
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
