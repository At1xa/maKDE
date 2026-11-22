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

static void
set_err(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;

	if (!err || !cap)
		return;
	va_start(ap, fmt);
	vsnprintf(err, cap, fmt, ap);
	va_end(ap);
}

static int
strset_has(char *const *list, size_t n, const char *s)
{
	for (size_t i = 0; i < n; i++)
		if (strcmp(list[i], s) == 0)
			return 1;
	return 0;
}

static int
strset_add(char ***list, size_t *n, size_t *cap, const char *s)
{
	char **grown, *dup;

	if (strset_has(*list, *n, s))
		return 1;
	if (*n == *cap) {
		size_t next = *cap ? *cap * 2 : 8;
		if (!(grown = realloc(*list, next * sizeof(*grown))))
			return 0;
		*list = grown;
		*cap = next;
	}
	if (!(dup = strdup(s)))
		return 0;
	(*list)[(*n)++] = dup;
	return 1;
}

static void
strset_free(char **list, size_t n)
{
	for (size_t i = 0; i < n; i++)
		free(list[i]);
	free(list);
}

static int
margins_put(struct named_margins **arr, size_t *n, size_t *cap,
    const char *prefix, struct mak4_frame_margins m)
{
	struct named_margins *grown;

	for (size_t i = 0; i < *n; i++) {
		if (strcmp((*arr)[i].prefix, prefix) == 0) {
			(*arr)[i].m = m;
			return 1;
		}
	}
	if (*n == *cap) {
		size_t next = *cap ? *cap * 2 : 8;
		if (!(grown = realloc(*arr, next * sizeof(*grown))))
			return 0;
		*arr = grown;
		*cap = next;
	}
	if (!((*arr)[*n].prefix = strdup(prefix)))
		return 0;
	(*arr)[*n].m = m;
	(*n)++;
	return 1;
}

static int
margins_get(const struct named_margins *arr, size_t n, const char *prefix,
    struct mak4_frame_margins *out)
{
	for (size_t i = 0; i < n; i++) {
		if (strcmp(arr[i].prefix, prefix) == 0) {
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
	for (size_t i = 0; i < n; i++)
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
	if (strncmp(name, only, olen) == 0 && name[olen] == '-')
		return 1;
	if (strncmp(name, "mask-", 5) == 0 &&
	    strncmp(name + 5, only, olen) == 0 && name[5 + olen] == '-')
		return 1;
	return 0;
}

static int
prepare_center(struct mak4_frame_piece *p, char *err, size_t err_cap)
{
	double rgba[4];
	int rc = mak4_frame_piece(p->image, rgba);

	if (rc < 0) {
		set_err(err, err_cap, "Cannot measure source artwork");
		return 0;
	}
	if (!rc)
		return 1;
	p->solid = 1;
	memcpy(p->rgba, rgba, sizeof(rgba));
	CGImageRelease(p->image);
	p->image = NULL;
	return 1;
}

static int
add_piece(struct mak4_frame_assets *a, const char *name, CGImageRef image,
    double w, double h, int tile, int is_center, char *err, size_t err_cap)
{
	struct mak4_frame_piece *grown, *p;

	if (a->npieces == a->cap_pieces) {
		size_t next = a->cap_pieces ? a->cap_pieces * 2 : 32;
		if (!(grown = realloc(a->pieces, next * sizeof(*grown)))) {
			CGImageRelease(image);
			set_err(err, err_cap, "Out of memory");
			return 0;
		}
		a->pieces = grown;
		a->cap_pieces = next;
	}
	p = &a->pieces[a->npieces];
	memset(p, 0, sizeof(*p));
	if (!(p->name = strdup(name))) {
		CGImageRelease(image);
		set_err(err, err_cap, "Out of memory");
		return 0;
	}
	p->image = image;
	p->w = w;
	p->h = h;
	p->tile = tile;
	a->npieces++;
	if (is_center && !prepare_center(p, err, err_cap))
		return 0;
	return 1;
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
	    (int)sizeof(manifest) || !(fp = fopen(manifest, "r"))) {
		set_err(err, err_cap, "Missing piece manifest");
		return NULL;
	}
	if (!(a = calloc(1, sizeof(*a)))) {
		fclose(fp);
		set_err(err, err_cap, "Out of memory");
		return NULL;
	}
	found = (!only || !*only || strcmp(only, "shadow") == 0);
	while (fscanf(fp, "%255s", tok) == 1) {
		if (strcmp(tok, "tile") == 0) {
			int flag = 0;
			if (fscanf(fp, "%255s %d", arg, &flag) != 2) {
				set_err(err, err_cap, "Malformed tile hint");
				goto fail;
			}
			if (flag && !strset_add(&tiled, &ntiled, &cap_tiled, arg))
				goto oom;
		} else if (strcmp(tok, "insets") == 0 ||
		    strcmp(tok, "margins") == 0) {
			struct mak4_frame_margins m;
			int is_insets = tok[0] == 'i';
			if (fscanf(fp, "%255s %lf %lf %lf %lf", arg, &m.left,
			    &m.top, &m.right, &m.bottom) != 5) {
				set_err(err, err_cap, is_insets ?
				    "Malformed insets" : "Malformed margins");
				goto fail;
			}
			if (is_insets ?
			    !margins_put(&a->insets, &a->ninsets, &a->cap_insets, arg, m) :
			    !margins_put(&a->margins, &a->nmargins, &a->cap_margins, arg, m))
				goto oom;
		} else if (strcmp(tok, "frame") == 0) {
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
			if (only && strcmp(arg, only) == 0)
				found = 1;
		} else {
			double w = 0.0, h = 0.0;
			CGImageRef img;
			int is_center, is_tiled = 0;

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
			if (snprintf(png, sizeof(png), "%s/%s.png", dir, tok) >=
			    (int)sizeof(png) || !(img = mak4_image_load(png))) {
				set_err(err, err_cap,
				    "Cannot decode image: %s", png);
				goto fail;
			}
			is_center = strstr(tok, "center") != NULL;
			if (is_center) {
				const char *s = strncmp(tok, "mask-", 5) == 0 ?
				    tok + 5 : tok;
				const char *dash = strchr(s, '-');
				size_t len = dash ? (size_t)(dash - s) : strlen(s);
				if (len >= sizeof(arg))
					len = sizeof(arg) - 1;
				memcpy(arg, s, len);
				arg[len] = '\0';
				is_tiled = strset_has(tiled, ntiled, arg);
			}
			if (!add_piece(a, tok, img,
			    compose ? round(w) : w, compose ? round(h) : h,
			    is_tiled, is_center, err, err_cap))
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

void
mak4_frame_assets_close(struct mak4_frame_assets *a)
{
	if (!a)
		return;
	for (size_t i = 0; i < a->npieces; i++) {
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
	if (!a || !name)
		return NULL;
	for (size_t i = 0; i < a->npieces; i++)
		if (strcmp(a->pieces[i].name, name) == 0)
			return &a->pieces[i];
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

int
mak4_frame_assets_margins(const struct mak4_frame_assets *a, const char *prefix,
    struct mak4_frame_margins *out)
{
	return a && prefix ? margins_get(a->margins, a->nmargins, prefix, out) : 0;
}

int
mak4_frame_assets_insets(const struct mak4_frame_assets *a, const char *prefix,
    struct mak4_frame_margins *out)
{
	return a && prefix ? margins_get(a->insets, a->ninsets, prefix, out) : 0;
}

int
mak4_frame_assets_composed(const struct mak4_frame_assets *a, const char *side)
{
	return a && side ? strset_has(a->composed, a->ncomposed, side) : 0;
}

CGContextRef
mak4_frame_context(size_t w, size_t h)
{
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, w * 4, cs,
	    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);

	CGColorSpaceRelease(cs);
	if (c)
		CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
	return c;
}

static void
draw_cgimage(CGContextRef c, CGImageRef img, CGRect top, double height,
    double scale)
{
	CGContextDrawImage(c,
	    CGRectMake(top.origin.x * scale,
	        (height - top.origin.y - top.size.height) * scale,
	        top.size.width * scale, top.size.height * scale),
	    img);
}

void
mak4_frame_draw_piece(CGContextRef c, const struct mak4_frame_piece *p,
    CGRect top, double height, double scale)
{
	if (!p->solid) {
		if (!p->tile) {
			draw_cgimage(c, p->image, top, height, scale);
			return;
		}
		if (p->w <= 0 || p->h <= 0)
			return;
		CGContextSaveGState(c);
		CGContextClipToRect(c,
		    CGRectMake(top.origin.x * scale,
		        (height - top.origin.y - top.size.height) * scale,
		        top.size.width * scale, top.size.height * scale));
		for (double y = 0; y < top.size.height; y += p->h)
			for (double x = 0; x < top.size.width; x += p->w)
				draw_cgimage(c, p->image,
				    CGRectMake(top.origin.x + x,
				        top.origin.y + y, p->w, p->h),
				    height, scale);
		CGContextRestoreGState(c);
		return;
	}
	CGColorRef color = CGColorCreateSRGB(p->rgba[0], p->rgba[1],
	    p->rgba[2], p->rgba[3]);
	CGContextSetFillColorWithColor(c, color);
	CGColorRelease(color);
	CGContextFillRect(c,
	    CGRectMake(top.origin.x * scale,
	        (height - top.origin.y - top.size.height) * scale,
	        top.size.width * scale, top.size.height * scale));
}

enum {
	PART_CENTER = 0, PART_TOPLEFT, PART_TOPRIGHT, PART_BOTTOMLEFT,
	PART_BOTTOMRIGHT, PART_LEFT, PART_RIGHT, PART_TOP, PART_BOTTOM, PART_COUNT
};

static const char *const part_names[PART_COUNT] = {
	"center", "topleft", "topright", "bottomleft", "bottomright",
	"left", "right", "top", "bottom"
};

struct frame_layout {
	CGRect rect[PART_COUNT];
	int present[PART_COUNT];
};

static int
compute_layout(const struct mak4_frame_assets *a, const char *prefix,
    double w, double h, unsigned borders, struct frame_layout *out,
    char *err, size_t err_cap)
{
	const struct mak4_frame_piece *pl, *pr, *pt, *pb;
	double l = 0, r = 0, t = 0, b = 0;

	memset(out, 0, sizeof(*out));
	if ((borders & MAK4_BORDER_LEFT) &&
	    !(pl = need_piece(a, prefix, "left", err, err_cap)))
		return 0;
	if (borders & MAK4_BORDER_LEFT)
		l = pl->w;
	if ((borders & MAK4_BORDER_RIGHT) &&
	    !(pr = need_piece(a, prefix, "right", err, err_cap)))
		return 0;
	if (borders & MAK4_BORDER_RIGHT)
		r = pr->w;
	if ((borders & MAK4_BORDER_TOP) &&
	    !(pt = need_piece(a, prefix, "top", err, err_cap)))
		return 0;
	if (borders & MAK4_BORDER_TOP)
		t = pt->h;
	if ((borders & MAK4_BORDER_BOTTOM) &&
	    !(pb = need_piece(a, prefix, "bottom", err, err_cap)))
		return 0;
	if (borders & MAK4_BORDER_BOTTOM)
		b = pb->h;
	if (w < l + r || h < t + b) {
		set_err(err, err_cap, "Panel too small for native borders");
		return 0;
	}
	out->present[PART_CENTER] = 1;
	out->rect[PART_CENTER] = CGRectMake(l, t, w - l - r, h - t - b);
	if (t > 0) {
		out->present[PART_TOP] = 1;
		out->rect[PART_TOP] = CGRectMake(l, 0, w - l - r, t);
	}
	if (b > 0) {
		out->present[PART_BOTTOM] = 1;
		out->rect[PART_BOTTOM] = CGRectMake(l, h - b, w - l - r, b);
	}
	if (l > 0) {
		out->present[PART_LEFT] = 1;
		out->rect[PART_LEFT] = CGRectMake(0, t, l, h - t - b);
	}
	if (r > 0) {
		out->present[PART_RIGHT] = 1;
		out->rect[PART_RIGHT] = CGRectMake(w - r, t, r, h - t - b);
	}
	if (t > 0 && l > 0) {
		out->present[PART_TOPLEFT] = 1;
		out->rect[PART_TOPLEFT] = CGRectMake(0, 0, l, t);
	}
	if (t > 0 && r > 0) {
		out->present[PART_TOPRIGHT] = 1;
		out->rect[PART_TOPRIGHT] = CGRectMake(w - r, 0, r, t);
	}
	if (b > 0 && l > 0) {
		out->present[PART_BOTTOMLEFT] = 1;
		out->rect[PART_BOTTOMLEFT] = CGRectMake(0, h - b, l, b);
	}
	if (b > 0 && r > 0) {
		out->present[PART_BOTTOMRIGHT] = 1;
		out->rect[PART_BOTTOMRIGHT] = CGRectMake(w - r, h - b, r, b);
	}
	return 1;
}

static int
valid_geometry(double w, double h, double scale, char *err, size_t err_cap)
{
	if (!isfinite(w) || !isfinite(h) || w <= 0 || h <= 0 ||
	    w > 8192 || h > 8192 || (scale != 1.0 && scale != 2.0)) {
		set_err(err, err_cap, "Invalid panel geometry");
		return 0;
	}
	return 1;
}

static const struct mak4_frame_piece *
part_piece(const struct mak4_frame_assets *a, const char *prefix, int part,
    char *err, size_t err_cap)
{
	char name[256];

	snprintf(name, sizeof(name), "%s-%s", prefix, part_names[part]);
	if (part >= PART_TOPLEFT && part <= PART_BOTTOMRIGHT)
		return mak4_frame_assets_find(a, name);
	return need_piece(a, prefix, part_names[part], err, err_cap);
}

CGImageRef
mak4_frame_assets_render_mask(const struct mak4_frame_assets *a,
    const char *side, double w, double h, double scale, unsigned borders,
    char *err, size_t err_cap)
{
	char prefix[256];
	struct frame_layout lay;
	size_t pw, ph;
	CGContextRef mask;
	CGImageRef out;

	if (!a || !side || !*side) {
		set_err(err, err_cap, "Missing frame assets or side");
		return NULL;
	}
	if (!valid_geometry(w, h, scale, err, err_cap))
		return NULL;
	snprintf(prefix, sizeof(prefix), "mask-%s", side);
	if (!compute_layout(a, prefix, w, h, borders, &lay, err, err_cap))
		return NULL;
	pw = (size_t)lround(w * scale);
	ph = (size_t)lround(h * scale);
	if (!(mask = CGBitmapContextCreate(NULL, pw, ph, 8, pw, NULL,
	    (CGBitmapInfo)kCGImageAlphaOnly))) {
		set_err(err, err_cap, "Cannot allocate panel mask");
		return NULL;
	}
	CGContextSetInterpolationQuality(mask, kCGInterpolationHigh);
	for (int i = 0; i < PART_COUNT; i++) {
		const struct mak4_frame_piece *p;
		if (!lay.present[i])
			continue;
		p = part_piece(a, prefix, i, err, err_cap);
		if (!p && !(i >= PART_TOPLEFT && i <= PART_BOTTOMRIGHT)) {
			CGContextRelease(mask);
			return NULL;
		}
		if (p)
			mak4_frame_draw_piece(mask, p, lay.rect[i], h, scale);
	}
	if (!(out = CGBitmapContextCreateImage(mask)))
		set_err(err, err_cap, "Cannot create panel mask");
	CGContextRelease(mask);
	return out;
}

CGImageRef
mak4_frame_assets_render_frame(const struct mak4_frame_assets *a,
    const char *side, double w, double h, double scale, unsigned borders,
    char *err, size_t err_cap)
{
	struct frame_layout lay;
	const struct mak4_frame_piece *center;
	CGContextRef c;
	CGImageRef out;

	if (!a || !side || !*side) {
		set_err(err, err_cap, "Missing frame assets or side");
		return NULL;
	}
	if (!valid_geometry(w, h, scale, err, err_cap))
		return NULL;
	if (!compute_layout(a, side, w, h, borders, &lay, err, err_cap) ||
	    !(center = need_piece(a, side, "center", err, err_cap)))
		return NULL;
	if (!(c = mak4_frame_context((size_t)lround(w * scale),
	    (size_t)lround(h * scale)))) {
		set_err(err, err_cap, "Cannot allocate panel image");
		return NULL;
	}
	mak4_frame_draw_piece(c, center, lay.rect[PART_CENTER], h, scale);
	CGContextSetBlendMode(c, kCGBlendModeCopy);
	for (int i = PART_TOPLEFT; i < PART_COUNT; i++) {
		const struct mak4_frame_piece *p;
		CGRect r;
		if (!lay.present[i])
			continue;
		r = lay.rect[i];
		if (i <= PART_BOTTOMRIGHT)
			r = CGRectMake(round(r.origin.x * scale) / scale,
			    round(r.origin.y * scale) / scale,
			    ceil(r.size.width * scale) / scale,
			    ceil(r.size.height * scale) / scale);
		p = part_piece(a, side, i, err, err_cap);
		if (!p && i > PART_BOTTOMRIGHT) {
			CGContextRelease(c);
			return NULL;
		}
		if (p)
			mak4_frame_draw_piece(c, p, r, h, scale);
	}
	if (!(out = CGBitmapContextCreateImage(c)))
		set_err(err, err_cap, "Cannot create frame image");
	CGContextRelease(c);
	return out;
}

CGImageRef
mak4_frame_assets_render_borders(const struct mak4_frame_assets *a,
    const char *side, double w, double h, double scale, unsigned borders,
    char *err, size_t err_cap)
{
	CGImageRef mask, out;
	struct frame_layout lay;
	const struct mak4_frame_piece *center;
	CGContextRef c;
	size_t pw, ph;

	if (!a || !side || !*side) {
		set_err(err, err_cap, "Missing frame assets or side");
		return NULL;
	}
	if (!mak4_frame_assets_composed(a, side))
		return mak4_frame_assets_render_frame(a, side, w, h, scale,
		    borders, err, err_cap);
	if (!(mask = mak4_frame_assets_render_mask(a, side, w, h, scale,
	    borders, err, err_cap)))
		return NULL;
	if (!compute_layout(a, side, w, h, borders, &lay, err, err_cap) ||
	    !(center = need_piece(a, side, "center", err, err_cap))) {
		CGImageRelease(mask);
		return NULL;
	}
	pw = (size_t)lround(w * scale);
	ph = (size_t)lround(h * scale);
	if (!(c = mak4_frame_context(pw, ph))) {
		CGImageRelease(mask);
		set_err(err, err_cap, "Cannot allocate panel image");
		return NULL;
	}
	CGContextSaveGState(c);
	CGContextClipToMask(c, CGRectMake(0, 0, pw, ph), mask);
	mak4_frame_draw_piece(c, center, CGRectMake(0, 0, w, h), h, scale);
	CGContextRestoreGState(c);
	CGImageRelease(mask);
	for (int i = PART_TOPLEFT; i < PART_COUNT; i++) {
		const struct mak4_frame_piece *p;
		if (!lay.present[i])
			continue;
		p = part_piece(a, side, i, err, err_cap);
		if (!p && i > PART_BOTTOMRIGHT) {
			CGContextRelease(c);
			return NULL;
		}
		if (p)
			mak4_frame_draw_piece(c, p, lay.rect[i], h, scale);
	}
	if (!(out = CGBitmapContextCreateImage(c)))
		set_err(err, err_cap, "Cannot create panel image");
	CGContextRelease(c);
	return out;
}

CGImageRef
mak4_frame_assets_render(const struct mak4_frame_assets *a, const char *side,
    double w, double h, double scale, double *x_pad, double *y_pad,
    char *err, size_t err_cap)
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

	if (!image || !path || !*path) {
		set_err(err, err_cap, "Invalid PNG output arguments");
		return 0;
	}
	url = CFURLCreateFromFileSystemRepresentation(NULL,
	    (const UInt8 *)path, (CFIndex)strlen(path), false);
	dst = url ? CGImageDestinationCreateWithURL(url, CFSTR("public.png"),
	    1, NULL) : NULL;
	if (url)
		CFRelease(url);
	if (!dst) {
		set_err(err, err_cap, "Cannot create PNG output");
		return 0;
	}
	CGImageDestinationAddImage(dst, image, NULL);
	ok = CGImageDestinationFinalize(dst);
	CFRelease(dst);
	if (!ok)
		set_err(err, err_cap, "PNG export failed");
	return ok;
}
