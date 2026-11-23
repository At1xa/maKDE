#include <ApplicationServices/ApplicationServices.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include <unistd.h>

#include "owner-record.h"
#include "../process.h"

int
mak4_owner_wait_exit(int pid)
{
	struct kevent change, event;
	struct timespec timeout = {1, 0};
	int queue = kqueue(), result, error;

	if (queue < 0)
		return 0;
	EV_SET(&change, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, NULL);
	result = kevent(queue, &change, 1, &event, 1, &timeout);
	error = errno;
	close(queue);
	if (result < 0)
		return error == ESRCH;
	if (result != 1)
		return 0;
	return (event.flags & EV_ERROR) ? event.data == ESRCH : (event.fflags & NOTE_EXIT) != 0;
}

static int
recordpath(char *path, size_t capacity, const char *directory, int pid)
{
	int n = snprintf(path, capacity, "%s/%d.loaded", directory, pid);

	if (n >= 0 && (size_t)n < capacity)
		return 0;
	errno = ENAMETOOLONG;
	return -1;
}

int
mak4_owner_write(const char *directory, const struct mak4_owner *owner, const char *library)
{
	char path[PATH_MAX], temporary[PATH_MAX];
	FILE *file;
	int fd, n, saved, failed;

	if (!directory || !*directory || !owner || owner->pid <= 0 || !owner->birth ||
	    !library || !*library || strchr(library, '\n') || strchr(library, '\r')) {
		errno = EINVAL;
		return -1;
	}
	if (strlen(library) >= PATH_MAX) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if (recordpath(path, sizeof(path), directory, owner->pid) < 0)
		return -1;
	n = snprintf(temporary, sizeof(temporary), "%s.XXXXXX", path);
	if (n < 0 || (size_t)n >= sizeof(temporary)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if ((fd = mkstemp(temporary)) < 0)
		return -1;
	if (!(file = fdopen(fd, "w"))) {
		saved = errno;
		close(fd);
		goto remove;
	}
	failed = fprintf(file, "%llu.%llu\n%s\n", (unsigned long long)(owner->birth / 1000000),
	    (unsigned long long)(owner->birth % 1000000), library) < 0;
	saved = errno;
	if (fclose(file)) {
		failed = 1;
		saved = errno;
	}
	if (!failed && !rename(temporary, path))
		return 0;
	if (!failed)
		saved = errno;
remove:
	unlink(temporary);
	errno = saved ? saved : EIO;
	return -1;
}

static int
birthtime(const char *text, uint64_t *birth)
{
	unsigned long long seconds, micros;
	char *end;

	if (*text < '0' || *text > '9')
		return 0;
	errno = 0;
	seconds = strtoull(text, &end, 10);
	if (errno || *end++ != '.' || *end < '0' || *end > '9')
		return 0;
	micros = strtoull(end, &end, 10);
	if (errno || strcmp(end, "\n") || micros >= 1000000 ||
	    seconds > (UINT64_MAX - micros) / 1000000)
		return 0;
	*birth = seconds * 1000000 + micros;
	return *birth != 0;
}

static void
runtime(const char *directory, const char *name, const char *line, char *path, size_t size)
{
	struct stat st;
	const char *base;
	size_t dlen = strlen(directory), nlen = strlen(name), len = strcspn(line, "\n");

	*path = '\0';
	if (len >= size || len <= dlen + 1 || strncmp(line, directory, dlen) || line[dlen] != '/')
		return;
	base = line + dlen + 1;
	if (memchr(base, '/', len - dlen - 1) || strncmp(base, name, nlen) || base[nlen] != '-')
		return;
	memcpy(path, line, len);
	path[len] = '\0';
	if (stat(path, &st) || !S_ISREG(st.st_mode))
		*path = '\0';
}

int
mak4_owner_read(const char *directory, const char *name, int pid, struct mak4_owner *owner)
{
	char path[PATH_MAX], recorded[128], line[PATH_MAX + 2];
	uint64_t birth;
	FILE *file;
	int ok;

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
	if (recordpath(path, sizeof(path), directory, pid) < 0)
		return owner->state;
	if (!(file = fopen(path, "r"))) {
		if (errno == ENOENT)
			owner->state = MAK4_OWNER_UNRECORDED;
		return owner->state;
	}
	ok = fgets(recorded, sizeof(recorded), file) != NULL;
	if (!ok || !fgets(line, sizeof(line), file))
		line[0] = '\0';
	if (fclose(file) || !ok || !strchr(recorded, '\n') || !birthtime(recorded, &birth))
		return owner->state;
	owner->state = birth == owner->birth ? MAK4_OWNER_LOADED : MAK4_OWNER_STALE;
	if (owner->state == MAK4_OWNER_LOADED)
		runtime(directory, name, line, owner->runtime, sizeof(owner->runtime));
	return owner->state;
}

static CFTypeRef
axattr(AXUIElementRef el, CFStringRef attr, CFTypeID type)
{
	CFTypeRef v = NULL;

	if (AXUIElementCopyAttributeValue(el, attr, &v) != kAXErrorSuccess || !v)
		return NULL;
	if (CFGetTypeID(v) == type)
		return v;
	CFRelease(v);
	return NULL;
}

static int
menus(int pid)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFTypeRef bar = NULL, children = NULL, title;
	CFIndex i, count;
	int found = 0;

	AXUIElementSetMessagingTimeout(app, .5);
	if ((bar = axattr(app, kAXMenuBarAttribute, AXUIElementGetTypeID()))) {
		AXUIElementSetMessagingTimeout((AXUIElementRef)bar, .5);
		children = axattr((AXUIElementRef)bar, kAXChildrenAttribute, CFArrayGetTypeID());
	}
	count = children ? CFArrayGetCount(children) : 0;
	for (i = 0; i < count && !found; i++) {
		title = axattr((AXUIElementRef)CFArrayGetValueAtIndex(children, i),
		    kAXTitleAttribute, CFStringGetTypeID());
		found = title && CFStringGetLength(title) && !CFEqual(title, CFSTR("Apple"));
		if (title)
			CFRelease(title);
	}
	if (children)
		CFRelease(children);
	if (bar)
		CFRelease(bar);
	CFRelease(app);
	return found;
}

enum mak4_owner_verdict
mak4_owner_unsent(struct mak4_owner *owner, const char *command, int unloaded, int accessibility)
{
	int unrecorded;

	if (owner->state == MAK4_OWNER_EXITED)
		return MAK4_OWNER_GONE;
	unrecorded = owner->state == MAK4_OWNER_UNRECORDED ||
	    owner->state == MAK4_OWNER_STALE || owner->state == MAK4_OWNER_ACCESSIBLE;
	if (!strcmp(command, "restore"))
		return unrecorded || unloaded ? MAK4_OWNER_NATIVE : MAK4_OWNER_FAIL;
	if (strcmp(command, "set") || !accessibility || !unrecorded)
		return MAK4_OWNER_FAIL;
	if (owner->state != MAK4_OWNER_ACCESSIBLE && menus(owner->pid))
		owner->state = MAK4_OWNER_ACCESSIBLE;
	return owner->state == MAK4_OWNER_ACCESSIBLE ? MAK4_OWNER_AX : MAK4_OWNER_FAIL;
}
