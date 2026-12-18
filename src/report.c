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

enum row_state {
	ROW_OK = 0,
	ROW_FAIL = 1,
	ROW_HALT = 2,
	ROW_NATV = 3
};

struct rent {
	const char *lb;
	char *o, n[64][33];
	pid_t p[64];
	int w[64], s, m, k;
	unsigned long long a, b, pk;
};

static const char *
line_end(const char *s)
{
	return s + strcspn(s, "\n");
}

static char *
read_job_file(const char *dir, const char *mod, const char *suffix)
{
	char fp[PATH_MAX];

	snprintf(fp, sizeof(fp), "%s/%s%s", dir, mod, suffix);
	return read_text(fp);
}

static uint64_t
psrss(pid_t p)
{
	char b[16], *o = 0;
	char *av[] = { "/bin/ps", "-o", "rss=", "-p", b, 0 };
	unsigned long long k = 0;
	int bad;

	snprintf(b, sizeof(b), "%d", (int)p);
	bad = mkd_capture(av, 0, 1, &o) || !o || sscanf(o, "%llu", &k) != 1;
	free(o);
	if (bad || k > UINT64_MAX / 1024)
		return 0;
	return (uint64_t)k << 10;
}

static uint64_t
rss(pid_t p)
{
	struct proc_taskinfo b;

	errno = 0;
	if (proc_pidinfo(p, PROC_PIDTASKINFO, 0, &b, sizeof(b)) == sizeof(b))
		return b.pti_resident_size;
	if (errno == EPERM || errno == EACCES)
		return psrss(p);
	return 0;
}

static void
megabytes(uint64_t b, char *o, size_t sz)
{
	if (b)
		snprintf(o, sz, "%llu.%llu MB", (unsigned long long)(b >> 20),
		         (unsigned long long)((b & 1048575) * 10 >> 20));
	else
		snprintf(o, sz, "-");
}

static void
add_proc(struct rent *e, pid_t p, const char *m, int w)
{
	int i, k = e->k;

	if (p <= 0)
		return;
	for (i = 0; i < k; i++) {
		if (e->p[i] == p) {
			e->w[i] |= w;
			return;
		}
	}
	if (k == 64 || (!m && proc_name(p, e->n[k], 33) <= 0))
		return;
	if (m)
		snprintf(e->n[k], sizeof(e->n[k]), "%s", m);
	e->p[k] = p;
	e->w[e->k++] = w;
}

static void
report_load_procs(struct mkd_report *r)
{
	if (!r->procs_loaded) {
		r->procs = mkd_processes(&r->nprocs);
		r->procs_loaded = 1;
	}
}

static pid_t
report_find_proc(struct mkd_report *r, const char *name)
{
	report_load_procs(r);
	return r->procs ? mkd_find_proc_in(r->procs, r->nprocs, name, 0, 0) :
	                  0;
}

static pid_t
report_find_exe(struct mkd_report *r, const char *path)
{
	report_load_procs(r);
	return r->procs ? mkd_exe_pid_in(r->procs, r->nprocs, path) : 0;
}

static void
measure(struct mkd_report *r, const char *d, char *const *sp, int ns,
        const struct rent *pr, struct rent *e)
{
	const char *m = sp[1], *l, *op, *nx, *a;
	char *t, *o = 0, *rs = 0, *p, *q, *u, w[64], nb[33];
	struct proc_bsdinfo bi;
	time_t tm;
	unsigned long long v;
	size_t n;
	int i, rc, sk, ok, bp, ch[4], id;

	e->lb = sp[0];
	if (strcmp(m, "-") != 0) {
		o = read_job_file(d, m, "");
		rs = read_job_file(d, m, ".rc");
	}
	e->o = o ? o : (pr && pr->o ? copy_string(pr->o) : 0);
	rc = rs ? atoi(rs) : 0;
	free(rs);

	for (i = 2; i < ns; i++) {
		a = sp[i];
		if (!strcmp(a, "output")) {
			for (l = e->o; l && *l; l = *nx ? nx + 1 : nx) {
				nx = line_end(l);
				op = strstr(l, " [");
				n = op && op <= nx ? (size_t)(op - l) : 0;
				if (!n || n >= 33)
					continue;
				id = (pid_t)strtol(op + 2, 0, 10);
				memcpy(nb, l, n);
				nb[n] = 0;
				if (id > 0 && (!kill(id, 0) || errno == EPERM))
					add_proc(e, id, nb, 0);
			}
		} else if (!strcmp(a, "app") && i + 1 < ns) {
			t = sp[++i];
			add_proc(e, report_find_proc(r, t), t, 0);
		} else if (!strcmp(a, "pidlist") && i + 1 < ns) {
			t = read_text(sp[++i]);
			for (p = t; p && *p; p = q) {
				id = (pid_t)strtol(p, &q, 10);
				sk = q != p && id > 0 &&
				     (!kill(id, 0) || errno == EPERM);
				if (q == p)
					q = p + 1;
				if (sk)
					add_proc(e, id, 0, 0);
			}
			free(t);
		} else if (!strcmp(a, "pidfile") && i + 2 < ns) {
			i += 2;
			if (!(t = read_text(sp[i - 1])))
				continue;
			bp = (pid_t)strtol(t, &q, 10);
			while (*q == ' ')
				q++;
			q[strcspn(q, "\n")] = 0;
			ok = 0;
			if (bp > 0 &&
			    proc_pidinfo(bp, PROC_PIDTBSDINFO, 0, &bi,
			                 sizeof(bi)) == sizeof(bi)) {
				tm = (time_t)bi.pbi_start_tvsec;
				ctime_r(&tm, w);
				w[strcspn(w, "\n")] = 0;
				for (p = u = w; *p; p++) {
					if (*p != ' ' ||
					    (u > w && u[-1] != ' '))
						*u++ = *p;
				}
				*u = 0;
				ok = !strcmp(w, q);
			}
			free(t);
			if (ok && proc_name(bp, nb, 33) > 0 &&
			    !strcmp(nb, "panel-session") &&
			    proc_listchildpids(bp, ch, 16) > 0)
				bp = ch[0];
			if (ok)
				add_proc(e, bp, sp[i], 1);
		} else if (!strcmp(a, "pid") && i + 2 < ns) {
			id = (pid_t)strtol(sp[i + 1], 0, 10);
			if (id > 0 && (!kill(id, 0) || errno == EPERM))
				add_proc(e, id, sp[i + 2], 1);
			i += 2;
		} else if (!strcmp(a, "exe") && i + 2 < ns) {
			add_proc(e, report_find_exe(r, sp[i + 1]), sp[i + 2],
			         1);
			i += 2;
		}
	}

	o = e->o;
	if (!o)
		e->s = pr ? pr->s : (e->k ? ROW_OK : ROW_HALT);
	else
		e->s = strstr(o, "PASS:") ? ROW_OK : ROW_FAIL;
	if (o && strstr(o, "NATV:"))
		e->s = ROW_NATV;
	if (o && (strstr(o, "HALT:") || strstr(o, "OFF:")))
		e->s = ROW_HALT;
	if (rc)
		e->s = ROW_FAIL;
	sk = o && strstr(o, "(unchanged)");
	if (sk)
		e->k = 0;
	if (!strcmp(m, "-") || sk)
		return;
	t = read_job_file(d, m, ".time");
	e->m = t && sscanf(t, "%llu %llu", &e->a, &e->b) == 2;
	free(t);
	t = read_job_file(d, m, ".peak");
	for (l = t; l && sscanf(l, "%llu", &v) == 1;
	     l = line_end(l), l += *l == '\n') {
		if (v > e->pk)
			e->pk = v;
	}
	free(t);
}

static FILE *
rep_out(const struct mkd_report *r)
{
	return r && r->out ? r->out : stdout;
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
	v = r->rss_fn ? r->rss_fn(p) : rss(p);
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
	FILE *out = rep_out(r);
	uint64_t tot = 0;
	int i, w = 0, s = e->s, pad = s ? 1 : 2, cl = r->colour;

	snprintf(lb, sizeof(lb), "%s%s", px[ix ? 1 + (ix + 1 == np) : 0],
	         e->lb);
	for (c = lb; *c; c++)
		w += (*c & 0xc0) != 0x80;
	if (e->m)
		snprintf(el, sizeof(el), "%llu ms", e->b - e->a);
	if (cl)
		snprintf(co, sizeof(co), "\033[3%cm", "2136"[s]);
	for (i = 0; i < e->k; i++) {
		if (e->w[i])
			tot += rss_cached(r, e->p[i]);
	}
	megabytes(e->pk, pk, sizeof(pk));
	megabytes(tot, mm, sizeof(mm));
	fprintf(out, "[%*s%s%s%s%*s] %s%*s %8s %9s %9s", pad, "", co, st[s],
	        cl ? "\033[0m" : "", pad, "", lb, w < 24 ? 24 - w : 0, "", el,
	        pk, mm);
	for (i = 0; i < (ix || np == 1 ? e->k : 0); i++)
		fprintf(out, "%s %d %s", i ? "," : " ", (int)e->p[i], e->n[i]);
	fputc('\n', out);
	if (s != ROW_FAIL || !e->o)
		return;
	if (r->verbose) {
		for (l = e->o; *l; l = *nx ? nx + 1 : nx) {
			nx = line_end(l);
			if (nx > l)
				fprintf(out, "%-8s %.*s\n", "", (int)(nx - l),
				        l);
		}
		return;
	}
	for (l = ls = e->o; *l && !er; l = *nx ? nx + 1 : nx) {
		nx = line_end(l);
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
	fprintf(out, "%-8s %.*s\n", "", (int)strcspn(l, "\n") - i, l + i);
}

void
mkd_report_init(struct mkd_report *r)
{
	memset(r, 0, sizeof(*r));
	r->colour = isatty(1) && !getenv("NO_COLOR");
}

void
mkd_report_cache_rss(struct mkd_report *r, pid_t pid, uint64_t bytes)
{
	int i;

	if (!r || pid <= 0 || !bytes)
		return;
	for (i = 0; i < r->ncache; i++) {
		if (r->cache_pid[i] == pid) {
			r->cache_rss[i] = bytes;
			return;
		}
	}
	if (r->ncache < MKD_REP_MAXPROCS) {
		r->cache_pid[r->ncache] = pid;
		r->cache_rss[r->ncache++] = bytes;
	}
}

void
mkd_report_free(struct mkd_report *r)
{
	if (!r)
		return;
	free(r->procs);
	r->procs = NULL;
	r->nprocs = 0;
	r->procs_loaded = 0;
}

int
mkd_report_row(struct mkd_report *r, const char *d, int ac, char *const av[])
{
	struct rent p[9], *q;
	int i, j, n, np = 0, dup, nj;

	memset(p, 0, sizeof(p));
	for (i = 0; i < ac && np < 9; i = n + 1) {
		for (n = i; n < ac && strcmp(av[n], "--") != 0; n++)
			;
		if (n - i < 2)
			break;
		measure(r, d, av + i, n - i, np ? p : 0, &p[np]);
		np++;
	}
	if (!np)
		return 1;
	nj = !strcmp(av[1], "-");
	if (nj && np > 1)
		p->s = ROW_NATV;
	for (i = 1; i < np; i++) {
		q = &p[i];
		if (q->s == ROW_FAIL)
			p->s = ROW_FAIL;
		if (nj && q->s == ROW_OK && p->s != ROW_FAIL)
			p->s = ROW_OK;
		if (nj && q->s == ROW_HALT && p->s == ROW_NATV)
			p->s = ROW_HALT;
		if (nj && q->m) {
			if (!p->m || q->a < p->a)
				p->a = q->a;
			if (!p->m || q->b > p->b)
				p->b = q->b;
			p->m = 1;
		}
		if (q->pk > p->pk)
			p->pk = q->pk;
		for (j = 0; j < q->k; j++)
			add_proc(p, q->p[j], q->n[j], q->w[j]);
	}
	if (!r->header_printed) {
		r->header_printed = 1;
		fprintf(rep_out(r), "%-8s %-24s %8s %9s %9s  %s\n", "", "NAME",
		        "TIME", "PEAK", "RSS", "PROCESSES");
	}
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
	fflush(rep_out(r));
	return p->s == ROW_FAIL;
}

int
mkd_report_realtime(struct mkd_report *r, uint64_t t0)
{
	uint64_t tot = 0;
	char mm[32], tp[32], el[32];
	FILE *out = rep_out(r);
	int i;

	for (i = 0; i < r->nseen; i++)
		tot += r->seen_rss[i];
	snprintf(el, sizeof(el), "%llu ms",
	         (unsigned long long)(mkd_now_ms() - t0));
	megabytes(r->peak, tp, sizeof(tp));
	megabytes(tot, mm, sizeof(mm));
	fprintf(out, "%-8s %-24s %8s %9s %9s\n", "", "realtime", el, tp, mm);
	fflush(out);
	mkd_report_free(r);
	return 0;
}
