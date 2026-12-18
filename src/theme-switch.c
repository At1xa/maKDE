/* Switch, list or inspect KDE Plasma themes and cached runtime assets. */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
#include <curl/curl.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <unistd.h>
#include "asset-path.h"
#include "cache-publish.h"
#include "config.h"
#include "kde-core.h"
#include "panel/process.h"
#include "theme-switch.h"
#include "theme.h"
#include "util.h"
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define CACHE_TAG "v6.8.4-17"
#define KM(p, n, v)                                                     \
        { n, v,                                                         \
          "https://invent.kde.org/" p "/" n "/-/archive/" v "/" n "-" v \
          ".tar.gz" }
#define NE(s) ((s) && *(s))
#define EQ(a, b) (!strcmp((a), (b)))
#define SN(b, n, ...) \
        ((unsigned)snprintf((b), (n), __VA_ARGS__) < (unsigned)(n))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define jfree(v) I((v), CFRelease(v))
#define NEQ(a, b) (NE(a) && NE(b) && nmatch((a), (b), 0))
#define NCNT(a, b) (NE(a) && NE(b) && nmatch((a), (b), 2))
#define STEP(m) (puts(m), fflush(stdout))
#define STEPF(...) (printf(__VA_ARGS__), fflush(stdout))
#define H(n, k) (hkp = scan_kde(c, ((k)), ((n)), 0), free(hkp), hkp != 0)
#define IS_T(x, t) ((x) && CFGetTypeID(x) == CF##t##GetTypeID())
#define sfx mkd_ends
#define CLCP(s, d) \
        (!clonefile((s), (d), 0) || !mkd_copy_tree(((s)), ((d)), 1))
#define NV(s) ((s) ? (s) : "")
#define ALV(p) (mkd_panel_alive(p) > 0)
#define PCF(a, c, p, s)                                                     \
        (I(NE(p), mkd_vpushm(((a)), "--colors", ((p)), (char *)0)),        \
         I(NE(s), mkd_vpushm(((a)), "--scheme-colors", ((s)), (char *)0)), \
         I((c)->ha, mkd_vpushm(((a)), "--accent", ((c)->hex), (char *)0)))
#define CT(c)  \
        if (c) \
        continue
#define RV(c, v) \
        if (c)   \
        return (v)
#define G(c, l) \
        if (c)  \
        goto l
#define EG(x, l, ...)              \
        if (x) {                   \
                errf(__VA_ARGS__); \
                goto l;            \
        }
#define PK(e, s, l, d) \
        (NE(ev = getenv(e)) ? ev : NE(s) ? (s) : NE(l) ? (l) : (d))
extern char **environ;
struct kde_source {
	const char *name, *ver, *url;
};
struct pkg_walk {
	const char *kd, *er, *fb;
	char *sl[5];
};
struct ctx {
	char *rt, *sf, *da, *kd, *as, *ca, *cg, *pj, *ds, *vd, hex[8];
	struct vec dirs;
	const char *deco;
	CURL *curl;
	int ha, rgb[3], vb, nr, rb;
};
int (*theme_http_hook)(const char *url, const char *out_path, char **out_buf);
int (*theme_exec_hook)(char *const av[], char *const ep[], const char *lg,
                       int vb);
static int load_theme_def(const char *settings, const char *name,
                          char *out[7]);
struct spec {
	char *name;
	char *lnf_id;
	char *plasma_name;
	char *color_name;
	char *icon_name;
	char *plasma_dir;
	char *color_file;
	char *scheme_color_file;
	char *plasma_colors;
	char *icon_dir;
	char *deco_dir;
	char *font;
	int scheme_only;
};

static void
spec_free(struct spec *s)
{
	if (!s)
		return;
	free(s->name);
	free(s->lnf_id);
	free(s->plasma_name);
	free(s->color_name);
	free(s->icon_name);
	free(s->plasma_dir);
	free(s->color_file);
	free(s->scheme_color_file);
	free(s->plasma_colors);
	free(s->icon_dir);
	free(s->deco_dir);
	free(s->font);
	free(s);
}
struct ex {
	struct {
		pid_t pid;
		int rc;
		char log[PATH_MAX];
		const char *lb, *tg;
	} j[8];
	size_t n;
	char *const *ep;
	const char *st;
	int vb;
};
static const struct kde_source ktars[5] = {
	KM("plasma", "oxygen", "v6.8.4"),
	KM("frameworks", "oxygen-icons", "v6.32.0"),
	KM("plasma", "libplasma", "v6.8.4"), KM("plasma", "breeze", "v6.8.4"),
	KM("frameworks", "breeze-icons", "v6.32.0")
};
static const char *pexts[11] = { ".tar.gz", ".tar.xz", ".tar.bz2", ".tar.zst",
                                 ".tgz",    ".txz",    ".tbz2",    ".tzst",
                                 ".tar",    ".zip",    ".colors" };
static const struct {
	const char *t, *s[2], *sk;
	int fl;
} kk[5] = {
	{ "Look-and-Feel", { "plasma/look-and-feel", 0 }, 0, 2 },
	{ "Desktop themes", { "plasma/desktoptheme", 0 }, 0, 3 },
	{ "Color schemes", { "color-schemes", 0 }, 0, 1 },
	{ "Icon themes", { "icons", 0 }, 0, 7 },
	{ "Aurorae decorations", { "aurorae/themes", "aurorae" }, "themes", 3 }
};
static const char *cks[4] = { "background", "text", "selection",
                              "selectionText" };
static const char *const lk_ini[12] = { "plasmarc][Theme",
                                        "name",
                                        "kdeglobals][General",
                                        "ColorScheme",
                                        "kdeglobals][Icons",
                                        "Theme",
                                        "kwinrc][org.kde.kdecoration2",
                                        "theme",
                                        "kdeglobals][General",
                                        "menuFont",
                                        "kdeglobals][General",
                                        "font" };
static const char usg[] =
	"usage: mkd [-v] -t [-s | -l | NAME] [-a COLOR] [-d DECO] [-n] [-r]\n"
	"   or: mkd [-v] -t -i [1 | 0 | -s] [NAME...]\n\n"
	"Show, list or switch the KDE Plasma theme (default -s).\n"
	"Missing NAME installs an exact or unique match from KDE sources.\n\n"
	"Options:\n"
	"   -s               Status: show active theme and asset state\n"
	"   -l               List: show configured and installed themes\n"
	"   -a COLOR         Accent: #RRGGBB, R,G,B or none\n"
	"   -d DECO          Decoration: Aurorae window decoration name\n"
	"   -n               No reload: do not reload active modules\n"
	"   -r               Rebuild: re-export cached theme assets\n"
	"   -i [1|0|-s]      Icons: theme app and folder icons (see 'mkd "
	"-tih')\n";
static int
errf(const char *f, ...)
{
	va_list ap;
	fputs("mkd -t: ", stderr);
	va_start(ap, f);
	vfprintf(stderr, f, ap);
	va_end(ap);
	fputc('\n', stderr);
	return 1;
}
static const char *
pb(const char *p)
{
	const char *s = strrchr(p, '/');
	return s && s[1] ? s + 1 : p;
}
static int
hc(const char *d, const char *r, int w)
{
	char b[PATH_MAX];
	return NE(d) && NE(r) && SN(b, PATH_MAX, "%s/%s", d, r) &&
	       (w ? mkd_dir_exists(b) : mkd_stat_is(b, S_IFREG));
}
static int
nmatch(const char *a, const char *b, int md)
{
	if (md == 2) {
		for (; *a; a++)
			RV(!strchr("-_ ", *a) && nmatch(a, b, 1), 1);
		return 0;
	}
	for (;; a++, b++) {
		a += strspn(a, "-_ ");
		b += strspn(b, "-_ ");
		RV(!*b, md || !*a);
		RV(!*a || tolower((unsigned char)*a) !=
		                   tolower((unsigned char)*b),
		   0);
	}
}
static char *
scol(const char *n, char b[PATH_MAX])
{
	size_t l = strlen(n) - (sfx(n, ".colors", 1) && strlen(n) > 7 ? 7 : 0);
	snprintf(b, PATH_MAX, "%.*s", (int)l, n);
	return b;
}
static const char *
dpath(const char *p, char b[PATH_MAX])
{
	const char *h = getenv("HOME");
	size_t l = NE(h) ? strlen(h) : 0;
	for (; l > 1 && h[l - 1] == '/'; l--)
		;
	return p && l && !strncmp(p, h, l) && (!p[l] || p[l] == '/') ?
	               (snprintf(b, PATH_MAX, "~%s", p + l), b) :
	               NV(p);
}
static int
watomic(const char *p, const char *t)
{
	char d[PATH_MAX];
	I(SN(d, PATH_MAX, "%s", p) && mkd_parent_dir(d), mkdir_p(d));
	return mkd_write_atomic(p, t, strlen(t), 0644);
}
static int
ign(const char *n)
{
	char b[64];
	return snprintf(b, 64, "|%s|", n) < 64 &&
	       strstr("|.git|__MACOSX|.DS_Store|autotests|CMakeLists.txt|"
	              "pax_global_header|",
	              b);
}
static int
copy_pkg(const char *s, const char *d)
{
	struct vec es;
	char sp[PATH_MAX], dp[PATH_MAX], *e;
	struct stat st;
	size_t i;
	int rc = 0;
	RV(!mkd_dir_exists(s) || (mkdir_p(d), mkd_list_entries(s, &es, 0)),
	   -1);
	for (i = 0; i < es.n && !rc; i++) {
		CT(ign(e = es.v[i]));
		rc = !SN(sp, PATH_MAX, "%s/%s", s, e) ||
		                     !SN(dp, PATH_MAX, "%s/%s", d, e) ||
		                     lstat(sp, &st) < 0 ||
		                     (S_ISDIR(st.st_mode) ?
		                              copy_pkg(sp, dp) :
		                              mkd_copy_tree(sp, dp, 1)) < 0 ?
		             -1 :
		             0;
	}
	vfree(&es);
	return rc;
}
static int
in_path(const char *nm)
{
	const char *p = NV(getenv("PATH")), *e;
	char c[PATH_MAX];
	size_t n;
	for (;; p = e + 1) {
		e = strchr(p, ':'), n = e ? (size_t)(e - p) : strlen(p),
		snprintf(c, PATH_MAX, "%.*s/%s", (int)(n ? n : 1), n ? p : ".",
		         nm);
		RV(!access(c, X_OK), 1);
		RV(!e, 0);
	}
}
static int
spawn_p(char *const av[], char *const ep[], const char *lg, int vb, pid_t *pid)
{
	int q = !vb && lg, fd = MKD_FD_INHERIT, er;
	RV(q && (fd = open(lg, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
	                   0644)) < 0,
	   (er = errno, fprintf(stderr, "%s: %s\n", av[0], strerror(er)), er));
	*pid = mkd_spawn_env(av, ep, MKD_FD_NULL, fd, fd, 0),
	er = *pid < 0 ? errno : 0;
	I(q, close(fd));
	I(er && q, fprintf(stderr, "%s: %s\n", av[0], strerror(er)));
	return er;
}
static void
dump_log(const char *lg, int hint)
{
	char *o = lg ? read_text(lg) : 0;
	if (!o)
		return;
	I(*o,
	  fprintf(stderr, "%s%s", o, o[strlen(o) - 1] == '\n' ? "" : "\n"));
	I(hint && (strstr(o, "Library not loaded") || strstr(o, "librsvg") ||
	           strstr(o, "libcairo") || strstr(o, "image not found")),
	  fputs("Install librsvg via Homebrew (`brew install librsvg`) "
	        "to export custom KDE SVG themes.\n",
	        stderr));
	free(o);
}
static int
run_cmd_logged(char *const av[], char *const ep[], const char *lg, int vb)
{
	pid_t pid = -1;
	int rc;
	if (theme_exec_hook)
		return theme_exec_hook(av, ep, lg, vb);
	RV(spawn_p(av, ep, lg, vb, &pid), 127);
	I((rc = mkd_wait(pid, 0)) && !vb, dump_log(lg, 0));
	return rc;
}
static int
ini_r(const char *p, const char *g, const char *const *ks, char **o, size_t n)
{
	char *t = p ? read_text(p) : 0, b[PATH_MAX];
	size_t i;
	memset(o, 0, n * sizeof(*o));
	RV(!t, 0);
	for (i = 0; i < n; i++)
		I(kde_ini_get_buf(t, g ? g : ks[i * 2],
		                  g ? ks[i] : ks[i * 2 + 1], b, PATH_MAX) &&
		          *b,
		  o[i] = copy_string(b));
	free(t);
	return 1;
}
static void
frv(char **v, size_t n)
{
	while (n--)
		free(v[n]);
}
#define json_decode mkd_json_decode
#define json_get mkd_json_get
static const char *
jtext_buf(CFTypeRef o, const char *k, char *b, size_t n)
{
	CFTypeRef v = json_get(o, k);
	double d;
	RV(!v || !n, 0);
	if (IS_T(v, String))
		return CFStringGetCString((CFStringRef)v, b, (CFIndex)n,
		                          kCFStringEncodingUTF8) &&
		                       *b ?
		               b :
		               0;
	return IS_T(v, Number) && CFNumberGetValue((CFNumberRef)v,
	                                           kCFNumberDoubleType, (&d)) ?
	               (snprintf(b, n, "%.16g", d), *b ? b : 0) :
	               0;
}
static int
copy_json_color(CFTypeRef o, const char *k, double out[3])
{
	CFTypeRef a = json_get(o, k), e;
	CFIndex i;
	if (IS_T(a, String)) {
		char buf[32];
		struct kde_rgb c;
		if (!CFStringGetCString((CFStringRef)a, buf, sizeof(buf),
		                        kCFStringEncodingUTF8) ||
		    !kde_parse_color(buf, &c))
			return 0;
		out[0] = c.r / 255.0;
		out[1] = c.g / 255.0;
		out[2] = c.b / 255.0;
		return 1;
	}
	RV(!IS_T(a, Array) || CFArrayGetCount((CFArrayRef)a) != 3, 0);
	for (i = 0; i < 3; i++)
		RV(!(e = CFArrayGetValueAtIndex((CFArrayRef)a, i)) ||
		           !IS_T(e, Number) ||
		           !CFNumberGetValue((CFNumberRef)e,
		                             kCFNumberDoubleType, (&out[i])),
		   0);
	return 1;
}
static int
parse_accent_spec(const char *raw, int *has, char hex[8], int rgb[3])
{
	struct kde_rgb c;
	const char *p;
	int cm = 0, hx;
	if (!NE(raw) || !strcasecmp(raw, "none")) {
		*has = 0;
		*hex = 0;
		memset(rgb, 0, 12);
		return 0;
	}
	for (p = raw; *p; p++)
		cm += *p == ',';
	hx = *raw == '#' && strlen(raw) == 7 && !cm;
	RV((!hx && (*raw == '#' || cm != 2)) || !kde_parse_color(raw, &c), -1);
	rgb[0] = c.r;
	rgb[1] = c.g;
	rgb[2] = c.b;
	*has = 1;
	snprintf(hex, 8, "#%02x%02x%02x", c.r, c.g, c.b);
	return 0;
}
static const struct kde_source *
find_tarball(const char *nm)
{
	size_t i;
	for (i = 0; i < 5; i++)
		RV(EQ(ktars[i].name, nm), &ktars[i]);
	return 0;
}
static int
item_ok(int k, const char *p)
{
	static const char *const tb[5] = {
		"contents/defaults\0metadata.json\0metadata.desktop\0",
		"/widgets\0/solid\0colors\0plasmarc\0", 0, "index.theme\0",
		"close.svg\0close.svgz\0"
	};
	const char *q;
	RV(k == 2, mkd_stat_is(p, S_IFREG));
	for (q = mkd_dir_exists(p) && (unsigned)k < 5 ? tb[k] : ""; *q;
	     q += strlen(q) + 1)
		RV(hc(p, q + (*q == '/'), *q == '/'), 1);
	return 0;
}
static const char *
stag(const char *s)
{
	const char *e;
	for (; s && *(s += strspn(s, " \t-_")) && (*s == '[' || *s == '(');
	     s = e + 1)
		if (!(e = strchr(s + 1, *s == '[' ? ']' : ')')) || !e[1])
			break;
	return s;
}
static int
mmatch(const char *c, const char *n, const char *a1, const char *a2)
{
	const char *qs[3] = { n, a1, a2 }, *sc = stag(c);
	int i;
	for (i = 0; NE(c) && i < 3; i++)
		RV(qs[i] && (NEQ(c, qs[i]) || NEQ(sc, stag(qs[i]))), 1);
	return 0;
}
static int
kplug_m(const char *dir, const char *n, const char *a1, const char *a2)
{
	static const char *const dk[2] = { "Name", "X-KDE-PluginInfo-Name" };
	char p[PATH_MAX], v[256], *raw, *dv[2];
	CFTypeRef rt, kp;
	int m = 0;
	I(SN(p, PATH_MAX, "%s/%s", dir, "metadata.json") &&
	          (raw = read_text(p)),
	  (rt = json_decode(raw), free(raw),
	   I(IS_T(kp = json_get(rt, "KPlugin"), Dictionary),
	     m = mmatch(jtext_buf(kp, "Id", v, 256), n, a1, a2) ||
	         mmatch(jtext_buf(kp, "Name", v, 256), n, a1, a2)),
	   jfree(rt)));
	I(!m && SN(p, PATH_MAX, "%s/%s", dir, "metadata.desktop") &&
	          ini_r(p, "Desktop Entry", dk, dv, 2),
	  (m = mmatch(dv[0], n, a1, a2) || mmatch(dv[1], n, a1, a2),
	   frv(dv, 2)));
	return m;
}
static char *
canon_entry(const char *cd)
{
	char real[PATH_MAX], out[PATH_MAX], *sl;
	const char *b;
	int fd = open(cd, O_RDONLY | O_SYMLINK);
	snprintf(out, PATH_MAX, "%s", cd);
	I(fd >= 0 && fcntl(fd, F_GETPATH, real) >= 0 && *(b = pb(real)),
	  (sl = (sl = strrchr(out, '/')) ? sl + 1 : out,
	   snprintf(sl, PATH_MAX - (size_t)(sl - out), "%s", b)));
	I(fd >= 0, close(fd));
	return copy_string(out);
}
static char *
scan_kde(const struct ctx *c, int k, const char *nm, struct vec *out)
{
	static const char *const vs[5][2] = {
		{ "oxygen/lookandfeel", "breeze/lookandfeel" },
		{ "oxygen/desktoptheme", "libplasma/src/desktoptheme" },
		{ "oxygen/color-schemes", "breeze/colors" },
		{ 0, 0 },
		{ 0, 0 },
	};
	int fl = kk[k].fl, drf = (fl & 2) != 0, oxy = 0, ps, mt;
	const char *fmt = drf ? "%s/%s/%s" : "%s/%s/%s.colors", *tg = 0, *su,
		   *bs, *sk, *e;
	char cd[PATH_MAX], dr[PATH_MAX], tb[PATH_MAX], sb[PATH_MAX], o[256],
		od[256], dk[256], *hit = 0;
	struct vec es;
	size_t i, m, n = c->dirs.n * 2 + (c->vd ? 2 : 0);
	RV(!out && !NE(nm), 0);
	RV(!out && (fl & 1) &&
	           (*nm == '/' ? SN(cd, PATH_MAX, "%s", nm) :
	                         SN(cd, PATH_MAX, "%s/%s", c->rt, nm)) &&
	           item_ok(k, cd),
	   canon_entry(cd));
	if (!out)
		tg = drf ? nm : scol(nm, tb),
		oxy = (fl & 4) &&
		      (NEQ(nm, "oxygen") || NEQ(nm, "oxygen-icons"));
	for (ps = !!out; ps < 2 && !hit; ps++)
		for (i = 0; i < n && !hit; i++) {
			if (i >= c->dirs.n * 2) {
				if (k == 3) {
					CT((i & 1) ||
					   !SN(cd, PATH_MAX, "%s/%s", c->vd,
					       "oxygen-icons") ||
					   !item_ok(3, cd));
					if (out)
						mkd_vec_add_unique(out,
						                    "oxygen");
					else if (oxy)
						hit = ps ? copy_string(cd) :
						           canon_entry(cd);
					continue;
				}
				bs = c->vd;
				su = vs[k][i & 1];
				sk = 0;
			} else
				bs = c->dirs.v[i >> 1], su = kk[k].s[i & 1],
				sk = (i & 1) ? kk[k].sk : 0;
			CT(!su);
			if (!ps) {
				for (m = 0; m < (size_t)(1 + oxy) && !hit; m++)
					I(SN(cd, PATH_MAX, fmt, bs, su,
					     m ? "oxygen" : tg) &&
					          item_ok(k, cd),
					  hit = canon_entry(cd));
				continue;
			}
			CT(!SN(dr, PATH_MAX, "%s/%s", bs, su) ||
			   !mkd_dir_exists(dr) ||
			   mkd_list_entries(dr, &es, drf) < 0);
			for (m = 0; m < es.n && !hit; m++) {
				e = es.v[m];
				CT((sk && EQ(e, sk)) ||
				   !SN(cd, PATH_MAX, "%s/%s", dr, e) ||
				   !item_ok(k, cd));
				if (out) {
					I(k != 2 || sfx(e, ".colors", 1),
					  mkd_vec_add_unique(
						  out,
						  k == 2 ? scol(e, sb) : e));
					continue;
				}
				mt = k == 2 ? sfx(e, ".colors", 1) &&
				                      NEQ(scol(e, sb), tg) :
				     k == 3 ? NEQ(e, tg) ||
				                      (oxy &&
				                       NEQ(e, "oxygen")) :
				     !k ? (snprintf(o, 256, "org.kde.%s", tg),
				           snprintf(od, 256, "%s.desktop", o),
				           snprintf(dk, 256, "%s.desktop", tg),
				           NEQ(e, tg) || NEQ(e, o) ||
				                   NEQ(e, od) || NEQ(e, dk) ||
				                   kplug_m(cd, tg, o, od)) :
				          mmatch(e, tg, 0, 0) ||
				                     kplug_m(cd, tg, 0, 0);
				I(mt, hit = copy_string(cd));
			}
			vfree(&es);
		}
	return hit;
}
static void
sanitize_slug(const char *s, char *o, size_t cap)
{
	size_t i = 0;
	unsigned char c;
	if (!NE(s) || !cap)
		return I(cap, *o = 0);
	for (s += strspn(s, "./"); *s && i + 1 < cap; s++)
		c = (unsigned char)*s,
		o[i++] = isalnum(c) || strchr("-_.", c) ? (char)c : '-';
	I((o[i] = 0, !i), snprintf(o, cap, "theme"));
}
static char *
theme_cdir(const struct ctx *c, const char *nm)
{
	char sl[128], dsl[128];
	const char *ac;
	size_t i;
	RV(!c->ca || !NE(nm), 0);
	ac = c->ha ? c->hex + 1 : "default", sanitize_slug(nm, sl, 128);
	for (i = 0; sl[i]; i++)
		sl[i] = (char)tolower((unsigned char)sl[i]);
	return NE(c->deco) ? (sanitize_slug(pb(c->deco), dsl, 128),
	                      pathf("%s/%s-%s-deco-%s-%s", c->ca, sl, ac, dsl,
	                            CACHE_TAG)) :
	                     pathf("%s/%s-%s-%s", c->ca, sl, ac, CACHE_TAG);
}
#define cache_ready(d)                                                        \
        ((d) && mkd_dir_exists(d) && hc((d), "panel/pieces.tsv", 0) &&        \
         hc((d), "tasks/pieces.tsv", 0) && hc((d), "tabbar/pieces.tsv", 0) && \
         hc((d), "buttons/close_active@2x.png", 0) &&                         \
         hc((d), "theme.meta", 0))
static int
pkg_ext(const char *s, int *ko)
{
	size_t i;
	for (i = 0; NE(s) && i < 11; i++)
		RV(sfx(s, pexts[i], 1),
		   (I(ko, *ko = (i == 9) + 2 * (i == 10)), (int)i));
	return -1;
}
static void
walk_pkg(const char *dir, int dep, int idt, struct pkg_walk *w)
{
	static const char *lc[4] = { "COPYING.LIB", "COPYING", "COPYING-ICONS",
	                             "LICENSE" },
			  *bi[2] = { "breeze.theme.in",
			             "breeze-dark.theme.in" };
	const char *dn = EQ(dir, w->er) ? w->fb : pb(dir), *su = 0, *nm = dn,
		   *fb;
	char ln[256], cr[PATH_MAX], sp[PATH_MAX], dp[PATH_MAX], sb[PATH_MAX],
		ds[2][PATH_MAX], *s, *cm, *hd, *bd;
	int hm = 0, bin = 0, sl = -1, ok = 1, pdt, cdt;
	struct vec es;
	size_t i, j;
	if (mkd_list_entries(dir, &es, 0))
		return;
	for (i = 0; i < es.n && !hm; i++)
		hm = mkd_starts(es.v[i], "metadata.") && hc(dir, es.v[i], 0);
	pdt = hc(dir, "widgets", 1) || hc(dir, "solid", 1) ||
	      (hc(dir, "colors", 0) && (hm || hc(dir, "plasmarc", 0) || idt));
	if (hc(dir, "contents/defaults", 0)) {
		I(mkd_starts(dn, "org.kde.breeze") && !sfx(dn, ".desktop", 0),
		  (snprintf(ln, 256, "%s.desktop", dn), nm = ln));
		su = "plasma/look-and-feel";
		sl = 0;
	} else if (!hc(dir, "index.theme", 0) && pdt) {
		su = "plasma/desktoptheme";
		sl = 1;
	} else if (item_ok(4, dir)) {
		su = "aurorae/themes";
		sl = 3;
	} else if (hc(dir, "index.theme", 0)) {
		su = "icons";
		sl = 4;
	} else
		bin = hc(dir, "breeze.theme.in", 0);
	if (sl != 4 && !bin &&
	    SN(cr, PATH_MAX, "%s/%s", w->kd, "color-schemes"))
		for (i = 0; i < es.n; i++)
			I(sfx(es.v[i], ".colors", 1) &&
			          SN(sp, PATH_MAX, "%s/%s", dir, es.v[i]) &&
			          mkd_stat_is(sp, S_IFREG) &&
			          SN(dp, PATH_MAX, "%s/%s", cr, es.v[i]) &&
			          (mkdir_p(cr), !mkd_copy_tree(sp, dp, 1)) &&
			          !w->sl[2],
			  w->sl[2] = copy_string(scol(es.v[i], sb)));
	if (su) {
		I(SN(sp, PATH_MAX, "%s/%s", w->kd, su) &&
		          SN(dp, PATH_MAX, "%s/%s", sp, nm) &&
		          (mkdir_p(sp), mkd_remove_tree(dp, 0),
		           !copy_pkg(dir, dp)) &&
		          !w->sl[sl],
		  w->sl[sl] = copy_string(nm));
		return vfree(&es);
	}
	if (!bin) {
		for (cdt = EQ(pb(dir), "desktoptheme"), i = 0;
		     dep < 3 && i < es.n; i++)
			I(!ign(es.v[i]) &&
			          SN(sp, PATH_MAX, "%s/%s", dir, es.v[i]) &&
			          mkd_dir_exists(sp),
			  walk_pkg(sp, dep + 1, cdt, w));
		return vfree(&es);
	}
	G(!SN(dp, PATH_MAX, "%s", dir) ||
	          !SN(ds[0], PATH_MAX, "%s/%s", w->kd, "icons/breeze") ||
	          !SN(ds[1], PATH_MAX, "%s/%s", w->kd, "icons/breeze-dark"),
	  done);
	I(!mkd_parent_dir(dp), snprintf(dp, PATH_MAX, "."));
	s = SN(sp, PATH_MAX, "%s/%s", dp, "icons-dark") &&
	                    mkd_dir_exists(sp) ?
	            sp :
	            0;
	cm = SN(sb, PATH_MAX, "%s/%s", dir, "commonthemeinfo.theme.in") ?
	             read_text(sb) :
	             0;
	for (j = 0; j < 2 && ok; j++) {
		mkdir_p(ds[j]),
			fb = j ? s : dir,
			ok = SN(cr, PATH_MAX, "%s/%s", ds[j], "index.theme");
		if (ok && SN(sb, PATH_MAX, "%s/%s", dir, bi[j]) &&
		    (hd = read_text(sb))) {
			bd = pathf("%s\n%s", hd, NV(cm));
			ok = !watomic(cr, bd);
			free(bd);
			free(hd);
		} else if (ok && fb &&
		           SN(sb, PATH_MAX, "%s/%s", fb, "index.theme") &&
		           mkd_stat_is(sb, S_IFREG))
			ok = !mkd_copy_tree(sb, cr, 1);
		for (i = 0; i < 8; i++)
			I(SN(sb, PATH_MAX, "%s/%s", ((i & 1) ? dir : dp),
			     lc[i >> 1]) &&
			          mkd_stat_is(sb, S_IFREG) &&
			          SN(cr, PATH_MAX, "%s/%s", ds[j], lc[i >> 1]),
			  mkd_copy_tree(sb, cr, 1));
	}
	free(cm);
	for (i = 0; i < es.n && ok; i++)
		I(!ign(es.v[i]) && SN(sb, PATH_MAX, "%s/%s", dir, es.v[i]) &&
		          mkd_dir_exists(sb),
		  ok = SN(cr, PATH_MAX, "%s/%s", ds[0], es.v[i]) &&
		       !copy_pkg(sb, cr));
	I(ok && (!s || !mkd_dir_exists(s) || copy_pkg(s, ds[1]) >= 0) &&
	          !w->sl[4],
	  w->sl[4] = copy_string("breeze"));
done:
	vfree(&es);
}
static size_t
http_write_file(void *ptr, size_t size, size_t nmemb, void *user)
{
	return fwrite(ptr, size, nmemb, (FILE *)user);
}
static size_t
http_write_sb(void *ptr, size_t size, size_t nmemb, void *user)
{
	struct mkd_sb *sb = (struct mkd_sb *)user;
	size_t n = size * nmemb;
	if (size && n / size != nmemb)
		return 0;
	if (sb->len + n > (16u << 20))
		return 0;
	mkd_sb_add(sb, (const char *)ptr, n);
	return n;
}
static int
http_fetch(struct ctx *c, const char *url, const char *out_path,
           char **out_buf)
{
	CURLcode res;
	FILE *f = NULL;
	struct mkd_sb sb = { 0 };
	char errbuf[CURL_ERROR_SIZE] = "";

	if (out_buf)
		*out_buf = NULL;
	if (theme_http_hook)
		return theme_http_hook(url, out_path, out_buf);
	if (!c->curl && !(c->curl = curl_easy_init()))
		return -1;
	curl_easy_reset(c->curl);
	curl_easy_setopt(c->curl, CURLOPT_URL, url);
	curl_easy_setopt(c->curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c->curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(c->curl, CURLOPT_CONNECTTIMEOUT, 30L);
	curl_easy_setopt(c->curl, CURLOPT_NOPROGRESS, 1L);
	curl_easy_setopt(c->curl, CURLOPT_USERAGENT, "mkd");
	curl_easy_setopt(c->curl, CURLOPT_ERRORBUFFER, errbuf);
	if (out_path) {
		if (!(f = fopen(out_path, "wb")))
			return -1;
		curl_easy_setopt(c->curl, CURLOPT_WRITEFUNCTION,
		                 http_write_file);
		curl_easy_setopt(c->curl, CURLOPT_WRITEDATA, f);
	} else {
		curl_easy_setopt(c->curl, CURLOPT_WRITEFUNCTION,
		                 http_write_sb);
		curl_easy_setopt(c->curl, CURLOPT_WRITEDATA, &sb);
	}
	res = curl_easy_perform(c->curl);
	if (f) {
		int err = ferror(f);
		if (fclose(f) != 0)
			err = 1;
		if (err)
			res = CURLE_WRITE_ERROR;
		if (res != CURLE_OK)
			unlink(out_path);
	}
	if (res != CURLE_OK) {
		if (c->vb && *errbuf)
			fprintf(stderr, "curl: %s\n", errbuf);
		mkd_sb_free(&sb);
		return -1;
	}
	if (out_buf)
		*out_buf = sb.data ? sb.data : copy_string("");
	return 0;
}
static int
dl_inst(struct ctx *c, const char *url, const char *file, const char *fn,
        const char *kd, const char *msg, char **inst)
{
	const char *bs, *on = 0;
	char st[PATH_MAX], sb[PATH_MAX], cr[PATH_MAX], dp[PATH_MAX],
		fm[PATH_MAX], h[512], *dl, *pkg, *ex = 0, *fb = 0;
	struct pkg_walk w = { 0 };
	struct vec es;
	int kind = 0, rc = -1, ix, uz, fd;
	size_t i, nr = 0, bl, el;
	ssize_t n;
	I(inst, *inst = 0);
	RV(!(dl = mkd_mktemp(0, "mkd-dl", 1)), -errf("mktemp failed"));
	pkg = pathf("%s/%s", dl, file);
	STEPF("Downloading %s...\n", msg);
	EG(http_fetch(c, url, pkg, NULL), out, "download %s", url);
	bs = NE(fn) ? pb(fn) : pb(pkg);
	if (pkg_ext(bs, &kind) < 0 && pkg_ext(pkg, &kind) < 0 &&
	    (fd = open(pkg, O_RDONLY)) >= 0) {
		n = read(fd, h, 511);
		close(fd);
		if (n >= 4 && h[0] == 'P' && h[1] == 'K' &&
		    (h[2] == 3 || h[2] == 5))
			kind = 1;
		else if (n > 0 &&
		         (h[n] = 0, strstr(h, "[Colors:") ||
		                            strstr(h, "[ColorEffects:")))
			kind = 2;
	}
	if (kind == 2) {
		I(SN(fm, PATH_MAX, sfx(bs, ".colors", 1) ? "%s" : "%s.colors",
		     bs) &&
		          SN(cr, PATH_MAX, "%s/%s", kd, "color-schemes") &&
		          SN(dp, PATH_MAX, "%s/%s", cr, fm) &&
		          (mkdir_p(cr), !mkd_copy_tree(pkg, dp, 1)),
		  (I(inst, *inst = copy_string(scol(fm, sb))), rc = 0));
		goto done;
	}
	G(!(ex = mkd_mktemp(0, "mkd-pkg", 1)), done);
	uz = kind == 1 && in_path("unzip");
	G(run_cmd_logged((char *[]){ uz ? "unzip" : "tar", uz ? "-q" : "-xf",
	                             pkg, uz ? "-d" : "-C", ex, 0 },
	                 0, 0, 0),
	  done);
	snprintf(st, PATH_MAX, "%s", ex);
	if (!mkd_list_entries(ex, &es, 0)) {
		for (i = 0; i < es.n; i++)
			I(!ign(es.v[i]), (on = es.v[i], nr++));
		I(nr == 1 && on && SN(st, PATH_MAX, "%s/%s", ex, on) &&
		          !mkd_dir_exists(st),
		  snprintf(st, PATH_MAX, "%s", ex));
		vfree(&es);
	}
	fb = (ix = pkg_ext(bs, 0)) >= 0 &&
	                     (bl = strlen(bs)) > (el = strlen(pexts[ix])) ?
	             pathf("%.*s", (int)(bl - el), bs) :
	             copy_string(bs);
	w.kd = kd, w.er = st, w.fb = NE(fb) ? fb : "theme",
	walk_pkg(st, 0, 0, &w);
	for (i = 0; i < 5; i++) {
		I(rc < 0 && w.sl[i],
		  (I(inst, *inst = copy_string(w.sl[i])), rc = 0));
		free(w.sl[i]);
	}
done:
	I(rc, errf("install %s failed", fn));
out:
	return free(fb), I(ex, (mkd_remove_tree(ex, 0), free(ex))),
	       mkd_remove_tree(dl, 0), free(pkg), free(dl), rc;
}
static int
fetch_tars(struct ctx *c, const char *const *pk, size_t n, int *dl)
{
	char db[PATH_MAX], msg[256];
	const struct kde_source *s;
	size_t i;
	RV(!n, 0);
	STEPF("Checking KDE sources in %s...\n", dpath(c->kd, db));
	for (i = 0; i < n; i++) {
		RV(!(s = find_tarball(pk[i])) || !c->kd,
		   -errf("cannot download %s", pk[i]));
		snprintf(msg, 256, "%s %s from invent.kde.org", s->name,
		         s->ver);
		RV(dl_inst(c, s->url, "archive.tar.gz",
		           EQ(pk[i], "oxygen-icons") ? "oxygen.tar.gz" : pk[i],
		           c->kd, msg, 0),
		   -1);
	}
	I(dl, *dl = 1);
	return 0;
}
static int
fetch_kde(struct ctx *c, const char *nm, const char *ct, int strict, int *dl,
          char **inst)
{
	const char *su = getenv("MKD_KDE_STORE_URL"), *bs, *q, *nd2[3],
		   *onm = 0, *cn, *sn, *pv, *cv;
	struct mkd_sb enc = { 0 };
	CFTypeRef rt = 0, dt, best = 0, it;
	char lk[2048], in[256], dln[512], fm[256], tp[128], vr[64], dls[64],
		qn[160], msg[300], *u, *raw = 0, *cp, *hkp;
	const unsigned char *up;
	CFIndex i, nd = 0, ni;
	size_t nn = 0;
	int bsc = 0, ex = 0, rc = -1, f, dk, al, sc;
	ct = NE(ct) ? ct : "722x104x112", I(inst, *inst = 0);
	RV(!NE(nm), 1);
	if (!EQ(ct, "717x114")) {
		f = EQ(ct, "104") + 2 * EQ(ct, "112") + 4 * EQ(ct, "132"),
		f = f ? f : 7;
		if (NEQ(nm, "oxygen") || NEQ(nm, "org.kde.oxygen") ||
		    NEQ(nm, "oxygendark")) {
			I(((f & 1) &&
			   (!H("oxygen", 1) || !H("Oxygen", 2) ||
			    !H("org.kde.oxygen", 0) || !H("OxygenDark", 2))) ||
			          (f == 2 && !H(nm, 2)),
			  nd2[nn++] = "oxygen");
			I((f & 4) && !H("oxygen", 3),
			  nd2[nn++] = "oxygen-icons");
			I((f & 1) && !H("breeze", 1), nd2[nn++] = "libplasma");
			onm = "oxygen";
		} else if (!strncasecmp(nm, "breeze", 6) ||
		           !strncasecmp(nm, "org.kde.breeze", 14))
			dk = NCNT(nm, "dark"), al = f == 7,
			pv = dk                ? "breeze-dark" :
			     NCNT(nm, "light") ? "breeze-light" :
			                         "breeze",
			cv = dk ? "BreezeDark" : "BreezeLight",
			I((f & 1) && (!H("breeze", 1) ||
			              (!H(nm, 1) && !(al && H(pv, 1)))),
			  nd2[nn++] = "libplasma"),
			I((f & 2) && !H(nm, 2) && !(al && H(cv, 2)),
			  nd2[nn++] = "breeze"),
			I((f & 4) && !H(nm, 3) &&
			          !(al && H(dk ? "breeze-dark" : "breeze", 3)),
			  nd2[nn++] = "breeze-icons"),
			onm = pv;
		RV(onm, fetch_tars(c, nd2, nn, dl) ?
		                -1 :
		                (I(inst, *inst = copy_string(onm)), 0));
	}
	RV(!c->kd, -errf("data dir required"));
	for (mkd_sb_adds(&enc, ""), up = (const unsigned char *)nm; *up; up++)
		isalnum(*up) || strchr("-_.~", *up) ?
			mkd_sb_addc(&enc, (char)*up) :
			mkd_sb_addf(&enc, "%%%02X", *up);
	u = pathf(
		"%s?categories=%s&search=%s&sortmode=high&pagesize=20&format="
		"json",
		NE(su) ? su : "https://api.kde-look.org/ocs/v1/content/data",
		ct, enc.data);
	mkd_sb_free(&enc);
	RV(http_fetch(c, u, NULL, &raw) || !raw,
	   (free(u), free(raw), -errf("KDE Store query failed")));
	free(u);
	rt = json_decode(raw);
	free(raw);
	RV(!IS_T(rt, Dictionary),
	   (jfree(rt), -errf("invalid KDE Store response")));
	dt = json_get(rt, "data"),
	dt = dt ? dt : json_get(json_get(rt, "ocs"), "data"),
	ni = IS_T(dt, Array) ? CFArrayGetCount((CFArrayRef)dt) : 0;
	for (i = 0; i < ni; i++) {
		CT(!jtext_buf(it = CFArrayGetValueAtIndex((CFArrayRef)dt, i),
		              "downloadlink1", lk, 2048));
		nd++;
		cn = jtext_buf(it, "name", in, 256);
		if (cn && NEQ(cn, nm)) {
			best = it;
			ex = 1;
			i = ni;
		} else
			I((sc = cn && NCNT(cn, nm) ? 2 : 1) > bsc,
			  (best = it, bsc = sc));
	}
	RV(!nd, (jfree(rt), 1));
	if (strict && !ex && nd > 1) {
		printf("No exact match for '%s'; similar themes:\n", nm);
		for (i = 0; i < ni; i++) {
			CT(!jtext_buf(
				it = CFArrayGetValueAtIndex((CFArrayRef)dt, i),
				"downloadlink1", lk, 2048));
			sn = jtext_buf(it, "name", in, 256);
			snprintf(qn, 160,
			         sn && strpbrk(sn, " \t[]") ? "'%s'" : "%s",
			         NV(sn));
			printf("  %-30s  %-24s  %-10s  %s downloads\n", qn,
			       NV(jtext_buf(it, "typename", tp, 128)),
			       jtext_buf(it, "version", vr, 64) ? vr : "-",
			       jtext_buf(it, "downloads", dls, 64) ? dls :
			                                             "0");
		}
		jfree(rt);
		return -2;
	}
	jtext_buf(best, "downloadlink1", lk, 2048);
	I(!jtext_buf(best, "name", in, 256), snprintf(in, 256, "%s", nm));
	I(!jtext_buf(best, "downloadname1", dln, 512), *dln = 0);
	cp = copy_string(lk);
	I((q = strpbrk(cp, "?#")), *(char *)q = 0);
	bs = pb(cp);
	q = NE(bs) && pkg_ext(bs, 0) >= 0 ? bs :
	    NE(dln)                       ? pb(dln) :
	    NE(bs) && !EQ(bs, "/")        ? bs :
	                                    in;
	sanitize_slug(q, fm, 256);
	free(cp);
	snprintf(msg, 300, "%s from KDE Store", in);
	rc = dl_inst(c, lk, fm, fm, c->kd, msg, inst);
	I(!rc && dl, *dl = 1);
	jfree(rt);
	return rc;
}
static char *
fk2(const struct ctx *c, const char *a, const char *b, int k)
{
	char *p = scan_kde(c, k, a, 0);
	return p ? p : scan_kde(c, k, b, 0);
}
static char *
parse_kde_font_family(const char *raw)
{
	const char *comma, *end;
	size_t len;
	char *out;

	if (!raw)
		return NULL;
	while (*raw && isspace((unsigned char)*raw))
		raw++;
	comma = strchr(raw, ',');
	end = comma ? comma : raw + strlen(raw);
	while (end > raw && isspace((unsigned char)end[-1]))
		end--;
	len = (size_t)(end - raw);
	if (!len)
		return NULL;
	out = emalloc(len + 1);
	memcpy(out, raw, len);
	out[len] = 0;
	return out;
}
static int
res_loc(const char *nm, const struct ctx *c, struct spec **out)
{
	static const char *fb[3] = { "oxygen", "breeze", "breeze-dark" };
	struct spec *s = ecalloc(1, sizeof(*s));
	char sb[PATH_MAX], df[PATH_MAX], *ld, *pd, *cf, *id = 0, *hkp,
							*v[6] = { 0 };
	const char *lb, *pt;
	int i;
	*out = 0;
	s->name = copy_string(nm);
	if ((ld = scan_kde(c, 0, nm, 0))) {
		lb = pb(ld);
		s->lnf_id = copy_string(lb);
		I(SN(df, PATH_MAX, "%s/%s", ld, "contents/defaults"),
		  ini_r(df, 0, lk_ini, v, 6));
		pt = v[0];
		I(pt && EQ(pt, "default") &&
		          mkd_starts(lb, "org.kde.breeze") &&
		          !H("default", 1),
		  pt = "breeze");
		s->plasma_name = copy_string(pt ? pt : nm);
		s->color_name = v[1];
		s->icon_name = v[2];
		s->plasma_dir = scan_kde(c, 1, s->plasma_name, 0);
		s->color_file = scan_kde(c, 2, s->color_name, 0);
		s->icon_dir = scan_kde(c, 3, s->icon_name, 0);
		s->font = parse_kde_font_family(v[4] ? v[4] : v[5]);
		I(v[3],
		  s->deco_dir = fk2(c, v[3],
		                    mkd_starts(v[3], "__aurorae__svg__") ?
		                            v[3] + 16 :
		                            0,
		                    4));
		free(v[0]);
		free(v[3]);
		free(v[4]);
		free(v[5]);
		free(ld);
		*out = s;
		return 0;
	}
	if ((pd = scan_kde(c, 1, nm, 0))) {
		s->plasma_name = copy_string(pb(pd));
		s->plasma_dir = pd;
		s->color_file = fk2(c, nm, s->plasma_name, 2);
		s->color_name =
			s->color_file ?
				copy_string(scol(pb(s->color_file), sb)) :
				0;
		id = fk2(c, nm, s->plasma_name, 3);
		s->deco_dir = scan_kde(c, 4, nm, 0);
	} else if ((cf = scan_kde(c, 2, nm, 0))) {
		char cur_theme[256] = "oxygen";
		char *st_def[7] = { 0 };
		CFMutableDictionaryRef cdoc = NULL;
		if (c->cg && mkd_config_load(c->cg, &cdoc, NULL, 0) > 0 &&
		    cdoc)
			mkd_json_str(cdoc, "theme", cur_theme,
			             sizeof(cur_theme));
		if (cdoc)
			CFRelease(cdoc);
		if (c->cg && load_theme_def(c->cg, cur_theme, st_def)) {
			v[0] = st_def[2] ? copy_string(st_def[2]) : NULL;
			v[1] = st_def[4] ? copy_string(st_def[4]) : NULL;
			frv(st_def, 7);
		}
		s->scheme_only = 1;
		s->color_name = copy_string(scol(pb(cf), sb));
		s->color_file = cf;
		s->plasma_name = copy_string(v[0] ? v[0] : "oxygen");
		s->plasma_dir = scan_kde(c, 1, s->plasma_name, 0);
		id = scan_kde(c, 3, v[1], 0);
		frv(v, 2);
	} else {
		spec_free(s);
		return 1;
	}
	for (i = 0; i < 3 && !id; i++)
		id = scan_kde(c, 3, fb[i], 0);
	if (id) {
		s->icon_name = copy_string(
			EQ(pb(id), "oxygen-icons") ? "oxygen" : pb(id));
		s->icon_dir = id;
	}
	*out = s;
	return 0;
}
static int
ens_c(struct ctx *c, const char *nm, const char *ct, int k, char **o, int *dl)
{
	char *in = 0;
	int r;
	RV(!NE(nm) || *o, 0);
	r = fetch_kde(c, nm, ct, 0, dl, &in);
	return I(!r, *o = fk2(c, nm, in, k)), free(in), r < 0 ? -1 : 0;
}
static int
res_spec(const char *nm, struct ctx *c, int ft, int *dl, struct spec **pre,
         struct spec **out)
{
	struct spec *s = 0;
	char db[PATH_MAX], bn[256], *hkp, *in = 0, *sb, *dc;
	const char *lp = "libplasma";
	int got = 0, rc, fr;
	*out = 0;
	I(dl, *dl = 0);
	if (pre && *pre) {
		s = *pre;
		*pre = 0;
		free(s->name);
		s->name = copy_string(nm);
	} else if ((rc = res_loc(nm, c, &s))) {
		RV(!ft, 1);
		RV((fr = fetch_kde(c, nm, "722x104x112", 1, &got, &in)),
		   (free(in), fr < 0 ? fr : 1));
		I((rc = res_loc(nm, c, &s)) && NE(in),
		  rc = res_loc(in, c, &s));
		RV((free(in), rc), 1);
		free(s->name);
		s->name = copy_string(nm);
	}
	if (ft) {
		G(ens_c(c, s->plasma_name, "104", 1, &s->plasma_dir, &got) < 0,
		  fail);
		G(ens_c(c, s->color_name, "112", 2, &s->color_file, &got) < 0,
		  fail);
		G(ens_c(c, s->icon_name, "132", 3, &s->icon_dir, &got) < 0,
		  fail);
		G(s->plasma_dir && !H("breeze", 1) &&
		          fetch_tars(c, &lp, 1, &got),
		  fail);
	}
	if (!s->scheme_color_file && NE(s->color_name) && NE(s->color_file) &&
	    sfx(s->color_name, "dark", 1) && strlen(s->color_name) > 4) {
		snprintf(bn, 256, "%.*s", (int)(strlen(s->color_name) - 4),
		         s->color_name);
		sb = scan_kde(c, 2, bn, 0);
		if (sb && !EQ(sb, s->color_file)) {
			s->scheme_color_file = s->color_file;
			s->color_file = sb;
		} else {
			free(sb);
		}
	}
	if (c->deco) {
		G(!(dc = scan_kde(c, 4, c->deco, 0)) && ft &&
		          ens_c(c, c->deco, "717x114", 4, &dc, &got) < 0,
		  fail);
		EG(!dc, fail, "decoration not found: %s", c->deco);
		free(s->deco_dir);
		s->deco_dir = dc;
	} else if (!s->deco_dir && s->plasma_name) {
		s->deco_dir = scan_kde(c, 4, s->plasma_name, 0);
	}
	if (s->plasma_dir && hc(s->plasma_dir, "colors", 0))
		s->plasma_colors = pathf("%s/colors", s->plasma_dir);
	I(dl, *dl = got);
	I(ft && !got,
	  STEPF("Loading %s sources from %s...\n", nm,
	        dpath(c->vd && s->plasma_dir &&
	                              mkd_starts(s->plasma_dir, c->vd) ?
	                      c->vd :
	                      c->kd,
	              db)));
	*out = s;
	return 0;
fail:
	spec_free(s);
	return -1;
}
static int
swap_as(const struct ctx *c, const char *src)
{
	char st[PATH_MAX];
	int rc;
	RV(!SN(st, PATH_MAX, "%s/.assets-stage.%d", c->da, (int)getpid()), -1);
	mkdir_p(c->da);
	mkd_remove_tree(st, 0);
	return !CLCP(src, st) || (rc = cache_publish(st, c->as)) < 0 ?
	               (mkd_remove_tree(st, 0), -1) :
	               (I(rc > 0, mkd_remove_tree(st, 0)), 0);
}
static int
start_j(struct ex *x, struct vec *a, const char *lg, const char *lb,
        const char *tg)
{
	size_t i = x->n;
	int rc = 0;
	x->j[i].lb = lb;
	x->j[i].tg = tg;
	x->j[i].pid = 0;
	x->j[i].rc = 0;
	if (!SN(x->j[i].log, PATH_MAX, "%s/%s", x->st, lg)) {
		vfree(a);
		return -errf("%s failed for %s", lb, tg);
	}
	if (theme_exec_hook) {
		int fd = -1, sv = -1;
		if (!x->vb &&
		    (fd = open(x->j[i].log,
		               O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
		               0644)) >= 0) {
			fflush(stderr);
			if ((sv = dup(STDERR_FILENO)) >= 0)
				dup2(fd, STDERR_FILENO);
			close(fd);
		}
		x->j[i].pid = -1;
		x->j[i].rc =
			theme_exec_hook(vargv(a), x->ep, x->j[i].log, x->vb);
		if (sv >= 0) {
			fflush(stderr);
			dup2(sv, STDERR_FILENO);
			close(sv);
		}
		x->n++;
		vfree(a);
		return 0;
	}
	spawn_p(vargv(a), x->ep, x->j[i].log, x->vb, &x->j[i].pid) ?
		(void)(rc = -errf("%s failed for %s", lb, tg)) :
		(void)x->n++;
	vfree(a);
	return rc;
}
static int
wait_ex(struct ex *x)
{
	size_t i;
	int fl = 0;
	for (i = 0; i < x->n; i++) {
		int rc;
		CT(x->j[i].pid == 0);
		rc = x->j[i].pid < 0 ? x->j[i].rc : mkd_wait(x->j[i].pid, 0);
		I(rc,
		  (I(!x->vb, dump_log(x->j[i].log, 1)),
		   errf("%s failed for %s", x->j[i].lb, x->j[i].tg), fl = 1));
		x->j[i].pid = 0;
		unlink(x->j[i].log);
	}
	return fl ? -1 : 0;
}
static int
exp_assets(const struct ctx *c, const struct spec *s, const char *cdir)
{
	static const char *subs[9] = { "panel", "panel/solid", "dock",
	                               "tasks", "tabbar",      "buttons",
	                               "tray",  "icons",       "theme.meta" },
			  *bns[4] = { "panel-export", "tasks-export",
			              "buttons-export", "icon-export" },
			  drp[] = "MKD_LOOK_AND_FEEL=\0MKD_THEME=\0"
				  "MKD_COLOR_SCHEME=\0MKD_ICON_THEME=\0"
				  "MKD_ROOT=\0MKD_DATA_DIR=\0"
				  "MKD_VENDOR_DIR=\0";
	static const struct {
		int b, so, oi;
		const char *m, *l, *lb;
	} fr[4] = { { 0, 0, 0, "[1/5] Exporting panel frames...", ".panel.log",
	              "panel-export" },
	            { 0, 1, 1, 0, ".panel-solid.log", "panel-export solid" },
	            { 1, 0, 3, "[2/5] Exporting task frames...", ".tasks.log",
		      "tasks-export" },
	            { 1, 2, 4, 0, ".tabbar.log", "tasks-export tabbar" } };
	char bn[4][PATH_MAX], out[9][PATH_MAX], st[PATH_MAX], pc[PATH_MAX],
		src[PATH_MAX], *bd, *tb, *fb[4];
	struct ex x = { { { 0 } }, 0, 0, st, c->vb };
	struct vec env = { 0 }, a = { 0 };
	const char *fin = st,
		   *pin = s->plasma_dir ? s->plasma_dir : s->plasma_name,
		   *cf = s->color_file ? s->color_file : s->plasma_colors,
		   *pcol = !s->scheme_only && s->plasma_colors ?
		                   s->plasma_colors :
		                   cf,
		   *scol = s->scheme_color_file ? s->scheme_color_file : cf,
		   *nm, *dp;
	size_t i;
	int rc = -1, ok = 0, m, irc, k;
	RV(!c->as || !NE(pin),
	   -errf("missing data dir or theme: %s", s->name));
	for (i = 0; i < 4; i++) {
		nm = i == 2 && s->deco_dir ? "aurorae-export" : bns[i];
		RV(!SN(bn[i], PATH_MAX, "%s/build/%s", c->rt, nm) ||
		           ((i < 3 || s->icon_dir) && access(bn[i], X_OK)),
		   -errf("missing exporter under %s/build", c->rt));
	}
	RV(!SN(st, PATH_MAX, "%s/.stage.%d", c->da, (int)getpid()), -1);
	for (i = 0; i < 9; i++)
		RV(!SN(out[i], PATH_MAX, "%s/%s", st, subs[i]), -1);
	for (i = 0; environ[i]; i++) {
		for (dp = drp; *dp && !mkd_starts(environ[i], dp);
		     dp += strlen(dp) + 1)
			;
		I(!*dp, vpush(&env, environ[i]));
	}
	vpushf(&env, "MKD_ROOT=%s", c->rt);
	vpushf(&env, "MKD_DATA_DIR=%s", c->da);
	vpushf(&env, "MKD_VENDOR_DIR=%s", NV(c->vd));
	x.ep = vargv(&env);
	mkdir_p(c->da);
	mkd_remove_tree(st, 0);
	mkdir_p(st);
	for (i = 0; i < 4; i++) {
		I(fr[i].m, STEP(fr[i].m));
		vpush(&a, bn[fr[i].b]);
		I(fr[i].so == 1, vpush(&a, "--solid"));
		I(fr[i].so == 2, vpush(&a, "--tabbar"));
		mkd_vpushm((&a), "--data-dir", c->da, (char *)0);
		PCF(&a, c, pcol, scol);
		mkd_vpushm((&a), pin, out[fr[i].oi], (char *)0);
		G(start_j(&x, &a, fr[i].l, fr[i].lb, s->name) < 0, fail);
	}
	STEP("[3/5] Exporting window buttons...");
	vpush(&a, bn[2]);
	I(s->deco_dir, (PCF(&a, c, pcol, scol), vpush(&a, s->deco_dir)));
	vpush(&a, out[5]);
	I(!s->deco_dir && NE(cf),
	  (vpush(&a, cf),
	   I(NE(s->scheme_color_file), vpush(&a, s->scheme_color_file))));
	G(start_j(&x, &a, ".buttons.log",
	          s->deco_dir ? "aurorae-export" : "buttons-export",
	          s->deco_dir ? s->deco_dir : s->name) < 0,
	  fail);
	STEP("[4/5] Exporting tray and app icons...");
	if (s->icon_dir) {
		tb = mkd_resolve_icon_table(c->rt, s->icon_name,
		                             (const char *const *)c->dirs.v,
		                             c->dirs.n);
		I(tb && !mkd_stat_is(tb, S_IFREG), (free(tb), tb = 0));
		for (i = 0; i < 4; i++)
			fb[i] = scan_kde(c, (i < 2 ? 1 : 3),
			                 (i & 1 ? "oxygen" : "breeze"), 0);
		for (m = irc = 0; m < 2 && !irc; m++) {
			mkd_vpushm((&a), bn[3], (m ? "icons" : "tray"),
			            (char *)0);
			for (k = m; k < 2; k++) {
				const char *tg = k ? s->icon_dir : pin,
					   *ff = k ? "--fallback-icons" :
					             "--fallback-plasma",
					   *f0 = fb[k * 2],
					   *f1 = fb[k * 2 + 1];
				mkd_vpushm((&a), (k ? "--icons" : "--plasma"),
				            tg, (char *)0);
				I(f0 && !EQ(f0, tg),
				  mkd_vpushm((&a), ff, f0, (char *)0));
				I(f1 && !EQ(f1, tg) && (!f0 || !EQ(f1, f0)),
				  mkd_vpushm((&a), ff, f1, (char *)0));
			}
			I(m, (mkd_vpushm((&a), "--plasma", pin, (char *)0),
			      I(tb,
			        mkd_vpushm((&a), "--table", tb, (char *)0))));
			PCF(&a, c, pcol, scol);
			mkd_vpushm((&a), "--out", out[6 + m], (char *)0);
			irc = start_j(&x, &a, m ? ".icons.log" : ".tray.log",
			              m ? "icon-export icons" :
			                  "icon-export tray",
			              s->name);
		}
		free(tb);
		frv(fb, 4);
		G(irc < 0, fail);
	}
	G(wait_ex(&x) < 0, fail);
	if (SN(pc, PATH_MAX, "%s/%s", out[0], "plasmarc")) {
		ok = s->plasma_dir &&
		     SN(src, PATH_MAX, "%s/%s", s->plasma_dir, "plasmarc") &&
		     mkd_stat_is(src, S_IFREG) && !mkd_copy_tree(src, pc, 1);
		for (i = 0; !ok && i < c->dirs.n; i++)
			ok = SN(src, PATH_MAX, "%s/%s", c->dirs.v[i],
			        "plasma/desktoptheme/breeze/plasmarc") &&
			     mkd_stat_is(src, S_IFREG) &&
			     !mkd_copy_tree(src, pc, 1);
		I(!ok && c->vd &&
		          SN(src, PATH_MAX, "%s/%s", c->vd,
		             "libplasma/src/desktoptheme/breeze/plasmarc") &&
		          mkd_stat_is(src, S_IFREG),
		  ok = !mkd_copy_tree(src, pc, 1));
		I(!ok,
		  ok = !watomic(pc, "[BlurBehindEffect]\nenabled=true\n"));
	}
	EG(!ok || !CLCP(out[0], out[2]), fail, "stage dock assets failed");
	bd = pathf("name=%s\naccent=%s\ndecoration=%s\nversion=%s\n", s->name,
	           c->ha ? c->hex : "", NV(s->deco_dir), CACHE_TAG);
	ok = !watomic(out[8], bd);
	free(bd);
	EG(!ok, fail, "write theme.meta failed");
	I(cdir && (mkdir_p(c->ca), mkd_remove_tree(cdir, 0),
	           !rename(st, cdir)),
	  fin = cdir);
	I((rc = swap_as(c, fin)) < 0, errf("install assets failed"));
fail:
	return I(rc < 0, wait_ex(&x)), mkd_remove_tree(st, 0), vfree(&env),
	       rc;
}
static void
apply_theme_colors(const struct ctx *c, CFMutableDictionaryRef dict,
                   const char *tpl, const struct spec *s)
{
	static const char *mg[4] = { "Colors:Window", "Colors:View",
	                             "Colors:Selection", "WM" },
			  *mk[6] = { "BackgroundNormal",    "ForegroundNormal",
			             "BackgroundAlternate", "DecorationFocus",
			             "activeBackground",    "ForegroundLink" },
			  mp[31] = "\0\0\0\0\1\0\1\0\1\1\1\1\2\2\0\2\2\2\2\0\3"
				   "\2\3\4\2\0\5\3\2\1";
	static const double dk[3] = { 35. / 255, 38. / 255, 41. / 255 };
	const char *srcs[2];
	char *raw, *tx[2] = { 0 }, val[128];
	CFTypeRef tc;
	struct kde_rgb cr;
	double cols[4][3], lum;
	int have[4] = { 0 }, any = 0, k;
	size_t i, j;

	srcs[0] = s->scheme_only ?
	                  (s->scheme_color_file ? s->scheme_color_file :
	                                          s->color_file) :
	                  s->plasma_colors;
	srcs[1] = s->scheme_only ? s->plasma_colors : s->color_file;
	for (i = 0; i < 2; i++)
		I((tx[i] = NE(srcs[i]) && !(i && srcs[0] &&
		                            EQ(srcs[1], srcs[0])) ?
		                   read_text(srcs[i]) :
		                   0),
		  any = 1);
	for (j = 0; j < 10; j++)
		for (i = 0; i < 2; i++)
			I(tx[i] && (k = mp[j * 3], !have[k]) &&
			          kde_ini_get_buf(
					  tx[i], mg[(int)mp[j * 3 + 1]],
					  mk[(int)mp[j * 3 + 2]], val, 128) &&
			          kde_parse_color(val, &cr),
			  (cols[k][0] = cr.r / 255., cols[k][1] = cr.g / 255.,
			   cols[k][2] = cr.b / 255., have[k] = 1));
	free(tx[0]);
	free(tx[1]);
	if (any)
		I(!have[3] && have[1],
		  (memcpy(cols[3], cols[1], 24), have[3] = 1));
	else if ((NEQ(s->name, "oxygen") || NEQ(s->name, "org.kde.oxygen")) &&
	         mkd_stat_is(tpl, S_IFREG)) {
		raw = read_text(tpl);
		tc = raw ? json_decode(raw) : 0;
		free(raw);
		for (i = 0; IS_T(tc, Dictionary) && i < 4; i++)
			have[i] = copy_json_color(tc, cks[i], cols[i]);
		jfree(tc);
	}
	if (c->ha) {
		for (i = 0; i < 3; i++)
			cols[2][i] = c->rgb[i] / 255.;
		lum = .2126 * cols[2][0] + .7152 * cols[2][1] +
		      .0722 * cols[2][2];
		have[2] = have[3] = 1;
		for (i = 0; i < 3; i++)
			cols[3][i] = lum > .5 ? dk[i] : 1;
	}
	for (i = 0; i < 4; i++) {
		const void *ns[3];
		CFArrayRef ar;
		CFStringRef ks;
		CT(!have[i]);
		for (j = 0; j < 3; j++)
			ns[j] = CFNumberCreate(0, kCFNumberDoubleType,
			                       &cols[i][j]);
		ar = CFArrayCreate(0, ns, 3, &kCFTypeArrayCallBacks);
		ks = CFStringCreateWithCString(0, cks[i],
		                               kCFStringEncodingUTF8);
		CFDictionarySetValue(dict, ks, ar);
		CFRelease(ks);
		CFRelease(ar);
		for (j = 0; j < 3; j++)
			CFRelease(ns[j]);
	}
}
static int
upd_config_json(const struct ctx *c, const char *dst, const char *tpl_panel,
                const char *tpl_mb, const struct spec *s)
{
	CFMutableDictionaryRef root_doc = NULL, pdict = NULL;
	CFTypeRef cur, mb;
	char *raw, err[256];
	int wrap = dst && mkd_ends(dst, "/config.json", 0);

	RV(!NE(dst), 0);
	if (!wrap) {
		const char *sp = mkd_stat_is(dst, S_IFREG) ? dst : tpl_panel;
		RV(!(raw = read_text(sp)), errf("missing %s", sp));
		cur = json_decode(raw);
		free(raw);
		RV(!IS_T(cur, Dictionary),
		   (jfree(cur), errf("invalid JSON: %s", sp)));
		apply_theme_colors(c, (CFMutableDictionaryRef)cur, tpl_panel,
		                   s);
		if (mkd_json_save_file(dst, cur) < 0) {
			jfree(cur);
			return errf("write %s", dst);
		}
		jfree(cur);
		return 0;
	}
	if (mkd_json_load_dict(dst, &root_doc, err, sizeof(err)) < 0)
		return errf("%s", *err ? err : "cannot load config.json");
	cur = json_get(root_doc, "panel");
	if (IS_T(cur, Dictionary)) {
		pdict = (CFMutableDictionaryRef)cur;
	} else {
		pdict = CFDictionaryCreateMutable(
			NULL, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
		if (!pdict) {
			jfree(root_doc);
			return errf("out of memory");
		}
		mkd_json_set(root_doc, "panel", pdict);
		CFRelease(pdict);
	}
	apply_theme_colors(c, pdict, tpl_panel, s);
	mb = json_get(root_doc, "menubar");
	if (IS_T(mb, Dictionary))
		apply_theme_colors(c, (CFMutableDictionaryRef)mb, tpl_mb, s);
	mkd_json_set_str(root_doc, "theme", NV(s->name));
	if (mkd_config_save_path(dst, root_doc) < 0) {
		jfree(root_doc);
		return errf("write %s", dst);
	}
	jfree(root_doc);
	return 0;
}
static int
save_theme_def(const struct ctx *c, const struct spec *s)
{
	char path[PATH_MAX];
	CFMutableDictionaryRef d;
	int rc;

	if (!mkd_theme_file(c->cg, s->name, path, sizeof(path)))
		return errf("cannot resolve theme definition path");
	d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	                              &kCFTypeDictionaryValueCallBacks);
	if (!d)
		return errf("out of memory");
	mkd_json_set_str(d, "name", NV(s->name));
	mkd_json_set_str(d, "lookAndFeel", NV(s->lnf_id));
	mkd_json_set_str(d, "plasmaTheme", NV(s->plasma_name));
	mkd_json_set_str(d, "colorScheme", NV(s->color_name));
	mkd_json_set_str(d, "colorFile",
	                 s->color_file ? s->color_file : NV(s->plasma_colors));
	mkd_json_set_str(d, "iconTheme", NV(s->icon_name));
	mkd_json_set_str(d, "decoration", NV(s->deco_dir));
	mkd_json_set_str(d, "accent", c->ha ? c->hex : "");
	if (NE(s->font))
		mkd_json_set_str(d, "font", s->font);
	rc = mkd_json_save_file(path, d);
	CFRelease(d);
	return rc < 0 ? errf("write %s", path) : 0;
}
static int
load_theme_def(const char *settings, const char *name, char *out[7])
{
	static const char *const keys[7] = { "name",        "lookAndFeel",
	                                     "plasmaTheme", "colorScheme",
	                                     "iconTheme",   "decoration",
	                                     "accent" };
	char path[PATH_MAX], buf[PATH_MAX];
	CFMutableDictionaryRef d = NULL;
	size_t i;

	memset(out, 0, 7 * sizeof(*out));
	if (!mkd_theme_file(settings, name, path, sizeof(path)) ||
	    mkd_json_load_dict(path, &d, NULL, 0) <= 0 || !d) {
		jfree(d);
		return 0;
	}
	for (i = 0; i < 7; i++)
		if (mkd_json_str(d, keys[i], buf, sizeof(buf)))
			out[i] = copy_string(buf);
	CFRelease(d);
	return 1;
}
static void
list_saved_themes(const char *settings, struct vec *out)
{
	char dir[PATH_MAX];
	struct vec es = { 0 };
	size_t i, l;

	if (!mkd_theme_dir(settings, dir, sizeof(dir)) ||
	    mkd_list_entries(dir, &es, 0) != 0)
		return;
	for (i = 0; i < es.n; i++) {
		l = strlen(es.v[i]);
		if (l > 5 && !strcmp(es.v[i] + l - 5, ".json")) {
			char nm[256];
			snprintf(nm, sizeof(nm), "%.*s", (int)(l - 5),
			         es.v[i]);
			mkd_vec_add_unique(out, nm);
		}
	}
	vfree(&es);
	if (out->n > 1)
		qsort(out->v, out->n, sizeof(*out->v), mkd_name_cmp);
}
static int
reload_active_modules(const struct ctx *c, const struct spec *sp,
                      const char *tmp, int *reloaded, char *lg)
{
	static const char *const mk4[4] = { "background", "finder-icon",
	                                    "trash-icon", "folder-previews" };
	const char *am[7][2] = { { 0 } };
	char p[PATH_MAX], mt[PATH_MAX];
	int reload_icons = 0;
	int ls_on = c->ds && !NE(getenv("MKD_TEST_NO_MACH")) &&
	            !mkd_starts(c->ds, "/tmp/") &&
	            !mkd_starts(c->ds, "/private/tmp/") &&
	            !strstr(c->ds, "/mkd-cli-") &&
	            !strstr(c->ds, "/mkd-lifecycle-") &&
	            !strstr(c->ds, "/mkd-theme-");
	size_t ix, n = 0, v;

	if (SN(p, PATH_MAX, "%s/%s", c->ds, "panel") &&
	    (hc(p, "restore.pending", 0) ||
	     (SN(mt, PATH_MAX, "%s/%s", p, "host.pid") && ALV(mt)) ||
	     (SN(mt, PATH_MAX, "%s/%s", p, "menus.pid") && ALV(mt))))
		am[n++][0] = "-p";
	else if (hc(c->ds, "on/menu-bar", 0) ||
	         hc(c->ds, "menu-bar/restore.pending", 0))
		am[n++][0] = "-m";
	if (!n && ls_on && mkd_mach_service_alive("org.makde.panel.host"))
		am[n++][0] = "-p";
	for (ix = 0; ix < 4; ix++)
		I(SN(p, PATH_MAX, "on/%s-%s", ix < 3 ? "dock" : "finder",
		     mk4[ix]) &&
		          hc(c->ds, p, 0),
		  (am[n][0] = ix < 3 ? "-d" : "-f", am[n++][1] = mk4[ix]));
	I(hc(c->ds, "on/window-buttons", 0) ||
	          (SN(p, PATH_MAX, "%s/%s", c->ds, "window-buttons.pid") &&
	           ALV(p)) ||
	          (ls_on &&
	           SN(p, PATH_MAX, "org.makde.windowbuttons.%u",
	              (unsigned)getuid()) &&
	           mkd_mach_service_alive(p)),
	  am[n++][0] = "-b");
	reload_icons = !sp->scheme_only && mkd_config_icons_enabled(c->cg);
	if (n || reload_icons) {
		struct vec renv = { 0 }, rav = { 0 };
		char *const *ep;
		size_t ei;

		for (ei = 0; environ && environ[ei]; ei++)
			I(!mkd_starts(environ[ei], "MKD_NO_PROFILE="),
			  vpush(&renv, environ[ei]));
		vpush(&renv, "MKD_NO_PROFILE=1");
		ep = vargv(&renv);
		STEP("[5/5] Reloading active modules...");
		snprintf(lg, PATH_MAX, "%s/mkd-theme-reload-%d.log", tmp,
		         (int)getpid());
		vpush(&rav, c->sf);
		for (v = 0; v < 2; v++)
			for (ix = 0; ix < n; ix++) {
				vpush(&rav, am[ix][0]);
				if (am[ix][1])
					vpush(&rav, am[ix][1]);
				vpush(&rav, v ? "1" : "0");
			}
		if (reload_icons) {
			vpush(&rav, "-t");
			vpush(&rav, "-i");
			vpush(&rav, "1");
		}
		if (run_cmd_logged(vargv(&rav), ep, lg, c->vb)) {
			vfree(&rav);
			vfree(&renv);
			errf("reload active modules failed");
			return -1;
		}
		vfree(&rav);
		vfree(&renv);
		*reloaded = 1;
	}
	return 0;
}
int
mkd_theme_switch(const char *root, const char *self, const char *settings,
                 int argc, char **argv)
{
	static const char *rl[7] = { "panel",   "dock", "tasks", "tabbar",
	                             "buttons", "tray", "icons" };
	struct ctx c = { 0 };
	struct mkd_sb nm = { 0 };
	struct vec ls = { 0 };
	struct spec *sp = 0, *lsp = 0;
	const char *ar = 0, *e, *sb, *a, *tmp, *lnf, *pl, *sc, *ic, *cp, *ev,
		   *use_nm, *ck = 0;
	char dd[PATH_MAX], dr[1024], p[PATH_MAX], mt[PATH_MAX], db[PATH_MAX],
		td[PATH_MAX], lg[PATH_MAX] = "", ck_buf[PATH_MAX], ax[32] = "",
			      cur_theme[256] = "oxygen";
	char *st[7] = { 0 }, *lr[3] = { 0 }, *ld, *raw, *cdir = 0, *cc = 0;
	CFTypeRef cfg, pcfg;
	CFMutableDictionaryRef cdoc = NULL;
	double rgb[3];
	uint64_t t0;
	int md = 0, eo = 0, i, rc = 2, hu[7], any = 0, all = 1, oxy, ch,
	    dl = 0, rel = 0, rrc, cli_accent = 0, cli_deco = 0;
	size_t ix, j;
	c.nr = mkd_env_on("MKD_THEME_NO_RELOAD");
	c.vb = mkd_env_on("MKD_VERBOSE");
	for (i = 0; i < argc; i++) {
		const char *f;
		a = argv[i];
		if (eo || *a != '-' || !a[1]) {
			EG(md, bad, "unexpected argument '%s'", a);
			I(nm.len, mkd_sb_addc(&nm, ' '));
			mkd_sb_adds(&nm, a);
			continue;
		}
		CT(EQ(a, "--") && (eo = 1));
		if (a[1] == '-')
			EG(1, bad, "unknown option '%s'", a);
		for (f = a + 1; *f; f++) {
			if (*f == 'h')
				return mkd_sb_free(&nm), fputs(usg, stdout), 0;
			else if (*f == 'v')
				c.vb = 1;
			else if (*f == 'n')
				c.nr = 1;
			else if (*f == 'r')
				c.rb = 1;
			else if (*f == 's' || *f == 'l') {
				EG(md || nm.len, bad,
				   "unexpected argument '-%c'", *f);
				md = *f == 's' ? 1 : 2;
			} else if (*f == 'a' || *f == 'd') {
				const char *val = f[1] ? f + 1 : NULL;
				if (!val) {
					EG(i + 1 >= argc, bad,
					   "missing value: '-%c'", *f);
					val = argv[++i];
				}
				if (*f == 'a') {
					ar = val;
					cli_accent = 1;
				} else {
					c.deco = val;
					cli_deco = 1;
				}
				break;
			} else
				EG(1, bad, "unknown option '-%c'", *f);
		}
	}
	EG(ar && parse_accent_spec(ar, &c.ha, c.hex, c.rgb) < 0, bad,
	   "invalid -a '%s'", ar);
	e = NE(root) ? root : getenv("MKD_ROOT");
	c.rt = copy_string(NE(e) ? e : ".");
	sb = NE(self) ? self : getenv("MKD_SELF");
	if (!NE(sb) &&
	    ((SN(p, PATH_MAX, "%s/%s", c.rt, "mkd") && !access(p, X_OK)) ||
	     (SN(p, PATH_MAX, "%s/%s", c.rt, "build/mkd") &&
	      !access(p, X_OK))))
		sb = p;
	c.sf = copy_string(NE(sb) ? sb : "mkd");
	if (mkd_kde_data_dir(dd, PATH_MAX)) {
		c.da = copy_string(dd);
		c.kd = pathf("%s/kde", dd);
		c.as = pathf("%s/assets", dd);
		c.ca = pathf("%s/cache", dd);
	}
	c.cg = NE(settings)                 ? copy_string(settings) :
	       mkd_config_dir(p, sizeof(p)) ? copy_string(p) :
	                                      0;
	if (NE(e = getenv("MKD_MENU_CONFIG")))
		c.pj = copy_string(e);
	if (c.cg && mkd_config_file(c.cg, p, sizeof(p)) && !c.pj)
		c.pj = copy_string(p);
	tmp = mkd_tmpdir(td, PATH_MAX);
	c.ds = pathf("%s/makde", tmp);
	e = getenv("MKD_VENDOR_DIR");
	c.vd = e ? (NE(e) && mkd_dir_exists(e) ? copy_string(e) : 0) :
	           (SN(p, PATH_MAX, "%s/%s", c.rt, "vendor") &&
	                            mkd_dir_exists(p) ?
	                    copy_string(p) :
	                    0);
	I(NE(c.da), (I(SN(p, PATH_MAX, "%s/%s", c.da, "kde"),
	               mkd_vec_add_unique(&c.dirs, p)),
	             mkd_vec_add_unique(&c.dirs, c.da)));
	for (ix = 0; (rc = mkd_kde_search_dir(ix, dr, 1024)) >= 0; ix++)
		I(rc, mkd_vec_add_unique(&c.dirs, dr));
	I(SN(p, PATH_MAX, "%s/%s", c.rt, "../../share/makde") &&
	          mkd_dir_exists(p),
	  mkd_vec_add_unique(&c.dirs, p));
	if (md == 2) {
		puts(c.vb ? "Default:\n  oxygen" : "Default: oxygen");
		list_saved_themes(c.cg, &ls);
		I(c.vb || ls.n, printf(c.vb ? "Configured themes:\n" :
		                              "Configured themes: "));
		I(c.vb && !ls.n, puts("  (none)"));
		for (j = 0; j < ls.n; j++)
			printf(c.vb ? "  %s\n" : (j ? ", %s" : "%s"), ls.v[j]);
		I(!c.vb && ls.n, putchar('\n'));
		vfree(&ls);
		for (ix = 0; ix < 5; ix++) {
			scan_kde(&c, (int)ix, 0, &ls);
			I(ls.n > 1,
			  qsort(ls.v, ls.n, sizeof(*ls.v), mkd_name_cmp));
			I(c.vb || ls.n,
			  printf(c.vb ? "%s:\n" : "%s: ", kk[ix].t));
			I(c.vb && !ls.n, puts("  (none)"));
			for (j = 0; j < ls.n; j++)
				printf(c.vb ? "  %s\n" : (j ? ", %s" : "%s"),
				       ls.v[j]);
			I(!c.vb && ls.n, putchar('\n'));
			vfree(&ls);
		}
		rc = 0;
		goto done;
	}
	if (md == 1 || !nm.len) {
		if (mkd_config_load(c.cg, &cdoc, NULL, 0) > 0 && cdoc) {
			mkd_json_str(cdoc, "theme", cur_theme,
			             sizeof(cur_theme));
			jfree(cdoc);
		}
		load_theme_def(c.cg, cur_theme, st);
		lnf = PK("MKD_LOOK_AND_FEEL", st[1], "", "org.kde.oxygen");
		I((ld = scan_kde((&c), 0, lnf, 0)),
		  (I(SN(p, PATH_MAX, "%s/%s", ld, "contents/defaults"),
		     ini_r(p, 0, lk_ini, lr, 3)),
		   free(ld)));
		pl = PK("MKD_THEME", st[2], lr[0], "oxygen");
		sc = PK("MKD_COLOR_SCHEME", st[3], lr[1], "OxygenDark");
		ic = PK("MKD_ICON_THEME", st[4], lr[2], "oxygen");
		for (ix = 0; ix < 7; ix++) {
			hu[ix] = hc(c.as, rl[ix], 1);
			any |= hu[ix];
			all &= hu[ix];
		}
		printf("Theme: %s\nLook-and-Feel: %s\nPlasma theme: %s\n"
		       "Color scheme: %s\nIcon theme: %s\n",
		       NE(st[0]) ? st[0] : cur_theme, lnf, pl, sc, ic);
		I(NE(st[5]), printf("Decoration: %s\n", st[5]));
		I(NE(st[6]), printf("Accent: %s\n", st[6]));
		printf("Assets: %s (%s)\n", NV(c.as),
		       all ? "installed" :
		       any ? "partial" :
		             "not installed");
		if (c.vb) {
			SN(p, PATH_MAX, "%s/%s", c.rt, "config/panel.json");
			cp = c.pj && mkd_stat_is(c.pj, S_IFREG) ? c.pj : p;
			raw = read_text(cp);
			cfg = raw ? json_decode(raw) : 0;
			pcfg = IS_T(json_get(cfg, "panel"), Dictionary) ?
			               json_get(cfg, "panel") :
			               cfg;
			for (ix = 0; ix < 7; ix++)
				printf("  %s: %s/%s (%s)\n", rl[ix], NV(c.as),
				       rl[ix],
				       hu[ix] ? "installed" : "missing");
			printf("Config: %s\n", cp);
			for (ix = 0; ix < 4; ix++)
				copy_json_color(pcfg, cks[ix], rgb) ?
					printf("  %s: [%.4g, %.4g, %.4g]\n",
					       cks[ix], rgb[0], rgb[1],
					       rgb[2]) :
					printf("  %s: unset\n", cks[ix]);
			jfree(cfg);
			free(raw);
		}
		frv(lr, 3);
		frv(st, 7);
		rc = 0;
		goto done;
	}
	t0 = mkd_now_ms();
	rc = 1;
	use_nm = nm.data;
	if (load_theme_def(c.cg, nm.data, st)) {
		if (!cli_accent && NE(st[6]))
			(void)parse_accent_spec(st[6], &c.ha, c.hex, c.rgb);
		if (!cli_deco && NE(st[5]))
			c.deco = st[5];
	}
	oxy = NEQ(use_nm, "oxygen") || NEQ(use_nm, "org.kde.oxygen");
	if (!res_loc(nm.data, &c, &lsp))
		ck = NE(lsp->lnf_id)      ? lsp->lnf_id :
		     NE(lsp->plasma_name) ? lsp->plasma_name :
		                            lsp->color_name,
		I(NE(ck) && NEQ(nm.data, ck),
		  (snprintf(ck_buf, sizeof(ck_buf), "%s", ck),
		   use_nm = ck_buf)),
		cdir = theme_cdir(&c, NE(ck) ? ck : use_nm),
		I(!c.rb && !cache_ready(cdir) && NE(ck) && !NEQ(nm.data, ck) &&
		          (cc = theme_cdir(&c, nm.data)),
		  cache_ready(cc) ? (free(cdir), cdir = cc) : (void)free(cc));
	else
		cdir = theme_cdir(&c, use_nm);
	ch = !c.rb && cache_ready(cdir);
	if (ch) {
		STEPF("Loading theme %s from %s...\n", use_nm,
		      dpath(c.da, db));
		EG(swap_as(&c, cdir) < 0, sw_out, "load cached assets");
		if (res_spec(use_nm, &c, 0, &dl, &lsp, &sp)) {
			sp = ecalloc(1, sizeof(*sp));
			sp->name = copy_string(use_nm);
			if (oxy) {
				sp->lnf_id = copy_string("org.kde.oxygen");
				sp->plasma_name = copy_string("oxygen");
				sp->color_name = copy_string("OxygenDark");
				sp->icon_name = copy_string("oxygen");
			}
		}
	} else {
		EG((rrc = res_spec(use_nm, &c, 1, &dl, &lsp, &sp)) > 0, sw_out,
		   "unknown theme: %s", use_nm);
		G(rrc < 0 || exp_assets(&c, sp, cdir) < 0, sw_out);
	}
	STEP("[5/5] Applying theme...");
	EG(!NE(c.pj), sw_out, "no config.json");
	G(!SN(p, PATH_MAX, "%s/%s", c.rt, "config/panel.json") ||
	          !SN(mt, PATH_MAX, "%s/%s", c.rt, "config/menubar.json") ||
	          upd_config_json(&c, c.pj, p, mt, sp) ||
	          save_theme_def(&c, sp),
	  sw_out);
	if (!c.nr && reload_active_modules(&c, sp, tmp, &rel, lg) < 0)
		goto sw_out;
	I(c.ha, snprintf(ax, 32, " (accent %s)", c.hex));
	STEPF("Theme: %s%s%s (%.2fs)\n", sp->name, ax,
	      rel ? " (reloaded)" : "", (double)(mkd_now_ms() - t0) / 1000.);
	rc = 0;
sw_out:
	if (*lg)
		unlink(lg);
	frv(st, 7);
	spec_free(lsp);
	spec_free(sp);
	free(cdir);
done:
	if (c.curl)
		curl_easy_cleanup(c.curl);
	free(c.rt);
	free(c.sf);
	free(c.da);
	free(c.kd);
	free(c.as);
	free(c.ca);
	free(c.cg);
	free(c.pj);
	free(c.ds);
	free(c.vd);
	vfree(&c.dirs);
bad:
	return mkd_sb_free(&nm), rc;
}
