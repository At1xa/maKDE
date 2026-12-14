/* Switch, list or inspect KDE Plasma themes and cached runtime assets. */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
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
#include "kde-core.h"
#include "panel/process.h"
#include "theme-switch.h"
#include "theme.h"
#include "util.h"
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define CACHE_TAG "v6.8.4-16b"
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
#define WS(p) ((p) += strspn((p), " \t\n\r"))
#define JDG(p) \
        (isdigit((unsigned char)*(p)) && ((p) += strspn((p), "0123456789"), 1))
#define sfx mak4_ends
#define CLCP(s, d) \
        (!clonefile((s), (d), 0) || !mak4_copy_tree(((s)), ((d)), 1))
#define NV(s) ((s) ? (s) : "")
#define ALV(p) (mak4_panel_alive(p) > 0)
#define PCF(a, c, p, s)                                                     \
        (I(NE(p), mak4_vpushm(((a)), "--colors", ((p)), (char *)0)),        \
         I(NE(s), mak4_vpushm(((a)), "--scheme-colors", ((s)), (char *)0)), \
         I((c)->ha, mak4_vpushm(((a)), "--accent", ((c)->hex), (char *)0)))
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
	char *rt, *sf, *da, *kd, *as, *ca, *st, *cg, *pj, *mj, *ds, *vd,
		hex[8];
	struct vec dirs;
	const char *deco;
	int ha, rgb[3], vb, nr, rb;
};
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
	free(s);
}
struct ex {
	struct {
		pid_t pid;
		char log[PATH_MAX];
		const char *lb, *tg;
	} j[6];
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
static const char *const lk_ini[8] = { "plasmarc][Theme",
                                       "name",
                                       "kdeglobals][General",
                                       "ColorScheme",
                                       "kdeglobals][Icons",
                                       "Theme",
                                       "kwinrc][org.kde.kdecoration2",
                                       "theme" };
static const char usg[] =
	"usage: mak4 -t [-v] [-s | --list | <name>] [--accent <spec>]\n"
	"               [--decoration <name>] [--no-reload] [--rebuild]\n"
	"   or: mak4 -t --icons [1 | 0 | -s] [NAME...]\n";
static int
errf(const char *f, ...)
{
	va_list ap;
	fputs("mak4 -t: ", stderr);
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
	       (w ? mak4_dir_exists(b) : mak4_stat_is(b, S_IFREG));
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
	I(SN(d, PATH_MAX, "%s", p) && mak4_parent_dir(d), mkdir_p(d));
	return mak4_write_atomic(p, t, strlen(t), 0644);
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
	RV(!mak4_dir_exists(s) || (mkdir_p(d), mak4_list_entries(s, &es, 0)),
	   -1);
	for (i = 0; i < es.n && !rc; i++) {
		CT(ign(e = es.v[i]));
		rc = !SN(sp, PATH_MAX, "%s/%s", s, e) ||
		                     !SN(dp, PATH_MAX, "%s/%s", d, e) ||
		                     lstat(sp, &st) < 0 ||
		                     (S_ISDIR(st.st_mode) ?
		                              copy_pkg(sp, dp) :
		                              mak4_copy_tree(sp, dp, 1)) < 0 ?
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
	int q = !vb && lg, fd = MAK4_FD_INHERIT, er;
	RV(q && (fd = open(lg, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
	                   0644)) < 0,
	   (er = errno, fprintf(stderr, "%s: %s\n", av[0], strerror(er)), er));
	*pid = mak4_spawn_env(av, ep, MAK4_FD_NULL, fd, fd, 0),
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
	RV(spawn_p(av, ep, lg, vb, &pid), 127);
	I((rc = mak4_wait(pid, 0)) && !vb, dump_log(lg, 0));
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
static unsigned
jhex4(const char *s)
{
	unsigned v = 0, c;
	int i;
	for (i = 0; i < 4; i++) {
		RV(!isxdigit((int)(c = (unsigned char)s[i])), 0x10000);
		v = (v << 4) | (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
	}
	return v;
}
static CFStringRef
jstr(const char **pp)
{
	static const char es[] = "\"\\/bfnrt", ev[] = "\"\\/\b\f\n\r\t";
	static const unsigned char uh[5] = { 0, 0, 0xC0, 0xE0, 0xF0 };
	const char *p = *pp, *e;
	struct mak4_sb b = { 0 };
	CFStringRef s = 0;
	unsigned u, u2;
	char utf[4];
	int n, k;
	RV(*p++ != '"', 0);
	while (*p && *p != '"') {
		G((unsigned char)*p < 0x20, fail);
		CT(*p != '\\' && (mak4_sb_addc(&b, *p++), 1));
		CT(*++p && (e = strchr(es, *p)) &&
		   (mak4_sb_addc(&b, ev[e - es]), p++, 1));
		G(*p++ != 'u' || (u = jhex4(p)) > 0xFFFF ||
		          (u & 0xFC00) == 0xDC00,
		  fail);
		p += 4;
		if ((u & 0xFC00) == 0xD800) {
			G(p[0] != '\\' || p[1] != 'u' ||
			          (u2 = jhex4(p + 2)) > 0xFFFF ||
			          (u2 & 0xFC00) != 0xDC00,
			  fail);
			p += 6;
			u = 0x10000 + ((u - 0xD800) << 10) + (u2 - 0xDC00);
		}
		n = 1 + (u >= 0x80) + (u >= 0x800) + (u >= 0x10000);
		for (k = n; --k; u >>= 6)
			utf[k] = (char)(0x80 | (u & 63));
		utf[0] = (char)(uh[n] | u);
		mak4_sb_add(&b, utf, (size_t)n);
	}
	G(*p != '"', fail);
	s = CFStringCreateWithBytes(0, (const UInt8 *)NV(b.data),
	                            (CFIndex)b.len, kCFStringEncodingUTF8, 0);
	*pp = p + 1;
fail:
	return mak4_sb_free(&b), s;
}
static CFTypeRef
jval(const char **pp, int dep)
{
	const char *p = *pp, *s;
	char *e;
	double num;
	CFTypeRef c, v;
	CFStringRef k;
	int ob, cl;
	WS(p);
	RV(dep > 64 || !*p, 0);
	RV(*p == '"', (*pp = p, jstr(pp)));
	RV(!strncmp(p, "true", 4) || !strncmp(p, "null", 4),
	   (*pp = p + 4, CFRetain(*p == 't' ? (CFTypeRef)kCFBooleanTrue :
	                                      (CFTypeRef)kCFNull)));
	RV(!strncmp(p, "false", 5), (*pp = p + 5, CFRetain(kCFBooleanFalse)));
	if (*p != '{' && *p != '[') {
		s = p;
		p += *p == '-';
		RV((*p == '0' ? (p++, 0) : !JDG(p)) ||
		           (*p == '.' && (++p, !JDG(p))) ||
		           ((*p == 'e' || *p == 'E') &&
		            (p += 1 + (p[1] == '+' || p[1] == '-'), !JDG(p))),
		   0);
		errno = 0;
		num = strtod(s, &e);
		RV(errno || e != p || !isfinite(num), 0);
		*pp = p;
		return CFNumberCreate(0, kCFNumberDoubleType, &num);
	}
	ob = *p++ == '{', cl = ob ? '}' : ']';
	c = ob ? (CFTypeRef)CFDictionaryCreateMutable(
			 0, 0, &kCFTypeDictionaryKeyCallBacks,
			 &kCFTypeDictionaryValueCallBacks) :
	         (CFTypeRef)CFArrayCreateMutable(0, 0, &kCFTypeArrayCallBacks);
	RV(!c, 0);
	for (WS(p); *p != cl; WS(p)) {
		k = 0;
		RV((ob && (!(k = jstr(&p)) || (WS(p), *p++ != ':'))) ||
		           !(v = jval(&p, dep + 1)),
		   (jfree(k), CFRelease(c), (CFTypeRef)0));
		ob ? (CFDictionarySetValue((CFMutableDictionaryRef)c, k, v),
		      CFRelease(k)) :
		     CFArrayAppendValue((CFMutableArrayRef)c, v);
		if (CFRelease(v), WS(p), *p == cl)
			break;
		RV(*p++ != ',' || (WS(p), *p == cl),
		   (CFRelease(c), (CFTypeRef)0));
	}
	*pp = p + 1;
	return c;
}
static CFTypeRef
json_decode(const char *t)
{
	const char *p = t;
	CFTypeRef v;
	RV(!t || !(v = jval(&p, 0)), 0);
	return WS(p), *p ? (CFRelease(v), (CFTypeRef)0) : v;
}
static int
cfstr_cmp(const void *a, const void *b)
{
	return (int)CFStringCompare(*(const CFStringRef *)a,
	                            *(const CFStringRef *)b, 0);
}
static void
jenc_str(CFStringRef s, struct mak4_sb *o)
{
	static const char ec[] = "\"\\\b\f\n\r\t", ev[] = "\"\\bfnrt";
	CFIndex n = CFStringGetLength(s) * 4 + 1;
	char *b = emalloc((size_t)n), *p;
	const char *e;
	I(!CFStringGetCString((CFStringRef)s, b, (CFIndex)n,
	                      kCFStringEncodingUTF8),
	  *b = 0);
	for (mak4_sb_addc(o, '"'), p = b; *p; p++)
		(e = strchr(ec, *p)) ?
			mak4_sb_addf(o, "\\%c", ev[e - ec]) :
		(unsigned char)*p < 0x20 ?
			mak4_sb_addf(o, "\\u%04x", (unsigned char)*p) :
			mak4_sb_addc(o, *p);
	mak4_sb_addc(o, '"');
	free(b);
}
static void
json_encode_cf(CFTypeRef v, struct mak4_sb *o, int ind)
{
	CFIndex i, n;
	CFStringRef *ks = 0;
	double num = 0;
	int ob;
	if (!v || IS_T(v, Null) || IS_T(v, Boolean))
		return mak4_sb_adds(o, !v || IS_T(v, Null) ? "null" :
		                       CFBooleanGetValue((CFBooleanRef)v) ?
		                                             "true" :
		                                             "false");
	if (IS_T(v, Number)) {
		CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType, (&num));
		return mak4_sb_addf(o, "%.16g", num);
	}
	if (IS_T(v, String))
		return jenc_str((CFStringRef)v, o);
	if (!IS_T(v, Array) && !IS_T(v, Dictionary))
		return;
	ob = IS_T(v, Dictionary),
	n = ob ? CFDictionaryGetCount((CFDictionaryRef)v) :
	         CFArrayGetCount((CFArrayRef)v);
	if (!n)
		return mak4_sb_adds(o, ob ? "{}" : "[]");
	I(ob, (ks = emalloc((size_t)n * sizeof(*ks)),
	       CFDictionaryGetKeysAndValues((CFDictionaryRef)v,
	                                    (const void **)ks, 0),
	       qsort(ks, (size_t)n, sizeof(*ks), cfstr_cmp)));
	for (mak4_sb_adds(o, ob ? "{\n" : "[\n"), i = 0; i < n; i++) {
		mak4_sb_addf(o, "%*s", ind + 2, "");
		I(ob, (jenc_str(ks[i], o), mak4_sb_adds(o, " : ")));
		json_encode_cf(
			ob ? CFDictionaryGetValue((CFDictionaryRef)v, ks[i]) :
			     CFArrayGetValueAtIndex((CFArrayRef)v, i),
			o, ind + 2);
		mak4_sb_adds(o, i + 1 < n ? ",\n" : "\n");
	}
	mak4_sb_addf(o, "%*s%c", ind, "", ob ? '}' : ']');
	free(ks);
}
static CFTypeRef
json_get(CFTypeRef o, const char *k)
{
	CFStringRef s;
	CFTypeRef v = 0;
	RV(!IS_T(o, Dictionary) || !k, 0);
	I((s = CFStringCreateWithCString(0, k, kCFStringEncodingUTF8)),
	  (v = CFDictionaryGetValue((CFDictionaryRef)o, s), CFRelease(s)));
	return v;
}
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
	RV(k == 2, mak4_stat_is(p, S_IFREG));
	for (q = mak4_dir_exists(p) && (unsigned)k < 5 ? tb[k] : ""; *q;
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
						mak4_vec_add_unique(out,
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
			   !mak4_dir_exists(dr) ||
			   mak4_list_entries(dr, &es, drf) < 0);
			for (m = 0; m < es.n && !hit; m++) {
				e = es.v[m];
				CT((sk && EQ(e, sk)) ||
				   !SN(cd, PATH_MAX, "%s/%s", dr, e) ||
				   !item_ok(k, cd));
				if (out) {
					I(k != 2 || sfx(e, ".colors", 1),
					  mak4_vec_add_unique(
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
#define cache_ready(d)                                                  \
        ((d) && mak4_dir_exists(d) && hc((d), "panel/pieces.tsv", 0) && \
         hc((d), "tasks/pieces.tsv", 0) &&                              \
         hc((d), "buttons/close_active@2x.png", 0) &&                   \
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
	if (mak4_list_entries(dir, &es, 0))
		return;
	for (i = 0; i < es.n && !hm; i++)
		hm = mak4_starts(es.v[i], "metadata.") && hc(dir, es.v[i], 0);
	pdt = hc(dir, "widgets", 1) || hc(dir, "solid", 1) ||
	      (hc(dir, "colors", 0) && (hm || hc(dir, "plasmarc", 0) || idt));
	if (hc(dir, "contents/defaults", 0)) {
		I(mak4_starts(dn, "org.kde.breeze") && !sfx(dn, ".desktop", 0),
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
			          mak4_stat_is(sp, S_IFREG) &&
			          SN(dp, PATH_MAX, "%s/%s", cr, es.v[i]) &&
			          (mkdir_p(cr), !mak4_copy_tree(sp, dp, 1)) &&
			          !w->sl[2],
			  w->sl[2] = copy_string(scol(es.v[i], sb)));
	if (su) {
		I(SN(sp, PATH_MAX, "%s/%s", w->kd, su) &&
		          SN(dp, PATH_MAX, "%s/%s", sp, nm) &&
		          (mkdir_p(sp), mak4_remove_tree(dp, 0),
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
			          mak4_dir_exists(sp),
			  walk_pkg(sp, dep + 1, cdt, w));
		return vfree(&es);
	}
	G(!SN(dp, PATH_MAX, "%s", dir) ||
	          !SN(ds[0], PATH_MAX, "%s/%s", w->kd, "icons/breeze") ||
	          !SN(ds[1], PATH_MAX, "%s/%s", w->kd, "icons/breeze-dark"),
	  done);
	I(!mak4_parent_dir(dp), snprintf(dp, PATH_MAX, "."));
	s = SN(sp, PATH_MAX, "%s/%s", dp, "icons-dark") &&
	                    mak4_dir_exists(sp) ?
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
		           mak4_stat_is(sb, S_IFREG))
			ok = !mak4_copy_tree(sb, cr, 1);
		for (i = 0; i < 8; i++)
			I(SN(sb, PATH_MAX, "%s/%s", ((i & 1) ? dir : dp),
			     lc[i >> 1]) &&
			          mak4_stat_is(sb, S_IFREG) &&
			          SN(cr, PATH_MAX, "%s/%s", ds[j], lc[i >> 1]),
			  mak4_copy_tree(sb, cr, 1));
	}
	free(cm);
	for (i = 0; i < es.n && ok; i++)
		I(!ign(es.v[i]) && SN(sb, PATH_MAX, "%s/%s", dir, es.v[i]) &&
		          mak4_dir_exists(sb),
		  ok = SN(cr, PATH_MAX, "%s/%s", ds[0], es.v[i]) &&
		       !copy_pkg(sb, cr));
	I(ok && (!s || !mak4_dir_exists(s) || copy_pkg(s, ds[1]) >= 0) &&
	          !w->sl[4],
	  w->sl[4] = copy_string("breeze"));
done:
	vfree(&es);
}
static int
dl_inst(const char *url, const char *file, const char *fn, const char *kd,
        const char *msg, char **inst)
{
	const char *bs, *on = 0;
	char st[PATH_MAX], sb[PATH_MAX], cr[PATH_MAX], dp[PATH_MAX],
		fm[PATH_MAX], h[512], *dl, *pkg, *ex = 0, *fb = 0;
	struct pkg_walk w = { 0 };
	struct vec es;
	int kind = 0, rc = -1, ix, uz, fd, tty = isatty(1);
	size_t i, nr = 0, bl, el;
	ssize_t n;
	I(inst, *inst = 0);
	RV(!(dl = mak4_mktemp(0, "mak4-dl", 1)), -errf("mktemp failed"));
	pkg = pathf("%s/%s", dl, file);
	STEPF("Downloading %s...\n", msg);
	EG(run_cmd_logged((char *[]){ "curl", tty ? "-fSL" : "-fsSL", "-o",
	                              pkg, (char *)url,
	                              tty ? "--progress-bar" : 0, 0 },
	                  0, 0, 1),
	   out, "download %s", url);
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
		          (mkdir_p(cr), !mak4_copy_tree(pkg, dp, 1)),
		  (I(inst, *inst = copy_string(scol(fm, sb))), rc = 0));
		goto done;
	}
	G(!(ex = mak4_mktemp(0, "mak4-pkg", 1)), done);
	uz = kind == 1 && in_path("unzip");
	G(run_cmd_logged((char *[]){ uz ? "unzip" : "tar", uz ? "-q" : "-xf",
	                             pkg, uz ? "-d" : "-C", ex, 0 },
	                 0, 0, 0),
	  done);
	snprintf(st, PATH_MAX, "%s", ex);
	if (!mak4_list_entries(ex, &es, 0)) {
		for (i = 0; i < es.n; i++)
			I(!ign(es.v[i]), (on = es.v[i], nr++));
		I(nr == 1 && on && SN(st, PATH_MAX, "%s/%s", ex, on) &&
		          !mak4_dir_exists(st),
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
	return free(fb), I(ex, (mak4_remove_tree(ex, 0), free(ex))),
	       mak4_remove_tree(dl, 0), free(pkg), free(dl), rc;
}
static int
fetch_tars(const struct ctx *c, const char *const *pk, size_t n, int *dl)
{
	char db[PATH_MAX], msg[256];
	const struct kde_source *s;
	size_t i;
	RV(!n, 0);
	STEPF("Checking KDE sources in %s...\n", dpath(c->kd, db));
	for (i = 0; i < n; i++) {
		RV(!(s = find_tarball(pk[i])) || !c->kd || !in_path("curl"),
		   -errf("cannot download %s", pk[i]));
		snprintf(msg, 256, "%s %s from invent.kde.org", s->name,
		         s->ver);
		RV(dl_inst(s->url, "archive.tar.gz",
		           EQ(pk[i], "oxygen-icons") ? "oxygen.tar.gz" : pk[i],
		           c->kd, msg, 0),
		   -1);
	}
	I(dl, *dl = 1);
	return 0;
}
static int
fetch_kde(const struct ctx *c, const char *nm, const char *ct, int strict,
          int *dl, char **inst)
{
	const char *su = getenv("MAK4_KDE_STORE_URL"), *bs, *q, *nd2[3],
		   *onm = 0, *cn, *sn, *pv, *cv;
	struct mak4_sb enc = { 0 };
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
	RV(!c->kd || !in_path("curl"), -errf("curl and data dir required"));
	for (mak4_sb_adds(&enc, ""), up = (const unsigned char *)nm; *up; up++)
		isalnum(*up) || strchr("-_.~", *up) ?
			mak4_sb_addc(&enc, (char)*up) :
			mak4_sb_addf(&enc, "%%%02X", *up);
	u = pathf(
		"%s?categories=%s&search=%s&sortmode=high&pagesize=20&format="
		"json",
		NE(su) ? su : "https://api.kde-look.org/ocs/v1/content/data",
		ct, enc.data);
	mak4_sb_free(&enc);
	RV(mak4_capture((char *[]){ "curl", "-fsSL", u, 0 }, 0, 0, &raw) ||
	           !raw,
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
	rc = dl_inst(lk, fm, fm, c->kd, msg, inst);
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
static int
res_loc(const char *nm, const struct ctx *c, struct spec **out)
{
	static const char *fb[3] = { "oxygen", "breeze", "breeze-dark" },
			  *tk[2] = { "plasma_theme", "icon_theme" };
	struct spec *s = ecalloc(1, sizeof(*s));
	char sb[PATH_MAX], df[PATH_MAX], *ld, *pd, *cf, *id = 0, *hkp,
							*v[4] = { 0 };
	const char *lb, *pt;
	int i;
	*out = 0;
	s->name = copy_string(nm);
	if ((ld = scan_kde(c, 0, nm, 0))) {
		lb = pb(ld);
		s->lnf_id = copy_string(lb);
		I(SN(df, PATH_MAX, "%s/%s", ld, "contents/defaults"),
		  ini_r(df, 0, lk_ini, v, 4));
		pt = v[0];
		I(pt && EQ(pt, "default") &&
		          mak4_starts(lb, "org.kde.breeze") &&
		          !H("default", 1),
		  pt = "breeze");
		s->plasma_name = copy_string(pt ? pt : nm);
		s->color_name = v[1];
		s->icon_name = v[2];
		s->plasma_dir = scan_kde(c, 1, s->plasma_name, 0);
		s->color_file = scan_kde(c, 2, s->color_name, 0);
		s->icon_dir = scan_kde(c, 3, s->icon_name, 0);
		I(v[3],
		  s->deco_dir = fk2(c, v[3],
		                    mak4_starts(v[3], "__aurorae__svg__") ?
		                            v[3] + 16 :
		                            0,
		                    4));
		free(v[0]);
		free(v[3]);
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
		ini_r(c->st, "Theme", tk, v, 2);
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
ens_c(const struct ctx *c, const char *nm, const char *ct, int k, char **o,
      int *dl)
{
	char *in = 0;
	int r;
	RV(!NE(nm) || *o, 0);
	r = fetch_kde(c, nm, ct, 0, dl, &in);
	return I(!r, *o = fk2(c, nm, in, k)), free(in), r < 0 ? -1 : 0;
}
static int
res_spec(const char *nm, const struct ctx *c, int ft, int *dl,
         struct spec **pre, struct spec **out)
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
	                              mak4_starts(s->plasma_dir, c->vd) ?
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
	mak4_remove_tree(st, 0);
	return !CLCP(src, st) || (rc = cache_publish(st, c->as)) < 0 ?
	               (mak4_remove_tree(st, 0), -1) :
	               (I(rc > 0, mak4_remove_tree(st, 0)), 0);
}
static int
start_j(struct ex *x, struct vec *a, const char *lg, const char *lb,
        const char *tg)
{
	size_t i = x->n;
	int rc = 0;
	x->j[i].lb = lb, x->j[i].tg = tg, x->j[i].pid = 0,
	!SN(x->j[i].log, PATH_MAX, "%s/%s", x->st,
	    lg) || spawn_p(vargv(a), x->ep, x->j[i].log, x->vb, &x->j[i].pid) ?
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
		CT(x->j[i].pid <= 0);
		I(mak4_wait(x->j[i].pid, 0),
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
	static const char *subs[8] = { "panel", "panel/solid", "dock",
	                               "tasks", "buttons",     "tray",
	                               "icons", "theme.meta" },
			  *bns[4] = { "panel-export", "tasks-export",
			              "buttons-export", "icon-export" },
			  drp[] = "MAK4_LOOK_AND_FEEL=\0MAK4_THEME=\0"
				  "MAK4_COLOR_SCHEME=\0MAK4_ICON_THEME=\0"
				  "MAK4_ROOT=\0MAK4_DATA_DIR=\0"
				  "MAK4_VENDOR_DIR=\0";
	static const struct {
		int b, so, oi;
		const char *m, *l, *lb;
	} fr[3] = { { 0, 0, 0, "[1/5] Exporting panel frames...", ".panel.log",
	              "panel-export" },
	            { 0, 1, 1, 0, ".panel-solid.log", "panel-export solid" },
	            { 1, 0, 3, "[2/5] Exporting task frames...", ".tasks.log",
		      "tasks-export" } };
	char bn[4][PATH_MAX], out[8][PATH_MAX], st[PATH_MAX], pc[PATH_MAX],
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
	for (i = 0; i < 8; i++)
		RV(!SN(out[i], PATH_MAX, "%s/%s", st, subs[i]), -1);
	for (i = 0; environ[i]; i++) {
		for (dp = drp; *dp && !mak4_starts(environ[i], dp);
		     dp += strlen(dp) + 1)
			;
		I(!*dp, vpush(&env, environ[i]));
	}
	vpushf(&env, "MAK4_ROOT=%s", c->rt);
	vpushf(&env, "MAK4_DATA_DIR=%s", c->da);
	vpushf(&env, "MAK4_VENDOR_DIR=%s", NV(c->vd));
	x.ep = vargv(&env);
	mkdir_p(c->da);
	mak4_remove_tree(st, 0);
	mkdir_p(st);
	for (i = 0; i < 3; i++) {
		I(fr[i].m, STEP(fr[i].m));
		vpush(&a, bn[fr[i].b]);
		I(fr[i].so, vpush(&a, "--solid"));
		mak4_vpushm((&a), "--data-dir", c->da, (char *)0);
		PCF(&a, c, pcol, scol);
		mak4_vpushm((&a), pin, out[fr[i].oi], (char *)0);
		G(start_j(&x, &a, fr[i].l, fr[i].lb, s->name) < 0, fail);
	}
	STEP("[3/5] Exporting window buttons...");
	vpush(&a, bn[2]);
	I(s->deco_dir, (PCF(&a, c, pcol, scol), vpush(&a, s->deco_dir)));
	vpush(&a, out[4]);
	I(!s->deco_dir && NE(cf),
	  (vpush(&a, cf),
	   I(NE(s->scheme_color_file), vpush(&a, s->scheme_color_file))));
	G(start_j(&x, &a, ".buttons.log",
	          s->deco_dir ? "aurorae-export" : "buttons-export",
	          s->deco_dir ? s->deco_dir : s->name) < 0,
	  fail);
	STEP("[4/5] Exporting tray and app icons...");
	if (s->icon_dir) {
		tb = mak4_resolve_icon_table(c->rt, s->icon_name,
		                             (const char *const *)c->dirs.v,
		                             c->dirs.n);
		I(tb && !mak4_stat_is(tb, S_IFREG), (free(tb), tb = 0));
		for (i = 0; i < 4; i++)
			fb[i] = scan_kde(c, (i < 2 ? 1 : 3),
			                 (i & 1 ? "oxygen" : "breeze"), 0);
		for (m = irc = 0; m < 2 && !irc; m++) {
			mak4_vpushm((&a), bn[3], (m ? "icons" : "tray"),
			            (char *)0);
			for (k = m; k < 2; k++) {
				const char *tg = k ? s->icon_dir : pin,
					   *ff = k ? "--fallback-icons" :
					             "--fallback-plasma",
					   *f0 = fb[k * 2],
					   *f1 = fb[k * 2 + 1];
				mak4_vpushm((&a), (k ? "--icons" : "--plasma"),
				            tg, (char *)0);
				I(f0 && !EQ(f0, tg),
				  mak4_vpushm((&a), ff, f0, (char *)0));
				I(f1 && !EQ(f1, tg) && (!f0 || !EQ(f1, f0)),
				  mak4_vpushm((&a), ff, f1, (char *)0));
			}
			I(m, (mak4_vpushm((&a), "--plasma", pin, (char *)0),
			      I(tb,
			        mak4_vpushm((&a), "--table", tb, (char *)0))));
			PCF(&a, c, pcol, scol);
			mak4_vpushm((&a), "--out", out[5 + m], (char *)0);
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
		     mak4_stat_is(src, S_IFREG) && !mak4_copy_tree(src, pc, 1);
		for (i = 0; !ok && i < c->dirs.n; i++)
			ok = SN(src, PATH_MAX, "%s/%s", c->dirs.v[i],
			        "plasma/desktoptheme/breeze/plasmarc") &&
			     mak4_stat_is(src, S_IFREG) &&
			     !mak4_copy_tree(src, pc, 1);
		I(!ok && c->vd &&
		          SN(src, PATH_MAX, "%s/%s", c->vd,
		             "libplasma/src/desktoptheme/breeze/plasmarc") &&
		          mak4_stat_is(src, S_IFREG),
		  ok = !mak4_copy_tree(src, pc, 1));
		I(!ok,
		  ok = !watomic(pc, "[BlurBehindEffect]\nenabled=true\n"));
	}
	EG(!ok || !CLCP(out[0], out[2]), fail, "stage dock assets failed");
	bd = pathf("name=%s\naccent=%s\ndecoration=%s\nversion=%s\n", s->name,
	           c->ha ? c->hex : "", NV(s->deco_dir), CACHE_TAG);
	ok = !watomic(out[7], bd);
	free(bd);
	EG(!ok, fail, "write theme.meta failed");
	I(cdir && (mkdir_p(c->ca), mak4_remove_tree(cdir, 0),
	           !rename(st, cdir)),
	  fin = cdir);
	I((rc = swap_as(c, fin)) < 0, errf("install assets failed"));
fail:
	return I(rc < 0, wait_ex(&x)), mak4_remove_tree(st, 0), vfree(&env),
	       rc;
}
static int
upd_json(const struct ctx *c, const char *dst, const char *tpl,
         const struct spec *s, int seed)
{
	static const char *mg[4] = { "Colors:Window", "Colors:View",
	                             "Colors:Selection", "WM" },
			  *mk[6] = { "BackgroundNormal",    "ForegroundNormal",
			             "BackgroundAlternate", "DecorationFocus",
			             "activeBackground",    "ForegroundLink" },
			  mp[31] = "\0\0\0\0\1\0\1\0\1\1\1\1\2\2\0\2\2\2\2\0\3"
				   "\2\3\4\2\0\5\3\2\1";
	static const double dk[3] = { 35. / 255, 38. / 255, 41. / 255 };
	const char *sp = mak4_stat_is(dst, S_IFREG) ? dst : tpl, *srcs[2];
	char *raw, *tx[2] = { 0 }, val[128];
	struct mak4_sb sb = { 0 };
	CFTypeRef cfg, tc;
	struct kde_rgb cr;
	double cols[4][3], lum;
	int have[4] = { 0 }, any = 0, rc, k;
	size_t i, j;
	RV(!NE(dst) || (!mak4_stat_is(dst, S_IFREG) && !seed), 0);
	RV(!(raw = read_text(sp)), errf("missing %s", sp));
	cfg = json_decode(raw);
	free(raw);
	RV(!IS_T(cfg, Dictionary), (jfree(cfg), errf("invalid JSON: %s", sp)));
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
	         mak4_stat_is(tpl, S_IFREG)) {
		raw = read_text(tpl), tc = raw ? json_decode(raw) : 0,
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
		CFDictionarySetValue((CFMutableDictionaryRef)cfg, ks, ar);
		CFRelease(ks);
		CFRelease(ar);
		for (j = 0; j < 3; j++)
			CFRelease(ns[j]);
	}
	json_encode_cf(cfg, &sb, 0);
	mak4_sb_addc(&sb, '\n');
	jfree(cfg);
	rc = sb.data ? watomic(dst, sb.data) : -1, mak4_sb_free(&sb);
	return rc < 0 ? errf("write %s", dst) : 0;
}
int
mak4_theme_switch(const char *root, const char *self, const char *settings,
                  int argc, char **argv)
{
	static const char *rl[6] = { "panel",   "dock", "tasks",
	                             "buttons", "tray", "icons" },
			  *sk[7] = { "name",         "look_and_feel",
			             "plasma_theme", "color_scheme",
			             "icon_theme",   "decoration",
			             "accent" },
			  *mk4[4] = { "background", "finder-icon",
			              "trash-icon", "folder-previews" };
	struct ctx c = { 0 };
	struct mak4_sb nm = { 0 };
	struct vec ls = { 0 };
	struct spec *sp = 0, *lsp = 0;
	const char *ar = 0, *e, *sb, *a, *tmp, *am[7][2] = { { 0 } }, *lnf,
		   *pl, *sc, *ic, *cp, *ev, *use_nm, *ck = 0, *hf;
	char dd[PATH_MAX], dr[1024], p[PATH_MAX], mt[PATH_MAX], db[PATH_MAX],
		td[PATH_MAX], lg[PATH_MAX] = "", ck_buf[PATH_MAX], ax[32] = "";
	char *st[7], *lr[3] = { 0 }, *ld, *raw, *cdir = 0, *cc = 0, *bd;
	CFTypeRef cfg;
	double rgb[3];
	uint64_t t0;
	int md = 0, eo = 0, i, rc = 2, hu[6], any = 0, all = 1, oxy, ch,
	    dl = 0, rel = 0, rrc;
	size_t ix, j, n = 0, v;
	c.nr = mak4_env_on("MAK4_THEME_NO_RELOAD");
	c.vb = mak4_env_on("MAK4_VERBOSE");
	for (i = 0; i < argc; i++) {
		a = argv[i];
		if (eo || *a != '-' || !a[1]) {
			EG(md, bad, "unexpected argument '%s'", a);
			I(nm.len, mak4_sb_addc(&nm, ' '));
			mak4_sb_adds(&nm, a);
			continue;
		}
		CT(EQ(a, "--") && (eo = 1));
		RV(EQ(a, "-h"), (mak4_sb_free(&nm), fputs(usg, stdout), 0));
		CT((EQ(a, "-v") && (c.vb = 1)) ||
		   (EQ(a, "--no-reload") && (c.nr = 1)) ||
		   (EQ(a, "--rebuild") && (c.rb = 1)) ||
		   (mak4_starts(a, "--accent=") && (ar = a + 9)) ||
		   (mak4_starts(a, "--decoration=") && (c.deco = a + 13)));
		if (EQ(a, "--decoration") || EQ(a, "--accent")) {
			EG(i + 1 >= argc, bad, "missing value: '%s'", a);
			*(a[2] == 'd' ? &c.deco : &ar) = argv[++i];
		} else if (EQ(a, "-s") || EQ(a, "--list")) {
			EG(md || nm.len, bad, "unexpected argument '%s'", a);
			md = a[1] == 's' ? 1 : 2;
		} else
			EG(1, bad, "unknown option '%s'", a);
	}
	EG(ar && parse_accent_spec(ar, &c.ha, c.hex, c.rgb) < 0, bad,
	   "invalid --accent '%s'", ar);
	e = NE(root) ? root : getenv("MAK4_ROOT"),
	c.rt = copy_string(NE(e) ? e : "."),
	sb = NE(self) ? self : getenv("MAK4_SELF"),
	I(!NE(sb) && ((SN(p, PATH_MAX, "%s/%s", c.rt, "mak4") &&
	               !access(p, X_OK)) ||
	              (SN(p, PATH_MAX, "%s/%s", c.rt, "build/mak4") &&
	               !access(p, X_OK))),
	  sb = p),
	c.sf = copy_string(NE(sb) ? sb : "mak4"),
	I(mak4_kde_data_dir(dd, PATH_MAX),
	  (c.da = copy_string(dd), c.kd = pathf("%s/kde", dd),
	   c.as = pathf("%s/assets", dd), c.ca = pathf("%s/cache", dd),
	   c.st = pathf("%s/theme", dd))),
	c.cg = NE(settings)                  ? copy_string(settings) :
	       mak4_config_dir(p, sizeof(p)) ? copy_string(p) :
	                                       0,
	I(NE(e = getenv("MAK4_MENU_CONFIG")), c.pj = copy_string(e)),
	I(c.cg, (c.pj = c.pj ? c.pj : pathf("%s/panel.json", c.cg),
	         c.mj = pathf("%s/menubar.json", c.cg))),
	tmp = mak4_tmpdir(td, PATH_MAX), c.ds = pathf("%s/mak4", tmp),
	e = getenv("MAK4_VENDOR_DIR"),
	c.vd = e ? (NE(e) && mak4_dir_exists(e) ? copy_string(e) : 0) :
	           (SN(p, PATH_MAX, "%s/%s", c.rt, "vendor") &&
	                            mak4_dir_exists(p) ?
	                    copy_string(p) :
	                    0),
	I(NE(c.da), (I(SN(p, PATH_MAX, "%s/%s", c.da, "kde"),
	               mak4_vec_add_unique(&c.dirs, p)),
	             mak4_vec_add_unique(&c.dirs, c.da)));
	for (ix = 0; (rc = mak4_kde_search_dir(ix, dr, 1024)) >= 0; ix++)
		I(rc, mak4_vec_add_unique(&c.dirs, dr));
	I(SN(p, PATH_MAX, "%s/%s", c.rt, "../../share/mak4") &&
	          mak4_dir_exists(p),
	  mak4_vec_add_unique(&c.dirs, p));
	if (md == 2) {
		puts(c.vb ? "Default:\n  oxygen" : "Default: oxygen");
		for (ix = 0; ix < 5; ix++) {
			scan_kde(&c, (int)ix, 0, &ls);
			I(ls.n > 1,
			  qsort(ls.v, ls.n, sizeof(*ls.v), mak4_name_cmp));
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
		ini_r(c.st, "Theme", sk, st, 7);
		lnf = PK("MAK4_LOOK_AND_FEEL", st[1], "", "org.kde.oxygen");
		I((ld = scan_kde((&c), 0, lnf, 0)),
		  (I(SN(p, PATH_MAX, "%s/%s", ld, "contents/defaults"),
		     ini_r(p, 0, lk_ini, lr, 3)),
		   free(ld)));
		pl = PK("MAK4_THEME", st[2], lr[0], "oxygen");
		sc = PK("MAK4_COLOR_SCHEME", st[3], lr[1], "OxygenDark");
		ic = PK("MAK4_ICON_THEME", st[4], lr[2], "oxygen");
		for (ix = 0; ix < 6; ix++) {
			hu[ix] = hc(c.as, rl[ix], 1);
			any |= hu[ix];
			all &= hu[ix];
		}
		printf("Theme: %s\nLook-and-Feel: %s\nPlasma theme: %s\n"
		       "Color scheme: %s\nIcon theme: %s\n",
		       NE(st[0]) ? st[0] : pl, lnf, pl, sc, ic);
		I(NE(st[5]), printf("Decoration: %s\n", st[5]));
		I(NE(st[6]), printf("Accent: %s\n", st[6]));
		printf("Assets: %s (%s)\n", NV(c.as),
		       all ? "installed" :
		       any ? "partial" :
		             "not installed");
		if (c.vb) {
			SN(p, PATH_MAX, "%s/%s", c.rt, "config/panel.json"),
				cp = mak4_stat_is(c.pj, S_IFREG) ? c.pj : p,
				raw = read_text(cp),
				cfg = raw ? json_decode(raw) : 0;
			for (ix = 0; ix < 6; ix++)
				printf("  %s: %s/%s (%s)\n", rl[ix], NV(c.as),
				       rl[ix],
				       hu[ix] ? "installed" : "missing");
			printf("Panel config: %s\n", cp);
			for (ix = 0; ix < 4; ix++)
				copy_json_color(cfg, cks[ix], rgb) ?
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
	t0 = mak4_now_ms();
	rc = 1;
	use_nm = nm.data;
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
	EG(!NE(c.pj), sw_out, "no panel.json");
	G(!SN(p, PATH_MAX, "%s/%s", c.rt, "config/panel.json") ||
	          !SN(mt, PATH_MAX, "%s/%s", c.rt, "config/menubar.json") ||
	          upd_json(&c, c.pj, p, sp, 1) ||
	          (NE(c.mj) && mak4_stat_is(c.mj, S_IFREG) &&
	           upd_json(&c, c.mj, mt, sp, 0)),
	  sw_out);
	bd = pathf(
		"[Theme]\nname=%s\nlook_and_feel=%s\nplasma_theme=%s\n"
		"color_scheme=%s\ncolor_file=%s\nicon_theme=%s\ndecoration=%"
		"s\naccent=%s\n",
		NV(sp->name), NV(sp->lnf_id), NV(sp->plasma_name),
		NV(sp->color_name),
		sp->color_file ? sp->color_file : NV(sp->plasma_colors),
		NV(sp->icon_name), NV(sp->deco_dir), c.ha ? c.hex : "");
	rrc = watomic(c.st, bd);
	free(bd);
	EG(rrc < 0, sw_out, "write %s", c.st);
	if (!c.nr) {
		int reload_icons = 0,
		    ls_on = c.ds && !NE(getenv("MAK4_TEST_NO_MACH")) &&
		            !mak4_starts(c.ds, "/tmp/") &&
		            !mak4_starts(c.ds, "/private/tmp/") &&
		            !strstr(c.ds, "/mak4-cli-") &&
		            !strstr(c.ds, "/mak4-lifecycle-") &&
		            !strstr(c.ds, "/mak4-theme-");
		if (SN(p, PATH_MAX, "%s/%s", c.ds, "panel") &&
		    (hc(p, "restore.pending", 0) ||
		     (SN(mt, PATH_MAX, "%s/%s", p, "host.pid") && ALV(mt)) ||
		     (SN(mt, PATH_MAX, "%s/%s", p, "menus.pid") && ALV(mt))))
			am[n++][0] = "-p";
		else if (hc(c.ds, "on/menu-bar", 0) ||
		         hc(c.ds, "menu-bar/restore.pending", 0) ||
		         (SN(p, PATH_MAX, "%s/%s", c.ds, "menu-bar-host") &&
		          (hc(p, "restore.pending", 0) ||
		           (SN(mt, PATH_MAX, "%s/%s", p, "host.pid") &&
		            ALV(mt)) ||
		           (SN(mt, PATH_MAX, "%s/%s", p, "menus.pid") &&
		            ALV(mt)))))
			am[n++][0] = "-m";
		if (!n && ls_on &&
		    mak4_mach_service_alive("org.mak4.panel.host")) {
			CFMessagePortRef mp = CFMessagePortCreateRemote(
				0, CFSTR("org.mak4.panel.host"));
			CFDataRef rep = 0;
			hf = "-p";
			if (mp) {
				if (!CFMessagePortSendRequest(
					    mp, 1, 0, .2, .2,
					    kCFRunLoopDefaultMode, &rep) &&
				    rep) {
					if (!memmem(CFDataGetBytePtr(rep),
					            (size_t)CFDataGetLength(
							    rep),
					            "nativeDock=", 11))
						hf = "-m";
					CFRelease(rep);
				}
				CFRelease(mp);
			}
			am[n++][0] = hf;
		}
		for (ix = 0; ix < 4; ix++)
			I(SN(p, PATH_MAX, "on/%s-%s",
			     ix < 3 ? "dock" : "finder", mk4[ix]) &&
			          hc(c.ds, p, 0),
			  (am[n][0] = ix < 3 ? "-d" : "-f",
			   am[n++][1] = mk4[ix]));
		I(hc(c.ds, "on/window-buttons", 0) ||
		          (SN(p, PATH_MAX, "%s/%s", c.ds,
		              "window-buttons.pid") &&
		           ALV(p)) ||
		          (ls_on &&
		           SN(p, PATH_MAX, "org.mak4.windowbuttons.%u",
		              (unsigned)getuid()) &&
		           mak4_mach_service_alive(p)),
		  am[n++][0] = "-b");
		reload_icons =
			!sp->scheme_only && hc(c.cg, "on/icon-theme", 0);
		if (n || reload_icons) {
			struct vec renv = { 0 };
			char *const *ep;
			size_t ei;
			for (ei = 0; environ && environ[ei]; ei++)
				I(!mak4_starts(environ[ei],
				               "MAK4_NO_PROFILE="),
				  vpush(&renv, environ[ei]));
			vpush(&renv, "MAK4_NO_PROFILE=1");
			ep = vargv(&renv);
			STEP("[5/5] Reloading active modules...");
			snprintf(lg, PATH_MAX, "%s/mak4-theme-reload-%d.log",
			         tmp, (int)getpid());
			for (v = 0; v < 2; v++)
				for (ix = 0; ix < n; ix++) {
					char *vl = v ? "1" : "0",
					     *a2 = (char *)am[ix][1],
					     *av[5] = { c.sf,
					                (char *)am[ix][0],
					                a2 ? a2 : vl,
					                a2 ? vl : 0, 0 };
					if (run_cmd_logged(av, ep, lg, c.vb)) {
						vfree(&renv);
						EG(1, sw_out,
						   "reload %s %d failed",
						   av[1], (int)v);
					}
				}
			if (reload_icons) {
				char *av[5] = { c.sf, "-t", "--icons", "1",
				                0 };
				if (run_cmd_logged(av, ep, lg, c.vb)) {
					vfree(&renv);
					EG(1, sw_out,
					   "reload -t --icons 1 failed");
				}
			}
			vfree(&renv);
			rel = 1;
		}
	}
	I(c.ha, snprintf(ax, 32, " (accent %s)", c.hex));
	STEPF("Theme: %s%s%s (%.2fs)\n", sp->name, ax,
	      rel ? " (reloaded)" : "", (double)(mak4_now_ms() - t0) / 1000.);
	rc = 0;
sw_out:
	if (*lg)
		unlink(lg);
	spec_free(lsp);
	spec_free(sp);
	free(cdir);
done:
	for (i = 0; i < 12; i++)
		free((&c.rt)[i]);
	vfree(&c.dirs);
bad:
	return mak4_sb_free(&nm), rc;
}
