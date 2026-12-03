/* buttons-export OUTDIR [COLORS [DARK_COLORS]]: Oxygen window buttons. */
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../image.h"
#include "../kde-core.h"
#include "../util.h"
#include "metrics.h"
#define Q struct rgba
#define R(r, g, b, a) ((Q){ (r), (g), (b), (a) })
#define LM(c)                                          \
        (pow(fmin(1, fmax(0, ((c).r))), 2.2) * YC[0] + \
         pow(fmin(1, fmax(0, ((c).g))), 2.2) * YC[1] + \
         pow(fmin(1, fmax(0, ((c).b))), 2.2) * YC[2])
#define CRY(a, b) (fmax(a, b) + .05) / (fmin(a, b) + .05)
#define MX(x, y) \
        (fmin(1, fmax(0, ((x) * a0 + ((y) * b0 - (x) * a0) * t))) / al)
#define CG(f, ...) CGContext##f(__VA_ARGS__)
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define DIE(c, ...) I((c), die(__VA_ARGS__))
struct rgba {
	double r, g, b, a;
};
struct sc {
	Q c[6];
	double k, v[2][3];
	int m[2][3], on[2];
};
char *argv0 = "buttons-export";
static const double YC[3] = { 0.2126, 0.7152, 0.0722 };
static Q
hcy(Q in, double ky, double dy, double kc)
{
	static const char pm[19] = "\0\1\2\1\0\2\1\2\0\2\1\0\2\0\1\0\2\1";
	double r = pow(fmin(1, fmax(0, in.r)), 2.2),
	       g = pow(fmin(1, fmax(0, in.g)), 2.2),
	       b = pow(fmin(1, fmax(0, in.b)), 2.2);
	double p = fmax(fmax(r, g), b), n = fmin(fmin(r, g), b);
	double d = 6 * (p - n), y0 = r * YC[0] + g * YC[1] + b * YC[2];
	double ch = r == g && g == b ?
	                    0 :
	                    fmax((y0 - n) / y0, (p - y0) / (1 - y0));
	double c = fmin(1, fmax(0, (ch * kc))),
	       y = fmin(1, fmax(0, (y0 * ky + dy))), h0 = 0, rem, hs, th, tm;
	double t[3], o[3] = { 0 };
	int s, i;
	const char *q;
	h0 = n == p ? 0 :
	     r == p ? (g - b) / d :
	     g == p ? (b - r) / d + 1. / 3 :
	              (r - g) / d + 2. / 3;
	rem = fmod(h0, 1);
	hs = (rem < 0 ? 1 + rem : rem > 0 ? rem : 0) * 6;
	s = hs < 0 ? 0 : hs > 5 ? 5 : (int)hs, q = pm + s * 3;
	th = (s & 1) ? s + 1 - hs : hs - s;
	tm = YC[(int)q[0]] + YC[(int)q[1]] * th;
	t[0] = tm >= y ? y + y * c * (1 - tm) / tm : y + (1 - y) * c;
	t[1] = y +
	       (tm >= y ? y : 1 - y) * c * (th - tm) / (tm >= y ? tm : 1 - tm);
	t[2] = tm >= y ? y - y * c : y - (1 - y) * c * tm / (1 - tm);
	for (i = 0; i < 3; i++)
		o[(int)q[i]] = pow(fmin(1, fmax(0, t[i])), 1. / 2.2);
	return R(o[0], o[1], o[2], in.a);
}
static Q
mix(Q a, Q b, double t)
{
	double a0 = a.a, b0 = b.a, al = a0 + (b0 - a0) * t;
	return t <= 0 || isnan(t) ? a :
	       t >= 1             ? b :
	       al <= 0 ? R(0, 0, 0, 0) :
	                 R(MX(a.r, b.r), MX(a.g, b.g), MX(a.b, b.b), al);
}
static Q
shade(Q c, int r, double k)
{
	static const double t[12] = { .05,  .01,  .03, .95, .2,  .6,
	                              -.04, -.04, -.1, -.4, -.4, -.9 };
	double y = LM(c), da;
	int hi = (y > .93) * 6;
	k = fmin(1, fmax(-1, k));
	if (y < .006 || y > .93)
		return hcy(c, 1, t[r + hi] + t[r + 3 + hi] * k, 1);
	if (!r)
		return hcy(c, 1, (.05 + y * .55) * (.25 + k * .75), 1);
	da = -y * (.55 + k * .35);
	return r == 1 ? hcy(c, 1, (.35 + .15 * y) * da, 1) :
	                hcy(hcy(c, 1, da, 1), 1 - (.5 + .3 * y), 0, 1);
}
static Q
fx(const struct sc *s, int j, Q c, Q bg, int fg)
{
	const int *m = s->m[j];
	const double *v = s->v[j];
	double by, lo, hi, a, tg;
	Q r;
	int i;
	if (!s->on[j])
		return c;
	if (fg && m[2] == 1)
		c = mix(c, bg, v[2]);
	else if (fg && m[2] == 2 && v[2] >= 1)
		c = bg;
	else if (fg && m[2] == 2 && v[2] > 0 && !isnan(v[2])) {
		by = LM(c);
		lo = 0;
		hi = 1;
		r = c;
		tg = 1 + (CRY(by, LM(bg)) + 1) * v[2] * v[2] * v[2];
		for (i = 0; i < 12; i++) {
			a = .5 * (lo + hi);
			r = hcy(mix(c, bg, pow(a, .3)), a, by * (1 - a), 1);
			*(CRY(LM(c), LM(r)) > tg ? &hi : &lo) = a;
		}
		c = r;
	}
	c = m[0] == 2 ? hcy(c, 1 - v[0], 0, 1) : c;
	return m[1] == 1 ? hcy(c, 1, 0, 1 - v[1]) : c;
}
struct sc_walk {
	struct sc *o;
	int c_seen[8], k_seen, on_seen[2], fx_seen[2][6];
	Q c_val[8];
};
static int
load_sc_cb(const char *g, const char *k, const char *v, void *raw)
{
	static const char *const cg[4] = { "Colors:Window", "Colors:Button",
	                                   "Colors:Selection", "Colors:View" };
	static const char *const ck[4] = { "BackgroundNormal",
	                                   "ForegroundNormal",
	                                   "DecorationHover",
	                                   "ForegroundNegative" };
	static const char ci[25] =
		"\0\0\0\1\0\1\0\1\2\1\1\3\2\0\4\0\2\4\3\2\4\0\3\5";
	static const char *const fg[2] = { "ColorEffects:Inactive",
	                                   "ColorEffects:Disabled" };
	static const char *const ek[6] = {
		"IntensityEffect", "ColorEffect", "ContrastEffect",
		"IntensityAmount", "ColorAmount", "ContrastAmount"
	};
	struct sc_walk *w = raw;
	struct kde_rgb c;
	int i, j;

	for (i = 0; i < 8; i++) {
		if (!strcmp(g, cg[(int)ci[i * 3]]) &&
		    !strcmp(k, ck[(int)ci[i * 3 + 1]])) {
			if (!w->c_seen[i]) {
				w->c_seen[i] = 1;
				if (kde_parse_color(v, &c)) {
					w->c_val[i] = R(c.r / 255., c.g / 255.,
					                c.b / 255., 1);
					w->c_seen[i] = 2;
				}
			}
			return 0;
		}
	}
	if (!strcmp(g, "KDE") && !strcmp(k, "contrast")) {
		if (!w->k_seen) {
			w->k_seen = 1;
			w->o->k = fmin(1, fmax(0, (strtod(v, 0) / 10)));
		}
		return 0;
	}
	for (j = 0; j < 2; j++) {
		if (strcmp(g, fg[j]))
			continue;
		if (!strcmp(k, "Enable")) {
			if (!w->on_seen[j]) {
				w->on_seen[j] = 1;
				w->o->on[j] = !strcasecmp(v, "true") ||
				              !strcmp(v, "1");
			}
			return 0;
		}
		for (i = 0; i < 6; i++) {
			if (strcmp(k, ek[i]))
				continue;
			if (!w->fx_seen[j][i]) {
				w->fx_seen[j][i] = 1;
				if (i < 3)
					w->o->m[j][i] = atoi(v);
				else
					w->o->v[j][i - 3] = strtod(v, 0);
			}
			return 0;
		}
	}
	return 0;
}
static int
load_sc(const char *pa, struct sc *o, int dk)
{
	static const unsigned char rgb[36] = {
		214, 210, 208, 223, 220, 217, 34,  31,  30,  34,  31, 30,
		110, 214, 255, 191, 3,   3,   38,  36,  35,  57,  53, 50,
		255, 232, 223, 255, 234, 225, 255, 229, 208, 191, 3,  3
	};
	static const char dst[8] = { 0, 1, 2, 3, 4, 4, 4, 5 };
	static const struct sc dft = { { { 0 } },
	                               .7,
	                               { { 0, -.9, .25 }, { .1, 0, .65 } },
	                               { { 0, 1, 2 }, { 2, 0, 1 } },
	                               { 1, 1 } };
	const unsigned char *q = rgb + dk * 18;
	char *tx = pa ? read_text(pa) : 0;
	struct sc_walk w;
	int i;
	if (pa && !tx)
		return 0;
	for (*o = dft, i = 0; i < 6; i++)
		o->c[i] = R(q[i * 3] / 255., q[i * 3 + 1] / 255.,
		            q[i * 3 + 2] / 255., 1);
	if (!tx)
		return 1;
	memset(&w, 0, sizeof(w));
	w.o = o;
	kde_ini_walk(tx, load_sc_cb, &w);
	for (i = 0; i < 8; i++)
		if (w.c_seen[i] == 2)
			o->c[(int)dst[i]] = w.c_val[i];
	free(tx);
	return 1;
}
static void
dgrad(CGContextRef cx, CGColorSpaceRef cs, const Q *co, const CGFloat *lc,
      size_t n, int rad, double y0, double r0, double r1)
{
	CGFloat cp[36];
	CGGradientRef g;
	size_t i;
	for (i = 0; i < n; i++) {
		cp[i * 4] = co[i].r;
		cp[i * 4 + 1] = co[i].g;
		cp[i * 4 + 2] = co[i].b;
		cp[i * 4 + 3] = co[i].a;
	}
	g = CGGradientCreateWithColorComponents(cs, cp, lc, n);
	if (rad) {
		CG(SaveGState, cx);
		CG(AddEllipseInRect, cx, CGRectMake(0, 0, 21, 21));
		CG(Clip, cx);
		CG(DrawRadialGradient, cx, g, CGPointMake(10.5, y0), r0,
		   CGPointMake(10.5, y0), r1, 3);
		CG(RestoreGState, cx);
	} else
		CG(DrawLinearGradient, cx, g, CGPointMake(0, r0),
		   CGPointMake(0, r1), 3);
	CGGradientRelease(g);
}
static void
render(CGColorSpaceRef cs, CGContextRef sl, CGContextRef cx, int k, int st,
       int sc, const struct sc *s, const char *out)
{
	static const CGPoint pts[16] = {
		{ 7.5, 7.5 },  { 13.5, 13.5 }, { 13.5, 7.5 },  { 7.5, 13.5 },
		{ 7.5, 9.5 },  { 10.5, 12.5 }, { 10.5, 12.5 }, { 13.5, 9.5 },
		{ 7.5, 11.5 }, { 10.5, 8.5 },  { 10.5, 8.5 },  { 13.5, 11.5 },
		{ 10.5, 7.5 }, { 13.5, 10.5 }, { 10.5, 13.5 }, { 7.5, 10.5 }
	};
	Q ab = s->c[k != 0], at = s->c[2 + (k != 0)], bs = ab, col = at;
	Q gl = { 0 }, lt, dk, sh, c9[9], lc[2], it, ic;
	CGFloat ls[9], ll[2] = { 0, 1 }, cp[4];
	int sz = MKD_BUTTON_LOGICAL_SIZE, ssz = 21 * sz / 22;
	int px = sz * sc, spx = ssz * sc, i, dk_hi;
	double off = .5 * (sz - ssz), kk = s->k, tg, lo, hi, a, r, ybs;
	long ox = lround(off * sc);
	CGImageRef si, oi;
	CGColorRef cc;
	if (st == 1) {
		it = fx(s, 0, at, ab, 1);
		tg = fmax(CRY(LM(ab), LM(mix(ab, at, .4))), 2.5);
		bs = fx(s, 0, ab, ab, 0);
		col = it;
		lo = 0;
		hi = 1;
		for (i = 0; CRY(LM(bs), LM(it)) >= tg && i < 16; i++) {
			a = .5 * (lo + hi);
			col = mix(bs, it, a);
			if (fabs((r = CRY(LM(bs), LM(col))) - tg) < .01)
				break;
			*(r > tg ? &hi : &lo) = a;
		}
	} else if (st == 4) {
		bs = fx(s, 1, ab, ab, 0);
		col = fx(s, 1, at, ab, 1);
	}
	I(st == 2 || st == 3, col = gl = s->c[k ? 4 : 5]);
	CG(ClearRect, sl, CGRectMake(0, 0, spx, spx));
	CG(SaveGState, sl);
	CG(TranslateCTM, sl, 0, spx);
	CG(ScaleCTM, sl, spx / 21., -spx / 21.);
	ybs = LM(bs);
	lt = LM(shade(bs, 0, .5)) < ybs ? bs : shade(bs, 0, kk);
	dk_hi = LM(shade(bs, 1, .5)) > ybs;
	dk = dk_hi ? mix(lt, bs, .3 + .7 * kk) : shade(bs, 1, kk);
	sh = mix(R(0, 0, 0, 1), bs, bs.a);
	I(!dk_hi, sh = shade(sh, 2, kk));
	sh.a = bs.a;
	CG(SaveGState, sl);
	CG(TranslateCTM, sl, 0, -1.4);
	for (i = 0; i < 8; i++) {
		ls[i] = i * .125;
		c9[i] = R(sh.r, sh.g, sh.b,
		          sh.a * (cos(3.14159265358979323846 * i * .125) + 1) *
		                  .45);
	}
	ls[8] = 1;
	c9[8] = R(sh.r, sh.g, sh.b, 0);
	dgrad(sl, cs, c9, ls, 9, 1, 11.3, 5.5, 9.5);
	if (gl.a > 0) {
		for (i = 0; i < 8; i++) {
			ls[i] = i / 8.;
			c9[i] = R(gl.r, gl.g, gl.b, gl.a * (1 - sqrt(i / 8.)));
		}
		dgrad(sl, cs, c9, ls, 8, 1, 10.5, 7.9, 10);
		CG(SaveGState, sl);
		CG(SetBlendMode, sl, kCGBlendModeDestinationOut);
		CG(SetRGBFillColor, sl, 0, 0, 0, 1);
		CG(FillEllipseInRect, sl, CGRectMake(3.5, 3.5, 13.5, 13.5));
		CG(RestoreGState, sl);
	}
	CG(RestoreGState, sl), CG(ScaleCTM, sl, 21. / 18, 21. / 18),
		CG(TranslateCTM, sl, 0, .5 - .668), CG(SaveGState, sl),
		CG(AddEllipseInRect, sl,
		   CGRectMake(.5 * (18 - 12.33), 1.665, 12.33, 12.33)),
		CG(Clip, sl),
		lc[0] = st == 3 ? dk : lt, lc[1] = st == 3 ? lt : dk,
		dgrad(sl, cs, lc, ll, 2, 0, 0, 1.665, 13.995),
		CG(RestoreGState, sl),
		CG(AddEllipseInRect, sl,
		   CGRectMake(.5 * (18 - 11.63), 2.365, 11.63, 11.63)),
		CG(SetLineWidth, sl, .7), CG(ReplacePathWithStrokedPath, sl),
		CG(Clip, sl), lc[0] = lt, lc[1] = dk,
		dgrad(sl, cs, lc, ll, 2, 0, 0, 1.665, 26.325);
	CG(RestoreGState, sl);
	DIE(!(si = CGBitmapContextCreateImage(sl)), "create image failed");
	CG(ClearRect, cx, CGRectMake(0, 0, px, px));
	CG(SaveGState, cx);
	CG(SetInterpolationQuality, cx, kCGInterpolationNone);
	CG(DrawImage, cx, CGRectMake(ox, px - ox - spx, spx, spx), si);
	CGImageRelease(si);
	CG(TranslateCTM, cx, 0, px);
	CG(ScaleCTM, cx, 1, -1);
	CG(TranslateCTM, cx, off * sc, off * sc);
	CG(ScaleCTM, cx, px / 22., px / 22.);
	CG(SetLineWidth, cx, 1.2);
	CG(SetLineCap, cx, kCGLineCapRound);
	CG(SetLineJoin, cx, kCGLineJoinRound);
	for (i = 0; i < 2; i++) {
		ic = i ? col : lt, cp[0] = ic.r, cp[1] = ic.g, cp[2] = ic.b,
		cp[3] = ic.a, cc = CGColorCreate(cs, cp),
		CG(TranslateCTM, cx, 0, i ? -1.5 : 1.5),
		CG(SetStrokeColorWithColor, cx, cc), CGColorRelease(cc);
		if (k == 3) {
			CG(AddLines, cx, pts + 12, 4);
			CG(ClosePath, cx);
		} else {
			CG(AddLines, cx, pts + k * 4, 2);
			CG(StrokePath, cx);
			CG(AddLines, cx, pts + k * 4 + 2, 2);
		}
		CG(StrokePath, cx);
	}
	CG(RestoreGState, cx);
	DIE(!(oi = CGBitmapContextCreateImage(cx)), "create image failed");
	DIE(mkd_image_write_png(oi, out) < 0, "cannot write %s", out);
	CGImageRelease(oi);
}
int
main(int argc, char **argv)
{
	static const char *const ks[4] = { "close", "minimize", "maximize",
	                                   "restore" };
	static const char *const ss[5] = { "active", "inactive", "hover",
	                                   "pressed", "disabled" };
	struct sc sc[2];
	CGColorSpaceRef cs;
	CGContextRef sl[2], cx[2];
	char p[PATH_MAX];
	const char *slp, *bn;
	int sz = MKD_BUTTON_LOGICAL_SIZE, ssz = 21 * sz / 22, i;
	if (argc < 2 || argc > 4) {
		fputs("usage: buttons-export OUTDIR [COLORS [DARK]]\n",
		      stderr);
		return 2;
	}
	load_sc(0, &sc[0], 0);
	load_sc(0, &sc[1], 1);
	if (argc >= 3) {
		slp = strrchr(argv[2], '/'), bn = slp ? slp + 1 : argv[2];
		DIE(!load_sc(argv[2], &sc[0], 0), "cannot read %s", argv[2]);
		sc[1] = sc[0];
		DIE(argc == 4 && !load_sc(argv[3], &sc[1], 1),
		    "cannot read %s", argv[3]);
		I(argc == 3 && !strcmp(bn, "Oxygen.colors"),
		  (snprintf(p, PATH_MAX, "%.*sOxygenDark.colors",
		            (int)(bn - argv[2]), argv[2]),
		   load_sc(p, &sc[1], 1)));
	}
	DIE(!(cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)),
	    "sRGB failed");
	for (i = 0; i < 2; i++) {
		size_t px = (size_t)(sz * (i + 1)),
		       spx = (size_t)(ssz * (i + 1));
		DIE(!(sl[i] = mkd_bitmap_ctx(spx, spx, 0, 0)) ||
		            !(cx[i] = mkd_bitmap_ctx(px, px, 0, 0)),
		    "bitmap context failed");
	}
	for (mkdir_p(argv[1]), i = 0; i < 80; i++) {
		int si = (i / 2) & 1;
		snprintf(p, PATH_MAX, "%s/%s_%s%s@%dx.png", argv[1],
		         ks[i / 20], ss[(i / 4) % 5], (i & 1) ? "_dark" : "",
		         1 + si);
		render(cs, sl[si], cx[si], i / 20, (i / 4) % 5, 1 + si,
		       &sc[i & 1], p);
	}
	for (i = 0; i < 2; i++) {
		CGContextRelease(sl[i]);
		CGContextRelease(cx[i]);
	}
	CGColorSpaceRelease(cs);
	printf("Wrote 80 button images to %s\n", argv[1]);
	return 0;
}
