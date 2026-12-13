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
#include <sys/types.h>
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
#define K mak4_kind
#define G mak4_get
#define D mak4_double
#define IF CGImageRelease
#define CG(f) CGImageGet##f(img)
#define R CGRectMake
#define LK() pthread_mutex_lock(&clk)
#define UL() pthread_mutex_unlock(&clk)
#define FA(x) mak4_frame_assets_##x
#define PM(x) mak4_panel_##x
#define MS1(c, s, a) MSG1(id, CLS(c), s, id, a)
#define IS(v, t) (K((v), "NSString") && !strcmp(mak4_utf8(v), (t)))
#define ISB(v) ((v) == (id)kCFBooleanTrue || (v) == (id)kCFBooleanFalse)
#define ISN(v) (K((v), "NSNumber") && !ISB(v) && isfinite(D(v)))
#define LO(a, b) ((a) < (b) ? (a) : (b))
#define HI(a, b) ((a) > (b) ? (a) : (b))
#define CLP(v, a, b) LO(HI((v), (a)), (b))
#define M3(a, b, c) fmax(fmax(a, b), c)
#define PCK(v, t, d) (ISN(v) ? D(v) : isfinite(t) ? (t) : (d))
#define GI(c, k) (int)lround(D(G((c), k)))
#define SV(f, k, v) MV2(f, "setValue:forKey:", id, v, id, STR(k))
#define EF(e, n, f, a) ((e) && (n) ? (snprintf((e), (n), (f), (a)), 0) : 0)
#define MST(p) ((p) ? (struct mat_st *)((char *)(p) + soff) : 0)
#define IVR(v) object_getIvar((v), iiv)
#define MP(v)                                                  \
        ((v) && iiv && pcls && K((v), "NSVisualEffectView") && \
                         object_getClass(IVR(v)) == pcls ?     \
                 IVR(v) :                                      \
                 0)
#define CRN(s, x, y, a, b)                                      \
        ((s).w > 0 && (s).h > 0 ? (PRF){ x, y, (s).w, (s).h } : \
                                  (PRF){ a, b, 0, 0 })
#define SPD(m, h, t, e) \
        (!(gb & (m)) ? 0. : ((h) >= 0 ? (h) : d ? (int)(t) : (t)) + (e))
#define ST(i, d, a, b, c, e) \
        (o.tiles[i] = (struct mak4_panel_shadow_tile){ d, { a, b, c, e } })
#define SAX(a, w, b, v)                                                       \
        ((a) + (w) > (b) ? (se = fmin((a) + (w), (b) + (v)), ss = fmax(a, b), \
                            sh = (se - ss) / 2, (w) = se - sh - (a),          \
                            (v) = (b) + (v) - ss - sh, (b) = ss + sh) :       \
                           0)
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
	(void)d, (void)fl, (void)u, LK(), duuid_n = 0, duuid_gen++, UL();
}
static void
duuid_unreg(void)
{
	int r;
	LK(), r = duuid_reg, duuid_reg = 0, duuid_n = 0, duuid_gen++, UL();
	if (r)
		CGDisplayRemoveReconfigurationCallback(duuid_reconfig, NULL);
}
__attribute__((destructor)) static void
duuid_fini(void)
{
	duuid_unreg();
}
PCO
mak4_panel_lcore(PC c, PR s, int cl, int md, int dc, int *to)
{
	PCO g = { 0 };
	int lo = HI(20, md), th = CLP(c.thickness, lo, HI(lo, s.h / 2)),
	    off = c.align == 1 ? 0 : HI(0, c.offset), ms = HI(10, s.w - off),
	    mn = CLP(c.minLength > 0 ? c.minLength : s.w, 10, ms),
	    mx = CLP(c.maxLength > 0 ? c.maxLength : s.w, 10, ms),
	    m = HI(10, mn);
	double fl = CLP(c.floatingness, 0., 1.), ep = dc ? 0 : 1e-9,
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
	g.borders = 15u & ~(gp <= ep ? (c.location ? 2u : 1u) : 0u) &
	            ~((lx <= s.x + ep) * 4u |
	              (lx + g.frame.w >= s.x + s.w - ep) * 8u |
	              (ty <= s.y + ep) * 1u |
	              (ty + g.frame.h >= s.y + s.h - ep) * 2u);
	return to ? (*to = th) : 0, g;
}
struct mak4_panel_geometry
mak4_panel_layout(PC c, PR s, int cl, PI fx, int md)
{
	int th = 0, gp, sp;
	PCO f = mak4_panel_lcore(c, s, cl, md, 1, &th);
	gp = (int)f.frame.x, sp = HI(1, th - 22) / 2;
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
	PRF f = g.frame, w = g.window, tl, tr, br, bl, tp, rt, bt, lt;
	double pl = SPD(4, h.left, t[6].w, -f.x),
	       pt = SPD(1, h.top, t[0].h, -f.y),
	       pr = SPD(8, h.right, t[2].w, f.x + f.w - w.w),
	       pb = SPD(2, h.bottom, t[4].h, f.y + f.h - w.h), l = -pl,
	       u = -pt, r = w.w + pr, b = w.h + pb, ml, mt, mr, mb, se, ss, sh;
	int i;
	for (o.padding =
	             (PI){ lround(pl), lround(pt), lround(pr), lround(pb) },
	    i = 0;
	     i < 8; i++)
		if ((gb & sd[i]) == sd[i])
			s[i] = t[i];
	ml = M3(s[7].w, s[6].w, s[5].w), mt = M3(s[7].h, s[0].h, s[1].h);
	mr = M3(s[1].w, s[2].w, s[3].w), mb = M3(s[3].h, s[4].h, s[5].h);
	tl = CRN(s[7], l, u, l + ml, u + mt);
	tr = CRN(s[1], r - s[1].w, u, r - mr, u + mt);
	br = CRN(s[3], r - s[3].w, b - s[3].h, r - mr, b - mb);
	bl = CRN(s[5], l, b - s[5].h, l + ml, b - mb);
	SAX(tl.x, tl.w, tr.x, tr.w), SAX(bl.x, bl.w, br.x, br.w);
	SAX(tl.y, tl.h, bl.y, bl.h), SAX(tr.y, tr.h, br.y, br.h);
	tp = (PRF){ tl.x + tl.w, u, tr.x - tl.x - tl.w, s[0].h };
	rt = (PRF){ r - s[2].w, tr.y + tr.h, s[2].w, br.y - tr.y - tr.h };
	bt = (PRF){ bl.x + bl.w, b - s[4].h, br.x - bl.x - bl.w, s[4].h };
	lt = (PRF){ l, tl.y + tl.h, s[6].w, bl.y - tl.y - tl.h };
	SAX(lt.x, lt.w, rt.x, rt.w), SAX(tp.y, tp.h, bt.y, bt.h);
	ST(7, tl, 0, 0, tl.w, tl.h), ST(1, tr, s[1].w - tr.w, 0, tr.w, tr.h);
	ST(3, br, s[3].w - br.w, s[3].h - br.h, br.w, br.h);
	ST(5, bl, 0, s[5].h - bl.h, bl.w, bl.h), ST(0, tp, 0, 0, s[0].w, tp.h);
	ST(2, rt, s[2].w - rt.w, 0, rt.w, s[2].h);
	ST(4, bt, 0, s[4].h - bt.h, s[4].w, bt.h);
	return ST(6, lt, 0, 0, lt.w, s[6].h), o;
}
double
mak4_panel_motion_value(struct mak4_panel_motion m, double now)
{
	double t = CLP((now - m.started) / .2, 0., 1.), u = 1 - t;
	return m.from +
	       (m.target - m.from) *
	               (m.from > m.target ? t * t * t : 1 - u * u * u);
}
struct mak4_panel_appearance_state
mak4_panel_appearance_resolve(struct mak4_panel_appearance a)
{
	struct mak4_panel_appearance_state s = { 0 };
	int f = a.floating, c = a.screenCovered;
	if (a.mode >= 0 && a.mode <= 2)
		s.floatPanel = f && !c,
		s.floatingApplets = s.floatPanel || (a.floatingApplets && !f),
		s.opaque = s.opaqueApplets =
			a.compositing && (a.mode == 1 || (!a.mode && c));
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
	return o.m[18] = 1, o;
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
	             !(f = fopen(path, "r"))))
		return th.adaptiveTransparency = 1, th;
	while (fgets(ln, 512, f)) {
		if (ln[strcspn(ln, "\r\n")] = 0,
		    !*(p = trim(ln)) || *p == '#' || *p == ';')
			continue;
		if (*p == '[') {
			if ((e = strchr(p, ']')))
				*e = 0, snprintf(grp, 64, "%s", trim(p + 1));
			continue;
		}
		if (!(v = strchr(p, '=')))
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
	return fclose(f), th;
}
id
mak4_surface_read(id p, unsigned long opt)
{
	return mak4_json_decode(MS1("NSData", "dataWithContentsOfFile:", p),
	                        opt);
}
id
mak4_surface_configuration(id rt, unsigned long opt)
{
	CS v = getenv("MAK4_MENU_CONFIG");
	id p = rt ? STR(v ? v : "config/panel.json") : 0;
	if (!p)
		return 0;
	if (!MB(p, "isAbsolutePath"))
		p = MSG1(id, rt, "stringByAppendingPathComponent:", id, p);
	return mak4_surface_read(p, opt);
}
static int
prgb(id vals, double c[3])
{
	size_t i;
	id v;
	for (i = 0; K(vals, "NSArray") && mak4_count(vals) == 3 && i < 3; i++)
		if (!ISN((v = mak4_at(vals, i))) || (c[i] = D(v)) < 0 ||
		    c[i] > 1)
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
	static const CS vf[5] = {
		"ERROR: invalid %s.\n", "ERROR: invalid panel %s.\n",
		"ERROR: invalid %s.\n", "ERROR: %s must be a boolean.\n",
		("ERROR: %s was replaced by Plasma's panel options (location, "
		 "thickness, lengthMode, alignment, offset, minLength, "
		 "maxLength, floating).\n")
	};
	static const char vc[] =
		"location\0top\0bottom\0\0opacityMode\0adaptive\0opaque\0"
		"translucent\0\0lengthMode\0fill\0fit\0custom\0\0alignment\0"
		"left\0center\0right\0";
	static const char vr[] =
		"blurStrength\0is KWin's 0 to 15\0saturation\0is KWin's blur "
		"Saturation, 100 to 500\0noiseStrength\0is KWin's blur "
		"NoiseStrength, 0 to 14\0contrast\0\0intensity\0\0"
		"contrastSaturation\0\0";
	static const int vhi[6] = { 15, 500, 14, 10, 10, 10 };
	static char eb[192];
	id v;
	CS p, k, e;
	size_t i;
	int b;
	for (p = vg, i = 0; i < 5; i++, p++)
		for (; *p; p += strlen(p) + 1)
			if ((v = mak4_get_string(cfg, p)) &&
			    (i == 0 ? !K(v, "NSString") || !mak4_length(v) :
			     i == 1 ? !ISN(v) || D(v) < 0 :
			     i == 2 ? !K(v, "NSNumber") :
			     i == 3 ? !ISB(v) :
			              1))
				return snprintf(eb, 192, vf[i], p), eb;
	for (p = vc, i = 0; i < 4; i++, p++) {
		for (k = p, p += strlen(p) + 1,
		    b = (v = mak4_get_string(cfg, k)) != 0;
		     *p; p += strlen(p) + 1)
			b &= !IS(v, p);
		if (b)
			return snprintf(eb, 192, vf[0], k), eb;
	}
	for (p = vr, i = 0; i < 6; i++, p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    (v = mak4_get_string(cfg, p)) &&
		            (!ISN(v) || D(v) < (i == 1) * 100 ||
		             D(v) > vhi[i]))
			return snprintf(eb, 192, "ERROR: %s %s.\n", p,
			                *e ? e :
			                     "must be a number from 0 to 10"),
			       eb;
	return 0;
}
CS
mak4_surface_validate_owner(id cfg, int menu)
{
	CS e;
	id a, f;
	double m[4];
	if (!K(cfg, "NSDictionary"))
		return "ERROR: missing or invalid bar.json.\n";
	if (menu && (f = G(cfg, "font")) && !K(f, "NSString"))
		return "ERROR: invalid font.\n";
	if ((e = mak4_surface_validate(cfg)))
		return e;
	if ((a = G(cfg, "panelAssets")) &&
	    !PM(margins_err)(mak4_utf8(a),
	                     IS(G(cfg, "location"), "bottom") ? "bottom" :
	                                                        "top",
	                     m, 0, 0))
		return "ERROR: panel: unreadable panel assets.\n";
	return mak4_flag(G(cfg, "integrated")) ? 0 :
	       menu ? "ERROR: the Global Menu runs only in an integrated "
	              "panel.\n" :
	              "ERROR: status items are hosted only by an integrated "
	              "panel.\n";
}
struct mak4_blur
mak4_surface_blur(id cfg)
{
	struct mak4_blur b = { 15, 100, 5, { 0, 1, 1, 1 } };
	id a = G(cfg, "panelAssets"), v, vc = G(cfg, "contrast"),
	   vi = G(cfg, "intensity"), vs = G(cfg, "contrastSaturation"),
	   vsat = G(cfg, "saturation");
	struct mak4_panel_theme th =
		PM(theme_read)(K(a, "NSString") ? mak4_utf8(a) : 0);
	double c[3];
	int bgc = (v = G(cfg, "backgroundContrast")) ? mak4_flag(v) : 1,
	    dk = !prgb(G(cfg, "background"), c) ||
	         .2126 * c[0] + .7152 * c[1] + .0722 * c[2] < 127. / 255,
	    s0 = (v = G(cfg, "blurStrength")) ? (int)lround(D(v)) : 15;
	b.strength = th.blurBehind ? CLP(s0, 0, 15) : 0;
	b.noise = (v = G(cfg, "noiseStrength")) ?
	                  CLP((int)lround(D(v)), 0, 14) :
	                  5;
	if (ISN(vc) || ISN(vi) || ISN(vs) || (bgc && th.contrastEnabled))
		b.contrast = (CT){ 1, PCK(vc, th.contrast, dk ? .45 : .3),
		                   PCK(vi, th.intensity, dk ? .6 : 1.4),
		                   PCK(vs, th.saturation, 1.7) };
	else if (ISN(vsat))
		b.contrast = (CT){ 1, 1, 1, D(vsat) / 100 };
	return b.saturation = (int)lround(b.contrast.saturation * 100), b;
}
PC
mak4_surface_config(id cfg)
{
	PC c = { 0, 24, 0, 1, 0, 0, 0, 0, 1 };
	id l = G(cfg, "lengthMode"), a = G(cfg, "alignment"), v;
	c.location = IS(G(cfg, "location"), "bottom");
	c.length = IS(l, "fit") ? 1 : IS(l, "custom") ? 2 : 0;
	c.align = IS(a, "left") ? 0 : IS(a, "right") ? 2 : 1;
	c.offset = GI(cfg, "offset"), c.minLength = GI(cfg, "minLength");
	c.maxLength = GI(cfg, "maxLength"),
	c.floating = mak4_flag(G(cfg, "floating"));
	c.thickness = (v = G(cfg, "thickness")) ? (int)lround(D(v)) : 24;
	return c.floatingness = (v = G(cfg, "floatingness")) ? D(v) : 1, c;
}
struct mak4_surface
mak4_surface_lcfg(PC c, CGRect s, PI fx)
{
	int sw = lround(s.size.width);
	struct mak4_panel_geometry g = PM(layout)(
		c, (PR){ lround(s.origin.x), 0, sw, lround(s.size.height) },
		sw, fx, 0);
	CGRect w = R(g.window.x, CGRectGetMaxY(s) - g.window.y - g.window.h,
	             g.window.w, g.window.h),
	       f = R(w.origin.x + g.frame.x,
	             CGRectGetMaxY(w) - g.frame.y - g.frame.h, g.frame.w,
	             g.frame.h),
	       ct = R(w.origin.x + g.content.left,
	              w.origin.y + g.content.bottom,
	              w.size.width - g.content.left - g.content.right,
	              w.size.height - g.content.top - g.content.bottom);
	return (struct mak4_surface){ w, f, ct, g.borders, g.frame.h, g };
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
	id a = G(cfg, "panelAssets");
	double m[4] = { 0 };
	if (fs)
		c.floating = 0, c.floatingness = 0;
	else if (mak4_flag(G(cfg, "integrated")) && c.floating)
		c.floatingness = fl;
	if (K(a, "NSString") &&
	    PM(margins_err)(mak4_utf8(a), c.location ? "bottom" : "top", m, 0,
	                    0))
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
	c->bytes -= e->bytes, free((void *)e->key.directory), IF(e->image);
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
	e = &c->entries[c->count++], e->key = *k, e->key.directory = dir;
	return e->image = CGImageRetain(img), c->bytes += (e->bytes = by), 1;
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
	if (e && !__atomic_sub_fetch(&e->refs, 1, __ATOMIC_ACQ_REL))
		FA(close)(e->assets), free(e->dir), free(e);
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
	if (EF(err, sz, "%s", ""), !dir || !*dir || !side)
		return EF(err, sz,
		          !dir || !*dir ? "Missing panel directory" :
		                          "Unsupported panel location: %s",
		          loc ? loc : "(null)"),
		       (PA *)0;
	for (LK(), i = 0; i < acn; i++)
		if (ac[i]->side == side && !strcmp(ac[i]->dir, dir))
			return e = ac[i],
			       mak4_lru_promote(ac, sizeof(e), acn, i, &tmp),
			       __atomic_add_fetch(&e->refs, 1,
			                          __ATOMIC_RELAXED),
			       UL(), e;
	if (!(fa = FA(open_side)(dir, side, err, sz)))
		return UL(), (PA *)0;
	if (!(dup = strdup(dir)) || !(e = malloc(sizeof(*e))))
		return free(dup), FA(close)(fa),
		       EF(err, sz, "%s", "Out of memory"), UL(), (PA *)0;
	*e = (PA){ dup, side, fa, 2 };
	if (acn == 8)
		PM(assets_release)(ac[0]),
			mak4_lru_shift(ac, sizeof(e), acn--);
	return ac[acn++] = e, UL(), e;
}
CGImageRef
mak4_panel_render(CS dir, CS loc, unsigned b, double w, double h, double sc,
                  unsigned m, char *err, size_t sz)
{
	PA *a = PM(assets_retain)(dir, loc, err, sz);
	RK k;
	CGImageRef img, ex, res = 0;
	CFDataRef dt;
	CGDataProviderRef pv;
	CFMutableDataRef cp;
	const unsigned char *s0, *s;
	unsigned char *dst, val;
	size_t rw, rh, row, mid, l, r, cap, nw, nh, y, p, q;
	int sr = 1;
	if (!a)
		return 0;
	k = (RK){ dir, !strcmp(a->side, "south"), b & MAK4_BORDER_ALL, m, w, h,
	          sc };
	if (LK(), (img = mak4_raster_get(&imgs, &k)), UL(), img)
		return PM(assets_release)(a), img;
	img = (m ? FA(render_mask) : FA(render_borders))(
		a->assets, a->side, w, h, sc, k.borders, err, sz);
	if (PM(assets_release)(a), !img)
		return err && sz && !*err ?
		               (EF(err, sz, "%s", "Cannot render panel"),
		                (CGImageRef)0) :
		               0;
	if (m != 2 || !CGImageIsMask(img) || CG(BitsPerComponent) != 8 ||
	    CG(BitsPerPixel) != 8 || !(rw = CG(Width)) || !(rh = CG(Height)) ||
	    !(row = CG(BytesPerRow)) || rh > SIZE_MAX / row || rw > row ||
	    !(dt = CGDataProviderCopyData(CG(DataProvider))))
		goto put;
	if ((size_t)CFDataGetLength(dt) < rh * row)
		goto drop;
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
	nh = sr ? 1 : rh, nw = (l == 0 && r == rw - 1) ? 1 : 4;
	if (nw != 1) {
		for (cap = HI(l, rw - r - 1) + 1;
		     cap < rw / 2 && nw / 2 - 1 < cap && nw < rw / 2; nw *= 2)
			;
		if (cap >= rw / 2 || nw >= rw || nw / 2 - 1 < cap)
			nw = rw;
	}
	if ((nw == rw && nh == rh) || !(cp = CFDataCreateMutable(0, nw * nh)))
		goto drop;
	for (CFDataSetLength(cp, nw * nh), dst = CFDataGetMutableBytePtr(cp),
	                                   y = 0;
	     y < nh; y++)
		if (nw == 1)
			dst[y] = s0[y * row];
		else if (nw == rw)
			memcpy(dst + y * nw, s0 + y * row, nw);
		else
			cap = nw / 2 - 1,
			memcpy(dst + y * nw, s0 + y * row, cap + 2),
			memcpy(dst + y * nw + cap + 2, s0 + y * row + rw - cap,
			       cap);
	if (pv = CGDataProviderCreateWithCFData(cp), CFRelease(cp), pv)
		res = CGImageMaskCreate(nw, nh, 8, 8, nw, pv, CG(Decode),
		                        CG(ShouldInterpolate)),
		CGDataProviderRelease(pv);
drop:
	CFRelease(dt), res ? (IF(img), img = res) : 0;
put:
	if (LK(), (ex = mak4_raster_get(&imgs, &k)))
		return UL(), IF(img), ex;
	return mak4_raster_put(&imgs, &k, img, MAK4_RASTER_BUDGET,
	                       MAK4_RASTER_ENTRIES),
	       UL(), img;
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
	for (i = 0; o && i < 8; i++)
		IF(o->tiles[i]), o->tiles[i] = 0;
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
	           !(a = PM(assets_retain)(dir, "shadow", err, sz))))
		return 0;
	for (i = 0; i < 8; i++, np += strlen(np) + 1) {
		snprintf(key, 32, "shadow-%s", np);
		if (!(p = FA(find)(a->assets, key)) || !p->image)
			return EF(err, sz,
			          p ? "Unexpected solid shadow tile" :
			              "Missing panel piece: %s",
			          key),
			       PM(shadow_release)(o), PM(assets_release)(a), 0;
		o->tiles[i] = CGImageRetain(p->image), o->sizes[i][0] = p->w,
		o->sizes[i][1] = p->h;
	}
	if (!FA(margins)(a->assets, "shadow", &m))
		return EF(err, sz, "%s",
		          "Panel manifest has no shadow margins; re-export "
		          "assets"),
		       PM(shadow_release)(o), PM(assets_release)(a), 0;
	o->hints[0] = lround(m.left), o->hints[1] = lround(m.top),
	o->hints[2] = lround(m.right), o->hints[3] = lround(m.bottom);
	return PM(assets_release)(a), 1;
}
int
mak4_panel_margins_err(CS dir, CS loc, double out[4], char *err, size_t sz)
{
	PA *a = PM(assets_retain)(dir, loc, err, sz);
	struct mak4_frame_margins m;
	CS side;
	if (!a)
		return 0;
	if (side = a->side, !FA(margins)(a->assets, side, &m))
		return PM(assets_release)(a),
		       EF(err, sz,
		          "Panel manifest has no margins for %s; re-export "
		          "assets",
		          side);
	return PM(assets_release)(a), out[0] = m.left, out[1] = m.top,
	                              out[2] = m.right, out[3] = m.bottom, 1;
}
void
mak4_panel_cache_clear(void)
{
	size_t i;
	for (LK(), mak4_raster_clear(&imgs), i = 0; i < acn; i++)
		PM(assets_release)(ac[i]), ac[i] = 0;
	acn = 0, UL(), duuid_unreg();
}
void
mak4_panel_cache_usage(size_t *b, size_t *e)
{
	LK(), *b = imgs.bytes, *e = imgs.count, UL();
}
static id
mat_filters(double sig, CT c)
{
	id res = MC("NSMutableArray", "new"), f;
	struct mak4_color_matrix m;
	if (sig > 0) {
		if (!(f = MS1("CAFilter",
		              "filterWithType:", STR("gaussianBlur"))))
			return mak4_rel(res), (id)0;
		MV1(f, "setName:", id, STR("mak4.panel.kawase")),
			SV(f, "inputRadius", mak4_number(sig)),
			SV(f, "inputNormalizeEdges", mak4_boolean(1)),
			mak4_add(res, f);
	}
	if (!PM(contrast_is_identity)(c)) {
		if (!(f = MS1("CAFilter",
		              "filterWithType:", STR("colorMatrix"))))
			return mak4_rel(res), (id)0;
		m = PM(contrast_matrix)(c.contrast, c.intensity, c.saturation);
		SV(f, "inputColorMatrix",
		   MSG1(id, CLS("NSValue"), "valueWithCAColorMatrix:",
		        struct mak4_color_matrix, m)),
			mak4_add(res, f);
	}
	return res;
}
static int
place_bd(id lyr, id view, struct mat_st *m, CGRect f, int sm)
{
	id mk;
	if (!lyr && view && !(lyr = MID(view, "layer")))
		MV1(view, "setWantsLayer:", BOOL, YES),
			lyr = MID(view, "layer");
	if (!lyr || !m || !m->bd)
		return 0;
	f = mak4_empty_rect(f) ? mak4_bounds(lyr) : f, mak4_setframe(m->bd, f);
	MID(m->bd, "superlayer") != lyr ? MV1(lyr, "addSublayer:", id, m->bd) :
					  (void)0;
	return sm && (mk = MID(m->bd, "mask")) ? mak4_setframe(mk, f) :
	                                         (void)0,
	       1;
}
static void
mat_upd(id self, SEL cmd, id lyr, struct mat_par p)
{
	(void)cmd, (void)p,
		lyr ? place_bd(lyr, 0, MST(self), mak4_bounds(lyr), 1) : 0;
}
static void
mat_chg(id self, SEL cmd, BOOL d)
{
	id lyr = MID(MID(self, "visualEffectView"), "layer");
	(void)cmd, (void)d,
		lyr ? place_bd(lyr, 0, MST(self), mak4_bounds(lyr), 1) : 0;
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
	static const struct mak4_method_spec ms[2] = {
		{ (IMP)mat_upd, "v56@0:8@16{?=qqdb1b1b1b1b1b1b1b1}24|"
		                "updateLayer:withParameters:" },
		{ (IMP)mat_chg,
		  "v20@0:8B16|reactToMaterialChangeDiscardingLayers:" },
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
	id o, bd, grp, flt;
	int i;
	if (!view)
		return 0;
	if (!pcls) {
		cl[0] = objc_getClass("NSVisualEffectView"),
		cl[1] = objc_getClass("NSVisualEffectViewCoreUIImpl"),
		cl[2] = objc_getClass("CABackdropLayer");
		if (!mak4_bind_ivars(cl, &ivd, 1))
			return 0;
		for (i = 0; i < 5; i++, p = e + strlen(e) + 1) {
			e = p + strlen(p) + 1;
			m = class_getInstanceMethod(cl[ci[i] - '0'],
			                            sel_registerName(p));
			if (!m || strcmp(method_getTypeEncoding(m), e) ||
			    (ui[i] != '0' &&
			     !mak4_symbol_uuid(
				     (void *)method_getImplementation(m),
				     (const uint8_t *)&uu[(ui[i] - '1') * 2])))
				return 0;
		}
		snprintf(nm, 64, "MAK4PanelMaterial2_%lx",
		         (unsigned long)(uintptr_t)&pcls);
		if (!(pcls = mak4_define_class_spec(
			      "NSVisualEffectViewCoreUIImpl", nm,
			      sizeof(struct mat_st), ms, 2, &soff)))
			return 0;
	}
	if (!K(view, "NSVisualEffectView") || MP(view) || IVR(view))
		return MP(view) != 0;
	if (!(o = MID((id)pcls, "new")))
		return 0;
	if (!(bd = MC("CABackdropLayer", "layer")) ||
	    !(grp = MC("NSVisualEffectView",
	               "_behindWindowBackdropGroupName")) ||
	    !(flt = mat_filters(0, idc)))
		return mak4_rel(o), 0;
	MV1(bd, "setName:", id, STR("mak4.panel.backdrop"));
	MV1(bd, "setGroupName:", id, grp);
	MV1(bd, "setGroupNamespace:", id, STR("hostingNamespacedContext"));
	MV1(bd, "setFilters:", id, flt), mak4_rel(flt);
	MV1(bd, "setWindowServerAware:", BOOL, YES);
	MV1(bd, "setScale:", double, 1), MV1(bd, "setMarginWidth:", double, 0);
	mak4_setassoc(o, &bd_key, bd), *MST(o) = (struct mat_st){ bd, 0, idc };
	MV1(o, "setVisualEffectView:", id, view), object_setIvar(view, iiv, o);
	return mak4_rel(o), 1;
}
int
mak4_panel_material_configure(id view, int str, CT c, CGImageRef img,
                              CGSize sz, CGFloat sc)
{
	id o = MP(view), flt, mk;
	struct mat_st *m;
	CT t;
	CGRect fr = R(0, 0, sz.width, sz.height), ctr = R(0, 0, 1, 1);
	double w;
	if (!o)
		return 0;
	m = MST(o), t = m->ct;
	if (m->str != str ||
	    !((PM(contrast_is_identity)(t) && PM(contrast_is_identity)(c)) ||
	      (t.enabled == c.enabled && t.contrast == c.contrast &&
	       t.intensity == c.intensity && t.saturation == c.saturation))) {
		if (!(flt = mat_filters(PM(blur_sigma)(str), c)))
			return 0;
		MV1(m->bd, "setFilters:", id, flt), mak4_rel(flt),
			m->str = str, m->ct = c;
	}
	if (!img)
		return MV1(m->bd, "setMask:", id, 0),
		       place_bd(0, view, m, fr, 0), 1;
	if (!isfinite(sc) || sc <= 0 || sz.width <= 0 || sz.height <= 0)
		return 0;
	if (!(mk = MID(m->bd, "mask"))) {
		if (!(mk = MC("CALayer", "layer")))
			return 0;
		MV1(m->bd, "setMask:", id, mk);
	}
	if ((w = CG(Width)) < lround(sz.width * sc) && w > 2)
		ctr = R(((w - 2) / 2) / w, 0, 2 / w, 1);
	if (MID(mk, "contents") != (id)img)
		MV1(mk, "setContents:", CGImageRef, img);
	if (MSG(CGFloat, mk, "contentsScale") != sc)
		MV1(mk, "setContentsScale:", CGFloat, sc);
	if (!CGRectEqualToRect(MRECT(mk, "contentsCenter"), ctr))
		MV1(mk, "setContentsCenter:", CGRect, ctr);
	return mak4_setframe(mk, fr), place_bd(0, view, m, fr, 0), 1;
}
int
mak4_panel_material_resize(id view, CGSize sz)
{
	id o = MP(view);
	return o && isfinite(sz.width) && isfinite(sz.height) &&
	       sz.width > 0 && sz.height > 0 &&
	       place_bd(0, view, MST(o), R(0, 0, sz.width, sz.height), 1);
}
int
mak4_panel_material_owned(id view)
{
	return MP(view) != 0;
}
void
mak4_panel_material_set_enabled(id view, int enabled)
{
	id o = MP(view);
	BOOL en = enabled != 0;
	if (!o)
		return;
	mak4_tx_begin();
	if (MB(MST(o)->bd, "isEnabled") != en)
		MV1(MST(o)->bd, "setEnabled:", BOOL, en);
	if (MB(view, "isHidden") != (BOOL)!en)
		MV1(view, "setHidden:", BOOL, (BOOL)!en);
	mak4_tx_commit();
}
void
mak4_panel_material_set_scale(id view, double sc)
{
	id o = MP(view);
	if (!o || !isfinite(sc) || sc <= 0)
		return;
	if (fabs(MSG(double, MST(o)->bd, "scale") - sc) > 1e-6)
		MV1(MST(o)->bd, "setScale:", double, sc);
}
void
mak4_panel_material_refresh(id root)
{
	id o, ch;
	size_t i, n;
	if ((o = MP(root)))
		return MSG(BOOL, MST(o)->bd, "isEnabled") ?
		               MV(MST(o)->bd, "setNeedsDisplay") :
		               (void)0;
	for (ch = root ? MID(root, "subviews") : 0, i = 0, n = mak4_count(ch);
	     i < n; i++)
		mak4_panel_material_refresh(mak4_at(ch, i));
}
#define SPT struct mak4_space_target
#define DV CFDictionaryGetValue
#define SPK sel_registerName("mak4OwnedMenuSpace")
#define ID64(d) ((d) ? mak4_u64v(G((d), "id64")) : 0)
#define A1(v) (CFArrayRef) MS1("NSArray", "arrayWithObject:", mak4_integer(v))
#define CFN(d, k) (K((v = (id)DV((d), (k))), "NSNumber") ? D(v) : 0.)
typedef void (*FMv)(uint32_t, CFArrayRef, CFArrayRef);
typedef void (*FTg)(CFTypeRef, uint32_t, const uint64_t *, int32_t, int32_t);
extern CFUUIDRef CGDisplayCreateUUIDFromDisplayID(uint32_t);
static void *
sl(int i)
{
	static void *S[7];
	static const char *N[7] = {
		"SLSGetDisplayMenubarHeight", "SLSCopyManagedDisplaySpaces",
		"SLSAddWindowsToSpaces",      "SLSRemoveWindowsFromSpaces",
		"SLSTransactionCreate",       "SLSTransactionSetWindowTags",
		"SLSTransactionCommit"
	};
	return S[i] ? S[i] : (S[i] = mak4_skylight_sym(N[i]));
}
uint64_t
mak4_sc(int k, uintptr_t a, const char *n)
{
	static const char *ss[4] = { "isDisplayFullScreen:",
	                             "activeSpaceOnDisplay:", 0,
	                             "visibleFullScreenSpaceOnScreen:" },
			  *se[4] = { "B20@0:8I16", "Q24@0:8^I16", "Q16@0:8",
			             "@24@0:8@16" };
	id c;
	SEL s;
	Method m;
	if (k == 3)
		return MSG(
			unsigned,
			G(MID((id)a, "deviceDescription"), "NSScreenNumber"),
			"unsignedIntValue");
	c = k == 2 ? (id)mak4_sc(4, a, 0) :
	             CLS(k == 4 ? "_NSFullScreenSpace" : "NSMenuUtils");
	s = sel_registerName(k == 2 ? n : ss[k - (k == 4)]);
	m = !c     ? 0 :
	    k != 2 ? class_getClassMethod((Class)c, s) :
	             class_getInstanceMethod(object_getClass(c), s);
	if (!m || strcmp(method_getTypeEncoding(m), se[k - (k == 4)]))
		return 0;
	if (!k)
		return (uint64_t)((BOOL (*)(id, SEL, uint32_t))objc_msgSend)(
			c, s, (uint32_t)a);
	if (k == 2)
		return ((uint64_t (*)(id, SEL))objc_msgSend)(c, s);
	return ((uint64_t (*)(id, SEL, uintptr_t))objc_msgSend)(c, s, a);
}
static const char *
disp_uuid(uint32_t d, char buf[64])
{
	CFUUIDRef u;
	CFStringRef s;
	size_t i;
	uint64_t gen;
	int reg = 0;
	for (LK(), i = 0; i < duuid_n; i++)
		if (duuid[i].id == d)
			return memcpy(buf, duuid[i].uuid, 64), UL(), buf;
	reg = !duuid_reg, duuid_reg = 1, gen = duuid_gen, UL();
	if (reg)
		CGDisplayRegisterReconfigurationCallback(duuid_reconfig, NULL);
	if (!(u = CGDisplayCreateUUIDFromDisplayID(d)))
		return NULL;
	s = CFUUIDCreateString(0, u), CFRelease(u);
	if (!s || !CFStringGetCString(s, buf, 64, kCFStringEncodingUTF8))
		return mak4_rel((id)s), (const char *)0;
	CFRelease(s), LK();
	if (duuid_gen == gen && duuid_n < 16) {
		for (i = 0; i < duuid_n && duuid[i].id != d; i++)
			;
		duuid[i].id = d, memcpy(duuid[i].uuid, buf, 64),
		duuid_n += i == duuid_n;
	}
	return UL(), buf;
}
static id
dentry(id ds, uint32_t d)
{
	char ub[64];
	const char *u = disp_uuid(d, ub);
	id e, en;
	unsigned long i, n = u ? mak4_count(ds) : 0;
	for (i = 0; i < n; i++)
		if (K((e = mak4_at(ds, i)), "NSDictionary") &&
		    K((en = G(e, "Display Identifier")), "NSString") &&
		    (!strcmp(mak4_utf8(en), u) ||
		     (n == 1 && !strcmp(mak4_utf8(en), "Main"))))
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
	return K(r, "NSArray") ? r : 0;
}
size_t
mak4_space_targets(id topo, SPT *out, size_t cap)
{
	id scrs = mak4_screens(), sc, sps, sp, w;
	size_t i, k, ns = mak4_count(scrs), n = 0;
	uint32_t d;
	uint64_t par, o;
	int ty;
	for (topo = topo ? topo : mak4_native_managed_displays(), i = 0;
	     i < ns; i++)
		for (d = mak4_screen_display((sc = mak4_at(scrs, i))),
		    sps = G(dentry(topo, d), "Spaces"), k = 0;
		     k < mak4_count(sps); k++) {
			sp = mak4_at(sps, k),
			ty = (int)mak4_int(G(sp, "type")), par = o = ID64(sp);
			if (ty == 4 &&
			    mak4_int(G((w = G(sp, "WallSpace")), "type")) == 6)
				o = ID64(w);
			else if (ty)
				continue;
			if (par && o && n++ < cap)
				out[n - 1] = (SPT){ sc, mak4_frame(sc), d, par,
				                    o,  ty == 4 };
		}
	return n;
}
int
mak4_space_current(const SPT *t, id tp)
{
	id c;
	if (!t->space)
		return 1;
	c = G(dentry(tp ? tp : mak4_native_managed_displays(), t->display),
	      "Current Space");
	return K(c, "NSDictionary") && ID64(c) == t->parent;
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
	CFArrayRef ar = (CFArrayRef)mak4_assoc(w, SPK);
	CFDataRef d;
	if (ar && CFGetTypeID(ar) == CFArrayGetTypeID() &&
	    CFArrayGetCount(ar) == 2 &&
	    (d = (CFDataRef)CFArrayGetValueAtIndex(ar, 0)) &&
	    CFGetTypeID(d) == CFDataGetTypeID() &&
	    (size_t)CFDataGetLength(d) == sizeof(*t))
		memcpy(t, CFDataGetBytePtr(d), sizeof(*t)),
			t->screen = (id)CFArrayGetValueAtIndex(ar, 1);
	else
		memset(t, 0, sizeof(*t));
}
int
mak4_space_bind(id w, const SPT *t)
{
	SPT p, sv;
	const void *dt, *ws, *tx, *vals[2], *ar;
	uint32_t c;
	uint64_t tag = (uint64_t)1 << 63, sp;
	long wid;
	int i;
	if (!w || !t->screen || !t->space ||
	    !(c = (uint32_t)mak4_skylight_conn()))
		return 0;
	for (i = 2; i < 7; i++)
		if (!sl(i))
			return 0;
	mak4_space_binding(w, &p);
	if (p.space != t->space || p.display != t->display) {
		CFArrayRef cur;
		CFIndex ci, cn;
		CFTypeRef v;
		MV1(w, "orderOut:", id, 0),
			MV1(w, "setCollectionBehavior:", unsigned long,
			    0x50UL);
		ws = A1((wid = mak4_winnum(w))),
		((FMv)sl(2))(c, ws, A1((long)t->space));
		if (wid > 0 && (cur = mak4_window_spaces((uint32_t)wid))) {
			for (ci = 0, cn = CFArrayGetCount(cur); ci < cn; ci++)
				if ((v = CFArrayGetValueAtIndex(cur, ci)) &&
				    CFGetTypeID(v) == CFNumberGetTypeID() &&
				    (sp = 0,
				     CFNumberGetValue(v, kCFNumberSInt64Type,
				                      &sp)) &&
				    sp && sp != t->space)
					((FMv)sl(3))(c, ws, A1((long)sp));
			CFRelease(cur);
		} else if (p.space && p.space != t->space)
			((FMv)sl(3))(c, ws, A1((long)p.space));
		if (wid > 0 && (tx = ((CFTypeRef (*)(uint32_t))sl(4))(c)))
			((FTg)sl(5))(tx, (uint32_t)wid, &tag, 64, 0),
				((uint32_t (*)(CFTypeRef, int32_t))sl(6))(tx,
				                                          1),
				CFRelease(tx);
	} else if (p.screen == t->screen && p.parent == t->parent &&
	           p.fullscreen == t->fullscreen)
		return 1;
	sv = *t, sv.screen = 0, sv.frame = CGRectZero;
	vals[0] = dt = CFDataCreate(0, (const UInt8 *)&sv, sizeof(sv)),
	vals[1] = t->screen;
	ar = dt ? CFArrayCreate(0, vals, 2, &kCFTypeArrayCallBacks) : 0;
	mak4_rel((id)dt);
	return ar ? (mak4_setassoc(w, SPK, (id)ar), CFRelease(ar), 1) : 0;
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
	CFTypeRef m = c ? DV(c, CFSTR("opacityMode")) : 0;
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
	return mak4_rel((id)i), w;
}
int
mak4_coverage_owner_eligible(pid_t p)
{
	static const char ra[] = "runningApplicationWithProcessIdentifier:";
	id a = p > 0 && p != getpid() ?
	               MSG1(id, CLS("NSRunningApplication"), ra, pid_t, p) :
	               0;
	return a && !ML(a, "activationPolicy") && !MB(a, "isHidden");
}
int
mak4_window_covers(CFDictionaryRef f, CGRect r, double ph)
{
	CFDictionaryRef d;
	CGRect b;
	id v;
	if (!f || mak4_empty_rect(r) || trunc(CFN(f, kCGWindowLayer)) != 0 ||
	    CFN(f, kCGWindowAlpha) <= 0 || !(d = DV(f, kCGWindowBounds)) ||
	    CFGetTypeID(d) != CFDictionaryGetTypeID() ||
	    !CGRectMakeWithDictionaryRepresentation(d, &b) ||
	    mak4_empty_rect(b))
		return 0;
	return b.origin.y = ph - b.origin.y - b.size.height,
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
