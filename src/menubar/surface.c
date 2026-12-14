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
#include <unistd.h>
#include "../dock/frame.h"
#include "../lru.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../panel/window-query.h"
#include "../panel/window-spaces.h"
#include "image-uuid.h"
#include "panel-geometry.h"
#include "skylight-build.h"
#include "spaces.h"
#include "surface.h"
#include "../util.h"
#define CG(f) CGImageGet##f(img)
#define IS(v, t) (mak4_kind((v), "NSString") && !strcmp(mak4_utf8(v), (t)))
#define ISB(v) ((v) == (id)kCFBooleanTrue || (v) == (id)kCFBooleanFalse)
#define ISN(v) \
        (mak4_kind((v), "NSNumber") && !ISB(v) && isfinite(mak4_double(v)))
#define LO(a, b) ((a) < (b) ? (a) : (b))
#define HI(a, b) ((a) > (b) ? (a) : (b))
#define PCK(v, t, d) (ISN(v) ? mak4_double(v) : isfinite(t) ? (t) : (d))
#define GI(c, k) (int)lround(mak4_double(mak4_get((c), k)))
#define EF(e, n, f, a) ((e) && (n) ? (snprintf((e), (n), (f), (a)), 0) : 0)
#define MST(p) ((p) ? (struct mat_st *)((char *)(p) + soff) : 0)
#define MP(v)                                                              \
        ((v) && iiv && pcls && mak4_kind((v), "NSVisualEffectView") &&     \
                         object_getClass(object_getIvar(v, iiv)) == pcls ? \
                 object_getIvar(v, iiv) :                                  \
                 0)
#define CRN(s, x, y, a, b)                                      \
        ((s).w > 0 && (s).h > 0 ? (PRF){ x, y, (s).w, (s).h } : \
                                  (PRF){ a, b, 0, 0 })
#define SPD(m, h, t, e) \
        (!(gb & (m)) ? 0. : ((h) >= 0 ? (h) : d ? (int)(t) : (t)) + (e))
#define SAX(a, w, b, v)                                                       \
        ((a) + (w) > (b) ? (se = fmin((a) + (w), (b) + (v)), ss = fmax(a, b), \
                            sh = (se - ss) / 2, (w) = se - sh - (a),          \
                            (v) = (b) + (v) - ss - sh, (b) = ss + sh) :       \
                           0)
#define SPT struct mak4_space_target
#define ID64(d) ((d) ? mak4_u64v(mak4_get((d), "id64")) : 0)
#define A1(v)                                                         \
        (CFArrayRef) MSG1(id, CLS("NSArray"), "arrayWithObject:", id, \
                          mak4_integer(v))
#define CFN(d, k)                                                          \
        (mak4_kind((v = (id)CFDictionaryGetValue((d), (k))), "NSNumber") ? \
                 mak4_double(v) :                                          \
                 0.)
typedef const char *CS;
typedef struct mak4_raster_key RK;
typedef struct mak4_raster_cache RC;
typedef struct mak4_panel_assets PA;
typedef struct mak4_panel_config PC;
typedef struct mak4_panel_insets PI;
typedef struct mak4_panel_continuous PCO;
typedef struct mak4_panel_rect PR;
typedef struct mak4_panel_rectf PRF;
typedef struct mak4_contrast CT;
typedef void (*FMv)(uint32_t, CFArrayRef, CFArrayRef);
typedef void (*FTg)(CFTypeRef, uint32_t, const uint64_t *, int32_t, int32_t);
extern CFUUIDRef CGDisplayCreateUUIDFromDisplayID(uint32_t);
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
const double mak4_panel_out_cubic[4] = { 1. / 3, 1, 2. / 3, 1 };
const double mak4_panel_bsig[16] = { 0,     2.01,  2.61,  6.97,  8.23,  14.79,
                                     18.09, 21.51, 24.64, 27.85, 43.65, 52.38,
                                     61.63, 71.02, 80.08, 89.54 };
static pthread_mutex_t clk = PTHREAD_MUTEX_INITIALIZER;
static RC imgs;
static PA *ac[8];
static size_t acn, duuid_n;
static struct {
	uint32_t id;
	char uuid[64];
} duuid[16];
static uint64_t duuid_gen;
static int duuid_reg;
static Class pcls;
static Ivar iiv;
static ptrdiff_t soff;
static char bd_key;
static void
duuid_reconfig(CGDirectDisplayID d, CGDisplayChangeSummaryFlags fl, void *u)
{
	(void)d, (void)fl, (void)u, pthread_mutex_lock(&clk),
		duuid_n = 0, duuid_gen++, pthread_mutex_unlock(&clk);
}
__attribute__((destructor)) static void
duuid_unreg(void)
{
	int r;
	pthread_mutex_lock(&clk);
	r = duuid_reg;
	duuid_reg = 0;
	duuid_n = 0;
	duuid_gen++;
	pthread_mutex_unlock(&clk);
	if (r)
		CGDisplayRemoveReconfigurationCallback(duuid_reconfig, NULL);
}
PCO
mak4_panel_lcore(PC c, PR s, int cl, int md, int dc, int *to)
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
struct mak4_panel_geometry
mak4_panel_layout(PC c, PR s, int cl, PI fx, int md)
{
	int th = 0, gp, sp;
	PCO f = mak4_panel_lcore(c, s, cl, md, 1, &th);
	gp = (int)f.frame.x;
	sp = HI(1, th - 22) / 2;
	return (struct mak4_panel_geometry){
		{ f.window.x, f.window.y, f.window.w, f.window.h },
		{ gp, gp, f.frame.w, th },
		f.borders,
		{ gp + LO(sp, fx.left + 4), gp + LO(sp, fx.top),
		  gp + LO(sp, fx.right + 4), gp + LO(sp, fx.bottom) }
	};
}
struct mak4_panel_shadow
mak4_panel_score(PCO g, const struct mak4_panel_size t[8], PI h, int d)
{
	static const unsigned sd[8] = { 1, 9, 8, 10, 2, 6, 4, 5 };
	struct mak4_panel_shadow o = { 0 };
	struct mak4_panel_size s[8] = { 0 };
	unsigned gb = g.borders;
	PRF f = g.frame, w = g.window, tl, tr, br, bl, tp, rt, bt, lt, ds[8];
	double pl = SPD(4, h.left, t[6].w, -f.x),
	       pt = SPD(1, h.top, t[0].h, -f.y),
	       pr = SPD(8, h.right, t[2].w, f.x + f.w - w.w),
	       pb = SPD(2, h.bottom, t[4].h, f.y + f.h - w.h), l = -pl,
	       u = -pt, r = w.w + pr, b = w.h + pb, ml, mt, mr, mb, se, ss, sh;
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
	SAX(tl.x, tl.w, tr.x, tr.w);
	SAX(bl.x, bl.w, br.x, br.w);
	SAX(tl.y, tl.h, bl.y, bl.h);
	SAX(tr.y, tr.h, br.y, br.h);
	tp = (PRF){ tl.x + tl.w, u, tr.x - tl.x - tl.w, s[0].h };
	rt = (PRF){ r - s[2].w, tr.y + tr.h, s[2].w, br.y - tr.y - tr.h };
	bt = (PRF){ bl.x + bl.w, b - s[4].h, br.x - bl.x - bl.w, s[4].h };
	lt = (PRF){ l, tl.y + tl.h, s[6].w, bl.y - tl.y - tl.h };
	SAX(lt.x, lt.w, rt.x, rt.w);
	SAX(tp.y, tp.h, bt.y, bt.h);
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
		o.tiles[i] = (struct mak4_panel_shadow_tile){
			ds[i],
			{ i >= 1 && i <= 3 ? s[i].w - cw : 0,
			  i >= 3 && i <= 5 ? s[i].h - ch : 0, cw, ch }
		};
	}
	return o;
}
double
mak4_panel_motion_value(struct mak4_panel_motion m, double now)
{
	double t = LO(HI(((now - m.started) / .2), 0.), 1.), u = 1 - t;
	return m.from +
	       (m.target - m.from) *
	               (m.from > m.target ? t * t * t : 1 - u * u * u);
}
struct mak4_panel_appearance_state
mak4_panel_appearance_resolve(struct mak4_panel_appearance a)
{
	struct mak4_panel_appearance_state s = { 0 };
	int f = a.floating, c = a.screenCovered;
	if (a.mode >= 0 && a.mode <= 2) {
		s.floatPanel = f && !c;
		s.floatingApplets = s.floatPanel || (a.floatingApplets && !f);
		s.opaque = s.opaqueApplets =
			a.compositing && (a.mode == 1 || (!a.mode && c));
	}
	return s;
}
struct mak4_color_matrix
mak4_panel_contrast_matrix(double c, double in, double s)
{
	static const double l[3] = { .2126, .7152, .0722 };
	struct mak4_color_matrix o = { { 0 } };
	int r, k;
	for (r = 0; r < 3; o.m[r * 5 + 3] = (float)(in * (1 - c) * .5), r++)
		for (k = 0; k < 3; k++)
			o.m[r * 5 + k] =
				(float)(in * c *
				        ((1 - s) * l[k] + (r == k) * s));
	o.m[18] = 1;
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
struct mak4_panel_theme
mak4_panel_theme_read(CS dir)
{
	static const char tk[] =
		"BlurBehindEffect\0enabled\0AdaptiveTransparency\0enabled\0"
		"ContrastEffect\0enabled\0ContrastEffect\0contrast\0"
		"ContrastEffect\0intensity\0ContrastEffect\0saturation\0";
	struct mak4_panel_theme th = { 1, 0, 0, NAN, NAN, NAN };
	int *ip[3] = { &th.blurBehind, &th.adaptiveTransparency,
	               &th.contrastEnabled },
	    i;
	double *dp[3] = { &th.contrast, &th.intensity, &th.saturation }, num;
	char path[1024], ln[512], grp[64] = "", *p, *e, *k, *v;
	CS g, kn;
	FILE *f;
	if (!dir || (snprintf(path, 1024, "%s/plasmarc", dir),
	             !(f = fopen(path, "r")))) {
		th.adaptiveTransparency = 1;
		return th;
	}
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
		for (*v++ = 0, k = trim(p), v = trim(v), g = tk, i = 0; i < 6;
		     i++, g = kn + strlen(kn) + 1)
			if (kn = g + strlen(g) + 1,
			    !strcmp(grp, g) && !strcmp(k, kn)) {
				if (i < 3)
					*ip[i] = !strcasecmp(v, "true") ||
					         !strcasecmp(v, "on") ||
					         !strcasecmp(v, "yes") ||
					         (v[0] >= '1' && v[0] <= '9');
				else if (*v &&
				         isfinite((num = strtod(v, &e))) &&
				         e != v && !*e)
					*dp[i - 3] = num;
				break;
			}
	}
	fclose(f);
	return th;
}
id
mak4_surface_read(id p, unsigned long opt)
{
	return mak4_json_decode(
		MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, p),
		opt);
}
id
mak4_surface_configuration(id rt, unsigned long opt)
{
	CS v = getenv("MAK4_MENU_CONFIG");
	id p = rt ? STR(v && *v ? v : "config/panel.json") : 0;
	return p ? mak4_surface_read(
			   MB(p, "isAbsolutePath") ?
				   p :
				   MSG1(id, rt,
				        "stringByAppendingPathComponent:", id,
				        p),
			   opt) :
	           0;
}
static int
prgb(id vals, double c[3])
{
	size_t i;
	id v;
	for (i = 0;
	     mak4_kind(vals, "NSArray") && mak4_count(vals) == 3 && i < 3; i++)
		if (!ISN((v = mak4_at(vals, i))) ||
		    (c[i] = mak4_double(v)) < 0 || c[i] > 1)
			return 0;
	return i == 3;
}
CS
mak4_surface_validate(id cfg)
{
	static const char vg[] =
		"taskAssets\0panelAssets\0backgroundOwner\0\0thickness\0offset"
		"\0minLength\0maxLength\0fontSize\0blurStrength\0saturation\0"
		"noiseStrength\0\0floating\0panelCovered\0\0floating\0customVi"
		"ews\0windowlessButtons\0shadow\0clock\0integrated\0fullscreen"
		"Reveal\0backgroundContrast\0\0edge\0height\0x\0y\0width\0pane"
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
			if ((v = mak4_get_string(cfg, p)) &&
			    (i == 0 ? !mak4_kind(v, "NSString") ||
			                      !mak4_length(v) :
			     i == 1 ? !ISN(v) || mak4_double(v) < 0 :
			     i == 2 ? !mak4_kind(v, "NSNumber") :
			     i == 3 ? !ISB(v) :
			              1)) {
				snprintf(eb, 192, vf[i == 2 ? 0 : i - (i > 2)],
				         p);
				return eb;
			}
	for (p = vc, i = 0; i < 4; i++, p++) {
		for (k = p, p += strlen(p) + 1,
		    b = (v = mak4_get_string(cfg, k)) != 0;
		     *p; p += strlen(p) + 1)
			b &= !IS(v, p);
		if (b) {
			snprintf(eb, 192, vf[0], k);
			return eb;
		}
	}
	for (p = vr, i = 0; i < 6; i++, p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    (v = mak4_get_string(cfg, p)) &&
		            (!ISN(v) || mak4_double(v) < (i == 1) * 100 ||
		             mak4_double(v) > vhi[i])) {
			snprintf(eb, 192, "ERROR: %s %s.\n", p,
			         *e ? e : "must be a number from 0 to 10");
			return eb;
		}
	return 0;
}
CS
mak4_surface_validate_owner(id cfg, int menu)
{
	CS e;
	id a, f;
	double m[4];
	if (!mak4_kind(cfg, "NSDictionary"))
		return "ERROR: missing or invalid bar.json.\n";
	if (menu && (f = mak4_get(cfg, "font")) && !mak4_kind(f, "NSString"))
		return "ERROR: invalid font.\n";
	if ((e = mak4_surface_validate(cfg)))
		return e;
	if ((a = mak4_get(cfg, "panelAssets")) &&
	    !mak4_panel_margins_err(
		    mak4_utf8(a),
		    IS(mak4_get(cfg, "location"), "bottom") ? "bottom" : "top",
		    m, 0, 0))
		return "ERROR: panel: unreadable panel assets.\n";
	return mak4_flag(mak4_get(cfg, "integrated")) ? 0 :
	       menu ? "ERROR: the Global Menu runs only in an integrated "
	              "panel.\n" :
	              "ERROR: status items are hosted only by an integrated "
	              "panel.\n";
}
struct mak4_blur
mak4_surface_blur(id cfg)
{
	struct mak4_blur b = { 15, 100, 5, { 0, 1, 1, 1 } };
	id a = mak4_get(cfg, "panelAssets"), v, vc = mak4_get(cfg, "contrast"),
	   vi = mak4_get(cfg, "intensity"),
	   vs = mak4_get(cfg, "contrastSaturation"),
	   vsat = mak4_get(cfg, "saturation");
	struct mak4_panel_theme th = mak4_panel_theme_read(
		mak4_kind(a, "NSString") ? mak4_utf8(a) : 0);
	double c[3];
	int bgc = (v = mak4_get(cfg, "backgroundContrast")) ? mak4_flag(v) : 1,
	    dk = !prgb(mak4_get(cfg, "background"), c) ||
	         .2126 * c[0] + .7152 * c[1] + .0722 * c[2] < 127. / 255,
	    s0 = (v = mak4_get(cfg, "blurStrength")) ?
	                 (int)lround(mak4_double(v)) :
	                 15;
	b.strength = th.blurBehind ? LO(HI(s0, 0), 15) : 0,
	b.noise = (v = mak4_get(cfg, "noiseStrength")) ?
	                  LO(HI(((int)lround(mak4_double(v))), 0), 14) :
	                  5;
	if (ISN(vc) || ISN(vi) || ISN(vs) || (bgc && th.contrastEnabled))
		b.contrast = (CT){ 1, PCK(vc, th.contrast, dk ? .45 : .3),
		                   PCK(vi, th.intensity, dk ? .6 : 1.4),
		                   PCK(vs, th.saturation, 1.7) };
	else if (ISN(vsat))
		b.contrast = (CT){ 1, 1, 1, mak4_double(vsat) / 100 };
	b.saturation = (int)lround(b.contrast.saturation * 100);
	return b;
}
PC
mak4_surface_config(id cfg)
{
	PC c = { 0, 24, 0, 1, 0, 0, 0, 0, 1 };
	id l = mak4_get(cfg, "lengthMode"), a = mak4_get(cfg, "alignment"), v;
	c.location = IS(mak4_get(cfg, "location"), "bottom");
	c.length = IS(l, "fit") ? 1 : IS(l, "custom") ? 2 : 0;
	c.align = IS(a, "left") ? 0 : IS(a, "right") ? 2 : 1;
	c.offset = GI(cfg, "offset");
	c.minLength = GI(cfg, "minLength");
	c.maxLength = GI(cfg, "maxLength");
	c.floating = mak4_flag(mak4_get(cfg, "floating"));
	c.thickness = (v = mak4_get(cfg, "thickness")) ?
	                      (int)lround(mak4_double(v)) :
	                      24;
	return c.floatingness = (v = mak4_get(cfg, "floatingness")) ?
	                                mak4_double(v) :
	                                1,
	       c;
}
struct mak4_surface
mak4_surface_lcfg(PC c, CGRect s, PI fx)
{
	int sw = lround(s.size.width);
	struct mak4_panel_geometry g = mak4_panel_layout(
		c, (PR){ lround(s.origin.x), 0, sw, lround(s.size.height) },
		sw, fx, 0);
	CGFloat wy = CGRectGetMaxY(s) - g.window.y - g.window.h;
	return (struct mak4_surface){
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
id
mak4_surface_color(id vals, id fb)
{
	double c[3];
	return prgb(vals, c) ?
	               MSG4(id, CLS("NSColor"),
	                    "colorWithSRGBRed:green:blue:alpha:", CGFloat,
	                    c[0], CGFloat, c[1], CGFloat, c[2], CGFloat, 1) :
	               fb;
}
struct mak4_surface
mak4_surface_for(id cfg, CGRect scr, int fs, double fl)
{
	PC c = mak4_surface_config(cfg);
	PI fx = { 0 };
	id a = mak4_get(cfg, "panelAssets");
	double m[4] = { 0 };
	if (fs) {
		c.floating = 0;
		c.floatingness = 0;
	} else if (mak4_flag(mak4_get(cfg, "integrated")) && c.floating)
		c.floatingness = fl;
	if (mak4_kind(a, "NSString") &&
	    mak4_panel_margins_err(mak4_utf8(a), c.location ? "bottom" : "top",
	                           m, 0, 0))
		fx = (PI){ lround(m[0]), lround(m[1]), lround(m[2]),
		           lround(m[3]) };
	return mak4_surface_lcfg(c, scr, fx);
}
static int
rfind(RC *c, const RK *k)
{
	size_t i;
	const RK *a;
	for (i = 0; i < c->count; i++)
		if (a = &c->entries[i].key,
		    a->side == k->side && a->borders == k->borders &&
		            a->mask == k->mask && a->width == k->width &&
		            a->height == k->height && a->scale == k->scale &&
		            !strcmp(a->directory, k->directory))
			return (int)i;
	return -1;
}
static void
rdrop(RC *c)
{
	struct mak4_raster_entry *e = c->entries;
	c->bytes -= e->bytes;
	free((void *)e->key.directory);
	CGImageRelease(e->image);
	mak4_lru_shift(e, sizeof(*e), c->count--);
	memset(e + c->count, 0, sizeof(*e));
}
CGImageRef
mak4_raster_get(RC *c, const RK *k)
{
	int i = rfind(c, k);
	struct mak4_raster_entry e;
	if (i < 0)
		return 0;
	mak4_lru_promote(c->entries, sizeof(e), c->count, (size_t)i, &e);
	return CGImageRetain(c->entries[c->count - 1].image);
}
int
mak4_raster_put(RC *c, const RK *k, CGImageRef img, size_t bud, size_t lim)
{
	struct mak4_raster_entry *e;
	size_t row, h, by;
	char *dir;
	if (!img || !lim || lim > MAK4_RASTER_ENTRIES ||
	    !(row = CG(BytesPerRow)) || !(h = CG(Height)) ||
	    h > SIZE_MAX / row || (by = row * h) > bud || rfind(c, k) >= 0 ||
	    !(dir = strdup(k->directory)))
		return 0;
	while (c->count && (c->count >= lim || c->bytes > bud - by))
		rdrop(c);
	e = &c->entries[c->count++];
	e->key = *k;
	e->key.directory = dir;
	e->image = CGImageRetain(img);
	c->bytes += (e->bytes = by);
	return 1;
}
void
mak4_raster_clear(RC *c)
{
	while (c->count)
		rdrop(c);
	memset(c, 0, sizeof(*c));
}
void
mak4_panel_assets_release(PA *e)
{
	if (e && !__atomic_sub_fetch(&e->refs, 1, __ATOMIC_ACQ_REL)) {
		mak4_frame_assets_close(e->assets);
		free(e->dir);
		free(e);
	}
}
PA *
mak4_panel_assets_retain(CS dir, CS loc, char *err, size_t sz)
{
	CS side = !loc                   ? 0 :
	          !strcmp(loc, "shadow") ? "shadow" :
	          !strcmp(loc, "top")    ? "north" :
	          !strcmp(loc, "bottom") ? "south" :
	                                   0;
	struct mak4_frame_assets *fa;
	PA *e = 0, *tmp = 0;
	char *dup;
	size_t i;
	if (EF(err, sz, "%s", ""), !dir || !*dir || !side) {
		EF(err, sz,
		   !dir || !*dir ? "Missing panel directory" :
		                   "Unsupported panel location: %s",
		   loc ? loc : "(null)");
		return (PA *)0;
	}
	for (pthread_mutex_lock(&clk), i = 0; i < acn; i++)
		if (ac[i]->side == side && !strcmp(ac[i]->dir, dir)) {
			e = ac[i];
			mak4_lru_promote(ac, sizeof(e), acn, i, &tmp);
			__atomic_add_fetch(&e->refs, 1, __ATOMIC_RELAXED);
			pthread_mutex_unlock(&clk);
			return e;
		}
	if (!(fa = mak4_frame_assets_open_side(dir, side, err, sz))) {
		pthread_mutex_unlock(&clk);
		return (PA *)0;
	}
	if (!(dup = strdup(dir)) || !(e = malloc(sizeof(*e)))) {
		free(dup);
		mak4_frame_assets_close(fa);
		EF(err, sz, "%s", "Out of memory");
		pthread_mutex_unlock(&clk);
		return (PA *)0;
	}
	*e = (PA){ dup, side, fa, 2 };
	if (acn == 8) {
		mak4_panel_assets_release(ac[0]);
		mak4_lru_shift(ac, sizeof(e), acn--);
	}
	ac[acn++] = e;
	pthread_mutex_unlock(&clk);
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
CGImageRef
mak4_panel_render(CS dir, CS loc, unsigned b, double w, double h, double sc,
                  unsigned m, char *err, size_t sz)
{
	PA *a = mak4_panel_assets_retain(dir, loc, err, sz);
	RK k;
	CGImageRef img, ex;
	if (!a)
		return 0;
	k = (RK){ dir, !strcmp(a->side, "south"), b & MAK4_BORDER_ALL, m, w, h,
	          sc };
	if (pthread_mutex_lock(&clk), (img = mak4_raster_get(&imgs, &k)),
	    pthread_mutex_unlock(&clk), img) {
		mak4_panel_assets_release(a);
		return img;
	}
	img = (m ? mak4_frame_assets_render_mask :
	           mak4_frame_assets_render_borders)(a->assets, a->side, w, h,
	                                             sc, k.borders, err, sz);
	if (mak4_panel_assets_release(a), !img) {
		(err && sz && !*err ?
		         EF(err, sz, "%s", "Cannot render panel") :
		         0);
		return (CGImageRef)0;
	}
	if (m == 2)
		img = compact_mask(img);
	if (pthread_mutex_lock(&clk), (ex = mak4_raster_get(&imgs, &k))) {
		pthread_mutex_unlock(&clk);
		CGImageRelease(img);
		return ex;
	}
	mak4_raster_put(&imgs, &k, img, MAK4_RASTER_BUDGET,
	                MAK4_RASTER_ENTRIES);
	pthread_mutex_unlock(&clk);
	return img;
}
CGImageRef
mak4_panel_mask(CS d, CS l, unsigned b, double w, double h, double s, char *e,
                size_t n)
{
	return mak4_panel_render(d, l, b, w, h, s, 1, e, n);
}
CGImageRef
mak4_panel_stretch_mask(CS d, CS l, unsigned b, double w, double h, double s,
                        char *e, size_t n)
{
	return mak4_panel_render(d, l, b, w, h, s, 2, e, n);
}
void
mak4_panel_shadow_release(struct mak4_panel_shadow_assets *o)
{
	int i;
	for (i = 0; o && i < 8; i++) {
		CGImageRelease(o->tiles[i]);
		o->tiles[i] = 0;
	}
}
int
mak4_panel_shadow(CS dir, struct mak4_panel_shadow_assets *o, char *err,
                  size_t sz)
{
	static const char nm[] = "top\0topright\0right\0bottomright\0bottom\0b"
				 "ottomleft\0left\0topleft\0";
	PA *a;
	struct mak4_frame_margins m;
	const struct mak4_frame_piece *p;
	CS np = nm;
	char key[32];
	int i;
	if (EF(err, sz, "%s", ""),
	    !o || (memset(o, 0, sizeof(*o)),
	           !(a = mak4_panel_assets_retain(dir, "shadow", err, sz))))
		return 0;
	for (i = 0; i < 8; i++, np += strlen(np) + 1) {
		snprintf(key, 32, "shadow-%s", np);
		if (!(p = mak4_frame_assets_find(a->assets, key)) ||
		    !p->image) {
			EF(err, sz,
			   p ? "Unexpected solid shadow tile" :
			       "Missing panel piece: %s",
			   key);
			mak4_panel_shadow_release(o);
			mak4_panel_assets_release(a);
			return 0;
		}
		o->tiles[i] = CGImageRetain(p->image);
		o->sizes[i][0] = p->w;
		o->sizes[i][1] = p->h;
	}
	if (!mak4_frame_assets_margins(a->assets, "shadow", &m)) {
		EF(err, sz, "%s",
		   "Panel manifest has no shadow margins; re-export "
		   "assets");
		mak4_panel_shadow_release(o);
		mak4_panel_assets_release(a);
		return 0;
	}
	o->hints[0] = lround(m.left);
	o->hints[1] = lround(m.top);
	o->hints[2] = lround(m.right);
	o->hints[3] = lround(m.bottom);
	mak4_panel_assets_release(a);
	return 1;
}
int
mak4_panel_margins_err(CS dir, CS loc, double out[4], char *err, size_t sz)
{
	PA *a = mak4_panel_assets_retain(dir, loc, err, sz);
	struct mak4_frame_margins m;
	if (!a)
		return 0;
	if (!mak4_frame_assets_margins(a->assets, a->side, &m)) {
		EF(err, sz,
		   "Panel manifest has no margins for %s; re-export "
		   "assets",
		   a->side);
		mak4_panel_assets_release(a);
		return 0;
	}
	out[0] = m.left;
	out[1] = m.top;
	out[2] = m.right;
	out[3] = m.bottom;
	mak4_panel_assets_release(a);
	return 1;
}
void
mak4_panel_cache_clear(void)
{
	size_t i;
	for (pthread_mutex_lock(&clk), mak4_raster_clear(&imgs), i = 0;
	     i < acn; i++) {
		mak4_panel_assets_release(ac[i]);
		ac[i] = 0;
	}
	acn = 0;
	pthread_mutex_unlock(&clk);
	duuid_unreg();
}
void
mak4_panel_cache_usage(size_t *b, size_t *e)
{
	pthread_mutex_lock(&clk);
	*b = imgs.bytes;
	*e = imgs.count;
	pthread_mutex_unlock(&clk);
}
static int
mat_set_filters(id bd, double sig, CT c)
{
	id res = mak4_arr(), f;
	struct mak4_color_matrix m;
	if (sig > 0) {
		if (!(f = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
		               STR("gaussianBlur"))))
			return 0;
		MV1(f, "setName:", id, STR("mak4.panel.kawase"));
		MV2(f, "setValue:forKey:", id, mak4_number(sig), id,
		    STR("inputRadius"));
		MV2(f, "setValue:forKey:", id, mak4_boolean(1), id,
		    STR("inputNormalizeEdges"));
		mak4_add(res, f);
	}
	if (!mak4_panel_contrast_is_identity(c)) {
		if (!(f = MSG1(id, CLS("CAFilter"), "filterWithType:", id,
		               STR("colorMatrix"))))
			return 0;
		m = mak4_panel_contrast_matrix(c.contrast, c.intensity,
		                               c.saturation);
		MV2(f, "setValue:forKey:", id,
		    MSG1(id, CLS("NSValue"), "valueWithCAColorMatrix:",
		         struct mak4_color_matrix, m),
		    id, STR("inputColorMatrix"));
		mak4_add(res, f);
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
	f = mak4_empty_rect(f) ? mak4_bounds(lyr) : f,
	mak4_set_frame_if(m->bd, f);
	if (MID(m->bd, "superlayer") != lyr)
		MV1(lyr, "addSublayer:", id, m->bd);
	if (sm && (mk = MID(m->bd, "mask")))
		mak4_set_frame_if(mk, f);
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
mak4_panel_material_install(id view)
{
	static const uint64_t uu[4] = { 0x6d365d079a42d384ULL,
	                                0x5d8b4ed4b236d195ULL,
	                                0xd335130806b26465ULL,
	                                0x9041737ba291b4bdULL };
	static const char cs[] =
		"updateLayer:withParameters:\0v56@0:8@16{?="
		"qqdb1b1b1b1b1b1b1b1}24\0_resetImplIfNeeded\0v16@0:8\0"
		"reactToMaterialChangeDiscardingLayers:\0v20@0:8B16\0"
		"setWindowServerAware:\0v20@0:8B16\0"
		"setGroupNamespace:\0v24@0:8@16\0";
	static const struct mak4_method_desc ms[] = {
		{ "updateLayer:withParameters:", (IMP)mat_upd,
		  "v56@0:8@16{?=qqdb1b1b1b1b1b1b1b1}24" },
		{ "reactToMaterialChangeDiscardingLayers:", (IMP)mat_chg,
		  "v20@0:8B16" },
	};
	static const struct mak4_ivar_desc ivd = {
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
	if (!mak4_kind(view, "NSVisualEffectView"))
		return 0;
	if (pcls)
		goto have;
	cl[0] = objc_getClass("NSVisualEffectView");
	cl[1] = objc_getClass("NSVisualEffectViewCoreUIImpl");
	cl[2] = objc_getClass("CABackdropLayer");
	if (!mak4_bind_ivars(cl, &ivd, 1))
		return 0;
	for (i = 0; i < 5; i++, p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    !(m = class_getInstanceMethod(cl[ci[i] - '0'],
		                                  sel_registerName(p))) ||
		            strcmp(method_getTypeEncoding(m), e) ||
		            (ui[i] != '0' &&
		             !mak4_symbol_uuid(
				     (void *)method_getImplementation(m),
				     (const uint8_t *)&uu[(ui[i] - '1') * 2])))
			return 0;
	snprintf(nm, 64, "MAK4PanelMaterial2_%lx",
	         (unsigned long)(uintptr_t)&pcls);
	if (!(pcls = mak4_define_class("NSVisualEffectViewCoreUIImpl", nm,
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
		mak4_rel(o);
		return 0;
	}
	MV1(bd, "setName:", id, STR("mak4.panel.backdrop")),
		MV1(bd, "setGroupName:", id, grp),
		MV1(bd, "setGroupNamespace:", id,
		    STR("hostingNamespacedContext")),
		MV1(bd, "setWindowServerAware:", BOOL, YES),
		MV1(bd, "setScale:", double, 1),
		MV1(bd, "setMarginWidth:", double, 0),
		mak4_setassoc(o, &bd_key, bd),
		*MST(o) = (struct mat_st){ bd, 0, idc },
		MV1(o, "setVisualEffectView:", id, view),
		object_setIvar(view, iiv, o);
	mak4_rel(o);
	return 1;
}
int
mak4_panel_material_configure(id view, int str, CT c, CGImageRef img,
                              CGSize sz, CGFloat sc)
{
	id o = MP(view), mk, bd;
	struct mat_st *m;
	CT t;
	CGRect fr = CGRectMake(0, 0, sz.width, sz.height),
	       ctr = CGRectMake(0, 0, 1, 1);
	double w;
	if (!o)
		return 0;
	m = MST(o);
	bd = m->bd;
	t = m->ct;
	if (m->str != str ||
	    !((mak4_panel_contrast_is_identity(t) &&
	       mak4_panel_contrast_is_identity(c)) ||
	      (t.enabled == c.enabled && t.contrast == c.contrast &&
	       t.intensity == c.intensity && t.saturation == c.saturation))) {
		if (!mat_set_filters(bd, mak4_panel_blur_sigma(str), c))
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
	if ((w = CG(Width)) < lround(sz.width * sc) && w > 2)
		ctr = CGRectMake(((w - 2) / 2) / w, 0, 2 / w, 1);
	if (MID(mk, "contents") != (id)img)
		MV1(mk, "setContents:", CGImageRef, img);
	if (MSG(CGFloat, mk, "contentsScale") != sc)
		MV1(mk, "setContentsScale:", CGFloat, sc);
	if (!CGRectEqualToRect(MRECT(mk, "contentsCenter"), ctr))
		MV1(mk, "setContentsCenter:", CGRect, ctr);
	mak4_set_frame_if(mk, fr);
	place_bd(0, view, m, fr, 0);
	return 1;
}
int
mak4_panel_material_resize(id view, CGSize sz)
{
	id o = MP(view);
	return o && isfinite(sz.width) && isfinite(sz.height) &&
	       sz.width > 0 && sz.height > 0 &&
	       place_bd(0, view, MST(o), CGRectMake(0, 0, sz.width, sz.height),
	                1);
}
int
mak4_panel_material_owned(id view)
{
	return MP(view) != 0;
}
void
mak4_panel_material_set_enabled(id view, int enabled)
{
	id o = MP(view), bd;
	BOOL en = enabled != 0;
	if (!o)
		return;
	bd = MST(o)->bd;
	mak4_tx_begin();
	if (MB(bd, "isEnabled") != en)
		MV1(bd, "setEnabled:", BOOL, en);
	if (MB(view, "isHidden") != (BOOL)!en)
		MV1(view, "setHidden:", BOOL, (BOOL)!en);
	mak4_tx_commit();
}
void
mak4_panel_material_set_scale(id view, double sc)
{
	id o = MP(view), bd;
	if (o && isfinite(sc) && sc > 0 &&
	    fabs(MSG(double, (bd = MST(o)->bd), "scale") - sc) > 1e-6)
		MV1(bd, "setScale:", double, sc);
}
void
mak4_panel_material_refresh(id root)
{
	id o, ch;
	size_t i, n;
	if ((o = MP(root)))
		return MB(MST(o)->bd, "isEnabled") ?
		               MV(MST(o)->bd, "setNeedsDisplay") :
		               (void)0;
	for (ch = root ? MID(root, "subviews") : 0, i = 0, n = mak4_count(ch);
	     i < n; i++)
		mak4_panel_material_refresh(mak4_at(ch, i));
}
static void *
sl(int i)
{
	static void *S[7];
	static const CS N[7] = {
		"SLSGetDisplayMenubarHeight", "SLSCopyManagedDisplaySpaces",
		"SLSAddWindowsToSpaces",      "SLSRemoveWindowsFromSpaces",
		"SLSTransactionCreate",       "SLSTransactionSetWindowTags",
		"SLSTransactionCommit"
	};
	return S[i] ? S[i] : (S[i] = mak4_skylight_sym(N[i]));
}
uint64_t
mak4_sc(int k, uintptr_t a, CS n)
{
	static const CS ss[4] = { "isDisplayFullScreen:",
	                          "activeSpaceOnDisplay:", 0,
	                          "visibleFullScreenSpaceOnScreen:" },
			se[4] = { "B20@0:8I16", "Q24@0:8^I16", "Q16@0:8",
			          "@24@0:8@16" };
	id c;
	SEL s;
	Method m;
	if (k == 3)
		return MSG(unsigned,
		           mak4_get(MID((id)a, "deviceDescription"),
		                    "NSScreenNumber"),
		           "unsignedIntValue");
	c = k == 2 ? (id)mak4_sc(4, a, 0) :
	             CLS(k == 4 ? "_NSFullScreenSpace" : "NSMenuUtils");
	s = sel_registerName(k == 2 ? n : ss[k - (k == 4)]);
	m = !c     ? 0 :
	    k != 2 ? class_getClassMethod((Class)c, s) :
	             class_getInstanceMethod(object_getClass(c), s);
	if (!m || strcmp(method_getTypeEncoding(m), se[k - (k == 4)]))
		return 0;
	return !k ? (uint64_t)((BOOL (*)(id, SEL, uint32_t))objc_msgSend)(
			    c, s, (uint32_t)a) :
	       k == 2 ?
	            ((uint64_t (*)(id, SEL))objc_msgSend)(c, s) :
	            ((uint64_t (*)(id, SEL, uintptr_t))objc_msgSend)(c, s, a);
}
static CS
disp_uuid(uint32_t d, char buf[64])
{
	CFUUIDRef u;
	CFStringRef s;
	size_t i;
	uint64_t gen;
	int reg;
	for (pthread_mutex_lock(&clk), i = 0; i < duuid_n; i++)
		if (duuid[i].id == d) {
			memcpy(buf, duuid[i].uuid, 64);
			pthread_mutex_unlock(&clk);
			return buf;
		}
	reg = !duuid_reg;
	duuid_reg = 1;
	gen = duuid_gen;
	pthread_mutex_unlock(&clk);
	if (reg)
		CGDisplayRegisterReconfigurationCallback(duuid_reconfig, NULL);
	if (!(u = CGDisplayCreateUUIDFromDisplayID(d)))
		return NULL;
	s = CFUUIDCreateString(0, u);
	CFRelease(u);
	if (!s || !CFStringGetCString(s, buf, 64, kCFStringEncodingUTF8)) {
		mak4_rel((id)s);
		return (CS)0;
	}
	CFRelease(s);
	pthread_mutex_lock(&clk);
	if (duuid_gen == gen && duuid_n < 16) {
		for (i = 0; i < duuid_n && duuid[i].id != d; i++)
			;
		duuid[i].id = d;
		memcpy(duuid[i].uuid, buf, 64);
		duuid_n += i == duuid_n;
	}
	pthread_mutex_unlock(&clk);
	return buf;
}
static id
dentry(id ds, uint32_t d)
{
	char ub[64];
	CS u = disp_uuid(d, ub), es;
	id e, en;
	unsigned long i, n = u ? mak4_count(ds) : 0;
	for (i = 0; i < n; i++)
		if (mak4_kind((e = mak4_at(ds, i)), "NSDictionary") &&
		    mak4_kind((en = mak4_get(e, "Display Identifier")),
		              "NSString") &&
		    (es = mak4_utf8(en),
		     !strcmp(es, u) || (n == 1 && !strcmp(es, "Main"))))
			return e;
	return 0;
}
int
mak4_native_menubar_height(uint32_t d)
{
	int32_t h = 0;
	int (*f)(uint32_t, int32_t *) = sl(0);
	return f && !f(d, &h) && h > 0 ? h : -1;
}
id
mak4_native_managed_displays(void)
{
	CFArrayRef (*f)(uint32_t) = sl(1);
	uint32_t c = (uint32_t)mak4_skylight_conn();
	id r = f && c ? mak4_ar((id)f(c)) : 0;
	return mak4_kind(r, "NSArray") ? r : 0;
}
static uint64_t
current_parent(id display)
{
	id current = mak4_get(display, "Current Space");

	return mak4_kind(current, "NSDictionary") ? ID64(current) : 0;
}

/* Desktop targets use their own ID. A fullscreen target uses its WallSpace
 * for placement and its parent ID for activation. */
static void
each_target(id topology, void (^visit)(SPT, uint64_t))
{
	id screens = mak4_screens();
	size_t i, count = mak4_count(screens);

	if (!topology)
		topology = mak4_native_managed_displays();
	for (i = 0; i < count; i++) {
		id screen = mak4_at(screens, i);
		uint32_t display = mak4_screen_display(screen);
		id entry = dentry(topology, display);
		id spaces = mak4_get(entry, "Spaces");
		uint64_t current = current_parent(entry);
		CGRect frame = mak4_frame(screen);
		size_t j, n = mak4_count(spaces);

		for (j = 0; j < n; j++) {
			id space = mak4_at(spaces, j);
			int type = (int)mak4_int(mak4_get(space, "type"));
			uint64_t parent = ID64(space), target = parent;

			if (type == 4) {
				id wall = mak4_get(space, "WallSpace");

				if (!mak4_kind(wall, "NSDictionary") ||
				    mak4_int(mak4_get(wall, "type")) != 6)
					continue;
				target = ID64(wall);
			} else if (type != 0) {
				continue;
			}
			if (parent && target)
				visit((SPT){ screen, frame, display, parent,
				             target, type == 4 },
				      current);
		}
	}
}

size_t
mak4_space_targets(id topology, SPT *out, size_t capacity)
{
	__block size_t count = 0;

	each_target(topology, ^(SPT target, uint64_t current) {
	  (void)current;
	  if (count < capacity)
		  out[count] = target;
	  count++;
	});
	return count;
}

SPT *
mak4_space_copy_targets(id topology, size_t *count, int active_only,
                        BOOL *deferred)
{
	__block SPT *targets = NULL;
	__block size_t used = 0, capacity = 0, total = 0;
	__block int found = 0, failed = 0;

	each_target(topology, ^(SPT target, uint64_t current) {
	  if (failed)
		  return;
	  total++;
	  /* Keep all targets as a fallback until the first active one. */
	  if (active_only) {
		  if (target.parent == current && !found) {
			  used = 0;
			  found = 1;
		  }
		  if (found && target.parent != current)
			  return;
	  }
	  if (used == capacity) {
		  size_t next = capacity ? 2 * capacity : 8;
		  SPT *grown = realloc(targets, next * sizeof(*targets));

		  if (!grown) {
			  free(targets);
			  targets = NULL;
			  used = 0;
			  failed = 1;
			  return;
		  }
		  targets = grown;
		  capacity = next;
	  }
	  targets[used++] = target;
	});
	*count = used;
	if (deferred)
		*deferred = used && used < total;
	return targets;
}

int
mak4_space_current(const SPT *target, id topology)
{
	if (!target->space)
		return 1;
	if (!topology)
		topology = mak4_native_managed_displays();
	return target->parent &&
	       target->parent ==
	               current_parent(dentry(topology, target->display));
}
void
mak4_space_active_init(struct mak4_space_active *active, id topology,
                       const SPT *targets, size_t count)
{
	size_t i, j;

	active->count = 0;
	active->topology =
		topology ? topology : mak4_native_managed_displays();
	for (i = 0; i < count && active->count < 16; i++) {
		uint32_t d = targets[i].display;

		if (!targets[i].space)
			continue;
		for (j = 0; j < active->count; j++)
			if (active->display[j] == d)
				break;
		if (j < active->count)
			continue;
		active->display[active->count] = d;
		active->parent[active->count] =
			current_parent(dentry(active->topology, d));
		active->count++;
	}
}
int
mak4_space_target_active(const SPT *target,
                         const struct mak4_space_active *active)
{
	size_t i;

	if (!target->space)
		return 1;
	if (!target->parent)
		return 0;
	for (i = 0; i < active->count; i++)
		if (active->display[i] == target->display)
			return target->parent == active->parent[i];
	return mak4_space_current(target, active->topology);
}
int
mak4_space_targets_equal(const SPT *a, size_t na, const SPT *b, size_t nb)
{
	size_t i;
	for (i = 0; na == nb && i < na; i++)
		if (a[i].display != b[i].display || a[i].space != b[i].space ||
		    a[i].parent != b[i].parent ||
		    !!a[i].fullscreen != !!b[i].fullscreen)
			return 0;
	return na == nb;
}
void
mak4_space_binding(id w, SPT *t)
{
	SPT *d = mak4_assoc_pod(w, sel_registerName("mak4OwnedMenuSpace"),
	                        sizeof(*t), 0);
	d ? (*t = *d,
	     t->screen = mak4_assoc(
		     w, sel_registerName("mak4OwnedMenuSpaceScreen")),
	     (void)0) :
	    (void)memset(t, 0, sizeof(*t));
}
int
mak4_space_bind(id w, const SPT *t)
{
	SPT p, *d;
	void *fn[5];
	const void *ws, *tx;
	CFArrayRef cur;
	id v;
	uint32_t c;
	uint64_t tag = (uint64_t)1 << 63, sp;
	long wid;
	size_t i, n;
	if (!w || !t->screen || !t->space ||
	    !(c = (uint32_t)mak4_skylight_conn()))
		return 0;
	for (i = 0; i < 5; i++)
		if (!(fn[i] = sl((int)i + 2)))
			return 0;
	mak4_space_binding(w, &p);
	if (p.space == t->space && p.display == t->display) {
		if (p.screen == t->screen && p.parent == t->parent &&
		    p.fullscreen == t->fullscreen)
			return 1;
		goto save;
	}
	MV1(w, "orderOut:", id, 0);
	MV1(w, "setCollectionBehavior:", unsigned long, 0x50UL);
	ws = A1((wid = mak4_winnum(w)));
	if (wid > 0 && (cur = mak4_window_spaces((uint32_t)wid))) {
		for (i = 0, n = mak4_count((id)cur); i < n; i++)
			if (mak4_kind((v = mak4_at((id)cur, i)), "NSNumber") &&
			    (sp = mak4_u64v(v)) && sp != t->space)
				((FMv)fn[1])(c, ws, A1((long)sp));
		CFRelease(cur);
	}
	if (p.space && p.space != t->space)
		((FMv)fn[1])(c, ws, A1((long)p.space));
	((FMv)fn[0])(c, ws, A1((long)t->space));
	if (wid > 0 && (tx = ((CFTypeRef (*)(uint32_t))fn[2])(c)))
		((FTg)fn[3])(tx, (uint32_t)wid, &tag, 64, 0),
			((uint32_t (*)(CFTypeRef, int32_t))fn[4])(tx, 1),
			CFRelease(tx);
save:
	if (!(d = mak4_assoc_pod(w, sel_registerName("mak4OwnedMenuSpace"),
	                         sizeof(*d), 1)))
		return 0;
	*d = *t;
	d->screen = 0;
	d->frame = CGRectZero;
	mak4_setassoc(w, sel_registerName("mak4OwnedMenuSpaceScreen"),
	              t->screen);
	return 1;
}
CGRect
mak4_coverage_region(CGRect p, CGRect s, CS loc, double dist)
{
	p.origin.y += loc && !strcmp(loc, "bottom") ? dist : -dist;
	return CGRectIsNull((p = CGRectIntersection(p, s))) ? CGRectZero : p;
}
int
mak4_coverage_needed(CFDictionaryRef c)
{
	CFTypeRef m = c ? CFDictionaryGetValue(c, CFSTR("opacityMode")) : 0;
	return c && !CFDictionaryContainsKey(c, CFSTR("panelCovered")) &&
	       (!m || (!CFEqual(m, CFSTR("opaque")) &&
	               !CFEqual(m, CFSTR("translucent"))));
}
CFArrayRef
mak4_background_coverage(CFDictionaryRef c)
{
	return mak4_coverage_needed(c) ? CGWindowListCopyWindowInfo(17, 0) : 0;
}
CFArrayRef
mak4_space_coverage_windows(uint64_t sp)
{
	CFArrayRef i = mak4_space_window_ids(sp),
		   w = i ? mak4_window_descriptions(i) : 0;
	mak4_rel((id)i);
	return w;
}
int
mak4_coverage_owner_eligible(pid_t p)
{
	id a = p > 0 && p != getpid() ?
	               MSG1(id, CLS("NSRunningApplication"),
	                    "runningApplicationWithProcessIdentifier:", pid_t,
	                    p) :
	               0;
	return a && !ML(a, "activationPolicy") && !MB(a, "isHidden");
}
int
mak4_window_covers(CFDictionaryRef f, CGRect r, double ph)
{
	CFDictionaryRef d;
	CGRect b;
	double window;
	id v;
	if (!f || mak4_empty_rect(r) || trunc(CFN(f, kCGWindowLayer)) != 0 ||
	    CFN(f, kCGWindowAlpha) <= 0 ||
	    !(d = CFDictionaryGetValue(f, kCGWindowBounds)) ||
	    CFGetTypeID(d) != CFDictionaryGetTypeID() ||
	    !CGRectMakeWithDictionaryRepresentation(d, &b) ||
	    mak4_empty_rect(b))
		return 0;
	r.origin.y = ph - CGRectGetMaxY(r);
	if (!CGRectIntersectsRect(b, r))
		return 0;
	/* Dock animates list bounds into the task tile during minimize. */
	window = CFN(f, kCGWindowNumber);
	return window <= 0 || window > UINT32_MAX ||
	       !mak4_window_bounds((uint32_t)window, &b) ||
	       CGRectIntersectsRect(b, r);
}
int
mak4_windows_cover(CFArrayRef ws, CGRect r, double ph)
{
	CFIndex i, n = ws && !mak4_empty_rect(r) ? CFArrayGetCount(ws) : 0;
	for (i = 0; i < n; i++)
		if (mak4_window_covers(CFArrayGetValueAtIndex(ws, i), r, ph))
			return 1;
	return 0;
}
