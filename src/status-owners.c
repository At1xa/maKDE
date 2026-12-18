/* Status-owner discovery, batch adoption and parallel restore/status. */
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "status-owners.h"
#include "util.h"

static int (*owners_path_fn)(pid_t, char *, size_t) = mkd_proc_path;

static void
owners_add(pid_t **p, size_t *n, size_t *c, pid_t x)
{
	size_t i;

	for (i = 0; i < *n && (*p)[i] < x; i++)
		;
	if (i < *n && (*p)[i] == x)
		return;
	if (*n == *c) {
		*c = *c ? *c * 2 : 16;
		*p = erealloc(*p, *c * sizeof(**p));
	}
	memmove(*p + i + 1, *p + i, (*n - i) * sizeof(**p));
	(*p)[i] = x;
	(*n)++;
}

static size_t
owners_parse(const char *t, int alive_only, pid_t **out)
{
	pid_t *p = 0;
	size_t n = 0, c = 0;
	const char *s, *e;
	char *q;
	long v;

	for (; t && *t; t = *e ? e + 1 : e) {
		e = t + strcspn(t, "\n");
		if (!mkd_trim_span(t, (size_t)(e - t), &s) || *s < '0' ||
		    *s > '9')
			continue;
		errno = 0;
		v = strtol(s, &q, 10);
		while (q < e && strchr(" \t\r", *q))
			q++;
		if (q != e || errno || v <= 0 || v > INT_MAX ||
		    (alive_only && kill((pid_t)v, 0) && errno != EPERM))
			continue;
		owners_add(&p, &n, &c, (pid_t)v);
	}
	*out = p;
	return n;
}

static pid_t
spawn_owner_ctl(const char *log_path, int ac, char *const *av,
                const char *verb, const char *flag, size_t np, const pid_t *ps)
{
	struct vec a = { 0 };
	size_t i;
	int fd = -2;
	pid_t p;

	if (log_path && *log_path) {
		fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
		          0644);
		if (fd == -1)
			return -1;
	}
	vpushv(&a, ac, (char **)av);
	mkd_vpushm(&a, verb, flag, NULL);
	for (i = 0; i < np; i++)
		vpushf(&a, "%d", (int)ps[i]);
	p = mkd_spawn(vargv(&a), fd < 0 ? MKD_FD_INHERIT : fd, fd < 0 ? 1 : fd,
	              0);
	vfree(&a);
	if (fd >= 0)
		close(fd);
	return p;
}

int
mkd_status_owners_apply(const char *tl, const char *cf, const char *rec,
                        const char *log, int ac, char *const *av)
{
	const char *c = cf && *cf ? cf : getenv("MKD_STATUS_OWNERS_FILE");
	char *t = c && *c ? read_text(c) : 0;
	char *old = read_text(rec);
	char p[PATH_MAX];
	char *ta[3] = { (char *)tl, "--status-owners", 0 };
	pid_t *ps = 0, *op = 0, ch;
	size_t n, no, cap, i, k = 0, l;
	FILE *f;
	int st, rc;

	if (!t && (st = mkd_capture(ta, 0, 0, &t))) {
		fprintf(stderr,
		        "status-owners: %s could not list status owners "
		        "(status %d)\n",
		        tl, st);
		free(old);
		free(t);
		return 1;
	}
	n = owners_parse(t, 0, &ps);
	free(t);
	cap = n;
	no = owners_parse(old, 1, &op);
	free(old);
	for (i = 0; i < no; i++)
		owners_add(&ps, &n, &cap, op[i]);
	free(op);
	for (i = 0; i < n; i++) {
		if (owners_path_fn(ps[i], p, PATH_MAX) && *p &&
		    !strstr(p, "WindowServer") && !strstr(p, ".appex/") &&
		    ((l = strlen(p)) < 12 ||
		     strcmp(p + l - 12, "/panel-items")))
			ps[k++] = ps[i];
	}
	if (!k) {
		free(ps);
		return 0;
	}
	f = fopen(rec, "w");
	st = !f;
	if (f) {
		for (i = 0; i < k; i++)
			fprintf(f, "%d\n", (int)ps[i]);
		st = ferror(f);
		if (fclose(f))
			st = 1;
	}
	if (st) {
		fprintf(stderr, "status-owners: cannot write %s: %s\n", rec,
		        strerror(errno));
		free(ps);
		return 1;
	}
	ch = spawn_owner_ctl(log, ac, av, "on", "--pids", k, ps);
	rc = !(ch > 0 && !mkd_wait(ch, 0));
	if (rc)
		fprintf(stderr, "ERROR: status owner batch failed (see %s)\n",
		        log);
	free(ps);
	return rc;
}

static int
is_agent_owner(pid_t pid)
{
	char p[PATH_MAX];
	return owners_path_fn(pid, p, sizeof(p)) &&
	       mkd_ends(p, "/MenuBarAgent", 0);
}

static int
each_owner(const char *rec, const char *log, const char *verb,
           int require_active, int batch, int mode, int ac, char *const *av)
{
	char *t = read_text(rec);
	pid_t *p = 0, *ch, one;
	size_t n = owners_parse(t, 1, &p), i, k = 0, nf = 0;

	free(t);
	if (mode) {
		for (i = 0; i < n; i++)
			if ((is_agent_owner(p[i]) != 0) == (mode == 1))
				p[k++] = p[i];
		n = k;
	}
	if (require_active && !n) {
		puts("ERROR: no active status owners.");
		free(p);
		return 1;
	}
	if (!n) {
		free(p);
		return 0;
	}
	if (batch) {
		one = spawn_owner_ctl(log, ac, av, verb,
		                      n == 1 ? "--pid" : "--pids", n, p);
		free(p);
		return !(one > 0 && !mkd_wait(one, 0));
	}
	ch = ecalloc(n, sizeof(*ch));
	for (i = 0; i < n; i++)
		ch[i] = spawn_owner_ctl(log, ac, av, verb, "--pid", 1, &p[i]);
	for (i = 0; i < n; i++)
		nf += !(ch[i] > 0 && !mkd_wait(ch[i], 0));
	free(ch);
	free(p);
	return nf != 0;
}

int
mkd_status_owners_restore_mode(const char *r, const char *l, int mode, int c,
                               char *const *v)
{
	return each_owner(r, l, "off", 0, 1, mode, c, v);
}

int
mkd_status_owners_restore(const char *r, const char *l, int c, char *const *v)
{
	return each_owner(r, l, "off", 0, 1, 0, c, v);
}

int
mkd_status_owners_status(const char *r, const char *l, int c, char *const *v)
{
	return each_owner(r, l, "status", 1, 1, 0, c, v);
}
