#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "task-geometry.h"
#include "task-badge.h"
#include "../text-line.h"

static CGPathRef pill(struct mak4_task_rect r, double inset) {
	CGRect rect = CGRectInset(CGRectMake(r.x, r.y, r.width, r.height), inset, inset);
	double rad = fmin(rect.size.width, rect.size.height) / 2;
	return CGPathCreateWithRoundedRect(rect, rad, rad, NULL);
}

struct mak4_badge_colors mak4_badge_colors(const char *path) {
	struct mak4_badge_colors c = {
		{0, 0, 0}, {61 / 255., 174 / 255., 233 / 255.}, {230 / 255., 231 / 255., 232 / 255.}
	};
	FILE *f;
	char line[128], key[32];
	int r, g, b;
	if (!path || !(f = fopen(path, "r"))) return c;
	while (fgets(line, sizeof(line), f)) {
		double *t;
		if (sscanf(line, "%31[a-z]=%d,%d,%d", key, &r, &g, &b) != 4) continue;
		t = !strcmp(key, "text") ? c.text : !strcmp(key, "background") ? c.background : !strcmp(key, "highlight") ? c.highlight : NULL;
		if (t) { t[0] = r / 255.; t[1] = g / 255.; t[2] = b / 255.; }
	}
	fclose(f);
	return c;
}

void mak4_badge_clear(struct mak4_badge_layout *b) {
	if (b->line) CFRelease(b->line);
	if (b->mask) CGPathRelease(b->mask);
	if (b->outer) CGPathRelease(b->outer);
	if (b->border) CGPathRelease(b->border);
	memset(b, 0, sizeof(*b));
}

static CTLineRef line(CFStringRef text, CTFontRef family, double pixel, const double rgb[3], struct mak4_badge_layout *b) {
	CGColorRef color = CGColorCreateSRGB(rgb[0], rgb[1], rgb[2], 1);
	CTLineRef res;
	CGFloat above, below;
	if (!color) return NULL;
	res = mak4_text_line(text, family, color, pixel);
	CGColorRelease(color);
	if (res) { b->width = CTLineGetTypographicBounds(res, &above, &below, NULL); b->ascent = above; b->descent = below; }
	return res;
}

int mak4_badge_prepare(struct mak4_badge_layout *badge, CFStringRef text,
    struct mak4_task_rect box, struct mak4_task_icon icon, CTFontRef family,
    const struct mak4_badge_colors *colors) {
	struct mak4_badge_layout next = {0};
	double height = mak4_task_badge_height(icon), band, pixel;

	if (!text || !CFStringGetLength(text) || !mak4_task_badge_visible(box) || height <= 0) {
		mak4_badge_clear(badge); return 1;
	}
	band = fmin(36, round(height));
	if (!(next.line = line(text, family, 100, colors->text, &next))) return 0;
	if (next.ascent + next.descent <= 0) { CFRelease(next.line); mak4_badge_clear(badge); return 1; }
	pixel = fmax(5, 100 * band / (next.ascent + next.descent));
	CFRelease(next.line);
	if (!(next.line = line(text, family, pixel, colors->text, &next))) return 0;
	next.geometry = mak4_task_badge_geometry(box, height, mak4_task_badge_width(height, next.width));
	next.mask = pill(next.geometry.mask, 0);
	next.outer = pill(next.geometry.badge, 0);
	next.border = pill(next.geometry.badge, 0.5);
	if (!next.mask || !next.outer || !next.border) { mak4_badge_clear(&next); return 0; }
	mak4_badge_clear(badge);
	*badge = next;
	return 1;
}

void mak4_badge_cut(CGContextRef ctx, const struct mak4_badge_layout *b) {
	if (!b->line) return;
	CGContextSaveGState(ctx);
	CGContextSetBlendMode(ctx, kCGBlendModeDestinationOut);
	CGContextAddPath(ctx, b->mask);
	CGContextSetGrayFillColor(ctx, 0, 1);
	CGContextFillPath(ctx);
	CGContextRestoreGState(ctx);
}

void mak4_badge_draw(CGContextRef ctx, const struct mak4_badge_layout *b, const struct mak4_badge_colors *c) {
	struct mak4_task_rect r = b->geometry.badge;
	double baseline;
	if (!b->line) return;
	CGContextSaveGState(ctx);
	CGContextAddPath(ctx, b->outer);
	CGContextSetRGBFillColor(ctx, c->background[0], c->background[1], c->background[2], 1);
	CGContextFillPath(ctx);
	CGContextAddPath(ctx, b->outer);
	CGContextSetRGBFillColor(ctx, c->highlight[0], c->highlight[1], c->highlight[2], 0.3);
	CGContextFillPath(ctx);
	CGContextAddPath(ctx, b->border);
	CGContextSetRGBStrokeColor(ctx, c->highlight[0], c->highlight[1], c->highlight[2], 1);
	CGContextSetLineWidth(ctx, 1);
	CGContextStrokePath(ctx);
	baseline = r.y + (r.height - (b->ascent + b->descent)) / 2 + b->ascent;
	CGContextTranslateCTM(ctx, r.x + (r.width - b->width) / 2, baseline);
	CGContextScaleCTM(ctx, 1, -1);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 0, 0);
	CTLineDraw(b->line, ctx);
	CGContextRestoreGState(ctx);
}
