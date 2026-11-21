#define _DARWIN_C_SOURCE

/*
 * Fail-fast helpers: every error ends the program with a message.
 * die("open %s:", path) prints "prog: open x: <system reason>"; a message
 * ending in ':' gets strerror(errno) appended.
 */
#include <errno.h>
#include <dirent.h>
#include <libproc.h>
#include <sys/sysctl.h>
#include <copyfile.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "util.h"

void
die(const char *fmt, ...)
{
	va_list ap;
	int saved = errno;

	fprintf(stderr, "%s: ", argv0);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	if (fmt[0] && fmt[strlen(fmt) - 1] == ':')
		fprintf(stderr, " %s", strerror(saved));
	fputc('\n', stderr);
	exit(1);
}

void *
ecalloc(size_t n, size_t size)
{
	void *p;

	if (!(p = calloc(n, size)))
		die("calloc:");
	return p;
}

void *
emalloc(size_t size)
{
	void *p;

	if (!(p = malloc(size)))
		die("malloc:");
	return p;
}

void *
erealloc(void *p, size_t size)
{
	if (!(p = realloc(p, size)))
		die("realloc:");
	return p;
}

int
mak4_copy_file(const char *src, const char *dst, unsigned mode)
{
	struct stat st;
	int in, out, saved, result = -1;

	if ((in = open(src, O_RDONLY)) < 0)
		return -1;
	if (fstat(in, &st) < 0)
		goto input;
	if ((out = open(dst, O_WRONLY | O_CREAT | O_TRUNC,
	    mode ? mode : (unsigned)st.st_mode & 07777)) < 0)
		goto input;
	result = fcopyfile(in, out, NULL, COPYFILE_DATA);
	if (!result && mode)
		result = fchmod(out, mode);
	saved = errno;
	if (close(out) < 0 && !result) {
		result = -1;
		saved = errno;
	}
	errno = saved;
input:
	saved = errno;
	close(in);
	errno = saved;
	return result;
}

char *
copy_string(const char *text)
{
	char *copy;

	copy = emalloc(strlen(text) + 1);
	return strcpy(copy, text);
}

void
vpush(struct vec *v, const char *s)
{
	if (v->n + 2 > v->cap) {
		v->cap = v->cap ? v->cap * 2 : 16;
		v->v = erealloc(v->v, v->cap * sizeof(*v->v));
	}
	v->v[v->n++] = s ? copy_string(s) : NULL;
	if (!s)
		v->n--;
}

void
vpush_owned(struct vec *v, char *s)
{
	vpush(v, NULL);
	v->v[v->n++] = s;
}

char **
vargv(struct vec *v)
{
	vpush(v, NULL);
	return v->v;
}

void
vfree(struct vec *v)
{
	size_t i;

	for (i = 0; i < v->n; i++)
		free(v->v[i]);
	free(v->v);
	v->v = NULL;
	v->n = v->cap = 0;
}

char *
pathf(const char *fmt, ...)
{
	va_list ap;
	char *s;

	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) < 0)
		die("vasprintf:");
	va_end(ap);
	return s;
}

char *
read_descriptor(int fd, int partial)
{
	size_t cap = 8192, n = 0;
	char *buf = emalloc(cap);
	ssize_t r;

	for (;;) {
		if (n + 1 == cap) {
			cap *= 2;
			buf = erealloc(buf, cap);
		}
		r = read(fd, buf + n, cap - n - 1);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			if (!partial) {
				free(buf);
				return NULL;
			}
			break;
		}
		if (r == 0)
			break;
		n += (size_t)r;
	}
	buf[n] = '\0';
	return buf;
}

char *
read_text(const char *path)
{
	int fd, saved;
	char *text;

	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return NULL;
	text = read_descriptor(fd, 0);
	saved = errno;
	close(fd);
	errno = saved;
	return text;
}

/* Every process, from the kernel's table as pgrep reads it. */
struct kinfo_proc *
mak4_processes(size_t *n)
{
	int mib[3] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
	struct kinfo_proc *list = NULL;
	size_t len = 0;

	for (;;) {
		if (sysctl(mib, 3, NULL, &len, NULL, 0))
			die("sysctl kern.proc:");
		len += len / 8;
		list = erealloc(list, len);
		if (!sysctl(mib, 3, list, &len, NULL, 0))
			break;
		if (errno != ENOMEM)
			die("sysctl kern.proc:");
	}
	*n = len / sizeof(*list);
	return list;
}

/*
 * pgrep -x NAME | head -1: the lowest PID called NAME. The kernel keeps the
 * first MAXCOMLEN characters; a longer name is confirmed with proc_name.
 */
static int
process_named(const char *name, int user)
{
	struct kinfo_proc *list;
	char full[2 * MAXCOMLEN + 1];
	const char *comm;
	size_t i, n;
	pid_t pid, best = 0;
	uid_t uid = getuid();
	size_t length = strlen(name);
	int match;

	list = mak4_processes(&n);
	for (i = 0; i < n; i++) {
		pid = list[i].kp_proc.p_pid;
		comm = list[i].kp_proc.p_comm;
		if (pid <= 0 || (best && pid >= best))
			continue;
		if (user && (list[i].kp_eproc.e_ucred.cr_uid != uid ||
		    list[i].kp_proc.p_stat == SZOMB))
			continue;
		if (length <= MAXCOMLEN)
			match = !strcmp(comm, name);
		else
			match = !strncmp(comm, name, MAXCOMLEN) &&
			    proc_name(pid, full, sizeof(full)) > 0 &&
			    !strcmp(full, name);
		if (match)
			best = pid;
	}
	free(list);
	return best;
}

int
mak4_process_named(const char *name)
{
	return process_named(name, 0);
}

int
mak4_user_process_named(const char *name)
{
	return process_named(name, 1);
}

void
mak4_remove_tree(const char *path, int strict)
{
	struct stat st;
	DIR *directory;
	struct dirent *entry;
	char *child;
	int result;

	if (lstat(path, &st) < 0) {
		if (strict && errno != ENOENT)
			die("%s:", path);
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		directory = opendir(path);
		if (!directory && strict)
			die("%s:", path);
		while (directory && (entry = readdir(directory))) {
			if (!strcmp(entry->d_name, ".") ||
			    !strcmp(entry->d_name, ".."))
				continue;
			child = pathf("%s/%s", path, entry->d_name);
			mak4_remove_tree(child, strict);
			free(child);
		}
		if (directory)
			closedir(directory);
		result = rmdir(path);
	} else {
		result = unlink(path);
	}
	if (strict && result < 0 && errno != ENOENT)
		die("%s:", path);
}

void
mkdir_p(const char *path)
{
	char *copy, *slash;
	struct stat st;

	if (stat(path, &st) == 0) {
		if (S_ISDIR(st.st_mode))
			return;
		die("%s: not a directory", path);
	}
	copy = copy_string(path);
	slash = strrchr(copy, '/');
	if (slash && slash != copy) {
		*slash = '\0';
		mkdir_p(copy);
		*slash = '/';
	}
	free(copy);
	if (mkdir(path, 0777) < 0 && errno != EEXIST)
		die("%s:", path);
}
