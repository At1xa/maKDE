#include <ApplicationServices/ApplicationServices.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/proc_info.h>

#include "owner-record.h"
#include "../panel/menu-query.h"

int
mak4_owner_record(const char *directory, int pid)
{
	struct proc_bsdinfo info;
	char path[PATH_MAX], recorded[128] = {0}, birth[128], end, extra;
	unsigned long long seconds, micros;
	FILE *file;
	int length, result;

	length = snprintf(path, sizeof(path), "%s/%d.loaded", directory, pid);
	if (length < 0 || (size_t)length >= sizeof(path))
		return -1;
	if (!(file = fopen(path, "r")))
		return errno == ENOENT ? 0 : -1;
	result = fgets(recorded, sizeof(recorded), file) ? 1 : -1;
	if (fclose(file) || !strchr(recorded, '\n'))
		result = -1;
	if (result < 0)
		return -1;
	if (sscanf(recorded, "%llu.%llu%c%c", &seconds, &micros, &end,
	    &extra) != 3 || end != '\n')
		return -1;
	if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) !=
	    sizeof(info))
		return -1;
	snprintf(birth, sizeof(birth), "%llu.%llu\n", info.pbi_start_tvsec,
	    info.pbi_start_tvusec);
	return !strcmp(recorded, birth);
}

int
mak4_owner_menu_fallback(const char *directory, int pid)
{
	AXUIElementRef app;
	CFArrayRef items;
	int available;

	if (mak4_owner_record(directory, pid) != 0)
		return 0;
	app = AXUIElementCreateApplication(pid);
	AXUIElementSetMessagingTimeout(app, .5);
	items = mak4_menu_query_items(app, AXUIElementCopyAttributeValue);
	available = CFArrayGetCount(items) > 0;
	CFRelease(items);
	CFRelease(app);
	return available;
}
