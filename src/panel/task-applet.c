#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
#include "../image.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/surface.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../text-line.h"
#include "icon-highlight.h"
#include "task-applet.h"

extern id NSAccessibilityGroupRole;
extern const id kCAGravityResize;
typedef void (^err_blk)(id);
struct insets {
	double l, t, r, b;
};
struct task_art {
	struct mak4_frame_assets *assets;
	char *dir, names[20][32];
	int sel[20], have_m[2], top;
	size_t count;
	struct insets m[2];
	struct mak4_raster_cache imgs;
	struct task_art *next;
	unsigned refs;
};
struct bcolors {
	double text[3], bg[3], hi[3];
};
struct badge {
	CGRect r;
	CTLineRef line;
	CGPathRef mask, outer, border;
	double w, asc, desc;
};
struct fkey {
	uint64_t theme;
	unsigned st;
	int top, ok;
	double w, h, sc;
};
struct btn_data {
	struct fkey fk;
	id owner, ident, icon, btxt, track, bstr, layer[3];
	CGRect irect, ibox, icont, bframe;
	struct bcolors bcol;
	struct badge bd;
	CFStringRef b_lbl, b_txt;
	CFLocaleRef b_loc;
	CFNumberFormatterRef b_fmt;
	CGFloat sc;
	int active, hover, bbuilt;
	size_t pmods;
	CGImageRef fcg[2], icg[2], bcg;
};
typedef struct objc_object *__attribute__((NSObject)) WeakBox;

struct app_data {
	struct bcolors bcol;
	id model, btns, sub, tbtns, adir, cfile, items, apid, ficon;
	struct task_art *theme;
	WeakBox weak;
	uint64_t trev;
	size_t tcnt;
	int has_l, top;
	CGFloat rsc, linset, pedge;
	err_blk failed;
};
static struct task_art *themes;
static Class btn_cls, app_cls;
static ptrdiff_t btn_off, app_off, wbo;
static const char icon_content_key, icon_cg_key;

static void
wbox_dealloc(id self, SEL cmd)
{
	struct mak4_weak **sl = (struct mak4_weak **)((char *)self + wbo);

	if (*sl) {
		mak4_weak_release(*sl);
		*sl = NULL;
	}
	MSUPER(void, self, objc_getClass("NSObject"), cmd);
}

static WeakBox
wbox_new(id target)
{
	static const struct mak4_method_desc ms[] = {
		{ "dealloc", (IMP)wbox_dealloc, "v16@0:8" },
	};
	static Class cls;
	struct mak4_weak *w;
	id b;

	if (!cls)
		cls = mak4_define_class("NSObject", "MAK4TAWeakBox", sizeof(w),
		                        ms, 1, &wbo);
	if (!cls || !(w = mak4_weak_new(target)))
		return NULL;
	if (!(b = MID((id)cls, "new"))) {
		mak4_weak_release(w);
		return NULL;
	}
	*(struct mak4_weak **)((char *)b + wbo) = w;
	return (WeakBox)b;
}

static id
wbox_load(WeakBox b)
{
	return b ? mak4_weak_load(*(struct mak4_weak **)((char *)b + wbo)) : 0;
}

#define BS(o) ((struct btn_data *)((char *)(o) + btn_off))
#define AS(o) ((struct app_data *)((char *)(o) + app_off))
#define G(d, k) mak4_get((d), k)
#define M1(o, s, a) MSG1(id, (o), s, id, (a))
#define K(d, k) M1((d), "objectForKey:", (k))
#define S(o, s, v) MV1((o), s, id, (v))
#define B(o, s, v) MV1((o), s, BOOL, (v))
#define ND(o) B((o), "setNeedsDisplay:", YES)
#define NL(o) B((o), "setNeedsLayout:", YES)
#define II(o) MV((o), "invalidateIntrinsicContentSize")
#define FSR(p) ((p) ? MSG(const char *, (p), "fileSystemRepresentation") : 0)
#define IF(c, e) ((c) ? ((e), 0) : 0)
#define RCF(p) (*(p) ? (CFRelease(*(p)), *(p) = 0, 0) : 0)
#define RIMG(p) (*(p) ? (CGImageRelease(*(p)), *(p) = 0, 0) : 0)
#define ASN mak4_assign
#define ASC mak4_assign_copy
#define MC_ mak4_count
#define MA_ mak4_at
#define SRN sel_registerName
#define RM CGRectMake
#define EA MC("NSArray", "array")
#define MDIC MC("NSMutableDictionary", "new")
#define ASEL(t, s, h) ((!!(t) * 5 + (s)) * 2 + !!(h))
#define AM(a, t) \
        ((a) && (a)->have_m[!!(t)] ? (a)->m[!!(t)] : (struct insets){ 0 })
#define MM(m, a) ((a) < 16 && (a) > 0 ? floor(((m) * (16 / (a))) / 3) : (m))
#define IM(s, t, m) \
        ((s) <= 0 ? (m) : (s) - (t) < 16 ? ceil((m) * (16 / (s)) / 2) : (m))
#define MAXW(h, m) ((h) + (m).l + (m).r)
#define CGRF(c, r, a) \
        CGContextSetRGBFillColor((c), (r)[0], (r)[1], (r)[2], (a))
#define CGT CGContextTranslateCTM
#define CGS CGContextScaleCTM
#define CGP CGContextAddPath
#define CGF CGContextFillPath
#define NFMTS CFNumberFormatterCreateStringWithValue
#define ISF(it)                         \
        (G((it), "bundleIdentifier") && \
         mak4_eq(G((it), "bundleIdentifier"), (id)CFSTR("com.apple.finder")))
#define ACT(s, it)                                                  \
        ((s)->apid ? MSG(int, (s)->apid, "intValue") > 0 &&         \
                             mak4_has(G((it), "pids"), (s)->apid) : \
                     mak4_flag(G((it), "active")))
#define BCLR(b)                                              \
        (RCF(&(b)->line), RCF(&(b)->mask), RCF(&(b)->outer), \
         RCF(&(b)->border), memset((b), 0, sizeof(*(b))))
#define DROP(s, db)                                               \
        (RIMG(&(s)->icg[0]), RIMG(&(s)->icg[1]), RIMG(&(s)->bcg), \
         (s)->bframe = CGRectZero, (s)->bbuilt = 0,               \
         IF((db), (BCLR(&(s)->bd), ASN(&(s)->bstr, 0))))
#define M(s, f, e) { s, (IMP)(f), e }
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }

static int
try_log(const char *w, void (^fn)(void))
{
	return mak4_try_block(fn, ^(id e) {
	  id r = e ? MID(e, "reason") : 0;
	  fprintf(stderr, "Panel exception (%s): %s\n", w,
		  r && mak4_cstr(r) ? mak4_cstr(r) : "unknown");
	});
}
static int
scan_centers(const char *dir, char names[][32], size_t cap, size_t *out_n)
{
	char mf[PATH_MAX], tok[256], arg[256];
	double d[4];
	int fl;
	FILE *fp;
	size_t n = 0;

	*out_n = 0;
	if (snprintf(mf, PATH_MAX, "%s/pieces.tsv", dir) >= PATH_MAX ||
	    !(fp = fopen(mf, "r")))
		return 0;
	while (fscanf(fp, "%255s", tok) == 1) {
		if (!strcmp(tok, "tile") || !strcmp(tok, "frame")) {
			if (fscanf(fp, "%255s %d", arg, &fl) != 2)
				break;
		} else if (!strcmp(tok, "insets") || !strcmp(tok, "margins")) {
			if (fscanf(fp, "%255s %lf %lf %lf %lf", arg, &d[0],
			           &d[1], &d[2], &d[3]) != 5)
				break;
		} else {
			size_t l = strlen(tok);

			if (fscanf(fp, "%lf %lf", &d[0], &d[1]) != 2)
				break;
			if (strncmp(tok, "mask-", 5) && n < cap) {
				if (!strcmp(tok, "center"))
					names[n++][0] = 0;
				else if (l > 7 && l - 7 < 32 &&
				         !strcmp(tok + l - 7, "-center"))
					memcpy(names[n], tok, l - 7),
						names[n++][l - 7] = 0;
			}
		}
	}
	fclose(fp);
	*out_n = n;
	return 1;
}
static int
has_center(char names[][32], size_t n, const char *name)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!strcmp(names[i], name))
			return 1;
	return 0;
}
static struct task_art *
art_open(const char *dir, int top)
{
	static const char *const b[5] = { "", "normal", "focus", "minimized",
	                                  "attention" };
	struct task_art *a;
	struct mak4_frame_margins fm;
	char avail[64][32], pbuf[10][32], name[32], hv[24], pn[128], err[256];
	const char *pfxs[10], *edge, *base, *c[3];
	unsigned idx, k, start, end;
	size_t i, nc, j, navail = 0, np = 0;
	int scanned;

	if (!dir || !*dir)
		return 0;
	top = !!top;
	for (a = themes; a; a = a->next)
		if (a->top == top && !strcmp(a->dir, dir))
			return a->refs++, a;
	if (!(a = calloc(1, sizeof(*a))) || !(a->dir = strdup(dir)))
		goto fail;
	a->top = top;
	for (idx = 0; idx < 20; idx++)
		a->sel[idx] = -1;
	start = (unsigned)(top * 10);
	end = start + 10;
	scanned = scan_centers(dir, avail, 64, &navail);
	if (scanned && navail) {
		for (idx = start; idx < end; idx++) {
			int ok = 0;

			edge = top ? "north-" : "south-";
			base = b[idx / 2 % 5], nc = 0;
			if (idx % 2)
				snprintf(hv, 24, "%s-hover",
				         *base ? base : "launcher"),
					c[nc++] = hv,
					IF(*base, c[nc++] = "hover");
			for (c[nc++] = base, j = 0; j < nc && !ok; j++)
				for (k = 0; k < 2 && !ok; k++)
					snprintf(name, 32, "%s%s",
					         k ? "" : edge, c[j]),
						ok = has_center(avail, navail,
						                name);
			if (!ok)
				continue;
			for (i = 0; i < np && strcmp(pbuf[i], name); i++)
				;
			if (i == np && np < 10)
				strcpy(pbuf[np], name), pfxs[np] = pbuf[np],
							np++;
		}
	}
	a->assets =
		np ? mak4_frame_assets_open_prefixes(dir, pfxs, np, err, 256) :
		     mak4_frame_assets_open(dir, err, 256);
	if (!a->assets) {
		fprintf(stderr, "Task artwork (%s): %s\n", dir, err);
		goto fail;
	}
	for (idx = start; idx < end; idx++) {
		int ok = 0;
		edge = top ? "north-" : "south-";
		base = b[idx / 2 % 5], nc = 0;
		if (idx % 2)
			snprintf(hv, 24, "%s-hover",
			         *base ? base : "launcher"),
				c[nc++] = hv, IF(*base, c[nc++] = "hover");
		for (c[nc++] = base, j = 0; j < nc && !ok; j++)
			for (k = 0; k < 2 && !ok; k++)
				snprintf(name, 32, "%s%s", k ? "" : edge,
				         c[j]),
					snprintf(pn, 128, "%s%s",
					         *name ? name : "",
					         *name ? "-center" : "center"),
					ok = mak4_frame_assets_find(a->assets,
					                            pn) != 0;
		if (!ok)
			continue;
		for (i = 0; i < a->count && strcmp(a->names[i], name); i++)
			;
		IF(i == a->count, strcpy(a->names[a->count++], name)),
			a->sel[idx] = (int)i;
	}
	{
		int s = a->sel[ASEL(top, 1, 0)];

		if (s >= 0 &&
		    mak4_frame_assets_margins(a->assets, a->names[s], &fm))
			a->m[top] = (struct insets){ fm.left, fm.top, fm.right,
			                             fm.bottom },
			a->have_m[top] = 1;
	}
	return a->refs = 1, a->next = themes, themes = a;
fail:
	return IF(a, free(a->dir)), free(a), (struct task_art *)0;
}
FN(static void, art_close, (struct task_art * a),
   struct task_art **p = &themes;
   if (!a || --a->refs) return; while (*p && *p != a) p = &(*p)->next;
   IF(*p == a, *p = a->next), mak4_raster_clear(&a->imgs),
   mak4_frame_assets_close(a->assets), free(a->dir), free(a))
static CGImageRef
art_image(struct task_art *a, int top, unsigned st, int hov, double w,
          double h, double sc)
{
	static const char *const ed[4] = { "top", "bottom", "left", "right" };
	static const unsigned bt[4] = { MAK4_BORDER_TOP, MAK4_BORDER_BOTTOM,
	                                MAK4_BORDER_LEFT, MAK4_BORDER_RIGHT };
	int idx, i;
	struct mak4_raster_key key;
	CGImageRef img;
	char n[160], err[256];
	unsigned b = 0;
	if (!a || st >= 5 || (idx = a->sel[ASEL(top, st, hov)]) < 0)
		return 0;
	key = (struct mak4_raster_key){ "", idx, 0, 0, w, h, sc };
	if ((img = mak4_raster_get(&a->imgs, &key)))
		return img;
	for (i = 0; i < 4; i++)
		if (snprintf(n, 160, "%s-%s", a->names[idx], ed[i]) < 160 &&
		    mak4_frame_assets_find(a->assets, n))
			b |= bt[i];
	if ((img = mak4_frame_assets_render_frame(a->assets, a->names[idx], w,
	                                          h, sc, b, err, 256)))
		mak4_raster_put(&a->imgs, &key, img, 4 * 1024 * 1024, 16);
	return img;
}
FN(static CGRect, icon_box, (double w, double h, double min, struct insets m),
   double t = IM(h, m.t + m.b, m.t);
   double bt = IM(h, m.t + m.b, m.b);
   double bw = fmax(0, fmin(min, h) - IM(w, m.l + m.r, m.l) -
                               IM(w, m.l + m.r, m.r));
   return RM((w - bw) / 2, t, bw, fmax(0, h - t - bt)))
static struct bcolors
load_bcolors(const char *path)
{
	struct bcolors c = { { 0, 0, 0 },
	                     { 61 / 255., 174 / 255., 233 / 255. },
	                     { 230 / 255., 231 / 255., 232 / 255. } };
	FILE *f;
	char line[128], key[32];
	int r, g, b;
	double *t;
	if (!path || !(f = fopen(path, "r")))
		return c;
	while (fgets(line, 128, f))
		if (sscanf(line, "%31[a-z]=%d,%d,%d", key, &r, &g, &b) == 4 &&
		    (t = !strcmp(key, "text")       ? c.text :
		         !strcmp(key, "background") ? c.bg :
		         !strcmp(key, "highlight")  ? c.hi :
		                                      0))
			t[0] = r / 255., t[1] = g / 255., t[2] = b / 255.;
	return fclose(f), c;
}
FN(static CTLineRef, badge_line,
   (CFStringRef txt, double px, const double rgb[3], struct badge *b),
   CGColorRef col = CGColorCreateSRGB(rgb[0], rgb[1], rgb[2], 1);
   CTLineRef r; CGFloat a; CGFloat d; if (!col) return 0;
   r = mak4_text_line(txt, 0, col, px), CGColorRelease(col);
   return IF(r, (b->w = CTLineGetTypographicBounds(r, &a, &d, 0), b->asc = a,
                 b->desc = d)),
          r)
FN(static CGPathRef, pill, (CGRect rc, double in),
   CGRect r = CGRectInset(rc, in, in);
   double rad = fmin(r.size.width, r.size.height) / 2;
   return CGPathCreateWithRoundedRect(r, rad, rad, 0))
static const struct badge *
btn_badge(struct btn_data *s)
{
	CFStringRef lbl = (CFStringRef)s->btxt, txt = 0, saved;
	CFLocaleRef cur;
	struct badge nx = { 0 };
	char buf[32];
	const char *d;
	long long n;
	double h = round(s->irect.size.width * 0.45), w, off, rt, px;
	if (!lbl || !CFStringGetLength(lbl))
		RCF(&s->b_lbl), RCF(&s->b_txt), RCF(&s->b_loc), RCF(&s->b_fmt);
	else if ((cur = CFLocaleCopyCurrent())) {
		if (!s->b_loc || !CFEqual(cur, s->b_loc))
			RCF(&s->b_lbl), RCF(&s->b_txt), RCF(&s->b_loc),
				RCF(&s->b_fmt), s->b_loc = cur;
		else
			CFRelease(cur);
		if (s->b_txt && s->b_lbl && CFEqual(s->b_lbl, lbl))
			txt = s->b_txt;
		else {
			if (CFStringGetLength(lbl) < 20 &&
			    CFStringGetCString(lbl, buf, 32,
			                       kCFStringEncodingASCII) &&
			    *(d = buf + (buf[0] == '-')) &&
			    strspn(d, "0123456789") == strlen(d)) {
				n = strtoll(buf, 0, 10);
				if (n < 0)
					txt = CFRetain(CFSTR("\xe2\x80\x94"));
				else if (n > 9999)
					txt = CFRetain(CFSTR("9,999+"));
				else if (s->b_fmt ||
				         (s->b_fmt = CFNumberFormatterCreate(
						  0, s->b_loc, 1)))
					txt = NFMTS(0, s->b_fmt,
					            kCFNumberLongLongType, &n);
			}
			IF(!txt, txt = CFRetain(lbl));
			if ((saved = CFStringCreateCopy(0, lbl)))
				RCF(&s->b_lbl), RCF(&s->b_txt),
					s->b_lbl = saved, s->b_txt = txt;
			else
				CFRelease(txt), txt = 0;
		}
	}
	if ((id)txt == s->bstr || (txt && mak4_eq((id)txt, s->bstr)))
		return &s->bd;
	if (!txt || !CFStringGetLength(txt) || s->ibox.size.height < 16 ||
	    h <= 0)
		return BCLR(&s->bd), ASC(&s->bstr, (id)txt), DROP(s, 0),
		       &s->bd;
	if (!(nx.line = badge_line(txt, 100, s->bcol.text, &nx)))
		return &s->bd;
	if (nx.asc + nx.desc <= 0)
		return CFRelease(nx.line), BCLR(&s->bd),
		       ASC(&s->bstr, (id)txt), DROP(s, 0), &s->bd;
	px = fmax(5, 100 * fmin(36, round(h)) / (nx.asc + nx.desc)),
	CFRelease(nx.line);
	if (!(nx.line = badge_line(txt, px, s->bcol.text, &nx)))
		return &s->bd;
	w = fmax(h, round(nx.w + h / 4)), rt = CGRectGetMaxX(s->ibox);
	off = round(fmax(2, s->ibox.size.width / 32));
	nx.r = RM(rt - w, s->ibox.origin.y + off, w, h);
	nx.mask = pill(
		RM(rt - w - off, s->ibox.origin.y, w + off * 2, h + off * 2),
		0);
	nx.outer = pill(nx.r, 0), nx.border = pill(nx.r, 0.5);
	if (!nx.mask || !nx.outer || !nx.border)
		return BCLR(&nx), &s->bd;
	return BCLR(&s->bd), s->bd = nx, ASC(&s->bstr, (id)txt), DROP(s, 0),
	                     &s->bd;
}
static CGRect
icon_content(id img)
{
	id c;
	CGSize sz;
	CGRect prop = RM(0, 0, 64, 64), res = CGRectZero, b;
	CGImageRef bm;
	double pw, ph, side, x, top, sx, sy;
	size_t w, h;
	unsigned char *px;
	if (!img || (sz = MSG(CGSize, img, "size")).width <= 0 ||
	    sz.height <= 0)
		return CGRectZero;
	if ((c = mak4_assoc(img, &icon_content_key)))
		return MRECT(c, "rectValue");
	bm = MSG3(CGImageRef, img,
	          "CGImageForProposedRect:context:hints:", CGRect *, &prop, id,
	          0, id, 0);
	if (!bm || !(px = mak4_image_pixels_limit(bm, &w, &h, 8192)))
		return CGRectZero;
	pw = (double)CGImageGetWidth(bm), ph = (double)CGImageGetHeight(bm);
	b = mak4_image_alpha_bounds(px, (int)w, (int)h, 96), free(px);
	if (!CGRectIsEmpty(b))
		side = fmin(fmax(b.size.width, b.size.height), fmin(pw, ph)),
		x = fmin(fmax(CGRectGetMidX(b) - side / 2, 0), pw - side),
		top = fmin(fmax(CGRectGetMidY(b) - side / 2, 0), ph - side),
		sx = sz.width / pw, sy = sz.height / ph,
		res = RM(x * sx, (ph - top - side) * sy, side * sx, side * sy);
	return mak4_setassoc(img, &icon_content_key, mak4_rectval(res)), res;
}
static id
compact_icon(id src)
{
	CGRect prop, dst, b;
	CGSize sz;
	CGContextRef ctx, c2;
	CGImageRef bm, cg, sub, tight;
	double sc, dw, dh, bw, bh;
	id gc, cur, res = 0;
	if (!src || (sz = MSG(CGSize, src, "size")).width <= 0 ||
	    sz.height <= 0)
		return 0;
	if (!(ctx = mak4_frame_context(96, 96)))
		return (id)CFRetain(src);
	sc = 48.0 / fmax(sz.width, sz.height);
	dw = sz.width * sc, dh = sz.height * sc;
	prop = RM(0, 0, dw, dh);
	CGS(ctx, 2, 2);
	gc = CLS("NSGraphicsContext");
	MV(gc, "saveGraphicsState");
	cur = MSG2(id, gc,
	           "graphicsContextWithCGContext:flipped:", CGContextRef, ctx,
	           BOOL, NO);
	S(gc, "setCurrentContext:", cur);
	bm = MSG3(CGImageRef, src,
	          "CGImageForProposedRect:context:hints:", CGRect *, &prop, id,
	          cur, id, 0);
	if (bm) {
		bw = (double)CGImageGetWidth(bm);
		bh = (double)CGImageGetHeight(bm);
		if (bw > 0 && bh > 0) {
			sc = 48.0 / fmax(bw, bh);
			dw = bw * sc, dh = bh * sc;
		}
		dst = RM((48.0 - dw) / 2.0, (48.0 - dh) / 2.0, dw, dh);
		CGContextDrawImage(ctx, dst, bm);
	} else {
		dst = RM((48.0 - dw) / 2.0, (48.0 - dh) / 2.0, dw, dh);
		MSG4(void, src,
		     "drawInRect:fromRect:operation:fraction:", CGRect, dst,
		     CGRect, CGRectZero, size_t, 1, CGFloat, 1.0);
	}
	MV(gc, "restoreGraphicsState");
	b = mak4_image_alpha_bounds(CGBitmapContextGetData(ctx), 96, 96, 96);
	cg = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (cg && !CGRectIsEmpty(b)) {
		double side = fmin(fmax(b.size.width, b.size.height), 96.0);
		double cx = fmin(fmax(CGRectGetMidX(b) - side / 2.0, 0.0),
		                 96.0 - side);
		double cy = fmin(fmax(CGRectGetMidY(b) - side / 2.0, 0.0),
		                 96.0 - side);
		CGRect crop = CGRectIntersection(
			CGRectIntegral(RM(cx, cy, side, side)),
			RM(0, 0, 96, 96));

		if (crop.size.width > 0 && crop.size.height > 0 &&
		    (crop.size.width < 96.0 || crop.size.height < 96.0) &&
		    (sub = CGImageCreateWithImageInRect(cg, crop))) {
			size_t cw = (size_t)crop.size.width;
			size_t ch = (size_t)crop.size.height;

			if ((c2 = mak4_frame_context(cw, ch))) {
				CGContextDrawImage(
					c2, RM(0, 0, (CGFloat)cw, (CGFloat)ch),
					sub);
				tight = CGBitmapContextCreateImage(c2);
				CGContextRelease(c2);
				if (tight)
					CGImageRelease(cg), cg = tight;
			}
			CGImageRelease(sub);
		}
	}
	if (cg) {
		res = MSG2(id, MID(CLS("NSImage"), "alloc"),
		           "initWithCGImage:size:", CGImageRef, cg, CGSize,
		           CGSizeMake(48, 48));
		if (res) {
			mak4_setassoc(res, &icon_content_key,
			              mak4_rectval(RM(0, 0, 48, 48)));
			mak4_setassoc(res, &icon_cg_key, (id)cg);
		}
		CGImageRelease(cg);
	}
	return res ? res : (id)CFRetain(src);
}
static id
shared_icon(id ustr)
{
	static id cache;
	id k = ustr ? ustr : STR(""), ic, u, ws, out;
	void *pool;
	IF(!cache, cache = MDIC);
	if ((ic = K(cache, k)))
		return ic;
	pool = objc_autoreleasePoolPush();
	u = M1(CLS("NSURL"), "URLWithString:", k), ws = mak4_ws();
	ic = u && MB(u, "isFileURL") ?
	             M1(ws, "iconForFile:", MID(u, "path")) :
	             M1(ws, "iconForContentType:",
	                M1(CLS("UTType"),
	                   "typeWithFilenameExtension:", STR("webloc")));
	out = compact_icon(ic);
	objc_autoreleasePoolPop(pool);
	if (out) {
		IF(MC_(cache) >= 64, MV(cache, "removeAllObjects"));
		mak4_set(cache, k, out), CFRelease(out);
		return K(cache, k);
	}
	return 0;
}
FN(static id, btn_init, (id self, SEL cmd, CGRect f), id cell;
   if (!(self = MSUPER1(id, self, objc_getClass("NSButton"), cmd, CGRect,
                        f))) return 0;
   B(self, "setWantsLayer:", YES), B(self, "setBordered:", NO),
   MV1(self, "setLayerContentsRedrawPolicy:", long, 1),
   MV1(self, "setFocusRingType:", size_t, 1), S(self, "setTitle:", STR("")),
   S(self, "setImage:", 0);
   return IF((cell = MID(self, "cell")),
             MV1(cell, "setHighlightsBy:", size_t, 0)),
          self)
static void
btn_dealloc(id self, SEL cmd)
{
	struct btn_data *s = BS(self);
	id *p[7] = { &s->ident,    &s->icon,     &s->btxt,    &s->track,
	             &s->layer[0], &s->layer[1], &s->layer[2] };
	int i;
	objc_destroyWeak(&s->owner), RIMG(&s->fcg[0]), RIMG(&s->fcg[1]),
		DROP(s, 1);
	for (RCF(&s->b_lbl), RCF(&s->b_txt), RCF(&s->b_loc), RCF(&s->b_fmt),
	     i = 0;
	     i < 7; i++)
		ASN(p[i], 0);
	MSUPER(void, self, objc_getClass("NSButton"), cmd);
}
FN(static void, btn_layers, (id self), struct btn_data *s = BS(self);
   id root = MID(self, "layer"); id l; int i;
   for (i = 0; root && i < 3; i++) if (!s->layer[i])
           l = MC("CALayer", "layer"),
   S(l, "setActions:", mak4_no_layer_actions()),
   S(l, "setContentsGravity:", kCAGravityResize), S(root, "addSublayer:", l),
   ASN(&s->layer[i], l))
FN(static void, btn_tracking, (id self, SEL cmd),
   struct btn_data *s = BS(self);
   id a;
   if (!s->track) a = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
                           "initWithRect:options:owner:userInfo:", CGRect,
                           CGRectZero, size_t, 0x281UL, id, self, id, 0),
   ASN(&s->track, a), CFRelease(a), S(self, "addTrackingArea:", s->track);
   MSUPER(void, self, objc_getClass("NSButton"), cmd))
static uint64_t
icon_uid(id img)
{
	static const char ikey = 0;
	static uint64_t next_id;
	id v;
	uint64_t uid;
	if (!img)
		return 0;
	if ((v = mak4_assoc(img, &ikey)))
		return MSG(uint64_t, v, "unsignedLongLongValue");
	uid = ++next_id;
	mak4_setassoc(img, &ikey,
	              MSG1(id, CLS("NSNumber"),
	                   "numberWithUnsignedLongLong:", uint64_t, uid));
	return uid;
}
static CGImageRef
shared_icon_cg(struct btn_data *s, size_t w, size_t h, int hi)
{
	struct icon_cg_entry {
		uint64_t uid;
		size_t w, h;
		int hi;
		CGImageRef cg;
	};
	static struct icon_cg_entry lru[64];
	static size_t count;
	CGImageRef att =
		s->icon ? (CGImageRef)mak4_assoc(s->icon, &icon_cg_key) : 0;
	uint64_t uid;
	CGImageRef base = 0;
	CGContextRef ctx;
	id gc = CLS("NSGraphicsContext");
	struct icon_cg_entry hit;
	size_t i;

	if (!hi && att)
		return att;
	uid = icon_uid(s->icon);
	if (uid) {
		for (i = count; i-- > 0;)
			if (lru[i].uid == uid && lru[i].w == w &&
			    lru[i].h == h && lru[i].hi == !!hi) {
				hit = lru[i];
				memmove(&lru[i], &lru[i + 1],
				        (count - i - 1) * sizeof(*lru));
				lru[count - 1] = hit;
				return hit.cg;
			}
	}
	if (!(ctx = mak4_frame_context(w, h)))
		return 0;
	if (att) {
		CGContextDrawImage(ctx, RM(0, 0, (CGFloat)w, (CGFloat)h), att);
	} else {
		MV(gc, "saveGraphicsState");
		S(gc, "setCurrentContext:",
		  MSG2(id, gc, "graphicsContextWithCGContext:flipped:",
		       CGContextRef, ctx, BOOL, NO));
		MSG4(void, s->icon,
		     "drawInRect:fromRect:operation:fraction:", CGRect,
		     RM(0, 0, (CGFloat)w, (CGFloat)h), CGRect, s->icont,
		     size_t, 1, CGFloat, 1.0);
		MV(gc, "restoreGraphicsState");
	}
	IF(hi, mak4_icon_highlight((void *)CGBitmapContextGetData(ctx), w * h,
	                           0.7));
	base = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (base && uid) {
		if (count == 64) {
			CGImageRelease(lru[0].cg);
			memmove(&lru[0], &lru[1], 63 * sizeof(*lru));
			count--;
		}
		lru[count++] = (struct icon_cg_entry){ uid, w, h, !!hi, base };
	}
	return base;
}
static CGImageRef
btn_icon_cg(struct btn_data *s, int hi)
{
	unsigned slot = !!hi;
	CGFloat sc = s->sc > 0 ? s->sc : 2;
	size_t w, h;
	CGContextRef ctx;
	const struct badge *b;
	CGImageRef base;
	if (s->icg[slot])
		return s->icg[slot];
	if (!s->icon || s->irect.size.width <= 0 || s->irect.size.height <= 0)
		return 0;
	w = (size_t)lround(s->irect.size.width * sc),
	h = (size_t)lround(s->irect.size.height * sc);
	if (!w || !h || !(base = shared_icon_cg(s, w, h, hi)))
		return 0;
	b = btn_badge(s);
	if (!b->line)
		return s->icg[slot] = CGImageRetain(base);
	if (!(ctx = mak4_frame_context(w, h)))
		return s->icg[slot] = CGImageRetain(base);
	CGContextDrawImage(ctx, RM(0, 0, (CGFloat)w, (CGFloat)h), base);
	CGContextSaveGState(ctx), CGT(ctx, 0, (CGFloat)h), CGS(ctx, sc, -sc),
		CGT(ctx, -s->irect.origin.x, -s->irect.origin.y),
		CGContextSetBlendMode(ctx, kCGBlendModeDestinationOut),
		CGP(ctx, b->mask), CGContextSetGrayFillColor(ctx, 0, 1),
		CGF(ctx), CGContextRestoreGState(ctx);
	return s->icg[slot] = CGBitmapContextCreateImage(ctx),
	       CGContextRelease(ctx), s->icg[slot];
}
static CGImageRef
btn_badge_cg(struct btn_data *s)
{
	const struct badge *b = btn_badge(s);
	CGFloat sc = s->sc > 0 ? s->sc : 2;
	CGRect f;
	size_t pw, ph;
	CGContextRef ctx;
	if (s->bbuilt)
		return s->bcg;
	if ((s->bbuilt = 1, !b->line))
		return 0;
	f = CGRectIntegral(CGRectInset(b->r, -1, -1));
	pw = (size_t)lround(f.size.width * sc),
	ph = (size_t)lround(f.size.height * sc);
	if (!pw || !ph || !(ctx = mak4_frame_context(pw, ph)))
		return 0;
	CGT(ctx, 0, (CGFloat)ph), CGS(ctx, sc, -sc),
		CGT(ctx, -f.origin.x, -f.origin.y);
	CGP(ctx, b->outer), CGRF(ctx, s->bcol.bg, 1), CGF(ctx);
	CGP(ctx, b->outer), CGRF(ctx, s->bcol.hi, 0.3), CGF(ctx);
	CGP(ctx, b->border),
		CGContextSetRGBStrokeColor(ctx, s->bcol.hi[0], s->bcol.hi[1],
		                           s->bcol.hi[2], 1);
	CGContextSetLineWidth(ctx, 1), CGContextStrokePath(ctx);
	CGT(ctx, b->r.origin.x + (b->r.size.width - b->w) / 2,
	    b->r.origin.y + (b->r.size.height - b->asc - b->desc) / 2 +
	            b->asc);
	CGS(ctx, 1, -1),
		CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 0, 0), CTLineDraw(b->line, ctx);
	return s->bframe = f, s->bcg = CGBitmapContextCreateImage(ctx),
	       CGContextRelease(ctx), s->bcg;
}
static void
btn_update_layer(id self, SEL cmd)
{
	struct btn_data *s = BS(self);
	CGFloat sc = s->sc > 0 ? s->sc : 2;
	CGImageRef img[3] = { s->fcg[!!s->hover], btn_icon_cg(s, s->hover),
	                      btn_badge(s)->line ? btn_badge_cg(s) : 0 };
	CGRect r[3] = { mak4_bounds(self), s->irect, s->bframe };
	int i;
	for ((void)cmd, btn_layers(self), mak4_tx_begin(), i = 0; i < 3; i++)
		if (s->layer[i])
			MV1(s->layer[i], "setFrame:", CGRect, r[i]),
				S(s->layer[i], "setContents:", (id)img[i]),
				MV1(s->layer[i], "setContentsScale:", CGFloat,
				    sc),
				B(s->layer[i], "setHidden:", !img[i]);
	mak4_tx_commit();
}
static id
btn_ctx_menu(struct btn_data *s, CGFloat *eo, int *to)
{
	id o = objc_loadWeakRetained(&s->owner), win, scr, num, m = 0;
	uint32_t did = 0;
	struct app_data *as;
	if (!o)
		return 0;
	as = AS(o), IF(eo, *eo = as->pedge), IF(to, *to = as->top);
	win = MID(o, "window"), scr = win ? MID(win, "screen") : 0;
	IF((num = scr ? G(MID(scr, "deviceDescription"), "NSScreenNumber") :
	                0),
	   did = MSG(unsigned int, num, "unsignedIntValue"));
	if (as->model)
		m = did && mak4_responds(as->model,
		                         "contextMenuForItem:displayID:") ?
		            MSG2(id, as->model,
		                 "contextMenuForItem:displayID:", id, s->ident,
		                 uint32_t, did) :
		            M1(as->model, "contextMenuForItem:", s->ident);
	return CFRelease(o), m;
}
static void
btn_right_down(id self, SEL cmd, id ev)
{
	(void)cmd, try_log("task rightMouseDown", ^{
	  CGFloat edge = NAN;
	  int top = 0;
	  id menu = btn_ctx_menu(BS(self), &edge, &top), win;
	  CGRect r;
	  if (!menu)
		  return;
	  if (isnan(edge) || !(win = MID(self, "window")))
		  MSG3(void, CLS("NSMenu"),
		       "popUpContextMenu:withEvent:forView:", id, menu, id, ev,
		       id, self);
	  else
		  r = MSG1(CGRect, win, "convertRectToScreen:", CGRect,
			   MSG2(CGRect, self, "convertRect:toView:", CGRect,
			        mak4_bounds(self), id, 0)),
		  mak4_popup_menu_present(menu, r.origin.x, edge, top);
	});
}
static void
btn_mouse_or_click(id self, SEL cmd, id arg)
{
	struct btn_data *s = BS(self);
	size_t saved = s->pmods, mods;
	if (cmd == SRN("mouseDown:")) {
		if ((mods = MSG(size_t, arg, "modifierFlags")) & (1UL << 18)) {
			btn_right_down(self, 0, arg);
			return;
		}
		s->pmods = mods, saved = 0;
	} else
		s->pmods = 0;
	mak4_try_rethrow(
		^{
		  MSUPER1(void, self, objc_getClass("NSButton"), cmd, id, arg);
		},
		^{
		  s->pmods = saved;
		});
}
static BOOL
btn_ax_show_menu(id self, SEL cmd)
{
	__block BOOL ok = NO;
	return (void)cmd,
	       try_log("task accessibilityPerformShowMenu",
	               ^{
			 CGFloat edge = NAN;
			 int top = 0;
			 id menu = MB(self, "isEnabled") ?
			                   btn_ctx_menu(BS(self), &edge,
			                                &top) :
			                   0,
			    win;
			 CGRect r;
			 if (!menu)
				 return;
			 if (isnan(edge) || !(win = MID(self, "window")))
				 MSG3(BOOL, menu,
				      "popUpMenuPositioningItem:atLocation:"
				      "inView:",
				      id, 0, CGPoint,
				      CGPointMake(
					      0,
					      mak4_bounds(self).size.height),
				      id, self),
					 ok = YES;
			 else
				 r = MSG1(CGRect, win,
				          "convertRectToScreen:", CGRect,
				          MSG2(CGRect, self,
				               "convertRect:toView:", CGRect,
				               mak4_bounds(self), id, 0)),
				 (void)mak4_popup_menu_present(
					 menu, r.origin.x, edge, top),
				 ok = YES;
		       }),
	       ok;
}
static BOOL
btn_ax_press(id self, SEL cmd)
{
	struct btn_data *s = BS(self);
	size_t saved = s->pmods;
	__block BOOL ok = NO;
	if ((void)cmd, !MB(self, "isEnabled"))
		return NO;
	s->pmods = 0;
	mak4_try_rethrow(
		^{
		  ok = MSG2(BOOL, self, "sendAction:to:", SEL,
		            MSG(SEL, self, "action"), id, MID(self, "target"));
		},
		^{
		  s->pmods = saved;
		});
	return ok;
}
FN(static BOOL, ret_yes, (id s, SEL c), return (void)s, (void)c, YES)
FN(static BOOL, ret_no, (id s, SEL c), return (void)s, (void)c, NO)
FN(static BOOL, ret_1st, (id s, SEL c, id v), return (void)s, (void)c, (void)v,
   YES)
FN(static CGRect, btn_irect, (id s, SEL c), return (void)c, BS(s)->irect)
FN(static BOOL, btn_ax_sel, (id s, SEL c), return (void)c, BS(s)->active != 0)
FN(static void, btn_layout, (id s, SEL c), (void)c, btn_layers(s), ND(s))
FN(static void, btn_hover, (id s, SEL c, id v), (void)v,
   BS(s)->hover = c == SRN("mouseEntered:"), ND(s))
FN(static void, set_btn_icon, (id b, id img),
   if (BS(b)->icon != img) ASN(&BS(b)->icon, img),
   BS(b)->icont = icon_content(img), RIMG(&BS(b)->icg[0]),
   RIMG(&BS(b)->icg[1]), ND(b))
FN(static void, btn_set_icon, (id s, SEL c, id v), (void)c, set_btn_icon(s, v))
FN(static void, btn_set_badge, (id s, SEL c, id v), (void)c,
   IF(v != BS(s)->btxt && (!v || !mak4_eq(v, BS(s)->btxt)),
      (ASC(&BS(s)->btxt, v), DROP(BS(s), 0), ND(s))))
static Class
init_btn_class(void)
{
	static const struct mak4_method_desc m[] = {
		M("initWithFrame:", btn_init, 0),
		M("dealloc", btn_dealloc, 0),
		M("iconRect", btn_irect, "{CGRect={CGPoint=dd}{CGSize=dd}}@:"),
		M("setIconImage:", btn_set_icon, "v@:@"),
		M("setBadgeText:", btn_set_badge, "v@:@"),
		M("updateTrackingAreas", btn_tracking, 0),
		M("mouseEntered:", btn_hover, 0),
		M("mouseExited:", btn_hover, 0),
		M("isFlipped", ret_yes, 0),
		M("isOpaque", ret_no, 0),
		M("wantsUpdateLayer", ret_yes, 0),
		M("layout", btn_layout, 0),
		M("updateLayer", btn_update_layer, 0),
		M("acceptsFirstMouse:", ret_1st, 0),
		M("isAccessibilitySelected", btn_ax_sel, "B@:"),
		M("mouseDown:", btn_mouse_or_click, 0),
		M("rightMouseDown:", btn_right_down, 0),
		M("accessibilityPerformShowMenu", btn_ax_show_menu, "B@:"),
		M("performClick:", btn_mouse_or_click, 0),
		M("accessibilityPerformPress", btn_ax_press, "B@:")
	};
	if (!btn_cls)
		btn_cls = mak4_define_class("NSButton", "MAK4TaskButton",
		                            sizeof(struct btn_data), m, 20,
		                            &btn_off);
	return btn_cls;
}
static id
app_init(id self, SEL cmd, id dir, id model)
{
	struct app_data *s;
	if ((void)cmd,
	    !(self = MSUPER1(id, self, objc_getClass("NSView"),
	                     SRN("initWithFrame:"), CGRect, RM(0, 0, 0, 24))))
		return 0;
	B(self, "setWantsLayer:", YES),
		MV1(self, "setLayerContentsRedrawPolicy:", long, 1);
	s = AS(self), s->weak = wbox_new(self), s->bcol = load_bcolors(0);
	s->top = 1, s->theme = art_open(FSR(dir), s->top), ASC(&s->adir, dir),
	ASN(&s->model, model);
	s->btns = MDIC, s->pedge = NAN, ASN(&s->items, EA);
	S(self, "setAccessibilityRole:", NSAccessibilityGroupRole);
	return S(self, "setAccessibilityLabel:", STR("Applications")), self;
}
FN(static void, app_noop, (id s, SEL c), (void)s, (void)c)
FN(static id, app_btns, (id s, SEL c), return (void)c,
   AS(s)->tbtns ? AS(s)->tbtns : EA)
FN(static id, app_assets, (id s, SEL c), return (void)c, AS(s)->adir)
FN(static id, app_items, (id s, SEL c), return (void)c, AS(s)->items)
FN(static CGFloat, app_scale, (id s, SEL c), return (void)c, AS(s)->rsc)
FN(static void, app_set_popup, (id s, SEL c, CGFloat v), (void)c,
   AS(s)->pedge = v)
FN(static void, app_set_fail, (id s, SEL c, err_blk v), (void)c,
   mak4_assign_block(&AS(s)->failed, v))
FN(static void, app_set_scale, (id s, SEL c, CGFloat v), (void)c,
   IF((v == 0 || v == 1 || v == 2) && AS(s)->rsc != v,
      (AS(s)->rsc = v, NL(s))))
static void
app_set_top(id self, SEL cmd, BOOL v)
{
	struct app_data *s = AS(self);
	int top = v != 0;
	struct task_art *t;

	if ((void)cmd, s->top == top)
		return;
	s->top = top;
	t = art_open(FSR(s->adir), s->top);
	art_close(s->theme);
	s->theme = t;
	s->trev++;
	II(self), NL(self), ND(self);
}
FN(static void, app_set_inset, (id s, SEL c, CGFloat v), (void)c,
   IF(AS(s)->linset != v, (AS(s)->linset = v, II(s), NL(s))))
FN(static void, app_set_fsize, (id s, SEL c, CGSize v),
   MSUPER1(void, s, objc_getClass("NSView"), c, CGSize, v), II(s), NL(s))
FN(static void, app_backing, (id s, SEL c),
   MSUPER(void, s, objc_getClass("NSView"), c), NL(s))
FN(static void, app_set_assets, (id self, SEL cmd, id dir),
   struct app_data *s = AS(self);
   struct task_art * t; if ((void)cmd, s->adir &&mak4_eq(s->adir, dir)) return;
   t = art_open(FSR(dir), s->top), ASC(&s->adir, dir), art_close(s->theme),
   s->theme = t, s->trev++, II(self), NL(self), ND(self))
FN(static void, app_set_active_pid, (id self, SEL cmd, id pid),
   struct app_data *s = AS(self);
   size_t i; size_t n; id it; id k; id b;
   if ((void)cmd, s->apid == pid || (s->apid && mak4_eq(s->apid, pid))) return;
   for (ASC(&s->apid, pid), i = 0, n = MC_(s->items); i < n;
        i++) if ((k = G((it = MA_(s->items, i)), "id")) && (b = K(s->btns, k)))
           BS(b)
                   ->active = ACT(s, it);
   NL(self))
static void
app_set_items(id self, SEL cmd, id items)
{
	struct app_data *s = AS(self);
	id keep, ks, it, role, ident, b, icon, lbl, arr;
	size_t i, n;
	if ((void)cmd, s->items && mak4_eq(s->items, items))
		return;
	ASC(&s->items, items), s->tcnt = s->has_l = 0,
			       keep = MC("NSMutableSet", "new");
	for (i = 0, n = MC_(s->items); i < n; i++) {
		it = MA_(s->items, i),
		ISF(it) ? (s->has_l = 1) : (void)s->tcnt++;
		if ((role = G(it, "role")) &&
		    mak4_eq(role, (id)CFSTR("spacer")))
			continue;
		mak4_add(keep, (ident = G(it, "id")));
		if (!(b = K(s->btns, ident))) {
			Class c = init_btn_class();
			if (!c)
				continue;
			b = MSG1(id, MID((id)c, "alloc"),
			         "initWithFrame:", CGRect, CGRectZero);
			ASC(&BS(b)->ident, ident),
				objc_initWeak(&BS(b)->owner, self);
			S(b, "setTarget:", self),
				MV1(b, "setAction:", SEL, SRN("openTask:"));
			mak4_set(s->btns, ident, b), S(self, "addSubview:", b),
				CFRelease(b);
		}
		btn_set_badge(b, 0, G(it, "badge"));
		IF(memcmp(&BS(b)->bcol, &s->bcol, sizeof(s->bcol)),
		   (BS(b)->bcol = s->bcol, DROP(BS(b), 1), ND(b)));
		BS(b)->active = ACT(s, it), lbl = G(it, "label");
		S(b, "setAccessibilityLabel:", lbl), S(b, "setToolTip:", lbl);
		icon = ISF(it) ? s->ficon : 0;
		if (!icon)
			icon = shared_icon(G(it, "url"));
		set_btn_icon(b, icon);
	}
	for (ks = mak4_copy(MID(s->btns, "allKeys")), i = 0, n = MC_(ks);
	     i < n; i++)
		if (!mak4_has(keep, (ident = MA_(ks, i))))
			b = K(s->btns, ident), B(b, "setEnabled:", NO),
			S(b, "setTarget:", 0), MV1(b, "setAction:", SEL, 0),
			MV(b, "removeFromSuperview"), mak4_del(s->btns, ident);
	for (CFRelease(ks), CFRelease(keep), arr = mak4_arr(), i = 0,
	                                     n = MC_(s->items);
	     i < n; i++)
		if ((ident = G(MA_(s->items, i), "id")) &&
		    (b = K(s->btns, ident)))
			mak4_add(arr, b);
	ASC(&s->tbtns, arr), II(self), NL(self);
}
FN(static void, app_set_finder_icon, (id self, SEL cmd, id icon),
   struct app_data *s = AS(self);
   size_t i; size_t n; id it; id k; id b;
   for ((void)cmd, ASN(&s->ficon, icon), i = 0, n = MC_(s->items); i < n;
        i++) if (ISF((it = MA_(s->items, i))) && (k = G(it, "id")) &&
                 (b = K(s->btns, k)))
           set_btn_icon(b, icon ? icon : shared_icon(G(it, "url")));
   ND(self))
FN(static void, app_set_colors, (id self, SEL cmd, id path),
   struct app_data *s = AS(self);
   id vals = MID(s->btns, "allValues"); id b; size_t i; size_t n;
   for ((void)cmd, ASC(&s->cfile, path), s->bcol = load_bcolors(FSR(path)),
        i = 0, n = MC_(vals);
        i < n; i++) b = MA_(vals, i),
   IF(memcmp(&BS(b)->bcol, &s->bcol, sizeof(s->bcol)),
      (BS(b)->bcol = s->bcol, DROP(BS(b), 1))),
   ND(b))
FN(static double, launcher_space, (id self), struct app_data *s = AS(self);
   double h = mak4_bounds(self).size.height; double slot; double mw;
   struct insets m; if (!s->has_l) return 0;
   slot = fmax(0, h - fmax(0, s->linset) * 2);
   if (s->theme) m = AM(s->theme, s->top), mw = MAXW(h, m),
   slot = fmax(slot, icon_box(mw, h, mw, m).size.width);
   return slot + 4)
FN(static CGSize, app_intrinsic, (id s, SEL c),
   double h = mak4_bounds(s).size.height;
   return (void)c,
          CGSizeMake(AS(s)->theme ?
                             launcher_space(s) +
                                     MAXW(h, AM(AS(s)->theme, AS(s)->top)) *
                                             (double)AS(s)->tcnt :
                             0,
                     h))
FN(static CGFloat, app_min_w, (id s, SEL c),
   double h = mak4_bounds(s).size.height;
   double b = fmin(h, 48); double a; struct insets m;
   if ((void)c, !AS(s)->theme || b <= 0) return 0;
   m = AM(AS(s)->theme, AS(s)->top), a = b - m.t - m.b;
   return launcher_space(s) +
          fmax(0, b + m.l + m.r - MM(m.t, a) - MM(m.b, a)) *
                  (double)AS(s)->tcnt)
static void
app_layout(id self, SEL cmd)
{
	struct app_data *s = AS(self);
	struct insets m;
	CGRect b = mak4_bounds(self), box;
	double h = b.size.height, w, x = 0, ls, sc, sw, off, isz;
	int r;
	size_t i, n;
	MSUPER(void, self, objc_getClass("NSView"), cmd);
	if (!s->theme || h <= 0)
		return;
	m = AM(s->theme, s->top), w = MAXW(h, m), ls = launcher_space(self);
	IF(s->tcnt, w = fmin(w, fmax(0, b.size.width - ls) / (double)s->tcnt));
	sc = mak4_backing_scale(self, s->rsc), IF(sc != 1 && sc != 2, sc = 2);
	box = icon_box(w, h, w, m),
	r = (int)fmin(box.size.width, box.size.height);
	r = r < 16 ? r :
	    r < 22 ? 16 :
	    r < 32 ? 22 :
	    r < 48 ? 32 :
	    r < 64 ? 48 :
	             r;
	isz = round(r * sc) / sc;
	for (i = 0, n = MC_(s->items); i < n; i++) {
		id it = MA_(s->items, i), k = G(it, "id"),
		   btn = k ? K(s->btns, k) : 0;
		int l = ISF(it);
		sw = l ? ls - 4 : w, off = l ? (sw - w) / 2 : 0;
		if (btn) {
			struct btn_data *bs = BS(btn);
			unsigned st = l          ? UINT_MAX :
			              bs->active ? 2 :
			                           mak4_flag(G(it, "running"));
			struct fkey fk = { s->trev, st, s->top, 1, sw, h, sc };
			CGRect nr =
				RM((w - isz) / 2 + off,
				   box.origin.y + (box.size.height - isz) / 2,
				   isz, isz);
			CGRect nb = CGRectOffset(box, off, 0);
			mak4_setframe(btn, RM(x, 0, sw, h));
			if (!bs->fk.ok || memcmp(&bs->fk, &fk, sizeof(fk))) {
				RIMG(&bs->fcg[0]), RIMG(&bs->fcg[1]);
				if (!l)
					bs->fcg[0] =
						art_image(s->theme, s->top, st,
						          0, sw, h, sc),
					bs->fcg[1] =
						art_image(s->theme, s->top, st,
						          1, sw, h, sc);
				bs->fk = fk, ND(btn);
			}
			IF(!CGRectEqualToRect(bs->ibox, nb),
			   (bs->ibox = nb, DROP(bs, 1), ND(btn)));
			IF(bs->sc != sc, (bs->sc = sc, DROP(bs, 0), ND(btn)));
			IF(!CGRectEqualToRect(bs->irect, nr),
			   (bs->irect = nr, DROP(bs, 1), ND(btn)));
		}
		x += l ? ls : w;
	}
}
static void
app_open_task(id self, SEL cmd, id btn)
{
	struct app_data *s = AS(self);
	id ident = BS(btn)->ident;
	WeakBox w = s->weak;
	err_blk cb = ^(id err) {
	  id o = wbox_load(w);
	  IF(err && o && AS(o)->failed, AS(o)->failed(err)), mak4_rel(o);
	};
	if ((void)cmd, !ident || K(s->btns, ident) != btn || !s->model)
		return;
	MSG3(void, s->model, "performAction:item:completion:", size_t,
	     (BS(btn)->pmods & (3UL << 19)) == (1UL << 20), id, ident, err_blk,
	     cb);
}
static void
app_start(id self, SEL cmd)
{
	struct app_data *s = AS(self);
	WeakBox w = s->weak;
	void (^sub)(id, size_t) = ^(id items, size_t rev) {
	  id o = wbox_load(w);
	  (void)rev;
	  if (o)
		  try_log("task applet items",
			  ^{
			    app_set_items(o, 0, items);
			  }),
			  mak4_rel(o);
	};
	if ((void)cmd, !s->sub && s->model)
		ASN(&s->sub, MSG1(id, s->model,
		                  "subscribe:", void (^)(id, size_t), sub));
}
FN(static void, app_stop, (id s, SEL c), (void)c,
   IF(AS(s)->sub,
      (IF(AS(s)->model, S(AS(s)->model, "unsubscribe:", AS(s)->sub)),
       ASN(&AS(s)->sub, 0))))
static void
app_dealloc(id self, SEL cmd)
{
	struct app_data *s = AS(self);
	id vals = s->btns ? MID(s->btns, "allValues") : 0, b;
	id *p[8] = { &s->model, &s->btns,  &s->tbtns, &s->adir,
	             &s->cfile, &s->items, &s->apid,  &s->ficon };
	size_t i, n = MC_(vals);
	art_close(s->theme), s->theme = 0, app_stop(self, 0);
	for (i = 0; i < n; i++)
		b = MA_(vals, i), B(b, "setEnabled:", NO),
		S(b, "setTarget:", 0), MV1(b, "setAction:", SEL, 0);
	for (i = 0; i < 8; i++)
		ASN(p[i], 0);
	mak4_assign_block(&s->failed, 0);
	IF(s->weak, (mak4_rel((id)s->weak), s->weak = 0));
	MSUPER(void, self, objc_getClass("NSView"), cmd);
}
static Class
init_app_class(void *stub, uintptr_t arg)
{
	static const struct mak4_method_desc m[] = {
		M("initWithAssets:model:", app_init, "@@:@@"),
		M("dealloc", app_dealloc, 0),
		M("isOpaque", ret_no, 0),
		M("wantsUpdateLayer", ret_yes, 0),
		M("updateLayer", app_noop, 0),
		M("accessibilityChildren", app_btns, "@@:"),
		M("taskButtons", app_btns, "@@:"),
		M("assetsDirectory", app_assets, "@@:"),
		M("setAssetsDirectory:", app_set_assets, "v@:@"),
		M("setActivePID:", app_set_active_pid, "v@:@"),
		M("items", app_items, "@@:"),
		M("setItems:", app_set_items, "v@:@"),
		M("setFinderIcon:", app_set_finder_icon, "v@:@"),
		M("setColorsFile:", app_set_colors, "v@:@"),
		M("renderingScale", app_scale, "d@:"),
		M("setRenderingScale:", app_set_scale, "v@:d"),
		M("setTopEdge:", app_set_top, "v@:B"),
		M("setLauncherInset:", app_set_inset, "v@:d"),
		M("setPopupEdge:", app_set_popup, "v@:d"),
		M("setActivationFailed:", app_set_fail, "v@:@?"),
		M("intrinsicContentSize", app_intrinsic, 0),
		M("minimumContentWidth", app_min_w, "d@:"),
		M("setFrameSize:", app_set_fsize, 0),
		M("viewDidChangeBackingProperties", app_backing, 0),
		M("layout", app_layout, 0),
		M("openTask:", app_open_task, "v@:@"),
		M("start", app_start, "v@:"),
		M("stop", app_stop, "v@:")
	};
	(void)stub, (void)arg;
	if (!app_cls)
		app_cls = mak4_define_class("NSView", "MAK4TaskApplet",
		                            sizeof(struct app_data), m, 28,
		                            &app_off);
	return app_cls;
}
FN(Class, mak4_task_button_class, (void), return init_btn_class())
FN(Class, mak4_task_applet_class, (void), return init_app_class(0, 0))
MAK4_CLASS_STUB(mak4_task_applet_stub, "MAK4TaskApplet", init_app_class);
