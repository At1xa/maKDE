#include <ApplicationServices/ApplicationServices.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#include <sys/stat.h>

#include "owner-record.h"
#include "../process.h"
#include "../panel/menu-query.h"

static void
runtime(const char *directory, const char *name, const char *line,
    char *path, size_t size)
{
	struct stat st;
	const char *base;
	size_t dlen, nlen, len;

	*path = '\0';
	len = strcspn(line, "\n");
	dlen = strlen(directory);
	nlen = strlen(name);
	if (len >= size || len <= dlen + 1 || strncmp(line, directory, dlen) ||
	    line[dlen] != '/')
		return;
	base = line + dlen + 1;
	if (memchr(base, '/', len - dlen - 1) || strncmp(base, name, nlen) ||
	    base[nlen] != '-')
		return;
	memcpy(path, line, len);
	path[len] = '\0';
	if (stat(path, &st) || !S_ISREG(st.st_mode))
		*path = '\0';
}

int
mak4_owner_read(const char *directory, const char *name, int pid,
    struct mak4_owner *owner)
{
	char path[PATH_MAX], recorded[128], line[PATH_MAX + 2], end, extra;
	unsigned long long seconds, micros;
	FILE *file;
	int length, ok;

	owner->pid = pid;
	owner->state = MAK4_OWNER_INVALID;
	owner->runtime[0] = '\0';
	owner->birth = mak4_process_birth(pid, 1);
	if (!owner->birth) {
		/* Signalable but unreadable is a zombie. */
		if (!kill(pid, 0) || errno == ESRCH)
			owner->state = MAK4_OWNER_EXITED;
		return owner->state;
	}
	length = snprintf(path, sizeof(path), "%s/%d.loaded", directory, pid);
	if (length < 0 || (size_t)length >= sizeof(path))
		return owner->state;
	if (!(file = fopen(path, "r"))) {
		if (errno == ENOENT)
			owner->state = MAK4_OWNER_UNRECORDED;
		return owner->state;
	}
	ok = fgets(recorded, sizeof(recorded), file) != NULL;
	if (!ok || !fgets(line, sizeof(line), file))
		line[0] = '\0';
	if (fclose(file) || !ok || !strchr(recorded, '\n'))
		return owner->state;
	if (sscanf(recorded, "%llu.%llu%c%c", &seconds, &micros, &end,
	    &extra) != 3 || end != '\n')
		return owner->state;
	owner->state = seconds * 1000000 + micros == owner->birth ?
	    MAK4_OWNER_LOADED : MAK4_OWNER_STALE;
	if (owner->state == MAK4_OWNER_LOADED)
		runtime(directory, name, line, owner->runtime,
		    sizeof(owner->runtime));
	return owner->state;
}

static int
menus(int pid)
{
	AXUIElementRef app;
	CFArrayRef items;
	int available;

	app = AXUIElementCreateApplication(pid);
	AXUIElementSetMessagingTimeout(app, .5);
	items = mak4_menu_query_items(app, AXUIElementCopyAttributeValue);
	available = CFArrayGetCount(items) > 0;
	CFRelease(items);
	CFRelease(app);
	return available;
}

enum mak4_owner_verdict
mak4_owner_unsent(struct mak4_owner *owner, const char *command,
    int unloaded, int accessibility)
{
	int unrecorded;

	if (owner->state == MAK4_OWNER_EXITED)
		return MAK4_OWNER_GONE;
	unrecorded = owner->state == MAK4_OWNER_UNRECORDED ||
	    owner->state == MAK4_OWNER_STALE ||
	    owner->state == MAK4_OWNER_ACCESSIBLE;
	if (!strcmp(command, "restore"))
		return unrecorded || unloaded ? MAK4_OWNER_NATIVE :
		    MAK4_OWNER_FAIL;
	if (strcmp(command, "set") || !accessibility || !unrecorded)
		return MAK4_OWNER_FAIL;
	if (owner->state != MAK4_OWNER_ACCESSIBLE && menus(owner->pid))
		owner->state = MAK4_OWNER_ACCESSIBLE;
	return owner->state == MAK4_OWNER_ACCESSIBLE ? MAK4_OWNER_AX :
	    MAK4_OWNER_FAIL;
}
