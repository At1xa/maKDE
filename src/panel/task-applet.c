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
extern const id kCAGravityResize, kCAFilterLanczos;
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
	CGFloat rsc, linset;
	err_blk failed;
	BOOL (^pop_open)(id, double);
	void (^pop_prepare)(id);
};
static struct task_art *themes;
static Class btn_cls, app_cls;
static ptrdiff_t btn_off, app_off;

#define BS(o) ((struct btn_data *)((char *)(o) + btn_off))
#define AS(o) ((struct app_data *)((char *)(o) + app_off))
#define IF(c, e) ((c) ? ((e), 0) : 0)
#define RCF(p) (*(p) ? (CFRelease(*(p)), *(p) = 0, 0) : 0)
#define RIMG(p) (*(p) ? (CGImageRelease(*(p)), *(p) = 0, 0) : 0)
#define ASEL(t, s, h) ((!!(t) * 5 + (s)) * 2 + !!(h))
#define AM(a, t) \
        ((a) && (a)->have_m[!!(t)] ? (a)->m[!!(t)] : (struct insets){ 0 })
#define MM(m, a) ((a) < 16 && (a) > 0 ? floor(((m) * (16 / (a))) / 3) : (m))
#define IM(s, t, m) \
        ((s) <= 0 ? (m) : (s) - (t) < 16 ? ceil((m) * (16 / (s)) / 2) : (m))
#define MAXW(h, m) ((h) + (m).l + (m).r)
#define ISF(it)                                        \
        (mak4_get(((it)), "bundleIdentifier") &&       \
         mak4_eq(mak4_get(((it)), "bundleIdentifier"), \
                 (id)CFSTR("com.apple.finder")))
#define ACT(s, it)                                                           \
        ((s)->apid ? MSG(int, (s)->apid, "intValue") > 0 &&                  \
                             mak4_has(mak4_get(((it)), "pids"), (s)->apid) : \
                     mak4_flag(mak4_get(((it)), "active")))
#define B_LOC_CLR(s)                                           \
        (RCF(&(s)->b_lbl), RCF(&(s)->b_txt), RCF(&(s)->b_loc), \
         RCF(&(s)->b_fmt))
#define BCLR(b)                                              \
        (RCF(&(b)->line), RCF(&(b)->mask), RCF(&(b)->outer), \
         RCF(&(b)->border), memset((b), 0, sizeof(*(b))))
#define DROP(s, db)                                               \
        (RIMG(&(s)->icg[0]), RIMG(&(s)->icg[1]), RIMG(&(s)->bcg), \
         (s)->bframe = CGRectZero, (s)->bbuilt = 0,               \
         IF((db), (BCLR(&(s)->bd), mak4_assign(&(s)->bstr, 0))))
#define E(f, s) { (IMP)(f), s }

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
				         !strcmp(tok + l - 7, "-center")) {
					memcpy(names[n], tok, l - 7);
					names[n++][l - 7] = 0;
				}
			}
		}
	}
	fclose(fp);
	*out_n = n;
	*out_m = nm;
	return 1;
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
	if (idx % 2) {
		snprintf(hv, sizeof(hv), "%s-hover",
		         *base ? base : "launcher");
		c[nc++] = hv;
		IF(*base, c[nc++] = "hover");
	}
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
		if (a->top == top && !strcmp(a->dir, dir)) {
			a->refs++;
			return a;
		}
	if (!scan_manifest(dir, avail, 64, &navail, ms, 64, &nm) || !navail) {
		fprintf(stderr, "Task artwork (%s): Missing piece manifest\n",
		        dir);
		return (struct task_art *)0;
	}
	if (!(a = calloc(1, sizeof(*a))) || !(a->dir = strdup(dir))) {
		free(a);
		return (struct task_art *)0;
	}
	a->top = top;
	memset(a->sel, -1, sizeof(a->sel));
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
			if (!strcmp(ms[i].name, a->names[s])) {
				a->m[top] = ms[i].m;
				a->have_m[top] = 1;
			}
	a->refs = 1;
	a->next = themes;
	return themes = a;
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
	IF(*p == a, *p = a->next);
	mak4_raster_clear(&a->imgs);
	for (i = 0; i < a->count; i++)
		IF(a->assets[i], mak4_frame_assets_close(a->assets[i]));
	free(a->dir);
	free(a);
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
			      a->dir, &pfx, 1, err, sizeof(err)))) {
			a->failed[idx] = 1;
			fprintf(stderr, "Task artwork (%s): %s\n", a->dir,
			        err);
			return (CGImageRef)0;
		}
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

static CGRect
icon_box(double w, double h, double min, struct insets m)
{
	double t = IM(h, m.t + m.b, m.t);
	double bt = IM(h, m.t + m.b, m.b);
	double bw = fmax(0, fmin(min, h) - IM(w, m.l + m.r, m.l) -
	                            IM(w, m.l + m.r, m.r));
	return CGRectMake((w - bw) / 2, t, bw, fmax(0, h - t - bt));
}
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
		                                      0)) {
			t[0] = r / 255.;
			t[1] = g / 255.;
			t[2] = b / 255.;
		}
	fclose(f);
	return c;
}

static CTLineRef
badge_line(CFStringRef txt, double px, const double rgb[3], struct badge *b)
{
	CGColorRef col = CGColorCreateSRGB(rgb[0], rgb[1], rgb[2], 1);
	CTLineRef r;
	CGFloat a;
	CGFloat d;
	if (!col)
		return 0;
	r = mak4_text_line(txt, 0, col, px);
	CGColorRelease(col);
	IF(r, (b->w = CTLineGetTypographicBounds(r, &a, &d, 0), b->asc = a,
	       b->desc = d));
	return r;
}

static CGPathRef
pill(CGRect rc, double in)
{
	CGRect r = CGRectInset(rc, in, in);
	double rad = fmin(r.size.width, r.size.height) / 2;
	return CGPathCreateWithRoundedRect(r, rad, rad, 0);
}
static double
task_icon_size(CGRect box)
{
	double size = floor(fmin(box.size.width, box.size.height));

	if (size < 16 || size >= 64)
		return size;
	return size < 22 ? 16 : size < 32 ? 22 : size < 48 ? 32 : 48;
}
static const struct badge *
btn_badge(struct btn_data *s)
{
	CFStringRef lbl = (CFStringRef)s->btxt, txt = 0, saved;
	CFLocaleRef cur;
	struct badge nx = { 0 };
	char buf[32];
	const char *d;
	long long n;
	double h = round(task_icon_size(s->ibox) * 0.45), w, off, rt, px;
	if (!lbl || !CFStringGetLength(lbl))
		B_LOC_CLR(s);
	else if ((cur = CFLocaleCopyCurrent())) {
		if (!s->b_loc || !CFEqual(cur, s->b_loc)) {
			B_LOC_CLR(s);
			s->b_loc = cur;
		} else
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
					txt = CFNumberFormatterCreateStringWithValue(
						0, s->b_fmt,
						kCFNumberLongLongType, &n);
			}
			IF(!txt, txt = CFRetain(lbl));
			if ((saved = CFStringCreateCopy(0, lbl))) {
				RCF(&s->b_lbl);
				RCF(&s->b_txt);
				s->b_lbl = saved;
				s->b_txt = txt;
			} else {
				CFRelease(txt);
				txt = 0;
			}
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
		return BCLR(&s->bd), mak4_assign_copy(&s->bstr, (id)txt),
		       DROP(s, 0), &s->bd;
	}
	px = fmax(5, 100 * fmin(36, round(h)) / (nx.asc + nx.desc));
	CFRelease(nx.line);
	if (!(nx.line = badge_line(txt, px, s->bcol.text, &nx)))
		return &s->bd;
	w = fmax(h, round(nx.w + h / 4));
	rt = CGRectGetMaxX(s->ibox);
	off = round(fmax(2, s->ibox.size.width / 32));
	nx.r = CGRectMake(rt - w, s->ibox.origin.y + off, w, h);
	nx.mask = pill(CGRectMake(rt - w - off, s->ibox.origin.y, w + off * 2,
	                          h + off * 2),
	               0);
	nx.outer = pill(nx.r, 0);
	nx.border = pill(nx.r, 0.5);
	if (!nx.mask || !nx.outer || !nx.border) {
		BCLR(&nx);
		return &s->bd;
	}
	BCLR(&s->bd);
	s->bd = nx;
	mak4_assign_copy(&s->bstr, (id)txt);
	DROP(s, 0);
	return &s->bd;
}
static int
opt_eq(id a, id b)
{
	return a == b || (a && b && mak4_eq(a, b));
}
static id
nsgc_push(CGContextRef ctx)
{
	id gc = CLS("NSGraphicsContext"),
	   cur = MSG2(id, gc,
	              "graphicsContextWithCGContext:flipped:", CGContextRef,
	              ctx, BOOL, NO);
	MV(gc, "saveGraphicsState");
	MV1(gc, "setCurrentContext:", id, cur);
	return cur;
}
/* Dock sub_10003dfc8: set size and scale on a descriptor, prepare it,
 * take imageForImageDescriptor:'s CGImage, and skip placeholders. */
static CGImageRef
isicon_cg(id icon, double pt, double sc)
{
	Class dc = objc_getClass("ISImageDescriptor");
	id desc, img;
	CGImageRef raw, cg = 0;

	if (!icon || !dc || !(desc = MID(MID((id)dc, "alloc"), "init")))
		return 0;
	MV1(desc, "setSize:", CGSize, CGSizeMake(pt, pt));
	MV1(desc, "setScale:", CGFloat, sc);
	MV1(icon, "prepareImagesForImageDescriptors:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, desc));
	img = MSG1(id, icon, "imageForImageDescriptor:", id, desc);
	if (img && !MB(img, "placeholder") &&
	    (raw = MSG(CGImageRef, img, "CGImage")))
		cg = CGImageRetain(raw);
	CFRelease(desc);
	return cg;
}
/* Smallest themed PNG covering px, else the largest. */
static CGImageRef
dir_icon_cg(id dir, size_t px)
{
	static const int szs[] = { 16, 22, 32, 48, 64, 128, 256, 512 };
	const char *base = mak4_fsrep(dir);
	char path[PATH_MAX], best[PATH_MAX];
	size_t i;

	if (!base || !*base)
		return 0;
	best[0] = 0;
	for (i = 0; i < sizeof(szs) / sizeof(*szs); i++) {
		if (snprintf(path, sizeof(path), "%s/%d.png", base, szs[i]) >=
		            (int)sizeof(path) ||
		    access(path, R_OK) != 0)
			continue;
		strcpy(best, path);
		if ((size_t)szs[i] >= px)
			break;
	}
	return best[0] ? mak4_image_load(best) : 0;
}
/* Dock block 0x10000da48 on a (pt * sc)-pixel square bitmap: copy
 * compositing (its private kCGCompositeCopy is the public copy blend mode),
 * CTM scaled by sc, CGContextDrawImage into {0, 0, pt, pt}.
 * NSImage sources draw into the same point rect. */
static CGImageRef
dock_render(CGImageRef cg, id ns, double pt, double sc, int hi)
{
	size_t px = (size_t)(pt * sc);
	CGContextRef ctx;
	CGImageRef out;

	if ((!cg && !ns) || !px || !(ctx = mak4_image_rgba_ctx(0, px, px)))
		return 0;
	CGContextSaveGState(ctx);
	CGContextSetBlendMode(ctx, kCGBlendModeCopy);
	CGContextScaleCTM(ctx, sc, sc);
	if (cg)
		CGContextDrawImage(ctx, CGRectMake(0, 0, pt, pt), cg);
	else {
		nsgc_push(ctx);
		MSG4(void, ns,
		     "drawInRect:fromRect:operation:fraction:", CGRect,
		     CGRectMake(0, 0, pt, pt), CGRect, CGRectZero, size_t, 1,
		     CGFloat, 1.0);
		MV(CLS("NSGraphicsContext"), "restoreGraphicsState");
	}
	CGContextRestoreGState(ctx);
	if (hi)
		mak4_icon_highlight(CGBitmapContextGetData(ctx), px * px);
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return out;
}
static CGImageRef
url_icon(id ustr, double pt, double sc, int hi)
{
	Class ic = objc_getClass("ISIcon");
	id u = ustr && mak4_length(ustr) ?
	               MSG1(id, CLS("NSURL"), "URLWithString:", id, ustr) :
	               0;
	id icon = 0, ws = mak4_ws(), img = 0, ut;
	int file = u && MB(u, "isFileURL");
	CGImageRef cg = 0, out;

	/* Rebuild file URLs from the path so a bundle gets its directory
	 * URL: "file:///X.app" without the slash yields other 1x art. */
	if (file)
		u = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
		         MID(u, "path"));
	if (ic)
		icon = file ? MSG1(id, MID((id)ic, "alloc"),
		                   "initWithURL:", id, u) :
		              MSG1(id, MID((id)ic, "alloc"),
		                   "initWithType:", id,
		                   STR("com.apple.web-internet-location"));
	if (icon) {
		cg = isicon_cg(icon, pt, sc);
		CFRelease(icon);
	}
	if (cg) {
		out = dock_render(cg, 0, pt, sc, hi);
		CGImageRelease(cg);
		return out;
	}
	if (file)
		img = MSG1(id, ws, "iconForFile:", id, MID(u, "path"));
	if (!img && CLS("UTType") &&
	    (ut = MSG1(id, CLS("UTType"), "typeWithFilenameExtension:", id,
	               STR("webloc"))))
		img = MSG1(id, ws, "iconForContentType:", id, ut);
	return dock_render(0, img, pt, sc, hi);
}

static id
btn_init(id self, SEL cmd, CGRect f)
{
	id cell;
	if (!(self = MSUPER1(id, self, objc_getClass("NSButton"), cmd, CGRect,
	                     f)))
		return 0;
	MV1(self, "setWantsLayer:", BOOL, YES);
	MV1(self, "setBordered:", BOOL, NO);
	MV1(self, "setLayerContentsRedrawPolicy:", long, 1);
	MV1(self, "setFocusRingType:", size_t, 1);
	MV1(self, "setTitle:", id, STR(""));
	MV1(self, "setImage:", id, 0);
	IF((cell = MID(self, "cell")),
	   MV1(cell, "setHighlightsBy:", size_t, 0));
	return self;
}
static void
btn_dealloc(id self, SEL cmd)
{
	struct btn_data *s = BS(self);
	id *p[9] = { &s->ident,    &s->icon,     &s->iurl,
	             &s->idir,     &s->btxt,     &s->track,
	             &s->layer[0], &s->layer[1], &s->layer[2] };
	int i;
	objc_destroyWeak(&s->owner);
	RIMG(&s->fcg[0]);
	RIMG(&s->fcg[1]);
	DROP(s, 1);
	for (B_LOC_CLR(s), i = 0; i < 9; i++)
		mak4_assign(p[i], 0);
	MSUPER(void, self, objc_getClass("NSButton"), cmd);
}

static void
btn_layers(id self)
{
	struct btn_data *s = BS(self);
	id root = MID(self, "layer");
	id l;
	int i;
	for (i = 0; root && i < 3; i++)
		if (!s->layer[i]) {
			l = MC("CALayer", "layer");
			MV1(l, "setActions:", id, mak4_no_layer_actions());
			MV1(l, "setContentsGravity:", id, kCAGravityResize);
			MV1(l, "setMinificationFilter:", id, kCAFilterLanczos);
			MV1(root, "addSublayer:", id, l);
			mak4_assign(&s->layer[i], l);
		}
}

static void
btn_tracking(id self, SEL cmd)
{
	struct btn_data *s = BS(self);
	id a;
	if (!s->track) {
		a = MSG4(id, MID(CLS("NSTrackingArea"), "alloc"),
		         "initWithRect:options:owner:userInfo:", CGRect,
		         CGRectZero, size_t, 0x281UL, id, self, id, 0);
		mak4_assign(&s->track, a);
		CFRelease(a);
		MV1(self, "addTrackingArea:", id, s->track);
	}
	MSUPER(void, self, objc_getClass("NSButton"), cmd);
}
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

enum {
	ICON_IMAGE,
	ICON_DIRECTORY,
	ICON_URL,
	ICON_LRU_CAP = 32,
	ICON_LRU_BYTES = 2 * 1024 * 1024
};

struct icon_entry {
	int kind, highlighted;
	uint64_t uid;
	id key;
	double points, scale;
	size_t bytes;
	CGImageRef image;
};

static struct icon_entry icons[ICON_LRU_CAP];
static size_t icon_count, icon_bytes;

static int
same_source(const struct icon_entry *a, const struct icon_entry *b)
{
	if (a->kind != b->kind)
		return 0;
	return a->kind == ICON_IMAGE ? a->uid == b->uid :
	                               opt_eq(a->key, b->key);
}

static void
remove_icon(size_t i)
{
	icon_bytes -= icons[i].bytes;
	mak4_rel(icons[i].key);
	CGImageRelease(icons[i].image);
	mak4_lru_shift(&icons[i], sizeof(*icons), icon_count - i);
	icon_count--;
}

static void
cache_icon(struct icon_entry entry)
{
	size_t i = 0;

	if (entry.bytes > ICON_LRU_BYTES)
		return;
	/* Retain both hover states, but only at the current size. */
	while (i < icon_count) {
		if ((icons[i].points != entry.points ||
		     icons[i].scale != entry.scale) &&
		    same_source(&icons[i], &entry))
			remove_icon(i);
		else
			i++;
	}
	while (icon_count == ICON_LRU_CAP ||
	       icon_bytes + entry.bytes > ICON_LRU_BYTES)
		remove_icon(0);
	if (entry.key)
		entry.key = mak4_copy(entry.key);
	entry.image = CGImageRetain(entry.image);
	icons[icon_count++] = entry;
	icon_bytes += entry.bytes;
}

static CGImageRef
render_icon(const struct btn_data *s, double pt, CGFloat scale,
            int highlighted)
{
	CGImageRef source, image;

	if (s->icon)
		return dock_render(NULL, s->icon, pt, scale, highlighted);
	if (s->idir && (source = dir_icon_cg(s->idir, (size_t)(pt * scale)))) {
		image = dock_render(source, nil, pt, scale, highlighted);
		CGImageRelease(source);
		return image;
	}
	return s->iurl ? url_icon(s->iurl, pt, scale, highlighted) : NULL;
}

static CGImageRef
shared_icon_cg(struct btn_data *s, double pt, CGFloat scale, int highlighted)
{
	size_t i, pixels = (size_t)(pt * scale);
	struct icon_entry hit, entry = { 0 };
	CGImageRef plain = NULL;
	void *pool;

	if (s->icon) {
		entry.kind = ICON_IMAGE;
		entry.uid = icon_uid(s->icon);
	} else {
		entry.kind = s->idir ? ICON_DIRECTORY : ICON_URL;
		entry.key = s->idir ? s->idir : s->iurl;
	}
	entry.points = pt;
	entry.scale = scale;
	entry.highlighted = !!highlighted;
	entry.bytes = pixels * pixels * 4;
	for (i = icon_count; i-- > 0;) {
		if (icons[i].points != pt || icons[i].scale != scale ||
		    !same_source(&icons[i], &entry))
			continue;
		if (icons[i].highlighted == entry.highlighted) {
			CGImageRef image = CGImageRetain(icons[i].image);

			mak4_lru_promote(icons, sizeof(hit), icon_count, i,
			                 &hit);
			return image;
		}
		if (highlighted)
			plain = icons[i].image;
	}
	/* Reuse the unbadged raster on the first hover. */
	if (plain)
		entry.image = dock_render(plain, nil, pixels, 1, 1);
	if (!entry.image) {
		pool = objc_autoreleasePoolPush();
		entry.image = render_icon(s, pt, scale, highlighted);
		objc_autoreleasePoolPop(pool);
	}
	if (entry.image && (entry.uid || entry.key))
		cache_icon(entry);
	return entry.image;
}

static CGImageRef
btn_icon_cg(struct btn_data *s, int hi)
{
	unsigned slot = !!hi;
	CGFloat sc = s->sc > 0 ? s->sc : 2;
	double pt = s->irect.size.width;
	size_t px = (size_t)(pt * sc);
	CGContextRef ctx;
	const struct badge *b;
	CGImageRef base;

	if ((!s->icon && !s->idir && !s->iurl) || pt <= 0 || !px)
		return 0;
	if (s->icg[slot]) {
		if (CGImageGetWidth(s->icg[slot]) == px)
			return s->icg[slot];
		RIMG(&s->icg[slot]);
	}
	if (!(base = shared_icon_cg(s, pt, sc, hi)))
		return 0;
	b = btn_badge(s);
	if (!b->line || !(ctx = mak4_frame_context(px, px)))
		return s->icg[slot] = base;
	CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)px, (CGFloat)px),
	                   base);
	CGImageRelease(base);
	CGContextSaveGState(ctx);
	CGContextTranslateCTM(ctx, 0, (CGFloat)px);
	CGContextScaleCTM(ctx, sc, -sc);
	CGContextTranslateCTM(ctx, -s->irect.origin.x, -s->irect.origin.y);
	CGContextSetBlendMode(ctx, kCGBlendModeDestinationOut);
	CGContextAddPath(ctx, b->mask);
	CGContextSetGrayFillColor(ctx, 0, 1);
	CGContextFillPath(ctx);
	CGContextRestoreGState(ctx);
	s->icg[slot] = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return s->icg[slot];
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
	pw = (size_t)lround(f.size.width * sc);
	ph = (size_t)lround(f.size.height * sc);
	if (!pw || !ph || !(ctx = mak4_frame_context(pw, ph)))
		return 0;
	CGContextTranslateCTM(ctx, 0, (CGFloat)ph);
	CGContextScaleCTM(ctx, sc, -sc);
	CGContextTranslateCTM(ctx, -f.origin.x, -f.origin.y);
	CGContextAddPath(ctx, b->outer);
	CGContextSetRGBFillColor(ctx, s->bcol.bg[0], s->bcol.bg[1],
	                         s->bcol.bg[2], 1);
	CGContextFillPath(ctx);
	CGContextAddPath(ctx, b->outer);
	CGContextSetRGBFillColor(ctx, s->bcol.hi[0], s->bcol.hi[1],
	                         s->bcol.hi[2], 0.3);
	CGContextFillPath(ctx);
	CGContextAddPath(ctx, b->border);
	CGContextSetRGBStrokeColor(ctx, s->bcol.hi[0], s->bcol.hi[1],
	                           s->bcol.hi[2], 1);
	CGContextSetLineWidth(ctx, 1);
	CGContextStrokePath(ctx);
	CGContextTranslateCTM(
		ctx, b->r.origin.x + (b->r.size.width - b->w) / 2,
		b->r.origin.y + (b->r.size.height - b->asc - b->desc) / 2 +
			b->asc);
	CGContextScaleCTM(ctx, 1, -1);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 0, 0);
	CTLineDraw(b->line, ctx);
	s->bframe = f;
	s->bcg = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return s->bcg;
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
		if (s->layer[i]) {
			MV1(s->layer[i], "setFrame:", CGRect, r[i]);
			MV1(s->layer[i], "setContents:", id, ((id)img[i]));
			MV1(s->layer[i], "setContentsScale:", CGFloat, sc);
			MV1(s->layer[i], "setHidden:", BOOL, (!img[i]));
		}
	mak4_tx_commit();
}
id
mak4_task_button_popup(id btn, struct mak4_popup_anchor *anchor_out)
{
	struct btn_data *bs;
	id o, win, scr, num, model, menu = nil;
	uint32_t did = 0;
	if (!btn || !btn_cls ||
	    !MSG1(BOOL, btn, "isKindOfClass:", id, (id)btn_cls))
		return 0;
	bs = BS(btn);
	if (!(o = objc_loadWeakRetained(&bs->owner)))
		return 0;
	model = AS(o)->model;
	win = MID(btn, "window");
	scr = win ? MID(win, "screen") : nil;
	if (scr &&
	    (num = mak4_get(MID(scr, "deviceDescription"), "NSScreenNumber")))
		did = MSG(unsigned int, num, "unsignedIntValue");
	if (model)
		menu = did && mak4_responds(model,
		                            "contextMenuForItem:displayID:") ?
		               MSG2(id, model,
		                    "contextMenuForItem:displayID:", id,
		                    bs->ident, uint32_t, did) :
		               MSG1(id, model, "contextMenuForItem:", id,
		                    bs->ident);
	if (menu &&
	    (!ML(menu, "numberOfItems") ||
	     (anchor_out && !mak4_popup_view_anchor(btn, NAN, 0, anchor_out))))
		menu = nil;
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
	if (prep) {
		prep(self);
		Block_release(prep);
	}
}
static BOOL
btn_show_menu(id self, id ev, const char *tag)
{
	__block BOOL ok = NO;
	mak4_try_log(tag, ^{
	  struct btn_data *bs = BS(self);
	  struct mak4_popup_anchor anchor;
	  id o, menu;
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
	  ok = mak4_popup_menu_present_anchored(menu, &anchor) != 0;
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
btn_ax_show_menu(id self, SEL cmd)
{
	(void)cmd;
	return btn_show_menu(self, 0, "task accessibilityPerformShowMenu");
}

static BOOL
btn_ax_press(id self, SEL cmd)
{
	__block BOOL ok = NO;

	(void)cmd;
	if (!MB(self, "isEnabled"))
		return NO;
	btn_run_prepare(self);
	btn_with_pmods(BS(self), 0, BS(self)->pmods, ^{
	  ok = MSG2(BOOL, self, "sendAction:to:", SEL,
		    MSG(SEL, self, "action"), id, MID(self, "target"));
	});
	return ok;
}

static BOOL
btn_is_flipped(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
btn_wants_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static BOOL
btn_is_opaque(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
btn_is_accessibility_selected(id self, SEL cmd)
{
	(void)cmd;
	return BS(self)->active != 0;
}

static BOOL
ret_1st(id s, SEL c, id v)
{
	(void)s;
	(void)c;
	(void)v;
	return YES;
}

static CGRect
btn_irect(id s, SEL c)
{
	(void)c;
	return BS(s)->irect;
}

static void
btn_layout(id s, SEL c)
{
	(void)c, btn_layers(s), MV1(s, "setNeedsDisplay:", BOOL, YES);
}

static void
btn_detach(id b)
{
	MV1(b, "setEnabled:", BOOL, NO);
	MV1(b, "setTarget:", id, 0);
	MV1(b, "setAction:", SEL, 0);
}
static void
set_btn_icon_src(id b, id img, id dir, id url)
{
	struct btn_data *bs = BS(b);
	if (bs->icon != img || !opt_eq(bs->idir, dir) ||
	    !opt_eq(bs->iurl, url)) {
		mak4_assign(&bs->icon, img);
		mak4_assign_copy(&bs->idir, dir);
		mak4_assign_copy(&bs->iurl, url);
		RIMG(&bs->icg[0]);
		RIMG(&bs->icg[1]);
		MV1(b, "setNeedsDisplay:", BOOL, YES);
	}
}
static void
set_btn_icon(id b, id img)
{
	set_btn_icon_src(b, img, 0, 0);
}
static void
btn_set_icon_image(id self, SEL cmd, id v)
{
	(void)cmd;
	set_btn_icon(self, v);
}

static void
btn_set_badge_text(id self, SEL cmd, id v)
{
	struct btn_data *bs = BS(self);

	(void)cmd;
	if (v != bs->btxt && (!v || !mak4_eq(v, bs->btxt))) {
		mak4_assign_copy(&bs->btxt, v);
		DROP(bs, 0);
		MV1(self, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
btn_right_mouse_down(id self, SEL cmd, id v)
{
	(void)cmd;
	btn_show_menu(self, v, "task rightMouseDown");
}

static void
btn_mouse_entered(id self, SEL cmd, id v)
{
	struct btn_data *bs = BS(self);

	(void)cmd;
	(void)v;
	bs->hover = 1;
	if (!bs->fcg[1] && bs->fk.ok && bs->fk.st < 5) {
		id o = objc_loadWeakRetained(&bs->owner);
		IF(o,
		   (bs->fcg[1] = art_image(AS(o)->theme, bs->fk.top, bs->fk.st,
		                           1, bs->fk.w, bs->fk.h, bs->fk.sc),
		    CFRelease(o)));
	}
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
btn_mouse_exited(id self, SEL cmd, id v)
{
	struct btn_data *bs = BS(self);

	(void)cmd;
	(void)v;
	bs->hover = 0;
	RIMG(&bs->fcg[1]);
	RIMG(&bs->icg[1]);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
btn_super_with_pmods(id self, SEL cmd, id v, size_t mods, size_t rest)
{
	btn_with_pmods(BS(self), mods, rest, ^{
	  MSUPER1(void, self, objc_getClass("NSButton"), cmd, id, v);
	});
}

static void
btn_mouse_down(id self, SEL cmd, id v)
{
	size_t mods;

	if ((mods = MSG(size_t, v, "modifierFlags")) & (1UL << 18)) {
		btn_show_menu(self, v, "task rightMouseDown");
		return;
	}
	btn_run_prepare(self);
	btn_super_with_pmods(self, cmd, v, mods, 0);
}

static void
btn_perform_click(id self, SEL cmd, id v)
{
	btn_super_with_pmods(self, cmd, v, 0, BS(self)->pmods);
}

static void
btn_sync_bcol(id b, const struct bcolors *col)
{
	IF(memcmp(&BS(b)->bcol, col, sizeof(*col)),
	   (BS(b)->bcol = *col, DROP(BS(b), 1),
	    MV1(b, "setNeedsDisplay:", BOOL, YES)));
}

static void
set_str_if(id b, const char *g, const char *s, id v)
{
	id cur = MID(b, g);
	IF(cur != v && !mak4_eq(cur, v), MV1(b, s, id, v));
}
Class
mak4_task_button_class(void)
{
	static const struct mak4_method_desc m[] = {
		{ "initWithFrame:", (IMP)btn_init, NULL },
		{ "dealloc", (IMP)btn_dealloc, NULL },
		{ "iconRect", (IMP)btn_irect, MAK4_ENC_RECT "@:" },
		{ "setIconImage:", (IMP)btn_set_icon_image, "v@:@" },
		{ "setBadgeText:", (IMP)btn_set_badge_text, "v@:@" },
		{ "mouseEntered:", (IMP)btn_mouse_entered, "v@:@" },
		{ "mouseExited:", (IMP)btn_mouse_exited, "v@:@" },
		{ "mouseDown:", (IMP)btn_mouse_down, "v@:@" },
		{ "performClick:", (IMP)btn_perform_click, "v@:@" },
		{ "rightMouseDown:", (IMP)btn_right_mouse_down, "v@:@" },
		{ "updateTrackingAreas", (IMP)btn_tracking, NULL },
		{ "isFlipped", (IMP)btn_is_flipped, "B@:" },
		{ "wantsUpdateLayer", (IMP)btn_wants_update_layer, "B@:" },
		{ "isOpaque", (IMP)btn_is_opaque, "B@:" },
		{ "isAccessibilitySelected",
		  (IMP)btn_is_accessibility_selected, "B@:" },
		{ "layout", (IMP)btn_layout, NULL },
		{ "updateLayer", (IMP)btn_update_layer, NULL },
		{ "acceptsFirstMouse:", (IMP)ret_1st, NULL },
		{ "accessibilityPerformShowMenu", (IMP)btn_ax_show_menu,
		  "B@:" },
		{ "accessibilityPerformPress", (IMP)btn_ax_press, "B@:" }
	};
	if (!btn_cls)
		btn_cls = mak4_define_class("NSButton", "MAK4TaskButton",
		                            sizeof(struct btn_data), m,
		                            sizeof(m) / sizeof(*m), &btn_off);
	return btn_cls;
}
static BOOL
app_is_opaque(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NO;
}

static BOOL
app_wants_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static id
app_init(id self, SEL cmd, id dir, id model)
{
	struct app_data *s;
	if ((void)cmd, !(self = MSUPER1(id, self, objc_getClass("NSView"),
	                                sel_registerName("initWithFrame:"),
	                                CGRect, CGRectMake(0, 0, 0, 24))))
		return 0;
	MV1(self, "setWantsLayer:", BOOL, YES);
	MV1(self, "setLayerContentsRedrawPolicy:", long, 1);
	s = AS(self);
	s->weak = mak4_wbox_new(self);
	s->bcol = load_bcolors(0);
	s->top = 1;
	s->theme = art_open(mak4_fsrep(dir), s->top);
	mak4_assign_copy(&s->adir, dir);
	mak4_assign(&s->model, model);
	s->btns = MC("NSMutableDictionary", "new");
	mak4_assign(&s->items, MC("NSArray", "array"));
	MV1(self, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(self, "setAccessibilityLabel:", id, STR("Applications"));
	return self;
}

static id
btn_for_item(struct app_data *s, id it)
{
	id k = mak4_get(it, "id");
	return k ? MSG1(id, s->btns, "objectForKey:", id, k) : 0;
}
static void
sync_btn_icon(id b, id it, id ficon, id fdir)
{
	id u = mak4_get(it, "url");
	if (ISF(it) && ficon)
		set_btn_icon_src(b, ficon, 0, 0);
	else if (ISF(it) && fdir)
		set_btn_icon_src(b, 0, fdir, u ? u : STR(""));
	else
		set_btn_icon_src(b, 0, 0, u ? u : STR(""));
}

static id
app_assets_directory(id self, SEL cmd)
{
	(void)cmd;
	return AS(self)->adir;
}

static id
app_items(id self, SEL cmd)
{
	(void)cmd;
	return AS(self)->items;
}

static id
app_task_buttons(id self, SEL cmd)
{
	struct app_data *d = AS(self);

	(void)cmd;
	return d->tbtns ? d->tbtns : MC("NSArray", "array");
}

static void
app_set_launcher_inset(id self, SEL cmd, CGFloat v)
{
	struct app_data *d = AS(self);

	(void)cmd;
	IF(d->linset != v,
	   (d->linset = v, MV(self, "invalidateIntrinsicContentSize"),
	    MV1(self, "setNeedsLayout:", BOOL, YES)));
}

static void
app_set_rendering_scale(id self, SEL cmd, CGFloat v)
{
	struct app_data *d = AS(self);

	(void)cmd;
	IF((v == 0 || v == 1 || v == 2) && d->rsc != v,
	   (d->rsc = v, MV1(self, "setNeedsLayout:", BOOL, YES)));
}
static void
app_reload_theme(id self, id dir, int top)
{
	struct app_data *s = AS(self);
	struct task_art *t = art_open(mak4_fsrep(dir), top);
	s->top = top;
	IF(dir != s->adir, mak4_assign_copy(&s->adir, dir));
	art_close(s->theme);
	s->theme = t;
	s->trev++;
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
app_set_top(id self, SEL cmd, BOOL v)
{
	if ((void)cmd, AS(self)->top != (v != 0))
		app_reload_theme(self, AS(self)->adir, v != 0);
}

static void
app_set_fsize(id self, SEL cmd, CGSize v)
{
	MSUPER1(void, self, objc_getClass("NSView"), cmd, CGSize, v);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}
static void
app_set_items(id self, SEL cmd, id items)
{
	struct app_data *s = AS(self);
	id keep, ks, it, role, ident, b, lbl, arr;
	size_t i, n;
	if ((void)cmd, s->items && mak4_eq(s->items, items))
		return;
	mak4_assign_copy(&s->items, items);
	s->tcnt = s->has_l = 0;
	keep = MC("NSMutableSet", "new");
	for (i = 0, n = mak4_count(s->items); i < n; i++) {
		it = mak4_at(s->items, i),
		ISF(it) ? (s->has_l = 1) : (void)s->tcnt++;
		if ((role = mak4_get(it, "role")) &&
		    mak4_eq(role, (id)CFSTR("spacer")))
			continue;
		mak4_add(keep, (ident = mak4_get(it, "id")));
		if (!(b = MSG1(id, s->btns, "objectForKey:", id, ident))) {
			Class c = mak4_task_button_class();
			if (!c)
				continue;
			b = MSG1(id, MID((id)c, "alloc"),
			         "initWithFrame:", CGRect, CGRectZero);
			mak4_assign_copy(&BS(b)->ident, ident);
			objc_initWeak(&BS(b)->owner, self);
			MV1(b, "setTarget:", id, self);
			MV1(b, "setAction:", SEL,
			    sel_registerName("openTask:"));
			mak4_set(s->btns, ident, b);
			MV1(self, "addSubview:", id, b);
			CFRelease(b);
		}
		btn_set_badge_text(b, 0, mak4_get(it, "badge"));
		btn_sync_bcol(b, &s->bcol);
		BS(b)->active = ACT(s, it);
		lbl = mak4_get(it, "label");
		set_str_if(b, "accessibilityLabel",
		           "setAccessibilityLabel:", lbl);
		set_str_if(b, "toolTip", "setToolTip:", lbl);
		sync_btn_icon(b, it, s->ficon, s->fdir);
	}
	for (ks = mak4_copy(MID(s->btns, "allKeys")), i = 0,
	    n = mak4_count(ks);
	     i < n; i++)
		if (!mak4_has(keep, (ident = mak4_at(ks, i)))) {
			b = MSG1(id, s->btns, "objectForKey:", id, ident);
			btn_detach(b);
			MV(b, "removeFromSuperview");
			mak4_del(s->btns, ident);
		}
	for (CFRelease(ks), CFRelease(keep), arr = mak4_arr(), i = 0,
	                                     n = mak4_count(s->items);
	     i < n; i++)
		IF((b = btn_for_item(s, mak4_at(s->items, i))),
		   mak4_add(arr, b));
	mak4_assign_copy(&s->tbtns, arr);
	MV(self, "invalidateIntrinsicContentSize");
	MV1(self, "setNeedsLayout:", BOOL, YES);
}
static void
app_set_activation_failed(id self, SEL cmd, id val)
{
	(void)cmd;
	mak4_assign_block(&AS(self)->failed, val);
}

static void
app_set_popup_open(id self, SEL cmd, id val)
{
	(void)cmd;
	mak4_assign_block(&AS(self)->pop_open, val);
}

static void
app_set_popup_prepare(id self, SEL cmd, id val)
{
	(void)cmd;
	mak4_assign_block(&AS(self)->pop_prepare, val);
}

static void
app_set_assets_directory(id self, SEL cmd, id val)
{
	struct app_data *s = AS(self);

	(void)cmd;
	if (!s->adir || !mak4_eq(s->adir, val))
		app_reload_theme(self, val, s->top);
}

static void
app_set_active_pid(id self, SEL cmd, id val)
{
	struct app_data *s = AS(self);
	size_t i, n;
	id it, b;

	(void)cmd;
	if (s->apid == val || (s->apid && mak4_eq(s->apid, val)))
		return;
	for (mak4_assign_copy(&s->apid, val), i = 0, n = mak4_count(s->items);
	     i < n; i++)
		if ((b = btn_for_item(s, (it = mak4_at(s->items, i)))))
			BS(b)->active = ACT(s, it);
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
app_sync_finder_icons(struct app_data *s)
{
	size_t i, n;
	id it, b;

	for (i = 0, n = mak4_count(s->items); i < n; i++)
		if (ISF((it = mak4_at(s->items, i))) &&
		    (b = btn_for_item(s, it)))
			sync_btn_icon(b, it, s->ficon, s->fdir);
}

static void
app_set_finder_icon(id self, SEL cmd, id val)
{
	struct app_data *s = AS(self);

	(void)cmd;
	mak4_assign(&s->ficon, val);
	app_sync_finder_icons(s);
	MV1(self, "setNeedsDisplay:", BOOL, YES);
}

static void
app_set_finder_icon_directory(id self, SEL cmd, id val)
{
	struct app_data *s = AS(self);

	(void)cmd;
	if (!opt_eq(s->fdir, val)) {
		mak4_assign_copy(&s->fdir, val);
		app_sync_finder_icons(s);
		MV1(self, "setNeedsDisplay:", BOOL, YES);
	}
}

static void
app_set_colors_file(id self, SEL cmd, id val)
{
	struct app_data *s = AS(self);
	size_t i, n;
	id vals;

	(void)cmd;
	for (mak4_assign_copy(&s->cfile, val),
	     s->bcol = load_bcolors(mak4_fsrep(val)),
	     vals = MID(s->btns, "allValues"), i = 0, n = mak4_count(vals);
	     i < n; i++)
		btn_sync_bcol(mak4_at(vals, i), &s->bcol);
}

static double
launcher_space(id self)
{
	struct app_data *s = AS(self);
	double h = mak4_bounds(self).size.height;
	double slot;
	double mw;
	struct insets m;
	if (!s->has_l)
		return 0;
	slot = fmax(0, h - fmax(0, s->linset) * 2);
	if (s->theme) {
		m = AM(s->theme, s->top);
		mw = MAXW(h, m);
		slot = fmax(slot, icon_box(mw, h, mw, m).size.width);
	}
	return slot + 4;
}

static CGSize
app_intrinsic(id s, SEL c)
{
	double h = mak4_bounds(s).size.height;
	(void)c;
	return CGSizeMake(
		AS(s)->theme ? launcher_space(s) +
				       MAXW(h, AM(AS(s)->theme, AS(s)->top)) *
					       (double)AS(s)->tcnt :
			       0,
		h);
}
static CGFloat
app_rendering_scale(id self, SEL cmd)
{
	(void)cmd;
	return AS(self)->rsc;
}

static CGFloat
app_minimum_content_width(id self, SEL cmd)
{
	double h, b, a;
	struct insets m;

	(void)cmd;
	h = mak4_bounds(self).size.height;
	b = fmin(h, 48);
	if (!AS(self)->theme || b <= 0)
		return 0;
	m = AM(AS(self)->theme, AS(self)->top);
	a = b - m.t - m.b;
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
	size_t i, n;
	MSUPER(void, self, objc_getClass("NSView"), cmd);
	if (!s->theme || h <= 0)
		return;
	m = AM(s->theme, s->top);
	w = MAXW(h, m);
	ls = launcher_space(self);
	IF(s->tcnt, w = fmin(w, fmax(0, b.size.width - ls) / (double)s->tcnt));
	sc = mak4_backing_scale(self, s->rsc);
	IF(sc != 1 && sc != 2, sc = 2);
	box = icon_box(w, h, w, m);
	isz = task_icon_size(box);
	for (i = 0, n = mak4_count(s->items); i < n; i++) {
		id it = mak4_at(s->items, i), btn = btn_for_item(s, it);
		int l = ISF(it);
		sw = l ? ls - 4 : w, off = l ? (sw - w) / 2 : 0;
		if (btn) {
			struct btn_data *bs = BS(btn);
			unsigned st = l ? UINT_MAX :
			              bs->active ?
			                  2 :
			                  mak4_flag(mak4_get(it, "running"));
			struct fkey fk = { s->trev, st, s->top, 1, sw, h, sc };
			/* Native icons paint about four fifths of the Dock
			 * canvas. */
			double side = l ? isz :
			                  fmin(round(isz * 1.25),
			                       floor(fmin(sw, h)));
			CGRect nr = CGRectMake(
				(sw - side) / 2,
				fmin(h - side,
				     fmax(0, CGRectGetMidY(box) - side / 2)),
				side, side);
			CGRect nb = CGRectOffset(box, off, 0);
			mak4_set_frame_if(btn, CGRectMake(x, 0, sw, h));
			if (!bs->fk.ok || memcmp(&bs->fk, &fk, sizeof(fk))) {
				RIMG(&bs->fcg[0]);
				RIMG(&bs->fcg[1]);
				if (!l) {
					bs->fcg[0] =
						art_image(s->theme, s->top, st,
						          0, sw, h, sc);
					if (bs->hover)
						bs->fcg[1] = art_image(
							s->theme, s->top, st,
							1, sw, h, sc);
				}
				bs->fk = fk;
				MV1(btn, "setNeedsDisplay:", BOOL, YES);
			}
			if (!CGRectEqualToRect(bs->ibox, nb) ||
			    !CGRectEqualToRect(bs->irect, nr)) {
				bs->ibox = nb;
				bs->irect = nr;
				DROP(bs, 1);
				MV1(btn, "setNeedsDisplay:", BOOL, YES);
			}
			IF(bs->sc != sc,
			   (bs->sc = sc, DROP(bs, 0),
			    MV1(btn, "setNeedsDisplay:", BOOL, YES)));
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
	  IF(err && o && AS(o)->failed, AS(o)->failed(err));
	  mak4_rel(o);
	};
	if ((void)cmd,
	    !ident || MSG1(id, s->btns, "objectForKey:", id, ident) != btn ||
	            !s->model)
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
app_update_layer(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static void
app_view_did_change_backing_properties(id self, SEL cmd)
{
	MSUPER(void, self, objc_getClass("NSView"), cmd);
	MV1(self, "setNeedsLayout:", BOOL, YES);
}

static void
app_start(id self, SEL cmd)
{
	struct app_data *s = AS(self);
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

	(void)cmd;
	IF(!s->sub && s->model,
	   mak4_assign(&s->sub, MSG1(id, s->model, "subscribe:",
	                             void (^)(id, size_t), sub)));
}

static void
app_stop(id self, SEL cmd)
{
	struct app_data *s = AS(self);

	(void)cmd;
	IF(s->sub, (IF(s->model, MV1(s->model, "unsubscribe:", id, s->sub)),
	            mak4_assign(&s->sub, 0)));
}

static void
app_dealloc(id self, SEL cmd)
{
	struct app_data *s = AS(self);
	id vals = s->btns ? MID(s->btns, "allValues") : 0;
	id *p[9] = { &s->model, &s->btns, &s->tbtns, &s->adir, &s->cfile,
	             &s->items, &s->apid, &s->ficon, &s->fdir };
	size_t i, n = mak4_count(vals);

	art_close(s->theme);
	s->theme = 0;
	app_stop(self, sel_registerName("stop"));
	for (i = 0; i < n; i++)
		btn_detach(mak4_at(vals, i));
	for (i = 0; i < 9; i++)
		mak4_assign(p[i], 0);
	mak4_assign_block(&s->failed, 0);
	mak4_assign_block(&s->pop_open, 0);
	mak4_assign_block(&s->pop_prepare, 0);
	IF(s->weak, (mak4_rel((id)s->weak), s->weak = 0));
	MSUPER(void, self, objc_getClass("NSView"), cmd);
}
static Class
init_app_class(void)
{
	static const struct mak4_method_desc m[] = {
		{ "initWithAssets:model:", (IMP)app_init, "@@:@@" },
		{ "isOpaque", (IMP)app_is_opaque, "B@:" },
		{ "wantsUpdateLayer", (IMP)app_wants_update_layer, "B@:" },
		{ "dealloc", (IMP)app_dealloc, "v@:" },
		{ "updateLayer", (IMP)app_update_layer, "v@:" },
		{ "viewDidChangeBackingProperties",
		  (IMP)app_view_did_change_backing_properties, "v@:" },
		{ "start", (IMP)app_start, "v@:" },
		{ "stop", (IMP)app_stop, "v@:" },
		{ "accessibilityChildren", (IMP)app_task_buttons, "@@:" },
		{ "taskButtons", (IMP)app_task_buttons, "@@:" },
		{ "assetsDirectory", (IMP)app_assets_directory, "@@:" },
		{ "items", (IMP)app_items, "@@:" },
		{ "setAssetsDirectory:", (IMP)app_set_assets_directory,
		  "v@:@" },
		{ "setActivePID:", (IMP)app_set_active_pid, "v@:@" },
		{ "setFinderIcon:", (IMP)app_set_finder_icon, "v@:@" },
		{ "setFinderIconDirectory:",
		  (IMP)app_set_finder_icon_directory, "v@:@" },
		{ "setColorsFile:", (IMP)app_set_colors_file, "v@:@" },
		{ "setActivationFailed:", (IMP)app_set_activation_failed,
		  "v@:@?" },
		{ "setPopupOpen:", (IMP)app_set_popup_open, "v@:@?" },
		{ "setPopupPrepare:", (IMP)app_set_popup_prepare, "v@:@?" },
		{ "setItems:", (IMP)app_set_items, "v@:@" },
		{ "renderingScale", (IMP)app_rendering_scale, "d@:" },
		{ "minimumContentWidth", (IMP)app_minimum_content_width,
		  "d@:" },
		{ "setRenderingScale:", (IMP)app_set_rendering_scale, "v@:d" },
		{ "setLauncherInset:", (IMP)app_set_launcher_inset, "v@:d" },
		{ "setTopEdge:", (IMP)app_set_top, "v@:B" },
		{ "intrinsicContentSize", (IMP)app_intrinsic, NULL },
		{ "setFrameSize:", (IMP)app_set_fsize, NULL },
		{ "layout", (IMP)app_layout, NULL },
		{ "openTask:", (IMP)app_open_task, "v@:@" }
	};
	if (!app_cls)
		app_cls = mak4_define_class("NSView", "MAK4TaskApplet",
		                            sizeof(struct app_data), m,
		                            sizeof(m) / sizeof(*m), &app_off);
	return app_cls;
}

Class
mak4_task_applet_class(void)
{
	return init_app_class();
}
