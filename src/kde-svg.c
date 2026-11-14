/* KDE Plasma/Aurorae SVG rendering with librsvg and cairo. */
#define _POSIX_C_SOURCE 200809L
#include <librsvg/rsvg.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "kde-core.h"
#include "kde-svg.h"
#include "util.h"
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define SUB(b, id) SN((b), (id)[0] == '#' ? "%s" : "#%s", (id))
#define CL01(v) (!((v) > 0.f) ? 0.f : ((v) >= 1.f ? 1.f : (v)))
#define CLN(v, m) ((v) < 0 ? 0 : (v) > (m) ? (m) : (v))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define FE(e, c, ...) (((e) && (c) ? snprintf((e), (c), __VA_ARGS__) : 0), 0)
#define KS struct kde_svg
#define KR struct kde_rect
#define B32(d, v) (d[0] = v >> 24, d[1] = v >> 16, d[2] = v >> 8, d[3] = v)
#define R0(c)  \
        if (c) \
        return 0
#define RV(c, v) \
        if (c)   \
        return (v)
#define SW(x) (nx = (x), free(buf), buf = nx)
struct kde_crop {
	pthread_mutex_t lk;
	KR r;
	RsvgHandle *h;
};
struct kde_svg {
	RsvgHandle *h;
	RsvgRectangle vp, vb;
	int hvb, par;
	char *xml;
	size_t len;
	struct kde_crop *crop;
};
static KS *
open_svg(const char *pa, const char *css, int qt4)
{
	GError *e = 0;
	char *buf, *nx;
	const char *rp, *gt, *vs, *ve;
	size_t len = 0;
	RsvgHandle *h;
	KS *s;
	gboolean hw = 0, hh = 0, hv = 0;
	RsvgLength lw, lh;
	RsvgRectangle vb = { 0 };
	gdouble pw = 0, ph = 0;
	RV(!(buf = kde_read_gz(pa, 0, &len)) || !len, (free(buf), (KS *)0));
	I(css && *css &&
	          (strstr(buf, "current-color-scheme") ||
	           strstr(buf, "ColorScheme-")),
	  SW(kde_svg_apply_css(buf, len, css, 0, &len)));
	I(buf && qt4 && strstr(buf, "<pattern"),
	  SW(kde_svg_strip_qt4(buf, len, &len)));
	I(buf && strstr(buf, "<image"),
	  SW(kde_svg_normalize_images(buf, len, &len)));
	RV(!buf || !len ||
	           !(h = rsvg_handle_new_from_data((const guint8 *)buf, len,
	                                           &e)),
	   (free(buf), g_clear_error(&e), (KS *)0));
	rsvg_handle_set_dpi(h, 96.);
	s = emalloc(sizeof(*s));
	s->h = h;
	s->xml = buf;
	s->len = len;
	s->crop = ecalloc(1, sizeof(*s->crop));
	pthread_mutex_init(&s->crop->lk, NULL);
	s->par = (rp = kde_svg_root_tag(buf, len, &gt)) &&
	         kde_svg_find_attr(rp, gt, "preserveAspectRatio", &vs, &ve) &&
	         ve - vs == 4 && !memcmp(vs, "none", 4);
	rsvg_handle_get_intrinsic_dimensions(h, &hw, &lw, &hh, &lh, &hv, &vb);
	s->hvb = !!hv;
	s->vb = vb;
	I(!rsvg_handle_get_intrinsic_size_in_pixels(h, &pw, &ph) || pw <= 0 ||
	          ph <= 0,
	  (pw = ph = hv && vb.width > 0 && vb.height > 0 ? vb.width : 100,
	   I(hv && vb.width > 0 && vb.height > 0, ph = vb.height)));
	return s->vp = (RsvgRectangle){ 0, 0, pw, ph }, s;
}
KS *
kde_svg_open_css(const char *p, const char *c)
{
	return open_svg(p, c, 0);
}
KS *
kde_svg_open_icon(const char *p, const char *c)
{
	return open_svg(p, c, 1);
}
void
kde_svg_init_threads(void)
{
	(void)rsvg_handle_get_type();
}
KS *
kde_svg_open_theme_layered(const char *in, const char *rel, const char *dd_ov,
                           const char *pcol, const char *scol, const char *acc)
{
	char *dd = kde_data_dir(dd_ov), *sp = 0, *pp = 0, *sg = 0, *css;
	char p[PATH_MAX];
	const char *es = scol && *scol ? scol : getenv("MKD_COLOR_SCHEME"),
		   *r;
	struct vec ch = { 0 };
	KS *svg;
	size_t i;
	I(es && *es && !(sp = kde_find_color_scheme(es, dd)) && scol && *scol,
	  sp = copy_string(scol));
	I(pcol && *pcol, pp = kde_resolve_color_path(pcol, dd));
	if (mkd_stat_is(in, S_IFREG))
		sg = copy_string(in);
	else {
		kde_theme_chain(in, dd_ov, &ch);
		for (i = 0; i < ch.n * 4 && !sg; i++)
			r = i & 2 ? (mkd_starts(rel, "solid/") ? rel + 6 :
			                                          0) :
			            rel,
			I(r && (SN(p, "%s/%s.%s", ch.v[i / 4], r,
			           i & 1 ? "svg" : "svgz"),
			        mkd_stat_is(p, S_IFREG)),
			  sg = copy_string(p));
		I(!sg, die("missing %s.svg[z] in theme chain", rel));
		I(!pp, pp = kde_pick_theme_colors(&ch, sp != 0));
		vfree(&ch);
	}
	css = kde_stylesheet(pp, sp, acc, dd_ov, 0);
	svg = open_svg(sg, css, 0);
	free(css);
	free(dd);
	I(!svg, die("cannot open %s", sg));
	free(sg);
	free(pp);
	free(sp);
	return svg;
}
void
kde_svg_close(KS *s)
{
	if (!s)
		return;
	if (s->crop) {
		if (s->crop->h)
			g_object_unref(s->crop->h);
		pthread_mutex_destroy(&s->crop->lk);
		free(s->crop);
	}
	if (s->h)
		g_object_unref(s->h);
	free(s->xml);
	free(s);
}
int
kde_svg_has(const KS *s, const char *id)
{
	char sub[512];
	R0(!s || !id || !*id);
	SUB(sub, id);
	return !!rsvg_handle_has_sub(s->h, sub);
}
int
kde_svg_bounds(const KS *s, const char *id, KR *out)
{
	char sub[512];
	GError *e = 0;
	RsvgRectangle ink = { 0 }, lg = { 0 };
	R0(!s || !id || !*id);
	SUB(sub, id);
	RV(!rsvg_handle_get_geometry_for_layer(s->h, sub, &s->vp, &ink, &lg,
	                                       &e),
	   (g_clear_error(&e), 0));
	return I(out, *out = ((KR){ lg.x, lg.y, lg.width, lg.height })), 1;
}
static int
rlayer(RsvgHandle *h, const RsvgRectangle *vp, cairo_t *cr, const char *sub,
       KR d, double sx, double sy, double ox, double oy)
{
	GError *e = 0;
	gboolean ok;
	cairo_save(cr);
	cairo_translate(cr, d.x, d.y);
	cairo_scale(cr, sx, sy);
	cairo_translate(cr, -ox, -oy);
	ok = rsvg_handle_render_layer(h, cr, sub, vp, &e);
	cairo_restore(cr);
	g_clear_error(&e);
	return !!ok;
}
static int
paint_fit(const KS *s, cairo_t *cr, const char *sub, KR r, KR d)
{
	double sx = d.w / r.w, sy = d.h / r.h, sw = s->vp.width,
	       sh = s->vp.height;
	double bw = s->vb.width, bh = s->vb.height, vx, vy, ox, oy;
	RsvgRectangle cvp = { 0, 0, r.w, r.h };
	KR u = r;
	size_t plen = 0;
	char *pat;
	int fit, full_vp, aligned;

	fit = (sw <= 0 || sx * sw <= 16384.) && (sh <= 0 || sy * sh <= 16384.);
	full_vp = fabs(r.x) <= 1e-6 && fabs(r.y) <= 1e-6 &&
	          fabs(r.w - sw) <= 1e-6 && fabs(r.h - sh) <= 1e-6 &&
	          (!s->hvb || s->par ||
	           (bw > 0 && bh > 0 && sw > 0 && sh > 0 &&
	            fabs(sw / bw - sh / bh) <= 1e-6));
	aligned = (sw <= 0 || sx * sw <= 4096.) &&
	          (sh <= 0 || sy * sh <= 4096.) &&
	          fabs(d.x - round(d.x)) <= 1e-3 &&
	          fabs(d.y - round(d.y)) <= 1e-3 &&
	          fabs(r.x * sx - round(r.x * sx)) <= 1e-3 &&
	          fabs(r.y * sy - round(r.y * sy)) <= 1e-3;
	if (fit &&
	    ((round(sx) >= 1 && round(sy) >= 1 &&
	      fabs(sx - round(sx)) <= 1e-3 && fabs(sy - round(sy)) <= 1e-3) ||
	     full_vp || aligned))
		return rlayer(s->h, &s->vp, cr, sub, d, sx, sy, r.x, r.y);
	if (s->crop) {
		RsvgHandle *cached = 0;
		pthread_mutex_lock(&s->crop->lk);
		if (s->crop->h && s->crop->r.x == r.x && s->crop->r.y == r.y &&
		    s->crop->r.w == r.w && s->crop->r.h == r.h)
			cached = g_object_ref(s->crop->h);
		pthread_mutex_unlock(&s->crop->lk);
		if (cached) {
			int hit =
				rlayer(cached, &cvp, cr, sub, d, sx, sy, 0, 0);
			g_object_unref(cached);
			if (hit)
				return 1;
		}
	}
	if (s->hvb && bw > 0 && bh > 0 && sw > 0 && sh > 0) {
		vx = sw / bw;
		vy = sh / bh;
		ox = oy = 0;
		if (!s->par && fabs(vx - vy) > 1e-6) {
			vx = vy = fmin(vx, vy);
			ox = (sw - bw * vx) / 2.;
			oy = (sh - bh * vy) / 2.;
		}
		u = (KR){ s->vb.x + (r.x - ox) / vx, s->vb.y + (r.y - oy) / vy,
		          r.w / vx, r.h / vy };
	}
	if ((pat = kde_svg_patch_viewport(s->xml, s->len, r, u, &plen))) {
		GError *e = 0;
		RsvgHandle *ch = rsvg_handle_new_from_data((const guint8 *)pat,
		                                           plen, &e);
		int ok = 0;
		free(pat);
		g_clear_error(&e);
		if (ch) {
			rsvg_handle_set_dpi(ch, 96.);
			ok = rlayer(ch, &cvp, cr, sub, d, sx, sy, 0, 0);
			if (ok && s->crop) {
				pthread_mutex_lock(&s->crop->lk);
				if (s->crop->h)
					g_object_unref(s->crop->h);
				s->crop->h = ch;
				s->crop->r = r;
				pthread_mutex_unlock(&s->crop->lk);
			} else {
				g_object_unref(ch);
			}
		}
		RV(ok, 1);
	}
	return rlayer(s->h, &s->vp, cr, sub, d, sx, sy, r.x, r.y);
}
static void
unpremul(const float p[4], float u[4])
{
	float a = CL01(p[3]);
	int c;
	for (u[3] = a < .5f / 65535.f ? 0 : a, c = 0; c < 3; c++)
		u[c] = u[3] ? CL01(p[c] / p[3]) : 0;
}
static int
flt_is_argb32_exact(const float *sp, int ss, int w, int h)
{
	int y, x, c;
	const float *sr;
	float u[4], a8, f;

	for (y = 0; y < h; y++, sp += ss)
		for (sr = sp, x = 0; x < w; x++, sr += 4) {
			unpremul(sr, u);
			a8 = u[3] * 255.f;
			if (a8 > 1e-3f && a8 < 254.999f)
				return 0;
			if (a8 >= 254.999f)
				for (c = 0; c < 3; c++) {
					f = u[c] * 255.f;
					if (fabsf(f - roundf(f)) > 1e-3f)
						return 0;
				}
		}
	return 1;
}
static cairo_surface_t *
to_argb32(cairo_surface_t *src, int w, int h, int exact_only)
{
	cairo_surface_t *dst;
	int ss = cairo_image_surface_get_stride(src) / (int)sizeof(float);
	int ds, x, y, c, a, v;
	const float *sp, *sr;
	unsigned char *dp, *dr;
	float u[4], f, a8;
	uint32_t out;

	cairo_surface_flush(src);
	sp = (const float *)cairo_image_surface_get_data(src);
	if (exact_only && !flt_is_argb32_exact(sp, ss, w, h))
		return 0;
	dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
	RV(cairo_surface_status(dst) != CAIRO_STATUS_SUCCESS,
	   (cairo_surface_destroy(dst), (cairo_surface_t *)0));
	ds = cairo_image_surface_get_stride(dst);
	dp = cairo_image_surface_get_data(dst);
	for (y = 0; y < h; y++, sp += ss, dp += ds) {
		for (sr = sp, dr = dp, x = 0; x < w; x++, sr += 4, dr += 4) {
			unpremul(sr, u);
			a8 = u[3] * 255.f;
			a = CLN((int)lroundf(a8), 255);
			if (a) {
				out = (uint32_t)a << 24;
				for (c = 0; c < 3; c++) {
					f = u[c] * 255.f;
					v = CLN((int)lroundf(f), 255);
					out |= (uint32_t)((v * a + 127) / 255)
					       << (16 - c * 8);
				}
			} else {
				out = 0;
			}
			memcpy(dr, &out, 4);
		}
	}
	cairo_surface_mark_dirty(dst);
	return dst;
}
static int
wchunk(FILE *fp, const char ty[4], const unsigned char *d, size_t n)
{
	unsigned char hdr[8], tl[4];
	uLong crc = crc32(crc32(0, 0, 0), (const Bytef *)ty, 4);
	R0(n > 0x7fffffffU);
	B32(hdr, (uint32_t)n);
	memcpy(hdr + 4, ty, 4);
	I(n, crc = crc32(crc, d, (uInt)n));
	B32(tl, (uint32_t)crc);
	return fwrite(hdr, 1, 8, fp) == 8 &&
	       (!n || fwrite(d, 1, n, fp) == n) && fwrite(tl, 1, 4, fp) == 4;
}
static cairo_surface_t *
render_flt(const KS *s, const char *sub, KR r, KR dst, int pw, int ph, int mir)
{
	cairo_surface_t *fs =
		cairo_image_surface_create(CAIRO_FORMAT_RGBA128F, pw, ph);
	cairo_t *cr;
	int ok, y, x, c, ss;
	float *d, *a, *b, t;
	RV(cairo_surface_status(fs) != CAIRO_STATUS_SUCCESS,
	   (cairo_surface_destroy(fs), (cairo_surface_t *)0));
	cr = cairo_create(fs);
	ok = paint_fit(s, cr, sub, r, dst);
	RV((cairo_destroy(cr), !ok),
	   (cairo_surface_destroy(fs), (cairo_surface_t *)0));
	RV(!mir, fs);
	cairo_surface_flush(fs);
	d = (float *)cairo_image_surface_get_data(fs);
	ss = cairo_image_surface_get_stride(fs) / (int)sizeof(float);
	for (y = 0; y < ph; y++, d += ss)
		for (x = 0; x < pw / 2; x++)
			for (a = d + x * 4, b = d + (pw - 1 - x) * 4, c = 0;
			     c < 4; c++) {
				t = a[c];
				a[c] = b[c];
				b[c] = t;
			}
	cairo_surface_mark_dirty(fs);
	return fs;
}
int
kde_svg_paint(const KS *s, cairo_t *cr, const char *id, KR d)
{
	KR r;
	char sub[512];
	cairo_surface_t *fs, *as;
	int tw, th;
	R0(!s || !cr || !id || !*id || d.w <= 0 || d.h <= 0 ||
	   !kde_svg_bounds(s, id, &r) || r.w <= 0 || r.h <= 0);
	SUB(sub, id);
	tw = (int)ceil(d.w);
	th = (int)ceil(d.h);
	if (tw >= 1 && tw <= 4096 && th >= 1 && th <= 4096 &&
	    (fs = render_flt(s, sub, r, (KR){ 0, 0, d.w, d.h }, tw, th, 0))) {
		RV((as = to_argb32(fs, tw, th, 0)),
		   (cairo_save(cr), cairo_set_source_surface(cr, as, d.x, d.y),
		    cairo_paint(cr), cairo_restore(cr),
		    cairo_surface_destroy(as), cairo_surface_destroy(fs), 1));
		cairo_surface_destroy(fs);
	}
	return paint_fit(s, cr, sub, r, d);
}
int
kde_svg_render_png_bounds(const KS *s, const char *id, KR r, int w, int h,
                          const char *out, int mir, const KR *tgt)
{
	int pw = w > 1 ? w : 1, ph = h > 1 ? h : 1, ok = 0, ss, x, y, c;
	KR d;
	char sub[512];
	cairo_surface_t *fs, *as = 0;
	const float *sp;
	unsigned char *raw = 0, *zb = 0, *dst, ihdr[13] = { 0 },
		      *h4 = ihdr + 4;
	size_t rl = 1 + (size_t)pw * 8, rlen = (size_t)ph * rl;
	uLongf zl = compressBound((uLong)rlen);
	float u[4];
	long q;
	FILE *fp;
	R0(!s || !id || !*id || !out || r.w <= 0 || r.h <= 0);
	d = tgt ? *tgt : (KR){ 0, 0, pw, ph };
	R0(d.w <= 0 || d.h <= 0 ||
	   (SUB(sub, id), !(fs = render_flt(s, sub, r, d, pw, ph, mir))));
	if ((as = to_argb32(fs, pw, ph, 1)))
		ok = cairo_surface_write_to_png(as, out) ==
		     CAIRO_STATUS_SUCCESS;
	else if (pw <= 16384 && ph <= 16384 && rlen <= 0x7fffffffU &&
	         zl <= 0x7fffffffU && (raw = malloc(rlen))) {
		cairo_surface_flush(fs);
		sp = (const float *)cairo_image_surface_get_data(fs);
		ss = cairo_image_surface_get_stride(fs) / (int)sizeof(float);
		for (y = 0; y < ph; y++)
			for (dst = raw + (size_t)y * rl, *dst++ = 0, x = 0;
			     x < pw; x++, dst += 8)
				for (unpremul(sp + y * ss + x * 4, u), c = 0;
				     c < 4; c++) {
					q = CLN(lround(CL01(u[c]) * 65535.),
					        65535);
					dst[c * 2] = (unsigned char)(q >> 8);
					dst[c * 2 + 1] = (unsigned char)q;
				}
		B32(ihdr, (uint32_t)pw);
		B32(h4, (uint32_t)ph);
		ihdr[8] = 16;
		ihdr[9] = 6;
		if ((zb = malloc((size_t)zl)) &&
		    compress2(zb, &zl, raw, (uLong)rlen,
		              Z_DEFAULT_COMPRESSION) == Z_OK &&
		    (fp = fopen(out, "wb"))) {
			ok = fwrite("\211PNG\r\n\32\n", 1, 8, fp) == 8 &&
			     wchunk(fp, "IHDR", ihdr, 13) &&
			     wchunk(fp, "sRGB", (const unsigned char *)"",
			            1) &&
			     wchunk(fp, "IDAT", zb, (size_t)zl) &&
			     wchunk(fp, "IEND", 0, 0);
			I(!(ok = !fclose(fp) && ok), unlink(out));
		}
		free(zb);
		free(raw);
	}
	I(as, cairo_surface_destroy(as));
	cairo_surface_destroy(fs);
	return ok;
}
int
kde_svg_render_png(const KS *s, const char *id, int w, int h, const char *out,
                   int mir, const KR *tgt)
{
	KR r;
	R0(!s || !id || !*id || !out || !kde_svg_bounds(s, id, &r));
	return kde_svg_render_png_bounds(s, id, r, w, h, out, mir, tgt);
}
int
kde_svg_render_doc_png(const KS *s, int sz, const char *out, char *e, size_t n)
{
	cairo_surface_t *sf;
	cairo_t *cr;
	RsvgRectangle vp = { 0, 0, sz, sz };
	GError *ge = 0;
	cairo_status_t st;
	gboolean ok;
	RV(!s || sz <= 0 || !out || !*out,
	   FE(e, n, "invalid render arguments"));
	RV(cairo_surface_status(sf = cairo_image_surface_create(
					CAIRO_FORMAT_ARGB32, sz, sz)) !=
	           CAIRO_STATUS_SUCCESS,
	   (cairo_surface_destroy(sf), FE(e, n, "cannot allocate surface")));
	cr = cairo_create(sf);
	I(!s->hvb && s->vp.width > 0 && s->vp.height > 0,
	  (cairo_scale(cr, sz / s->vp.width, sz / s->vp.height),
	   vp.width = s->vp.width, vp.height = s->vp.height));
	ok = rsvg_handle_render_document(s->h, cr, &vp, &ge);
	cairo_destroy(cr);
	RV(!ok,
	   (FE(e, n, "%s", ge && ge->message ? ge->message : "render failed"),
	    g_clear_error(&ge), cairo_surface_destroy(sf), 0));
	st = cairo_surface_write_to_png(sf, out);
	cairo_surface_destroy(sf);
	return st == CAIRO_STATUS_SUCCESS ?
	               1 :
	               FE(e, n, "cannot write %s: %s", out,
	                  cairo_status_to_string(st));
}
int
kde_svg_render_icon(const char *p, const char *css, int sz, const char *out,
                    char *e, size_t n)
{
	KS *s = open_svg(p, css, 1);
	int ok;
	RV(!s, FE(e, n, "cannot open %s", p ? p : "(null)"));
	ok = kde_svg_render_doc_png(s, sz, out, e, n);
	kde_svg_close(s);
	return ok;
}
static double
kde_svg_hint(const KS *s, const char *pfx, const char *edge, const char *kind,
             int vert, double dflt)
{
	char id[128];
	KR r;
	SN(id, "%shint-%s-%s", pfx, edge, kind);
	RV(kde_svg_bounds(s, id, &r) ||
	           (!strcmp(kind, "margin") &&
	            (SN(id, "%s%s", pfx, edge), kde_svg_bounds(s, id, &r))),
	   vert ? r.h : r.w);
	return dflt;
}
void
kde_svg_write_hints(FILE *tsv, const KS *s, const char *row, const char *lb,
                    const char *pfx, const char *kind, double dflt)
{
	static const char *const ed[4] = { "left", "top", "right", "bottom" };
	int i;
	for (fprintf(tsv, "%s\t%s", row, lb), i = 0; i < 4; i++)
		fprintf(tsv, "\t%g",
		        kde_svg_hint(s, pfx, ed[i], kind, i & 1, dflt));
	fputc('\n', tsv);
}
int
kde_svg_export_piece(const KS *s, FILE *tsv, const char *dir, const char *oid,
                     const char *sid, int w, int h, int mir)
{
	char png[PATH_MAX];
	KR b;
	R0(!kde_svg_bounds(s, sid, &b) || b.w <= 0 || b.h <= 0);
	SN(png, "%s/%s.png", dir, oid);
	I(!kde_svg_render_png_bounds(
		  s, sid, b, w > 0 ? w : (int)lround(b.w * 2),
		  h > 0 ? h : (int)lround(b.h * 2), png, mir, 0),
	  die("cannot render %s", png));
	fprintf(tsv, "%s\t%g\t%g\n", oid, b.w, b.h);
	return 1;
}
void
kde_svg_export_frame(const KS *s, FILE *tsv, const char *dir, const char *lb,
                     const char *pfx, int cw, int ch, int am)
{
	static const char *const ps[9] = {
		"center",  "top",      "bottom",     "left",       "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	char mk[64], pr[128], id[128], fr[128], pp[128];
	int hm, comp, tile, i, j, k, mir, w, h;
	hm = (SN(pr, "mask-%scenter", pfx), kde_svg_has(s, pr)) ?
	             (SN(mk, "mask-%s", pfx), 1) :
	     am && kde_svg_has(s, "mask-center") ? (SN(mk, "mask-"), 1) :
	                                           (SN(mk, "%s", pfx), 0);
	comp = hm &&
	       (SN(pr, "%shint-compose-over-border", pfx), kde_svg_has(s, pr));
	tile = kde_svg_has(s, "hint-tile-center") ||
	       (SN(pr, "%shint-tile-center", pfx), kde_svg_has(s, pr));
	fprintf(tsv, "frame\t%s\t%d\n", lb, !!comp);
	I(tile, fprintf(tsv, "tile\t%s\t1\n", lb));
	for (i = 0; i < (am || comp ? 18 : 9); i++) {
		j = i / 9;
		k = i % 9;
		mir = 0;
		w = (!k && !tile) || k == 1 || k == 2 ? cw : 0;
		h = (!k && !tile) || k == 3 || k == 4 ? ch : 0;
		SN(id, "%s%s-%s", j ? "mask-" : "", lb, ps[k]);
		SN(fr, "%s%s", j ? mk : pfx, ps[k]);
		I(am && j && k >= 5 && !kde_svg_has(s, fr) &&
		          (SN(pp, "%s%s", pfx, ps[k]),
		           SN(pr, "%s%s", mk, ps[k + (k & 1 ? 1 : -1)]),
		           kde_svg_has(s, pp) && kde_svg_has(s, pr)),
		  (SN(fr, "%s", pr), mir = 1));
		I(!kde_svg_export_piece(s, tsv, dir, id, fr, w, h, mir) && !k,
		  die("missing %s", fr));
	}
}
int
kde_svg_cli(int argc, char **argv, unsigned flags, const char *usage,
            struct kde_cli *o)
{
	static const char *const fl[4] = { "--data-dir", "--colors",
	                                   "--scheme-colors", "--accent" };
	const char **ds[4];
	struct kde_rgb rgb;
	int i, j;
	memset(o, 0, sizeof(*o));
	ds[0] = &o->data_dir;
	ds[1] = &o->colors;
	ds[2] = &o->scheme_colors;
	ds[3] = &o->accent;
	for (i = 1; i < argc; i++) {
		if ((flags & KDE_CLI_SOLID) && !strcmp(argv[i], "--solid")) {
			o->solid = 1;
			continue;
		}
		if ((flags & KDE_CLI_TABBAR) && !strcmp(argv[i], "--tabbar")) {
			o->tabbar = 1;
			continue;
		}
		for (j = 0; j < 4 && strcmp(argv[i], fl[j]); j++)
			;
		if (j < 4 && i + 1 < argc)
			*ds[j] = argv[++i];
		else if (argv[i][0] == '-')
			o->npos = 99;
		else {
			o->pos[o->npos < 3 ? o->npos : 0] = argv[i];
			o->npos++;
		}
	}
	RV(o->npos != 2 && o->npos != 3, (fputs(usage, stderr), 2));
	I(o->accent && *o->accent && !kde_parse_color(o->accent, &rgb),
	  die("invalid accent color: %s", o->accent));
	I((!o->colors || !*o->colors) && o->npos == 3, o->colors = o->pos[2]);
	return 0;
}
