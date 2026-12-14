/* Freedesktop Icon Theme Specification (0.13) loader and lookup. */
#define _POSIX_C_SOURCE 200809L
#include <limits.h>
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
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define IT struct icon_theme_store
#define R0(c)  \
        if (c) \
        return 0
#define CT(c)  \
        if (c) \
        continue
struct idir {
	char *p;
	int v[5], ty;
};
struct itheme {
	char *rt;
	struct idir *d;
	int n, cap;
};
struct icon_theme_store {
	struct vec b;
	struct itheme t[32];
	int n;
	char *inh;
	const char *lg;
	struct idir *ld;
};
IT *
icon_theme_new(void)
{
	return ecalloc(1, sizeof(IT));
}
void
icon_theme_free(IT *st)
{
	int i, j;
	if (!st)
		return;
	for (i = 0; i < st->n; i++) {
		for (j = 0; j < st->t[i].n; j++)
			free(st->t[i].d[j].p);
		free(st->t[i].d);
		free(st->t[i].rt);
	}
	vfree(&st->b);
	free(st);
}
void
icon_theme_add(IT *st, const char *dir, int par)
{
	char *c, *s;
	if (!dir || !*dir)
		return;
	c = copy_string(dir);
	mak4_strip_slashes(c);
	I((!par || ((s = strrchr(c, '/')) && s > c && (*s = 0, 1))) &&
	          mak4_dir_exists(c),
	  mak4_vec_add_unique(&st->b, c));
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
		if (st->lg != g)
			for (st->lg = g, st->ld = 0, i = 0;
			     i < t->n && !st->ld; i++)
				I(EQ(t->d[i].p, g), st->ld = &t->d[i]);
		R0(!st->ld);
		for (i = 0; i < 5; i++)
			if (EQ(k, ks[i])) {
				st->ld->v[i] = atoi(v);
				return 0;
			}
		I(EQ(k, "Type"),
		  st->ld->ty = EQ(v, "Scalable") ? 1 : !EQ(v, "Fixed") * 2);
		return 0;
	}
	if (EQ(k, "Inherits")) {
		free(st->inh);
		st->inh = copy_string(v);
		return 0;
	}
	R0(!EQ(k, "Directories") && !EQ(k, "ScaledDirectories"));
	for (p = v; p && *p; p = cm ? cm + 1 : 0) {
		l = (cm = strchr(p, ',')) ? (size_t)(cm - p) : strlen(p);
		CT(!(n = mak4_trim_span(p, l, &s)));
		I(t->n >= t->cap,
		  (t->cap = t->cap ? t->cap * 2 : 64,
		   t->d = erealloc(t->d, (size_t)t->cap * sizeof(*t->d))));
		t->d[t->n++] = (struct idir){ pathf("%.*s", (int)n, s),
		                              { 0, 1, 0, 0, 2 },
		                              2 };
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
	R0(!nm || !*nm || st->n >= 32);
	for (i = -1; i < (int)st->b.n && !tx; i++) {
		CT(i < 0 && !strchr(nm, '/'));
		SN(r, "%s%s%s", i < 0 ? "" : st->b.v[i], i < 0 ? "" : "/", nm);
		mak4_strip_slashes(r);
		if (has_ld(st, r, 0))
			return 1;
		SN(p, "%s/index.theme", r);
		tx = read_text(p);
	}
	R0(!tx);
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
		I((n = mak4_trim_span(q, l, &s)),
		  (SN(p, "%.*s", (int)n, s), icon_theme_load(st, p)));
	}
	free(inh);
	return 1;
}
void
icon_theme_finish(IT *st, int oxy)
{
	I(!has_ld(st, "hicolor", 1), icon_theme_load(st, "hicolor"));
	I(!has_ld(st, "oxygen", 1) &&
	          (!oxy || !has_ld(st, "oxygen-icons", 1)) &&
	          !icon_theme_load(st, "oxygen") && oxy,
	  icon_theme_load(st, "oxygen-icons"));
}
int
icon_theme_lookup(const IT *st, const char *in, int sz, int sc, char *out,
                  size_t cap)
{
	static const char *const ex[3] = { "png", "svg", "svgz" };
	char nm[512], reg[512], wt[600], p[PATH_MAX], *da;
	const struct itheme *t;
	const struct idir *d;
	size_t n = strlen(in);
	int sym = n > 9 && EQ(in + n - 9, "-symbolic"), ps, i, j, e;
	int w = sz * sc, best, th, lo, hi, ok, dist;
	SN(reg, "%.*s", (int)(sym ? n - 9 : n), in);
	for (ps = !sym; ps < 2; ps++) {
		SN(nm, "%s", reg);
		do {
			SN(wt, "%s%s", nm, ps ? "" : "-symbolic");
			for (i = 0; i < st->n; i++) {
				t = &st->t[i];
				best = INT_MAX;
				for (j = 0; j < t->n; j++) {
					const int *v = (d = &t->d[j])->v;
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
					CT(!ok && dist >= best);
					for (e = 0; e < 3; e++) {
						SN(p, "%s/%s/%s.%s", t->rt,
						   d->p, wt, ex[e]);
						CT(access(p, R_OK));
						snprintf(out, cap, "%s", p);
						if (ok)
							return 1;
						best = dist;
						e = 3;
					}
				}
				if (best != INT_MAX)
					return 1;
			}
		} while ((da = strrchr(nm, '-')) && (*da = 0, 1));
	}
	return 0;
}
