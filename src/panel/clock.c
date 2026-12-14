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

typedef struct mak4_clock_renderer CR;
typedef struct mak4_row_slot RS;
typedef struct mak4_row_widths RW;
#define R(p) (*(p) ? (CFRelease(*(p)), *(p) = 0, 0) : 0)
#define EQ(a, b) ((a) == (b) || ((a) && (b) && CFEqual((a), (b))))
#define SET(p, v) ((p) ? (*(p) = (v), 0) : 0)
#define LCLR(c)                                                         \
        (R(&(c)->text), R(&(c)->locale), R(&(c)->font), R(&(c)->color), \
         R(&(c)->line), memset((c), 0, sizeof(*(c))))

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
line_prep(struct mak4_clock_line *c, CFStringRef t, CTFontRef f, CGColorRef cl,
          double px, double band, double *w, double *asc, double *desc)
{
	struct mak4_clock_line nx = { 0 };
	CGFloat a, b;
	CFLocaleRef loc;
	CGColorRef fg;
	SET(w, 0);
	SET(asc, 0);
	SET(desc, 0);
	if (!t || !isfinite(px) || px <= 0 || !isfinite(band) || band < 0 ||
	    !(loc = CFLocaleCopyCurrent()))
		return 0;
	if (!c->line || c->pixel != px || c->band != band ||
	    !EQ(c->locale, loc) || !EQ(c->text, t) || !EQ(c->font, f) ||
	    !EQ(c->color, cl)) {
		fg = cl ? CGColorRetain(cl) : CGColorCreateGenericGray(0, 1);
		if (!(nx.line = fg ? mak4_text_line(t, f, fg, px) : 0)) {
			R(&fg);
			CFRelease(loc);
			return (CTLineRef)0;
		}
		nx.width = CTLineGetTypographicBounds(nx.line, (&a), (&b), 0);
		if (band > 0 && a + b > band) {
			CFRelease(nx.line);
			if (!(nx.line = mak4_text_line(t, f, fg,
			                               px * band / (a + b)))) {
				R(&fg);
				CFRelease(loc);
				return (CTLineRef)0;
			}
			nx.width = CTLineGetTypographicBounds(nx.line, (&a),
			                                      (&b), 0);
		}
		R(&fg);
		nx.ascent = a;
		nx.descent = b;
		nx.text = CFRetain(t);
		nx.locale = CFRetain(loc);
		nx.pixel = px;
		nx.band = band;
		nx.font = f ? (CTFontRef)CFRetain(f) : 0;
		nx.color = cl ? CGColorRetain(cl) : 0, LCLR(c), *c = nx;
	}
	CFRelease(loc);
	SET(w, c->width);
	SET(asc, c->ascent);
	SET(desc, c->descent);
	return (CTLineRef)CFRetain(c->line);
}

void
mak4_clock_formats_clear(struct mak4_clock_formats *f)
{
	R(&f->formatters[0]);
	R(&f->formatters[1]);
	R(&f->locale);
	R(&f->timezone);
}
static CFStringRef
fmt_time(struct mak4_clock_formats *f, CFAbsoluteTime w, int d,
         CFLocaleRef loc, CFTimeZoneRef tz)
{
	CFDateFormatterRef *fmt = &f->formatters[d != 0];
	if (!f->locale || !f->timezone || !CFEqual(f->locale, loc) ||
	    !CFEqual(f->timezone, tz))
		mak4_clock_formats_clear(f),
			f->locale = loc ? (void *)CFRetain(loc) : 0,
			f->timezone = tz ? (void *)CFRetain(tz) : 0;
	if (!*fmt) {
		if (!(*fmt = CFDateFormatterCreate(0, loc, d ? 1 : 0,
		                                   d ? 0 : 1)))
			return 0;
		CFDateFormatterSetProperty(*fmt, kCFDateFormatterTimeZone, tz);
	}
	return CFDateFormatterCreateStringWithAbsoluteTime(0, *fmt, w);
}

void
mak4_clock_init(CR *c)
{
	memset(c, 0, sizeof(*c));
	c->smallFont = 11;
	c->defaultFont = 13;
	c->lastMinute = -1;
}

void
mak4_clock_set_font(CR *c, CTFontRef f)
{
	if (f)
		CFRetain(f);
	R(&c->font);
	c->font = f;
}

void
mak4_clock_set_foreground(CR *c, CGColorRef cl)
{
	if (cl)
		CGColorRetain(cl);
	R(&c->foreground);
	c->foreground = cl;
}

static void
clrt(CR *c)
{
	R(&c->time);
	R(&c->date);
	R(&c->timeText);
	R(&c->dateText);
	memset(&c->timeWidth, 0, 10 * sizeof(double));
	c->content = CGSizeZero;
}

void
mak4_clock_destroy(CR *c)
{
	unsigned i;
	for (clrt(c), i = 0; i < 3; i++)
		LCLR(&c->lines[i]);
	mak4_clock_formats_clear(&c->formats);
	mak4_clock_set_font(c, 0);
	mak4_clock_set_foreground(c, 0);
}
void
mak4_clock_build(CR *c, double ut)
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
			LCLR(&c->lines[i]);
		mak4_clock_formats_clear(&c->formats);
		return;
	}
	now = isfinite(ut) ? ut - kCFAbsoluteTimeIntervalSince1970 :
	                     CFAbsoluteTimeGetCurrent();
	loc = CFLocaleCopyCurrent();
	tz = CFTimeZoneCopyDefault();
	c->timeText = fmt_time(&c->formats, now, 0, loc, tz);
	c->dateText = fmt_time(&c->formats, now, 1, loc, tz);
	CFRelease(tz);
	CFRelease(loc);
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
	c->time = line_prep(&c->lines[0], c->timeText, c->font, c->foreground,
	                    c->timeHeight, c->oneLine ? c->timeHeight : 0,
	                    &c->timeWidth, &c->timeAscent, &c->timeDescent);
	c->date = line_prep(&c->lines[1], c->dateText, c->font, c->foreground,
	                    c->dateHeight, c->oneLine ? c->dateHeight : 0,
	                    &c->dateWidth, &c->dateAscent, &c->dateDescent);
	if (c->oneLine &&
	    (sp = line_prep(&c->lines[2], CFSTR(" "), c->font, c->foreground,
	                    c->dateHeight, 0, &c->spaceAdvance, 0, 0)))
		CFRelease(sp);
	cw = c->oneLine ? (sep = c->timeHeight / 16,
	                   c->timeWidth + c->dateWidth + 2 * c->spaceAdvance +
	                           sep) :
	                  fmax(c->timeWidth, c->dateWidth) + 8;
	c->content = CGSizeMake(ceil(cw), ceil(ch));
	c->separator = sep;
	c->lastMinute = floor((now + kCFAbsoluteTimeIntervalSince1970) / 60);
}

CGRect
mak4_clock_content_frame(const CR *c, CGRect b, double e)
{
	return CGRectMake(b.size.width - e - c->content.width,
	                  c->contentBottom, c->content.width,
	                  c->contentHeight);
}
void
mak4_clock_draw(const CR *c, CGContextRef cx, CGRect b, CGRect dirty,
                double end)
{
	CGAffineTransform text;
	CGRect blk;
	CGPathRef p;
	double w = c->content.width, y = c->contentBottom,
	       h = c->content.height, sw, sh, sr, ox;
	if (!c->enabled || (!c->time && !c->date) || w <= 0)
		return;
	blk = mak4_clock_content_frame(c, b, end);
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
mak4_panel_clock_label_clear(struct mak4_clock_label *c)
{
	R(&c->date);
	R(&c->time);
	R(&c->label);
	memset(c, 0, sizeof(*c));
}
id
mak4_panel_clock_label(struct mak4_clock_label *c, CFStringRef d,
                       CFStringRef t)
{
	CFStringRef l;
	d = d ? d : CFSTR(""), t = t ? t : CFSTR("");
	if (!c->label || !CFEqual(c->date, d) || !CFEqual(c->time, t)) {
		if (!(l = CFStringCreateWithFormat(0, 0, CFSTR("%@ %@"), d,
		                                   t)))
			return 0;
		CFRetain(d);
		CFRetain(t);
		mak4_panel_clock_label_clear(c);
		c->date = d;
		c->time = t;
		c->label = l;
	}
	return ((id (*)(id, SEL))objc_msgSend)(
		(id)CFRetain(c->label), sel_registerName("autorelease"));
}
struct mak4_row_layout
mak4_row_layout(double w, RW q)
{
	struct mak4_row_layout r = { 0 };
	double v[4] = { q.menu, q.tasks, q.status, q.clock }, l = 0, rt = w,
	       s = 0;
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
	if ((r.required = s + (n ? n - 1 : 0) * 4) > w)
		return r;
	r.fits = 1;
	if (q.tasks > 0)
		r.tasks = (RS){ l, q.tasks }, l += q.tasks + 4;
	if (q.menu > 0)
		r.menu = (RS){ l, q.menu };
	if (q.clock > 0)
		rt -= q.clock, r.clock = (RS){ rt, q.clock }, rt -= 4;
	if (q.status > 0)
		r.status = (RS){ rt - q.status, q.status };
	return r;
}
const struct mak4_row_cache *
mak4_row_get(struct mak4_row_cache *c, double av, RW q, double mt)
{
	struct mak4_row_layout l;
	RW fx;
	double rm;
	if (!c)
		return 0;
	if (c->valid && c->available == av && c->minimum_tasks == mt &&
	    !memcmp(&c->requested, &q, sizeof(q)))
		return c;
	c->requested = q;
	c->available = av;
	c->minimum_tasks = mt;
	l = mak4_row_layout(av, q);
	c->required = isfinite(av) && av >= 0 ?
	                      l.required :
	                      mak4_row_layout(1e9, q).required;
	if (!l.fits && q.tasks > 0) {
		fx = q;
		fx.tasks = 0;
		rm = av - mak4_row_layout(1e9, fx).required -
		     (fx.menu > 0 || fx.status > 0 || fx.clock > 0 ? 4 : 0);
		if (rm > 0 && rm >= mt) {
			q.tasks = fmin(q.tasks, rm);
			l = mak4_row_layout(av, q);
		}
	}
	c->layout = l;
	c->valid = 1;
	return c->clock_fits =
	               mak4_row_layout(av, (RW){ 0, 0, 0, q.clock }).fits,
	       c;
}
