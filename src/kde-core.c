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
#define SP(c) isspace(UC(c))
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define EQ(a, b) (!strcmp((a), (b)))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define CS copy_string
#define VA mak4_vec_add_unique
#define SB mak4_sb_add
#define SBF mak4_sb_addf
#define SBA(o, a, b) SB(&(o), (a), (size_t)((b) - (a)))
#define FA kde_svg_find_attr
#define RGB struct kde_rgb
#define RG(v) ((RGB){ ((v) >> 16) & 255, ((v) >> 8) & 255, (v) & 255 })
#define AF(v, ...) (SN(b, __VA_ARGS__), VA((v), b))
#define OLEN(o, l) ((l) ? (*(l) = (o).len, (o).data) : (o).data)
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
struct ic {
	const char *g, *k;
	char *o;
	size_t n;
	int ok;
};
struct oc {
	struct ks *sc;
	unsigned char p[7][11], sn[7][11];
	int hdr, win;
};
static const char *const sets[7] = { "Window", "Selection", "Button",
                                     "View",   "Tooltip",   "Complementary",
                                     "Header" };
static const char *const roles[11] = {
	"BackgroundNormal",   "ForegroundNormal",  "ForegroundInactive",
	"ForegroundActive",   "ForegroundLink",    "ForegroundVisited",
	"ForegroundPositive", "ForegroundNeutral", "ForegroundNegative",
	"DecorationHover",    "DecorationFocus"
};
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
	for (p = buf = CS(ini); *p; p = nl ? nl + 1 : e) {
		nl = strpbrk(p, "\r\n"), e = nl ? nl : p + strlen(p), *e = 0;
		CT(!(l = mak4_trim_span(p, (size_t)(e - p), &s)) ||
		   *s == '#' || *s == ';');
		buf[(size_t)(s - buf) + l] = 0;
		if (*s == '[')
			I((rb = strrchr(s, ']')) && rb > s,
			  (*rb = 0, g = s + 1));
		else if ((eq = strchr(s, '='))) {
			for (rb = eq; rb > s && SP(rb[-1]); rb--)
				;
			for (*rb = 0; SP(*++eq);)
				;
			if (cb(g, s, eq, ctx))
				break;
		}
	}
	free(buf);
}
static int
get_cb(const char *g, const char *k, const char *v, void *raw)
{
	struct ic *c = raw;
	R0(!EQ(g, c->g) || !EQ(k, c->k));
	return snprintf(c->o, c->n, "%s", v), c->ok = 1;
}
int
kde_ini_get_buf(const char *ini, const char *g, const char *k, char *o,
                size_t n)
{
	struct ic c = { g, k, o, n, 0 };
	return kde_ini_walk(ini, get_cb, &c), c.ok;
}
int
kde_ini_get(const char *p, const char *g, const char *k, char *o, size_t n)
{
	char *tx = read_text(p);
	int ok = tx ? kde_ini_get_buf(tx, g, k, o, n) : 0;
	return free(tx), ok;
}
int
kde_parse_color(const char *spec, RGB *out)
{
	const char *s;
	char b[64];
	unsigned u;
	int c[4] = { 0 }, k = 0, m;
	size_t n;
	R0(!spec || !(n = mak4_trim_span(spec, strlen(spec), &s)) || n >= 64);
	memcpy(b, s, n), b[n] = 0, s = b + (*b == '#');
	if (strlen(s) == 6 && strspn(s, "0123456789abcdefABCDEF") == 6 &&
	    sscanf(s, "%6x", &u) == 1)
		return I(out, *out = RG((int)u)), 1;
	R0(*b == '#' || !isdigit(UC * b) ||
	   strspn(b, "0123456789, \t\r\n\f\v") != n);
	m = sscanf(b, "%d , %d , %d , %d%n", c, c + 1, c + 2, c + 3, &k);
	I(m != 4 || (size_t)k != n,
	  m = sscanf(b, "%d , %d , %d%n", c, c + 1, c + 2, &k));
	R0(m < 3 || m > 4 || (size_t)k != n ||
	   ((c[0] | c[1] | c[2] | c[3]) & ~255));
	return I(out, *out = ((RGB){ c[0], c[1], c[2] })), 1;
}
char *
kde_read_gz(const char *pa, size_t maxb, size_t *olen)
{
	gzFile f;
	struct mak4_sb b = { 0 };
	char ch[65536];
	int n, err = 0, eof;
	R0(!pa || !*pa || !(f = gzopen(pa, "rb")));
	while ((n = gzread(f, ch, sizeof(ch))) > 0 &&
	       (!maxb || b.len + (size_t)n <= maxb))
		SB(&b, ch, (size_t)n);
	eof = gzeof(f), gzerror(f, &err);
	RV(gzclose(f) != Z_OK || n || !eof || err != Z_OK,
	   (mak4_sb_free(&b), (char *)0));
	return I(!b.data, SB(&b, "", 0)), OLEN(b, olen);
}
char *
kde_data_dir(const char *ov)
{
	char b[1024];
	return ov && *ov ? CS(ov) : mak4_kde_data_dir(b, 1024) ? CS(b) : 0;
}
static void
add_roots(const char *dd, const char *first, const char *sub, const char *vs,
          int pl, struct vec *r)
{
	static const char *const pk[2] = { "oxygen", "libplasma/src" };
	char d[1024], b[PATH_MAX];
	const char *e;
	size_t i;
	int k, rc;
	VA(r, first), I(dd && *dd, (AF(r, "%s/kde/%s", dd, sub),
	                            AF(r, "%s/%s", dd, sub)));
	for (i = 0; (rc = mak4_kde_search_dir(i, d, 1024)) >= 0; i++)
		I(rc, AF(r, "%s/%s", d, sub));
	for (k = 0; k <= pl; k++)
		I((e = getenv("MAK4_VENDOR_DIR")) && *e,
		  AF(r, "%s/%s/%s", e, pk[k], vs)),
			I((e = getenv("MAK4_ROOT")) && *e,
			  AF(r, "%s/vendor/%s/%s", e, pk[k], vs)),
			AF(r, "vendor/%s/%s", pk[k], vs),
			AF(r, "%s/%s", pk[k], vs);
}
char *
kde_find_color_scheme(const char *nm, const char *dd)
{
	struct vec r = { 0 };
	char p[PATH_MAX], *res = 0;
	size_t i;
	R0(!nm || !*nm);
	RV(mak4_stat_is(nm, S_IFREG), CS(nm));
	add_roots(dd, 0, "color-schemes", "color-schemes", 0, &r);
	for (i = 0; i < r.n && !res; i++)
		I((SN(p, "%s/%s.colors", r.v[i], nm),
		   mak4_stat_is(p, S_IFREG)),
		  res = CS(p));
	return vfree(&r), res;
}
char *
kde_resolve_color_path(const char *sp, const char *dd)
{
	char *p;
	R0(!sp || !*sp);
	return (p = kde_find_color_scheme(sp, dd)) ? p : CS(sp);
}
static char *
res_theme(const struct vec *r, const char *nm)
{
	static const char *const su[4] = { "widgets", "solid", "colors",
	                                   "plasmarc" };
	char p[PATH_MAX], s[PATH_MAX], cwd[PATH_MAX], *f;
	size_t i;
	int k;
	for (i = 0; i < r->n; i++) {
		CT((SN(p, "%s/%s", r->v[i], nm), !mak4_dir_exists(p)));
		for (k = 0; k < 4; k++)
			if (SN(s, "%s/%s", p, su[k]),
			    mak4_stat_is(s, k < 2 ? S_IFDIR : S_IFREG))
				return f = *p == '/' || !getcwd(cwd,
				                                PATH_MAX) ?
				                   CS(p) :
				                   pathf("%s/%s", cwd, p),
				       mak4_strip_slashes(f), f;
	}
	return EQ(nm, "default") ? res_theme(r, "breeze") : 0;
}
static void
add_csv(struct vec *o, const char *v)
{
	const char *p, *c, *s;
	char it[PATH_MAX];
	size_t n, l;
	for (p = v; p && *p; p = c ? c + 1 : 0)
		l = (c = strchr(p, ',')) ? (size_t)(c - p) : strlen(p),
		I((n = mak4_trim_span(p, l, &s)),
		  (SN(it, "%.*s", (int)n, s), VA(o, it)));
}
static void
visit_ch(const char *dir, const struct vec *r, struct vec *ch)
{
	static const char *const fl[4] = { "metadata.json",
	                                   "metadata.json.cmake", "plasmarc",
	                                   "metadata.desktop" };
	static const char *const ik[8] = {
		"Settings",         "FallbackTheme", "Settings",
		"FallbackImageSet", "Desktop Entry", "X-Plasma-FallbackTheme",
		"Desktop Entry",    "Inherits"
	};
	struct vec fb = { 0 };
	char p[PATH_MAX], val[1024], *tx, *nx, *u, *d, *st, *q;
	size_t i;
	int f, j, dp, kp, wt, ia;
	if (!dir || !*dir || mak4_vec_has(ch, dir))
		return;
	for (vpush(ch, dir), f = 0; f < 4; f++) {
		CT((SN(p, "%s/%s", dir, fl[f]), !(tx = read_text(p))));
		if (f >= 2)
			for (j = 0; j < (f == 2 ? 4 : 8); j += 2)
				I(kde_ini_get_buf(tx, ik[j], ik[j + 1], val,
				                  1024),
				  add_csv(&fb, val));
		else
			for (u = tx, dp = kp = wt = ia = 0; *u; u++) {
				if (*u == '{' || *u == '}')
					dp += *u == '{' ? 1 : -1,
						kp = dp < kp ? 0 : kp, wt = 0;
				else if (*u == '[' || *u == ']')
					ia = *u == '[' ? wt : 0, wt &= ia;
				else
					I(*u == ',' && !ia, wt = 0);
				CT(*u != '"');
				for (st = d = ++u; *u && *u != '"'; u++)
					*d++ = *u == '\\' && u[1] ? *++u : *u;
				if (!*u)
					break;
				for (*d = 0, q = u + 1; SP(*q); q++)
					;
				if (*q == ':')
					I(dp == 1 && EQ(st, "KPlugin"),
					  kp = 2),
						wt = (dp == 1 || dp == kp) &&
						     (EQ(st, "Inherits") ||
						      EQ(st, "X-Plasma-"
						             "FallbackTheme"));
				else
					I(wt, (add_csv(&fb, st),
					       wt = ia ? wt : 0));
			}
		free(tx);
	}
	for (i = 0; i < fb.n; i++)
		nx = res_theme(r, fb.v[i]), visit_ch(nx, r, ch), free(nx);
	vfree(&fb);
}
void
kde_theme_chain(const char *in, const char *dd_ov, struct vec *ch)
{
	struct vec r = { 0 };
	char *dd, *dir = 0, *par = 0, *sl, *fb, cwd[PATH_MAX];
	int i;
	if (!in || !*in || !ch)
		return;
	dd = kde_data_dir(dd_ov);
	if (mak4_dir_exists(in))
		dir = *in == '/' || !getcwd(cwd, PATH_MAX) ?
		              CS(in) :
		              pathf("%s/%s", cwd, in),
		mak4_strip_slashes(dir), par = CS(dir),
		I((sl = strrchr(par, '/')), *(sl == par ? par + 1 : sl) = 0);
	add_roots(dd, par, "plasma/desktoptheme", "desktoptheme", 1, &r);
	I(!dir, dir = res_theme(&r, in));
	if (dir)
		for (visit_ch(dir, &r, ch), i = 0; i < 2; i++)
			fb = res_theme(&r, i ? "oxygen" : "breeze"),
			visit_ch(fb, &r, ch), free(fb);
	free(par), free(dir), vfree(&r), free(dd);
}
char *
kde_pick_theme_colors(const struct vec *ch, int skip_fb)
{
	size_t i, n = skip_fb && ch->n ? 1 : ch->n;
	char p[PATH_MAX];
	for (i = 0; i < n; i++)
		RV((SN(p, "%s/colors", ch->v[i]), mak4_stat_is(p, S_IFREG)),
		   CS(p));
	return 0;
}
static int
ov_cb(const char *g, const char *k, const char *v, void *raw)
{
	struct oc *o = raw;
	RGB rgb;
	int s, r;
	R0(!mak4_starts(g, "Colors:"));
	for (s = 0; s < 7 && !EQ(g + 7, sets[s]); s++)
		;
	for (r = 0; s < 7 && r < 11 && !EQ(k, roles[r]); r++)
		;
	R0(s == 7 || r == 11 || o->sn[s][r]);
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
	const char *es = scol && *scol ? scol : getenv("MAK4_COLOR_SCHEME");
	const char *ea = acc && *acc ? acc : getenv("MAK4_ACCENT_COLOR");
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
		memset(&o, 0, sizeof(o)), o.sc = sc;
		kde_ini_walk(ini, ov_cb, &o), free(ini);
		for (r = 0; !j && !o.hdr && o.win && r < 11; r++)
			sc->c[6][r] = sc->c[0][r], o.p[6][r] = o.p[0][r];
		for (k = 0; k < 3; k++)
			for (s = 0; o.p[0][pr[k]] && s < 7; s++)
				I(s != 1 && !o.p[s][pr[k]],
				  sc->c[s][pr[k]] = sc->c[0][pr[k]]);
	}
	free(dd);
	if (ea && *ea && kde_parse_color(ea, &a)) {
		RGB hv = { (3 * a.r + 257) / 4, (3 * a.g + 257) / 4,
		           (3 * a.b + 257) / 4 };
		for (sc->c[1][0] = sc->ac = a, s = 0; s < 7; s++)
			I(s != 1,
			  (sc->c[s][10] = sc->c[s][3] = a, sc->c[s][9] = hv));
	} else
		sc->ac = sc->c[1][0];
}
char *
kde_stylesheet(const char *pcol, const char *scol, const char *acc,
               const char *dd, const char *tx_ov)
{
	static const char *const rn[13] = { "Text",         "Background",
	                                    "Highlight",    "HighlightedText",
	                                    "PositiveText", "NeutralText",
	                                    "NegativeText", "ActiveText",
	                                    "InactiveText", "LinkText",
	                                    "VisitedText",  "Hover",
	                                    "Focus" };
	static const char rr[14] = "\1\0\0\1\6\7\10\3\2\4\5\11\12";
	struct ks sc;
	RGB c;
	struct mak4_sb b = { 0 };
	int i, s;
	res_scheme(pcol, scol, acc, dd, &sc);
	I(tx_ov && kde_parse_color(tx_ov, &c), sc.c[0][1] = c);
	for (s = 0; s < 7; s++) {
		CT(s == 1);
		for (i = 0; i < 13; i++)
			I(!s || ((0x19fb >> i) & 1),
			  (c = sc.c[i == 2 || i == 3 ? 1 : s][(int)rr[i]],
			   SBF(&b, ".ColorScheme-%s%s{color:#%02x%02x%02x;}",
			       s ? sets[s] : "", rn[i], c.r, c.g, c.b)));
		I(!s, SBF(&b, ".ColorScheme-Accent{color:#%02x%02x%02x;}",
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
	I(tx, *tx = sc.c[0][1]), I(bg, *bg = sc.c[0][0]),
		I(hi, *hi = sc.c[1][0]);
}
static const char *
find_gt(const char *p, const char *lim)
{
	char q = 0;
	for (; p < lim; p++)
		if (q)
			q = *p == q ? 0 : q;
		else if (*p == '"' || *p == '\'')
			q = *p;
		else
			RV(*p == '>', p);
	return 0;
}
const char *
kde_svg_find_attr(const char *p, const char *gt, const char *k,
                  const char **vs, const char **ve)
{
	size_t kl = strlen(k);
	const char *c, *m, *q;
	for (c = p; (m = strstr(c, k)) && m < gt; c = m + 1) {
		CT(m == p || !SP(m[-1]));
		for (q = m + kl; q < gt && SP(*q); q++)
			;
		CT(q >= gt || *q++ != '=');
		for (; q < gt && SP(*q); q++)
			;
		CT(q >= gt || (*q != '"' && *q != '\''));
		R0(!(*ve = memchr(q + 1, *q, (size_t)(gt - q - 1))));
		return *vs = q + 1, m;
	}
	return 0;
}
const char *
kde_svg_root_tag(const char *s, size_t len, const char **gt_out)
{
	const char *p = s, *lim = s + len, *gt, *sk, *e;
	while (p < lim && (p = memchr(p, '<', (size_t)(lim - p)))) {
		sk = lim - p >= 4 && !memcmp(p, "<!--", 4) ? "-->" :
		     lim - p >= 2 && p[1] == '?'           ? "?>" :
		                                             0;
		if (sk)
			p = (e = strstr(p + 2, sk)) ? e + strlen(sk) : lim;
		else if (tag(p + 1, lim, "svg"))
			return !(gt = find_gt(p, lim)) || gt[-1] == '/' ?
			               0 :
			               (I(gt_out, *gt_out = gt), p);
		else
			p++;
	}
	return 0;
}
char *
kde_svg_apply_css(const char *s, size_t len, const char *css, int req,
                  size_t *olen)
{
	struct mak4_sb o = { 0 };
	const char *cur = s, *lim = s + len, *p, *gt, *vs, *ve, *end, *q;
	int fd = 0;
	for (p = strstr(cur, "<style"); p; p = strstr(p + 1, "<style")) {
		CT(!tag(p + 1, lim, "style"));
		RV(!(gt = find_gt(p, lim)), (mak4_sb_free(&o), (char *)0));
		CT(!FA(p, gt, "id", &vs, &ve) || ve - vs != 20 ||
		   memcmp(vs, "current-color-scheme", 20));
		fd = 1, SBA(o, cur, p);
		if (gt[-1] == '/')
			SBA(o, p, gt - 1), mak4_sb_addc(&o, '>'),
				cur = (p = gt) + 1;
		else {
			end = strstr(gt + 1, "</style>");
			for (q = gt + 1; end && q < end; q++)
				I(*q == '<' && q + 1 < end && isalpha(UC q[1]),
				  end = 0);
			RV(!end, (mak4_sb_free(&o), (char *)0));
			SBA(o, p, gt + 1), p = (cur = end + 8) - 1;
		}
		SBF(&o, "%s</style>", css);
	}
	RV(!fd && req, (mak4_sb_free(&o), (char *)0));
	I(!fd && strstr(s, "ColorScheme-") && kde_svg_root_tag(s, len, &gt),
	  (SBA(o, s, gt + 1), cur = gt + 1,
	   SBF(&o,
	       "<style id=\"current-color-scheme\" "
	       "type=\"text/css\">%s</style>",
	       css)));
	return SBA(o, cur, lim), OLEN(o, olen);
}
char *
kde_svg_strip_qt4(const char *s, size_t len, size_t *olen)
{
	static const char *const sh[5] = { "path", "rect", "ellipse", "circle",
	                                   "polygon" };
	struct vec ids = { 0 };
	struct mak4_sb o = { 0 };
	const char *p, *gt, *vs, *ve, *lim = s + len, *cp = s, *u;
	size_t i, k;
	for (p = strstr(s, "<pattern"); p; p = strstr(p + 1, "<pattern")) {
		CT(!tag(p + 1, lim, "pattern") || !(gt = find_gt(p, lim)));
		I(FA(p, gt, "id", &vs, &ve) && ve > vs,
		  vpushf(&ids, "url(#%.*s)", (int)(ve - vs), vs));
		p = gt;
	}
	for (p = strchr(s, '<'); ids.n && p; p = strchr(p + 1, '<')) {
		for (i = 0; i < 5 && !tag(p + 1, lim, sh[i]); i++)
			;
		CT(i == 5 || !(gt = find_gt(p, lim)) || gt[-1] != '/');
		for (k = 0;
		     k < ids.n && !((u = strstr(p, ids.v[k])) && u < gt); k++)
			;
		I(k < ids.n, (SBA(o, cp, p), cp = gt + 1)), p = gt;
	}
	return SBA(o, cp, lim), vfree(&ids), OLEN(o, olen);
}
char *
kde_svg_normalize_images(const char *s, size_t len, size_t *olen)
{
	struct mak4_sb o = { 0 };
	const char *cur = s, *lim = s + len, *p, *gt, *at, *vs, *ve, *te, *cl;
	int par, sc;
	for (p = strstr(cur, "<image"); p; p = strstr(p + 1, "<image")) {
		CT(!tag(p + 1, lim, "image"));
		if (!(gt = find_gt(p, lim)))
			break;
		at = FA(p, gt, "transform", &vs, &ve);
		par = !FA(p, gt, "preserveAspectRatio", &te, &cl);
		CT(!at && !par && (p = gt));
		sc = gt[-1] == '/', te = sc ? gt - 1 : gt, SBA(o, cur, p);
		if (at)
			SBF(&o, "<g transform=\"%.*s\">", (int)(ve - vs), vs),
				SBA(o, p, at),
				I(te > ve + 1, SBA(o, ve + 1, te));
		else
			SBA(o, p, te);
		I(par, mak4_sb_adds(&o, " preserveAspectRatio=\"none\""));
		mak4_sb_adds(&o, sc ? "/>" : ">"), cur = (p = gt) + 1;
		CT(!at);
		I(!sc && (cl = strstr(gt + 1, "</image>")),
		  (SBA(o, gt + 1, cl + 8), p = (cur = cl + 8) - 1));
		mak4_sb_adds(&o, "</g>");
	}
	return SBA(o, cur, lim), OLEN(o, olen);
}
char *
kde_svg_patch_viewport(const char *xml, size_t len, struct kde_rect r,
                       struct kde_rect u, size_t *olen)
{
	static const char *const dp[4] = { "width", "height", "viewBox",
	                                   "preserveAspectRatio" };
	struct mak4_sb o = { 0 };
	const char *p, *gt, *m, *vs, *ve;
	size_t off;
	int i;
	R0(!xml || !(p = kde_svg_root_tag(xml, len, &gt)));
	SBA(o, xml, gt), off = (size_t)(p - xml);
	for (i = 0; i < 4; i++)
		while ((m = FA(o.data + off, o.data + o.len, dp[i], &vs, &ve)))
			memset(o.data + (m - o.data), ' ',
			       (size_t)(ve + 1 - m));
	SBF(&o,
	    " width=\"%.17g\" height=\"%.17g\" viewBox=\"%.17g %.17g "
	    "%.17g %.17g\" preserveAspectRatio=\"none\"",
	    r.w, r.h, u.x, u.y, u.w, u.h);
	return SBA(o, gt, xml + len), OLEN(o, olen);
}
char *
mak4_resolve_icon_table(const char *rt, const char *th,
                        const char *const *dirs, size_t nd)
{
	const char *env = getenv("THEME"), *b, *nm, *d;
	char dd[1024], p[PATH_MAX];
	size_t i;
	int rc;
	RV(env && *env, CS(env));
	if (th && *th) {
		nm = (b = strrchr(th, '/')) && b[1] ? b + 1 : th;
		for (i = 0;
		     !i ||
		     (dirs ? i <= nd :
		             (rc = mak4_kde_search_dir(i - 1, dd, 1024)) >= 0);
		     i++)
			RV((d = !i   ? rt :
			        dirs ? dirs[i - 1] :
			        rc   ? dd :
			               0) &&
			           *d &&
			           SN(p, "%s/themes/%s.tsv", d, nm) <
			                   PATH_MAX &&
			           mak4_stat_is(p, S_IFREG),
			   CS(p));
	}
	return rt && *rt ? pathf("%s/themes/icons.tsv", rt) : 0;
}
