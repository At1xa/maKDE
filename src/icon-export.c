/* Fast multi-threaded KDE icon and symbolic tray exporter. */
#define _POSIX_C_SOURCE 200809L
#include <ImageIO/ImageIO.h>
#include <cairo.h>
#include <ctype.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "asset-path.h"
#include "icon-theme.h"
#include "image.h"
#include "kde-core.h"
#include "kde-svg.h"
#include "util.h"
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define ER(e, ...) (snprintf((e), 512, __VA_ARGS__), 0)
#define EQ(a, b) (!strcmp((a), (b)))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define USE(f, r) (fputs(usg, (f)), exit(r))
#define CT(c)  \
        if (c) \
        continue
#define RV(c, v) \
        if (c)   \
        return (v)
struct work {
	struct vec *its, *pch;
	const struct icon_theme_store *st;
	const char *id, *css, *od;
	int hsc, *res, *fl;
	char (*er)[512];
};
char *argv0 = "icon-export";
static const char usg[] =
	"usage: icon-export tray|icons [--plasma DIR] [--fallback-plasma DIR]"
	"... --icons DIR [--fallback-icons DIR]... [--table TSV] "
	"[--colors PATH] [--scheme-colors PATH] [--accent SPEC] --out DIR "
	"[CATEGORY/NAME...]\n";
static const char *
bn(const char *p, char *b)
{
	const char *s;
	RV(!p || !*p, "unknown");
	snprintf(b, PATH_MAX, "%s", p);
	mkd_strip_slashes(b);
	return (s = strrchr(b, '/')) && s[1] ? s + 1 : b;
}
static int
rsize(const char *s, const char *d, int z, int ex, struct kde_svg **g,
      char *ls, const char *css, char *er)
{
	size_t n = strlen(s);
	CGImageRef im, sc;
	CGContextRef cx;
	int ok;
	if (!ex && n >= 4 && EQ(s + n - 4, ".png")) {
		RV(!(im = mkd_image_load(s)), ER(er, "decode %s", s));
		if (CGImageGetWidth(im) == (size_t)z &&
		    CGImageGetHeight(im) == (size_t)z) {
			CGImageRelease(im);
			ex = 1;
		} else {
			cx = mkd_bitmap_ctx((size_t)z, (size_t)z, 0, 0);
			RV(!cx, (CGImageRelease(im), ER(er, "ctx failed")));
			CGContextSetInterpolationQuality(cx, 3);
			CGContextDrawImage(cx, CGRectMake(0, 0, z, z), im);
			CGImageRelease(im);
			sc = CGBitmapContextCreateImage(cx);
			CGContextRelease(cx);
			RV(!sc, ER(er, "scale failed"));
			ok = !mkd_image_write_png(sc, d);
			CGImageRelease(sc);
			return ok ? 1 : ER(er, "write %s", d);
		}
	}
	RV(ex, mkd_copy_file(s, d, 0644) < 0 ? ER(er, "copy %s", s) : 1);
	if (!*g || (ls && !EQ(ls, s))) {
		kde_svg_close(*g);
		RV(!(*g = kde_svg_open_icon(s, css)), ER(er, "open %s", s));
		I(ls, snprintf(ls, PATH_MAX, "%s", s));
	}
	return kde_svg_render_doc_png(*g, z, d, er, 512);
}
struct tray_grp {
	const char *path;
	size_t *idx;
	size_t n, cap;
};
struct tray_work {
	struct work *w;
	struct tray_grp *grps;
	size_t *rem;
};
static void
tray_svg_w(void *raw, size_t gi)
{
	static const int sz[2] = { 22, 44 };
	struct tray_work *tw = raw;
	struct work *w = tw->w;
	struct tray_grp *gr = &tw->grps[gi];
	struct kde_svg *g;
	char dir[PATH_MAX], id[160], dst[PATH_MAX];
	struct kde_rect b, t;
	double s, f, bw, bh;
	const char *nm, *ei;
	size_t k, x;
	int i, ok;

	if (!(g = kde_svg_open_css(gr->path, w->css)))
		return;
	for (k = 0; k < gr->n; k++) {
		x = gr->idx[k];
		nm = w->its->v[x];
		SN(id, "22-22-%s", nm);
		ei = 0;
		if (kde_svg_has(g, id) && kde_svg_bounds(g, id, &b) &&
		    b.w > 0 && b.h > 0)
			ei = id;
		else if (kde_svg_has(g, nm) && kde_svg_bounds(g, nm, &b) &&
		         b.w > 0 && b.h > 0)
			ei = nm;
		if (!ei)
			continue;
		SN(dir, "%s/%s", w->od, nm);
		for (ok = 1, i = 0; i < 2 && ok; i++) {
			s = sz[i];
			f = fmin(s / b.w, s / b.h);
			bw = b.w * f;
			bh = b.h * f;
			t = (struct kde_rect){ (s - bw) / 2, (s - bh) / 2, bw,
			                       bh };
			SN(dst, "%s/%d.png", dir, sz[i]);
			ok = kde_svg_render_png_bounds(g, ei, b, sz[i], sz[i],
			                               dst, 0, &t);
		}
		if (ok)
			w->res[x] = 1;
	}
	kde_svg_close(g);
}
static void
tray_sym_w(void *raw, size_t ri)
{
	static const int sz[2] = { 22, 44 };
	struct tray_work *tw = raw;
	struct work *w = tw->w;
	size_t x = tw->rem[ri];
	const char *nm = w->its->v[x];
	char dir[PATH_MAX], id[160], p[PATH_MAX], dst[PATH_MAX];
	struct kde_svg *g = 0;
	int i, ok;

	SN(dir, "%s/%s", w->od, nm);
	SN(id, "%s-symbolic", nm);
	if (!icon_theme_lookup(w->st, id, 22, 1, p, PATH_MAX)) {
		snprintf(w->er[x], 512, "missing %s in %s", id, w->id);
		return;
	}
	for (ok = 1, i = 0; i < 2 && ok; i++) {
		SN(dst, "%s/%d.png", dir, sz[i]);
		ok = rsize(p, dst, sz[i], 0, &g, 0, w->css, w->er[x]);
	}
	kde_svg_close(g);
	w->res[x] = ok;
}
static void
run_tray(struct work *w)
{
	size_t n = w->its->n, x, pi, gi, ng, nrem, *pos, *rem;
	struct vec *cands = ecalloc(n, sizeof(*cands));
	struct tray_grp *grps = ecalloc(n, sizeof(*grps));
	struct tray_work tw;
	const char *nm, *da, *cd[2], *pv, *p;
	char seg[128], path[PATH_MAX];
	int nc, ci, dl;
	dispatch_queue_t q = dispatch_get_global_queue(25, 0);

	pos = ecalloc(n, sizeof(*pos));
	rem = ecalloc(n, sizeof(*rem));
	for (x = 0; x < n; x++) {
		nm = w->its->v[x];
		da = strchr(nm, '-');
		dl = da && da - nm < 128 ? (int)(da - nm) : 127;
		SN(seg, "%.*s", dl, nm);
		nc = 1;
		cd[0] = seg;
		I(!EQ(seg, nm), cd[nc++] = nm);
		for (pi = 0; pi < w->pch->n; pi++) {
			CT(!(pv = w->pch->v[pi]) || !*pv);
			for (ci = 0; ci < nc * 2; ci++) {
				SN(path, "%s/icons/%s.%s", pv, cd[ci / 2],
				   ci & 1 ? "svg" : "svgz");
				if (mkd_file_exists(path))
					vpush(&cands[x], path);
			}
		}
	}
	tw.w = w;
	tw.grps = grps;
	tw.rem = rem;
	for (;;) {
		ng = 0;
		for (x = 0; x < n; x++) {
			if (w->res[x] || pos[x] >= cands[x].n)
				continue;
			p = cands[x].v[pos[x]++];
			for (gi = 0; gi < ng && !EQ(grps[gi].path, p); gi++)
				;
			if (gi == ng) {
				grps[ng].path = p;
				grps[ng].n = 0;
				ng++;
			}
			if (grps[gi].n == grps[gi].cap) {
				grps[gi].cap =
					grps[gi].cap ? grps[gi].cap * 2 : 8;
				grps[gi].idx = erealloc(
					grps[gi].idx,
					grps[gi].cap * sizeof(*grps[gi].idx));
			}
			grps[gi].idx[grps[gi].n++] = x;
		}
		if (!ng)
			break;
		dispatch_apply_f(ng, q, &tw, tray_svg_w);
	}
	for (nrem = 0, x = 0; x < n; x++)
		if (!w->res[x])
			rem[nrem++] = x;
	if (nrem)
		dispatch_apply_f(nrem, q, &tw, tray_sym_w);
	for (x = 0; x < n; x++) {
		vfree(&cands[x]);
		free(grps[x].idx);
	}
	free(cands);
	free(grps);
	free(pos);
	free(rem);
}
static void
icons_w(void *raw, size_t x)
{
	static const int szs[9] = { 16, 22, 32, 48, 64, 128, 256, 512, 1024 };
	struct work *w = raw;
	const char *it = w->its->v[x], *sl = strchr(it, '/');
	char cat[256], nm[256], dir[PATH_MAX], src[PATH_MAX], sub[2][PATH_MAX],
		dst[PATH_MAX], ls[PATH_MAX] = "";
	struct kde_svg *g = 0;
	int i, j, z, ex0, ok;
	SN(cat, "%.*s", sl ? (int)(sl - it) : 0, it);
	SN(nm, "%s", sl ? sl + 1 : it);
	SN(dir, "%s/%s", w->od, it);
	for (i = 0; i < 9; i++) {
		z = szs[i];
		ex0 = ok = 0;
		if (w->hsc) {
			SN(src, "%s/%dx%d/%s/%s.png", w->id, z, z, cat, nm);
			if (!(ok = ex0 = mkd_file_exists(src))) {
				sub[0][0] = 0;
				I(z <= 64,
				  SN(sub[0], "%s/scalable/%s/small/%dx%d",
				     w->id, cat, z, z));
				I(z >= 128, SN(sub[0], "%s/scalable/%s/hidef",
				               w->id, cat));
				SN(sub[1], "%s/scalable/%s", w->id, cat);
				for (j = 0; j < 4 && !ok; j++)
					I(sub[j / 2][0],
					  (SN(src, "%s/%s.%s", sub[j / 2], nm,
					      j & 1 ? "svg" : "svgz"),
					   ok = mkd_file_exists(src)));
			}
		}
		CT(!ok && !icon_theme_lookup(w->st, nm, z, 1, src, PATH_MAX));
		SN(dst, "%s/%d.png", dir, z);
		rsize(src, dst, z, ex0, &g, ls, w->css, w->er[x]) ?
			(void)w->res[x]++ :
			(void)(w->fl[x] = 1, i = 9);
	}
	kde_svg_close(g);
}
int
main(int argc, char **argv)
{
	static const char fx_s[] =
		"audio-volume-high audio-volume-medium audio-volume-low "
		"audio-volume-muted network-wireless-connected-00 "
		"network-wireless-connected-25 network-wireless-connected-50 "
		"network-wireless-connected-75 network-wireless-connected-100 "
		"network-wireless-disconnected network-wireless-off "
		"network-bluetooth network-bluetooth-activated "
		"network-bluetooth-inactive battery-missing "
		"media-playback-playing media-playback-paused input-keyboard "
		"arrow-down arrow-up input-keyboard-virtual-on "
		"kdeconnect-tray brightness-high audio-headphones "
		"audio-input-microphone juk preferences-desktop-display "
		"user-desktop user-identity";
	static const char *const ev[4] = { "MKD_DATA_DIR", "MKD_DATA_DIR",
	                                   "MKD_VENDOR_DIR", "MKD_ROOT" };
	static const char *const sf[4] = { "/kde/icons", "/icons", "",
	                                   "/vendor" };
	static const char *const lc[4] = { "COPYING.LIB", "COPYING",
	                                   "COPYING-ICONS", "LICENSE" };
	static const char *const fl[6] = { "--icons",         "--colors",
	                                   "--scheme-colors", "--accent",
	                                   "--table",         "--out" };
	const char *md = 0, *id = 0, *od = 0, *co = 0, *sc = 0, *ac = 0;
	const char *tb = 0, *es, *pc, *p0, *fb[8], *pn[9] = { 0 }, **ds[6];
	int nf = 0, np = 1, i, j, rc = 0, tr, pos, tot = 0;
	char *pb = 0, *css, *a, *tx, *q, *nl, *t1, *t2, *e;
	char ib[PATH_MAX], bu[PATH_MAX], stx[512], ctx[256];
	struct icon_theme_store *st;
	struct kde_rgb rgb, tc, bg, hi;
	struct vec its = { 0 }, pch = { 0 }, ch = { 0 };
	struct work w;
	size_t k;
	ds[0] = &id;
	ds[1] = &co;
	ds[2] = &sc;
	ds[3] = &ac;
	ds[4] = &tb;
	ds[5] = &od;
	for (i = 1; i < argc; i++) {
		a = argv[i];
		I(EQ(a, "-h") || EQ(a, "--help"), USE(stdout, 0));
		CT(!md && (EQ(a, "tray") || EQ(a, "icons")) && (md = a));
		CT(EQ(a, "--plasma") && i + 1 < argc && (pn[0] = argv[++i]));
		CT(EQ(a, "--fallback-plasma") && i + 1 < argc &&
		   (pn[np < 9 ? np++ : 8] = argv[++i]));
		CT(EQ(a, "--fallback-icons") && i + 1 < argc &&
		   (fb[nf < 8 ? nf++ : 7] = argv[++i]));
		for (j = 0; j < 6 && !EQ(a, fl[j]); j++)
			;
		if (j < 6 && i + 1 < argc)
			*ds[j] = argv[++i];
		else if (*a == '-')
			die("unknown option: %s", a);
		else
			vpush(&its, a);
	}
	tr = md && EQ(md, "tray");
	I(!md || !id || !*id || !od || !*od || (tr && its.n), USE(stderr, 2));
	I(ac && *ac && !kde_parse_color(ac, &rgb),
	  die("invalid accent: %s", ac));
	for (i = 0; i < np; i++) {
		CT(!pn[i] || !*pn[i]);
		kde_theme_chain(pn[i], 0, &ch);
		I(!ch.n, vpush(&ch, pn[i]));
		for (k = 0; k < ch.n; k++)
			mkd_vec_add_unique(&pch, ch.v[k]);
		vfree(&ch);
	}
	es = getenv("MKD_COLOR_SCHEME");
	j = (sc && *sc) || (es && *es);
	pc = co && *co ? co : (pb = kde_pick_theme_colors(&pch, j));
	css = kde_stylesheet(pc, sc, ac, 0, 0);
	pos = its.n > 0;
	if (tr) {
		for (tx = q = copy_string(fx_s); *q;
		     q = nl ? nl + 1 : q + strlen(q)) {
			I((nl = strchr(q, ' ')), *nl = 0);
			vpush(&its, q);
		}
		for (free(tx), i = 0; i <= 100; i += 10) {
			vpushf(&its, "battery-%03d", i);
			vpushf(&its, "battery-%03d-charging", i);
		}
		mkd_remove_tree(od, 0);
	} else if (!pos) {
		I(!tb || !*tb, USE(stderr, 2));
		I(!(tx = read_text(tb)), die("open %s", tb));
		for (q = tx; *q; q = nl) {
			nl = q + strcspn(q, "\r\n");
			I(*nl, *nl++ = 0);
			CT(!*q || *q == '#' || !(t1 = strchr(q, '\t')) ||
			   !(t2 = strchr(t1 + 1, '\t')));
			for (t2++, e = t2 + strcspn(t2, "\t");
			     e > t2 && isspace((unsigned char)e[-1]); e--)
				;
			CT((*e = 0, !*t2));
			EQ(t2, "auto") ?
				(mkd_vec_add_unique(
					 &its, "devices/computer-laptop"),
				 mkd_vec_add_unique(&its,
				                     "devices/computer")) :
				mkd_vec_add_unique(&its, t2);
		}
		free(tx);
		I(its.n > 1,
		  qsort(its.v, its.n, sizeof(*its.v), mkd_name_cmp));
	}
	I(!its.n, die("no icons requested"));
	st = icon_theme_new();
	I(strchr(id, '/'), icon_theme_add(st, id, 1));
	for (i = 0; i < nf; i++) {
		SN(ib, "%s/index.theme", fb[i]);
		icon_theme_add(st, fb[i], mkd_file_exists(ib));
	}
	for (i = 0; i < 4; i++)
		I((es = getenv(ev[i])) && *es,
		  (SN(ib, "%s%s", es, sf[i]), icon_theme_add(st, ib, 0)));
	for (k = 0; (j = mkd_kde_search_dir(k, bu, PATH_MAX)) >= 0; k++)
		I(j, (SN(ib, "%s/icons", bu), icon_theme_add(st, ib, 0)));
	I(!icon_theme_load(st, id), die("icon theme not found: %s", id));
	for (i = 0; i < nf; i++)
		icon_theme_load(st, fb[i]);
	icon_theme_finish(st, 1);
	mkdir_p(od);
	for (k = 0; k < its.n; k++) {
		SN(ib, "%s/%s", od, its.v[k]);
		I(!tr, mkd_remove_tree(ib, 0));
		mkdir_p(ib);
	}
	SN(ib, "%s/scalable", id);
	w.its = &its;
	w.pch = &pch;
	w.st = st;
	w.id = id;
	w.css = css;
	w.od = od;
	w.hsc = mkd_dir_exists(ib);
	w.res = ecalloc(its.n, 4);
	w.fl = ecalloc(its.n, 4);
	w.er = ecalloc(its.n, 512);
	kde_svg_init_threads();
	if (tr)
		run_tray(&w);
	else
		dispatch_apply_f(its.n, dispatch_get_global_queue(25, 0), &w,
		                 icons_w);
	icon_theme_free(st);
	for (k = 0; k < its.n; k++) {
		if (tr) {
			I(!w.res[k], (fprintf(stderr, "icon-export: %s\n",
			                      *w.er[k] ? w.er[k] : its.v[k]),
			              rc = 1));
			continue;
		}
		I(w.fl[k],
		  (fprintf(stderr, "icon-export: %s: %s\n", its.v[k], w.er[k]),
		   rc = 1));
		!w.res[k] ? (SN(ib, "%s/%s", od, its.v[k]), rmdir(ib),
		             fprintf(stderr, "missing icon: %s\n", its.v[k]),
		             (void)(rc |= pos)) :
			    (void)(tot += w.res[k]);
	}
	free(w.res);
	free(w.fl);
	free(w.er);
	if (tr && rc)
		goto done;
	if (tr) {
		p0 = pch.n && pch.v[0] && *pch.v[0] ? bn(pch.v[0], bu) :
		                                      "default";
		kde_resolve_tray_colors(pc, sc, ac, &tc, &bg, &hi);
		SN(ctx,
		   "text=%d,%d,%d\nbackground=%d,%d,%d\nhighlight=%d,%d,%d\n",
		   tc.r, tc.g, tc.b, bg.r, bg.g, bg.b, hi.r, hi.g, hi.b);
		I((SN(ib, "%s/colors", od), mkd_write_text(ib, ctx) < 0),
		  die("write %s:", ib));
		SN(stx,
		   "Symbolic tray icons from KDE icon theme %s, coloured with "
		   "%s (#%02x%02x%02x).\n",
		   bn(id, ib), p0, tc.r & 255, tc.g & 255, tc.b & 255);
		printf("%zu icons in %s (text #%02x%02x%02x)\n", its.n, od,
		       tc.r & 255, tc.g & 255, tc.b & 255);
	} else {
		rc |= !pos && !tot;
		SN(stx, "Icons from KDE icon theme %s; see COPYING.\n",
		   bn(id, ib));
		printf("Exported %zu icons (%d PNGs) into %s.\n", its.n, tot,
		       od);
	}
	for (SN(bu, "%s/COPYING", od), i = 0; i < 4; i++)
		I((SN(ib, "%s/%s", id, lc[i]), mkd_file_exists(ib)),
		  (mkd_copy_file(ib, bu, 0644), i = 4));
	I((SN(ib, "%s/SOURCE.txt", od), mkd_write_text(ib, stx) < 0),
	  die("write %s:", ib));
done:
	return free(css), free(pb), vfree(&pch), vfree(&its), rc;
}
