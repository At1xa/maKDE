#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "task-geometry.h"
#include "task-badge.h"

static CGPathRef pill(struct mak4_task_rect rect, double inset);

/* Kirigami Window and Selection colors, with Oxygen's defaults. */
struct mak4_badge_colors
mak4_badge_colors(const char *path)
{
	struct mak4_badge_colors colors = {
		{0, 0, 0}, {61 / 255., 174 / 255., 233 / 255.},
		{230 / 255., 231 / 255., 232 / 255.}
	};
	FILE *file;
	char line[128], key[32];
	int r, g, b;
	double *target;

	if (!path || !(file = fopen(path, "r")))
		return colors;
	while (fgets(line, sizeof(line), file)) {
		if (sscanf(line, "%31[a-z]=%d,%d,%d", key, &r, &g, &b) != 4)
			continue;
		target = !strcmp(key, "text") ? colors.text :
		    !strcmp(key, "background") ? colors.background :
		    !strcmp(key, "highlight") ? colors.highlight : NULL;
		if (target) {
			target[0] = r / 255.;
			target[1] = g / 255.;
			target[2] = b / 255.;
		}
	}
	fclose(file);
	return colors;
}

void
mak4_badge_clear(struct mak4_badge_layout *badge)
{
	if (badge->line)
		CFRelease(badge->line);
	if (badge->mask)
		CGPathRelease(badge->mask);
	if (badge->outer)
		CGPathRelease(badge->outer);
	if (badge->border)
		CGPathRelease(badge->border);
	memset(badge, 0, sizeof(*badge));
}

static CTLineRef
line(CFStringRef text, CTFontRef family, double pixel, const double rgb[3],
    struct mak4_badge_layout *badge)
{
	const void *keys[] = {kCTFontAttributeName,
	    kCTForegroundColorAttributeName};
	const void *values[2];
	CTFontRef face;
	CGColorRef color;
	CFDictionaryRef attributes = NULL;
	CFAttributedStringRef string = NULL;
	CTLineRef result = NULL;
	CGFloat above, below;

	face = family ? CTFontCreateCopyWithAttributes(family, pixel, NULL,
	    NULL) : CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, pixel,
	    NULL);
	color = CGColorCreateSRGB(rgb[0], rgb[1], rgb[2], 1);
	if (!face || !color)
		goto done;
	values[0] = face;
	values[1] = color;
	attributes = CFDictionaryCreate(NULL, keys, values, 2,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (attributes)
		string = CFAttributedStringCreate(NULL, text, attributes);
	if (string)
		result = CTLineCreateWithAttributedString(string);
	if (result) {
		badge->width = CTLineGetTypographicBounds(result, &above,
		    &below, NULL);
		badge->ascent = above;
		badge->descent = below;
	}
done:
	if (string)
		CFRelease(string);
	if (attributes)
		CFRelease(attributes);
	if (color)
		CGColorRelease(color);
	if (face)
		CFRelease(face);
	return result;
}

/* Badge.qml VerticalFit: fit to two grid units, minimum pixel size 5. */
int
mak4_badge_prepare(struct mak4_badge_layout *badge, CFStringRef text,
    struct mak4_task_rect box, struct mak4_task_icon icon, CTFontRef family,
    const struct mak4_badge_colors *colors)
{
	struct mak4_badge_layout next = {0};
	double height, band, pixel;

	height = mak4_task_badge_height(icon);
	if (!text || !mak4_task_badge_visible(box) || height <= 0) {
		mak4_badge_clear(badge);
		return 1;
	}
	band = fmin(36, round(height));
	next.line = line(text, family, 100, colors->text, &next);
	if (!next.line)
		return 0;
	pixel = fmax(5, 100 * band / (next.ascent + next.descent));
	CFRelease(next.line);
	next.line = line(text, family, pixel, colors->text, &next);
	if (!next.line)
		return 0;
	next.geometry = mak4_task_badge_geometry(box, height,
	    mak4_task_badge_width(height, next.width));
	next.mask = pill(next.geometry.mask, 0);
	next.outer = pill(next.geometry.badge, 0);
	next.border = pill(next.geometry.badge, 0.5);
	if (!next.mask || !next.outer || !next.border) {
		mak4_badge_clear(&next);
		return 0;
	}
	mak4_badge_clear(badge);
	*badge = next;
	return 1;
}

static CGPathRef
pill(struct mak4_task_rect r, double inset)
{
	CGRect rect = CGRectInset(CGRectMake(r.x, r.y, r.width, r.height),
	    inset, inset);
	double radius = fmin(rect.size.width, rect.size.height) / 2;

	return CGPathCreateWithRoundedRect(rect, radius, radius, NULL);
}

/* BadgeEffect cuts only the icon's transparency layer under the grown mask. */
void
mak4_badge_cut(CGContextRef context, const struct mak4_badge_layout *badge)
{
	if (!badge->line)
		return;
	CGContextSaveGState(context);
	CGContextSetBlendMode(context, kCGBlendModeDestinationOut);
	CGContextAddPath(context, badge->mask);
	CGContextSetGrayFillColor(context, 0, 1);
	CGContextFillPath(context);
	CGContextRestoreGState(context);
}

void
mak4_badge_draw(CGContextRef context, const struct mak4_badge_layout *badge,
    const struct mak4_badge_colors *colors)
{
	struct mak4_task_rect r = badge->geometry.badge;
	double baseline;

	if (!badge->line)
		return;
	CGContextSaveGState(context);
	CGContextAddPath(context, badge->outer);
	CGContextSetRGBFillColor(context, colors->background[0],
	    colors->background[1], colors->background[2], 1);
	CGContextFillPath(context);
	CGContextAddPath(context, badge->outer);
	CGContextSetRGBFillColor(context, colors->highlight[0],
	    colors->highlight[1], colors->highlight[2], 0.3);
	CGContextFillPath(context);
	CGContextAddPath(context, badge->border);
	CGContextSetRGBStrokeColor(context, colors->highlight[0],
	    colors->highlight[1], colors->highlight[2], 1);
	CGContextSetLineWidth(context, 1);
	CGContextStrokePath(context);
	/* The task context grows down; flip glyphs about their baseline. */
	baseline = r.y + (r.height - (badge->ascent + badge->descent)) / 2 +
	    badge->ascent;
	CGContextTranslateCTM(context, r.x + (r.width - badge->width) / 2,
	    baseline);
	CGContextScaleCTM(context, 1, -1);
	CGContextSetTextMatrix(context, CGAffineTransformIdentity);
	CGContextSetTextPosition(context, 0, 0);
	CTLineDraw(badge->line, context);
	CGContextRestoreGState(context);
}
