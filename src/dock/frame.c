#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../image.h"
#include "frame.h"
#define FP struct mak4_frame_piece
#define FR struct mak4_frame_piece_rect
#define FA struct mak4_frame_assets
#define FM struct mak4_frame_margins
#define E(...) (e && z ? (snprintf(e, z, __VA_ARGS__), 0) : 0)
#define CG(f, ...) CGContext##f(c, __VA_ARGS__)
#define FL(x, y, w, d, h, s) \
        CGRectMake((x) * (s), ((h) - (y) - (d)) * (s), (w) * (s), (d) * (s))
#define VOK(w, h)                                                           \
        (isfinite(w) && isfinite(h) && (w) > 0 && (h) > 0 && (w) <= 8192 && \
         (h) <= 8192)
#define Z(c, ...) ((c) ? (void)(__VA_ARGS__) : (void)0)
struct nm {
	char *name;
	FM m;
};
struct vec {
	void *d;
	size_t n, cap;
};
struct mak4_frame_assets {
	struct vec pieces, margins, composed;
};
static const char *const pn[9] = { "center",   "top",        "bottom",
                                   "left",     "right",      "topleft",
                                   "topright", "bottomleft", "bottomright" };
static void *
vfind(const struct vec *v, size_t el, const char *k)
{
	char *p = v->d;
	size_t i;
	for (i = 0; k && i < v->n; i++, p += el)
		if (!strcmp(*(char *const *)p, k))
			return p;
	return 0;
}
static void *
vpush(struct vec *v, size_t el, const char *k)
{
	void *g;
	char *sl, *dp;
	size_t nx = v->cap ? v->cap * 2 : 8;
	if (v->n >= v->cap) {
		if (!(g = realloc(v->d, nx * el)))
			return 0;
		v->d = g, v->cap = nx;
	}
	if (!(dp = strdup(k)))
		return 0;
	sl = (char *)v->d + v->n++ * el;
	return memset(sl, 0, el), *(char **)sl = dp, sl;
}
static void
vfree(struct vec *v, size_t el)
{
	char *p = v->d;
	size_t i;
	for (i = 0; i < v->n; i++, p += el)
		free(*(char **)p);
	free(v->d);
}
static CGContextRef
piece_ctx(size_t w, size_t h, int is_mask, int bpc16)
{
	CGColorSpaceRef sp;
	CGContextRef c;

	if (is_mask)
		return CGBitmapContextCreate(0, w, h, 8, w, 0,
		                             (CGBitmapInfo)kCGImageAlphaOnly);
	if (!bpc16)
		return mak4_bitmap_ctx(w, h, 0, 0);
	if (!(sp = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)))
		return 0;
	c = CGBitmapContextCreate(
		0, w, h, 16, w * 8, sp,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast |
			kCGBitmapByteOrder16Host);
	return CGColorSpaceRelease(sp), c;
}
static CGImageRef
load_piece_image(const char *path)
{
	CFURLRef url;
	CGImageSourceRef src;
	CGImageRef img = 0;
	const void *k = kCGImageSourceShouldCache;
	const void *v = kCFBooleanFalse;
	CFDictionaryRef opts;

	if (!path || !*path ||
	    !(url = CFURLCreateFromFileSystemRepresentation(
		      0, (const UInt8 *)path, (CFIndex)strlen(path), 0)))
		return 0;
	src = CGImageSourceCreateWithURL(url, 0);
	CFRelease(url);
	if (!src)
		return 0;
	opts = CFDictionaryCreate(0, &k, &v, 1, &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
	img = CGImageSourceCreateImageAtIndex(src, 0, opts);
	Z(opts, CFRelease(opts));
	return CFRelease(src), img;
}
int
mak4_frame_piece(CGImageRef im, double rgba[4])
{
	CGContextRef c;
	const unsigned char *px;
	size_t w, h, st, bpc, bpp, x, y;
	uint16_t p16[4];
	double v[4];
	int i, rc = 0, b16;
	if (!im || !(w = CGImageGetWidth(im)) || !(h = CGImageGetHeight(im)) ||
	    w > 8192 || h > 8192)
		return -1;
	b16 = CGImageGetBitsPerComponent(im) > 8;
	bpc = b16 ? 16 : 8, bpp = bpc / 2;
	if (!(c = piece_ctx(w, h, 0, b16)))
		return -1;
	CG(DrawImage, CGRectMake(0, 0, w, h), im);
	px = CGBitmapContextGetData(c), st = CGBitmapContextGetBytesPerRow(c);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			if (memcmp(px, px + y * st + x * bpp, bpp))
				goto done;
	Z(bpc == 16, memcpy(p16, px, 8));
	for (i = 0; i < 4; i++)
		v[i] = bpc == 16 ? (double)p16[i] : (double)px[i];
	for (i = 0; i < 3; i++)
		rgba[i] = v[3] ? v[i] / v[3] : 0;
	rgba[3] = v[3] / (bpc == 16 ? 65535.0 : 255.0), rc = 1;
done:
	return CGContextRelease(c), rc;
}
static int
compress_piece(FP *p, int is_mask, int is_center)
{
	CGImageRef im = p ? p->image : 0, res = 0, src = 0;
	CGContextRef c, dc;
	const unsigned char *px;
	unsigned char *dst;
	size_t w, h, cw, ch, st, ds, bpp, nw, nh, tw, th, x, y;
	int sr = 1, sc = 1, i;
	if (!im || !(w = CGImageGetWidth(im)) || !(h = CGImageGetHeight(im)) ||
	    w > 8192 || h > 8192)
		return is_center ? -1 : 0;
	if (!is_center && !p->tile && w == 1 && h == 1 &&
	    (is_mask ? CGImageGetBitsPerPixel(im) == 8 :
	               CGImageGetBitsPerComponent(im) == 8))
		return 0;
	bpp = is_mask ? 1 : 4;
	cw = w, ch = h;
	if (is_center && !p->tile) {
		if (cw > 256)
			cw = 256;
		if (ch > 64)
			ch = 64;
	}
	if (!(c = piece_ctx(cw, ch, is_mask, 0)))
		return is_center ? -1 : 0;
	if (cw != w || ch != h)
		CG(SetInterpolationQuality, kCGInterpolationHigh);
	CG(DrawImage, CGRectMake(0, 0, cw, ch), im);
	px = CGBitmapContextGetData(c), st = CGBitmapContextGetBytesPerRow(c);
	for (y = 1; sr && y < ch; y++)
		sr = !memcmp(px, px + y * st, cw * bpp);
	for (y = 0; sc && y < ch; y++)
		for (x = 1; sc && x < cw; x++)
			sc = !memcmp(px + y * st, px + y * st + x * bpp, bpp);
	if (is_center && sr && sc) {
		if (is_mask) {
			p->rgba[0] = p->rgba[1] = p->rgba[2] =
				px[0] ? 1.0 : 0.0;
			p->rgba[3] = px[0] / 255.0;
		} else {
			double a = (double)px[3];
			for (i = 0; i < 3; i++)
				p->rgba[i] = a ? px[i] / a : 0.0;
			p->rgba[3] = a / 255.0;
		}
		p->solid = 1, CGImageRelease(im), p->image = 0;
		return CGContextRelease(c), 0;
	}
	if (p->tile) {
		if ((is_mask || CGImageGetBitsPerComponent(im) != 8) &&
		    (res = CGBitmapContextCreateImage(c)))
			CGImageRelease(im), p->image = res;
		return CGContextRelease(c), 0;
	}
	nw = sc ? 1 : cw, nh = sr ? 1 : ch;
	if (nw > 1 && nh == 1 && ch >= 2)
		nh = 2;
	tw = nw, th = nh;
	if (!is_center && !is_mask && tw > 512)
		tw = 512;
	if (tw < nw || th < nh) {
		if (nw < cw || nh < ch) {
			if ((dc = piece_ctx(nw, nh, is_mask, 0))) {
				dst = CGBitmapContextGetData(dc);
				ds = CGBitmapContextGetBytesPerRow(dc);
				for (y = 0; y < nh; y++)
					memcpy(dst + y * ds, px + y * st,
					       nw * bpp);
				src = CGBitmapContextCreateImage(dc);
				CGContextRelease(dc);
			}
		} else {
			src = CGBitmapContextCreateImage(c);
		}
		if (src && (dc = piece_ctx(tw, th, is_mask, 0))) {
			CGContextSetInterpolationQuality(dc,
			                                 kCGInterpolationHigh);
			CGContextDrawImage(dc, CGRectMake(0, 0, tw, th), src);
			res = CGBitmapContextCreateImage(dc);
			CGContextRelease(dc);
		}
		Z(src, CGImageRelease(src));
	} else if (nw < cw || nh < ch) {
		if ((dc = piece_ctx(nw, nh, is_mask, 0))) {
			dst = CGBitmapContextGetData(dc);
			ds = CGBitmapContextGetBytesPerRow(dc);
			for (y = 0; y < nh; y++)
				memcpy(dst + y * ds, px + y * st, nw * bpp);
			res = CGBitmapContextCreateImage(dc);
			CGContextRelease(dc);
		}
	} else if (cw != w || ch != h || is_mask ||
	           CGImageGetBitsPerComponent(im) != 8) {
		res = CGBitmapContextCreateImage(c);
	}
	if (res)
		CGImageRelease(im), p->image = res;
	return CGContextRelease(c), 0;
}
static int
match_prefixes(const char *pfx, const char *const *prefixes, size_t np)
{
	size_t i;

	for (i = 0; i < np; i++)
		if (prefixes[i] && !strcmp(pfx, prefixes[i]))
			return 1;
	return 0;
}
static FA *
open_impl(const char *dir, const char *only, const char *const *prefixes,
          size_t np, char *e, size_t z)
{
	char mf[PATH_MAX], png[PATH_MAX], tok[256], arg[256], pfx[256];
	FILE *fp;
	FA *a;
	struct vec td = { 0 };
	int fd, comp = 1, fl;
	size_t ol = only ? strlen(only) : 0;
	if (!dir || !*dir)
		return E("Missing panel dir"), (FA *)0;
	if (snprintf(mf, PATH_MAX, "%s/pieces.tsv", dir) >= PATH_MAX ||
	    !(fp = fopen(mf, "r")))
		return E("Missing piece manifest"), (FA *)0;
	if (!(a = calloc(1, sizeof(*a))))
		return fclose(fp), E("Out of memory"), (FA *)0;
	fd = !ol || !strcmp(only, "shadow");
	while (fscanf(fp, "%255s", tok) == 1) {
		if (!strcmp(tok, "tile") || !strcmp(tok, "frame")) {
			int isf = tok[0] == 'f';
			struct vec *dv = isf ? &a->composed : &td;
			if (fl = -1, fscanf(fp, "%255s %d", arg, &fl) != 2 ||
			                     (isf && fl != 0 && fl != 1))
				goto bad;
			Z(isf, comp = fl);
			if (fl && !vfind(dv, sizeof(char *), arg) &&
			    !vpush(dv, sizeof(char *), arg))
				goto oom;
			Z(isf && only && !strcmp(arg, only), fd = 1);
		} else if (!strcmp(tok, "insets") || !strcmp(tok, "margins")) {
			FM m;
			struct nm *nm;
			if (fscanf(fp, "%255s %lf %lf %lf %lf", arg, &m.left,
			           &m.top, &m.right, &m.bottom) != 5)
				goto bad;
			if (tok[0] == 'm') {
				if (!(nm = vfind(&a->margins, sizeof(*nm),
				                 arg)) &&
				    !(nm = vpush(&a->margins, sizeof(*nm),
				                 arg)))
					goto oom;
				nm->m = m;
			}
		} else {
			double w = 0, h = 0;
			CGImageRef im;
			const char *s =
				!strncmp(tok, "mask-", 5) ? tok + 5 : tok;
			const char *da = strrchr(s, '-');
			size_t n = strlen(tok), pl = da ? (size_t)(da - s) : 0;
			int ctr = !strcmp(tok, "center") ||
			          (n > 7 && !strcmp(tok + n - 7, "-center"));
			int tiled;
			FP *p;
			if (fscanf(fp, "%lf %lf", &w, &h) != 2 ||
			    strchr(tok, '/'))
				goto bad;
			if (ol && (strncmp(s, only, ol) || s[ol] != '-'))
				continue;
			pl = pl >= 255 ? 255 : pl, memcpy(pfx, s, pl),
			pfx[pl] = 0;
			if (prefixes && !match_prefixes(pfx, prefixes, np))
				continue;
			tiled = ctr &&
			        vfind(&td, sizeof(char *), pl ? pfx : s);
			if (snprintf(png, PATH_MAX, "%s/%s.png", dir, tok) >=
			            PATH_MAX ||
			    !(im = load_piece_image(png)))
				goto bad;
			if (!(p = vpush(&a->pieces, sizeof(*p), tok))) {
				CGImageRelease(im);
				goto oom;
			}
			p->image = im;
			p->w = comp ? round(w) : w, p->h = comp ? round(h) : h;
			p->tile = tiled;
			if (compress_piece(p, !strncmp(tok, "mask-", 5), ctr) <
			    0)
				goto bad;
		}
	}
	if (!fd)
		goto bad;
	return fclose(fp), vfree(&td, sizeof(char *)), Z(e && z, e[0] = 0), a;
oom:
	E("Out of memory");
	goto fail;
bad:
	E("Malformed or missing frame asset");
fail:
	return fclose(fp), vfree(&td, sizeof(char *)),
	       mak4_frame_assets_close(a), (FA *)0;
}
FA *
mak4_frame_assets_open_side(const char *dir, const char *only, char *e,
                            size_t z)
{
	return open_impl(dir, only, 0, 0, e, z);
}
FA *
mak4_frame_assets_open_prefixes(const char *dir, const char *const *prefixes,
                                size_t n, char *e, size_t z)
{
	return open_impl(dir, 0, prefixes, n, e, z);
}
FA *
mak4_frame_assets_open(const char *d, char *e, size_t z)
{
	return open_impl(d, 0, 0, 0, e, z);
}
int
mak4_frame_assets_margins(const FA *a, const char *p, FM *o)
{
	const struct nm *n = a ? vfind(&a->margins, sizeof(*n), p) : 0;
	return n ? (Z(o, *o = n->m), 1) : 0;
}
int
mak4_frame_assets_composed(const FA *a, const char *s)
{
	return a && vfind(&a->composed, sizeof(char *), s) != 0;
}
void
mak4_frame_assets_close(FA *a)
{
	FP *ps;
	size_t i;
	if (!a)
		return;
	for (ps = a->pieces.d, i = 0; i < a->pieces.n; i++)
		Z(ps[i].image, CGImageRelease(ps[i].image));
	vfree(&a->pieces, sizeof(*ps)), vfree(&a->margins, sizeof(struct nm));
	vfree(&a->composed, sizeof(char *));
	free(a);
}
const FP *
mak4_frame_assets_find(const FA *a, const char *n)
{
	return a ? vfind(&a->pieces, sizeof(FP), n) : 0;
}
static const FP *
need_p(const FA *a, const char *pfx, const char *pt, char *e, size_t z)
{
	char nm[256];
	const FP *p;
	snprintf(nm, 256, "%s-%s", pfx, pt);
	return (p = mak4_frame_assets_find(a, nm)) ? p :
	                                             (E("Missing %s", nm), p);
}
CGContextRef
mak4_frame_context(size_t w, size_t h)
{
	CGContextRef c = mak4_image_rgba_ctx(0, w, h);
	return Z(c, CG(SetInterpolationQuality, kCGInterpolationHigh)), c;
}
void
mak4_frame_draw_piece(CGContextRef c, const FP *p, CGRect t, double h,
                      double sc)
{
	CGRect d =
		FL(t.origin.x, t.origin.y, t.size.width, t.size.height, h, sc);
	double x, y;
	if (p->solid) {
		CGColorRef cl = CGColorCreateSRGB(p->rgba[0], p->rgba[1],
		                                  p->rgba[2], p->rgba[3]);
		return CG(SetFillColorWithColor, cl), CGColorRelease(cl),
		       CG(FillRect, d);
	}
	if (!p->tile)
		return CG(DrawImage, d, p->image);
	if (p->w <= 0 || p->h <= 0)
		return;
	CGContextSaveGState(c), CG(ClipToRect, d);
	for (y = 0; y < t.size.height; y += p->h)
		for (x = 0; x < t.size.width; x += p->w)
			CG(DrawImage,
			   FL(t.origin.x + x, t.origin.y + y, p->w, p->h, h,
			      sc),
			   p->image);
	CGContextRestoreGState(c);
}
static int
res_parts(const FA *a, const char *pfx, double w, double h, unsigned bdr,
          FR out[9], char *e, size_t z)
{
	static const uint8_t bt[4] = { 4, 8, 1, 2 }, ix[4] = { 3, 4, 1, 2 };
	double ed[4] = { 0 }, l, r, t, b, cw, ch;
	int i;
	memset(out, 0, sizeof(*out) * 9);
	for (i = 0; i < 4; i++)
		if (bdr & bt[i]) {
			const FP *p = need_p(a, pfx, pn[ix[i]], e, z);
			if (!p)
				return 0;
			ed[i] = i >= 2 ? p->h : p->w;
		}
	l = ed[0], r = ed[1], t = ed[2], b = ed[3], cw = w - l - r;
	if ((ch = h - t - b), cw < 0 || ch < 0)
		return E("Panel too small");
	{
		const double g[9][4] = {
			{ l, t, cw, ch },      { l, 0, cw, t },
			{ l, h - b, cw, b },   { 0, t, l, ch },
			{ w - r, t, r, ch },   { 0, 0, l, t },
			{ w - r, 0, r, t },    { 0, h - b, l, b },
			{ w - r, h - b, r, b }
		};
		const int ok[9] = { 1,      t > 0,  b > 0,  l > 0, r > 0,
		                    t && l, t && r, b && l, b && r };
		for (i = 0; i < 9; i++) {
			char nm[256];
			const FP *p;
			if (!ok[i])
				continue;
			snprintf(nm, 256, "%s-%s", pfx, pn[i]);
			p = i >= 5 ? mak4_frame_assets_find(a, nm) :
			             need_p(a, pfx, pn[i], e, z);
			if (!p && i < 5)
				return 0;
			Z(p, out[i] = (FR){ p, g[i][0], g[i][1], g[i][2],
			                    g[i][3] });
		}
	}
	return 1;
}
int
mak4_frame_assets_layout(const FA *a, const char *s, double w, double h,
                         unsigned bdr, FR out[9], int *co, FR mask[9], char *e,
                         size_t z)
{
	FR tmp[9];
	int comp;
	if (!a || !s || !*s || !out || !VOK(w, h))
		return E("Invalid frame layout args");
	if (!res_parts(a, s, w, h, bdr, out, e, z))
		return 0;
	comp = mak4_frame_assets_composed(a, s), Z(co, *co = comp);
	if (comp) {
		char pfx[256];
		out[0].x = out[0].y = 0, out[0].w = w, out[0].h = h;
		snprintf(pfx, 256, "mask-%s", s);
		if (!res_parts(a, pfx, w, h, bdr, mask ? mask : tmp, e, z))
			return 0;
	} else
		Z(mask, memset(mask, 0, sizeof(*mask) * 9));
	return Z(e && z, e[0] = 0), 1;
}
static void
draw_ps(CGContextRef c, const FR ps[9], int st, int sn, double h, double sc)
{
	int i;
	for (i = st; i < 9; i++) {
		CGRect r;
		if (!ps[i].piece)
			continue;
		r = CGRectMake(ps[i].x, ps[i].y, ps[i].w, ps[i].h);
		Z(sn && i >= 5, r = CGRectMake(round(r.origin.x * sc) / sc,
		                               round(r.origin.y * sc) / sc,
		                               ceil(r.size.width * sc) / sc,
		                               ceil(r.size.height * sc) / sc));
		mak4_frame_draw_piece(c, ps[i].piece, r, h, sc);
	}
}
static CGImageRef
render_impl(const FA *a, const char *s, double w, double h, double sc,
            unsigned bdr, int md, char *e, size_t z)
{
	char pfx[256];
	FR ps[9];
	CGImageRef msk = 0, out;
	CGContextRef c;
	size_t pw, ph;
	if (!a || !s || !*s || !VOK(w, h) || (sc != 1 && sc != 2))
		return E("Invalid panel geometry"), (CGImageRef)0;
	Z(md == 2 && !mak4_frame_assets_composed(a, s), md = 1);
	if (md == 2 && !(msk = render_impl(a, s, w, h, sc, bdr, 0, e, z)))
		return 0;
	Z(!md, snprintf(pfx, 256, "mask-%s", s));
	if (!res_parts(a, !md ? pfx : s, w, h, bdr, ps, e, z))
		return Z(msk, CGImageRelease(msk)), (CGImageRef)0;
	pw = (size_t)lround(w * sc), ph = (size_t)lround(h * sc);
	c = !md ? CGBitmapContextCreate(0, pw, ph, 8, pw, 0,
	                                (CGBitmapInfo)kCGImageAlphaOnly) :
	          mak4_frame_context(pw, ph);
	if (!c)
		return Z(msk, CGImageRelease(msk)),
		       E("Cannot alloc panel image"), (CGImageRef)0;
	if (!md)
		CG(SetInterpolationQuality, kCGInterpolationHigh),
			draw_ps(c, ps, 0, 0, h, sc);
	else if (md == 1)
		draw_ps(c, ps, 0, 0, h, sc),
			CG(SetBlendMode, kCGBlendModeCopy),
			draw_ps(c, ps, 1, 1, h, sc);
	else
		CGContextSaveGState(c),
			CG(ClipToMask, CGRectMake(0, 0, pw, ph), msk),
			mak4_frame_draw_piece(c, ps[0].piece,
			                      CGRectMake(0, 0, w, h), h, sc),
			CGContextRestoreGState(c), CGImageRelease(msk),
			draw_ps(c, ps, 1, 0, h, sc);
	out = CGBitmapContextCreateImage(c), CGContextRelease(c);
	return Z(!out, E("Cannot create panel image")), out;
}
#define RFN(nm, md)                                                   \
        CGImageRef nm(const FA *a, const char *s, double w, double h, \
                      double sc, unsigned b, char *e, size_t z)       \
        {                                                             \
                return render_impl(a, s, w, h, sc, b, md, e, z);      \
        }
RFN(mak4_frame_assets_render_mask, 0)
RFN(mak4_frame_assets_render_frame, 1)
RFN(mak4_frame_assets_render_borders, 2)
CGImageRef
mak4_frame_assets_render(const FA *a, const char *s, double w, double h,
                         double sc, double *xp, double *yp, char *e, size_t z)
{
	const FP *pl, *pr, *pt, *pb;
	if (!a || !s || !*s)
		return E("Missing assets"), (CGImageRef)0;
	if (!(pl = need_p(a, s, "left", e, z)) ||
	    !(pr = need_p(a, s, "right", e, z)) ||
	    !(pt = need_p(a, s, "top", e, z)) ||
	    !(pb = need_p(a, s, "bottom", e, z)))
		return 0;
	Z(xp, *xp = fmax(pl->w, pr->w)), Z(yp, *yp = fmax(pt->h, pb->h));
	return render_impl(a, s, w, h, sc, 15, 2, e, z);
}
int
mak4_frame_save_png(CGImageRef im, const char *p, char *e, size_t z)
{
	return !im || !p || !*p || mak4_image_write_png(im, p) < 0 ?
	               E("PNG export failed") :
	               1;
}
