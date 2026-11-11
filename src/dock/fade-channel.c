#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <notify.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fade-channel.h"

void
mak4_fade_channel_name(char *name, size_t size)
{
	snprintf(name, size, "user.%u.org.mak4.panel.fade", getuid());
}

static int
fade_dir(char *dir, size_t size)
{
	const char *override = getenv("MAK4_PANEL_FADE_DIR");
	char base[PATH_MAX];
	size_t n;

	if (override && *override) {
		n = (size_t)snprintf(dir, size, "%s", override);
		return n < size;
	}
	n = confstr(_CS_DARWIN_USER_TEMP_DIR, base, sizeof(base));
	if (!n || n >= sizeof(base)) {
		const char *tmp = getenv("TMPDIR");

		snprintf(base, sizeof(base), "%s", tmp && *tmp ? tmp : "/tmp");
	}
	n = strlen(base);
	while (n > 1 && base[n - 1] == '/')
		base[--n] = '\0';
	return (size_t)snprintf(dir, size, "%s/mak4", base) < size;
}

int
mak4_fade_channel_path(char *path, size_t size, const char *leaf)
{
	char dir[PATH_MAX];

	if (!leaf || !*leaf || !fade_dir(dir, sizeof(dir)))
		return 0;
	return (size_t)snprintf(path, size, "%s/%s", dir, leaf) < size;
}

static int
write_atomic(const char *leaf, const char *data, size_t length)
{
	char dir[PATH_MAX], path[PATH_MAX], tmp[PATH_MAX];
	size_t written = 0;
	ssize_t step;
	int fd;

	if (!fade_dir(dir, sizeof(dir)))
		return 0;
	if (mkdir(dir, 0700) && errno != EEXIST)
		return 0;
	if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, leaf) >=
	    sizeof(path))
		return 0;
	if ((size_t)snprintf(tmp, sizeof(tmp), "%s.%d.tmp", path,
	    (int)getpid()) >= sizeof(tmp))
		return 0;
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0)
		return 0;
	while (written < length) {
		step = write(fd, data + written, length - written);
		if (step < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			unlink(tmp);
			return 0;
		}
		written += (size_t)step;
	}
	if (close(fd)) {
		unlink(tmp);
		return 0;
	}
	if (rename(tmp, path)) {
		unlink(tmp);
		return 0;
	}
	return 1;
}

int
mak4_fade_channel_publish(const char *data, size_t length)
{
	char name[128];

	if (!write_atomic("panel-fade.txt", data ? data : "", data ? length : 0))
		return 0;
	mak4_fade_channel_name(name, sizeof(name));
	return notify_post(name) == NOTIFY_STATUS_OK;
}

int
mak4_fade_channel_read(char *buf, size_t size, size_t *length)
{
	char path[PATH_MAX];
	size_t total = 0;
	ssize_t step;
	int fd;

	if (length)
		*length = 0;
	if (!buf || !size || !mak4_fade_channel_path(path, sizeof(path),
	    "panel-fade.txt"))
		return 0;
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return 0;
	while (total + 1 < size) {
		step = read(fd, buf + total, size - 1 - total);
		if (step < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			return 0;
		}
		if (!step)
			break;
		total += (size_t)step;
	}
	close(fd);
	buf[total] = '\0';
	if (length)
		*length = total;
	return 1;
}

int
mak4_fade_channel_write_status(const char *text)
{
	if (!text)
		return 0;
	return write_atomic("panel-fade.status", text, strlen(text));
}
