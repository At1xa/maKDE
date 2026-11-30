/* System tray icon artwork cache, rasterized cells, and expander animation. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../image.h"
#include "../lru.h"
#include "../menubar/menubar-items.h"
#include "../objc.h"
#include "../text-line.h"
#include "icon-highlight.h"
#include "tray-applets.h"
#include "tray-placement.h"

extern id const kCAMediaTimingFunctionLinear;

#define EXP_K ((id)CFSTR("mkd.expander.expanded"))

enum {
	CELL_CACHE_CAP = 32,
	ART_CACHE_CAP = 256
};

struct art_entry {
	char name[64];
	int ret, act;
	CGImageRef img;
};

struct exp_state {
	double w, h, sc, sz;
	uint64_t art_gen;
	int ex, hov, init;
};

struct cell_key {
	char icon[48], label[32];
	double w, h, scale, icon_sz;
	int hovered, icon_first;
	CGColorRef color;
};

struct TrayCell {
	struct cell_key k;
	uint64_t art_gen;
	int drawn;
};

struct tray_cell_cache_entry {
	struct cell_key k;
	CGImageRef img;
};

static struct tray_cell_cache_entry cell_cache[CELL_CACHE_CAP];
static size_t cell_cache_n;
static char art_root[PATH_MAX];
static struct art_entry art_cache[ART_CACHE_CAP];
static size_t art_cache_n;
static uint64_t art_gen;
static const char exp_state_key;

static void
art_cache_clear(void)
{
	size_t i;

	for (i = 0; i < art_cache_n; i++)
		CGImageRelease(art_cache[i].img);
	memset(art_cache, 0, sizeof(art_cache));
	art_cache_n = 0;
}

static void
cell_cache_clear(void)
{
	size_t i;

	for (i = 0; i < cell_cache_n; i++) {
		if (cell_cache[i].k.color)
			CFRelease(cell_cache[i].k.color);
		if (cell_cache[i].img)
			CGImageRelease(cell_cache[i].img);
	}
	memset(cell_cache, 0, sizeof(cell_cache));
	cell_cache_n = 0;
}

static int
cell_eq(const struct cell_key *a, const struct cell_key *b)
{
	return !strcmp(a->icon, b->icon) && !strcmp(a->label, b->label) &&
	       a->w == b->w && a->h == b->h && a->scale == b->scale &&
	       a->icon_sz == b->icon_sz && a->hovered == b->hovered &&
	       a->icon_first == b->icon_first &&
	       (a->color == b->color ||
	        (a->color && b->color &&
	         CGColorEqualToColor(a->color, b->color)));
}

void
tray_art_root(const char *d)
{
	art_cache_clear();
	art_gen++;
	cell_cache_clear();
	snprintf(art_root, sizeof(art_root), "%s", d);
}

void
mkd_tray_applets_trim_caches(void)
{
	cell_cache_clear();
	art_cache_clear();
}

CGImageRef
tray_art(const char *nm, int ret, int act)
{
	CGImageRef img = NULL, pl;
	struct art_entry tmp;
	char p[PATH_MAX];
	int r = ret != 0, a = act != 0;
	int sz[2] = { r ? 44 : 22, r ? 22 : 44 };
	size_t i;

	if (!nm || !*nm || strlen(nm) >= sizeof(tmp.name))
		return NULL;
	for (i = art_cache_n; i-- > 0;) {
		if (art_cache[i].ret == r && art_cache[i].act == a &&
		    !strcmp(art_cache[i].name, nm)) {
			img = art_cache[i].img;
			mkd_lru_promote(art_cache, sizeof(tmp), art_cache_n, i,
			                &tmp);
			return img;
		}
	}
	if (a && (pl = tray_art(nm, r, 0))) {
		size_t w = CGImageGetWidth(pl), h = CGImageGetHeight(pl);
		CGContextRef cx = mkd_bitmap_ctx(w, h, 0, 0);
		if (cx) {
			CGContextDrawImage(cx, CGRectMake(0, 0, w, h), pl);
			mkd_icon_highlight(CGBitmapContextGetData(cx), w * h);
			img = CGBitmapContextCreateImage(cx);
			CGContextRelease(cx);
		}
		if (!img)
			return pl;
	} else if (!a) {
		for (i = 0; i < 2 && !img; i++) {
			if (snprintf(p, sizeof(p), "%s/%s/%d.png", art_root,
			             nm, sz[i]) < (int)sizeof(p))
				img = mkd_image_load(p);
		}
	}
	if (!img)
		return NULL;
	if (art_cache_n == ART_CACHE_CAP) {
		CGImageRelease(art_cache[0].img);
		mkd_lru_shift(art_cache, sizeof(tmp), ART_CACHE_CAP);
		art_cache_n--;
	}
	memset(&tmp, 0, sizeof(tmp));
	strlcpy(tmp.name, nm, sizeof(tmp.name));
	tmp.ret = r;
	tmp.act = a;
	tmp.img = img;
	art_cache[art_cache_n++] = tmp;
	return img;
}

static CTFontRef
tray_label_font(void)
{
	static CTFontRef font;
	CTFontRef base;
	CTFontDescriptorRef desc;
	CFNumberRef ftype, fsel;
	CFDictionaryRef feat, attrs;
	CFArrayRef feats;
	int tval = kNumberSpacingType, sval = kMonospacedNumbersSelector;
	const void *fk[2] = { kCTFontFeatureTypeIdentifierKey,
	                      kCTFontFeatureSelectorIdentifierKey };
	const void *fv[2];
	const void *ak[1] = { kCTFontFeatureSettingsAttribute };
	const void *av[1];

	if (font)
		return font;
	base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 13.0, NULL);
	if (!base)
		return NULL;
	ftype = CFNumberCreate(NULL, kCFNumberIntType, &tval);
	fsel = CFNumberCreate(NULL, kCFNumberIntType, &sval);
	fv[0] = ftype;
	fv[1] = fsel;
	feat = ftype && fsel ?
	               CFDictionaryCreate(NULL, fk, fv, 2,
	                                  &kCFTypeDictionaryKeyCallBacks,
	                                  &kCFTypeDictionaryValueCallBacks) :
	               NULL;
	feats = feat ? CFArrayCreate(NULL, (const void **)&feat, 1,
	                             &kCFTypeArrayCallBacks) :
	               NULL;
	av[0] = feats;
	attrs = feats ? CFDictionaryCreate(NULL, ak, av, 1,
	                                   &kCFTypeDictionaryKeyCallBacks,
	                                   &kCFTypeDictionaryValueCallBacks) :
	                NULL;
	desc = attrs ? CTFontDescriptorCreateWithAttributes(attrs) : NULL;
	font = desc ? CTFontCreateCopyWithAttributes(base, 13.0, NULL, desc) :
	              NULL;
	if (desc)
		CFRelease(desc);
	if (attrs)
		CFRelease(attrs);
	if (feats)
		CFRelease(feats);
	if (feat)
		CFRelease(feat);
	if (fsel)
		CFRelease(fsel);
	if (ftype)
		CFRelease(ftype);
	if (font)
		CFRelease(base);
	else
		font = base;
	return font;
}

static int
normalize_digits(const char *src, char *dst, size_t cap)
{
	size_t i = 0;
	int changed = 0;

	if (!cap)
		return 0;
	for (; src[i] && i + 1 < cap; i++) {
		if (src[i] >= '1' && src[i] <= '9') {
			dst[i] = '0';
			changed = 1;
		} else {
			dst[i] = src[i];
		}
	}
	dst[i] = '\0';
	return changed;
}

static double
measure_norm_width(const char *norm)
{
	enum {
		WIDTH_CACHE_CAP = 8
	};
	struct width_entry {
		char text[128];
		double width;
	};
	static struct width_entry cache[WIDTH_CACHE_CAP];
	static size_t cache_n;
	struct width_entry tmp;
	CFStringRef s;
	CTLineRef ln;
	double tw = 0;
	size_t i;

	for (i = cache_n; i-- > 0;) {
		if (!strcmp(cache[i].text, norm)) {
			tw = cache[i].width;
			mkd_lru_promote(cache, sizeof(tmp), cache_n, i, &tmp);
			return tw;
		}
	}
	s = CFStringCreateWithCString(0, norm, kCFStringEncodingUTF8);
	if (s && (ln = mkd_text_line(s, tray_label_font(), NULL, 13))) {
		tw = CTLineGetTypographicBounds(ln, NULL, NULL, NULL);
		CFRelease(ln);
	}
	if (s)
		CFRelease(s);
	if (strlen(norm) < sizeof(tmp.text)) {
		if (cache_n == WIDTH_CACHE_CAP) {
			mkd_lru_shift(cache, sizeof(tmp), WIDTH_CACHE_CAP);
			cache_n--;
		}
		strlcpy(cache[cache_n].text, norm,
		        sizeof(cache[cache_n].text));
		cache[cache_n].width = tw;
		cache_n++;
	}
	return tw;
}

double
tray_art_measure_width(const char *ic, const char *lb, double min_w)
{
	char norm[128];
	double tw, need;
	int has_ic = ic && *ic;
	int has_lb = lb && *lb;

	if (!has_lb)
		return min_w;
	normalize_digits(lb, norm, sizeof(norm));
	tw = ceil(measure_norm_width(norm));
	need = (has_ic ? 22.0 + 3.0 : 0.0) + tw + 8.0;
	return need > min_w ? need : min_w;
}

static CGImageRef
create_cell_impl(double w, double h, double sc, double icon_sz, CGImageRef ic,
                 const char *lb, CGColorRef col, int icon_first)
{
	CGContextRef cx;
	CGImageRef img;
	CGRect p;
	CTLineRef ln = NULL;
	CGFloat a = 0, d = 0;
	double tw = 0, lw = 0, x, isz = icon_sz > 0 ? icon_sz : 22.0;
	CFStringRef s;
	char norm[128];

	if (!isfinite(w) || !isfinite(h) || !isfinite(sc) || w <= 0 ||
	    h <= 0 || sc <= 0)
		return NULL;
	cx = mkd_bitmap_ctx((size_t)ceil(w * sc), (size_t)ceil(h * sc), 0, 0);
	if (!cx)
		return NULL;
	CGContextScaleCTM(cx, sc, sc);
	if (lb && *lb && col) {
		s = CFStringCreateWithCString(0, lb, kCFStringEncodingUTF8);
		if ((ln = mkd_text_line(s, tray_label_font(), col, 13))) {
			tw = CTLineGetTypographicBounds(ln, &a, &d, 0);
			lw = normalize_digits(lb, norm, sizeof(norm)) ?
			             measure_norm_width(norm) :
			             tw;
			if (tw > lw)
				lw = tw;
		}
		if (s)
			CFRelease(s);
	}
	p = tray_content_rect(
		CGSizeMake(w, h),
		CGSizeMake((ic ? isz : 0) + (ln ? lw + (ic ? 3 : 0) : 0), isz),
		sc);
	x = p.origin.x;
	if (icon_first && ic) {
		CGContextSetInterpolationQuality(cx, kCGInterpolationHigh);
		CGContextDrawImage(cx, CGRectMake(x, p.origin.y, isz, isz),
		                   ic);
		x += isz + (ln ? 3 : 0);
	}
	if (ln) {
		CGContextSetTextPosition(cx, x + (lw - tw) / 2.0,
		                         round((h - a + d) / 2));
		CTLineDraw(ln, cx);
		CFRelease(ln);
		x += lw + 3;
	}
	if (!icon_first && ic) {
		CGContextSetInterpolationQuality(cx, kCGInterpolationHigh);
		CGContextDrawImage(cx, CGRectMake(x, p.origin.y, isz, isz),
		                   ic);
	}
	img = CGBitmapContextCreateImage(cx);
	CGContextRelease(cx);
	return img;
}

CGImageRef
tray_art_create_cell_ordered(double w, double h, double sc, CGImageRef ic,
                             const char *lb, CGColorRef col, int icon_first)
{
	return create_cell_impl(w, h, sc, 22.0, ic, lb, col, icon_first);
}

CGImageRef
tray_art_create_cell(double w, double h, double sc, CGImageRef ic,
                     const char *lb, CGColorRef col)
{
	return tray_art_create_cell_ordered(w, h, sc, ic, lb, col, 0);
}

static id
exp_glyph(id l, const char *nm, int mk)
{
	id subs = MID(l, "sublayers"), g, gn;
	size_t i, n = mkd_count(subs);

	for (i = 0; i < n; i++) {
		g = mkd_at(subs, i);
		gn = MID(g, "name");
		if (mkd_kind(gn, "NSString") && !strcmp(mkd_utf8(gn), nm))
			return g;
	}
	if (!mk)
		return nil;
	g = MC("CALayer", "layer");
	MV1(g, "setName:", id, STR(nm));
	MV1(l, "addSublayer:", id, g);
	return g;
}

static void
exp_up(id g, const char *ic, int up, double w, double h, double sc, double sz,
       int hov, int chg, double fr, double to, double dur)
{
	static const char *const pk[2][2] = { { "transform.rotation.z",
	                                        "rotation" },
	                                      { "opacity", "opacity" } };
	double isz = sz > 0 ? sz : 22.0;
	CGImageRef img = tray_art(ic, sc > 1 || isz > 22.0, hov);
	CGPoint c = CGPointMake(w / 2, h / 2);
	CGRect box = CGRectMake(0, 0, isz, isz);
	double off = up ? -1 : 0;
	double a[2] = { (fr + off) * M_PI, up ? fr : 1 - fr };
	double b[2] = { (to + off) * M_PI, up ? to : 1 - to };
	id lin, an;
	int i;

	if (MID(g, "contents") != (id)img) {
		MV1(g, "setContents:", id, (id)img);
		MV1(g, "setContentsScale:", CGFloat,
		    img ? CGImageGetWidth(img) / isz : sc);
	}
	if (!CGRectEqualToRect(MSG(CGRect, g, "bounds"), box))
		MV1(g, "setBounds:", CGRect, box);
	if (!CGPointEqualToPoint(MSG(CGPoint, g, "position"), c))
		MV1(g, "setPosition:", CGPoint, c);
	if (!chg)
		return;
	MV2(g, "setValue:forKeyPath:", id, mkd_number(b[0]), id,
	    STR(pk[0][0]));
	MV1(g, "setOpacity:", float, (float)b[1]);
	if (dur <= 0) {
		MV(g, "removeAllAnimations");
		return;
	}
	lin = MSG1(id, CLS("CAMediaTimingFunction"), "functionWithName:", id,
	           kCAMediaTimingFunctionLinear);
	for (i = 0; i < 2; i++) {
		an = MSG1(id, CLS("CABasicAnimation"),
		          "animationWithKeyPath:", id, STR(pk[i][0]));
		MV1(an, "setFromValue:", id, mkd_number(a[i]));
		MV1(an, "setToValue:", id, mkd_number(b[i]));
		MV1(an, "setDuration:", double, dur);
		MV1(an, "setTimingFunction:", id, lin);
		MV2(g, "addAnimation:forKey:", id, an, id, STR(pk[i][1]));
	}
}

void
tray_expander_show_sized(void *t, double w, double h, double sc, double sz,
                         int ex, int hov)
{
	id l = t, dn, up, sh, was;
	struct exp_state *st;
	int wnt = ex != 0, hnt = hov != 0, chg;
	double to, fr, dur, isz = sz > 0 ? sz : 22.0;

	if (!l)
		return;
	st = mkd_assoc_pod(l, &exp_state_key, sizeof(*st), 1);
	if (st && st->init && st->art_gen == art_gen && st->w == w &&
	    st->h == h && st->sc == sc && st->sz == isz && st->ex == wnt &&
	    st->hov == hnt)
		return;
	was = MSG1(id, l, "valueForKey:", id, EXP_K);
	chg = !was || MSG(int, was, "intValue") != wnt;
	to = wnt ? 1 : 0;
	dn = exp_glyph(l, "down", 1);
	up = exp_glyph(l, "up", 1);
	if (chg && was) {
		sh = MID(dn, "presentationLayer");
		fr = 1.0 - (double)MSG(float, sh ? sh : dn, "opacity");
	} else {
		fr = to;
	}
	dur = fabs(to - fr) * 0.1;
	mkd_tx_begin();
	exp_up(dn, "arrow-down", 0, w, h, sc, isz, hnt, chg, fr, to, dur);
	exp_up(up, "arrow-up", 1, w, h, sc, isz, hnt, chg, fr, to, dur);
	if (chg)
		MV2(l, "setValue:forKey:", id, mkd_integer(wnt), id, EXP_K);
	mkd_tx_commit();
	if (st) {
		st->w = w;
		st->h = h;
		st->sc = sc;
		st->sz = isz;
		st->art_gen = art_gen;
		st->ex = wnt;
		st->hov = hnt;
		st->init = 1;
	}
}

void
tray_expander_show(void *t, double w, double h, double sc, int ex, int hov)
{
	tray_expander_show_sized(t, w, h, sc, 22.0, ex, hov);
}

void
tray_expander_clear(void *t)
{
	id l = t, g;
	struct exp_state *st;

	if (!l)
		return;
	if ((st = mkd_assoc_pod(l, &exp_state_key, sizeof(*st), 0)))
		st->init = 0;
	if (!MSG1(id, l, "valueForKey:", id, EXP_K))
		return;
	mkd_tx_begin();
	if ((g = exp_glyph(l, "down", 0)))
		MV(g, "removeFromSuperlayer");
	if ((g = exp_glyph(l, "up", 0)))
		MV(g, "removeFromSuperlayer");
	MV2(l, "setValue:forKey:", id, 0, id, EXP_K);
	mkd_tx_commit();
}

TrayCell *
tray_cell_new(void)
{
	return calloc(1, sizeof(TrayCell));
}

void
tray_cell_free(TrayCell *c)
{
	if (!c)
		return;
	if (c->k.color)
		CFRelease(c->k.color);
	free(c);
}

const char *
tray_cell_icon(const TrayCell *c)
{
	return *c->k.icon ? c->k.icon : c->k.label;
}

CGImageRef
tray_cell_draw_sized(TrayCell *c, const char *ap, const char *ic,
                     const char *lb, double w, double h, double sc,
                     double icon_sz, int hov, CGColorRef col)
{
	int icon_first = mkd_menubar_item_icon_first(ap), complete = 1;
	double isz = icon_sz > 0 ? icon_sz : 22.0;
	struct cell_key k = {
		{ 0 }, { 0 }, w, h, sc, isz, hov, icon_first, col
	};
	CGImageRef img = NULL, art;
	struct tray_cell_cache_entry tmp, e;
	const char *sic = NULL, *slb = NULL;
	size_t i;

	if (!ic && !tray_applet_state(ap, &sic, &slb))
		return NULL;
	if (!ic)
		ic = sic;
	if (!lb)
		lb = slb ? slb : "";
	if (!*ic && !*lb)
		return NULL;
	strlcpy(k.icon, ic, sizeof(k.icon));
	strlcpy(k.label, lb, sizeof(k.label));
	if (c->drawn && c->art_gen == art_gen && cell_eq(&c->k, &k))
		return NULL;
	for (i = cell_cache_n; i-- > 0;) {
		if (cell_eq(&cell_cache[i].k, &k)) {
			img = CGImageRetain(cell_cache[i].img);
			mkd_lru_promote(cell_cache, sizeof(tmp), cell_cache_n,
			                i, &tmp);
			break;
		}
	}
	if (!img) {
		art = *ic ? tray_art(ic, sc > 1 || isz > 22.0, hov) : NULL;
		if (*ic && !art && !*lb)
			return NULL;
		complete = !*ic || art != NULL;
		img = create_cell_impl(w, h, sc, isz, art, lb, col,
		                       icon_first);
		if (!img)
			return NULL;
		if (complete) {
			if (cell_cache_n == CELL_CACHE_CAP) {
				if (cell_cache[0].k.color)
					CFRelease(cell_cache[0].k.color);
				CGImageRelease(cell_cache[0].img);
				mkd_lru_shift(cell_cache, sizeof(e),
				              CELL_CACHE_CAP);
				cell_cache_n--;
			}
			e = (struct tray_cell_cache_entry){ k, CGImageRetain(
								       img) };
			e.k.color = col ? CGColorRetain(col) : NULL;
			cell_cache[cell_cache_n++] = e;
		}
	}
	if (complete) {
		if (c->k.color)
			CFRelease(c->k.color);
		c->k = k;
		c->k.color = col ? CGColorRetain(col) : NULL;
		c->art_gen = art_gen;
		c->drawn = 1;
	} else {
		c->drawn = 0;
	}
	return img;
}

CGImageRef
tray_cell_draw(TrayCell *c, const char *ap, const char *ic, const char *lb,
               double w, double h, double sc, int hov, CGColorRef col)
{
	return tray_cell_draw_sized(c, ap, ic, lb, w, h, sc, 22.0, hov, col);
}
