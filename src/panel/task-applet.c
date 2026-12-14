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
#include <unistd.h>

#include "../dock/frame.h"
#include "../image.h"
#include "../lru.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/popup-place.h"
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
	struct mak4_frame_assets *assets[10];
	char *dir, names[10][32];
	int sel[20], failed[10], have_m[2], top;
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
	id owner, ident, icon, iurl, idir, btxt, track, bstr, layer[3];
	CGRect irect, ibox, bframe;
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
struct app_data {
	struct bcolors bcol;
	id model, btns, sub, tbtns, adir, cfile, items, apid, ficon, fdir;
	struct task_art *theme;
	mak4_wbox weak;
	uint64_t trev;
	size_t tcnt;
	int has_l, top;
	CGFloat rsc, linset, pedge;
	double psp;
	err_blk failed;
	BOOL (^pop_open)(id, double);
	void (^pop_prepare)(id);
};
static struct task_art *themes;
static Class btn_cls, app_cls;
static ptrdiff_t btn_off, app_off;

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
#define IF(c, e) ((c) ? ((e), 0) : 0)
#define RCF(p) (*(p) ? (CFRelease(*(p)), *(p) = 0, 0) : 0)
#define RIMG(p) (*(p) ? (CGImageRelease(*(p)), *(p) = 0, 0) : 0)
#define ASN mak4_assign
#define ASC mak4_assign_copy
#define MC_ mak4_count
#define MA_ mak4_at
#define NSV objc_getClass("NSView")
#define NSB objc_getClass("NSButton")
#define SRN sel_registerName
#define Q(x) sel_isEqual(cmd, SRN(x))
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
#define B_LOC_CLR(s)                                           \
        (RCF(&(s)->b_lbl), RCF(&(s)->b_txt), RCF(&(s)->b_loc), \
         RCF(&(s)->b_fmt))
#define BCLR(b)                                              \
        (RCF(&(b)->line), RCF(&(b)->mask), RCF(&(b)->outer), \
         RCF(&(b)->border), memset((b), 0, sizeof(*(b))))
#define DROP(s, db)                                               \
        (RIMG(&(s)->icg[0]), RIMG(&(s)->icg[1]), RIMG(&(s)->bcg), \
         (s)->bframe = CGRectZero, (s)->bbuilt = 0,               \
         IF((db), (BCLR(&(s)->bd), ASN(&(s)->bstr, 0))))
#define E(f, s) { (IMP)(f), s }
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }

struct margin_ent {
	char name[32];
	struct insets m;
};
static int
scan_manifest(const char *dir, char names[][32], size_t cap, size_t *out_n,
              struct margin_ent *ms, size_t mcap, size_t *out_m)
{
	char mf[PATH_MAX], tok[256], arg[256];
	double d[4];
	int fl;
	FILE *fp;
	size_t n = 0, nm = 0;

	*out_n = *out_m = 0;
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
			if (tok[0] == 'm' && nm < mcap && strlen(arg) < 32)
				strcpy(ms[nm].name, arg),
					ms[nm++].m =
						(struct insets){ d[0], d[1],
						                 d[2], d[3] };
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
	return fclose(fp), *out_n = n, *out_m = nm, 1;
}
static int
pick_center(int top, unsigned idx, char (*avail)[32], size_t navail,
            char out[32])
{
	static const char *const b[5] = { "", "normal", "focus", "minimized",
	                                  "attention" };
	const char *edge = top ? "north-" : "south-", *base = b[idx / 2 % 5],
		   *c[3];
	char hv[24];
	size_t nc = 0, i, j;
	unsigned k;
	if (idx % 2)
		snprintf(hv, sizeof(hv), "%s-hover",
		         *base ? base : "launcher"),
			c[nc++] = hv, IF(*base, c[nc++] = "hover");
	for (c[nc++] = base, j = 0; j < nc; j++)
		for (k = 0; k < 2; k++)
			for (snprintf(out, 32, "%s%s", k ? "" : edge, c[j]),
			     i = 0;
			     i < navail; i++)
				if (!strcmp(avail[i], out))
					return 1;
	return 0;
}
static struct task_art *
art_open(const char *dir, int top)
{
	struct task_art *a;
	char avail[64][32], name[32];
	struct margin_ent ms[64];
	unsigned idx, start;
	size_t i, navail = 0, nm = 0;
	int s;

	if (!dir || !*dir)
		return 0;
	top = !!top;
	for (a = themes; a; a = a->next)
		if (a->top == top && !strcmp(a->dir, dir))
			return a->refs++, a;
	if (!scan_manifest(dir, avail, 64, &navail, ms, 64, &nm) || !navail)
		return fprintf(stderr,
		               "Task artwork (%s): Missing piece manifest\n",
		               dir),
		       (struct task_art *)0;
	if (!(a = calloc(1, sizeof(*a))) || !(a->dir = strdup(dir)))
		return free(a), (struct task_art *)0;
	a->top = top, memset(a->sel, -1, sizeof(a->sel));
	start = (unsigned)(top * 10);
	for (idx = start; idx < start + 10; idx++) {
		if (!pick_center(top, idx, avail, navail, name))
			continue;
		for (i = 0; i < a->count && strcmp(a->names[i], name); i++)
			;
		if (i == a->count && a->count < 10)
			strcpy(a->names[a->count++], name);
		if (i < a->count)
			a->sel[idx] = (int)i;
	}
	if ((s = a->sel[ASEL(top, 1, 0)]) >= 0)
		for (i = 0; i < nm; i++)
			if (!strcmp(ms[i].name, a->names[s]))
				a->m[top] = ms[i].m, a->have_m[top] = 1;
	return a->refs = 1, a->next = themes, themes = a;
}
static void
art_close(struct task_art *a)
{
	struct task_art **p = &themes;
	size_t i;
	if (!a || --a->refs)
		return;
	while (*p && *p != a)
		p = &(*p)->next;
	IF(*p == a, *p = a->next), mak4_raster_clear(&a->imgs);
	for (i = 0; i < a->count; i++)
		IF(a->assets[i], mak4_frame_assets_close(a->assets[i]));
	free(a->dir), free(a);
}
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
	if (!a->assets[idx]) {
		const char *pfx = a->names[idx];
		if (a->failed[idx])
			return 0;
		if (!(a->assets[idx] = mak4_frame_assets_open_prefixes(
			      a->dir, &pfx, 1, err, sizeof(err))))
			return a->failed[idx] = 1,
			       fprintf(stderr, "Task artwork (%s): %s\n",
			               a->dir, err),
			       (CGImageRef)0;
	}
	for (i = 0; i < 4; i++)
		if (snprintf(n, 160, "%s-%s", a->names[idx], ed[i]) < 160 &&
		    mak4_frame_assets_find(a->assets[idx], n))
			b |= bt[i];
	if ((img = mak4_frame_assets_render_frame(
		     a->assets[idx], a->names[idx], w, h, sc, b, err, 256)))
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
		B_LOC_CLR(s);
	else if ((cur = CFLocaleCopyCurrent())) {
		if (!s->b_loc || !CFEqual(cur, s->b_loc))
			B_LOC_CLR(s), s->b_loc = cur;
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
		goto clear;
	if (!(nx.line = badge_line(txt, 100, s->bcol.text, &nx)))
		return &s->bd;
	if (nx.asc + nx.desc <= 0) {
		CFRelease(nx.line);
clear:
		return BCLR(&s->bd), ASC(&s->bstr, (id)txt), DROP(s, 0),
		       &s->bd;
	}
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
static int
opt_eq(id a, id b)
{
	return a == b || (a && b && mak4_eq(a, b));
}
static CGRect
square_bounds(CGRect b, double w, double h)
{
	double s = fmax(b.size.width, b.size.height);
	double x = CGRectGetMidX(b) - s / 2;
	double y = CGRectGetMidY(b) - s / 2;

	if (s <= w)
		x = fmin(fmax(x, 0), w - s);
	if (s <= h)
		y = fmin(fmax(y, 0), h - s);
	return RM(x, y, s, s);
}
static id
nsgc_push(CGContextRef ctx)
{
	id gc = CLS("NSGraphicsContext"),
	   cur = MSG2(id, gc,
	              "graphicsContextWithCGContext:flipped:", CGContextRef,
	              ctx, BOOL, NO);
	MV(gc, "saveGraphicsState"), S(gc, "setCurrentContext:", cur);
	return cur;
}
static size_t
source_best_index(CGImageSourceRef src, size_t want)
{
	size_t n = CGImageSourceGetCount(src), i, best = 0;
	size_t best_ge = SIZE_MAX, best_lt = 0, best_ge_i = 0, best_lt_i = 0;

	if (n <= 1)
		return 0;
	for (i = 0; i < n; i++) {
		CFDictionaryRef p =
			CGImageSourceCopyPropertiesAtIndex(src, i, 0);
		CFNumberRef nw, nh;
		int iw = 0, ih = 0;
		size_t side;

		if (!p)
			continue;
		nw = CFDictionaryGetValue(p, kCGImagePropertyPixelWidth);
		nh = CFDictionaryGetValue(p, kCGImagePropertyPixelHeight);
		if (nw)
			CFNumberGetValue(nw, kCFNumberIntType, &iw);
		if (nh)
			CFNumberGetValue(nh, kCFNumberIntType, &ih);
		CFRelease(p);
		if (iw <= 0 || ih <= 0)
			continue;
		side = (size_t)(iw > ih ? iw : ih);
		if (side >= want && side < best_ge)
			best_ge = side, best_ge_i = i;
		else if (side < want && side > best_lt)
			best_lt = side, best_lt_i = i;
	}
	if (best_ge != SIZE_MAX)
		best = best_ge_i;
	else if (best_lt > 0)
		best = best_lt_i;
	return best;
}
static CGImageRef
decode_thumb_url(CFURLRef url, size_t max_px)
{
	CGImageSourceRef src;
	CFNumberRef num;
	CFDictionaryRef opts;
	CGImageRef cg = 0;
	int px;
	const void *ks[4], *vs[4];

	if (!url || !max_px || !(src = CGImageSourceCreateWithURL(url, 0)))
		return 0;
	px = max_px > INT_MAX ? INT_MAX : (int)max_px;
	if ((num = CFNumberCreate(0, kCFNumberIntType, &px))) {
		ks[0] = kCGImageSourceCreateThumbnailFromImageAlways;
		vs[0] = kCFBooleanTrue;
		ks[1] = kCGImageSourceThumbnailMaxPixelSize;
		vs[1] = num;
		ks[2] = kCGImageSourceShouldCache;
		vs[2] = kCFBooleanFalse;
		ks[3] = kCGImageSourceCreateThumbnailWithTransform;
		vs[3] = kCFBooleanTrue;
		opts = CFDictionaryCreate(0, ks, vs, 4,
		                          &kCFTypeDictionaryKeyCallBacks,
		                          &kCFTypeDictionaryValueCallBacks);
		CFRelease(num);
		if (opts) {
			cg = CGImageSourceCreateThumbnailAtIndex(
				src, source_best_index(src, max_px), opts);
			CFRelease(opts);
		}
	}
	CFRelease(src);
	return cg;
}
static CGImageRef
load_dir_icon_cg(id dir, size_t w, size_t h)
{
	static const int szs[] = { 16, 22, 32, 48, 64, 128, 256, 512 };
	const char *base = mak4_fsrep(dir);
	char path[PATH_MAX], best[PATH_MAX];
	size_t want = w > h ? w : h, i;
	CFURLRef url;
	CGImageRef cg;

	if (!base || !*base || !want)
		return 0;
	best[0] = 0;
	for (i = 0; i < sizeof(szs) / sizeof(*szs); i++) {
		if (snprintf(path, sizeof(path), "%s/%d.png", base, szs[i]) >=
		    (int)sizeof(path))
			continue;
		if (access(path, R_OK) != 0)
			continue;
		strcpy(best, path);
		if ((size_t)szs[i] >= want)
			break;
	}
	if (!best[0])
		return 0;
	url = CFURLCreateFromFileSystemRepresentation(
		0, (const UInt8 *)best, (CFIndex)strlen(best), 0);
	if (!url)
		return 0;
	cg = decode_thumb_url(url, want);
	CFRelease(url);
	return cg;
}
static CGImageRef
nsimage_to_cg(id nsimg, size_t w, size_t h, double sc)
{
	CGRect prop;
	CGContextRef ctx;
	CGImageRef raw, out = 0;
	id cur;
	double scale = sc > 0 ? sc : 2.0;

	if (!nsimg || !w || !h || !(ctx = mak4_frame_context(w, h)))
		return 0;
	prop = RM(0, 0, (double)w / scale, (double)h / scale);
	CGS(ctx, scale, scale);
	cur = nsgc_push(ctx);
	raw = MSG3(CGImageRef, nsimg,
	           "CGImageForProposedRect:context:hints:", CGRect *, &prop,
	           id, cur, id, 0);
	if (raw && CGImageGetWidth(raw) && CGImageGetHeight(raw)) {
		size_t rw = CGImageGetWidth(raw), rh = CGImageGetHeight(raw);
		size_t lim = (w > h ? w : h) * 2;
		if (lim < 256)
			lim = 256;
		if (rw <= lim && rh <= lim) {
			out = CGImageRetain(raw);
		} else {
			double fit = fmin(prop.size.width / (double)rw,
			                  prop.size.height / (double)rh);
			double dw = (double)rw * fit, dh = (double)rh * fit;
			CGContextSetInterpolationQuality(ctx,
			                                 kCGInterpolationHigh);
			CGContextDrawImage(ctx,
			                   RM((prop.size.width - dw) / 2,
			                      (prop.size.height - dh) / 2, dw,
			                      dh),
			                   raw);
			out = CGBitmapContextCreateImage(ctx);
		}
	} else {
		CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
		MSG4(void, nsimg,
		     "drawInRect:fromRect:operation:fraction:", CGRect, prop,
		     CGRect, CGRectZero, size_t, 1, CGFloat, 1.0);
		out = CGBitmapContextCreateImage(ctx);
	}
	MV(CLS("NSGraphicsContext"), "restoreGraphicsState");
	CGContextRelease(ctx);
	return out;
}
static CGImageRef
fetch_url_icon_cg(id ustr, size_t w, size_t h, double sc)
{
	Class ic_cls = objc_getClass("ISIcon"),
	      dc_cls = objc_getClass("ISImageDescriptor");
	double scale = sc > 0 ? sc : 2.0;
	double pt = (double)(w > h ? w : h) / scale;
	id u = ustr && mak4_length(ustr) ?
	               M1(CLS("NSURL"), "URLWithString:", ustr) :
	               0;
	int is_file = u && MB(u, "isFileURL");
	CGImageRef cg = 0;

	if (ic_cls && dc_cls) {
		id alloc_ic = MID((id)ic_cls, "alloc"), icon = 0;
		if (alloc_ic) {
			if (is_file && mak4_responds(alloc_ic, "initWithURL:"))
				icon = M1(alloc_ic, "initWithURL:", u);
			else if (!is_file &&
			         mak4_responds(alloc_ic, "initWithType:"))
				icon = M1(alloc_ic, "initWithType:",
				          STR("com.apple.web-internet-"
				              "location"));
			else
				CFRelease(alloc_ic);
		}
		if (icon) {
			id alloc_dc = MID((id)dc_cls, "alloc"), desc = 0;
			if (alloc_dc) {
				if (mak4_responds(alloc_dc,
				                  "initWithSize:scale:"))
					desc = MSG2(id, alloc_dc,
					            "initWithSize:scale:",
					            CGSize, CGSizeMake(pt, pt),
					            double, scale);
				else
					CFRelease(alloc_dc);
			}
			if (desc &&
			    mak4_responds(icon,
			                  "prepareImageForDescriptor:")) {
				id isimg =
					M1(icon,
					   "prepareImageForDescriptor:", desc);
				if (isimg && mak4_responds(isimg, "CGImage")) {
					CGImageRef raw = MSG(CGImageRef, isimg,
					                     "CGImage");
					if (raw && CGImageGetWidth(raw) &&
					    CGImageGetHeight(raw))
						cg = CGImageRetain(raw);
				}
			}
			if (desc)
				CFRelease(desc);
			CFRelease(icon);
		}
	}
	if (!cg) {
		id ws = mak4_ws(), nsimg = 0;
		if (is_file) {
			id p = MID(u, "path");
			if (p)
				nsimg = M1(ws, "iconForFile:", p);
		}
		if (!nsimg) {
			id ut = CLS("UTType") ?
			                M1(CLS("UTType"),
			                   "typeWithFilenameExtension:",
			                   STR("webloc")) :
			                0;
			if (ut)
				nsimg = M1(ws, "iconForContentType:", ut);
		}
		if (nsimg)
			cg = nsimage_to_cg(nsimg, w, h, scale);
	}
	return cg;
}
static CGImageRef
render_icon_cg(CGImageRef src, size_t w, size_t h, int hi)
{
	size_t pw = 0, ph = 0;
	unsigned char *px;
	CGRect b, sq, dst;
	CGContextRef ctx;
	CGImageRef out;

	if (!src || !w || !h || !(ctx = mak4_frame_context(w, h)))
		return 0;
	CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
	dst = RM(0, 0, (CGFloat)w, (CGFloat)h);
	if ((px = mak4_image_pixels_limit(src, &pw, &ph, 8192))) {
		b = mak4_image_alpha_bounds(px, (int)pw, (int)ph, 96);
		free(px);
		if (!CGRectIsEmpty(b) && pw > 0 && ph > 0) {
			sq = square_bounds(b, (double)pw, (double)ph);
			if (sq.size.width > 0 && sq.size.height > 0) {
				double fx = (double)w / sq.size.width;
				double fy = (double)h / sq.size.height;
				double y0 = (double)ph - sq.origin.y -
				            sq.size.height;
				dst = RM(-sq.origin.x * fx, -y0 * fy,
				         (double)pw * fx, (double)ph * fy);
			}
		}
	}
	CGContextDrawImage(ctx, dst, src);
	IF(hi, mak4_icon_highlight((void *)CGBitmapContextGetData(ctx), w * h,
	                           0.7));
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return out;
}
FN(static id, btn_init, (id self, SEL cmd, CGRect f), id cell;
   if (!(self = MSUPER1(id, self, NSB, cmd, CGRect, f))) return 0;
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
	id *p[9] = { &s->ident,    &s->icon,     &s->iurl,
	             &s->idir,     &s->btxt,     &s->track,
	             &s->layer[0], &s->layer[1], &s->layer[2] };
	int i;
	objc_destroyWeak(&s->owner), RIMG(&s->fcg[0]), RIMG(&s->fcg[1]),
		DROP(s, 1);
	for (B_LOC_CLR(s), i = 0; i < 9; i++)
		ASN(p[i], 0);
	MSUPER(void, self, NSB, cmd);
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
   MSUPER(void, self, NSB, cmd))
static uint64_t
icon_uid(id img)
{
	static const char ikey = 0;
	static uint64_t next_id;
	id v;
	if (!img)
		return 0;
	if ((v = mak4_assoc(img, &ikey)))
		return MSG(uint64_t, v, "unsignedLongLongValue");
	mak4_setassoc(img, &ikey,
	              MSG1(id, CLS("NSNumber"), "numberWithUnsignedLongLong:",
	                   uint64_t, ++next_id));
	return next_id;
}
static CGImageRef
shared_icon_cg(struct btn_data *s, size_t w, size_t h, CGFloat sc, int hi)
{
	enum {
		ICON_LRU_CAP = 32,
		ICON_LRU_BYTES = 2 * 1024 * 1024
	};
	struct icon_cg_entry {
		int kind, sc, hi;
		uint64_t uid;
		id key;
		size_t w, h, bytes;
		CGImageRef cg;
	};
	static struct icon_cg_entry lru[ICON_LRU_CAP];
	static size_t count, total_bytes;
	int kind = s->icon ? 0 : s->idir ? 1 : 2;
	int sc_i = (int)lround(sc > 0 ? sc : 2);
	uint64_t uid = kind == 0 ? icon_uid(s->icon) : 0;
	id key = kind == 1 ? s->idir : kind == 2 ? s->iurl : 0;
	CGImageRef raw = 0, base = 0;
	struct icon_cg_entry hit;
	size_t i, eb;
	void *pool;

	if (kind == 0 ? uid != 0 : key != 0) {
		for (i = count; i-- > 0;)
			if (lru[i].kind == kind && lru[i].w == w &&
			    lru[i].h == h && lru[i].sc == sc_i &&
			    lru[i].hi == !!hi &&
			    (kind == 0 ? lru[i].uid == uid :
			                 opt_eq(lru[i].key, key))) {
				CGImageRef cg = CGImageRetain(lru[i].cg);
				mak4_lru_promote(lru, sizeof(hit), count, i,
				                 &hit);
				return cg;
			}
	}
	pool = objc_autoreleasePoolPush();
	if (kind == 0)
		raw = nsimage_to_cg(s->icon, w, h, (double)sc);
	else if (kind == 1) {
		raw = load_dir_icon_cg(s->idir, w, h);
		if (!raw && s->iurl)
			raw = fetch_url_icon_cg(s->iurl, w, h, (double)sc);
	} else
		raw = fetch_url_icon_cg(s->iurl, w, h, (double)sc);
	if (raw) {
		base = render_icon_cg(raw, w, h, hi);
		CGImageRelease(raw);
	}
	objc_autoreleasePoolPop(pool);
	eb = w * h * 4;
	if (base && (kind == 0 ? uid != 0 : key != 0) &&
	    eb <= ICON_LRU_BYTES) {
		for (i = 0; i < count;) {
			int same = lru[i].kind == kind &&
			           (kind == 0 ? lru[i].uid == uid :
			                        opt_eq(lru[i].key, key));
			if (same && (lru[i].w != w || lru[i].h != h ||
			             lru[i].sc != sc_i)) {
				total_bytes -= lru[i].bytes;
				mak4_rel(lru[i].key);
				CGImageRelease(lru[i].cg);
				mak4_lru_shift(&lru[i], sizeof(*lru),
				               count - i);
				count--;
			} else
				i++;
		}
		while (count && (count == ICON_LRU_CAP ||
		                 total_bytes + eb > ICON_LRU_BYTES)) {
			total_bytes -= lru[0].bytes;
			mak4_rel(lru[0].key);
			CGImageRelease(lru[0].cg);
			mak4_lru_shift(lru, sizeof(*lru), count);
			count--;
		}
		lru[count++] =
			(struct icon_cg_entry){ kind,
			                        sc_i,
			                        !!hi,
			                        uid,
			                        key ? mak4_copy(key) : 0,
			                        w,
			                        h,
			                        eb,
			                        CGImageRetain(base) };
		total_bytes += eb;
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
	if ((!s->icon && !s->idir && !s->iurl) || s->irect.size.width <= 0 ||
	    s->irect.size.height <= 0)
		return 0;
	w = (size_t)lround(s->irect.size.width * sc),
	h = (size_t)lround(s->irect.size.height * sc);
	if (!w || !h)
		return 0;
	if (s->icg[slot]) {
		if (CGImageGetWidth(s->icg[slot]) == w &&
		    CGImageGetHeight(s->icg[slot]) == h)
			return s->icg[slot];
		RIMG(&s->icg[slot]);
	}
	if (!(base = shared_icon_cg(s, w, h, sc, hi)))
		return 0;
	b = btn_badge(s);
	if (!b->line || !(ctx = mak4_frame_context(w, h)))
		return s->icg[slot] = base;
	CGContextDrawImage(ctx, RM(0, 0, (CGFloat)w, (CGFloat)h), base);
	CGImageRelease(base);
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
id
mak4_task_button_popup(id btn, struct mak4_popup_anchor *anchor_out)
{
	struct btn_data *bs;
	struct app_data *as;
	id o, win, scr, menu;
	CGRect wf, slot, sframe;
	if (!btn || !btn_cls ||
	    !MSG1(BOOL, btn, "isKindOfClass:", id, (id)btn_cls))
		return 0;
	bs = BS(btn);
	if (!(o = objc_loadWeakRetained(&bs->owner)))
		return 0;
	as = AS(o);
	win = MID(btn, "window");
	scr = win ? MID(win, "screen") : 0;
	menu = btn_ctx_menu(bs, NULL, NULL);
	if (menu && !ML(menu, "numberOfItems"))
		menu = 0;
	if (menu && anchor_out) {
		wf = MSG2(CGRect, btn, "convertRect:toView:", CGRect,
		          mak4_bounds(btn), id, 0);
		slot = win ? MSG1(CGRect, win, "convertRectToScreen:", CGRect,
		                  wf) :
		             CGRectZero;
		if (!scr && !CGRectIsEmpty(slot))
			scr = mak4_screen_for_rect(slot);
		if (!scr)
			scr = MC("NSScreen", "mainScreen");
		sframe = scr ? mak4_frame(scr) : CGRectZero;
		anchor_out->slot = slot;
		anchor_out->screen = sframe;
		anchor_out->top =
			!CGRectIsEmpty(slot) && !CGRectIsEmpty(sframe) ?
				CGRectGetMidY(slot) >= CGRectGetMidY(sframe) :
				as->top;
		anchor_out->edge =
			isfinite(as->pedge) ?
				as->pedge :
				(anchor_out->top ? CGRectGetMinY(slot) :
				                   CGRectGetMaxY(slot));
		anchor_out->spacing = popup_spacing_clamp(as->psp);
		anchor_out->align = MAK4_POPUP_ALIGN_CENTER;
	}
	CFRelease(o);
	return menu;
}
static void
btn_run_prepare(id self)
{
	struct btn_data *bs = BS(self);
	id o = objc_loadWeakRetained(&bs->owner);
	void (^prep)(id);
	if (!o)
		return;
	prep = AS(o)->pop_prepare ? Block_copy(AS(o)->pop_prepare) : NULL;
	CFRelease(o);
	if (prep)
		prep(self), Block_release(prep);
}
static BOOL
btn_show_menu(id self, id ev, const char *tag)
{
	__block BOOL ok = NO;
	mak4_try_log(tag, ^{
	  struct btn_data *bs = BS(self);
	  struct mak4_popup_anchor anchor;
	  id o, menu, win;
	  BOOL (^open_blk)(id, double) = NULL;
	  if (!ev && !MB(self, "isEnabled"))
		  return;
	  if ((o = objc_loadWeakRetained(&bs->owner))) {
		  if (AS(o)->pop_open)
			  open_blk = Block_copy(AS(o)->pop_open);
		  CFRelease(o);
	  }
	  if (open_blk) {
		  ok = open_blk(self, ev ? MD(ev, "timestamp") : 0.0);
		  Block_release(open_blk);
		  return;
	  }
	  memset(&anchor, 0, sizeof(anchor));
	  if (!(menu = mak4_task_button_popup(self, &anchor)))
		  return;
	  if (isfinite(anchor.edge) && (win = MID(self, "window")))
		  mak4_popup_menu_present_anchored(menu, &anchor);
	  else if (ev)
		  MSG3(void, CLS("NSMenu"),
		       "popUpContextMenu:withEvent:forView:", id, menu, id, ev,
		       id, self);
	  else
		  MSG3(BOOL, menu,
		       "popUpMenuPositioningItem:atLocation:inView:", id, 0,
		       CGPoint, CGPointMake(0, mak4_bounds(self).size.height),
		       id, self);
	  ok = YES;
	});
	return ok;
}
static void
btn_with_pmods(struct btn_data *s, size_t next, size_t rest, void (^fn)(void))
{
	s->pmods = next;
	mak4_try_rethrow(fn, ^{
	  s->pmods = rest;
	});
}
static BOOL
btn_ax_act(id self, SEL cmd)
{
	__block BOOL ok = NO;
	if (Q("accessibilityPerformShowMenu"))
		return btn_show_menu(self, 0,
		                     "task accessibilityPerformShowMenu");
	if (!MB(self, "isEnabled"))
		return NO;
	btn_run_prepare(self);
	btn_with_pmods(BS(self), 0, BS(self)->pmods, ^{
	  ok = MSG2(BOOL, self, "sendAction:to:", SEL,
		    MSG(SEL, self, "action"), id, MID(self, "target"));
	});
	return ok;
}
FN(static BOOL, ret_bool, (id self, SEL cmd),
   return Q("isOpaque")                ? NO :
          Q("isAccessibilitySelected") ? BS(self)->active != 0 :
                                         YES)
FN(static BOOL, ret_1st, (id s, SEL c, id v), return (void)s, (void)c, (void)v,
   YES)
FN(static CGRect, btn_irect, (id s, SEL c), return (void)c, BS(s)->irect)
FN(static void, btn_layout, (id s, SEL c), (void)c, btn_layers(s), ND(s))
FN(static void, btn_detach, (id b), B(b, "setEnabled:", NO),
   S(b, "setTarget:", 0), MV1(b, "setAction:", SEL, 0))
static void
set_btn_icon_src(id b, id img, id dir, id url)
{
	struct btn_data *bs = BS(b);
	if (bs->icon != img || !opt_eq(bs->idir, dir) ||
	    !opt_eq(bs->iurl, url))
		ASN(&bs->icon, img), ASC(&bs->idir, dir), ASC(&bs->iurl, url),
			RIMG(&bs->icg[0]), RIMG(&bs->icg[1]), ND(b);
}
static void
set_btn_icon(id b, id img)
{
	set_btn_icon_src(b, img, 0, 0);
}
static void
btn_obj(id self, SEL cmd, id v)
{
	struct btn_data *bs = BS(self);
	if (Q("setIconImage:"))
		set_btn_icon(self, v);
	else if (!cmd || Q("setBadgeText:")) {
		if (v != bs->btxt && (!v || !mak4_eq(v, bs->btxt)))
			ASC(&bs->btxt, v), DROP(bs, 0), ND(self);
	} else if (Q("rightMouseDown:"))
		btn_show_menu(self, v, "task rightMouseDown");
	else if (Q("mouseEntered:") || Q("mouseExited:")) {
		int ent = Q("mouseEntered:");
		bs->hover = ent;
		if (ent) {
			if (!bs->fcg[1] && bs->fk.ok && bs->fk.st < 5) {
				id o = objc_loadWeakRetained(&bs->owner);
				IF(o, (bs->fcg[1] = art_image(
					       AS(o)->theme, bs->fk.top,
					       bs->fk.st, 1, bs->fk.w,
					       bs->fk.h, bs->fk.sc),
				       CFRelease(o)));
			}
		} else
			RIMG(&bs->fcg[1]), RIMG(&bs->icg[1]);
		ND(self);
	} else {
		size_t mods = 0, rest = bs->pmods;
		if (Q("mouseDown:")) {
			if ((mods = MSG(size_t, v, "modifierFlags")) &
			    (1UL << 18)) {
				btn_show_menu(self, v, "task rightMouseDown");
				return;
			}
			btn_run_prepare(self);
			rest = 0;
		}
		btn_with_pmods(bs, mods, rest, ^{
		  MSUPER1(void, self, NSB, cmd, id, v);
		});
	}
}
FN(static void, btn_sync_bcol, (id b, const struct bcolors *col),
   IF(memcmp(&BS(b)->bcol, col, sizeof(*col)),
      (BS(b)->bcol = *col, DROP(BS(b), 1), ND(b))))
FN(static void, set_str_if, (id b, const char *g, const char *s, id v),
   id cur = MID(b, g);
   IF(cur != v && !mak4_eq(cur, v), S(b, s, v)))
Class
mak4_task_button_class(void)
{
	static const struct mak4_method_spec m[] = {
		E(btn_init, "initWithFrame:"),
		E(btn_dealloc, "dealloc"),
		E(btn_irect, "{CGRect={CGPoint=dd}{CGSize=dd}}@:|iconRect"),
		E(btn_obj, "v@:@|setIconImage: setBadgeText: mouseEntered: "
		           "mouseExited: mouseDown: performClick: "
		           "rightMouseDown:"),
		E(btn_tracking, "updateTrackingAreas"),
		E(ret_bool, "B@:|isFlipped wantsUpdateLayer isOpaque "
		            "isAccessibilitySelected"),
		E(btn_layout, "layout"),
		E(btn_update_layer, "updateLayer"),
		E(ret_1st, "acceptsFirstMouse:"),
		E(btn_ax_act, "B@:|accessibilityPerformShowMenu "
		              "accessibilityPerformPress")
	};
	if (!btn_cls)
		btn_cls = mak4_define_class_spec(
			"NSButton", "MAK4TaskButton", sizeof(struct btn_data),
			m, sizeof(m) / sizeof(*m), &btn_off);
	return btn_cls;
}
static id
app_init(id self, SEL cmd, id dir, id model)
{
	struct app_data *s;
	if ((void)cmd, !(self = MSUPER1(id, self, NSV, SRN("initWithFrame:"),
	                                CGRect, RM(0, 0, 0, 24))))
		return 0;
	B(self, "setWantsLayer:", YES),
		MV1(self, "setLayerContentsRedrawPolicy:", long, 1);
	s = AS(self), s->weak = mak4_wbox_new(self), s->bcol = load_bcolors(0);
	s->top = 1, s->theme = art_open(mak4_fsrep(dir), s->top),
	ASC(&s->adir, dir), ASN(&s->model, model);
	s->btns = MDIC, s->pedge = NAN, s->psp = 0, ASN(&s->items, EA);
	S(self, "setAccessibilityRole:", NSAccessibilityGroupRole);
	return S(self, "setAccessibilityLabel:", STR("Applications")), self;
}
FN(static id, btn_for_item, (struct app_data * s, id it), id k = G(it, "id");
   return k ? K(s->btns, k) : 0)
static void
sync_btn_icon(id b, id it, id ficon, id fdir)
{
	id u = G(it, "url");
	if (ISF(it) && ficon)
		set_btn_icon_src(b, ficon, 0, 0);
	else if (ISF(it) && fdir)
		set_btn_icon_src(b, 0, fdir, u ? u : STR(""));
	else
		set_btn_icon_src(b, 0, 0, u ? u : STR(""));
}
FN(static id, app_get, (id self, SEL cmd), struct app_data *d = AS(self);
   return Q("assetsDirectory") ? d->adir :
          Q("items")           ? d->items :
          d->tbtns             ? d->tbtns :
                                 EA)
FN(static void, app_set_f, (id self, SEL cmd, CGFloat v),
   struct app_data *d = AS(self);
   if (Q("setPopupEdge:")) d->pedge = v;
   else if (Q("setPopupSpacing:")) d->psp = popup_spacing_clamp(v);
   else if (Q("setLauncherInset:"))
           IF(d->linset != v, (d->linset = v, II(self), NL(self)));
   else IF((v == 0 || v == 1 || v == 2) && d->rsc != v,
           (d->rsc = v, NL(self))))
static void
app_reload_theme(id self, id dir, int top)
{
	struct app_data *s = AS(self);
	struct task_art *t = art_open(mak4_fsrep(dir), top);
	s->top = top, IF(dir != s->adir, ASC(&s->adir, dir));
	art_close(s->theme), s->theme = t, s->trev++, II(self), NL(self),
			     ND(self);
}
FN(static void, app_set_top, (id self, SEL cmd, BOOL v),
   if ((void)cmd, AS(self)->top != (v != 0))
           app_reload_theme(self, AS(self)->adir, v != 0))
FN(static void, app_set_fsize, (id self, SEL cmd, CGSize v),
   MSUPER1(void, self, NSV, cmd, CGSize, v), II(self), NL(self))
static void
app_set_items(id self, SEL cmd, id items)
{
	struct app_data *s = AS(self);
	id keep, ks, it, role, ident, b, lbl, arr;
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
			Class c = mak4_task_button_class();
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
		btn_obj(b, 0, G(it, "badge"));
		btn_sync_bcol(b, &s->bcol);
		BS(b)->active = ACT(s, it), lbl = G(it, "label");
		set_str_if(b, "accessibilityLabel",
		           "setAccessibilityLabel:", lbl);
		set_str_if(b, "toolTip", "setToolTip:", lbl);
		sync_btn_icon(b, it, s->ficon, s->fdir);
	}
	for (ks = mak4_copy(MID(s->btns, "allKeys")), i = 0, n = MC_(ks);
	     i < n; i++)
		if (!mak4_has(keep, (ident = MA_(ks, i))))
			b = K(s->btns, ident), btn_detach(b),
			MV(b, "removeFromSuperview"), mak4_del(s->btns, ident);
	for (CFRelease(ks), CFRelease(keep), arr = mak4_arr(), i = 0,
	                                     n = MC_(s->items);
	     i < n; i++)
		IF((b = btn_for_item(s, MA_(s->items, i))), mak4_add(arr, b));
	ASC(&s->tbtns, arr), II(self), NL(self);
}
static void
app_set_obj(id self, SEL cmd, id val)
{
	struct app_data *s = AS(self);
	size_t i, n;
	id it, b, vals;
	if (Q("setActivationFailed:"))
		mak4_assign_block(&s->failed, val);
	else if (Q("setPopupOpen:"))
		mak4_assign_block(&s->pop_open, val);
	else if (Q("setPopupPrepare:"))
		mak4_assign_block(&s->pop_prepare, val);
	else if (Q("setAssetsDirectory:")) {
		if (!s->adir || !mak4_eq(s->adir, val))
			app_reload_theme(self, val, s->top);
	} else if (Q("setActivePID:")) {
		if (s->apid == val || (s->apid && mak4_eq(s->apid, val)))
			return;
		for (ASC(&s->apid, val), i = 0, n = MC_(s->items); i < n; i++)
			if ((b = btn_for_item(s, (it = MA_(s->items, i)))))
				BS(b)->active = ACT(s, it);
		NL(self);
	} else if (Q("setFinderIcon:")) {
		for (ASN(&s->ficon, val), i = 0, n = MC_(s->items); i < n; i++)
			if (ISF((it = MA_(s->items, i))) &&
			    (b = btn_for_item(s, it)))
				sync_btn_icon(b, it, s->ficon, s->fdir);
		ND(self);
	} else if (Q("setFinderIconDirectory:")) {
		if (!opt_eq(s->fdir, val)) {
			for (ASC(&s->fdir, val), i = 0, n = MC_(s->items);
			     i < n; i++)
				if (ISF((it = MA_(s->items, i))) &&
				    (b = btn_for_item(s, it)))
					sync_btn_icon(b, it, s->ficon,
					              s->fdir);
			ND(self);
		}
	} else
		for (ASC(&s->cfile, val),
		     s->bcol = load_bcolors(mak4_fsrep(val)),
		     vals = MID(s->btns, "allValues"), i = 0, n = MC_(vals);
		     i < n; i++)
			btn_sync_bcol(MA_(vals, i), &s->bcol);
}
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
static CGFloat
app_get_f(id self, SEL cmd)
{
	double h, b, a;
	struct insets m;
	if (Q("renderingScale"))
		return AS(self)->rsc;
	h = mak4_bounds(self).size.height, b = fmin(h, 48);
	if (!AS(self)->theme || b <= 0)
		return 0;
	m = AM(AS(self)->theme, AS(self)->top), a = b - m.t - m.b;
	return launcher_space(self) +
	       fmax(0, b + m.l + m.r - MM(m.t, a) - MM(m.b, a)) *
	               (double)AS(self)->tcnt;
}
static void
app_layout(id self, SEL cmd)
{
	struct app_data *s = AS(self);
	struct insets m;
	CGRect b = mak4_bounds(self), box;
	double h = b.size.height, w, x = 0, ls, sc, sw, off, isz;
	int r;
	size_t i, n;
	MSUPER(void, self, NSV, cmd);
	if (!s->theme || h <= 0)
		return;
	m = AM(s->theme, s->top), w = MAXW(h, m), ls = launcher_space(self);
	IF(s->tcnt, w = fmin(w, fmax(0, b.size.width - ls) / (double)s->tcnt));
	sc = mak4_backing_scale(self, s->rsc), IF(sc != 1 && sc != 2, sc = 2);
	box = icon_box(w, h, w, m),
	r = (int)fmin(box.size.width, box.size.height);
	if (r >= 16 && r < 64)
		r = r < 22 ? 16 : r < 32 ? 22 : r < 48 ? 32 : 48;
	isz = round(r * sc) / sc;
	for (i = 0, n = MC_(s->items); i < n; i++) {
		id it = MA_(s->items, i), btn = btn_for_item(s, it);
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
			mak4_set_frame_if(btn, RM(x, 0, sw, h));
			if (!bs->fk.ok || memcmp(&bs->fk, &fk, sizeof(fk))) {
				RIMG(&bs->fcg[0]), RIMG(&bs->fcg[1]);
				if (!l) {
					bs->fcg[0] =
						art_image(s->theme, s->top, st,
						          0, sw, h, sc);
					if (bs->hover)
						bs->fcg[1] = art_image(
							s->theme, s->top, st,
							1, sw, h, sc);
				}
				bs->fk = fk, ND(btn);
			}
			if (!CGRectEqualToRect(bs->ibox, nb) ||
			    !CGRectEqualToRect(bs->irect, nr))
				bs->ibox = nb, bs->irect = nr, DROP(bs, 1),
				ND(btn);
			IF(bs->sc != sc, (bs->sc = sc, DROP(bs, 0), ND(btn)));
		}
		x += l ? ls : w;
	}
}
static void
app_open_task(id self, SEL cmd, id btn)
{
	struct app_data *s = AS(self);
	id ident = BS(btn)->ident;
	mak4_wbox w = s->weak;
	err_blk cb = ^(id err) {
	  id o = mak4_wbox_load(w);
	  IF(err && o && AS(o)->failed, AS(o)->failed(err)), mak4_rel(o);
	};
	if ((void)cmd, !ident || K(s->btns, ident) != btn || !s->model)
		return;
	MSG3(void, s->model, "performAction:item:completion:", size_t,
	     (BS(btn)->pmods & (3UL << 19)) == (1UL << 20), id, ident, err_blk,
	     cb);
}
void
mak4_task_button_activate(id btn, unsigned long mods)
{
	struct btn_data *bs;
	id o;
	if (!btn || !btn_cls ||
	    !MSG1(BOOL, btn, "isKindOfClass:", id, (id)btn_cls) ||
	    !MB(btn, "isEnabled"))
		return;
	bs = BS(btn);
	if (!(o = objc_loadWeakRetained(&bs->owner)))
		return;
	btn_with_pmods(bs, (size_t)mods, 0, ^{
	  app_open_task(o, NULL, btn);
	});
	CFRelease(o);
}
static void
app_v0(id self, SEL cmd)
{
	struct app_data *s = AS(self);
	if (Q("updateLayer"))
		return;
	if (Q("viewDidChangeBackingProperties"))
		return MSUPER(void, self, NSV, cmd), (void)NL(self);
	if (Q("start")) {
		mak4_wbox w = s->weak;
		void (^sub)(id, size_t) = ^(id items, size_t rev) {
		  id o = mak4_wbox_load(w);
		  (void)rev;
		  if (o)
			  mak4_try_log("task applet items",
				       ^{
					 app_set_items(o, 0, items);
				       }),
				  mak4_rel(o);
		};
		IF(!s->sub && s->model,
		   ASN(&s->sub, MSG1(id, s->model, "subscribe:",
		                     void (^)(id, size_t), sub)));
	} else if (Q("stop")) {
		IF(s->sub, (IF(s->model, S(s->model, "unsubscribe:", s->sub)),
		            ASN(&s->sub, 0)));
	} else {
		id vals = s->btns ? MID(s->btns, "allValues") : 0;
		id *p[9] = { &s->model, &s->btns,  &s->tbtns,
		             &s->adir,  &s->cfile, &s->items,
		             &s->apid,  &s->ficon, &s->fdir };
		size_t i, n = MC_(vals);
		art_close(s->theme), s->theme = 0, app_v0(self, SRN("stop"));
		for (i = 0; i < n; i++)
			btn_detach(MA_(vals, i));
		for (i = 0; i < 9; i++)
			ASN(p[i], 0);
		mak4_assign_block(&s->failed, 0);
		mak4_assign_block(&s->pop_open, 0);
		mak4_assign_block(&s->pop_prepare, 0);
		IF(s->weak, (mak4_rel((id)s->weak), s->weak = 0));
		MSUPER(void, self, NSV, cmd);
	}
}
static Class
init_app_class(void *stub, uintptr_t arg)
{
	static const struct mak4_method_spec m[] = {
		E(app_init, "@@:@@|initWithAssets:model:"),
		E(ret_bool, "B@:|isOpaque wantsUpdateLayer"),
		E(app_v0,
		  "v@:|dealloc updateLayer viewDidChangeBackingProperties "
		  "start stop"),
		E(app_get,
		  "@@:|accessibilityChildren taskButtons assetsDirectory "
		  "items"),
		E(app_set_obj,
		  "v@:@|setAssetsDirectory: setActivePID: setFinderIcon: "
		  "setFinderIconDirectory: setColorsFile:"),
		E(app_set_obj,
		  "v@:@?|setActivationFailed: setPopupOpen: setPopupPrepare:"),
		E(app_set_items, "v@:@|setItems:"),
		E(app_get_f, "d@:|renderingScale minimumContentWidth"),
		E(app_set_f, "v@:d|setRenderingScale: setLauncherInset: "
		             "setPopupEdge: setPopupSpacing:"),
		E(app_set_top, "v@:B|setTopEdge:"),
		E(app_intrinsic, "intrinsicContentSize"),
		E(app_set_fsize, "setFrameSize:"),
		E(app_layout, "layout"),
		E(app_open_task, "v@:@|openTask:")
	};
	(void)stub, (void)arg;
	if (!app_cls)
		app_cls = mak4_define_class_spec(
			"NSView", "MAK4TaskApplet", sizeof(struct app_data), m,
			sizeof(m) / sizeof(*m), &app_off);
	return app_cls;
}
FN(Class, mak4_task_applet_class, (void), return init_app_class(0, 0))
MAK4_CLASS_STUB(mak4_task_applet_stub, "MAK4TaskApplet", init_app_class);
