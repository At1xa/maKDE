#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <notify.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fade-channel.h"

void mak4_fade_channel_name(char *name, size_t size) { snprintf(name, size, "user.%u.org.mak4.panel.fade", getuid()); }

static int
fade_dir(char *dir, size_t size)
{
	const char *override = getenv("MAK4_PANEL_FADE_DIR");
	struct passwd entry, *user;
	char account[16384];
	if (override && *override) return (size_t)snprintf(dir, size, "%s", override) < size;
	if (getpwuid_r(getuid(), &entry, account, sizeof(account), &user) || !user || !user->pw_dir || user->pw_dir[0] != '/')
		return 0;
	return (size_t)snprintf(dir, size, "%s/Library/Application Support/com.apple.windowmanager/mak4", user->pw_dir) < size;
}

int
mak4_fade_channel_path(char *path, size_t size, const char *leaf)
{
	char dir[PATH_MAX];
	if (!leaf || !*leaf || !fade_dir(dir, sizeof(dir))) return 0;
	return (size_t)snprintf(path, size, "%s/%s", dir, leaf) < size;
}

static int
make_dir(const char *dir)
{
	char parent[PATH_MAX], *slash;
	if (!mkdir(dir, 0700) || errno == EEXIST) return 1;
	if (errno != ENOENT || getenv("MAK4_PANEL_FADE_DIR") ||
	    snprintf(parent, sizeof(parent), "%s", dir) >= (int)sizeof(parent) || !(slash = strrchr(parent, '/')))
		return 0;
	*slash = '\0';
	if (mkdir(parent, 0700) && errno != EEXIST) return 0;
	return !mkdir(dir, 0700) || errno == EEXIST;
}

static int
write_atomic(const char *leaf, const char *data, size_t length)
{
	char dir[PATH_MAX], path[PATH_MAX], tmp[PATH_MAX];
	size_t written = 0;
	int fd;

	if (!fade_dir(dir, sizeof(dir)) || !make_dir(dir) ||
	    (size_t)snprintf(path, sizeof(path), "%s/%s", dir, leaf) >= sizeof(path) ||
	    (size_t)snprintf(tmp, sizeof(tmp), "%s.%d.tmp", path, (int)getpid()) >= sizeof(tmp) ||
	    (fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
		return 0;
	while (written < length) {
		ssize_t step = write(fd, data + written, length - written);
		if (step < 0) {
			if (errno == EINTR) continue;
			return close(fd), unlink(tmp), 0;
		}
		written += (size_t)step;
	}
	if (close(fd) || rename(tmp, path)) return unlink(tmp), 0;
	return 1;
}

int
mak4_fade_channel_publish(const char *data, size_t length)
{
	char name[128];
	if (!write_atomic("panel-fade.txt", data ? data : "", data ? length : 0)) return 0;
	mak4_fade_channel_name(name, sizeof(name));
	return notify_post(name) == NOTIFY_STATUS_OK;
}

int
mak4_fade_channel_read(char *buf, size_t size, size_t *length)
{
	char path[PATH_MAX];
	size_t total = 0;
	int fd;
	if (length) *length = 0;
	if (!buf || !size || !mak4_fade_channel_path(path, sizeof(path), "panel-fade.txt") || (fd = open(path, O_RDONLY)) < 0)
		return 0;
	while (total + 1 < size) {
		ssize_t step = read(fd, buf + total, size - 1 - total);
		if (step < 0) { if (errno == EINTR) continue; return close(fd), 0; }
		if (!step) break;
		total += (size_t)step;
	}
	close(fd);
	buf[total] = '\0';
	if (length) *length = total;
	return 1;
}

int mak4_fade_channel_write_status(const char *text) { return text && write_atomic("panel-fade.status", text, strlen(text)); }
