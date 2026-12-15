/* Boot-log row formatter and process/RSS reporter for mkd 1, 0 and -s. */
#define _DARWIN_C_SOURCE
#include <sys/sysctl.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "report.h"
#include "util.h"
#define S(a, b) (!strcmp((a), (b)))
#define F(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define LP(i, n, ...)                     \
        for ((i) = 0; (i) < (n); (i)++) { \
                __VA_ARGS__;              \
        }
#define PI(p, f, b) (proc_pidinfo((p), (f), 0, &(b), sizeof(b)) == sizeof(b))
#define NL(s) ((s) + strcspn((s), "\n"))
#define RF(s) (F(fp, "%s/%s%s", d, m, (s)), read_text(fp))
#define ULL unsigned long long
struct rent {
	const char *lb;
	char *o, n[64][33];
	pid_t p[64];
	int w[64], s, m, k;
	ULL a, b, pk;
};
static uint64_t
psrss(pid_t p)
{
	char b[16], *o = 0, *av[] = { "/bin/ps", "-o", "rss=", "-p", b, 0 };
	ULL k = 0;
	int bad;
	F(b, "%d", (int)p);
	bad = mkd_capture(av, 0, 1, &o) || !o || sscanf(o, "%llu", &k) != 1;
	return free(o), bad || k > UINT64_MAX / 1024 ? 0 : (uint64_t)k << 10;
}
static uint64_t
rss(pid_t p)
{
	struct proc_taskinfo b;
	return (errno = 0, PI(p, PROC_PIDTASKINFO, b)) ? b.pti_resident_size :
	       errno == EPERM || errno == EACCES       ? psrss(p) :
	                                                 0;
}
static void
megabytes(uint64_t b, char *o, size_t sz)
{
	b ? snprintf(o, sz, "%llu.%llu MB", (ULL)(b >> 20),
	             (ULL)((b & 1048575) * 10 >> 20)) :
	    snprintf(o, sz, "-");
}
static void
add_proc(struct rent *e, pid_t p, const char *m, int w)
{
	int i, k = e->k;
	I(p <= 0, return);
	LP(i, k, I(e->p[i] == p, e->w[i] |= w; return));
	I(k == 64 || (!m && proc_name(p, e->n[k], 33) <= 0), return);
	W(m, F(e->n[k], "%s", m));
	e->p[k] = p;
	e->w[e->k++] = w;
}
static void
measure(const char *d, char *const *sp, int ns, const struct rent *pr,
        struct rent *e)
{
	const char *m = sp[1], *l, *op, *nx, *a;
	char *t, *o = 0, *rs = 0, *p, *q, *u, fp[PATH_MAX], w[64], nb[33];
	struct proc_bsdinfo bi;
	time_t tm;
	ULL v;
	size_t n;
	int i, rc, sk, ok, bp, ch[4], id;
	e->lb = sp[0];
	W(!S(m, "-"), (o = RF(""), rs = RF(".rc")));
	e->o = o ? o : (pr && pr->o ? copy_string(pr->o) : 0);
	rc = rs ? atoi(rs) : 0, free(rs);
	for (i = 2; i < ns; i++) {
		a = sp[i];
		if (S(a, "output"))
			for (l = e->o; l && *l; l = *nx ? nx + 1 : nx) {
				nx = NL(l);
				op = strstr(l, " [");
				n = op && op <= nx ? (size_t)(op - l) : 0;
				I(!n || n >= 33, continue);
				id = (pid_t)strtol(op + 2, 0, 10);
				memcpy(nb, l, n);
				nb[n] = 0;
				W(id > 0 && !kill(id, 0),
				  add_proc(e, id, nb, 0));
			}
		else if (S(a, "app") && i + 1 < ns) {
			t = sp[++i];
			add_proc(e, mkd_process_named(t), t, 0);
		} else if (S(a, "pidlist") && i + 1 < ns) {
			for (t = p = read_text(sp[++i]); p && *p; p = q) {
				id = (pid_t)strtol(p, &q, 10);
				sk = q != p && id > 0 && !kill(id, 0);
				W(q == p, q = p + 1);
				W(sk, add_proc(e, id, 0, 0));
			}
			free(t);
		} else if (S(a, "pidfile") && i + 2 < ns) {
			i += 2;
			I(!(t = read_text(sp[i - 1])), continue);
			for (bp = (pid_t)strtol(t, &q, 10); *q == ' '; q++)
				;
			*NL(q) = 0;
			ok = 0;
			if (bp > 0 && PI(bp, PROC_PIDTBSDINFO, bi)) {
				tm = (time_t)bi.pbi_start_tvsec;
				ctime_r(&tm, w);
				for (*NL(w) = 0, p = u = w; *p; p++)
					W(*p != ' ' || (u > w && u[-1] != ' '),
					  *u++ = *p);
				*u = 0;
				ok = S(w, q);
			}
			free(t);
			W(ok && proc_name(bp, nb, 33) > 0 &&
			          S(nb, "panel-session") &&
			          proc_listchildpids(bp, ch, 16) > 0,
			  bp = ch[0]);
			W(ok, add_proc(e, bp, sp[i], 1));
		} else if (S(a, "exe") && i + 2 < ns) {
			add_proc(e, mkd_exe_pid(sp[i + 1]), sp[i + 2], 1);
			i += 2;
		}
	}
	o = e->o, e->s = !o ? (pr ? pr->s : !e->k * 2) : !strstr(o, "PASS:");
	W(o && strstr(o, "NATV:"), e->s = 3);
	W(o && (strstr(o, "HALT:") || strstr(o, "OFF:")), e->s = 2);
	W(rc, e->s = 1);
	W((sk = o && strstr(o, "(unchanged)")), e->k = 0);
	I(S(m, "-") || sk, return);
	e->m = (t = RF(".time")) && sscanf(t, "%llu %llu", &e->a, &e->b) == 2;
	for (free(t), t = (char *)(l = RF(".peak"));
	     l && sscanf(l, "%llu", &v) == 1; l = NL(l), l += *l == '\n')
		W(v > e->pk, e->pk = v);
	free(t);
}
static uint64_t
rss_cached(struct mkd_report *r, pid_t p)
{
	uint64_t v;
	int i;
	for (i = 0; i < r->ncache; i++) {
		if (r->cache_pid[i] == p)
			return r->cache_rss[i];
	}
	v = rss(p);
	if (r->ncache < MKD_REP_MAXPROCS) {
		r->cache_pid[r->ncache] = p;
		r->cache_rss[r->ncache] = v;
		r->ncache++;
	}
	return v;
}
static void
print_entry(struct mkd_report *r, const struct rent *e, int ix, int np)
{
	static const char *st[] = { "OK", "FAIL", "HALT", "NATV" };
	static const char *px[] = { "", "├ ", "└ " };
	static const char *kw[] = {
		"ERROR",     "unavailable", "failed",
		"Could not", "could not",   "not running"
	};
	char lb[256], el[32] = "-", pk[32], mm[32], co[8] = "";
	const char *c, *l, *nx, *er = 0, *wd = 0, *ls, *h;
	uint64_t tot = 0;
	int i, w = 0, s = e->s, pad = s ? 1 : 2, cl = r->colour;
	F(lb, "%s%s", px[ix ? 1 + (ix + 1 == np) : 0], e->lb);
	for (c = lb; *c; c++)
		w += (*c & 0xc0) != 0x80;
	W(e->m, F(el, "%llu ms", e->b - e->a));
	W(cl, F(co, "\033[3%cm", "2136"[s]));
	for (i = 0; i < e->k; i++) {
		if (e->w[i])
			tot += rss_cached(r, e->p[i]);
	}
	megabytes(e->pk, pk, 32);
	megabytes(tot, mm, 32);
	printf("[%*s%s%s%s%*s] %s%*s %8s %9s %9s", pad, "", co, st[s],
	       cl ? "\033[0m" : "", pad, "", lb, w < 24 ? 24 - w : 0, "", el,
	       pk, mm);
	for (i = 0; i < (ix || np == 1 ? e->k : 0); i++)
		printf("%s %d %s", i ? "," : " ", (int)e->p[i], e->n[i]);
	putchar('\n');
	if (s != 1 || !e->o)
		return;
	if (r->verbose) {
		for (l = e->o; *l; l = *nx ? nx + 1 : nx) {
			nx = NL(l);
			if (nx > l)
				printf("%-8s %.*s\n", "", (int)(nx - l), l);
		}
		return;
	}
	for (l = ls = e->o; *l && !er; l = *nx ? nx + 1 : nx) {
		nx = NL(l);
		if (nx > l)
			ls = l;
		if (((h = strstr(l, "ERROR:")) && h < nx) ||
		    mkd_starts(l, "mkd:"))
			er = l;
		for (i = 0; i < 6; i++) {
			if (!wd && (h = strstr(l, kw[i])) && h < nx)
				wd = l;
		}
	}
	l = er ? er : wd ? wd : ls;
	i = mkd_starts(l, "ERROR: ") ? 7 : mkd_starts(l, "mkd: ") ? 6 : 0;
	printf("%-8s %.*s\n", "", (int)strcspn(l, "\n") - i, l + i);
}
void
mkd_report_init(struct mkd_report *r)
{
	memset(r, 0, sizeof(*r));
	r->colour = isatty(1) && !getenv("NO_COLOR");
}
int
mkd_report_row(struct mkd_report *r, const char *d, int ac, char *const av[])
{
	struct rent p[9], *q;
	int i, j, n, np = 0, dup, nj;
	for (memset(p, 0, sizeof(p)), i = 0; i < ac && np < 9; i = n + 1) {
		for (n = i; n < ac && !S(av[n], "--"); n++)
			;
		I(n - i < 2, break);
		measure(d, av + i, n - i, np ? p : 0, &p[np]);
		np++;
	}
	I(!np, return 1);
	nj = S(av[1], "-");
	W(nj && np > 1, p->s = 3);
	for (i = 1; i < np; i++) {
		q = &p[i];
		W(q->s == 1, p->s = 1);
		W(nj && !q->s && p->s != 1, p->s = 0);
		W(nj && q->s == 2 && p->s == 3, p->s = 2);
		W(nj && q->m,
		  (W(!p->m || q->a < p->a, p->a = q->a),
		   W(!p->m || q->b > p->b, p->b = q->b), p->m = 1));
		W(q->pk > p->pk, p->pk = q->pk);
		LP(j, q->k, add_proc(p, q->p[j], q->n[j], q->w[j]));
	}
	W(!r->header_printed,
	  (r->header_printed = 1,
	   printf("%-8s %-24s %8s %9s %9s  %s\n", "", "NAME", "TIME", "PEAK",
	          "RSS", "PROCESSES")));
	for (i = 0; i < np; i++) {
		print_entry(r, &p[i], i, np);
		free(p[i].o);
	}
	if (p->pk > r->peak)
		r->peak = p->pk;
	for (i = 0; i < p->k; i++) {
		if (!p->w[i])
			continue;
		dup = 0;
		for (j = 0; j < r->nseen; j++) {
			if (r->seen[j] == p->p[i]) {
				dup = 1;
				break;
			}
		}
		if (!dup && r->nseen < MKD_REP_MAXPROCS) {
			r->seen[r->nseen] = p->p[i];
			r->seen_rss[r->nseen] = rss_cached(r, p->p[i]);
			r->nseen++;
		}
	}
	fflush(stdout);
	return p->s == 1;
}
int
mkd_report_realtime(struct mkd_report *r, uint64_t t0)
{
	uint64_t tot = 0;
	char mm[32], tp[32], el[32];
	int i;
	for (i = 0; i < r->nseen; i++)
		tot += r->seen_rss[i];
	F(el, "%llu ms", (ULL)(mkd_now_ms() - t0));
	megabytes(r->peak, tp, 32);
	megabytes(tot, mm, 32);
	printf("%-8s %-24s %8s %9s %9s\n", "", "realtime", el, tp, mm);
	fflush(stdout);
	return 0;
}
