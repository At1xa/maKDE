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
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define E(...) fprintf(stderr, __VA_ARGS__)
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define LP(i, n, ...)                     \
        for ((i) = 0; (i) < (n); (i)++) { \
                __VA_ARGS__;              \
        }
static int (*owners_path_fn)(pid_t, char *, size_t) = mak4_proc_path;
static void
owners_add(pid_t **p, size_t *n, size_t *c, pid_t x)
{
	size_t i;
	for (i = 0; i < *n && (*p)[i] < x; i++)
		;
	I(i < *n && (*p)[i] == x, return);
	W(*n == *c,
	  (*c = *c ? *c * 2 : 16, *p = erealloc(*p, *c * sizeof(**p))));
	memmove(*p + i + 1, *p + i, (*n - i) * sizeof(**p));
	(*p)[i] = x, (*n)++;
}
static size_t
owners_parse(const char *t, int al, pid_t **out)
{
	pid_t *p = 0;
	size_t n = 0, c = 0;
	const char *s, *e;
	char *q;
	long v;
	for (; t && *t; t = *e ? e + 1 : e) {
		e = t + strcspn(t, "\n");
		if (!mak4_trim_span(t, (size_t)(e - t), &s) || *s < '0' ||
		    *s > '9')
			continue;
		for (errno = 0, v = strtol(s, &q, 10);
		     q < e && strchr(" \t\r", *q); q++)
			;
		if (q != e || errno || v <= 0 || v > INT_MAX ||
		    (al && kill((pid_t)v, 0)))
			continue;
		owners_add(&p, &n, &c, (pid_t)v);
	}
	return *out = p, n;
}
static pid_t
sp(const char *lp, int ac, char *const *av, const char *vb, const char *fl,
   size_t np, const pid_t *ps)
{
	struct vec a = { 0 };
	size_t i;
	int f = lp && *lp ? open(lp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
	                         0644) :
	                    -2;
	pid_t p;
	I(f == -1, return -1);
	vpushv(&a, ac, (char **)av), mak4_vpushm(&a, vb, fl, NULL);
	LP(i, np, vpushf(&a, "%d", (int)ps[i]));
	p = mak4_spawn(vargv(&a), f < 0 ? MAK4_FD_INHERIT : f, f < 0 ? 1 : f,
	               0);
	return vfree(&a), W(f >= 0, close(f)), p;
}
int
mak4_status_owners_apply(const char *tl, const char *cf, const char *rec,
                         const char *log, int ac, char *const *av)
{
	const char *c = cf && *cf ? cf : getenv("MAK4_STATUS_OWNERS_FILE");
	char *t = c && *c ? read_text(c) : 0, *old = read_text(rec),
	     p[PATH_MAX], *ta[3] = { (char *)tl, "--status-owners", 0 };
	pid_t *ps = 0, *op = 0, ch;
	size_t n, no, cap, i, k = 0, l;
	FILE *f;
	int st, rc;
	if (!t && (st = mak4_capture(ta, 0, 0, &t)))
		return E("status-owners: %s could not list status owners "
		         "(status %d)\n",
		         tl, st),
		       free(old), free(t), 1;
	n = owners_parse(t, 0, &ps), free(t), cap = n;
	no = owners_parse(old, 1, &op), free(old);
	LP(i, no, owners_add(&ps, &n, &cap, op[i]));
	free(op);
	for (i = 0; i < n; i++)
		if (owners_path_fn(ps[i], p, PATH_MAX) && *p &&
		    !strstr(p, "WindowServer") && !strstr(p, ".appex/") &&
		    ((l = strlen(p)) < 12 ||
		     strcmp(p + l - 12, "/panel-items")))
			ps[k++] = ps[i];
	I(!k, return free(ps), 0);
	st = !(f = fopen(rec, "w"));
	LP(i, st ? 0 : k, fprintf(f, "%d\n", (int)ps[i]));
	W(f, st = ferror(f) || fclose(f));
	if (st)
		return E("status-owners: cannot write %s: %s\n", rec,
		         strerror(errno)),
		       free(ps), 1;
	ch = sp(log, ac, av, "on", "--pids", k, ps),
	rc = !(ch > 0 && !mak4_wait(ch, 0));
	return W(rc, E("ERROR: status owner batch failed (see %s)\n", log)),
	       free(ps), rc;
}
static int
each(const char *rec, const char *log, const char *vb, int d, int batch,
     int ac, char *const *av)
{
	char *t = read_text(rec);
	pid_t *p = 0, *ch, one;
	size_t n = owners_parse(t, 1, &p), i, nf = 0;
	free(t);
	I(d && !n, return puts("ERROR: no active status owners."), free(p), 1);
	if (!n)
		return free(p), 0;
	if (batch) {
		one = sp(log, ac, av, vb, n == 1 ? "--pid" : "--pids", n, p);
		return free(p), !(one > 0 && !mak4_wait(one, 0));
	}
	ch = ecalloc(n, sizeof(*ch));
	LP(i, n, ch[i] = sp(log, ac, av, vb, "--pid", 1, &p[i]));
	LP(i, n, nf += !(ch[i] > 0 && !mak4_wait(ch[i], 0)));
	return free(ch), free(p), nf != 0;
}
int
mak4_status_owners_restore(const char *r, const char *l, int c, char *const *v)
{
	return each(r, l, "off", 0, 1, c, v);
}
int
mak4_status_owners_status(const char *r, const char *l, int c, char *const *v)
{
	return each(r, l, "status", 1, 0, c, v);
}
