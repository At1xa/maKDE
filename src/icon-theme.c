/* Freedesktop Icon Theme Specification (0.13) loader and lookup. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "icon-theme.h"
#include "kde-core.h"
#include "util.h"
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define EQ(a, b) (!strcmp((a), (b)))
#define IT struct icon_theme_store
struct idir {
	char *p;
	int v[5], ty, opt;
	_Atomic int scanned;
	struct vec files;
};
struct itheme {
	char *rt;
	struct idir *d;
	int n, cap;
};
struct icon_theme_store {
	pthread_mutex_t lock;
	struct vec b;
	struct itheme t[32];
	int n, use_opt;
	char *inh;
	const char *lg;
	struct idir *ld;
};
IT *
icon_theme_new(void)
{
	IT *st = ecalloc(1, sizeof(IT));
	pthread_mutex_init(&st->lock, NULL);
	return st;
}
void
icon_theme_free(IT *st)
{
	int i, j;
	if (!st)
		return;
	for (i = 0; i < st->n; i++) {
		for (j = 0; j < st->t[i].n; j++) {
			free(st->t[i].d[j].p);
			vfree(&st->t[i].d[j].files);
		}
		free(st->t[i].d);
		free(st->t[i].rt);
	}
	vfree(&st->b);
	pthread_mutex_destroy(&st->lock);
	free(st);
}
void
icon_theme_set_optional(IT *st, int enable)
{
	if (st)
		st->use_opt = enable != 0;
}
void
icon_theme_add(IT *st, const char *dir, int par)
{
	char *c, *s;
	if (!dir || !*dir)
		return;
	c = copy_string(dir);
	mkd_strip_slashes(c);
	if ((!par || ((s = strrchr(c, '/')) && s > c && (*s = 0, 1))) &&
	    mkd_dir_exists(c))
		mkd_vec_add_unique(&st->b, c);
	free(c);
}
static int
has_ld(const IT *st, const char *v, int base)
{
	int i;
	const char *s, *sl;
	for (i = 0; i < st->n; i++) {
		s = st->t[i].rt;
		if (EQ((base && (sl = strrchr(s, '/'))) ? sl + 1 : s, v))
			return 1;
	}
	return 0;
}
static int
parse_cb(const char *g, const char *k, const char *v, void *raw)
{
	static const char *const ks[5] = { "Size", "Scale", "MinSize",
	                                   "MaxSize", "Threshold" };
	IT *st = raw;
	struct itheme *t = &st->t[st->n - 1];
	const char *p, *cm, *s;
	size_t n, l;
	int i;
	if (!EQ(g, "Icon Theme")) {
		if (st->lg != g) {
			st->lg = g;
			st->ld = 0;
			for (i = 0; i < t->n && !st->ld; i++)
				if (EQ(t->d[i].p, g))
					st->ld = &t->d[i];
		}
		if (!st->ld)
			return 0;
		for (i = 0; i < 5; i++)
			if (EQ(k, ks[i])) {
				st->ld->v[i] = atoi(v);
				return 0;
			}
		if (EQ(k, "Type"))
			st->ld->ty =
				EQ(v, "Scalable") ? 1 : !EQ(v, "Fixed") * 2;
		return 0;
	}
	if (EQ(k, "Inherits")) {
		free(st->inh);
		st->inh = copy_string(v);
		return 0;
	}
	if (!EQ(k, "Directories") && !EQ(k, "ScaledDirectories") &&
	    !(st->use_opt && EQ(k, "X-KDE-OptionalDirectories")))
		return 0;
	for (p = v; p && *p; p = cm ? cm + 1 : 0) {
		l = (cm = strchr(p, ',')) ? (size_t)(cm - p) : strlen(p);
		if (!(n = mkd_trim_span(p, l, &s)))
			continue;
		if (t->n >= t->cap) {
			t->cap = t->cap ? t->cap * 2 : 64;
			t->d = erealloc(t->d, (size_t)t->cap * sizeof(*t->d));
		}
		memset(&t->d[t->n], 0, sizeof(t->d[0]));
		t->d[t->n].p = pathf("%.*s", (int)n, s);
		t->d[t->n].v[1] = 1;
		t->d[t->n].v[4] = 2;
		t->d[t->n].ty = 2;
		t->d[t->n].opt =
			EQ(k, "X-KDE-OptionalDirectories") ||
			(st->use_opt &&
			 !strncmp(t->d[t->n].p, "simbolicActions/", 16));
		t->n++;
	}
	return 0;
}
int
icon_theme_load(IT *st, const char *nm)
{
	char r[PATH_MAX], p[PATH_MAX], *tx = 0, *inh;
	const char *q, *cm, *s;
	size_t n, l;
	int i;
	if (!nm || !*nm || st->n >= 32)
		return 0;
	for (i = -1; i < (int)st->b.n && !tx; i++) {
		if (i < 0 && !strchr(nm, '/'))
			continue;
		SN(r, "%s%s%s", i < 0 ? "" : st->b.v[i], i < 0 ? "" : "/", nm);
		mkd_strip_slashes(r);
		if (has_ld(st, r, 0))
			return 1;
		SN(p, "%s/index.theme", r);
		tx = read_text(p);
	}
	if (!tx)
		return 0;
	st->t[st->n++] = (struct itheme){ copy_string(r), 0, 0, 0 };
	st->inh = 0;
	st->lg = 0;
	st->ld = 0;
	kde_ini_walk(tx, parse_cb, st);
	free(tx);
	inh = st->inh;
	st->inh = 0;
	for (q = inh; q && *q; q = cm ? cm + 1 : 0) {
		l = (cm = strchr(q, ',')) ? (size_t)(cm - q) : strlen(q);
		if ((n = mkd_trim_span(q, l, &s))) {
			SN(p, "%.*s", (int)n, s);
			icon_theme_load(st, p);
		}
	}
	free(inh);
	return 1;
}
void
icon_theme_finish(IT *st, int oxy)
{
	if (!has_ld(st, "hicolor", 1))
		icon_theme_load(st, "hicolor");
	if (!has_ld(st, "oxygen", 1) &&
	    (!oxy || !has_ld(st, "oxygen-icons", 1)) &&
	    !icon_theme_load(st, "oxygen") && oxy)
		icon_theme_load(st, "oxygen-icons");
	if (st->use_opt && oxy && !has_ld(st, "oxygen-icons", 1))
		icon_theme_load(st, "oxygen-icons");
}
static void
ensure_dir_scanned(IT *st, const char *rt, struct idir *d)
{
	char dp[PATH_MAX];
	struct vec tmp = { 0 };
	DIR *dir;
	struct dirent *de;
	if (atomic_load_explicit(&d->scanned, memory_order_acquire))
		return;
	SN(dp, "%s/%s", rt, d->p);
	dir = opendir(dp);
	if (dir) {
		while ((de = readdir(dir))) {
			const char *nm = de->d_name;
			if (nm[0] == '.')
				continue;
			if (mkd_ends(nm, ".png", 0) ||
			    mkd_ends(nm, ".svg", 0) ||
			    mkd_ends(nm, ".svgz", 0))
				vpush(&tmp, nm);
		}
		closedir(dir);
		if (tmp.n > 1)
			qsort(tmp.v, tmp.n, sizeof(*tmp.v), mkd_name_cmp);
	}
	pthread_mutex_lock(&st->lock);
	if (!atomic_load_explicit(&d->scanned, memory_order_relaxed)) {
		d->files = tmp;
		atomic_store_explicit(&d->scanned, 1, memory_order_release);
		pthread_mutex_unlock(&st->lock);
		return;
	}
	pthread_mutex_unlock(&st->lock);
	vfree(&tmp);
}
static int
dir_has_file(const struct idir *d, const char *fname)
{
	const char *key = fname;
	if (!d->files.n)
		return 0;
	return bsearch(&key, d->files.v, d->files.n, sizeof(*d->files.v),
	               mkd_name_cmp) != NULL;
}
int
icon_theme_lookup(const IT *st, const char *in, int sz, int sc, char *out,
                  size_t cap)
{
	static const char *const ex[3] = { "png", "svg", "svgz" };
	char nm[512], reg[512], wt[600], fn[620], p[PATH_MAX], *da;
	const struct itheme *t;
	struct idir *d;
	size_t n = strlen(in);
	int sym = n > 9 && EQ(in + n - 9, "-symbolic"), ps, i, j, e;
	int w = sz * sc, best, th, lo, hi, ok, dist;
	SN(reg, "%.*s", (int)(sym ? n - 9 : n), in);
	/* ps=0: -symbolic across regular dirs; ps=1: symbolic optional SVG
	 * dirs (Oxygen simbolicActions); ps=2: plain icon fallback. */
	for (ps = sym ? 0 : 2; ps < 3; ps++) {
		if (ps == 1 && !st->use_opt)
			continue;
		SN(nm, "%s", reg);
		do {
			SN(wt, "%s%s", nm, ps == 0 ? "-symbolic" : "");
			for (i = 0; i < st->n; i++) {
				t = &st->t[i];
				best = INT_MAX;
				for (j = 0; j < t->n; j++) {
					const int *v = (d = &t->d[j])->v;
					if (ps == 1 && !d->opt)
						continue;
					if (ps != 1 && d->opt)
						continue;
					th = d->ty == 2 ? v[4] : 0;
					lo = d->ty == 1 && v[2] ? v[2] :
					                          v[0] - th;
					hi = d->ty == 1 && v[3] ? v[3] :
					                          v[0] + th;
					ok = v[1] == sc && sz >= lo &&
					     sz <= hi;
					lo *= v[1];
					hi *= v[1];
					dist = w < lo ? lo - w :
					       w > hi ? w - hi :
					                0;
					if (!ok && dist >= best)
						continue;
					ensure_dir_scanned((IT *)st, t->rt, d);
					if (!d->files.n)
						continue;
					for (e = (ps == 1 ? 1 : 0); e < 3;
					     e++) {
						SN(fn, "%s.%s", wt, ex[e]);
						if (!dir_has_file(d, fn))
							continue;
						SN(p, "%s/%s/%s", t->rt, d->p,
						   fn);
						if (access(p, R_OK))
							continue;
						snprintf(out, cap, "%s", p);
						if (ok)
							return 1;
						best = dist;
						break;
					}
				}
				if (best != INT_MAX)
					return 1;
			}
		} while ((da = strrchr(nm, '-')) && (*da = 0, 1));
	}
	return 0;
}
