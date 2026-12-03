#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../image.h"
#include "frame-piece.h"
#include "frame.h"

struct named_margins {
	char *prefix;
	struct mak4_frame_margins m;
};

struct mak4_frame_assets {
	struct mak4_frame_piece *pieces;
	size_t npieces, cap_pieces;
	struct named_margins *margins;
	size_t nmargins, cap_margins;
	struct named_margins *insets;
	size_t ninsets, cap_insets;
	char **composed;
	size_t ncomposed, cap_composed;
};

static int
set_err(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;

	if (err && cap) {
		va_start(ap, fmt);
		vsnprintf(err, cap, fmt, ap);
		va_end(ap);
	}
	return 0;
}

static void *
grow_buf(void **arr, size_t *cap, size_t count, size_t elem)
{
	void *g;
	size_t next;

	if (count < *cap)
		return *arr;
	next = *cap ? *cap * 2 : 8;
	g = realloc(*arr, next * elem);
	if (!g)
		return NULL;
	*arr = g;
	*cap = next;
	return g;
}

static int
strset_has(char *const *list, size_t n, const char *s)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (!strcmp(list[i], s))
			return 1;
	}
	return 0;
}

static int
strset_add(char ***list, size_t *n, size_t *cap, const char *s)
{
	char *dup;

	if (strset_has(*list, *n, s))
		return 1;
	if (!grow_buf((void **)list, cap, *n, sizeof(**list)))
		return 0;
	dup = strdup(s);
	if (!dup)
		return 0;
	(*list)[(*n)++] = dup;
	return 1;
}

static void
strset_free(char **list, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		free(list[i]);
	free(list);
}

static int
margins_put(struct named_margins **arr, size_t *n, size_t *cap,
            const char *prefix, struct mak4_frame_margins m)
{
	size_t i;

	for (i = 0; i < *n; i++) {
		if (!strcmp((*arr)[i].prefix, prefix)) {
			(*arr)[i].m = m;
			return 1;
		}
	}
	if (!grow_buf((void **)arr, cap, *n, sizeof(**arr)))
		return 0;
	(*arr)[*n].prefix = strdup(prefix);
	if (!(*arr)[*n].prefix)
		return 0;
	(*arr)[(*n)++].m = m;
	return 1;
}

static int
margins_get(const struct named_margins *arr, size_t n, const char *prefix,
            struct mak4_frame_margins *out)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (!strcmp(arr[i].prefix, prefix)) {
			if (out)
				*out = arr[i].m;
			return 1;
		}
	}
	return 0;
}

static void
margins_free(struct named_margins *arr, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		free(arr[i].prefix);
	free(arr);
}

static int
wanted_piece(const char *name, const char *only)
{
	size_t olen;

	if (!only || !*only)
		return 1;
	olen = strlen(only);
	if (!strncmp(name, only, olen) && name[olen] == '-')
		return 1;
	return !strncmp(name, "mask-", 5) && !strncmp(name + 5, only, olen) &&
	       name[5 + olen] == '-';
}

static int
add_piece(struct mak4_frame_assets *a, const char *name, CGImageRef image,
          double w, double h, int tile, int is_center, char *err,
          size_t err_cap)
{
	struct mak4_frame_piece *p;

	if (!grow_buf((void **)&a->pieces, &a->cap_pieces, a->npieces,
	              sizeof(*p))) {
		CGImageRelease(image);
		return set_err(err, err_cap, "Out of memory");
	}
	p = &a->pieces[a->npieces];
	memset(p, 0, sizeof(*p));
	p->name = strdup(name);
	if (!p->name) {
		CGImageRelease(image);
		return set_err(err, err_cap, "Out of memory");
	}
	p->image = image;
	p->w = w;
	p->h = h;
	p->tile = tile;
	a->npieces++;
	if (is_center) {
		double rgba[4];
		int rc = mak4_frame_piece(p->image, rgba);

		if (rc < 0)
			return set_err(err, err_cap,
			               "Cannot measure source artwork");
		if (rc) {
			p->solid = 1;
			memcpy(p->rgba, rgba, sizeof(rgba));
			CGImageRelease(p->image);
			p->image = NULL;
		}
	}
	return 1;
}

static int
is_center_piece(const char *tok)
{
	size_t n = strlen(tok);

	return !strcmp(tok, "center") ||
	       (n > 7 && !strcmp(tok + n - 7, "-center"));
}

static int
piece_is_tiled(const char *tok, char *const *tiled, size_t ntiled)
{
	const char *s, *dash;
	char prefix[256];
	size_t len;

	if (!is_center_piece(tok))
		return 0;
	s = !strncmp(tok, "mask-", 5) ? tok + 5 : tok;
	dash = strrchr(s, '-');
	len = dash ? (size_t)(dash - s) : strlen(s);
	if (len >= sizeof(prefix))
		len = sizeof(prefix) - 1;
	memcpy(prefix, s, len);
	prefix[len] = '\0';
	return strset_has(tiled, ntiled, prefix);
}

struct mak4_frame_assets *
mak4_frame_assets_open_side(const char *dir, const char *only, char *err,
                            size_t err_cap)
{
	char manifest[PATH_MAX], png[PATH_MAX], tok[256], arg[256];
	FILE *fp = NULL;
	struct mak4_frame_assets *a = NULL;
	char **tiled = NULL;
	size_t ntiled = 0, cap_tiled = 0;
	int found, compose = 1;

	if (!dir || !*dir) {
		set_err(err, err_cap, "Missing panel directory");
		return NULL;
	}
	if (snprintf(manifest, sizeof(manifest), "%s/pieces.tsv", dir) >=
	            (int)sizeof(manifest) ||
	    !(fp = fopen(manifest, "r"))) {
		set_err(err, err_cap, "Missing piece manifest");
		return NULL;
	}
	a = calloc(1, sizeof(*a));
	if (!a) {
		fclose(fp);
		set_err(err, err_cap, "Out of memory");
		return NULL;
	}
	found = (!only || !*only || !strcmp(only, "shadow"));
	while (fscanf(fp, "%255s", tok) == 1) {
		if (!strcmp(tok, "tile")) {
			int flag = 0;

			if (fscanf(fp, "%255s %d", arg, &flag) != 2) {
				set_err(err, err_cap, "Malformed tile hint");
				goto fail;
			}
			if (flag &&
			    !strset_add(&tiled, &ntiled, &cap_tiled, arg))
				goto oom;
		} else if (!strcmp(tok, "insets") || !strcmp(tok, "margins")) {
			struct mak4_frame_margins m;
			int is_insets = tok[0] == 'i';

			if (fscanf(fp, "%255s %lf %lf %lf %lf", arg, &m.left,
			           &m.top, &m.right, &m.bottom) != 5) {
				set_err(err, err_cap,
				        is_insets ? "Malformed insets" :
				                    "Malformed margins");
				goto fail;
			}
			if (!(is_insets ?
			              margins_put(&a->insets, &a->ninsets,
			                          &a->cap_insets, arg, m) :
			              margins_put(&a->margins, &a->nmargins,
			                          &a->cap_margins, arg, m)))
				goto oom;
		} else if (!strcmp(tok, "frame")) {
			int flag = -1;

			if (fscanf(fp, "%255s %d", arg, &flag) != 2 ||
			    (flag != 0 && flag != 1)) {
				set_err(err, err_cap,
				        "Unsupported frame composition");
				goto fail;
			}
			compose = flag;
			if (flag && !strset_add(&a->composed, &a->ncomposed,
			                        &a->cap_composed, arg))
				goto oom;
			if (only && !strcmp(arg, only))
				found = 1;
		} else {
			double w = 0.0, h = 0.0;
			CGImageRef img;
			int is_center, is_tiled;

			if (fscanf(fp, "%lf %lf", &w, &h) != 2) {
				set_err(err, err_cap, "Malformed manifest");
				goto fail;
			}
			if (strchr(tok, '/')) {
				set_err(err, err_cap, "Invalid piece name");
				goto fail;
			}
			if (!wanted_piece(tok, only))
				continue;
			if (snprintf(png, sizeof(png), "%s/%s.png", dir,
			             tok) >= (int)sizeof(png) ||
			    !(img = mak4_image_load(png))) {
				set_err(err, err_cap,
				        "Cannot decode image: %s", png);
				goto fail;
			}
			is_center = is_center_piece(tok);
			is_tiled = piece_is_tiled(tok, tiled, ntiled);
			if (!add_piece(a, tok, img, compose ? round(w) : w,
			               compose ? round(h) : h, is_tiled,
			               is_center, err, err_cap))
				goto fail;
		}
	}
	if (!found) {
		set_err(err, err_cap, "Missing frame: %s", only);
		goto fail;
	}
	fclose(fp);
	strset_free(tiled, ntiled);
	if (err && err_cap)
		err[0] = '\0';
	return a;
oom:
	set_err(err, err_cap, "Out of memory");
fail:
	fclose(fp);
	strset_free(tiled, ntiled);
	mak4_frame_assets_close(a);
	return NULL;
}

struct mak4_frame_assets *
mak4_frame_assets_open(const char *dir, char *err, size_t err_cap)
{
	return mak4_frame_assets_open_side(dir, NULL, err, err_cap);
}

int
mak4_frame_assets_margins(const struct mak4_frame_assets *a, const char *p,
                          struct mak4_frame_margins *o)
{
	return a && p ? margins_get(a->margins, a->nmargins, p, o) : 0;
}

int
mak4_frame_assets_insets(const struct mak4_frame_assets *a, const char *p,
                         struct mak4_frame_margins *o)
{
	return a && p ? margins_get(a->insets, a->ninsets, p, o) : 0;
}

int
mak4_frame_assets_composed(const struct mak4_frame_assets *a, const char *s)
{
	return a && s ? strset_has(a->composed, a->ncomposed, s) : 0;
}

void
mak4_frame_assets_close(struct mak4_frame_assets *a)
{
	size_t i;

	if (!a)
		return;
	for (i = 0; i < a->npieces; i++) {
		free(a->pieces[i].name);
		if (a->pieces[i].image)
			CGImageRelease(a->pieces[i].image);
	}
	free(a->pieces);
	margins_free(a->margins, a->nmargins);
	margins_free(a->insets, a->ninsets);
	strset_free(a->composed, a->ncomposed);
	free(a);
}

const struct mak4_frame_piece *
mak4_frame_assets_find(const struct mak4_frame_assets *a, const char *name)
{
	size_t i;

	if (!a || !name)
		return NULL;
	for (i = 0; i < a->npieces; i++) {
		if (!strcmp(a->pieces[i].name, name))
			return &a->pieces[i];
	}
	return NULL;
}

static const struct mak4_frame_piece *
need_piece(const struct mak4_frame_assets *a, const char *prefix,
           const char *part, char *err, size_t err_cap)
{
	char name[256];
	const struct mak4_frame_piece *p;

	snprintf(name, sizeof(name), "%s-%s", prefix, part);
	p = mak4_frame_assets_find(a, name);
	if (!p)
		set_err(err, err_cap, "Missing piece: %s", name);
	return p;
}

CGContextRef
mak4_frame_context(size_t w, size_t h)
{
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef c = CGBitmapContextCreate(
		NULL, w, h, 8, w * 4, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);

	CGColorSpaceRelease(cs);
	if (c)
		CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
	return c;
}

static CGRect
flip_rect(CGRect top, double height, double scale)
{
	return CGRectMake(top.origin.x * scale,
	                  (height - top.origin.y - top.size.height) * scale,
	                  top.size.width * scale, top.size.height * scale);
}

void
mak4_frame_draw_piece(CGContextRef c, const struct mak4_frame_piece *p,
                      CGRect top, double height, double scale)
{
	CGRect dst = flip_rect(top, height, scale);
	double x, y;

	if (p->solid) {
		CGColorRef color = CGColorCreateSRGB(p->rgba[0], p->rgba[1],
		                                     p->rgba[2], p->rgba[3]);

		CGContextSetFillColorWithColor(c, color);
		CGColorRelease(color);
		CGContextFillRect(c, dst);
		return;
	}
	if (!p->tile) {
		CGContextDrawImage(c, dst, p->image);
		return;
	}
	if (p->w <= 0 || p->h <= 0)
		return;
	CGContextSaveGState(c);
	CGContextClipToRect(c, dst);
	for (y = 0; y < top.size.height; y += p->h) {
		for (x = 0; x < top.size.width; x += p->w) {
			CGRect tile = CGRectMake(top.origin.x + x,
			                         top.origin.y + y, p->w, p->h);

			CGContextDrawImage(c, flip_rect(tile, height, scale),
			                   p->image);
		}
	}
	CGContextRestoreGState(c);
}

static const char *const part_names[MAK4_FRAME_PARTS] = {
	"center",  "top",      "bottom",     "left",       "right",
	"topleft", "topright", "bottomleft", "bottomright"
};

struct frame_layout {
	CGRect rect[MAK4_FRAME_PARTS];
	int present[MAK4_FRAME_PARTS];
};

static int
compute_layout(const struct mak4_frame_assets *a, const char *prefix, double w,
               double h, unsigned borders, struct frame_layout *out, char *err,
               size_t err_cap)
{
	static const struct {
		unsigned bit;
		const char *name;
		int vertical;
	} edges[4] = {
		{ MAK4_BORDER_LEFT, "left", 0 },
		{ MAK4_BORDER_RIGHT, "right", 0 },
		{ MAK4_BORDER_TOP, "top", 1 },
		{ MAK4_BORDER_BOTTOM, "bottom", 1 },
	};
	double e[4] = { 0 };
	double l, r, t, b, cw, ch;
	int i;

	memset(out, 0, sizeof(*out));
	for (i = 0; i < 4; i++) {
		if (borders & edges[i].bit) {
			const struct mak4_frame_piece *p = need_piece(
				a, prefix, edges[i].name, err, err_cap);

			if (!p)
				return 0;
			e[i] = edges[i].vertical ? p->h : p->w;
		}
	}
	l = e[0];
	r = e[1];
	t = e[2];
	b = e[3];
	cw = w - l - r;
	ch = h - t - b;
	if (cw < 0 || ch < 0)
		return set_err(err, err_cap,
		               "Panel too small for native borders");
	{
		const struct {
			int part, ok;
			CGRect rc;
		} spec[MAK4_FRAME_PARTS] = {
			{ MAK4_FRAME_CENTER, 1, CGRectMake(l, t, cw, ch) },
			{ MAK4_FRAME_TOP, t > 0, CGRectMake(l, 0, cw, t) },
			{ MAK4_FRAME_BOTTOM, b > 0,
			  CGRectMake(l, h - b, cw, b) },
			{ MAK4_FRAME_LEFT, l > 0, CGRectMake(0, t, l, ch) },
			{ MAK4_FRAME_RIGHT, r > 0,
			  CGRectMake(w - r, t, r, ch) },
			{ MAK4_FRAME_TOPLEFT, t > 0 && l > 0,
			  CGRectMake(0, 0, l, t) },
			{ MAK4_FRAME_TOPRIGHT, t > 0 && r > 0,
			  CGRectMake(w - r, 0, r, t) },
			{ MAK4_FRAME_BOTTOMLEFT, b > 0 && l > 0,
			  CGRectMake(0, h - b, l, b) },
			{ MAK4_FRAME_BOTTOMRIGHT, b > 0 && r > 0,
			  CGRectMake(w - r, h - b, r, b) },
		};

		for (i = 0; i < MAK4_FRAME_PARTS; i++) {
			if (spec[i].ok) {
				out->present[spec[i].part] = 1;
				out->rect[spec[i].part] = spec[i].rc;
			}
		}
	}
	return 1;
}

static int
valid_dims(double w, double h, char *err, size_t err_cap)
{
	if (!isfinite(w) || !isfinite(h) || w <= 0 || h <= 0 || w > 8192 ||
	    h > 8192)
		return set_err(err, err_cap, "Invalid panel geometry");
	return 1;
}

static int
valid_geometry(double w, double h, double scale, char *err, size_t err_cap)
{
	if (!valid_dims(w, h, err, err_cap) || (scale != 1.0 && scale != 2.0))
		return set_err(err, err_cap, "Invalid panel geometry");
	return 1;
}

static int
resolve_parts(const struct mak4_frame_assets *a, const char *prefix, double w,
              double h, unsigned borders,
              struct mak4_frame_piece_rect out[MAK4_FRAME_PARTS], char *err,
              size_t err_cap)
{
	struct frame_layout lay;
	int i;

	memset(out, 0, sizeof(*out) * MAK4_FRAME_PARTS);
	if (!compute_layout(a, prefix, w, h, borders, &lay, err, err_cap))
		return 0;
	for (i = 0; i < MAK4_FRAME_PARTS; i++) {
		char name[256];
		const struct mak4_frame_piece *p;
		int optional = i >= MAK4_FRAME_TOPLEFT;

		if (!lay.present[i])
			continue;
		snprintf(name, sizeof(name), "%s-%s", prefix, part_names[i]);
		p = optional ?
		            mak4_frame_assets_find(a, name) :
		            need_piece(a, prefix, part_names[i], err, err_cap);
		if (!p && !optional)
			return 0;
		if (!p)
			continue;
		out[i].piece = p;
		out[i].x = lay.rect[i].origin.x;
		out[i].y = lay.rect[i].origin.y;
		out[i].w = lay.rect[i].size.width;
		out[i].h = lay.rect[i].size.height;
	}
	return 1;
}

int
mak4_frame_assets_layout(
	const struct mak4_frame_assets *a, const char *side, double w,
	double h, unsigned borders,
	struct mak4_frame_piece_rect out[MAK4_FRAME_PARTS], int *composed_out,
	struct mak4_frame_piece_rect mask_out[MAK4_FRAME_PARTS], char *err,
	size_t err_cap)
{
	struct mak4_frame_piece_rect tmp_mask[MAK4_FRAME_PARTS];
	int composed;

	if (!a || !side || !*side || !out)
		return set_err(err, err_cap, "Missing frame assets or side");
	if (!valid_dims(w, h, err, err_cap) ||
	    !resolve_parts(a, side, w, h, borders, out, err, err_cap))
		return 0;
	composed = mak4_frame_assets_composed(a, side);
	if (composed_out)
		*composed_out = composed;
	if (composed) {
		char prefix[256];
		struct mak4_frame_piece_rect *m =
			mask_out ? mask_out : tmp_mask;

		out[MAK4_FRAME_CENTER].x = 0.0;
		out[MAK4_FRAME_CENTER].y = 0.0;
		out[MAK4_FRAME_CENTER].w = w;
		out[MAK4_FRAME_CENTER].h = h;
		snprintf(prefix, sizeof(prefix), "mask-%s", side);
		if (!resolve_parts(a, prefix, w, h, borders, m, err, err_cap))
			return 0;
	} else if (mask_out) {
		memset(mask_out, 0, sizeof(*mask_out) * MAK4_FRAME_PARTS);
	}
	if (err && err_cap)
		err[0] = '\0';
	return 1;
}

static void
draw_resolved_parts(CGContextRef c,
                    const struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS],
                    int start, int snap_corners, double h, double scale)
{
	int i;

	for (i = start; i < MAK4_FRAME_PARTS; i++) {
		CGRect r;

		if (!parts[i].piece)
			continue;
		r = CGRectMake(parts[i].x, parts[i].y, parts[i].w, parts[i].h);
		if (snap_corners && i >= MAK4_FRAME_TOPLEFT)
			r = CGRectMake(round(r.origin.x * scale) / scale,
			               round(r.origin.y * scale) / scale,
			               ceil(r.size.width * scale) / scale,
			               ceil(r.size.height * scale) / scale);
		mak4_frame_draw_piece(c, parts[i].piece, r, h, scale);
	}
}

static CGImageRef
finish_ctx(CGContextRef c, const char *err_msg, char *err, size_t err_cap)
{
	CGImageRef out = CGBitmapContextCreateImage(c);

	CGContextRelease(c);
	if (!out)
		set_err(err, err_cap, "%s", err_msg);
	return out;
}

CGImageRef
mak4_frame_assets_render_mask(const struct mak4_frame_assets *a,
                              const char *side, double w, double h,
                              double scale, unsigned borders, char *err,
                              size_t err_cap)
{
	char prefix[256];
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS];
	size_t pw, ph;
	CGContextRef mask;

	if (!a || !side || !*side) {
		set_err(err, err_cap, "Missing frame assets or side");
		return NULL;
	}
	if (!valid_geometry(w, h, scale, err, err_cap))
		return NULL;
	snprintf(prefix, sizeof(prefix), "mask-%s", side);
	if (!resolve_parts(a, prefix, w, h, borders, parts, err, err_cap))
		return NULL;
	pw = (size_t)lround(w * scale);
	ph = (size_t)lround(h * scale);
	mask = CGBitmapContextCreate(NULL, pw, ph, 8, pw, NULL,
	                             (CGBitmapInfo)kCGImageAlphaOnly);
	if (!mask) {
		set_err(err, err_cap, "Cannot allocate panel mask");
		return NULL;
	}
	CGContextSetInterpolationQuality(mask, kCGInterpolationHigh);
	draw_resolved_parts(mask, parts, MAK4_FRAME_CENTER, 0, h, scale);
	return finish_ctx(mask, "Cannot create panel mask", err, err_cap);
}

CGImageRef
mak4_frame_assets_render_frame(const struct mak4_frame_assets *a,
                               const char *side, double w, double h,
                               double scale, unsigned borders, char *err,
                               size_t err_cap)
{
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS];
	CGContextRef c;

	if (!a || !side || !*side) {
		set_err(err, err_cap, "Missing frame assets or side");
		return NULL;
	}
	if (!valid_geometry(w, h, scale, err, err_cap) ||
	    !resolve_parts(a, side, w, h, borders, parts, err, err_cap))
		return NULL;
	c = mak4_frame_context((size_t)lround(w * scale),
	                       (size_t)lround(h * scale));
	if (!c) {
		set_err(err, err_cap, "Cannot allocate panel image");
		return NULL;
	}
	draw_resolved_parts(c, parts, MAK4_FRAME_CENTER, 0, h, scale);
	CGContextSetBlendMode(c, kCGBlendModeCopy);
	draw_resolved_parts(c, parts, MAK4_FRAME_TOP, 1, h, scale);
	return finish_ctx(c, "Cannot create frame image", err, err_cap);
}

CGImageRef
mak4_frame_assets_render_borders(const struct mak4_frame_assets *a,
                                 const char *side, double w, double h,
                                 double scale, unsigned borders, char *err,
                                 size_t err_cap)
{
	CGImageRef mask;
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS];
	CGContextRef c;
	size_t pw, ph;

	if (!a || !side || !*side) {
		set_err(err, err_cap, "Missing frame assets or side");
		return NULL;
	}
	if (!mak4_frame_assets_composed(a, side))
		return mak4_frame_assets_render_frame(a, side, w, h, scale,
		                                      borders, err, err_cap);
	mask = mak4_frame_assets_render_mask(a, side, w, h, scale, borders,
	                                     err, err_cap);
	if (!mask)
		return NULL;
	if (!resolve_parts(a, side, w, h, borders, parts, err, err_cap)) {
		CGImageRelease(mask);
		return NULL;
	}
	pw = (size_t)lround(w * scale);
	ph = (size_t)lround(h * scale);
	c = mak4_frame_context(pw, ph);
	if (!c) {
		CGImageRelease(mask);
		set_err(err, err_cap, "Cannot allocate panel image");
		return NULL;
	}
	CGContextSaveGState(c);
	CGContextClipToMask(c, CGRectMake(0, 0, pw, ph), mask);
	mak4_frame_draw_piece(c, parts[MAK4_FRAME_CENTER].piece,
	                      CGRectMake(0, 0, w, h), h, scale);
	CGContextRestoreGState(c);
	CGImageRelease(mask);
	draw_resolved_parts(c, parts, MAK4_FRAME_TOP, 0, h, scale);
	return finish_ctx(c, "Cannot create panel image", err, err_cap);
}

CGImageRef
mak4_frame_assets_render(const struct mak4_frame_assets *a, const char *side,
                         double w, double h, double scale, double *x_pad,
                         double *y_pad, char *err, size_t err_cap)
{
	const struct mak4_frame_piece *pl, *pr, *pt, *pb;

	if (!a || !side || !*side) {
		set_err(err, err_cap, "Missing assets or frame side");
		return NULL;
	}
	if (!(pl = need_piece(a, side, "left", err, err_cap)) ||
	    !(pr = need_piece(a, side, "right", err, err_cap)) ||
	    !(pt = need_piece(a, side, "top", err, err_cap)) ||
	    !(pb = need_piece(a, side, "bottom", err, err_cap)))
		return NULL;
	if (x_pad)
		*x_pad = fmax(pl->w, pr->w);
	if (y_pad)
		*y_pad = fmax(pt->h, pb->h);
	return mak4_frame_assets_render_borders(a, side, w, h, scale,
	                                        MAK4_BORDER_ALL, err, err_cap);
}

int
mak4_frame_save_png(CGImageRef image, const char *path, char *err,
                    size_t err_cap)
{
	CFURLRef url;
	CGImageDestinationRef dst;
	int ok;

	if (!image || !path || !*path)
		return set_err(err, err_cap, "Invalid PNG output arguments");
	url = CFURLCreateFromFileSystemRepresentation(
		NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
	dst = url ? CGImageDestinationCreateWithURL(url, CFSTR("public.png"),
	                                            1, NULL) :
	            NULL;
	if (url)
		CFRelease(url);
	if (!dst)
		return set_err(err, err_cap, "Cannot create PNG output");
	CGImageDestinationAddImage(dst, image, NULL);
	ok = CGImageDestinationFinalize(dst);
	CFRelease(dst);
	if (!ok)
		set_err(err, err_cap, "PNG export failed");
	return ok;
}
