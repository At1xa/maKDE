#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <unistd.h>

#include "status-record.h"

uint64_t
mak4_status_owner_birth(pid_t pid)
{
	struct proc_bsdinfo info;

	if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) !=
	    sizeof(info) || info.pbi_status == SZOMB)
		return 0;
	return info.pbi_start_tvsec * UINT64_C(1000000) +
	    info.pbi_start_tvusec;
}

int
mak4_status_record_add(const char *path, pid_t pid)
{
	char line[32];
	ssize_t count;
	size_t size, written = 0;
	int fd, result = -1;

	if (pid <= 0)
		return -1;
	size = (size_t)snprintf(line, sizeof(line), "%d\n", pid);
	if ((fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
	    0600)) < 0)
		return -1;
	if (flock(fd, LOCK_EX) < 0)
		goto done;
	while (written < size) {
		count = write(fd, line + written, size - written);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			goto done;
		written += (size_t)count;
	}
	result = 0;
done:
	close(fd);
	return result;
}

int
mak4_status_record_forget(const char *path, pid_t pid)
{
	struct stat st;
	char *data = NULL, *line, *end, *next, *out;
	ssize_t count;
	size_t size, readsize = 0, written = 0;
	int fd, result = -1;

	if ((fd = open(path, O_RDWR | O_CLOEXEC)) < 0)
		return errno == ENOENT ? 0 : -1;
	if (flock(fd, LOCK_EX) < 0 || fstat(fd, &st) < 0 || st.st_size < 0)
		goto done;
	size = (size_t)st.st_size;
	if (size == SIZE_MAX)
		goto done;
	if (!(data = malloc(size + 1)))
		goto done;
	while (readsize < size) {
		count = read(fd, data + readsize, size - readsize);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			goto done;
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
	size = (size_t)(out - data);
	while (written < size) {
		count = pwrite(fd, data + written, size - written,
		    (off_t)written);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			goto done;
		written += (size_t)count;
	}
	result = ftruncate(fd, (off_t)size);
done:
	free(data);
	close(fd);
	return result;
}
