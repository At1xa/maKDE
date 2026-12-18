#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <string.h>

#include "../text-line.h"
#include "clock-line.h"
#include "clock-renderer.h"
#include "presentation-cache.h"
#include "row-geometry.h"

typedef struct mkd_clock_renderer CR;
typedef struct mkd_row_slot RS;
typedef struct mkd_row_widths RW;

static inline void
cf_drop(const void **p)
{
	if (*p) {
		CFRelease(*p);
		*p = NULL;
	}
}

#define CF_DROP(p) cf_drop((const void **)(p))

static inline int
cf_same(CFTypeRef a, CFTypeRef b)
{
	return a == b || (a && b && CFEqual(a, b));
}

static void
clock_line_clear(struct mkd_clock_line *c)
{
	CF_DROP(&c->text);
	CF_DROP(&c->locale);
	CF_DROP(&c->font);
	CF_DROP(&c->color);
	CF_DROP(&c->line);
	memset(c, 0, sizeof(*c));
}

static void
dl(CGContextRef cx, CTLineRef l, double x, double y, double h, double a,
   double d)
{
	if (l) {
		CGContextSetTextPosition(cx, x,
		                         round(y + (h - a - d) / 2 + d));
		CTLineDraw(l, cx);
	}
}

static CTLineRef
line_prep(struct mkd_clock_line *c, CFStringRef t, CFLocaleRef loc,
          CTFontRef f, CGColorRef cl, double px, double band, double *w,
          double *asc, double *desc)
{
	struct mkd_clock_line nx = { 0 };
	CGFloat a, b;
	CGColorRef fg;

	if (w)
		*w = 0;
	if (asc)
		*asc = 0;
	if (desc)
		*desc = 0;
	if (!t || !loc || !isfinite(px) || px <= 0 || !isfinite(band) ||
	    band < 0)
		return NULL;
	if (!c->line || c->pixel != px || c->band != band ||
	    !cf_same(c->locale, loc) || !cf_same(c->text, t) ||
	    !cf_same(c->font, f) || !cf_same(c->color, cl)) {
		fg = cl ? CGColorRetain(cl) : CGColorCreateGenericGray(0, 1);
		nx.line = fg ? mkd_text_line(t, f, fg, px) : NULL;
		if (!nx.line) {
			CF_DROP(&fg);
			return NULL;
		}
		nx.width = CTLineGetTypographicBounds(nx.line, &a, &b, NULL);
		if (band > 0 && a + b > band) {
			CFRelease(nx.line);
			nx.line = mkd_text_line(t, f, fg, px * band / (a + b));
			if (!nx.line) {
				CF_DROP(&fg);
				return NULL;
			}
			nx.width = CTLineGetTypographicBounds(nx.line, &a, &b,
			                                      NULL);
		}
		CF_DROP(&fg);
		nx.ascent = a;
		nx.descent = b;
		nx.text = CFRetain(t);
		nx.locale = CFRetain(loc);
		nx.pixel = px;
		nx.band = band;
		nx.font = f ? (CTFontRef)CFRetain(f) : NULL;
		nx.color = cl ? CGColorRetain(cl) : NULL;
		clock_line_clear(c);
		*c = nx;
	}
	if (w)
		*w = c->width;
	if (asc)
		*asc = c->ascent;
	if (desc)
		*desc = c->descent;
	return (CTLineRef)CFRetain(c->line);
}

void
mkd_clock_formats_clear(struct mkd_clock_formats *f)
{
	CF_DROP(&f->formatters[0]);
	CF_DROP(&f->formatters[1]);
	CF_DROP(&f->locale);
	CF_DROP(&f->timezone);
}

static CFStringRef
fmt_time(struct mkd_clock_formats *f, CFAbsoluteTime w, int d, CFLocaleRef loc,
         CFTimeZoneRef tz)
{
	CFDateFormatterRef *fmt = &f->formatters[d != 0];

	if (!f->locale || !f->timezone || !CFEqual(f->locale, loc) ||
	    !CFEqual(f->timezone, tz)) {
		mkd_clock_formats_clear(f);
		f->locale = loc ? (void *)CFRetain(loc) : NULL;
		f->timezone = tz ? (void *)CFRetain(tz) : NULL;
	}
	if (!*fmt) {
		*fmt = CFDateFormatterCreate(NULL, loc, d ? 1 : 0, d ? 0 : 1);
		if (!*fmt)
			return NULL;
		CFDateFormatterSetProperty(*fmt, kCFDateFormatterTimeZone, tz);
	}
	return CFDateFormatterCreateStringWithAbsoluteTime(NULL, *fmt, w);
}

void
mkd_clock_init(CR *c)
{
	memset(c, 0, sizeof(*c));
	c->smallFont = 11;
	c->defaultFont = 13;
	c->lastMinute = -1;
}

void
mkd_clock_set_font(CR *c, CTFontRef f)
{
	if (f)
		CFRetain(f);
	CF_DROP(&c->font);
	c->font = f;
}

void
mkd_clock_set_foreground(CR *c, CGColorRef cl)
{
	if (cl)
		CGColorRetain(cl);
	CF_DROP(&c->foreground);
	c->foreground = cl;
}

static void
clrt(CR *c)
{
	CF_DROP(&c->time);
	CF_DROP(&c->date);
	CF_DROP(&c->timeText);
	CF_DROP(&c->dateText);
	c->timeWidth = c->dateWidth = c->spaceAdvance = c->separator = 0;
	c->timeHeight = c->dateHeight = 0;
	c->timeAscent = c->timeDescent = c->dateAscent = c->dateDescent = 0;
	c->content = CGSizeZero;
}

void
mkd_clock_destroy(CR *c)
{
	unsigned i;

	clrt(c);
	for (i = 0; i < 3; i++)
		clock_line_clear(&c->lines[i]);
	mkd_clock_formats_clear(&c->formats);
	mkd_clock_set_font(c, NULL);
	mkd_clock_set_foreground(c, NULL);
}

void
mkd_clock_build(CR *c, double ut)
{
	CFAbsoluteTime now;
	CFLocaleRef loc;
	CFTimeZoneRef tz;
	CTLineRef sp;
	double cw, ch, sep = 0;
	unsigned i;

	clrt(c);
	if (!c->enabled || !isfinite(c->contentHeight) ||
	    c->contentHeight <= 0) {
		for (i = 0; i < 3; i++)
			clock_line_clear(&c->lines[i]);
		mkd_clock_formats_clear(&c->formats);
		return;
	}
	now = isfinite(ut) ? ut - kCFAbsoluteTimeIntervalSince1970 :
	                     CFAbsoluteTimeGetCurrent();
	loc = CFLocaleCopyCurrent();
	tz = CFTimeZoneCopyDefault();
	if (!loc || !tz) {
		CF_DROP(&tz);
		CF_DROP(&loc);
		return;
	}
	c->timeText = fmt_time(&c->formats, now, 0, loc, tz);
	c->dateText = fmt_time(&c->formats, now, 1, loc, tz);
	CFRelease(tz);
	c->oneLine = c->contentHeight <= 2 * c->smallFont;
	if (c->oneLine)
		ch = c->timeHeight = c->dateHeight =
			fmin(c->contentHeight, 1024);
	else {
		c->timeHeight =
			fmin(c->contentHeight * 0.56, 3 * c->defaultFont);
		c->dateHeight = 0.8 * c->timeHeight;
		ch = c->timeHeight + c->dateHeight;
	}
	c->time = line_prep(&c->lines[0], c->timeText, loc, c->font,
	                    c->foreground, c->timeHeight,
	                    c->oneLine ? c->timeHeight : 0, &c->timeWidth,
	                    &c->timeAscent, &c->timeDescent);
	c->date = line_prep(&c->lines[1], c->dateText, loc, c->font,
	                    c->foreground, c->dateHeight,
	                    c->oneLine ? c->dateHeight : 0, &c->dateWidth,
	                    &c->dateAscent, &c->dateDescent);
	if (c->oneLine &&
	    (sp = line_prep(&c->lines[2], CFSTR(" "), loc, c->font,
	                    c->foreground, c->dateHeight, 0, &c->spaceAdvance,
	                    0, 0)))
		CFRelease(sp);
	CFRelease(loc);
	cw = c->oneLine ? (sep = c->timeHeight / 16,
	                   c->timeWidth + c->dateWidth + 2 * c->spaceAdvance +
	                           sep) :
	                  fmax(c->timeWidth, c->dateWidth) + 8;
	c->content = CGSizeMake(ceil(cw), ceil(ch));
	c->separator = sep;
	c->lastMinute = floor((now + kCFAbsoluteTimeIntervalSince1970) / 60);
}

CGRect
mkd_clock_content_frame(const CR *c, CGRect b, double e)
{
	return CGRectMake(b.size.width - e - c->content.width,
	                  c->contentBottom, c->content.width,
	                  c->contentHeight);
}
void
mkd_clock_draw(const CR *c, CGContextRef cx, CGRect b, CGRect dirty,
                double end)
{
	CGAffineTransform text;
	CGRect blk;
	CGPathRef p;
	double w = c->content.width, y = c->contentBottom,
	       h = c->content.height, sw, sh, sr, ox;
	if (!c->enabled || (!c->time && !c->date) || w <= 0)
		return;
	blk = mkd_clock_content_frame(c, b, end);
	blk.size.height = h;
	if (!CGRectIntersectsRect(blk, dirty))
		return;
	ox = blk.origin.x;
	text = CGContextGetTextMatrix(cx);
	CGContextSaveGState(cx);
	CGContextSetAlpha(cx, 1);
	CGContextSetTextMatrix(cx, CGAffineTransformIdentity);
	CGContextClipToRect(cx, CGRectMake(ox, y, w, c->contentHeight));
	if (!c->oneLine) {
		dl(cx, c->time, ox + round((w - c->timeWidth) / 2),
		   y + c->dateHeight, c->timeHeight, c->timeAscent,
		   c->timeDescent);
		dl(cx, c->date, ox + round((w - c->dateWidth) / 2), y,
		   c->dateHeight, c->dateAscent, c->dateDescent);
	} else {
		dl(cx, c->date, ox, y, h, c->dateAscent, c->dateDescent);
		if (c->date && c->separator > 0) {
			sw = c->timeHeight / 16;
			sh = c->timeHeight * 0.8;
			sr = sw / 2;
			c->foreground ? CGContextSetFillColorWithColor(
						cx, c->foreground) :
					CGContextSetGrayFillColor(cx, 0, 1);
			p = CGPathCreateWithRoundedRect(
				CGRectMake(ox + c->dateWidth +
				                   c->spaceAdvance + sr,
				           y + (h - sh) / 2, sw, sh),
				sr, sr, 0);
			CGContextAddPath(cx, p);
			CGContextFillPath(cx);
			CGPathRelease(p);
		}
		dl(cx, c->time, ox + w - c->timeWidth, y, h, c->timeAscent,
		   c->timeDescent);
	}
	CGContextRestoreGState(cx);
	CGContextSetTextMatrix(cx, text);
}

void
mkd_panel_clock_label_clear(struct mkd_clock_label *c)
{
	CF_DROP(&c->date);
	CF_DROP(&c->time);
	CF_DROP(&c->label);
	memset(c, 0, sizeof(*c));
}

id
mkd_panel_clock_label(struct mkd_clock_label *c, CFStringRef d, CFStringRef t)
{
	static SEL ar_sel;
	CFStringRef l;

	if (!d)
		d = CFSTR("");
	if (!t)
		t = CFSTR("");
	if (!c->label || !CFEqual(c->date, d) || !CFEqual(c->time, t)) {
		l = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@ %@"), d, t);
		if (!l)
			return nil;
		CFRetain(d);
		CFRetain(t);
		mkd_panel_clock_label_clear(c);
		c->date = d;
		c->time = t;
		c->label = l;
	}
	if (!ar_sel)
		ar_sel = sel_registerName("autorelease");
	return ((id (*)(id, SEL))objc_msgSend)((id)CFRetain(c->label), ar_sel);
}

struct mkd_row_layout
mkd_row_layout(double w, RW q)
{
	struct mkd_row_layout r = { 0 };
	double v[4] = { q.menu, q.tasks, q.status, q.clock };
	double l = 0, rt = w, s = 0;
	unsigned i, n = 0;

	if (!isfinite(w) || w < 0)
		return r;
	for (i = 0; i < 4; i++) {
		if (!isfinite(v[i]) || v[i] < 0)
			return r;
		if (v[i] > 0) {
			++n;
			s += v[i];
		}
	}
	r.required = s + (n ? n - 1 : 0) * 4;
	if (r.required > w)
		return r;
	r.fits = 1;
	if (q.tasks > 0) {
		r.tasks = (RS){ l, q.tasks };
		l += q.tasks + 4;
	}
	if (q.menu > 0)
		r.menu = (RS){ l, q.menu };
	if (q.clock > 0) {
		rt -= q.clock;
		r.clock = (RS){ rt, q.clock };
		rt -= 4;
	}
	if (q.status > 0)
		r.status = (RS){ rt - q.status, q.status };
	return r;
}

const struct mkd_row_cache *
mkd_row_get(struct mkd_row_cache *c, double av, RW q, double mt)
{
	struct mkd_row_layout l;
	RW fx;
	double rm;

	if (!c)
		return NULL;
	if (c->valid && c->available == av && c->minimum_tasks == mt &&
	    !memcmp(&c->requested, &q, sizeof(q)))
		return c;
	c->requested = q;
	c->available = av;
	c->minimum_tasks = mt;
	l = mkd_row_layout(av, q);
	c->required = isfinite(av) && av >= 0 ?
	                      l.required :
	                      mkd_row_layout(1e9, q).required;
	if (!l.fits && q.tasks > 0) {
		fx = q;
		fx.tasks = 0;
		rm = av - mkd_row_layout(1e9, fx).required -
		     (fx.menu > 0 || fx.status > 0 || fx.clock > 0 ? 4 : 0);
		if (rm > 0 && rm >= mt) {
			q.tasks = fmin(q.tasks, rm);
			l = mkd_row_layout(av, q);
		}
	}
	c->layout = l;
	c->valid = 1;
	c->clock_fits = mkd_row_layout(av, (RW){ 0, 0, 0, q.clock }).fits;
	return c;
}
