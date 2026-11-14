/* Pure-C KDE INI, KColorScheme, theme fallback, gzip and SVG transforms. */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "asset-path.h"
#include "kde-core.h"
#include "util.h"
#define UC (unsigned char)
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define EQ(a, b) (!strcmp((a), (b)))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define RGB struct kde_rgb
#define RG(v) ((RGB){ ((v) >> 16) & 255, ((v) >> 8) & 255, (v) & 255 })
#define AF(v, ...) (SN(b, __VA_ARGS__), mkd_vec_add_unique((v), b))
#define OLEN(o, l) ((l) ? (*(l) = (o).len, (o).data) : (o).data)
#define SBFAIL(o) (mkd_sb_free(&(o)), (char *)0)
#define R0(c)  \
        if (c) \
        return 0
#define RV(c, v) \
        if (c)   \
        return (v)
#define CT(c)  \
        if (c) \
        continue
struct ks {
	RGB c[7][11], ac;
};
struct oc {
	struct ks *sc;
	unsigned char p[7][11], sn[7][11];
	int hdr, win;
};
static const char *const sets[7] = { "Window", "Selection", "Button",
                                     "View",   "Tooltip",   "Complementary",
                                     "Header" },
			 roles[] = "BackgroundNormal\0ForegroundNormal\0"
				   "ForegroundInactive\0ForegroundActive\0"
				   "ForegroundLink\0ForegroundVisited\0"
				   "ForegroundPositive\0ForegroundNeutral\0"
				   "ForegroundNegative\0DecorationHover\0"
				   "DecorationFocus\0";
static int
tag(const char *p, const char *lim, const char *m)
{
	size_t l = strlen(m);
	return (size_t)(lim - p) >= l && !memcmp(p, m, l) &&
	       (p + l == lim || (!isalnum(UC p[l]) && p[l] != '_'));
}
void
kde_ini_walk(const char *ini,
             int (*cb)(const char *, const char *, const char *, void *),
             void *ctx)
{
	char *buf, *p, *nl, *e, *eq, *rb;
	const char *g = "", *s;
	size_t l;
	if (!ini || !cb)
		return;
	for (p = buf = copy_string(ini); *p; p = nl ? nl + 1 : e) {
		nl = strpbrk(p, "\r\n"), e = nl ? nl : p + strlen(p), *e = 0;
		CT(!(l = mkd_trim_span(p, (size_t)(e - p), &s)) ||
		   *s == '#' || *s == ';');
		buf[(size_t)(s - buf) + l] = 0;
		if (*s == '[')
			I((rb = strrchr(s, ']')) && rb > s,
			  (*rb = 0, g = s + 1));
		else if ((eq = strchr(s, '='))) {
			for (rb = eq; rb > s && isspace(UC(rb[-1])); rb--)
				;
			for (*rb = 0; isspace(UC(*++eq));)
				;
			if (cb(g, s, eq, ctx))
				break;
		}
	}
	free(buf);
}
int
kde_ini_get_buf(const char *ini, const char *g, const char *k, char *o,
                size_t n)
{
	const char *p = ini, *grp = "", *nl, *s, *eq, *rb, *ke, *vs;
	size_t gl = 0, want_gl, want_kl, ll, kl, vl;
	if (!ini || !g || !k || !o || !n)
		return 0;
	want_gl = strlen(g);
	want_kl = strlen(k);
	while (*p) {
		nl = strpbrk(p, "\r\n");
		ll = nl ? (size_t)(nl - p) : strlen(p);
		if ((ll = mkd_trim_span(p, ll, &s)) && *s != '#' &&
		    *s != ';') {
			if (*s == '[') {
				rb = memchr(s, ']', ll);
				if (rb && rb > s) {
					const char *r2 = rb;
					while (r2 + 1 < s + ll &&
					       (rb = memchr(
							r2 + 1, ']',
							(size_t)(s + ll -
							         (r2 + 1)))))
						r2 = rb;
					grp = s + 1;
					gl = (size_t)(r2 - grp);
				}
			} else if (gl == want_gl &&
			           (!gl || !memcmp(grp, g, gl)) &&
			           (eq = memchr(s, '=', ll))) {
				ke = eq;
				while (ke > s && isspace(UC(ke[-1])))
					ke--;
				kl = (size_t)(ke - s);
				if (kl == want_kl && !memcmp(s, k, kl)) {
					vs = eq + 1;
					while (vs < s + ll && isspace(UC(*vs)))
						vs++;
					vl = (size_t)(s + ll - vs);
					if (vl >= n)
						vl = n - 1;
					memcpy(o, vs, vl);
					o[vl] = '\0';
					return 1;
				}
			}
		}
		p = nl ? nl + 1 : p + strlen(p);
	}
	return 0;
}
int
kde_parse_color(const char *spec, RGB *out)
{
	const char *s;
	char b[64];
	unsigned u;
	int c[4] = { 0 }, k = 0, k2 = 0, m;
	size_t n;
	R0(!spec || !(n = mkd_trim_span(spec, strlen(spec), &s)) || n >= 64);
	memcpy(b, s, n);
	b[n] = 0;
	s = b + (*b == '#');
	RV(strlen(s) == 6 && strspn(s, "0123456789abcdefABCDEF") == 6 &&
	           sscanf(s, "%6x", &u) == 1,
	   (I(out, *out = RG((int)u)), 1));
	R0(*b == '#' || !isdigit(UC * b) ||
	   strspn(b, "0123456789, \t\r\n\f\v") != n);
	m = sscanf(b, "%d , %d , %d%n , %d%n", c, c + 1, c + 2, &k, c + 3,
	           &k2);
	R0((m != 3 || (size_t)k != n) && (m != 4 || (size_t)k2 != n) ||
	   ((c[0] | c[1] | c[2] | c[3]) & ~255));
	return I(out, *out = ((RGB){ c[0], c[1], c[2] })), 1;
}
char *
kde_read_gz(const char *pa, size_t maxb, size_t *olen)
{
	gzFile f;
	struct mkd_sb b = { 0 };
	char ch[65536];
	int n, err = 0, eof;
	R0(!pa || !*pa || !(f = gzopen(pa, "rb")));
	while ((n = gzread(f, ch, sizeof(ch))) > 0 &&
	       (!maxb || b.len + (size_t)n <= maxb))
		mkd_sb_add(&b, ch, (size_t)n);
	eof = gzeof(f);
	gzerror(f, &err);
	RV(gzclose(f) != Z_OK || n || !eof || err != Z_OK, SBFAIL(b));
	I(!b.data, mkd_sb_add(&b, "", 0));
	return OLEN(b, olen);
}
char *
kde_data_dir(const char *ov)
{
	char b[1024];
	return ov && *ov                  ? copy_string(ov) :
	       mkd_kde_data_dir(b, 1024) ? copy_string(b) :
	                                    0;
}
static void
add_roots(const char *dd, const char *first, const char *sub, const char *vs,
          int pl, struct vec *r)
{
	static const char *const pk[2] = { "oxygen", "libplasma/src" };
	char d[1024], b[PATH_MAX];
	const char *vd = getenv("MKD_VENDOR_DIR"), *mr = getenv("MKD_ROOT");
	size_t i;
	int k, rc;
	mkd_vec_add_unique(r, first);
	I(dd && *dd, (AF(r, "%s/kde/%s", dd, sub), AF(r, "%s/%s", dd, sub)));
	for (i = 0; (rc = mkd_kde_search_dir(i, d, 1024)) >= 0; i++)
		I(rc, AF(r, "%s/%s", d, sub));
	for (k = 0; k <= pl; k++) {
		I(vd && *vd, AF(r, "%s/%s/%s", vd, pk[k], vs));
		I(mr && *mr, AF(r, "%s/vendor/%s/%s", mr, pk[k], vs));
		AF(r, "vendor/%s/%s", pk[k], vs);
		AF(r, "%s/%s", pk[k], vs);
	}
}
char *
kde_find_color_scheme(const char *nm, const char *dd)
{
	struct vec r = { 0 };
	char p[PATH_MAX], *res = 0;
	size_t i;
	R0(!nm || !*nm);
	RV(mkd_stat_is(nm, S_IFREG), copy_string(nm));
	add_roots(dd, 0, "color-schemes", "color-schemes", 0, &r);
	for (i = 0; i < r.n && !res; i++)
		I(SN(p, "%s/%s.colors", r.v[i], nm) &&
		          mkd_stat_is(p, S_IFREG),
		  res = copy_string(p));
	vfree(&r);
	return res;
}
char *
kde_resolve_color_path(const char *sp, const char *dd)
{
	char *p;
	return !sp || !*sp                         ? 0 :
	       (p = kde_find_color_scheme(sp, dd)) ? p :
	                                             copy_string(sp);
}
static char *
abs_dir(const char *p)
{
	char cwd[PATH_MAX], *f = *p == '/' || !getcwd(cwd, PATH_MAX) ?
	                                 copy_string(p) :
	                                 pathf("%s/%s", cwd, p);
	mkd_strip_slashes(f);
	return f;
}
static char *
res_theme(const struct vec *r, const char *nm)
{
	static const char *const su[4] = { "widgets", "solid", "colors",
	                                   "plasmarc" };
	char p[PATH_MAX], s[PATH_MAX];
	size_t i;
	int k;
	for (i = 0; i < r->n; i++) {
		CT((SN(p, "%s/%s", r->v[i], nm), !mkd_dir_exists(p)));
		for (k = 0; k < 4; k++)
			RV((SN(s, "%s/%s", p, su[k]),
			    mkd_stat_is(s, k < 2 ? S_IFDIR : S_IFREG)),
			   abs_dir(p));
	}
	return EQ(nm, "default") ? res_theme(r, "breeze") : 0;
}
static void
add_csv(struct vec *o, const char *v)
{
	const char *p, *c, *s;
	char it[PATH_MAX];
	size_t n;
	for (p = v; p && *p; p = c ? c + 1 : 0)
		I((n = mkd_trim_span(p,
		                      (c = strchr(p, ',')) ? (size_t)(c - p) :
		                                             strlen(p),
		                      &s)),
		  (SN(it, "%.*s", (int)n, s), mkd_vec_add_unique(o, it)));
}
static void
visit_ch(const char *dir, const struct vec *r, struct vec *ch)
{
	static const char *const fl[4] = { "metadata.json",
	                                   "metadata.json.cmake", "plasmarc",
	                                   "metadata.desktop" },
				 *const ik[4] = { "FallbackTheme",
				                  "FallbackImageSet",
				                  "X-Plasma-FallbackTheme",
				                  "Inherits" };
	struct vec fb = { 0 };
	char p[PATH_MAX], val[1024], *tx, *nx, *u, *d, *st, *q;
	size_t i;
	int f, j, dp, kp, wt, ia;
	if (!dir || !*dir || mkd_vec_has(ch, dir))
		return;
	for (vpush(ch, dir), f = 0; f < 4; f++) {
		CT((SN(p, "%s/%s", dir, fl[f]), !(tx = read_text(p))));
		if (f >= 2)
			for (j = 0; j < (f == 2 ? 2 : 4); j++)
				I(kde_ini_get_buf(tx,
				                  j < 2 ? "Settings" :
				                          "Desktop Entry",
				                  ik[j], val, 1024),
				  add_csv(&fb, val));
		else
			for (u = tx, dp = kp = wt = ia = 0; *u; u++) {
				*u == '{' || *u == '}' ?
					(dp += *u == '{' ? 1 : -1,
					 kp = dp < kp ? 0 : kp, wt = 0) :
				*u == '[' || *u == ']' ?
					(ia = *u == '[' ? wt : 0, wt &= ia) :
					(void)I(*u == ',' && !ia, wt = 0);
				CT(*u != '"');
				for (st = d = ++u; *u && *u != '"'; u++)
					*d++ = *u == '\\' && u[1] ? *++u : *u;
				if (!*u)
					break;
				for (*d = 0, q = u + 1; isspace(UC(*q)); q++)
					;
				*q == ':' ? (I(dp == 1 && EQ(st, "KPlugin"),
				               kp = 2),
				             wt = (dp == 1 || dp == kp) &&
				                  (EQ(st, "Inherits") ||
				                   EQ(st, "X-Plasma-"
				                          "FallbackTheme"))) :
					    (void)I(wt, (add_csv(&fb, st),
					                 wt = ia ? wt : 0));
			}
		free(tx);
	}
	for (i = 0; i < fb.n; i++) {
		nx = res_theme(r, fb.v[i]);
		visit_ch(nx, r, ch);
		free(nx);
	}
	vfree(&fb);
}
void
kde_theme_chain(const char *in, const char *dd_ov, struct vec *ch)
{
	struct vec r = { 0 };
	char *dd, *dir = 0, *par = 0, *sl, *fb;
	int i;
	if (!in || !*in || !ch)
		return;
	dd = kde_data_dir(dd_ov);
	I(mkd_dir_exists(in),
	  (dir = abs_dir(in), par = copy_string(dir),
	   I((sl = strrchr(par, '/')), *(sl == par ? par + 1 : sl) = 0)));
	add_roots(dd, par, "plasma/desktoptheme", "desktoptheme", 1, &r);
	I(!dir, dir = res_theme(&r, in));
	if (dir)
		for (visit_ch(dir, &r, ch), i = 0; i < 2; i++) {
			fb = res_theme(&r, i ? "oxygen" : "breeze");
			visit_ch(fb, &r, ch);
			free(fb);
		}
	free(par);
	free(dir);
	vfree(&r);
	free(dd);
}
char *
kde_pick_theme_colors(const struct vec *ch, int skip_fb)
{
	size_t i, n = skip_fb && ch->n ? 1 : ch->n;
	char p[PATH_MAX];
	for (i = 0; i < n; i++)
		RV((SN(p, "%s/colors", ch->v[i]), mkd_stat_is(p, S_IFREG)),
		   copy_string(p));
	return 0;
}
static int
ov_cb(const char *g, const char *k, const char *v, void *raw)
{
	struct oc *o = raw;
	const char *p;
	RGB rgb;
	int s, r;
	R0(!mkd_starts(g, "Colors:"));
	for (s = 0; s < 7 && !EQ(g + 7, sets[s]); s++)
		;
	for (p = roles, r = 0; s < 7 && *p && !EQ(k, p);
	     p += strlen(p) + 1, r++)
		;
	R0(s == 7 || !*p || o->sn[s][r]);
	I((o->sn[s][r] = 1) && kde_parse_color(v, &rgb),
	  (o->sc->c[s][r] = rgb, o->p[s][r] = 1, o->hdr |= s == 6,
	   o->win |= !s));
	return 0;
}
static void
res_scheme(const char *pcol, const char *scol, const char *acc,
           const char *dd_ov, struct ks *sc)
{
	static const unsigned wh[11] = { 0xeff0f1, 0x232629, 0x7f8c8d,
	                                 0x3daee9, 0x2980b9, 0x9b59b6,
	                                 0x27ae60, 0xf67400, 0xda4453,
	                                 0x93cee9, 0x3daee9 };
	static const uint32_t ov[13] = { 0x103daee9U, 0x11fcfcfcU, 0x12eff0f1U,
	                                 0x13fcfcfcU, 0x14fdbc4bU, 0x20fcfcfcU,
	                                 0x30ffffffU, 0x40f7f7f7U, 0x60dee0e2U,
	                                 0x502a2e32U, 0x51fcfcfcU, 0x52a1a9b1U,
	                                 0x541d99f3U };
	static const int pr[3] = { 10, 9, 3 };
	const char *es = scol && *scol ? scol : getenv("MKD_COLOR_SCHEME"),
		   *ea = acc && *acc ? acc : getenv("MKD_ACCENT_COLOR");
	char *dd = kde_data_dir(dd_ov), *fp[2] = { 0, 0 }, *ini;
	struct oc o;
	RGB a;
	int s, r, k, j;
	for (s = 0; s < 77; s++)
		sc->c[s / 11][s % 11] = RG((int)wh[s % 11]);
	for (s = 0; s < 13; s++)
		sc->c[ov[s] >> 28][(ov[s] >> 24) & 15] = RG((int)ov[s]);
	I(es && *es, fp[0] = (scol && *scol ? kde_resolve_color_path :
	                                      kde_find_color_scheme)(es, dd));
	I(pcol && *pcol, fp[1] = kde_resolve_color_path(pcol, dd));
	for (j = 0; j < 2; free(fp[j++])) {
		CT(!fp[j] || !(ini = read_text(fp[j])));
		memset(&o, 0, sizeof(o));
		o.sc = sc;
		kde_ini_walk(ini, ov_cb, &o);
		free(ini);
		for (r = 0; !j && !o.hdr && o.win && r < 11; r++) {
			sc->c[6][r] = sc->c[0][r];
			o.p[6][r] = o.p[0][r];
		}
		for (k = 0; k < 3; k++)
			for (s = 0; o.p[0][pr[k]] && s < 7; s++)
				I(s != 1 && !o.p[s][pr[k]],
				  sc->c[s][pr[k]] = sc->c[0][pr[k]]);
	}
	free(dd);
	sc->ac = sc->c[1][0];
	if (ea && *ea && kde_parse_color(ea, &a)) {
		RGB hv = { (3 * a.r + 257) / 4, (3 * a.g + 257) / 4,
		           (3 * a.b + 257) / 4 };
		for (sc->c[1][0] = sc->ac = a, s = 0; s < 7; s++)
			I(s != 1,
			  (sc->c[s][10] = sc->c[s][3] = a, sc->c[s][9] = hv));
	}
}
char *
kde_stylesheet(const char *pcol, const char *scol, const char *acc,
               const char *dd, const char *tx_ov)
{
	static const char rn[] = "Text\0Background\0Highlight\0HighlightedText"
				 "\0PositiveText\0NeutralText\0NegativeText\0"
				 "ActiveText\0InactiveText\0LinkText\0"
				 "VisitedText\0Hover\0Focus\0",
			  rr[14] = "\1\0\0\1\6\7\10\3\2\4\5\11\12";
	struct ks sc;
	RGB c;
	struct mkd_sb b = { 0 };
	const char *p;
	int i, s;
	res_scheme(pcol, scol, acc, dd, &sc);
	I(tx_ov && kde_parse_color(tx_ov, &c), sc.c[0][1] = c);
	for (s = 0; s < 7; s++) {
		CT(s == 1);
		for (p = rn, i = 0; *p; p += strlen(p) + 1, i++)
			I(!s || ((0x19fb >> i) & 1),
			  (c = sc.c[i == 2 || i == 3 ? 1 : s][(int)rr[i]],
			   mkd_sb_addf(
				   &b,
				   ".ColorScheme-%s%s{color:#%02x%02x%02x;}",
				   s ? sets[s] : "", p, c.r, c.g, c.b)));
		I(!s,
		  mkd_sb_addf(&b, ".ColorScheme-Accent{color:#%02x%02x%02x;}",
		               sc.ac.r, sc.ac.g, sc.ac.b));
	}
	return b.data;
}
void
kde_resolve_tray_colors(const char *pcol, const char *scol, const char *acc,
                        RGB *tx, RGB *bg, RGB *hi)
{
	struct ks sc;
	res_scheme(pcol, scol, acc, 0, &sc);
	I(tx, *tx = sc.c[0][1]);
	I(bg, *bg = sc.c[0][0]);
	I(hi, *hi = sc.c[1][0]);
}
static const char *
memfind(const char *hay, const char *lim, const char *ndl, size_t nlen)
{
	const char *p, *end;
	if (!nlen)
		return hay;
	if (!hay || !lim || (size_t)(lim - hay) < nlen)
		return 0;
	end = lim - nlen + 1;
	for (p = hay; p < end && (p = memchr(p, ndl[0], (size_t)(end - p)));
	     p++)
		if (nlen == 1 || !memcmp(p + 1, ndl + 1, nlen - 1))
			return p;
	return 0;
}
static const char *
find_gt(const char *p, const char *lim)
{
	char q = 0;
	for (; p < lim; p++) {
		RV(!q && *p == '>', p);
		q = q ? (*p == q ? 0 : q) : (*p == '"' || *p == '\'' ? *p : 0);
	}
	return 0;
}
const char *
kde_svg_find_attr(const char *p, const char *gt, const char *k,
                  const char **vs, const char **ve)
{
	size_t kl = strlen(k);
	const char *c, *m, *q;
	for (c = p; (m = memfind(c, gt, k, kl)) && m < gt; c = m + 1) {
		CT(m == p || !isspace(UC(m[-1])));
		for (q = m + kl; q < gt && isspace(UC(*q)); q++)
			;
		CT(q >= gt || *q++ != '=');
		for (; q < gt && isspace(UC(*q)); q++)
			;
		CT(q >= gt || (*q != '"' && *q != '\''));
		R0(!(*ve = memchr(q + 1, *q, (size_t)(gt - q - 1))));
		*vs = q + 1;
		return m;
	}
	return 0;
}
const char *
kde_svg_root_tag(const char *s, size_t len, const char **gt_out)
{
	const char *p = s, *lim = s + len, *gt, *sk, *e;
	while (p < lim && (p = memchr(p, '<', (size_t)(lim - p))))
		if ((sk = lim - p >= 4 && !memcmp(p, "<!--", 4) ? "-->" :
		          lim - p >= 2 && p[1] == '?'           ? "?>" :
		                                                  0))
			p = (e = memfind(p + 2, lim, sk, strlen(sk))) ?
			            e + strlen(sk) :
			            lim;
		else if (tag(p + 1, lim, "svg"))
			return !(gt = find_gt(p, lim)) || gt[-1] == '/' ?
			               0 :
			               (I(gt_out, *gt_out = gt), p);
		else
			p++;
	return 0;
}
char *
kde_svg_apply_css(const char *s, size_t len, const char *css, int req,
                  size_t *olen)
{
	struct mkd_sb o = { 0 };
	const char *cur = s, *lim = s + len, *p, *gt, *vs, *ve, *end, *q;
	int fd = 0;
	for (p = memfind(cur, lim, "<style", 6); p;
	     p = memfind(p + 1, lim, "<style", 6)) {
		CT(!tag(p + 1, lim, "style"));
		RV(!(gt = find_gt(p, lim)), SBFAIL(o));
		CT(!kde_svg_find_attr(p, gt, "id", &vs, &ve) ||
		   ve - vs != 20 || memcmp(vs, "current-color-scheme", 20));
		fd = 1;
		mkd_sb_add(&o, cur, (size_t)(p - cur));
		if (gt[-1] == '/') {
			mkd_sb_add(&o, p, (size_t)((gt - 1) - p));
			mkd_sb_addc(&o, '>');
			cur = (p = gt) + 1;
		} else {
			for (end = memfind(gt + 1, lim, "</style>", 8),
			    q = gt + 1;
			     end && q < end; q++)
				I(*q == '<' && q + 1 < end && isalpha(UC q[1]),
				  end = 0);
			RV(!end, SBFAIL(o));
			mkd_sb_add(&o, p, (size_t)((gt + 1) - p));
			p = (cur = end + 8) - 1;
		}
		mkd_sb_addf(&o, "%s</style>", css);
	}
	RV(!fd && req, SBFAIL(o));
	I(!fd && memfind(s, lim, "ColorScheme-", 12) &&
	          kde_svg_root_tag(s, len, &gt),
	  (mkd_sb_add(&o, s, (size_t)((gt + 1) - s)), cur = gt + 1,
	   mkd_sb_addf(&o,
	               "<style id=\"current-color-scheme\" type=\"text/css\">"
	               "%s</style>",
	               css)));
	mkd_sb_add(&o, cur, (size_t)(lim - cur));
	return OLEN(o, olen);
}
char *
kde_svg_strip_qt4(const char *s, size_t len, size_t *olen)
{
	static const char sh[] = "path\0rect\0ellipse\0circle\0polygon\0";
	struct vec ids = { 0 };
	struct mkd_sb o = { 0 };
	const char *p, *gt, *vs, *ve, *lim = s + len, *cp = s, *u, *sn;
	size_t k;
	for (p = memfind(s, lim, "<pattern", 8); p;
	     p = memfind(p + 1, lim, "<pattern", 8)) {
		CT(!tag(p + 1, lim, "pattern") || !(gt = find_gt(p, lim)));
		I(kde_svg_find_attr(p, gt, "id", &vs, &ve) && ve > vs,
		  vpushf(&ids, "url(#%.*s)", (int)(ve - vs), vs));
		p = gt;
	}
	for (p = memchr(s, '<', (size_t)(lim - s)); ids.n && p;
	     p = memchr(p + 1, '<', (size_t)(lim - (p + 1)))) {
		for (sn = sh; *sn && !tag(p + 1, lim, sn);
		     sn += strlen(sn) + 1)
			;
		CT(!*sn || !(gt = find_gt(p, lim)) || gt[-1] != '/');
		for (k = 0;
		     k < ids.n &&
		     !((u = memfind(p, gt, ids.v[k], strlen(ids.v[k]))) &&
		       u < gt);
		     k++)
			;
		I(k < ids.n,
		  (mkd_sb_add(&o, cp, (size_t)(p - cp)), cp = gt + 1));
		p = gt;
	}
	mkd_sb_add(&o, cp, (size_t)(lim - cp));
	vfree(&ids);
	return OLEN(o, olen);
}
char *
kde_svg_normalize_images(const char *s, size_t len, size_t *olen)
{
	struct mkd_sb o = { 0 };
	const char *cur = s, *lim = s + len, *p, *gt, *at, *vs, *ve, *te, *cl;
	int par, sc;
	for (p = memfind(cur, lim, "<image", 6); p;
	     p = memfind(p + 1, lim, "<image", 6)) {
		CT(!tag(p + 1, lim, "image"));
		if (!(gt = find_gt(p, lim)))
			break;
		at = kde_svg_find_attr(p, gt, "transform", &vs, &ve);
		par = !kde_svg_find_attr(p, gt, "preserveAspectRatio", &te,
		                         &cl);
		CT(!at && !par && (p = gt));
		sc = gt[-1] == '/', te = sc ? gt - 1 : gt,
		mkd_sb_add(&o, cur, (size_t)(p - cur));
		at ? (mkd_sb_addf(&o, "<g transform=\"%.*s\">", (int)(ve - vs),
		                  vs),
		      mkd_sb_add(&o, p, (size_t)(at - p)),
		      I(te > ve + 1,
		        mkd_sb_add(&o, (ve + 1), (size_t)(te - (ve + 1))))) :
		     mkd_sb_add(&o, p, (size_t)(te - p));
		I(par, mkd_sb_adds(&o, " preserveAspectRatio=\"none\""));
		mkd_sb_adds(&o, sc ? "/>" : ">");
		cur = (p = gt) + 1;
		CT(!at);
		I(!sc && (cl = memfind(gt + 1, lim, "</image>", 8)),
		  (mkd_sb_add(&o, (gt + 1), (size_t)((cl + 8) - (gt + 1))),
		   p = (cur = cl + 8) - 1));
		mkd_sb_adds(&o, "</g>");
	}
	mkd_sb_add(&o, cur, (size_t)(lim - cur));
	return OLEN(o, olen);
}
char *
kde_svg_patch_viewport(const char *xml, size_t len, struct kde_rect r,
                       struct kde_rect u, size_t *olen)
{
	static const char dp[] = "width\0height\0viewBox\0"
				 "preserveAspectRatio\0";
	struct mkd_sb o = { 0 };
	const char *p, *gt, *m, *vs, *ve, *dn;
	R0(!xml || !(p = kde_svg_root_tag(xml, len, &gt)));
	mkd_sb_add(&o, xml, (size_t)(gt - xml));
	for (dn = dp; *dn; dn += strlen(dn) + 1)
		while ((m = kde_svg_find_attr(o.data + (p - xml),
		                              o.data + o.len, dn, &vs, &ve)))
			memset(o.data + (m - o.data), ' ',
			       (size_t)(ve + 1 - m));
	mkd_sb_addf(&o,
	             " width=\"%.17g\" height=\"%.17g\" viewBox=\"%.17g %.17g "
	             "%.17g %.17g\" preserveAspectRatio=\"none\"",
	             r.w, r.h, u.x, u.y, u.w, u.h);
	mkd_sb_add(&o, gt, (size_t)((xml + len) - gt));
	return OLEN(o, olen);
}
char *
mkd_resolve_icon_table(const char *rt, const char *th,
                        const char *const *dirs, size_t nd)
{
	static const char *const sub[2] = { "config", "themes" };
	const char *env = getenv("THEME"), *b, *nm, *d;
	char dd[1024], p[PATH_MAX];
	size_t i;
	int rc, k;
	RV(env && *env, copy_string(env));
	RV(!th || !*th, rt && *rt ? pathf("%s/config/icons.tsv", rt) : 0);
	for (nm = (b = strrchr(th, '/')) && b[1] ? b + 1 : th, i = 0;
	     !i || (dirs ? i <= nd :
	                   (rc = mkd_kde_search_dir(i - 1, dd, 1024)) >= 0);
	     i++) {
		d = !i ? rt : dirs ? dirs[i - 1] : rc ? dd : 0;
		for (k = 0; d && *d && k < 2; k++)
			RV((unsigned)SN(p, "%s/%s/%s.tsv", d, sub[k], nm) <
			                   PATH_MAX &&
			           mkd_stat_is(p, S_IFREG),
			   copy_string(p));
	}
	return rt && *rt ? pathf("%s/config/icons.tsv", rt) : 0;
}
