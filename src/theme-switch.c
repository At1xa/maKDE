/* Switch, list or inspect KDE Plasma themes and cached runtime assets. */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <fcntl.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <spawn.h>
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
#include "objc.h"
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
#define FE(p) mak4_stat_is((p), S_IFREG)
#define DE mak4_dir_exists
#define EQ(a, b) (!strcmp((a), (b)))
#define CS copy_string
#define PF pathf
#define RT read_text
#define S snprintf
#define CP(s, d) mak4_copy_tree((s), (d), 1)
#define RM(p) mak4_remove_tree((p), 0)
#define LS mak4_list_entries
#define ST mak4_starts
#define VA mak4_vec_add_unique
#define P2(a, x, y) mak4_vpushm((a), (x), (y), (char *)0)
#define PM PATH_MAX
#define SN(b, n, ...) ((unsigned)S((b), (n), __VA_ARGS__) < (unsigned)(n))
#define J2(b, a, x) SN((b), PM, "%s/%s", (a), (x))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define jfree(v) I((v), CFRelease(v))
#define NEQ(a, b) (NE(a) && NE(b) && nmatch((a), (b), 0))
#define NCNT(a, b) (NE(a) && NE(b) && nmatch((a), (b), 2))
#define STEP(m) (puts(m), fflush(stdout))
#define FK(c, n, k) scan_kde((c), (k), (n), 0)
#define H(n, k) (hkp = FK(c, (n), (k)), free(hkp), hkp != 0)
#define GT CFGetTypeID
#define IS_D(x) ((x) && GT(x) == CFDictionaryGetTypeID())
#define IS_A(x) ((x) && GT(x) == CFArrayGetTypeID())
#define IS_N(x) ((x) && GT(x) == CFNumberGetTypeID())
#define CU kCFStringEncodingUTF8
#define CD kCFNumberDoubleType
#define AX(a, i) CFArrayGetValueAtIndex((CFArrayRef)(a), (i))
#define AC(a) CFArrayGetCount((CFArrayRef)(a))
#define FAO posix_spawn_file_actions_addopen
#define FAD posix_spawn_file_actions_adddup2
#define FAI posix_spawn_file_actions_addinherit_np
#define CLCP(s, d) (!clonefile((s), (d), 0) || !CP((s), (d)))
#define JT jtext_buf
#define NV(s) ((s) ? (s) : "")
#define ALV(p) (mak4_panel_alive(p) > 0)
#define PCF(a, c, p, s)                             \
        (I(NE(p), P2((a), "--colors", (p))),        \
         I(NE(s), P2((a), "--scheme-colors", (s))), \
         I((c)->ha, P2((a), "--accent", (c)->hex)))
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
	char *rt, *sf, *da, *kd, *as, *ca, *st, *cg, *pj, *mj, *ds, hex[8];
	struct vec dirs;
	const char *deco;
	int ha, rgb[3], vb, nr, rb;
};
struct spec {
	char *f[11];
	int so;
};
struct ex {
	struct {
		pid_t pid;
		char log[PM];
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
static const char *lk_ini[8] = { "plasmarc][Theme",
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
	"   or: mak4 -t --icons [1 | 0 | -s] [NAME...]\n"
	"   or: mak4 -t --folder [set | restore | -s] [<args>]\n";
static int
errf(const char *f, ...)
{
	va_list ap;
	fputs("mak4 -t: ", stderr), va_start(ap, f), vfprintf(stderr, f, ap);
	return va_end(ap), fputc('\n', stderr), 1;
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
	char b[PM];
	return NE(d) && NE(r) && J2(b, d, r) && (w ? DE(b) : FE(b));
}
static int
sfx(const char *s, const char *f, int ci)
{
	size_t sl, fl;
	RV(!s || !f || (sl = strlen(s)) < (fl = strlen(f)), 0);
	return ci ? !strcasecmp(s + sl - fl, f) : EQ(s + sl - fl, f);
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
		a += strspn(a, "-_ "), b += strspn(b, "-_ ");
		RV(!*b, md || !*a);
		RV(!*a || tolower((unsigned char)*a) !=
		                   tolower((unsigned char)*b),
		   0);
	}
}
static char *
scol(const char *n, char b[PM])
{
	size_t l = strlen(n) - (sfx(n, ".colors", 1) && strlen(n) > 7 ? 7 : 0);
	return S(b, PM, "%.*s", (int)l, n), b;
}
static const char *
dpath(const char *p, char b[PM])
{
	const char *h = getenv("HOME");
	size_t l = NE(h) ? strlen(h) : 0;
	while (l > 1 && h[l - 1] == '/')
		l--;
	RV(p && l && !strncmp(p, h, l) && (!p[l] || p[l] == '/'),
	   (S(b, PM, "~%s", p + l), b));
	return NV(p);
}
static int
watomic(const char *p, const char *t)
{
	char d[PM], *s;
	I(SN(d, PM, "%s", p) && (mak4_strip_slashes(d), (s = strrchr(d, '/'))),
	  (s[s == d ? 1 : 0] = 0, mkdir_p(d)));
	return mak4_write_atomic(p, t, strlen(t), 0644);
}
static int
ign(const char *n)
{
	char b[64];
	return S(b, 64, "|%s|", n) < 64 &&
	       strstr("|.git|__MACOSX|.DS_Store|autotests|CMakeLists.txt|"
	              "pax_global_header|",
	              b);
}
static int
copy_pkg(const char *s, const char *d)
{
	struct vec es;
	char sp[PM], dp[PM], *e;
	struct stat st;
	size_t i;
	int rc = 0;
	RV(!DE(s) || (mkdir_p(d), LS(s, &es, 0)), -1);
	for (i = 0; i < es.n && !rc; i++) {
		CT(ign(e = es.v[i]));
		rc = !J2(sp, s, e) || !J2(dp, d, e) || lstat(sp, &st) < 0 ||
		                     (S_ISDIR(st.st_mode) ? copy_pkg(sp, dp) :
		                                            CP(sp, dp)) < 0 ?
		             -1 :
		             0;
	}
	return vfree(&es), rc;
}
static int
in_path(const char *nm)
{
	const char *p = getenv("PATH"), *e;
	char c[PM];
	size_t n;
	for (p = NV(p);; p = e + 1) {
		e = strchr(p, ':'), n = e ? (size_t)(e - p) : strlen(p);
		SN(c, PM, "%.*s/%s", (int)(n ? n : 1), n ? p : ".", nm);
		RV(!access(c, X_OK), 1);
		RV(!e, 0);
	}
}
static int
spawn_p(char *const av[], char *const ep[], const char *lg, int vb, pid_t *pid)
{
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t at;
	int q = !vb && lg, er, ow = O_WRONLY | O_CREAT | O_TRUNC;
	RV((er = posix_spawn_file_actions_init(&fa)), er);
	er = FAO(&fa, 0, "/dev/null", O_RDONLY, 0);
	I(!er, er = q ? FAO(&fa, 1, lg, ow, 0644) || FAD(&fa, 1, 2) :
	                FAI(&fa, 1) || FAI(&fa, 2));
	I(!er && !(er = posix_spawnattr_init(&at)),
	  (I(!(er = posix_spawnattr_setflags(&at,
	                                     POSIX_SPAWN_CLOEXEC_DEFAULT)),
	     er = posix_spawnp(pid, av[0], &fa, &at, av, ep ? ep : environ)),
	   posix_spawnattr_destroy(&at)));
	posix_spawn_file_actions_destroy(&fa);
	I(er && q, fprintf(stderr, "%s: %s\n", av[0], strerror(er)));
	return er;
}
static void
dump_log(const char *lg, int hint)
{
	char *o = lg ? RT(lg) : 0;
	I(o,
	  (I(*o,
	     fprintf(stderr, "%s%s", o, o[strlen(o) - 1] == '\n' ? "" : "\n")),
	   I(hint && (strstr(o, "Library not loaded") ||
	              strstr(o, "librsvg") || strstr(o, "libcairo") ||
	              strstr(o, "image not found")),
	     fputs("Install librsvg via Homebrew (`brew install librsvg`) to "
	           "export custom KDE SVG themes.\n",
	           stderr)),
	   free(o)));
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
	char *t = p ? RT(p) : 0, b[PM];
	size_t i;
	memset(o, 0, n * sizeof(*o));
	RV(!t, 0);
	for (i = 0; i < n; i++)
		I(kde_ini_get_buf(t, g ? g : ks[i * 2],
		                  g ? ks[i] : ks[i * 2 + 1], b, PM) &&
		          *b,
		  o[i] = CS(b));
	return free(t), 1;
}
static void
frv(char **v, size_t n)
{
	while (n--)
		free(v[n]);
}
static CFTypeRef
json_decode(const char *t)
{
	void *pl;
	CFDataRef d;
	CFTypeRef o = 0;
	id ob;
	RV(!t, 0);
	pl = objc_autoreleasePoolPush();
	d = CFDataCreateWithBytesNoCopy(0, (const UInt8 *)t,
	                                (CFIndex)strlen(t), kCFAllocatorNull);
	I(d, (ob = MSG3(id, CLS("NSJSONSerialization"),
	                "JSONObjectWithData:options:error:", id, (id)d,
	                unsigned long, 1UL, id *, 0),
	      o = ob ? CFRetain((CFTypeRef)ob) : 0, CFRelease(d)));
	return objc_autoreleasePoolPop(pl), o;
}
static CFTypeRef
json_get(CFTypeRef o, const char *k)
{
	CFStringRef s;
	CFTypeRef v = 0;
	RV(!IS_D(o) || !k, 0);
	I((s = CFStringCreateWithCString(0, k, CU)),
	  (v = CFDictionaryGetValue((CFDictionaryRef)o, s), CFRelease(s)));
	return v;
}
static const char *
jtext_buf(CFTypeRef o, const char *k, char *b, size_t n)
{
	CFTypeRef v = json_get(o, k);
	double d;
	RV(!v || !n, 0);
	if (GT(v) == CFStringGetTypeID())
		return CFStringGetCString((CFStringRef)v, b, (CFIndex)n, CU) &&
		                       *b ?
		               b :
		               0;
	if (IS_N(v) && CFNumberGetValue((CFNumberRef)v, CD, &d))
		return S(b, n, "%.16g", d), *b ? b : 0;
	return 0;
}
static int
copy_json_color(CFTypeRef o, const char *k, double out[3])
{
	CFTypeRef a = json_get(o, k), e;
	CFIndex i;
	RV(!IS_A(a) || AC(a) != 3, 0);
	for (i = 0; i < 3; i++)
		RV(!(e = AX(a, i)) || !IS_N(e) ||
		           !CFNumberGetValue((CFNumberRef)e, CD, &out[i]),
		   0);
	return 1;
}
static int
parse_accent_spec(const char *raw, int *has, char hex[8], int rgb[3])
{
	struct kde_rgb c;
	const char *p;
	int cm = 0, hx;
	if (!NE(raw) || !strcasecmp(raw, "none"))
		return *has = 0, *hex = 0, memset(rgb, 0, 12), 0;
	for (p = raw; *p; p++)
		cm += *p == ',';
	hx = *raw == '#' && strlen(raw) == 7 && !cm;
	RV((!hx && (*raw == '#' || cm != 2)) || !kde_parse_color(raw, &c), -1);
	rgb[0] = c.r, rgb[1] = c.g, rgb[2] = c.b, *has = 1;
	return S(hex, 8, "#%02x%02x%02x", c.r, c.g, c.b), 0;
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
	static const char *f0[3] = { "contents/defaults", "metadata.json",
	                             "metadata.desktop" };
	static const char *f1[4] = { "widgets", "solid", "colors",
	                             "plasmarc" };
	int i;
	RV(k == 2, FE(p));
	RV(!DE(p), 0);
	for (i = 0; !k && i < 3; i++)
		RV(hc(p, f0[i], 0), 1);
	for (i = 0; k == 1 && i < 4; i++)
		RV(hc(p, f1[i], i < 2), 1);
	return k == 3 ? hc(p, "index.theme", 0) :
	       k == 4 ? hc(p, "close.svg", 0) || hc(p, "close.svgz", 0) :
	                0;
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
	char p[PM], v[256], *raw, *dv[2];
	CFTypeRef rt, kp;
	int m = 0;
	I(J2(p, dir, "metadata.json") && (raw = RT(p)),
	  (rt = json_decode(raw), free(raw),
	   I(IS_D(kp = json_get(rt, "KPlugin")),
	     m = mmatch(JT(kp, "Id", v, 256), n, a1, a2) ||
	         mmatch(JT(kp, "Name", v, 256), n, a1, a2)),
	   jfree(rt)));
	I(!m && J2(p, dir, "metadata.desktop") &&
	          ini_r(p, "Desktop Entry", dk, dv, 2),
	  (m = mmatch(dv[0], n, a1, a2) || mmatch(dv[1], n, a1, a2),
	   frv(dv, 2)));
	return m;
}
static char *
canon_entry(const char *cd)
{
	char real[PM], out[PM], *sl;
	const char *b;
	int fd = open(cd, O_RDONLY | O_SYMLINK);
	SN(out, PM, "%s", cd);
	if (fd >= 0) {
		if (fcntl(fd, F_GETPATH, real) >= 0 && *(b = pb(real))) {
			if ((sl = strrchr(out, '/')))
				SN(sl + 1, PM - (size_t)(sl + 1 - out), "%s",
				   b);
			else
				SN(out, PM, "%s", b);
		}
		close(fd);
	}
	return CS(out);
}
static char *
scan_kde(const struct ctx *c, int k, const char *nm, struct vec *out)
{
	int fl = kk[k].fl, drf = (fl & 2) != 0, oxy = 0, ps, mt;
	const char *fmt = drf ? "%s/%s/%s" : "%s/%s/%s.colors", *tg = 0;
	const char *su, *bs, *sk, *e, *ns[2];
	char cd[PM], dr[PM], tb[PM], sb[PM], o[256], od[256], dk[256],
		*hit = 0;
	struct vec es;
	size_t i, m;
	RV(!out && !NE(nm), 0);
	RV(!out && (fl & 1) &&
	           (*nm == '/' ? SN(cd, PM, "%s", nm) : J2(cd, c->rt, nm)) &&
	           item_ok(k, cd),
	   canon_entry(cd));
	I(!out,
	  (tg = drf ? nm : scol(nm, tb),
	   oxy = (fl & 4) && (NEQ(nm, "oxygen") || NEQ(nm, "oxygen-icons"))));
	for (ps = !!out; ps < 2 && !hit; ps++)
		for (i = 0; i < c->dirs.n * 2 && !hit; i++) {
			su = kk[k].s[i & 1], bs = c->dirs.v[i >> 1];
			sk = (i & 1) ? kk[k].sk : 0;
			CT(!su);
			if (!ps) {
				for (ns[0] = tg, ns[1] = oxy ? "oxygen" : 0,
				    m = 0;
				     m < 2 && ns[m] && !hit; m++)
					I(SN(cd, PM, fmt, bs, su, ns[m]) &&
					          item_ok(k, cd),
					  hit = canon_entry(cd));
				continue;
			}
			CT(!J2(dr, bs, su) || !DE(dr) || LS(dr, &es, drf) < 0);
			for (m = 0; m < es.n && !hit; m++) {
				e = es.v[m];
				CT((sk && EQ(e, sk)) || !J2(cd, dr, e) ||
				   !item_ok(k, cd));
				if (out) {
					I(k != 2 || sfx(e, ".colors", 1),
					  VA(out, k == 2 ? scol(e, sb) : e));
					continue;
				}
				if (k == 2)
					mt = sfx(e, ".colors", 1) &&
					     NEQ(scol(e, sb), tg);
				else if (k == 3)
					mt = NEQ(e, tg) ||
					     (oxy && NEQ(e, "oxygen"));
				else if (!k)
					S(o, 256, "org.kde.%s", tg),
						S(od, 256, "%s.desktop", o),
						S(dk, 256, "%s.desktop", tg),
						mt = NEQ(e, tg) || NEQ(e, o) ||
						     NEQ(e, od) ||
						     NEQ(e, dk) ||
						     kplug_m(cd, tg, o, od);
				else
					mt = mmatch(e, tg, 0, 0) ||
					     kplug_m(cd, tg, 0, 0);
				I(mt, hit = CS(cd));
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
	I((o[i] = 0, !i), S(o, cap, "theme"));
}
static char *
theme_cdir(const struct ctx *c, const char *nm)
{
	char sl[128], dsl[128];
	const char *ac;
	size_t i;
	RV(!c->ca || !NE(nm), 0);
	ac = c->ha ? c->hex + 1 : "default";
	sanitize_slug(nm, sl, 128);
	for (i = 0; sl[i]; i++)
		sl[i] = (char)tolower((unsigned char)sl[i]);
	return NE(c->deco) ? (sanitize_slug(pb(c->deco), dsl, 128),
	                      PF("%s/%s-%s-deco-%s-%s", c->ca, sl, ac, dsl,
	                         CACHE_TAG)) :
	                     PF("%s/%s-%s-%s", c->ca, sl, ac, CACHE_TAG);
}
static int
cache_ready(const char *d)
{
	return d && DE(d) && hc(d, "panel/pieces.tsv", 0) &&
	       hc(d, "tasks/pieces.tsv", 0) &&
	       hc(d, "buttons/close_active@2x.png", 0) &&
	       hc(d, "theme.meta", 0);
}
static int
live_session(const char *ds)
{
	const char *ev = getenv("MAK4_TEST_NO_MACH");
	return ds && (!ev || !*ev) && !ST(ds, "/tmp/") &&
	       !ST(ds, "/private/tmp/") && !strstr(ds, "/mak4-cli-") &&
	       !strstr(ds, "/mak4-lifecycle-") && !strstr(ds, "/mak4-theme-");
}
static const char *
live_host_flag(void)
{
	CFMessagePortRef mp;
	CFDataRef rep = 0;
	const char *f = "-p";
	char buf[512];
	CFIndex n;
	RV(!mak4_mach_service_alive("org.mak4.panel.host"), 0);
	if ((mp = CFMessagePortCreateRemote(0,
	                                    CFSTR("org.mak4.panel.host")))) {
		if (CFMessagePortSendRequest(mp, 1, 0, .2, .2,
		                             kCFRunLoopDefaultMode,
		                             &rep) == 0 &&
		    rep) {
			n = CFDataGetLength(rep);
			if ((size_t)n >= sizeof(buf))
				n = sizeof(buf) - 1;
			memcpy(buf, CFDataGetBytePtr(rep), (size_t)n);
			buf[n] = 0;
			if (!strstr(buf, "nativeDock="))
				f = "-m";
			CFRelease(rep);
		}
		CFRelease(mp);
	}
	return f;
}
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
	                             "LICENSE" };
	static const char *bi[2] = { "breeze.theme.in",
	                             "breeze-dark.theme.in" };
	const char *dn = EQ(dir, w->er) ? w->fb : pb(dir), *su = 0, *nm = dn,
		   *fb;
	char ln[256], cr[PM], sp[PM], dp[PM], sb[PM], ds[2][PM], *s, *cm, *hd,
		*bd;
	int hm = 0, bin = 0, sl = -1, ok = 1, pdt, cdt;
	struct vec es, sub;
	size_t i, j;
	if (LS(dir, &es, 0))
		return;
	for (i = 0; i < es.n && !hm; i++)
		hm = ST(es.v[i], "metadata.") && hc(dir, es.v[i], 0);
	pdt = hc(dir, "widgets", 1) || hc(dir, "solid", 1) ||
	      (hc(dir, "colors", 0) && (hm || hc(dir, "plasmarc", 0) || idt));
	if (hc(dir, "contents/defaults", 0))
		I(ST(dn, "org.kde.breeze") && !sfx(dn, ".desktop", 0),
		  (S(ln, 256, "%s.desktop", dn), nm = ln)),
			su = "plasma/look-and-feel", sl = 0;
	else if (!hc(dir, "index.theme", 0) && pdt)
		su = "plasma/desktoptheme", sl = 1;
	else if (item_ok(4, dir))
		su = "aurorae/themes", sl = 3;
	else if (hc(dir, "index.theme", 0))
		su = "icons", sl = 4;
	else
		bin = hc(dir, "breeze.theme.in", 0);
	if (sl != 4 && !bin && J2(cr, w->kd, "color-schemes"))
		for (i = 0; i < es.n; i++)
			I(sfx(es.v[i], ".colors", 1) && J2(sp, dir, es.v[i]) &&
			          FE(sp) && J2(dp, cr, es.v[i]) &&
			          (mkdir_p(cr), !CP(sp, dp)) && !w->sl[2],
			  w->sl[2] = CS(scol(es.v[i], sb)));
	if (su)
		return I(J2(sp, w->kd, su) && J2(dp, sp, nm) &&
		                 (mkdir_p(sp), RM(dp), !copy_pkg(dir, dp)) &&
		                 !w->sl[sl],
		         w->sl[sl] = CS(nm)),
		       vfree(&es);
	if (!bin) {
		for (cdt = EQ(pb(dir), "desktoptheme"), i = 0;
		     dep < 3 && i < es.n; i++)
			I(!ign(es.v[i]) && J2(sp, dir, es.v[i]) && DE(sp),
			  walk_pkg(sp, dep + 1, cdt, w));
		return vfree(&es);
	}
	G(!SN(dp, PM, "%s", dir) || !J2(ds[0], w->kd, "icons/breeze") ||
	          !J2(ds[1], w->kd, "icons/breeze-dark"),
	  done);
	mak4_strip_slashes(dp);
	(s = strrchr(dp, '/')) ? (void)(s[s == dp ? 1 : 0] = 0) :
				 (void)SN(dp, PM, ".");
	s = J2(sp, dp, "icons-dark") && DE(sp) ? sp : 0;
	mkdir_p(ds[0]), mkdir_p(ds[1]);
	cm = J2(sb, dir, "commonthemeinfo.theme.in") ? RT(sb) : 0;
	for (j = 0; j < 2 && ok; j++) {
		fb = j ? s : dir;
		if (!J2(cr, ds[j], "index.theme"))
			ok = 0;
		else if (J2(sb, dir, bi[j]) && (hd = RT(sb)))
			bd = PF("%s\n%s", hd, NV(cm)), ok = !watomic(cr, bd),
			free(bd), free(hd);
		else
			I(fb && J2(sb, fb, "index.theme") && FE(sb),
			  ok = !CP(sb, cr));
	}
	free(cm);
	if (!LS(dir, &sub, 1)) {
		for (i = 0; i < sub.n && ok; i++)
			I(!ign(sub.v[i]), ok = J2(sb, dir, sub.v[i]) &&
			                       J2(cr, ds[0], sub.v[i]) &&
			                       !copy_pkg(sb, cr));
		vfree(&sub);
	}
	ok &= !s || !DE(s) || copy_pkg(s, ds[1]) >= 0;
	for (i = 0; i < 8; i++)
		if (J2(sb, (i & 1) ? dir : dp, lc[i >> 1]) && FE(sb))
			for (j = 0; j < 2; j++)
				I(J2(cr, ds[j], lc[i >> 1]), CP(sb, cr));
	I(ok && !w->sl[4], w->sl[4] = CS("breeze"));
done:
	vfree(&es);
}
static int
inst_pkg(const char *pa, const char *fn, const char *kd, char **out)
{
	const char *bs = NE(fn) ? pb(fn) : pb(pa), *on = 0;
	int kind = 0, rc = -1, ix, uz, fd;
	char st[PM], sb[PM], cr[PM], dp[PM], fm[PM], *ex, *fb, *av[6], h[512];
	struct pkg_walk w = { 0 };
	struct vec es;
	size_t i, nr = 0, bl, el;
	ssize_t n;
	I(out, *out = 0);
	RV(!NE(pa) || !NE(kd), -1);
	if (pkg_ext(bs, &kind) < 0 && pkg_ext(pa, &kind) < 0 &&
	    (fd = open(pa, O_RDONLY)) >= 0)
		n = read(fd, h, 511), close(fd),
		kind = n >= 4 && h[0] == 'P' && h[1] == 'K' &&
		                       (h[2] == 3 || h[2] == 5) ?
		               1 :
		       n > 0 && (h[n] = 0,
		                 strstr(h, "[Colors:") ||
		                         strstr(h, "[ColorEffects:")) ?
		               2 :
		               0;
	if (kind == 2) {
		RV(!SN(fm, PM, sfx(bs, ".colors", 1) ? "%s" : "%s.colors",
		       bs) ||
		           !J2(cr, kd, "color-schemes") || !J2(dp, cr, fm) ||
		           (mkdir_p(cr), CP(pa, dp)),
		   -1);
		return I(out, *out = CS(scol(fm, sb))), 0;
	}
	RV(!(ex = mak4_mktemp(0, "mak4-pkg", 1)), -1);
	uz = kind == 1 && in_path("unzip");
	av[0] = uz ? "unzip" : "tar", av[1] = uz ? "-q" : "-xf";
	av[2] = (char *)pa, av[3] = uz ? "-d" : "-C", av[4] = ex, av[5] = 0;
	RV(run_cmd_logged(av, 0, 0, 0), (RM(ex), free(ex), -1));
	SN(st, PM, "%s", ex);
	if (!LS(ex, &es, 0)) {
		for (i = 0; i < es.n; i++)
			I(!ign(es.v[i]), (on = es.v[i], nr++));
		I(nr == 1 && on && J2(st, ex, on) && !DE(st),
		  SN(st, PM, "%s", ex));
		vfree(&es);
	}
	ix = pkg_ext(bs, 0), bl = strlen(bs),
	el = ix >= 0 ? strlen(pexts[ix]) : 0;
	fb = el && bl > el ? PF("%.*s", (int)(bl - el), bs) : CS(bs);
	w.kd = kd, w.er = st, w.fb = NE(fb) ? fb : "theme",
	walk_pkg(st, 0, 0, &w);
	for (i = 0; i < 5; i++)
		I(rc < 0 && w.sl[i], (I(out, *out = CS(w.sl[i])), rc = 0)),
			free(w.sl[i]);
	return free(fb), RM(ex), free(ex), rc;
}
static int
cdl(const char *u, const char *d)
{
	char *av[7] = { "curl",    "-fSL", "--progress-bar", "-o", (char *)d,
	                (char *)u, 0 };
	I(!isatty(1), (av[1] = "-fsSL", av[2] = "-o", av[3] = (char *)d,
	               av[4] = (char *)u, av[5] = 0));
	return run_cmd_logged(av, 0, 0, 1);
}
static int
fetch_tars(const struct ctx *c, const char *const *pk, size_t n, int *dl)
{
	char db[PM], *st, *tg;
	const struct kde_source *s;
	const char *fn;
	size_t i;
	int rc;
	RV(!n, 0);
	printf("Checking KDE sources in %s...\n", dpath(c->kd, db)),
		fflush(stdout);
	for (i = 0; i < n; i++) {
		s = find_tarball(pk[i]);
		fn = EQ(pk[i], "oxygen-icons") ? "oxygen.tar.gz" : pk[i];
		RV(!s || !c->kd || !in_path("curl"),
		   -errf("cannot download %s", pk[i]));
		RV(!(st = mak4_mktemp(0, "mak4-dl", 1)),
		   -errf("mktemp failed"));
		tg = PF("%s/archive.tar.gz", st);
		printf("Downloading %s %s from invent.kde.org...\n", s->name,
		       s->ver);
		fflush(stdout);
		rc = cdl(s->url, tg) ? errf("download %s", s->url) :
		     inst_pkg(tg, fn, c->kd, 0) ?
		                       errf("bad archive %s", pk[i]) :
		                       0;
		RM(st), free(tg), free(st);
		RV(rc, -1);
	}
	return I(dl, *dl = 1), 0;
}
static int
fetch_kde(const struct ctx *c, const char *nm, const char *ct, int strict,
          int *dl, char **inst)
{
	const char *su = getenv("MAK4_KDE_STORE_URL"), *bs, *q, *nd2[3];
	const char *onm = 0, *cn, *sn, *pv, *cv;
	struct mak4_sb enc = { 0 };
	CFTypeRef rt = 0, dt, best = 0, it;
	char lk[2048], in[256], dln[512], fm[256], tp[128], vr[64], dls[64];
	char qn[160], *u, *raw = 0, *st = 0, *pkg = 0, *cp, *hkp;
	const unsigned char *up;
	CFIndex i, nd = 0, ni;
	size_t nn = 0;
	int bsc = 0, ex = 0, rc = -1, f, dk, al, sc;
	ct = NE(ct) ? ct : "722x104x112", I(inst, *inst = 0);
	RV(!NE(nm), 1);
	if (!EQ(ct, "717x114")) {
		f = EQ(ct, "104") + 2 * EQ(ct, "112") + 4 * EQ(ct, "132");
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
		           !strncasecmp(nm, "org.kde.breeze", 14)) {
			dk = NCNT(nm, "dark"), al = f == 7;
			pv = dk                ? "breeze-dark" :
			     NCNT(nm, "light") ? "breeze-light" :
			                         "breeze";
			cv = dk ? "BreezeDark" : "BreezeLight";
			I((f & 1) && (!H("breeze", 1) ||
			              (!H(nm, 1) && !(al && H(pv, 1)))),
			  nd2[nn++] = "libplasma");
			I((f & 2) && !H(nm, 2) && !(al && H(cv, 2)),
			  nd2[nn++] = "breeze");
			I((f & 4) && !H(nm, 3) &&
			          !(al && H(dk ? "breeze-dark" : "breeze", 3)),
			  nd2[nn++] = "breeze-icons");
			onm = pv;
		}
		RV(onm, fetch_tars(c, nd2, nn, dl) ?
		                -1 :
		                (I(inst, *inst = CS(onm)), 0));
	}
	RV(!c->kd || !in_path("curl"), -errf("curl and data dir required"));
	for (mak4_sb_adds(&enc, ""), up = (const unsigned char *)nm; *up; up++)
		isalnum(*up) || strchr("-_.~", *up) ?
			mak4_sb_addc(&enc, (char)*up) :
			mak4_sb_addf(&enc, "%%%02X", *up);
	su = NE(su) ? su : "https://api.kde-look.org/ocs/v1/content/data";
	u = PF("%s?categories=%s&search=%s&sortmode=high&pagesize=20&format="
	       "json",
	       su, ct, enc.data),
	mak4_sb_free(&enc);
	RV(mak4_capture((char *[]){ "curl", "-fsSL", u, 0 }, 0, 0, &raw) ||
	           !raw,
	   (free(u), free(raw), -errf("KDE Store query failed")));
	free(u), rt = json_decode(raw), free(raw);
	RV(!IS_D(rt), (jfree(rt), -errf("invalid KDE Store response")));
	dt = json_get(rt, "data");
	dt = dt ? dt : json_get(json_get(rt, "ocs"), "data");
	ni = IS_A(dt) ? AC(dt) : 0;
	for (i = 0; i < ni; i++) {
		CT(!JT(it = AX(dt, i), "downloadlink1", lk, 2048));
		nd++, cn = JT(it, "name", in, 256);
		if (cn && NEQ(cn, nm)) {
			best = it, ex = 1;
			break;
		}
		I((sc = cn && NCNT(cn, nm) ? 2 : 1) > bsc,
		  (best = it, bsc = sc));
	}
	RV(!nd, (jfree(rt), 1));
	if (strict && !ex && nd > 1) {
		printf("No exact match for '%s'; similar themes:\n", nm);
		for (i = 0; i < ni; i++) {
			CT(!JT(it = AX(dt, i), "downloadlink1", lk, 2048));
			sn = JT(it, "name", in, 256);
			S(qn, 160, sn && strpbrk(sn, " \t[]") ? "'%s'" : "%s",
			  NV(sn));
			printf("  %-30s  %-24s  %-10s  %s downloads\n", qn,
			       JT(it, "typename", tp, 128) ? tp : "",
			       JT(it, "version", vr, 64) ? vr : "-",
			       JT(it, "downloads", dls, 64) ? dls : "0");
		}
		return jfree(rt), -2;
	}
	JT(best, "downloadlink1", lk, 2048);
	I(!JT(best, "name", in, 256), S(in, 256, "%s", nm));
	I(!JT(best, "downloadname1", dln, 512), *dln = 0);
	EG(!(st = mak4_mktemp(0, "mak4-dl", 1)), out, "mktemp failed");
	cp = CS(lk), I((q = strpbrk(cp, "?#")), *(char *)q = 0), bs = pb(cp);
	q = NE(bs) && pkg_ext(bs, 0) >= 0 ? bs : NE(dln) ? pb(dln) : in;
	q = q == in && NE(bs) && !EQ(bs, "/") ? bs : q;
	sanitize_slug(q, fm, 256), free(cp), pkg = PF("%s/%s", st, fm);
	printf("Downloading %s from KDE Store...\n", in), fflush(stdout);
	cdl(lk, pkg)                   ? (void)errf("download %s", lk) :
	inst_pkg(pkg, fm, c->kd, inst) ? (void)errf("install %s failed", nm) :
					 (I(dl, *dl = 1), (void)(rc = 0));
out:
	I(st, RM(st));
	return free(pkg), free(st), jfree(rt), rc;
}
static int
res_loc(const char *nm, const struct ctx *c, struct spec **out)
{
	static const char *fb[3] = { "oxygen", "breeze", "breeze-dark" };
	static const char *tk[2] = { "plasma_theme", "icon_theme" };
	struct spec *s = ecalloc(1, sizeof(*s));
	char sb[PM], df[PM], *ld, *pd, *cf, *id = 0, *hkp, *v[4] = { 0 },
					    **f = s->f;
	const char *lb, *pt;
	int i;
	*out = 0, f[0] = CS(nm);
	if ((ld = FK(c, nm, 0))) {
		lb = pb(ld), f[1] = CS(lb);
		I(J2(df, ld, "contents/defaults"), ini_r(df, 0, lk_ini, v, 4));
		pt = v[0];
		I(pt && EQ(pt, "default") && ST(lb, "org.kde.breeze") &&
		          !H("default", 1),
		  pt = "breeze");
		f[2] = CS(pt ? pt : nm), f[3] = v[1], f[4] = v[2];
		f[5] = FK(c, f[2], 1), f[6] = FK(c, f[3], 2),
		f[9] = FK(c, f[4], 3);
		I(v[3] && !(f[10] = FK(c, v[3], 4)) &&
		          ST(v[3], "__aurorae__svg__"),
		  f[10] = FK(c, v[3] + 16, 4));
		return free(v[0]), free(v[3]), free(ld), *out = s, 0;
	}
	if ((pd = FK(c, nm, 1))) {
		f[2] = CS(pb(pd)), f[5] = pd;
		f[6] = (f[6] = FK(c, nm, 2)) ? f[6] : FK(c, f[2], 2);
		f[3] = f[6] ? CS(scol(pb(f[6]), sb)) : 0;
		id = (id = FK(c, nm, 3)) ? id : FK(c, f[2], 3),
		f[10] = FK(c, nm, 4);
	} else if ((cf = FK(c, nm, 2))) {
		ini_r(c->st, "Theme", tk, v, 2);
		s->so = 1, f[3] = CS(scol(pb(cf), sb)), f[6] = cf;
		f[2] = CS(v[0] ? v[0] : "oxygen"), f[5] = FK(c, f[2], 1);
		id = v[1] ? FK(c, v[1], 3) : 0, frv(v, 2);
	} else
		return frv(f, 11), free(s), 1;
	for (i = 0; i < 3 && !id; i++)
		id = FK(c, fb[i], 3);
	I(id, (f[4] = CS(pb(id)), f[9] = id));
	return *out = s, 0;
}
static int
ens_c(const struct ctx *c, const char *nm, const char *ct, int k, char **o,
      int *dl)
{
	char *in = 0;
	int r;
	RV(!NE(nm) || *o, 0);
	RV((r = fetch_kde(c, nm, ct, 0, dl, &in)) < 0, (free(in), -1));
	I(!r && !(*o = FK(c, nm, k)) && NE(in), *o = FK(c, in, k));
	return free(in), 0;
}
static int
res_spec(const char *nm, const struct ctx *c, int ft, int *dl,
         struct spec **out)
{
	static const char *cs[3] = { "104", "112", "132" };
	struct spec *s = 0;
	char db[PM], bn[256], *hkp, *in = 0, *sb, *dc, **f;
	const char *lp = "libplasma";
	int got = 0, rc, fr, i;
	*out = 0, I(dl, *dl = 0);
	if ((rc = res_loc(nm, c, &s))) {
		RV(!ft, 1);
		RV((fr = fetch_kde(c, nm, "722x104x112", 1, &got, &in)),
		   (free(in), fr < 0 ? fr : 1));
		I((rc = res_loc(nm, c, &s)) && NE(in),
		  rc = res_loc(in, c, &s));
		RV((free(in), rc), 1);
		free(s->f[0]), s->f[0] = CS(nm);
	}
	f = s->f;
	if (ft) {
		for (i = 0; i < 3; i++)
			G(ens_c(c, f[2 + i], cs[i], i + 1,
			        &f[i == 2 ? 9 : 5 + i], &got) < 0,
			  fail);
		G(f[5] && !H("breeze", 1) && fetch_tars(c, &lp, 1, &got),
		  fail);
	}
	if (!f[7] && NE(f[3]) && NE(f[6]) && sfx(f[3], "dark", 1) &&
	    strlen(f[3]) > 4)
		S(bn, 256, "%.*s", (int)(strlen(f[3]) - 4), f[3]),
			(sb = FK(c, bn, 2)) && !EQ(sb, f[6]) ?
				(void)(f[7] = f[6], f[6] = sb) :
				free(sb);
	if (c->deco) {
		dc = FK(c, c->deco, 4);
		G(!dc && ft && ens_c(c, c->deco, "717x114", 4, &dc, &got) < 0,
		  fail);
		EG(!dc, fail, "decoration not found: %s", c->deco);
		free(f[10]), f[10] = dc;
	} else
		I(!f[10] && f[2], f[10] = FK(c, f[2], 4));
	I(f[5] && hc(f[5], "colors", 0), f[8] = PF("%s/colors", f[5]));
	I(dl, *dl = got);
	I(ft && !got,
	  (printf("Loading %s sources from %s...\n", nm, dpath(c->kd, db)),
	   fflush(stdout)));
	return *out = s, 0;
fail:
	return frv(f, 11), free(s), -1;
}
static int
swap_as(const struct ctx *c, const char *src)
{
	char st[PM];
	int rc;
	RV(!SN(st, PM, "%s/.assets-stage.%d", c->da, (int)getpid()), -1);
	mkdir_p(c->da), RM(st);
	RV(!CLCP(src, st) || (rc = cache_publish(st, c->as)) < 0,
	   (RM(st), -1));
	return I(rc > 0, RM(st)), 0;
}
static int
start_j(struct ex *x, struct vec *a, const char *lg, const char *lb,
        const char *tg)
{
	int rc = 0;
	x->j[x->n].lb = lb, x->j[x->n].tg = tg, x->j[x->n].pid = 0;
	if (!J2(x->j[x->n].log, x->st, lg) ||
	    spawn_p(vargv(a), x->ep, x->j[x->n].log, x->vb, &x->j[x->n].pid))
		rc = -errf("%s failed for %s", lb, tg);
	else
		x->n++;
	return vfree(a), rc;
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
		x->j[i].pid = 0, unlink(x->j[i].log);
	}
	return fl ? -1 : 0;
}
static int
exp_assets(const struct ctx *c, const struct spec *s, const char *cdir)
{
	static const char *subs[8] = { "panel", "panel/solid", "dock",
	                               "tasks", "buttons",     "tray",
	                               "icons", "theme.meta" };
	static const char *bns[4] = { "panel-export", "tasks-export",
	                              "buttons-export", "icon-export" };
	static const char *drp[7] = {
		"MAK4_LOOK_AND_FEEL=", "MAK4_THEME=", "MAK4_COLOR_SCHEME=",
		"MAK4_ICON_THEME=",    "MAK4_ROOT=",  "MAK4_DATA_DIR=",
		"MAK4_VENDOR_DIR="
	};
	static const struct {
		int b, so, oi;
		const char *m, *l, *lb;
	} fr[3] = { { 0, 0, 0, "[1/5] Exporting panel frames...", ".panel.log",
	              "panel-export" },
	            { 0, 1, 1, 0, ".panel-solid.log", "panel-export solid" },
	            { 1, 0, 3, "[2/5] Exporting task frames...", ".tasks.log",
		      "tasks-export" } };
	char *const *f = s->f, bn[4][PM], out[8][PM], st[PM], pc[PM], src[PM];
	char *bd, *tb, *fb[4];
	struct ex x = { { { 0 } }, 0, 0, st, c->vb };
	struct vec env = { 0 }, a = { 0 };
	const char *fin = st, *pin = f[5] ? f[5] : f[2],
		   *cf = f[6] ? f[6] : f[8];
	const char *pcol = !s->so && f[8] ? f[8] : cf,
		   *scol = f[7] ? f[7] : cf, *nm;
	size_t i, j;
	int rc = -1, ok = 0, m, irc, k;
	RV(!c->as || !NE(pin), -errf("missing data dir or theme: %s", f[0]));
	for (i = 0; i < 4; i++) {
		nm = i == 2 && f[10] ? "aurorae-export" : bns[i];
		RV(!SN(bn[i], PM, "%s/build/%s", c->rt, nm) ||
		           ((i < 3 || f[9]) && access(bn[i], X_OK)),
		   -errf("missing exporter under %s/build", c->rt));
	}
	RV(!SN(st, PM, "%s/.stage.%d", c->da, (int)getpid()), -1);
	for (i = 0; i < 8; i++)
		RV(!J2(out[i], st, subs[i]), -1);
	for (i = 0; environ[i]; i++) {
		for (j = 0; j < 7 && !ST(environ[i], drp[j]); j++)
			;
		I(j == 7, vpush(&env, environ[i]));
	}
	vpushf(&env, "MAK4_ROOT=%s", c->rt),
		vpushf(&env, "MAK4_DATA_DIR=%s", c->da);
	vpush(&env, "MAK4_VENDOR_DIR="), x.ep = vargv(&env);
	mkdir_p(c->da), RM(st), mkdir_p(st);
	for (i = 0; i < 3; i++) {
		I(fr[i].m, STEP(fr[i].m)), vpush(&a, bn[fr[i].b]);
		I(fr[i].so, vpush(&a, "--solid")), P2(&a, "--data-dir", c->da);
		PCF(&a, c, pcol, scol), P2(&a, pin, out[fr[i].oi]);
		G(start_j(&x, &a, fr[i].l, fr[i].lb, f[0]) < 0, fail);
	}
	STEP("[3/5] Exporting window buttons..."), vpush(&a, bn[2]);
	I(f[10], (PCF(&a, c, pcol, scol), vpush(&a, f[10]))),
		vpush(&a, out[4]);
	I(!f[10] && NE(cf), (vpush(&a, cf), I(NE(f[7]), vpush(&a, f[7]))));
	G(start_j(&x, &a, ".buttons.log",
	          f[10] ? "aurorae-export" : "buttons-export",
	          f[10] ? f[10] : f[0]) < 0,
	  fail);
	STEP("[4/5] Exporting tray and app icons...");
	if (f[9]) {
		tb = mak4_resolve_icon_table(c->rt, f[4],
		                             (const char *const *)c->dirs.v,
		                             c->dirs.n);
		for (i = 0; i < 4; i++)
			fb[i] = FK(c, i & 1 ? "oxygen" : "breeze",
			           i < 2 ? 1 : 3);
		I(tb && !FE(tb), (free(tb), tb = 0));
		for (m = irc = 0; m < 2 && !irc; m++) {
			P2(&a, bn[3], m ? "icons" : "tray");
			for (k = m * 2; k < 4; k++)
				I(!(k & 1), P2(&a, k ? "--icons" : "--plasma",
				               k ? f[9] : pin)),
					I(fb[k] &&
					          !EQ(fb[k],
					              k < 2 ? pin : f[9]) &&
					          (!(k & 1) || !fb[k - 1] ||
					           !EQ(fb[k], fb[k - 1])),
					  P2(&a,
					     k < 2 ? "--fallback-plasma" :
					             "--fallback-icons",
					     fb[k]));
			I(m, P2(&a, "--plasma", pin)), PCF(&a, c, pcol, scol);
			I(m && tb, P2(&a, "--table", tb)),
				P2(&a, "--out", out[5 + m]);
			irc = start_j(&x, &a, m ? ".icons.log" : ".tray.log",
			              m ? "icon-export icons" :
			                  "icon-export tray",
			              f[0]);
		}
		free(tb), frv(fb, 4);
		G(irc < 0, fail);
	}
	G(wait_ex(&x) < 0, fail);
	if (J2(pc, out[0], "plasmarc")) {
		ok = f[5] && J2(src, f[5], "plasmarc") && FE(src) &&
		     !CP(src, pc);
		for (i = 0; !ok && i < c->dirs.n; i++)
			ok = J2(src, c->dirs.v[i],
			        "plasma/desktoptheme/breeze/plasmarc") &&
			     FE(src) && !CP(src, pc);
		I(!ok,
		  ok = !watomic(pc, "[BlurBehindEffect]\nenabled=true\n"));
	}
	EG(!ok || !CLCP(out[0], out[2]), fail, "stage dock assets failed");
	bd = PF("name=%s\naccent=%s\ndecoration=%s\nversion=%s\n", f[0],
	        c->ha ? c->hex : "", NV(f[10]), CACHE_TAG);
	ok = !watomic(out[7], bd), free(bd);
	EG(!ok, fail, "write theme.meta failed");
	I(cdir && (mkdir_p(c->ca), RM(cdir), !rename(st, cdir)), fin = cdir);
	I((rc = swap_as(c, fin)) < 0, errf("install assets failed"));
fail:
	I(rc < 0, wait_ex(&x));
	return RM(st), vfree(&env), rc;
}
static int
upd_json(const struct ctx *c, const char *dst, const char *tpl,
         const struct spec *s, int seed)
{
	static const char *mg[4] = { "Colors:Window", "Colors:View",
	                             "Colors:Selection", "WM" };
	static const char *mk[6] = { "BackgroundNormal",    "ForegroundNormal",
	                             "BackgroundAlternate", "DecorationFocus",
	                             "activeBackground",    "ForegroundLink" };
	static const char mp[31] =
		"\0\0\0\0\1\0\1\0\1\1\1\1\2\2\0\2\2\2\2\0\3\2\3\4\2\0\5\3\2\1";
	static const double dk[3] = { 35. / 255, 38. / 255, 41. / 255 };
	const char *sp = FE(dst) ? dst : tpl, *srcs[2];
	char *const *f = s->f, *raw, *enc = 0, *tx[2] = { 0 }, val[128];
	CFTypeRef cfg, tc;
	struct kde_rgb cr;
	double cols[4][3], lum;
	int have[4] = { 0 }, any = 0, rc, k;
	size_t i, j;
	void *pl;
	id dt, ar;
	CFIndex n;
	RV(!NE(dst) || (!FE(dst) && !seed), 0);
	RV(!(raw = RT(sp)), errf("missing %s", sp));
	cfg = json_decode(raw), free(raw);
	RV(!IS_D(cfg), (jfree(cfg), errf("invalid JSON: %s", sp)));
	srcs[0] = s->so ? (f[7] ? f[7] : f[6]) : f[8];
	srcs[1] = s->so ? f[8] : f[6];
	for (i = 0; i < 2; i++)
		I((tx[i] = NE(srcs[i]) && !(i && srcs[0] &&
		                            EQ(srcs[1], srcs[0])) ?
		                   RT(srcs[i]) :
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
	free(tx[0]), free(tx[1]);
	if (any)
		I(!have[3] && have[1],
		  (memcpy(cols[3], cols[1], 24), have[3] = 1));
	else if ((NEQ(f[0], "oxygen") || NEQ(f[0], "org.kde.oxygen")) &&
	         FE(tpl)) {
		raw = RT(tpl), tc = raw ? json_decode(raw) : 0, free(raw);
		for (i = 0; IS_D(tc) && i < 4; i++)
			have[i] = copy_json_color(tc, cks[i], cols[i]);
		jfree(tc);
	}
	if (c->ha) {
		for (i = 0; i < 3; i++)
			cols[2][i] = c->rgb[i] / 255.;
		lum = .2126 * cols[2][0] + .7152 * cols[2][1] +
		      .0722 * cols[2][2];
		for (i = 0; i < 3; i++)
			cols[3][i] = lum > .5 ? dk[i] : 1;
		have[2] = have[3] = 1;
	}
	pl = objc_autoreleasePoolPush();
	for (i = 0; i < 4; i++)
		if (have[i]) {
			for (ar = mak4_arr(), j = 0; j < 3; j++)
				mak4_add(ar, mak4_number(cols[i][j]));
			mak4_put((id)cfg, cks[i], ar);
		}
	dt = MSG3(id, CLS("NSJSONSerialization"),
	          "dataWithJSONObject:options:error:", id, (id)cfg,
	          unsigned long, 3UL, id *, 0);
	I(dt,
	  (n = CFDataGetLength((CFDataRef)dt), enc = emalloc((size_t)n + 2),
	   memcpy(enc, CFDataGetBytePtr((CFDataRef)dt), (size_t)n),
	   enc[n] = '\n', enc[n + 1] = 0));
	objc_autoreleasePoolPop(pl), jfree(cfg);
	rc = enc ? watomic(dst, enc) : -1, free(enc);
	return rc < 0 ? errf("write %s", dst) : 0;
}
int
mak4_theme_switch(const char *root, const char *self, const char *settings,
                  int argc, char **argv)
{
	static const char *rl[6] = { "panel",   "dock", "tasks",
	                             "buttons", "tray", "icons" };
	static const char *sk[7] = { "name",         "look_and_feel",
	                             "plasma_theme", "color_scheme",
	                             "icon_theme",   "decoration",
	                             "accent" };
	static const char *ms[4][3] = {
		{ "on/dock-background", "-d", "background" },
		{ "on/dock-finder-icon", "-d", "finder-icon" },
		{ "on/dock-trash-icon", "-d", "trash-icon" },
		{ "on/finder-folder-previews", "-f", "folder-previews" }
	};
	struct ctx c = { 0 };
	struct mak4_sb nm = { 0 };
	struct vec ls = { 0 };
	struct spec *sp = 0, *lsp = 0;
	const char *ar = 0, *e, *sb, *hm = getenv("HOME"), *a,
		   *tmp = getenv("TMPDIR"), *am[7][2] = { { 0 } };
	const char *lnf, *pl, *sc, *ic, *cp, *ev, *use_nm, *ck = 0, *hf;
	char dd[PM], c1[PM], dr[1024], p[PM], mt[PM], db[PM],
		lg[PM] = "", ck_buf[PM], ax[32] = "";
	char *st[7], *lr[3] = { 0 }, *ld, *raw, *cdir = 0, *cc = 0, *bd,
		     *av[5], **f;
	CFTypeRef cfg;
	double rgb[3];
	uint64_t t0;
	int md = 0, eo = 0, i, rc = 2, hu[6], any = 0, all = 1, oxy, ch, bh,
	    dl = 0, rel = 0, rrc, hb = 0;
	size_t ix, j, n = 0, v;
	c.nr = (ev = getenv("MAK4_THEME_NO_RELOAD")) && *ev && !EQ(ev, "0");
	c.vb = (ev = getenv("MAK4_VERBOSE")) && *ev && !EQ(ev, "0");
	for (i = 0; i < argc; i++) {
		a = argv[i];
		if (eo || *a != '-' || !a[1]) {
			EG(md, bad, "unexpected argument '%s'", a);
			I(nm.len, mak4_sb_addc(&nm, ' ')),
				mak4_sb_adds(&nm, a);
			continue;
		}
		CT(EQ(a, "--") && (eo = 1));
		RV(EQ(a, "-h"), (mak4_sb_free(&nm), fputs(usg, stdout), 0));
		CT((EQ(a, "-v") && (c.vb = 1)) ||
		   (EQ(a, "--no-reload") && (c.nr = 1)) ||
		   (EQ(a, "--rebuild") && (c.rb = 1)));
		CT((ST(a, "--accent=") && (ar = a + 9)) ||
		   (ST(a, "--decoration=") && (c.deco = a + 13)));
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
	e = NE(root) ? root : getenv("MAK4_ROOT"), c.rt = CS(NE(e) ? e : ".");
	sb = NE(self) ? self : getenv("MAK4_SELF");
	I(!NE(sb) && ((J2(c1, c.rt, "mak4") && !access(c1, X_OK)) ||
	              (J2(c1, c.rt, "build/mak4") && !access(c1, X_OK))),
	  sb = c1);
	c.sf = CS(NE(sb) ? sb : "mak4");
	I(mak4_kde_data_dir(dd, PM),
	  (c.da = CS(dd), c.kd = PF("%s/kde", dd), c.as = PF("%s/assets", dd),
	   c.ca = PF("%s/cache", dd), c.st = PF("%s/theme", dd)));
	e = NE(settings) ? settings : getenv("MAK4_CONFIG_DIR");
	c.cg = NE(e)  ? CS(e) :
	       NE(hm) ? PF("%s/Library/Application Support/mak4", hm) :
	                0;
	I(NE(e = getenv("MAK4_MENU_CONFIG")), c.pj = CS(e));
	I(c.cg, (c.pj = c.pj ? c.pj : PF("%s/panel.json", c.cg),
	         c.mj = PF("%s/menubar.json", c.cg)));
	c.ds = PF("%s/mak4", NE(tmp) ? tmp : "/tmp");
	I(NE(c.da),
	  (I(J2(p, c.da, "kde"), VA(&c.dirs, p)), VA(&c.dirs, c.da)));
	for (ix = 0; (rc = mak4_kde_search_dir(ix, dr, 1024)) >= 0; ix++)
		I(rc, VA(&c.dirs, dr));
	I(J2(p, c.rt, "../../share/mak4") && DE(p), VA(&c.dirs, p));
	if (md == 2) {
		puts(c.vb ? "Default:\n  oxygen (bundled)" :
		            "Default: oxygen (bundled)");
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
			I(!c.vb && ls.n, putchar('\n')), vfree(&ls);
		}
		rc = 0;
		goto done;
	}
	if (md == 1 || !nm.len) {
		ini_r(c.st, "Theme", sk, st, 7);
		lnf = PK("MAK4_LOOK_AND_FEEL", st[1], "", "org.kde.oxygen");
		I((ld = FK(&c, lnf, 0)), (I(J2(p, ld, "contents/defaults"),
		                            ini_r(p, 0, lk_ini, lr, 3)),
		                          free(ld)));
		pl = PK("MAK4_THEME", st[2], lr[0], "oxygen");
		sc = PK("MAK4_COLOR_SCHEME", st[3], lr[1], "OxygenDark");
		ic = PK("MAK4_ICON_THEME", st[4], lr[2], "oxygen");
		for (ix = 0; ix < 6; ix++)
			hu[ix] = hc(c.as, rl[ix], 1), any |= hu[ix],
			all &= hu[ix];
		printf("Theme: %s\nLook-and-Feel: %s\nPlasma theme: %s\n"
		       "Color scheme: %s\nIcon theme: %s\n",
		       NE(st[0]) ? st[0] : pl, lnf, pl, sc, ic);
		I(NE(st[5]), printf("Decoration: %s\n", st[5]));
		I(NE(st[6]), printf("Accent: %s\n", st[6]));
		any ? printf("Assets: %s (%s)\n", c.as,
		             all ? "user" : "user, mixed") :
		      printf("Assets: %s/assets (bundled)\n", c.rt);
		if (c.vb) {
			J2(p, c.rt, "config/panel.json"),
				cp = FE(c.pj) ? c.pj : p;
			raw = RT(cp), cfg = raw ? json_decode(raw) : 0;
			for (ix = 0; ix < 6; ix++)
				printf("  %s: %s%s/%s (%s)\n", rl[ix],
				       hu[ix] ? c.as : c.rt,
				       hu[ix] ? "" : "/assets", rl[ix],
				       hu[ix] ? "user" : "bundled");
			printf("Panel config: %s\n", cp);
			for (ix = 0; ix < 4; ix++)
				printf("  %s: ", cks[ix]),
					copy_json_color(cfg, cks[ix], rgb) ?
						printf("[%.4g, %.4g, %.4g]\n",
						       rgb[0], rgb[1],
						       rgb[2]) :
						puts("unset");
			jfree(cfg), free(raw);
		}
		frv(lr, 3), frv(st, 7), rc = 0;
		goto done;
	}
	t0 = mak4_now_ms(), rc = 1;
	use_nm = nm.data;
	oxy = NEQ(use_nm, "oxygen") || NEQ(use_nm, "org.kde.oxygen");
	bh = !c.rb && oxy && !c.ha && !NE(c.deco) &&
	     hc(c.rt, "assets/panel/pieces.tsv", 0) &&
	     hc(c.rt, "assets/tasks/pieces.tsv", 0) &&
	     hc(c.rt, "assets/icons", 1);
	if (!bh && !res_loc(nm.data, &c, &lsp)) {
		ck = NE(lsp->f[1]) ? lsp->f[1] :
		     NE(lsp->f[2]) ? lsp->f[2] :
		                     lsp->f[3];
		if (NE(ck) && NEQ(nm.data, ck)) {
			SN(ck_buf, sizeof(ck_buf), "%s", ck);
			use_nm = ck_buf;
		}
		cdir = theme_cdir(&c, NE(ck) ? ck : use_nm);
		if (!c.rb && !cache_ready(cdir) && NE(ck) &&
		    !NEQ(nm.data, ck) && (cc = theme_cdir(&c, nm.data))) {
			if (cache_ready(cc)) {
				free(cdir);
				cdir = cc;
			} else {
				free(cc);
			}
		}
		frv(lsp->f, 11);
		free(lsp);
		lsp = 0;
	} else {
		cdir = theme_cdir(&c, use_nm);
	}
	ch = !c.rb && cache_ready(cdir);
	if (ch)
		bh = 0;
	if (ch || bh) {
		if (ch) {
			printf("Loading theme %s from %s...\n", use_nm,
			       dpath(c.da, db));
			fflush(stdout);
			EG(swap_as(&c, cdir) < 0, sw_out,
			   "load cached assets");
		} else
			STEP("Loading theme oxygen from bundled assets..."),
				I(c.as, RM(c.as));
		if (res_spec(use_nm, &c, 0, &dl, &sp))
			sp = ecalloc(1, sizeof(*sp)),
			sp->f[0] = CS(bh ? "oxygen" : use_nm),
			I(oxy, (sp->f[1] = CS("org.kde.oxygen"),
			        sp->f[2] = CS("oxygen"),
			        sp->f[3] = CS("OxygenDark"),
			        sp->f[4] = CS("oxygen")));
	} else {
		EG((rrc = res_spec(use_nm, &c, 1, &dl, &sp)) > 0, sw_out,
		   "unknown theme: %s", use_nm);
		G(rrc < 0 || exp_assets(&c, sp, cdir) < 0, sw_out);
	}
	f = sp->f, STEP("[5/5] Applying theme...");
	EG(!NE(c.pj), sw_out, "no panel.json");
	G(!J2(p, c.rt, "config/panel.json") ||
	          !J2(mt, c.rt, "config/menubar.json") ||
	          upd_json(&c, c.pj, p, sp, 1) ||
	          (NE(c.mj) && FE(c.mj) && upd_json(&c, c.mj, mt, sp, 0)),
	  sw_out);
	bd = PF("[Theme]\nname=%s\nlook_and_feel=%s\nplasma_theme=%s\n"
	        "color_scheme=%s\ncolor_file=%s\nicon_theme=%s\ndecoration=%"
	        "s\naccent=%s\n",
	        NV(f[0]), NV(f[1]), NV(f[2]), NV(f[3]), f[6] ? f[6] : NV(f[8]),
	        NV(f[4]), NV(f[10]), c.ha ? c.hex : "");
	rrc = watomic(c.st, bd), free(bd);
	EG(rrc < 0, sw_out, "write %s", c.st);
	if (!c.nr) {
		for (ix = 0; ix < 2 && !n; ix++)
			I(J2(p, c.ds, ix ? "menu-bar-host" : "panel") &&
			          (hc(p, "restore.pending", 0) ||
			           (J2(mt, p, "host.pid") && ALV(mt)) ||
			           (J2(mt, p, "menus.pid") && ALV(mt))),
			  am[n++][0] = ix ? "-m" : "-p");
		I(!n && live_session(c.ds) && (hf = live_host_flag()),
		  am[n++][0] = hf);
		for (ix = 0; ix < 4; ix++)
			I(hc(c.ds, ms[ix][0], 0),
			  (am[n][0] = ms[ix][1], am[n++][1] = ms[ix][2]));
		I(hc(c.ds, "on/window-buttons", 0) ||
		          (J2(p, c.ds, "window-buttons.pid") && ALV(p)),
		  (am[n++][0] = "-b", hb = 1));
		I(!hb && live_session(c.ds) &&
		          SN(p, PM, "org.mak4.windowbuttons.%u",
		             (unsigned)getuid()) &&
		          mak4_mach_service_alive(p),
		  am[n++][0] = "-b");
		if (n) {
			STEP("[5/5] Reloading active modules...");
			SN(lg, PM, "%s/mak4-theme-reload-%d.log",
			   NE(tmp) ? tmp : "/tmp", (int)getpid());
			for (v = 0; v < 2; v++)
				for (ix = 0; ix < n; ix++) {
					av[0] = c.sf,
					av[1] = (char *)am[ix][0],
					av[2] = am[ix][1] ? (char *)am[ix][1] :
					                    (char *)(v ? "1" :
					                                 "0"),
					av[3] = am[ix][1] ? (char *)(v ? "1" :
					                                 "0") :
					                    0,
					av[4] = 0;
					EG(run_cmd_logged(av, 0, lg, c.vb),
					   sw_out, "reload %s %d failed",
					   am[ix][0], (int)v);
				}
			rel = 1;
		}
	}
	I(c.ha, S(ax, 32, " (accent %s)", c.hex));
	printf("Theme: %s%s%s (%.2fs)\n", f[0], ax, rel ? " (reloaded)" : "",
	       (double)(mak4_now_ms() - t0) / 1000.),
		fflush(stdout), rc = 0;
sw_out:
	I(*lg, unlink(lg)), I(sp, (frv(sp->f, 11), free(sp))), free(cdir);
done:
	for (i = 0; i < 11; i++)
		free((&c.rt)[i]);
	vfree(&c.dirs);
bad:
	return mak4_sb_free(&nm), rc;
}
