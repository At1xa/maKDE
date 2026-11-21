#include <CoreGraphics/CoreGraphics.h>
#include <ctype.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../color.h"
#include "../dock/frame.h"
#include "../lru.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../raster-cache.h"
#include "image-uuid.h"
#include "panel-geometry.h"
#include "spaces.h"
#include "surface.h"
#include "../util.h"
#define CG(f) CGImageGet##f(img)
#define IS(v, t) (mkd_kind((v), "NSString") && !strcmp(mkd_utf8(v), (t)))
#define ISB(v) ((v) == (id)kCFBooleanTrue || (v) == (id)kCFBooleanFalse)
#define ISN(v) \
        (mkd_kind((v), "NSNumber") && !ISB(v) && isfinite(mkd_double(v)))
#define LO(a, b) ((a) < (b) ? (a) : (b))
#define HI(a, b) ((a) > (b) ? (a) : (b))
#define PCK(v, t, d) (ISN(v) ? mkd_double(v) : isfinite(t) ? (t) : (d))
#define EF(e, n, f, a) ((e) && (n) ? (snprintf((e), (n), (f), (a)), 0) : 0)
#define MST(p) ((p) ? (struct mat_st *)((char *)(p) + soff) : 0)
#define MP(v)                                                              \
        ((v) && iiv && pcls && mkd_kind((v), "NSVisualEffectView") &&     \
                         object_getClass(object_getIvar(v, iiv)) == pcls ? \
                 object_getIvar(v, iiv) :                                  \
                 0)
#define CRN(s, x, y, a, b)                                      \
        ((s).w > 0 && (s).h > 0 ? (PRF){ x, y, (s).w, (s).h } : \
                                  (PRF){ a, b, 0, 0 })
#define SPD(m, h, t, e) \
        (!(gb & (m)) ? 0. : ((h) >= 0 ? (h) : d ? (int)(t) : (t)) + (e))
static inline void
split_axis(double a, double *w, double *b, double *v)
{
	if (a + *w > *b) {
		double se = fmin(a + *w, *b + *v);
		double ss = fmax(a, *b);
		double sh = (se - ss) / 2.0;
		*w = se - sh - a;
		*v = *b + *v - ss - sh;
		*b = ss + sh;
	}
}
typedef const char *CS;
typedef struct mkd_raster_key RK;
typedef struct mkd_raster_cache RC;
typedef struct mkd_panel_assets PA;
typedef struct mkd_panel_config PC;
typedef struct mkd_panel_insets PI;
typedef struct mkd_panel_continuous PCO;
typedef struct mkd_panel_rect PR;
typedef struct mkd_panel_rectf PRF;
typedef struct mkd_contrast CT;
struct mat_par {
	long long material, blending;
	double radius;
	unsigned char flags[8];
};
struct mat_st {
	id bd;
	int str;
	CT ct;
};
const double mkd_panel_out_cubic[4] = { 1. / 3, 1, 2. / 3, 1 };
const double mkd_panel_bsig[16] = { 0,     2.01,  2.61,  6.97,  8.23,  14.79,
                                     18.09, 21.51, 24.64, 27.85, 43.65, 52.38,
                                     61.63, 71.02, 80.08, 89.54 };
struct margin_ent {
	char *dir;
	CS side;
	double m[4];
};
static pthread_mutex_t clk = PTHREAD_MUTEX_INITIALIZER;
struct theme_ent {
	char *dir;
	struct timespec mtime;
	off_t size;
	int exists;
	struct mkd_panel_theme th;
};
static struct theme_ent *tc[4];
static size_t tcn;
static RC imgs;
static PA *ac[8];
static size_t acn;
static struct margin_ent *mc[8];
static size_t mcn;
static Class pcls;
static Ivar iiv;
static ptrdiff_t soff;
static char bd_key;
PCO
mkd_panel_lcore(PC c, PR s, int cl, int md, int dc, int *to)
{
	PCO g = { 0 };
	int lo = HI(20, md), th = LO(HI(c.thickness, lo), HI(lo, s.h / 2)),
	    off = c.align == 1 ? 0 : HI(0, c.offset), ms = HI(10, s.w - off),
	    mn = LO(HI((c.minLength > 0 ? c.minLength : s.w), 10), ms),
	    mx = LO(HI((c.maxLength > 0 ? c.maxLength : s.w), 10), ms),
	    m = HI(10, mn);
	double fl = LO(HI(c.floatingness, 0.), 1.), ep = dc ? 0 : 1e-9,
	       gp = c.floating ? (dc ? round(8 * fl) : 8 * fl) : 0,
	       tt = th + 2 * gp, co = c.length == 2 ? off : 0, lx, ty, wx,
	       ln = c.length == 1 ? fmax(tt, fmin(s.w, cl + 2 * gp)) :
	            c.length == 2 ? fmin(fmax(cl + 2 * gp, m),
	                                 fmax(m, fmin(mx, s.w - off))) :
	                            s.w;
	wx = c.align == 2 ? s.x + s.w - co - ln :
	     c.align != 1 ? s.x + co :
	     dc           ? s.x + (s.w - 1) / 2 + (int)co - ((int)ln - 1) / 2 :
	                    s.x + (s.w - ln) / 2 + co;
	g.window = (PRF){ wx, c.location ? s.y + s.h - tt : s.y, ln, tt };
	g.frame = (PRF){ gp, gp, ln - 2 * gp, th }, lx = wx + gp,
	ty = g.window.y + gp;
	g.borders =
		15u & ~(gp <= ep ? (c.location ? 2u : 1u) : 0u) &
		~((lx <= s.x + ep) * 4u |
		  (lx + g.frame.w >= s.x + s.w - ep) * 8u |
		  (ty <= s.y + ep) * 1u | (ty + th >= s.y + s.h - ep) * 2u);
	return to ? (*to = th) : 0, g;
}
struct mkd_panel_geometry
mkd_panel_layout(PC c, PR s, int cl, PI fx, int md)
{
	int th = 0, gp, sp;
	PCO f = mkd_panel_lcore(c, s, cl, md, 1, &th);
	gp = (int)f.frame.x;
	sp = HI(1, th - 22) / 2;
	return (struct mkd_panel_geometry){
		{ f.window.x, f.window.y, f.window.w, f.window.h },
		{ gp, gp, f.frame.w, th },
		f.borders,
		{ gp + LO(sp, fx.left + 4), gp + LO(sp, fx.top),
		  gp + LO(sp, fx.right + 4), gp + LO(sp, fx.bottom) }
	};
}
struct mkd_panel_shadow
mkd_panel_score(PCO g, const struct mkd_panel_size t[8], PI h, int d)
{
	static const unsigned sd[8] = { 1, 9, 8, 10, 2, 6, 4, 5 };
	struct mkd_panel_shadow o = { 0 };
	struct mkd_panel_size s[8] = { 0 };
	unsigned gb = g.borders;
	PRF f = g.frame, w = g.window, tl, tr, br, bl, tp, rt, bt, lt, ds[8];
	double pl = SPD(4, h.left, t[6].w, -f.x),
	       pt = SPD(1, h.top, t[0].h, -f.y),
	       pr = SPD(8, h.right, t[2].w, f.x + f.w - w.w),
	       pb = SPD(2, h.bottom, t[4].h, f.y + f.h - w.h), l = -pl,
	       u = -pt, r = w.w + pr, b = w.h + pb, ml, mt, mr, mb;
	int i;
	for (i = 0; i < 8; i++)
		if ((gb & sd[i]) == sd[i])
			s[i] = t[i];
	ml = fmax(fmax(s[7].w, s[6].w), s[5].w);
	mt = fmax(fmax(s[7].h, s[0].h), s[1].h);
	mr = fmax(fmax(s[1].w, s[2].w), s[3].w);
	mb = fmax(fmax(s[3].h, s[4].h), s[5].h);
	tl = CRN(s[7], l, u, l + ml, u + mt);
	tr = CRN(s[1], r - s[1].w, u, r - mr, u + mt);
	br = CRN(s[3], r - s[3].w, b - s[3].h, r - mr, b - mb);
	bl = CRN(s[5], l, b - s[5].h, l + ml, b - mb);
	split_axis(tl.x, &tl.w, &tr.x, &tr.w);
	split_axis(bl.x, &bl.w, &br.x, &br.w);
	split_axis(tl.y, &tl.h, &bl.y, &bl.h);
	split_axis(tr.y, &tr.h, &br.y, &br.h);
	tp = (PRF){ tl.x + tl.w, u, tr.x - tl.x - tl.w, s[0].h };
	rt = (PRF){ r - s[2].w, tr.y + tr.h, s[2].w, br.y - tr.y - tr.h };
	bt = (PRF){ bl.x + bl.w, b - s[4].h, br.x - bl.x - bl.w, s[4].h };
	lt = (PRF){ l, tl.y + tl.h, s[6].w, bl.y - tl.y - tl.h };
	split_axis(lt.x, &lt.w, &rt.x, &rt.w);
	split_axis(tp.y, &tp.h, &bt.y, &bt.h);
	ds[0] = tp;
	ds[1] = tr;
	ds[2] = rt;
	ds[3] = br;
	ds[4] = bt;
	ds[5] = bl;
	ds[6] = lt;
	ds[7] = tl;
	o.padding = (PI){ lround(pl), lround(pt), lround(pr), lround(pb) };
	for (i = 0; i < 8; i++) {
		double cw = !(i & 3) ? s[i].w : ds[i].w,
		       ch = (i & 3) == 2 ? s[i].h : ds[i].h;
		o.tiles[i] = (struct mkd_panel_shadow_tile){
			ds[i],
			{ i >= 1 && i <= 3 ? s[i].w - cw : 0,
			  i >= 3 && i <= 5 ? s[i].h - ch : 0, cw, ch }
		};
	}
	return o;
}
double
mkd_panel_motion_value(struct mkd_panel_motion m, double now)
{
	double t = LO(HI(((now - m.started) / .2), 0.), 1.), u = 1 - t;
	return m.from +
	       (m.target - m.from) *
	               (m.from > m.target ? t * t * t : 1 - u * u * u);
}
struct mkd_panel_appearance_state
mkd_panel_appearance_resolve(struct mkd_panel_appearance a)
{
	struct mkd_panel_appearance_state s = { 0 };
	int f = a.floating, c = a.screenCovered;
	if (a.mode >= 0 && a.mode <= 2) {
		s.floatPanel = f && !c;
		s.floatingApplets = s.floatPanel || (a.floatingApplets && !f);
		s.opaque = s.opaqueApplets =
			a.compositing && (a.mode == 1 || (!a.mode && c));
	}
	return s;
}
struct mkd_color_matrix
mkd_panel_contrast_matrix(double c, double in, double s)
{
	struct mkd_color_matrix o = { { 0 } };

	mkd_contrast_matrix(c, in, s, o.m, 5, 1, 3, 5);
	o.m[18] = 1.0f;
	return o;
}
static char *
trim(char *p)
{
	char *q;
	while (isspace((unsigned char)*p))
		p++;
	for (q = p + strlen(p); q > p && isspace((unsigned char)q[-1]);)
		*--q = 0;
	return p;
}
struct mkd_panel_theme
mkd_panel_theme_read(CS dir)
{
	static const char tk[] =
		"BlurBehindEffect\0enabled\0AdaptiveTransparency\0enabled\0"
		"ContrastEffect\0enabled\0ContrastEffect\0contrast\0"
		"ContrastEffect\0intensity\0ContrastEffect\0saturation\0";
	struct mkd_panel_theme th = { 1, 0, 0, NAN, NAN, NAN };
	int *ip[3] = { &th.blurBehind, &th.adaptiveTransparency,
	               &th.contrastEnabled },
	    i, exists;
	double *dp[3] = { &th.contrast, &th.intensity, &th.saturation }, num;
	char path[1024], ln[512], grp[64] = "", *p, *e, *k, *v, *dup;
	CS g, kn;
	struct stat st;
	struct theme_ent *te = 0, *tmp = 0;
	size_t ci;
	FILE *f;
	if (!dir || !*dir) {
		th.adaptiveTransparency = 1;
		return th;
	}
	snprintf(path, sizeof(path), "%s/plasmarc", dir);
	exists = stat(path, &st) == 0;
	pthread_mutex_lock(&clk);
	for (ci = 0; ci < tcn; ci++)
		if (!strcmp(tc[ci]->dir, dir) && tc[ci]->exists == exists &&
		    (!exists ||
		     (tc[ci]->size == st.st_size &&
		      tc[ci]->mtime.tv_sec == st.st_mtimespec.tv_sec &&
		      tc[ci]->mtime.tv_nsec == st.st_mtimespec.tv_nsec))) {
			th = tc[ci]->th;
			mkd_lru_promote(tc, sizeof(te), tcn, ci, &tmp);
			pthread_mutex_unlock(&clk);
			return th;
		}
	pthread_mutex_unlock(&clk);
	if (!exists || !(f = fopen(path, "r"))) {
		th.adaptiveTransparency = 1;
	} else {
		while (fgets(ln, 512, f)) {
			if (ln[strcspn(ln, "\r\n")] = 0,
			    !*(p = trim(ln)) || *p == '#' || *p == ';')
				continue;
			if (*p == '[' && (e = strchr(p, ']'))) {
				*e = 0;
				snprintf(grp, 64, "%s", trim(p + 1));
				continue;
			}
			if (*p == '[' || !(v = strchr(p, '=')))
				continue;
			for (*v++ = 0, k = trim(p), v = trim(v), g = tk, i = 0;
			     i < 6; i++, g = kn + strlen(kn) + 1)
				if (kn = g + strlen(g) + 1,
				    !strcmp(grp, g) && !strcmp(k, kn)) {
					if (i < 3)
						*ip[i] =
							!strcasecmp(v,
							            "true") ||
							!strcasecmp(v, "on") ||
							!strcasecmp(v,
							            "yes") ||
							(v[0] >= '1' &&
							 v[0] <= '9');
					else if (*v &&
					         isfinite((num = strtod(
								   v, &e))) &&
					         e != v && !*e)
						*dp[i - 3] = num;
					break;
				}
		}
		fclose(f);
	}
	pthread_mutex_lock(&clk);
	for (ci = 0; ci < tcn; ci++)
		if (!strcmp(tc[ci]->dir, dir)) {
			te = tc[ci];
			te->exists = exists;
			te->size = exists ? st.st_size : 0;
			te->mtime = exists ? st.st_mtimespec :
			                     (struct timespec){ 0, 0 };
			te->th = th;
			mkd_lru_promote(tc, sizeof(te), tcn, ci, &tmp);
			pthread_mutex_unlock(&clk);
			return th;
		}
	if ((dup = strdup(dir)) && (te = malloc(sizeof(*te)))) {
		te->dir = dup;
		te->exists = exists;
		te->size = exists ? st.st_size : 0;
		te->mtime =
			exists ? st.st_mtimespec : (struct timespec){ 0, 0 };
		te->th = th;
		if (tcn == 4) {
			free(tc[0]->dir);
			free(tc[0]);
			mkd_lru_shift(tc, sizeof(te), tcn);
			tc[tcn - 1] = te;
		} else {
			tc[tcn++] = te;
		}
	} else
		free(dup);
	pthread_mutex_unlock(&clk);
	return th;
}
id
mkd_surface_read(id p, unsigned long opt)
{
	id obj = mkd_json_decode(
		MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, p),
		opt);
	id sub, pa;
	if (mkd_kind(obj, "NSDictionary") &&
	    mkd_kind((sub = mkd_get(obj, "panel")), "NSDictionary")) {
		if ((pa = mkd_get(obj, "panelAssets")) &&
		    !mkd_get(sub, "panelAssets") &&
		    mkd_kind(sub, "NSMutableDictionary"))
			mkd_put(sub, "panelAssets", pa);
		return sub;
	}
	return obj;
}
static void
attach_theme_font(id cfg, id root_obj, const char *cfg_path)
{
	id th, td, f;
	const char *tname, *slash;
	char p[1024];

	if (!mkd_kind(cfg, "NSMutableDictionary") ||
	    !mkd_kind(root_obj, "NSDictionary"))
		return;
	th = mkd_get(root_obj, "theme");
	if (mkd_kind(th, "NSString") && mkd_length(th) &&
	    !mkd_get(cfg, "theme"))
		mkd_put(cfg, "theme", th);
	if (mkd_get(cfg, "themeFont") || !cfg_path ||
	    !mkd_kind(th, "NSString") || !(tname = mkd_utf8(th)) || !*tname ||
	    strchr(tname, '/') || strstr(tname, ".."))
		return;
	slash = strrchr(cfg_path, '/');
	if (!slash)
		return;
	if ((unsigned)snprintf(p, sizeof(p), "%.*s/themes/%s.json",
	                       (int)(slash - cfg_path), cfg_path,
	                       tname) >= sizeof(p))
		return;
	td = mkd_json_decode(
		MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, STR(p)),
		0);
	if (mkd_kind(td, "NSDictionary") &&
	    mkd_kind((f = mkd_get(td, "font")), "NSString") && mkd_length(f))
		mkd_put(cfg, "themeFont", f);
}
static void
merge_module_dict(id dst, id src, const char *key)
{
	id sd = mkd_get_string(src, key), dd, m;

	if (!mkd_kind(sd, "NSDictionary"))
		return;
	dd = mkd_get_string(dst, key);
	if (mkd_kind(dd, "NSDictionary")) {
		m = MID(dd, "mutableCopy");
		MV1(m, "addEntriesFromDictionary:", id, sd);
		mkd_set(dst, STR(key), m);
		CFRelease(m);
	}
}
id
mkd_surface_configuration(id rt, unsigned long opt)
{
	CS v = getenv("MKD_MENU_CONFIG"), base;
	id p = rt ? STR(v && *v ? v : "config/panel.json") : 0, full, obj, sub;
	if (!p)
		return 0;
	full = MB(p, "isAbsolutePath") ?
	               p :
	               MSG1(id, rt, "stringByAppendingPathComponent:", id, p);
	base = mkd_utf8(full);
	if (base && strlen(base) >= 12 &&
	    !strcmp(base + strlen(base) - 12, "/config.json")) {
		id def_path =
			MSG1(id, rt, "stringByAppendingPathComponent:", id,
			     STR("config/panel.json"));
		id def_cfg = mkd_surface_read(def_path, opt | 1UL);

		obj = mkd_json_decode(MSG1(id, CLS("NSData"),
		                           "dataWithContentsOfFile:", id,
		                           full),
		                      opt);
		if (!mkd_kind(obj, "NSDictionary"))
			return obj;
		sub = mkd_get(obj, "panel");
		if (mkd_kind(sub, "NSDictionary")) {
			if (mkd_kind(def_cfg, "NSMutableDictionary")) {
				id saved_tm = mkd_get(def_cfg, "taskManager"),
				   saved_gm = mkd_get(def_cfg, "globalMenu"),
				   saved_st = mkd_get(def_cfg, "systemTray");
				if (saved_tm)
					CFRetain(saved_tm);
				if (saved_gm)
					CFRetain(saved_gm);
				if (saved_st)
					CFRetain(saved_st);
				MV1(def_cfg, "addEntriesFromDictionary:", id,
				    sub);
				if (saved_tm) {
					mkd_put(def_cfg, "taskManager",
					        saved_tm);
					merge_module_dict(def_cfg, sub,
					                  "taskManager");
					CFRelease(saved_tm);
				}
				if (saved_gm) {
					mkd_put(def_cfg, "globalMenu",
					        saved_gm);
					merge_module_dict(def_cfg, sub,
					                  "globalMenu");
					CFRelease(saved_gm);
				}
				if (saved_st) {
					mkd_put(def_cfg, "systemTray",
					        saved_st);
					merge_module_dict(def_cfg, sub,
					                  "systemTray");
					CFRelease(saved_st);
				}
				attach_theme_font(def_cfg, obj, base);
				return def_cfg;
			}
			return sub;
		}
		if (mkd_get(obj, "theme") || mkd_get(obj, "icons") ||
		    mkd_get(obj, "menubar") || mkd_get(obj, "dock") ||
		    mkd_get(obj, "finder") || mkd_get(obj, "windowButtons") ||
		    !mkd_count(obj)) {
			if (def_cfg)
				attach_theme_font(def_cfg, obj, base);
			return def_cfg ? def_cfg : obj;
		}
		return obj;
	}
	return mkd_surface_read(full, opt);
}
static int
prgb(id vals, double c[3])
{
	double rgba[4];
	size_t i;
	id v;
	if (mkd_kind(vals, "NSString")) {
		if (!mkd_parse_hex_rgba(mkd_utf8(vals), rgba, NULL, 0))
			return 0;
		c[0] = rgba[0];
		c[1] = rgba[1];
		c[2] = rgba[2];
		return 1;
	}
	for (i = 0; mkd_kind(vals, "NSArray") && mkd_count(vals) == 3 && i < 3;
	     i++)
		if (!ISN((v = mkd_at(vals, i))) ||
		    (c[i] = mkd_double(v)) < 0 || c[i] > 1)
			return 0;
	return i == 3;
}
CS
mkd_surface_validate(id cfg)
{
	static const char vg[] =
		"taskAssets\0tabbarAssets\0panelAssets\0backgroundOwner\0\0"
		"thickness\0offset"
		"\0minLength\0maxLength\0fontSize\0blurStrength\0saturation\0"
		"noiseStrength\0\0panelCovered\0\0floating\0customVi"
		"ews\0windowlessButtons\0shadow\0clock\0integrated\0fullscreen"
		"Reveal\0dockTilePlugins\0backgroundContrast\0useThemeFont\0"
		"\0edge\0height\0"
		"x\0y\0width\0pane"
		"lStyle\0";
	static const char vc[] =
		"location\0top\0bottom\0\0opacityMode\0adaptive\0opaque\0"
		"translucent\0\0lengthMode\0fill\0fit\0custom\0\0alignment\0"
		"left\0center\0right\0";
	static const char vr[] =
		"blurStrength\0is KWin's 0 to 15\0saturation\0is KWin's blur "
		"Saturation, 100 to 500\0noiseStrength\0is KWin's blur "
		"NoiseStrength, 0 to 14\0contrast\0\0intensity\0\0"
		"contrastSaturation\0\0";
	static const CS vf[4] = {
		"ERROR: invalid %s.\n", "ERROR: invalid panel %s.\n",
		"ERROR: %s must be a boolean.\n",
		"ERROR: %s was replaced by Plasma's panel options (location, "
		"thickness, lengthMode, alignment, offset, minLength, "
		"maxLength, floating).\n"
	};
	static const int vhi[6] = { 15, 500, 14, 10, 10, 10 };
	static char eb[192];
	id v;
	CS p, k, e;
	size_t i;
	int b;
	for (p = vg, i = 0; i < 5; i++, p++)
		for (; *p; p += strlen(p) + 1)
			if ((v = mkd_get_string(cfg, p)) &&
			    (i == 0 ? !mkd_kind(v, "NSString") ||
			                      !mkd_length(v) :
			     i == 1 ? !ISN(v) || mkd_double(v) < 0 :
			     i == 2 ? !mkd_kind(v, "NSNumber") :
			     i == 3 ? !ISB(v) :
			              1)) {
				snprintf(eb, 192, vf[i == 2 ? 0 : i - (i > 2)],
				         p);
				return eb;
			}
	for (p = vc, i = 0; i < 4; i++, p++) {
		for (k = p, p += strlen(p) + 1,
		    b = (v = mkd_get_string(cfg, k)) != 0;
		     *p; p += strlen(p) + 1)
			b &= !IS(v, p);
		if (b) {
			snprintf(eb, 192, vf[0], k);
			return eb;
		}
	}
	for (p = vr, i = 0; i < 6; i++, p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    (v = mkd_get_string(cfg, p)) &&
		            !(i >= 3 && mkd_kind(v, "NSNull")) &&
		            (!ISN(v) || mkd_double(v) < (i == 1) * 100 ||
		             mkd_double(v) > vhi[i])) {
			snprintf(eb, 192, "ERROR: %s %s.\n", p,
			         *e ? e : "must be a number from 0 to 10");
			return eb;
		}
	if ((v = mkd_get(cfg, "theme")) && !mkd_kind(v, "NSString"))
		return "ERROR: invalid theme.\n";
	if ((v = mkd_get(cfg, "themeFont")) && !mkd_kind(v, "NSString"))
		return "ERROR: invalid themeFont.\n";
	if ((v = mkd_get(cfg, "taskManager"))) {
		static const char *const tb[] = { "enabled", "showBadges",
		                                  "showToolTips",
		                                  "showOnlyCurrentDesktop",
		                                  "showOnlyMinimized" };
		id mv;
		if (!mkd_kind(v, "NSDictionary"))
			return "ERROR: invalid taskManager.\n";
		for (i = 0; i < 5; i++)
			if ((mv = mkd_get_string(v, tb[i])) && !ISB(mv)) {
				snprintf(eb, 192,
				         "ERROR: taskManager.%s must be a "
				         "boolean.\n",
				         tb[i]);
				return eb;
			}
		if ((mv = mkd_get(v, "iconSpacing")) &&
		    (!ISN(mv) || mkd_double(mv) < 0 || mkd_double(mv) > 2 ||
		     floor(mkd_double(mv)) != mkd_double(mv)))
			return "ERROR: taskManager.iconSpacing must be 0, 1 "
			       "or 2.\n";
		if ((mv = mkd_get(v, "middleClickAction")) &&
		    !IS(mv, "none") && !IS(mv, "newInstance") &&
		    !IS(mv, "close") && !IS(mv, "toggleMinimized"))
			return "ERROR: invalid taskManager.middleClickAction."
			       "\n";
	}
	if ((v = mkd_get(cfg, "globalMenu"))) {
		id mv;
		if (!mkd_kind(v, "NSDictionary"))
			return "ERROR: invalid globalMenu.\n";
		if ((mv = mkd_get(v, "enabled")) && !ISB(mv))
			return "ERROR: globalMenu.enabled must be a "
			       "boolean.\n";
		if ((mv = mkd_get(v, "compactView")) && !ISB(mv))
			return "ERROR: globalMenu.compactView must be a "
			       "boolean.\n";
	}
	if ((v = mkd_get(cfg, "systemTray"))) {
		static const char *const sb[] = { "enabled", "scaleIconsToFit",
		                                  "reverseIconOrder",
		                                  "showAllItems" };
		static const char *const sa[] = { "hiddenItems",
		                                  "shownItems" };
		id mv;
		size_t j;
		if (!mkd_kind(v, "NSDictionary"))
			return "ERROR: invalid systemTray.\n";
		for (i = 0; i < 4; i++)
			if ((mv = mkd_get_string(v, sb[i])) && !ISB(mv)) {
				snprintf(eb, 192,
				         "ERROR: systemTray.%s must be a "
				         "boolean.\n",
				         sb[i]);
				return eb;
			}
		if ((mv = mkd_get(v, "iconSpacing")) &&
		    (!ISN(mv) || mkd_double(mv) < 0 || mkd_double(mv) > 2 ||
		     floor(mkd_double(mv)) != mkd_double(mv)))
			return "ERROR: systemTray.iconSpacing must be 0, 1 or "
			       "2.\n";
		for (i = 0; i < 2; i++) {
			if (!(mv = mkd_get_string(v, sa[i])))
				continue;
			if (!mkd_kind(mv, "NSArray")) {
				snprintf(eb, 192,
				         "ERROR: systemTray.%s must be a "
				         "string list.\n",
				         sa[i]);
				return eb;
			}
			for (j = 0; j < mkd_count(mv); j++)
				if (!mkd_kind(mkd_at(mv, j), "NSString")) {
					snprintf(eb, 192,
					         "ERROR: systemTray.%s must "
					         "contain strings.\n",
					         sa[i]);
					return eb;
				}
		}
	}
	return 0;
}
CS
mkd_surface_validate_owner(id cfg)
{
	CS e;
	if (!mkd_kind(cfg, "NSDictionary"))
		return "ERROR: missing or invalid bar.json.\n";
	if ((e = mkd_surface_validate(cfg)))
		return e;
	return mkd_flag(mkd_get(cfg, "integrated")) ?
	               0 :
	               "ERROR: status items are hosted only by an integrated "
	               "panel.\n";
}
struct mkd_blur
mkd_surface_blur(id cfg)
{
	struct mkd_blur b = { 15, 100, 5, { 0, 1, 1, 1 } };
	id a = mkd_get(cfg, "panelAssets"), v, vc = mkd_get(cfg, "contrast"),
	   vi = mkd_get(cfg, "intensity"),
	   vs = mkd_get(cfg, "contrastSaturation"),
	   vsat = mkd_get(cfg, "saturation");
	struct mkd_panel_theme th = mkd_panel_theme_read(
		mkd_kind(a, "NSString") ? mkd_utf8(a) : 0);
	double c[3];
	int bgc = (v = mkd_get(cfg, "backgroundContrast")) ? mkd_flag(v) : 1,
	    dk = !prgb(mkd_get(cfg, "background"), c) ||
	         mkd_srgb_luma(c[0], c[1], c[2]) < 127. / 255,
	    s0 = (v = mkd_get(cfg, "blurStrength")) ?
	                 (int)lround(mkd_double(v)) :
	                 15;
	b.strength = th.blurBehind ? LO(HI(s0, 0), 15) : 0,
	b.noise = (v = mkd_get(cfg, "noiseStrength")) ?
	                  LO(HI(((int)lround(mkd_double(v))), 0), 14) :
	                  5;
	if (ISN(vc) || ISN(vi) || ISN(vs) || (bgc && th.contrastEnabled))
		b.contrast = (CT){ 1, PCK(vc, th.contrast, dk ? .45 : .3),
		                   PCK(vi, th.intensity, dk ? .6 : 1.4),
		                   PCK(vs, th.saturation, 1.7) };
	else if (ISN(vsat))
		b.contrast = (CT){ 1, 1, 1, mkd_double(vsat) / 100 };
	b.saturation = (int)lround(b.contrast.saturation * 100);
	return b;
}
static int
cfg_int(id cfg, CFStringRef key, int fallback)
{
	id v = mkd_get_key(cfg, key);

	return ISN(v) ? (int)lround(mkd_double(v)) : fallback;
}
static double
cfg_double(id cfg, CFStringRef key, double fallback)
{
	id v = mkd_get_key(cfg, key);

	return ISN(v) ? mkd_double(v) : fallback;
}
static int
cfg_flag(id cfg, CFStringRef key)
{
	id v = mkd_get_key(cfg, key);

	return (ISB(v) || ISN(v)) && mkd_flag(v);
}
PC
mkd_surface_config(id cfg)
{
	PC c = { 0, 24, 0, 1, 0, 0, 0, 0, 1 };
	id l, a;

	if (!mkd_kind(cfg, "NSDictionary"))
		return c;
	l = mkd_get(cfg, "lengthMode");
	a = mkd_get(cfg, "alignment");
	c.location = IS(mkd_get(cfg, "location"), "bottom");
	c.length = IS(l, "fit") ? 1 : IS(l, "custom") ? 2 : 0;
	c.align = IS(a, "left") ? 0 : IS(a, "right") ? 2 : 1;
	c.offset = cfg_int(cfg, CFSTR("offset"), 0);
	c.minLength = cfg_int(cfg, CFSTR("minLength"), 0);
	c.maxLength = cfg_int(cfg, CFSTR("maxLength"), 0);
	c.floating = cfg_flag(cfg, CFSTR("floating"));
	c.thickness = cfg_int(cfg, CFSTR("thickness"), 24);
	c.floatingness = cfg_double(cfg, CFSTR("floatingness"), 1.0);
	return c;
}
struct mkd_surface
mkd_surface_lcfg(PC c, CGRect s, PI fx)
{
	int sw = lround(s.size.width);
	struct mkd_panel_geometry g = mkd_panel_layout(
		c, (PR){ lround(s.origin.x), 0, sw, lround(s.size.height) },
		sw, fx, 0);
	CGFloat wy = CGRectGetMaxY(s) - g.window.y - g.window.h;
	return (struct mkd_surface){
		CGRectMake(g.window.x, wy, g.window.w, g.window.h),
		CGRectMake(g.window.x + g.frame.x,
		           wy + g.window.h - g.frame.y - g.frame.h, g.frame.w,
		           g.frame.h),
		CGRectMake(g.window.x + g.content.left, wy + g.content.bottom,
		           g.window.w - g.content.left - g.content.right,
		           g.window.h - g.content.top - g.content.bottom),
		g.borders,
		g.frame.h,
		g
	};
}
int
mkd_surface_rgb(id vals, double out[3])
{
	return prgb(vals, out);
}
static id
lookup_named_font(const char *name, double sz)
{
	id ns, f, fm;

	if (!name || !*name)
		return nil;
	ns = STR(name);
	if ((f = MSG2(id, CLS("NSFont"), "fontWithName:size:", id, ns, CGFloat,
	              sz)))
		return f;
	fm = MC("NSFontManager", "sharedFontManager");
	if (fm && (f = MSG4(id, fm, "fontWithFamily:traits:weight:size:", id,
	                    ns, unsigned long, 0UL, long, 5L, CGFloat, sz)))
		return f;
	return nil;
}
id
mkd_surface_font(id cfg)
{
	static const char *const oxy_fb[] = { "Oxygen-Sans", "Oxygen Sans",
	                                      "Noto Sans", "DejaVu Sans",
	                                      NULL };
	static const char *const def_fb[] = { "Noto Sans", "DejaVu Sans",
	                                      NULL };
	id v;
	double sz = 14.0;
	const char *s;

	if (cfg && (v = mkd_get(cfg, "fontSize")) && ISN(v))
		sz = fmin(fmax(mkd_double(v), 8.0), 32.0);
	if (cfg && mkd_kind((v = mkd_get(cfg, "font")), "NSString") &&
	    (s = mkd_utf8(v)) && *s) {
		id f = lookup_named_font(s, sz);

		if (f)
			return f;
	}
	if (cfg && mkd_flag(mkd_get(cfg, "useThemeFont"))) {
		const char *const *fb = def_fb;
		size_t i;

		if (mkd_kind((v = mkd_get(cfg, "themeFont")), "NSString") &&
		    (s = mkd_utf8(v)) && *s) {
			id f = lookup_named_font(s, sz);

			if (f)
				return f;
		}
		if (mkd_kind((v = mkd_get(cfg, "theme")), "NSString") &&
		    (s = mkd_utf8(v)) && !strncasecmp(s, "oxygen", 6))
			fb = oxy_fb;
		for (i = 0; fb[i]; i++) {
			id f = lookup_named_font(fb[i], sz);

			if (f)
				return f;
		}
	}
	return MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, sz);
}
id
mkd_surface_color(id vals, id fb)
{
	double c[3];
	return prgb(vals, c) ?
	               MSG4(id, CLS("NSColor"),
	                    "colorWithSRGBRed:green:blue:alpha:", CGFloat,
	                    c[0], CGFloat, c[1], CGFloat, c[2], CGFloat, 1) :
	               fb;
}
struct mkd_surface
mkd_surface_for(id cfg, CGRect scr, int fs, double fl)
{
	PC c = mkd_surface_config(cfg);
	PI fx = { 0 };
	id a = mkd_get(cfg, "panelAssets");
	double m[4] = { 0 };
	if (fs) {
		c.floating = 0;
		c.floatingness = 0;
	} else if (mkd_flag(mkd_get(cfg, "integrated")) && c.floating)
		c.floatingness = fl;
	if (mkd_kind(a, "NSString") &&
	    mkd_panel_margins_err(mkd_utf8(a), c.location ? "bottom" : "top",
	                           m, 0, 0))
		fx = (PI){ lround(m[0]), lround(m[1]), lround(m[2]),
		           lround(m[3]) };
	return mkd_surface_lcfg(c, scr, fx);
}
void
mkd_panel_assets_release(PA *e)
{
	if (e && !__atomic_sub_fetch(&e->refs, 1, __ATOMIC_ACQ_REL)) {
		mkd_frame_assets_close(e->assets);
		free(e->dir);
		free(e);
	}
}
static CS
panel_side(CS loc)
{
	if (!loc)
		return 0;
	if (!strcmp(loc, "shadow"))
		return "shadow";
	if (!strcmp(loc, "top"))
		return "north";
	if (!strcmp(loc, "bottom"))
		return "south";
	return 0;
}
PA *
mkd_panel_assets_retain(CS dir, CS loc, char *err, size_t sz)
{
	CS side = panel_side(loc);
	struct mkd_frame_assets *fa;
	PA *e = 0, *ev = 0, *tmp = 0;
	char *dup;
	size_t i;
	if (EF(err, sz, "%s", ""), !dir || !*dir || !side) {
		EF(err, sz,
		   !dir || !*dir ? "Missing panel directory" :
		                   "Unsupported panel location: %s",
		   loc ? loc : "(null)");
		return (PA *)0;
	}
	pthread_mutex_lock(&clk);
	for (i = 0; i < acn; i++)
		if (ac[i]->side == side && !strcmp(ac[i]->dir, dir)) {
			e = ac[i];
			mkd_lru_promote(ac, sizeof(e), acn, i, &tmp);
			__atomic_add_fetch(&e->refs, 1, __ATOMIC_RELAXED);
			pthread_mutex_unlock(&clk);
			return e;
		}
	pthread_mutex_unlock(&clk);
	if (!(fa = mkd_frame_assets_open_side(dir, side, err, sz)))
		return (PA *)0;
	if (!(dup = strdup(dir)) || !(e = malloc(sizeof(*e)))) {
		free(dup);
		mkd_frame_assets_close(fa);
		EF(err, sz, "%s", "Out of memory");
		return (PA *)0;
	}
	*e = (PA){ dup, side, fa, 2 };
	pthread_mutex_lock(&clk);
	for (i = 0; i < acn; i++)
		if (ac[i]->side == side && !strcmp(ac[i]->dir, dir)) {
			PA *ex = ac[i];
			mkd_lru_promote(ac, sizeof(ex), acn, i, &tmp);
			__atomic_add_fetch(&ex->refs, 1, __ATOMIC_RELAXED);
			pthread_mutex_unlock(&clk);
			mkd_frame_assets_close(fa);
			free(dup);
			free(e);
			return ex;
		}
	if (acn == 8) {
		ev = ac[0];
		mkd_lru_shift(ac, sizeof(e), acn--);
	}
	ac[acn++] = e;
	pthread_mutex_unlock(&clk);
	if (ev)
		mkd_panel_assets_release(ev);
	return e;
}
static CGImageRef
compact_mask(CGImageRef img)
{
	CFDataRef dt;
	CGDataProviderRef pv;
	CFMutableDataRef cp;
	CGImageRef res = 0;
	const unsigned char *s0, *s;
	unsigned char *dst, *d, val;
	size_t rw, rh, row, mid, l, r, cap, nw, nh, y, p, q;
	int sr = 1;
	if (!CGImageIsMask(img) || CG(BitsPerComponent) != 8 ||
	    CG(BitsPerPixel) != 8 || !(rw = CG(Width)) || !(rh = CG(Height)) ||
	    !(row = CG(BytesPerRow)) || rh > SIZE_MAX / row || rw > row ||
	    !(dt = CGDataProviderCopyData(CG(DataProvider))))
		return img;
	if ((size_t)CFDataGetLength(dt) < rh * row) {
		CFRelease(dt);
		return img;
	}
	for (s0 = CFDataGetBytePtr(dt), mid = rw / 2, l = 0, r = rw - 1, y = 0;
	     y < rh; y++, l = p, r = q) {
		for (s = s0 + y * row, val = s[mid], p = mid;
		     p > l && s[p - 1] == val; p--)
			;
		for (q = mid; q < r && s[q + 1] == val; q++)
			;
	}
	for (y = 1; sr && y < rh; y++)
		sr = !memcmp(s0, s0 + y * row, rw);
	nh = sr ? 1 : rh, nw = !l && r == rw - 1 ? 1 : 4,
	cap = HI(l, rw - r - 1) + 1;
	for (; nw > 1 && cap < rw / 2 && nw / 2 - 1 < cap && nw < rw / 2;
	     nw *= 2)
		;
	if (nw > 1 && (cap >= rw / 2 || nw >= rw || nw / 2 - 1 < cap))
		nw = rw;
	if ((nw == rw && nh == rh) ||
	    !(cp = CFDataCreateMutable(0, nw * nh))) {
		CFRelease(dt);
		return img;
	}
	CFDataSetLength(cp, nw * nh);
	dst = CFDataGetMutableBytePtr(cp);
	for (y = 0; y < nh; y++) {
		s = s0 + y * row;
		d = dst + y * nw;
		if (nw < rw && nw > 1) {
			cap = nw / 2 - 1;
			memcpy(d, s, cap + 2);
			memcpy(d + cap + 2, s + rw - cap, cap);
		} else
			memcpy(d, s, nw);
	}
	if (pv = CGDataProviderCreateWithCFData(cp), CFRelease(cp), pv) {
		res = CGImageMaskCreate(nw, nh, 8, 8, nw, pv, CG(Decode),
		                        CG(ShouldInterpolate));
		CGDataProviderRelease(pv);
	}
	return CFRelease(dt), res ? (CGImageRelease(img), res) : img;
}
static int
piece_h_uniform(const struct mkd_frame_piece *p)
{
	return p && (p->solid ||
	             (!p->tile && p->image && CGImageGetWidth(p->image) == 1));
}
static double
stretch_render_width(const struct mkd_frame_assets *fa, CS side, unsigned bdr,
                     double w, double sc)
{
	const struct mkd_frame_piece *pc, *pt, *pb, *pl, *pr;
	char nm[64];
	double lw = 0.0, rw_edge = 0.0, cap_pt, rw;
	size_t cap_px, nw_px;

	if (!fa || !side || (sc != 1.0 && sc != 2.0))
		return 0.0;
	snprintf(nm, sizeof(nm), "mask-%s-center", side);
	pc = mkd_frame_assets_find(fa, nm);
	if (!piece_h_uniform(pc))
		return 0.0;
	if (bdr & MKD_BORDER_TOP) {
		snprintf(nm, sizeof(nm), "mask-%s-top", side);
		pt = mkd_frame_assets_find(fa, nm);
		if (!piece_h_uniform(pt))
			return 0.0;
	}
	if (bdr & MKD_BORDER_BOTTOM) {
		snprintf(nm, sizeof(nm), "mask-%s-bottom", side);
		pb = mkd_frame_assets_find(fa, nm);
		if (!piece_h_uniform(pb))
			return 0.0;
	}
	if (bdr & MKD_BORDER_LEFT) {
		snprintf(nm, sizeof(nm), "mask-%s-left", side);
		if (!(pl = mkd_frame_assets_find(fa, nm)))
			return 0.0;
		lw = pl->w;
	}
	if (bdr & MKD_BORDER_RIGHT) {
		snprintf(nm, sizeof(nm), "mask-%s-right", side);
		if (!(pr = mkd_frame_assets_find(fa, nm)))
			return 0.0;
		rw_edge = pr->w;
	}
	cap_pt = fmax(lw, rw_edge);
	cap_px = cap_pt > 0.0 ? (size_t)ceil(cap_pt * sc) + 1 : 0;
	nw_px = 4;
	while (cap_px > 0 && nw_px / 2 - 1 < cap_px)
		nw_px *= 2;
	rw = (double)nw_px / sc;
	return rw < w && rw >= lw + rw_edge + 2.0 / sc ? rw : 0.0;
}
static CGImageRef
panel_render_mask(CS dir, CS loc, unsigned b, double w, double h, double sc,
                  unsigned m, char *err, size_t sz)
{
	PA *a = mkd_panel_assets_retain(dir, loc, err, sz);
	RK k;
	CGImageRef img, ex;
	double rw = 0.0;
	unsigned bdr = b & MKD_BORDER_ALL;
	if (!a)
		return 0;
	if (m == 2 && isfinite(w) && w > 0.0 && w <= 8192.0)
		rw = stretch_render_width(a->assets, a->side, bdr, w, sc);
	k = (RK){ dir, !strcmp(a->side, "south"), bdr,
	          m,   rw > 0.0 ? 0.0 : w,        h,
	          sc };
	if (pthread_mutex_lock(&clk), (img = mkd_raster_get(&imgs, &k)),
	    pthread_mutex_unlock(&clk), img) {
		mkd_panel_assets_release(a);
		return img;
	}
	img = mkd_frame_assets_render_mask(a->assets, a->side,
	                                   rw > 0.0 ? rw : w, h, sc, k.borders,
	                                   err, sz);
	if (mkd_panel_assets_release(a), !img) {
		(err && sz && !*err ?
		         EF(err, sz, "%s", "Cannot render panel") :
		         0);
		return (CGImageRef)0;
	}
	if (m == 2)
		img = compact_mask(img);
	if (pthread_mutex_lock(&clk), (ex = mkd_raster_get(&imgs, &k))) {
		pthread_mutex_unlock(&clk);
		CGImageRelease(img);
		return ex;
	}
	mkd_raster_put(&imgs, &k, img, MKD_RASTER_BUDGET, MKD_RASTER_ENTRIES);
	pthread_mutex_unlock(&clk);
	return img;
}
CGImageRef
mkd_panel_mask(CS d, CS l, unsigned b, double w, double h, double s, char *e,
               size_t n)
{
	return panel_render_mask(d, l, b, w, h, s, 1, e, n);
}
CGImageRef
mkd_panel_stretch_mask(CS d, CS l, unsigned b, double w, double h, double s,
                       char *e, size_t n)
{
	return panel_render_mask(d, l, b, w, h, s, 2, e, n);
}
void
mkd_panel_shadow_release(struct mkd_panel_shadow_assets *o)
{
	int i;
	for (i = 0; o && i < 8; i++) {
		CGImageRelease(o->tiles[i]);
		o->tiles[i] = 0;
	}
}
int
mkd_panel_shadow(CS dir, struct mkd_panel_shadow_assets *o, char *err,
                  size_t sz)
{
	static const char nm[] = "top\0topright\0right\0bottomright\0bottom\0b"
				 "ottomleft\0left\0topleft\0";
	PA *a;
	struct mkd_frame_margins m;
	const struct mkd_frame_piece *p;
	CS np = nm;
	char key[32];
	int i;
	if (EF(err, sz, "%s", ""),
	    !o || (memset(o, 0, sizeof(*o)),
	           !(a = mkd_panel_assets_retain(dir, "shadow", err, sz))))
		return 0;
	for (i = 0; i < 8; i++, np += strlen(np) + 1) {
		snprintf(key, 32, "shadow-%s", np);
		if (!(p = mkd_frame_assets_find(a->assets, key)) ||
		    !p->image) {
			EF(err, sz,
			   p ? "Unexpected solid shadow tile" :
			       "Missing panel piece: %s",
			   key);
			mkd_panel_shadow_release(o);
			mkd_panel_assets_release(a);
			return 0;
		}
		o->tiles[i] = CGImageRetain(p->image);
		o->sizes[i][0] = p->w;
		o->sizes[i][1] = p->h;
	}
	if (!mkd_frame_assets_margins(a->assets, "shadow", &m)) {
		EF(err, sz, "%s",
		   "Panel manifest has no shadow margins; re-export "
		   "assets");
		mkd_panel_shadow_release(o);
		mkd_panel_assets_release(a);
		return 0;
	}
	o->hints[0] = lround(m.left);
	o->hints[1] = lround(m.top);
	o->hints[2] = lround(m.right);
	o->hints[3] = lround(m.bottom);
	mkd_panel_assets_release(a);
	return 1;
}
struct margin_walk_ctx {
	CS side;
	int fd, has_m;
	double m[4];
};
static int
margin_walk_cb(const struct mkd_manifest_entry *ent, void *raw)
{
	struct margin_walk_ctx *c = raw;
	if (ent->kind == MKD_MANIFEST_FRAME) {
		if (ent->flag != 0 && ent->flag != 1)
			return -1;
		if (!strcmp(ent->name, c->side))
			c->fd = 1;
	} else if (ent->kind == MKD_MANIFEST_MARGINS &&
	           !strcmp(ent->name, c->side)) {
		c->m[0] = ent->vals[0];
		c->m[1] = ent->vals[1];
		c->m[2] = ent->vals[2];
		c->m[3] = ent->vals[3];
		c->has_m = 1;
	}
	return 0;
}
int
mkd_panel_margins_err(CS dir, CS loc, double out[4], char *err, size_t sz)
{
	CS side = panel_side(loc);
	struct margin_walk_ctx ctx;
	struct margin_ent *me = 0, *tmp = 0;
	struct mkd_frame_margins fm;
	char mf[PATH_MAX];
	size_t i;
	int rc;

	if (EF(err, sz, "%s", ""), !dir || !*dir || !side) {
		EF(err, sz,
		   !dir || !*dir ? "Missing panel directory" :
		                   "Unsupported panel location: %s",
		   loc ? loc : "(null)");
		return 0;
	}
	pthread_mutex_lock(&clk);
	for (i = 0; i < mcn; i++)
		if (mc[i]->side == side && !strcmp(mc[i]->dir, dir)) {
			memcpy(out, mc[i]->m, sizeof(mc[i]->m));
			mkd_lru_promote(mc, sizeof(me), mcn, i, &tmp);
			pthread_mutex_unlock(&clk);
			return 1;
		}
	for (i = 0; i < acn; i++)
		if (ac[i]->side == side && !strcmp(ac[i]->dir, dir)) {
			rc = mkd_frame_assets_margins(ac[i]->assets, side,
			                              &fm);
			pthread_mutex_unlock(&clk);
			if (!rc) {
				EF(err, sz,
				   "Panel manifest has no margins for %s; "
				   "re-export assets",
				   side);
				return 0;
			}
			out[0] = fm.left;
			out[1] = fm.top;
			out[2] = fm.right;
			out[3] = fm.bottom;
			return 1;
		}
	pthread_mutex_unlock(&clk);
	if (snprintf(mf, sizeof(mf), "%s/pieces.tsv", dir) >=
	    (int)sizeof(mf)) {
		EF(err, sz, "%s", "Missing piece manifest");
		return 0;
	}
	ctx = (struct margin_walk_ctx){
		.side = side,
		.fd = !strcmp(side, "shadow"),
		.has_m = 0,
	};
	rc = mkd_frame_manifest_walk(dir, margin_walk_cb, &ctx);
	if (rc != 0 || !ctx.fd) {
		FILE *chk = fopen(mf, "r");
		if (chk) {
			fclose(chk);
			EF(err, sz, "%s", "Malformed or missing frame asset");
		} else {
			EF(err, sz, "%s", "Missing piece manifest");
		}
		return 0;
	}
	if (!ctx.has_m) {
		EF(err, sz,
		   "Panel manifest has no margins for %s; re-export assets",
		   side);
		return 0;
	}
	memcpy(out, ctx.m, sizeof(ctx.m));
	if ((me = malloc(sizeof(*me))) && (me->dir = strdup(dir))) {
		me->side = side;
		memcpy(me->m, ctx.m, sizeof(ctx.m));
		pthread_mutex_lock(&clk);
		for (i = 0; i < mcn; i++)
			if (mc[i]->side == side && !strcmp(mc[i]->dir, dir)) {
				free(me->dir);
				free(me);
				me = 0;
				break;
			}
		if (me) {
			if (mcn == 8) {
				free(mc[0]->dir);
				free(mc[0]);
				mkd_lru_shift(mc, sizeof(me), mcn--);
			}
			mc[mcn++] = me;
		}
		pthread_mutex_unlock(&clk);
	} else {
		free(me);
	}
	return 1;
}
void
mkd_panel_cache_clear(void)
{
	size_t i;
	for (pthread_mutex_lock(&clk), mkd_raster_clear(&imgs), i = 0; i < acn;
	     i++) {
		mkd_panel_assets_release(ac[i]);
		ac[i] = 0;
	}
	acn = 0;
	for (i = 0; i < mcn; i++) {
		free(mc[i]->dir);
		free(mc[i]);
		mc[i] = 0;
	}
	mcn = 0;
	for (i = 0; i < tcn; i++) {
		free(tc[i]->dir);
		free(tc[i]);
		tc[i] = 0;
	}
	tcn = 0;
	pthread_mutex_unlock(&clk);
	mkd_space_clear_display_cache();
}
void
mkd_panel_cache_usage(size_t *b, size_t *e)
{
	pthread_mutex_lock(&clk);
	*b = imgs.bytes;
	*e = imgs.count;
	pthread_mutex_unlock(&clk);
}
static int
mat_set_filters(id bd, double sig, CT c)
{
	id res = mkd_arr(), f;
	struct mkd_color_matrix m;
	if (sig > 0) {
		if (!(f = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
		               STR("gaussianBlur"))))
			return 0;
		MV1(f, "setName:", id, STR("makde.panel.kawase"));
		MV2(f, "setValue:forKey:", id, mkd_number(sig), id,
		    STR("inputRadius"));
		MV2(f, "setValue:forKey:", id, mkd_boolean(1), id,
		    STR("inputNormalizeEdges"));
		mkd_add(res, f);
	}
	if (!mkd_panel_contrast_is_identity(c)) {
		if (!(f = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
		               STR("colorMatrix"))))
			return 0;
		m = mkd_panel_contrast_matrix(c.contrast, c.intensity,
		                               c.saturation);
		MV2(f, "setValue:forKey:", id,
		    MSG1(id, CLS("NSValue"), "valueWithCAColorMatrix:",
		         struct mkd_color_matrix, m),
		    id, STR("inputColorMatrix"));
		mkd_add(res, f);
	}
	MV1(bd, "setFilters:", id, res);
	return 1;
}
static int
place_bd(id lyr, id view, struct mat_st *m, CGRect f, int sm)
{
	id mk;
	if (!lyr && view && !(lyr = MID(view, "layer"))) {
		MV1(view, "setWantsLayer:", BOOL, YES);
		lyr = MID(view, "layer");
	}
	if (!lyr || !m || !m->bd)
		return 0;
	f = mkd_empty_rect(f) ? mkd_bounds(lyr) : f,
	mkd_set_frame_if(m->bd, f);
	if (MID(m->bd, "superlayer") != lyr)
		MV1(lyr, "addSublayer:", id, m->bd);
	if (sm && (mk = MID(m->bd, "mask")))
		mkd_set_frame_if(mk, f);
	return 1;
}
static void
mat_upd(id self, SEL cmd, id lyr, struct mat_par p)
{
	(void)cmd, (void)p, place_bd(lyr, 0, MST(self), CGRectZero, 1);
}
static void
mat_chg(id self, SEL cmd, BOOL d)
{
	(void)cmd, (void)d,
		place_bd(MID(MID(self, "visualEffectView"), "layer"), 0,
		         MST(self), CGRectZero, 1);
}
int
mkd_panel_material_install(id view)
{
	static const char *const img[2] = {
		"/System/Library/Frameworks/AppKit.framework/",
		"/System/Library/Frameworks/QuartzCore.framework/"
	};
	static const char cs[] =
		"updateLayer:withParameters:\0v56@0:8@16{?="
		"qqdb1b1b1b1b1b1b1b1}24\0_resetImplIfNeeded\0v16@0:8\0"
		"reactToMaterialChangeDiscardingLayers:\0v20@0:8B16\0"
		"setWindowServerAware:\0v20@0:8B16\0"
		"setGroupNamespace:\0v24@0:8@16\0";
	static const struct mkd_method_desc ms[] = {
		{ "updateLayer:withParameters:", (IMP)mat_upd,
		  "v56@0:8@16{?=qqdb1b1b1b1b1b1b1b1}24" },
		{ "reactToMaterialChangeDiscardingLayers:", (IMP)mat_chg,
		  "v20@0:8B16" },
	};
	static const struct mkd_ivar_desc ivd = {
		0, "_impl", "@\"NSObject<NSVisualEffectViewImpl>\"",
		0, &iiv,    NULL
	};
	CT idc = { 0, 1, 1, 1 };
	Class cl[3];
	Method m;
	CS p = cs, e, ci = "10122", ui = "01022";
	char nm[64];
	id o, bd, grp;
	int i;
	if (!mkd_kind(view, "NSVisualEffectView"))
		return 0;
	if (pcls)
		goto have;
	cl[0] = objc_getClass("NSVisualEffectView");
	cl[1] = objc_getClass("NSVisualEffectViewCoreUIImpl");
	cl[2] = objc_getClass("CABackdropLayer");
	if (!mkd_bind_ivars(cl, &ivd, 1))
		return 0;
	for (i = 0; i < 5; i++, p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    !(m = class_getInstanceMethod(cl[ci[i] - '0'],
		                                  sel_registerName(p))) ||
		            strcmp(method_getTypeEncoding(m), e) ||
		            (ui[i] != '0' &&
		             !mkd_symbol_in_image(
				     (void *)method_getImplementation(m),
				     img[ui[i] - '1'])))
			return 0;
	snprintf(nm, 64, "MKDPanelMaterial2_%lx",
	         (unsigned long)(uintptr_t)&pcls);
	if (!(pcls = mkd_define_class("NSVisualEffectViewCoreUIImpl", nm,
	                               sizeof(struct mat_st), ms, LEN(ms),
	                               &soff)))
		return 0;
have:
	if ((o = MP(view)))
		return 1;
	if (object_getIvar(view, iiv) || !(o = MID((id)pcls, "new")))
		return 0;
	if (!(bd = MC("CABackdropLayer", "layer")) ||
	    !(grp = MC("NSVisualEffectView",
	               "_behindWindowBackdropGroupName")) ||
	    !mat_set_filters(bd, 0, idc)) {
		mkd_rel(o);
		return 0;
	}
	MV1(bd, "setName:", id, STR("makde.panel.backdrop")),
		MV1(bd, "setGroupName:", id, grp),
		MV1(bd, "setGroupNamespace:", id,
		    STR("hostingNamespacedContext")),
		MV1(bd, "setWindowServerAware:", BOOL, YES),
		MV1(bd, "setScale:", double, 1),
		MV1(bd, "setMarginWidth:", double, 0),
		mkd_setassoc(o, &bd_key, bd),
		*MST(o) = (struct mat_st){ bd, 0, idc },
		MV1(o, "setVisualEffectView:", id, view),
		object_setIvar(view, iiv, o);
	mkd_rel(o);
	return 1;
}
CGRect
mkd_panel_stretch_center(double mw, double w, double sc)
{
	if (mw < lround(w * sc) && mw > 2)
		return CGRectMake(((mw - 2.0) / 2.0) / mw, 0, 2.0 / mw, 1.0);
	return CGRectMake(0, 0, 1, 1);
}
int
mkd_panel_material_configure(id view, int str, CT c, CGImageRef img, CGSize sz,
                             CGFloat sc)
{
	id o = MP(view), mk, bd;
	struct mat_st *m;
	CT t;
	CGRect fr = CGRectMake(0, 0, sz.width, sz.height), ctr;
	if (!o)
		return 0;
	m = MST(o);
	bd = m->bd;
	t = m->ct;
	if (m->str != str ||
	    !((mkd_panel_contrast_is_identity(t) &&
	       mkd_panel_contrast_is_identity(c)) ||
	      (t.enabled == c.enabled && t.contrast == c.contrast &&
	       t.intensity == c.intensity && t.saturation == c.saturation))) {
		if (!mat_set_filters(bd, mkd_panel_blur_sigma(str), c))
			return 0;
		m->str = str;
		m->ct = c;
	}
	if (!img) {
		MV1(bd, "setMask:", id, 0);
		place_bd(0, view, m, fr, 0);
		return 1;
	}
	if (!isfinite(sc) || sc <= 0 || sz.width <= 0 || sz.height <= 0)
		return 0;
	if (!(mk = MID(bd, "mask")) && (!(mk = MC("CALayer", "layer")) ||
	                                (MV1(bd, "setMask:", id, mk), 0)))
		return 0;
	ctr = mkd_panel_stretch_center(CG(Width), sz.width, sc);
	if (MID(mk, "contents") != (id)img)
		MV1(mk, "setContents:", CGImageRef, img);
	if (MSG(CGFloat, mk, "contentsScale") != sc)
		MV1(mk, "setContentsScale:", CGFloat, sc);
	if (!CGRectEqualToRect(MRECT(mk, "contentsCenter"), ctr))
		MV1(mk, "setContentsCenter:", CGRect, ctr);
	mkd_set_frame_if(mk, fr);
	place_bd(0, view, m, fr, 0);
	return 1;
}
int
mkd_panel_material_resize(id view, CGSize sz)
{
	id o = MP(view);
	return o && isfinite(sz.width) && isfinite(sz.height) &&
	       sz.width > 0 && sz.height > 0 &&
	       place_bd(0, view, MST(o), CGRectMake(0, 0, sz.width, sz.height),
	                1);
}
int
mkd_panel_material_owned(id view)
{
	return MP(view) != 0;
}
void
mkd_panel_material_set_enabled(id view, int enabled)
{
	id o = MP(view), bd;
	BOOL en = enabled != 0;
	if (!o)
		return;
	bd = MST(o)->bd;
	mkd_tx_begin();
	if (MB(bd, "isEnabled") != en)
		MV1(bd, "setEnabled:", BOOL, en);
	if (MB(view, "isHidden") != (BOOL)!en)
		MV1(view, "setHidden:", BOOL, (BOOL)!en);
	mkd_tx_commit();
}
void
mkd_panel_material_set_scale(id view, double sc)
{
	id o = MP(view), bd;
	if (o && isfinite(sc) && sc > 0 &&
	    fabs(MSG(double, (bd = MST(o)->bd), "scale") - sc) > 1e-6)
		MV1(bd, "setScale:", double, sc);
}
void
mkd_panel_material_refresh(id root)
{
	id o, ch;
	size_t i, n;
	if ((o = MP(root)))
		return MB(MST(o)->bd, "isEnabled") ?
		               MV(MST(o)->bd, "setNeedsDisplay") :
		               (void)0;
	for (ch = root ? MID(root, "subviews") : 0, i = 0, n = mkd_count(ch);
	     i < n; i++)
		mkd_panel_material_refresh(mkd_at(ch, i));
}
