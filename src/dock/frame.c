#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../image.h"
#include "frame.h"
#define FP struct mkd_frame_piece
#define FR struct mkd_frame_piece_rect
#define FA struct mkd_frame_assets
#define FM struct mkd_frame_margins
#define E(...) (e && z ? (snprintf(e, z, __VA_ARGS__), 0) : 0)
#define VOK(w, h)                                                           \
        (isfinite(w) && isfinite(h) && (w) > 0 && (h) > 0 && (w) <= 8192 && \
         (h) <= 8192)
struct nm {
	char *name;
	FM m;
};
struct vec {
	void *d;
	size_t n, cap;
};
struct mkd_frame_assets {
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
		v->d = g;
		v->cap = nx;
	}
	if (!(dp = strdup(k)))
		return 0;
	sl = (char *)v->d + v->n++ * el;
	memset(sl, 0, el);
	*(char **)sl = dp;
	return sl;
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
		return mkd_bitmap_ctx(w, h, 0, 0);
	if (!(sp = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)))
		return 0;
	c = CGBitmapContextCreate(
		0, w, h, 16, w * 8, sp,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast |
			kCGBitmapByteOrder16Host);
	CGColorSpaceRelease(sp);
	return c;
}
static void
premul_to_rgba(const double v[4], double maxv, double rgba[4])
{
	int i;

	for (i = 0; i < 3; i++)
		rgba[i] = v[3] > 0.0 ? v[i] / v[3] : 0.0;
	rgba[3] = v[3] / maxv;
}
static int
compress_piece(FP *p, int is_mask, int is_center)
{
	CGImageRef im = p ? p->image : 0, res = 0;
	CGContextRef c, dc;
	const unsigned char *px;
	unsigned char *dst;
	size_t w, h, cw, ch, st, ds, bpp, nw, nh, tw, th, cy, x, y;
	int sr = 1, sc = 1;
	if (!im || !(w = CGImageGetWidth(im)) || !(h = CGImageGetHeight(im)) ||
	    w > 8192 || h > 8192)
		return is_center ? -1 : 0;
	if (is_mask && !is_center && !p->tile && w == 1 && h == 1 &&
	    CGImageGetBitsPerPixel(im) == 8)
		return 0;
	bpp = is_mask ? 1 : 4;
	cw = w;
	ch = h;
	if (is_center && !p->tile) {
		if (cw > 256)
			cw = 256;
		if (ch > 128)
			ch = 128;
	}
	if (!(c = piece_ctx(cw, ch, is_mask, 0)))
		return is_center ? -1 : 0;
	if (cw != w || ch != h)
		CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
	CGContextDrawImage(c, CGRectMake(0, 0, cw, ch), im);
	px = CGBitmapContextGetData(c);
	st = CGBitmapContextGetBytesPerRow(c);
	if (!is_mask) {
		int opq = 1;
		for (y = 0; opq && y < ch; y++)
			for (x = 0; x < cw; x++)
				if (px[y * st + x * 4 + 3] != 255) {
					opq = 0;
					break;
				}
		p->opaque = opq;
	}
	for (y = 1; sr && y < ch; y++)
		sr = !memcmp(px, px + y * st, cw * bpp);
	cy = sr ? 1 : ch;
	for (y = 0; sc && y < cy; y++)
		for (x = 1; sc && x < cw; x++)
			sc = !memcmp(px + y * st, px + y * st + x * bpp, bpp);
	if (is_center && sr && sc) {
		if (is_mask) {
			double m = px[0] ? 1.0 : 0.0;
			p->rgba[0] = p->rgba[1] = p->rgba[2] = m;
			p->rgba[3] = (double)px[0] / 255.0;
		} else {
			double v[4] = { px[0], px[1], px[2], px[3] };
			premul_to_rgba(v, 255.0, p->rgba);
		}
		p->solid = 1;
		CGImageRelease(im);
		p->image = 0;
		CGContextRelease(c);
		return 0;
	}
	if (p->tile) {
		if ((is_mask || CGImageGetBitsPerComponent(im) != 8) &&
		    (res = CGBitmapContextCreateImage(c))) {
			CGImageRelease(im);
			p->image = res;
		}
		CGContextRelease(c);
		return 0;
	}
	nw = sc ? 1 : cw;
	nh = sr ? 1 : ch;
	if (nw > 1 && nh == 1 && ch >= 2)
		nh = 2;
	tw = nw;
	th = nh;
	if (!is_center && !is_mask && tw > 512)
		tw = 512;
	if (tw < nw || th < nh) {
		if ((dc = piece_ctx(tw, th, is_mask, 0))) {
			CGContextSetInterpolationQuality(dc,
			                                 kCGInterpolationHigh);
			CGContextDrawImage(dc, CGRectMake(0, 0, tw, th), im);
			res = CGBitmapContextCreateImage(dc);
			CGContextRelease(dc);
		}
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
	           CGImageGetBitsPerComponent(im) != 8)
		res = CGBitmapContextCreateImage(c);
	if (res) {
		CGImageRelease(im);
		p->image = res;
	}
	CGContextRelease(c);
	return 0;
}
int
mkd_frame_manifest_walk(const char *dir,
                        int (*cb)(const struct mkd_manifest_entry *e,
                                  void *ctx),
                        void *ctx)
{
	char mf[PATH_MAX], tok[256], arg[256];
	FILE *fp;
	int rc = 0;

	if (!dir || !*dir || !cb ||
	    snprintf(mf, sizeof(mf), "%s/pieces.tsv", dir) >=
	            (int)sizeof(mf) ||
	    !(fp = fopen(mf, "r")))
		return -1;
	while (fscanf(fp, "%255s", tok) == 1) {
		struct mkd_manifest_entry ent = { 0 };

		if (!strcmp(tok, "tile") || !strcmp(tok, "frame")) {
			ent.kind = tok[0] == 'f' ? MKD_MANIFEST_FRAME :
			                           MKD_MANIFEST_TILE;
			if (fscanf(fp, "%255s %d", arg, &ent.flag) != 2) {
				rc = -1;
				break;
			}
			ent.name = arg;
		} else if (!strcmp(tok, "insets") || !strcmp(tok, "margins")) {
			ent.kind = tok[0] == 'm' ? MKD_MANIFEST_MARGINS :
			                           MKD_MANIFEST_INSETS;
			if (fscanf(fp, "%255s %lf %lf %lf %lf", arg,
			           &ent.vals[0], &ent.vals[1], &ent.vals[2],
			           &ent.vals[3]) != 5) {
				rc = -1;
				break;
			}
			ent.name = arg;
		} else {
			ent.kind = MKD_MANIFEST_PIECE;
			if (fscanf(fp, "%lf %lf", &ent.vals[0],
			           &ent.vals[1]) != 2 ||
			    strchr(tok, '/')) {
				rc = -1;
				break;
			}
			ent.name = tok;
		}
		if ((rc = cb(&ent, ctx)) != 0)
			break;
	}
	fclose(fp);
	return rc;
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
struct open_ctx {
	const char *dir, *only;
	const char *const *prefixes;
	size_t ol, np;
	FA *a;
	struct vec *td;
	int fd, comp;
};
static double
piece_dim(double v, int comp, int ctr)
{
	if ((comp || !ctr) && v > 0.0)
		return fmax(1.0, round(v));
	return comp ? round(v) : v;
}
static int
open_manifest_cb(const struct mkd_manifest_entry *ent, void *raw)
{
	struct open_ctx *c = raw;

	if (ent->kind == MKD_MANIFEST_TILE ||
	    ent->kind == MKD_MANIFEST_FRAME) {
		int isf = ent->kind == MKD_MANIFEST_FRAME;
		struct vec *dv = isf ? &c->a->composed : c->td;
		if (isf && ent->flag != 0 && ent->flag != 1)
			return -1;
		if (isf)
			c->comp = ent->flag;
		if (ent->flag && !vfind(dv, sizeof(char *), ent->name) &&
		    !vpush(dv, sizeof(char *), ent->name))
			return -2;
		if (isf && c->only && !strcmp(ent->name, c->only))
			c->fd = 1;
		return 0;
	}
	if (ent->kind == MKD_MANIFEST_INSETS)
		return 0;
	if (ent->kind == MKD_MANIFEST_MARGINS) {
		struct nm *nm = vfind(&c->a->margins, sizeof(*nm), ent->name);
		if (!nm &&
		    !(nm = vpush(&c->a->margins, sizeof(*nm), ent->name)))
			return -2;
		nm->m = (FM){ ent->vals[0], ent->vals[1], ent->vals[2],
		              ent->vals[3] };
		return 0;
	}
	{
		char png[PATH_MAX], pfx[256];
		CGImageRef im;
		const char *tok = ent->name;
		const char *s = !strncmp(tok, "mask-", 5) ? tok + 5 : tok;
		const char *da = strrchr(s, '-');
		size_t n = strlen(tok), pl = da ? (size_t)(da - s) : 0;
		int ctr = !strcmp(tok, "center") ||
		          (n > 7 && !strcmp(tok + n - 7, "-center"));
		int tiled;
		FP *p;

		if (c->ol && (strncmp(s, c->only, c->ol) || s[c->ol] != '-'))
			return 0;
		if (pl >= sizeof(pfx))
			pl = sizeof(pfx) - 1;
		memcpy(pfx, s, pl);
		pfx[pl] = '\0';
		if (c->prefixes && !match_prefixes(pfx, c->prefixes, c->np))
			return 0;
		tiled = ctr && vfind(c->td, sizeof(char *), pl ? pfx : s);
		if (snprintf(png, sizeof(png), "%s/%s.png", c->dir, tok) >=
		            (int)sizeof(png) ||
		    !(im = mkd_image_load(png)))
			return -1;
		if (!(p = vpush(&c->a->pieces, sizeof(*p), tok))) {
			CGImageRelease(im);
			return -2;
		}
		p->image = im;
		p->w = piece_dim(ent->vals[0], c->comp, ctr);
		p->h = piece_dim(ent->vals[1], c->comp, ctr);
		p->tile = tiled;
		if (compress_piece(p, !strncmp(tok, "mask-", 5), ctr) < 0)
			return -1;
		return 0;
	}
}
static FA *
open_impl(const char *dir, const char *only, const char *const *prefixes,
          size_t np, char *e, size_t z)
{
	char mf[PATH_MAX];
	FA *a;
	struct vec td = { 0 };
	struct open_ctx ctx;
	int rc;

	if (!dir || !*dir) {
		E("Missing panel dir");
		return (FA *)0;
	}
	if (snprintf(mf, sizeof(mf), "%s/pieces.tsv", dir) >=
	    (int)sizeof(mf)) {
		E("Missing piece manifest");
		return (FA *)0;
	}
	if (!(a = calloc(1, sizeof(*a)))) {
		E("Out of memory");
		return (FA *)0;
	}
	ctx = (struct open_ctx){
		.dir = dir,
		.only = only,
		.prefixes = prefixes,
		.ol = only ? strlen(only) : 0,
		.np = np,
		.a = a,
		.td = &td,
		.fd = !only || !*only || !strcmp(only, "shadow"),
		.comp = 1,
	};
	rc = mkd_frame_manifest_walk(dir, open_manifest_cb, &ctx);
	vfree(&td, sizeof(char *));
	if (rc == -2) {
		E("Out of memory");
		mkd_frame_assets_close(a);
		return NULL;
	}
	if (rc != 0 || !ctx.fd) {
		FILE *chk = fopen(mf, "r");
		if (chk) {
			fclose(chk);
			E("Malformed or missing frame asset");
		} else {
			E("Missing piece manifest");
		}
		mkd_frame_assets_close(a);
		return NULL;
	}
	if (e && z)
		e[0] = 0;
	return a;
}
FA *
mkd_frame_assets_open_side(const char *dir, const char *only, char *e,
                            size_t z)
{
	return open_impl(dir, only, 0, 0, e, z);
}
FA *
mkd_frame_assets_open_prefixes(const char *dir, const char *const *prefixes,
                                size_t n, char *e, size_t z)
{
	return open_impl(dir, 0, prefixes, n, e, z);
}
FA *
mkd_frame_assets_open(const char *d, char *e, size_t z)
{
	return open_impl(d, 0, 0, 0, e, z);
}
int
mkd_frame_assets_margins(const FA *a, const char *p, FM *o)
{
	const struct nm *n = a ? vfind(&a->margins, sizeof(*n), p) : 0;
	if (!n)
		return 0;
	if (o)
		*o = n->m;
	return 1;
}
int
mkd_frame_assets_composed(const FA *a, const char *s)
{
	return a && vfind(&a->composed, sizeof(char *), s) != 0;
}
void
mkd_frame_assets_close(FA *a)
{
	FP *ps;
	size_t i;
	if (!a)
		return;
	for (ps = a->pieces.d, i = 0; i < a->pieces.n; i++)
		if (ps[i].image)
			CGImageRelease(ps[i].image);
	vfree(&a->pieces, sizeof(*ps));
	vfree(&a->margins, sizeof(struct nm));
	vfree(&a->composed, sizeof(char *));
	free(a);
}
const FP *
mkd_frame_assets_find(const FA *a, const char *n)
{
	return a ? vfind(&a->pieces, sizeof(FP), n) : 0;
}
unsigned
mkd_frame_assets_present_borders(const FA *a, const char *pfx)
{
	static const uint8_t bt[4] = { MKD_BORDER_TOP, MKD_BORDER_BOTTOM,
	                               MKD_BORDER_LEFT, MKD_BORDER_RIGHT };
	char nm[256];
	unsigned found = 0;
	int i;

	if (!a || !pfx || !*pfx)
		return 0;
	for (i = 0; i < 4; i++)
		if (snprintf(nm, sizeof(nm), "%s-%s", pfx, pn[i + 1]) <
		            (int)sizeof(nm) &&
		    mkd_frame_assets_find(a, nm))
			found |= bt[i];
	return found;
}
static void
lookup_parts(const FA *a, const char *pfx, const FP *out[9])
{
	char nm[256];
	int i;

	for (i = 0; i < 9; i++) {
		snprintf(nm, sizeof(nm), "%s-%s", pfx, pn[i]);
		out[i] = mkd_frame_assets_find(a, nm);
	}
}
int
mkd_frame_assets_resolve(const FA *a, const char *side,
                         struct mkd_frame_resolved *out)
{
	char pfx[256];

	if (!a || !side || !*side || !out)
		return 0;
	memset(out, 0, sizeof(*out));
	lookup_parts(a, side, out->parts);
	out->composed = mkd_frame_assets_composed(a, side);
	if (out->composed) {
		snprintf(pfx, sizeof(pfx), "mask-%s", side);
		lookup_parts(a, pfx, out->mask);
	}
	return out->parts[0] != NULL;
}
static const FP *
need_p(const FA *a, const char *pfx, const char *pt, char *e, size_t z)
{
	char nm[256];
	const FP *p;
	snprintf(nm, 256, "%s-%s", pfx, pt);
	if ((p = mkd_frame_assets_find(a, nm)))
		return p;
	E("Missing %s", nm);
	return NULL;
}
CGContextRef
mkd_frame_context(size_t w, size_t h)
{
	CGContextRef c = mkd_image_rgba_ctx(0, w, h);
	if (c)
		CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
	return c;
}
static void
mkd_frame_draw_piece(CGContextRef c, const FP *p, CGRect t, double h,
                     double sc)
{
	CGRect d = CGRectMake(t.origin.x * sc,
	                      (h - t.origin.y - t.size.height) * sc,
	                      t.size.width * sc, t.size.height * sc);
	double x, y;
	if (p->solid) {
		CGContextSetRGBFillColor(c, p->rgba[0], p->rgba[1], p->rgba[2],
		                         p->rgba[3]);
		CGContextFillRect(c, d);
		return;
	}
	if (!p->tile) {
		CGContextDrawImage(c, d, p->image);
		return;
	}
	if (p->w <= 0 || p->h <= 0)
		return;
	CGContextSaveGState(c);
	CGContextClipToRect(c, d);
	for (y = 0; y < t.size.height; y += p->h)
		for (x = 0; x < t.size.width; x += p->w)
			CGContextDrawImage(
				c,
				CGRectMake((t.origin.x + x) * sc,
				           (h - (t.origin.y + y) - p->h) * sc,
				           p->w * sc, p->h * sc),
				p->image);
	CGContextRestoreGState(c);
}
static int
res_parts_from(const FP *const src[9], const char *pfx, double w, double h,
               unsigned bdr, FR out[9], char *e, size_t z)
{
	static const uint8_t bt[4] = { 4, 8, 1, 2 }, ix[4] = { 3, 4, 1, 2 };
	double ed[4] = { 0 }, l, r, t, b, cw, ch;
	int i;
	memset(out, 0, sizeof(*out) * 9);
	for (i = 0; i < 4; i++)
		if (bdr & bt[i]) {
			const FP *p = src[ix[i]];
			if (!p)
				return pfx ? E("Missing %s-%s", pfx,
				               pn[ix[i]]) :
				             E("Missing %s", pn[ix[i]]);
			ed[i] = i >= 2 ? p->h : p->w;
		}
	l = ed[0];
	r = ed[1];
	t = ed[2];
	b = ed[3];
	cw = w - l - r;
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
			const FP *p;
			if (!ok[i])
				continue;
			p = src[i];
			if (!p && i < 5)
				return pfx ? E("Missing %s-%s", pfx, pn[i]) :
				             E("Missing %s", pn[i]);
			if (p)
				out[i] = (FR){ p, g[i][0], g[i][1], g[i][2],
				               g[i][3] };
		}
	}
	return 1;
}
static int
res_parts(const FA *a, const char *pfx, double w, double h, unsigned bdr,
          FR out[9], char *e, size_t z)
{
	const FP *src[9];

	lookup_parts(a, pfx, src);
	return res_parts_from(src, pfx, w, h, bdr, out, e, z);
}
int
mkd_frame_layout_resolved(const struct mkd_frame_resolved *r, double w,
                          double h, unsigned bdr, FR out[9], FR mask[9],
                          char *e, size_t z)
{
	FR tmp[9];

	if (!r || !out || !VOK(w, h))
		return E("Invalid frame layout args");
	if (!res_parts_from(r->parts, NULL, w, h, bdr, out, e, z))
		return 0;
	if (r->composed) {
		out[0].x = out[0].y = 0;
		out[0].w = w;
		out[0].h = h;
		if (!res_parts_from(r->mask, NULL, w, h, bdr,
		                    mask ? mask : tmp, e, z))
			return 0;
	} else if (mask)
		memset(mask, 0, sizeof(*mask) * 9);
	if (e && z)
		e[0] = 0;
	return 1;
}
int
mkd_frame_assets_layout(const FA *a, const char *s, double w, double h,
                        unsigned bdr, FR out[9], int *co, FR mask[9], char *e,
                        size_t z)
{
	FR tmp[9];
	int comp;
	if (!a || !s || !*s || !out || !VOK(w, h))
		return E("Invalid frame layout args");
	if (!res_parts(a, s, w, h, bdr, out, e, z))
		return 0;
	comp = mkd_frame_assets_composed(a, s);
	if (co)
		*co = comp;
	if (comp) {
		char pfx[256];
		out[0].x = out[0].y = 0;
		out[0].w = w;
		out[0].h = h;
		snprintf(pfx, 256, "mask-%s", s);
		if (!res_parts(a, pfx, w, h, bdr, mask ? mask : tmp, e, z))
			return 0;
	} else if (mask)
		memset(mask, 0, sizeof(*mask) * 9);
	if (e && z)
		e[0] = 0;
	return 1;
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
		if (sn && i >= 5)
			r = CGRectMake(round(r.origin.x * sc) / sc,
			               round(r.origin.y * sc) / sc,
			               ceil(r.size.width * sc) / sc,
			               ceil(r.size.height * sc) / sc);
		mkd_frame_draw_piece(c, ps[i].piece, r, h, sc);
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
	if (!a || !s || !*s || !VOK(w, h) || (sc != 1 && sc != 2)) {
		E("Invalid panel geometry");
		return (CGImageRef)0;
	}
	if (md == 2 && !mkd_frame_assets_composed(a, s))
		md = 1;
	if (md == 2 && !(msk = render_impl(a, s, w, h, sc, bdr, 0, e, z)))
		return 0;
	if (!md)
		snprintf(pfx, 256, "mask-%s", s);
	if (!res_parts(a, !md ? pfx : s, w, h, bdr, ps, e, z)) {
		if (msk)
			CGImageRelease(msk);
		return (CGImageRef)0;
	}
	pw = (size_t)lround(w * sc);
	ph = (size_t)lround(h * sc);
	if (!(c = !md ? piece_ctx(pw, ph, 1, 0) : mkd_frame_context(pw, ph))) {
		if (msk)
			CGImageRelease(msk);
		E("Cannot alloc panel image");
		return (CGImageRef)0;
	}
	if (!md) {
		CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
		draw_ps(c, ps, 0, 0, h, sc);
	} else if (md == 1) {
		if (ps[0].piece)
			mkd_frame_draw_piece(
				c, ps[0].piece,
				CGRectMake(ps[0].x, ps[0].y, ps[0].w, ps[0].h),
				h, sc);
		CGContextSetBlendMode(c, kCGBlendModeCopy);
		draw_ps(c, ps, 1, 1, h, sc);
	} else {
		CGContextSaveGState(c);
		CGContextClipToMask(c, CGRectMake(0, 0, pw, ph), msk);
		mkd_frame_draw_piece(c, ps[0].piece, CGRectMake(0, 0, w, h), h,
		                     sc);
		CGContextRestoreGState(c);
		CGImageRelease(msk);
		draw_ps(c, ps, 1, 0, h, sc);
	}
	out = CGBitmapContextCreateImage(c);
	CGContextRelease(c);
	if (!out)
		E("Cannot create panel image");
	return out;
}
#define RFN(nm, md)                                                   \
        CGImageRef nm(const FA *a, const char *s, double w, double h, \
                      double sc, unsigned b, char *e, size_t z)       \
        {                                                             \
                return render_impl(a, s, w, h, sc, b, md, e, z);      \
        }
RFN(mkd_frame_assets_render_mask, 0)
RFN(mkd_frame_assets_render_frame, 1)
RFN(mkd_frame_assets_render_borders, 2)
CGImageRef
mkd_frame_assets_render(const FA *a, const char *s, double w, double h,
                        double sc, double *xp, double *yp, char *e, size_t z)
{
	const FP *pl, *pr, *pt, *pb;
	if (!a || !s || !*s) {
		E("Missing assets");
		return (CGImageRef)0;
	}
	if (!(pl = need_p(a, s, "left", e, z)) ||
	    !(pr = need_p(a, s, "right", e, z)) ||
	    !(pt = need_p(a, s, "top", e, z)) ||
	    !(pb = need_p(a, s, "bottom", e, z)))
		return 0;
	if (xp)
		*xp = fmax(pl->w, pr->w);
	if (yp)
		*yp = fmax(pt->h, pb->h);
	return render_impl(a, s, w, h, sc, 15, 2, e, z);
}
int
mkd_frame_save_png(CGImageRef im, const char *p, char *e, size_t z)
{
	return !im || !p || !*p || mkd_image_write_png(im, p) < 0 ?
	               E("PNG export failed") :
	               1;
}
