#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../process.h"
#include "status-record.h"

uint64_t mak4_status_owner_birth(pid_t pid) { return mak4_process_birth(pid, 1); }

static int
write_all(int fd, const char *buf, size_t size, int use_pwrite)
{
	size_t written = 0;
	while (written < size) {
		ssize_t count = use_pwrite ? pwrite(fd, buf + written, size - written, (off_t)written) :
		    write(fd, buf + written, size - written);
		if (count < 0 && errno == EINTR) continue;
		if (count <= 0) return -1;
		written += (size_t)count;
	}
	return 0;
}

int
mak4_status_record_add(const char *path, pid_t pid)
{
	char line[32];
	size_t size;
	int fd, result = -1;

	if (pid <= 0) return -1;
	size = (size_t)snprintf(line, sizeof(line), "%d\n", pid);
	if ((fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600)) < 0)
		return -1;
	if (!flock(fd, LOCK_EX)) result = write_all(fd, line, size, 0);
	close(fd);
	return result;
}

int
mak4_status_record_forget(const char *path, pid_t pid)
{
	struct stat st;
	char *data = NULL, *line, *end, *next, *out;
	ssize_t count;
	size_t size, readsize = 0;
	int fd, result = -1;

	if ((fd = open(path, O_RDWR | O_CLOEXEC)) < 0)
		return errno == ENOENT ? 0 : -1;
	if (flock(fd, LOCK_EX) < 0 || fstat(fd, &st) < 0 || st.st_size < 0 ||
	    (size = (size_t)st.st_size) == SIZE_MAX || !(data = malloc(size + 1)))
		goto done;
	while (readsize < size) {
		count = read(fd, data + readsize, size - readsize);
		if (count < 0 && errno == EINTR) continue;
		if (count <= 0) goto done;
		readsize += (size_t)count;
	}
	data[size] = '\0';
	out = data;
	for (line = data; line < data + size; line = next) {
		next = memchr(line, '\n', (size_t)(data + size - line));
		next = next ? next + 1 : data + size;
		if (strtol(line, &end, 10) == pid && end > line &&
		    (end == next || (end + 1 == next && *end == '\n')))
			continue;
		memmove(out, line, (size_t)(next - line));
		out += next - line;
	}
	if (!write_all(fd, data, (size = (size_t)(out - data)), 1))
		result = ftruncate(fd, (off_t)size);
done:
	free(data);
	close(fd);
	return result;
}
