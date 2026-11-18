#define _DARWIN_C_SOURCE

/*
 * Fail-fast helpers: every error ends the program with a message.
 * die("open %s:", path) prints "prog: open x: <system reason>"; a message
 * ending in ':' gets strerror(errno) appended.
 */
#include <errno.h>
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
read_text(const char *path)
{
	FILE *fp;
	char *buf = NULL;
	size_t cap = 0, n = 0;
	ssize_t r;

	if (!(fp = fopen(path, "r")))
		return NULL;
	for (;;) {
		if (n + 4096 + 1 > cap) {
			cap = cap ? cap * 2 : 8192;
			buf = erealloc(buf, cap);
		}
		r = fread(buf + n, 1, cap - n - 1, fp);
		n += r;
		if (r == 0)
			break;
	}
	if (ferror(fp)) {
		free(buf);
		fclose(fp);
		return NULL;
	}
	fclose(fp);
	buf[n] = '\0';
	return buf;
}
