#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <string.h>

#include "../objc.h"
#include "popup-anchor.h"
#include "popup-place.h"

CGRect NSRectFromString(id);

struct mkd_popup_anchor
mkd_popup_slot(CGRect slot, CGRect screen, double edge, double spacing)
{
	int top = CGRectGetMidY(slot) >= CGRectGetMidY(screen);

	if (!isfinite(edge))
		edge = top ? CGRectGetMinY(slot) : CGRectGetMaxY(slot);
	return (struct mkd_popup_anchor){ slot, screen,
	                                   edge, popup_spacing_clamp(spacing),
	                                   top,  MKD_POPUP_ALIGN_LEFT };
}

int
mkd_popup_view_anchor(id view, double edge, double spacing,
                       struct mkd_popup_anchor *out)
{
	id win = MID(view, "window"), screen;
	CGRect slot;

	if (!win || !out)
		return 0;
	slot = MSG2(CGRect, view, "convertRect:toView:", CGRect,
	            mkd_bounds(view), id, nil);
	slot = MSG1(CGRect, win, "convertRectToScreen:", CGRect, slot);
	if (CGRectIsEmpty(slot))
		return 0;
	if (!(screen = mkd_screen_for_rect(slot)) &&
	    !(screen = MID(win, "screen")))
		return 0;
	*out = mkd_popup_slot(slot, mkd_frame(screen), edge, spacing);
	return 1;
}

CGPoint
mkd_popup_place(const struct mkd_popup_anchor *a, CGSize sz,
                 struct PopupMargin m)
{
	double w, x, y, ed, sp, mn_x, mx_x, mn_y, mx_y;

	if (!a)
		return CGPointZero;
	sp = popup_spacing_clamp(a->spacing);
	ed = isfinite(a->edge) ? a->edge :
	                         (a->top ? CGRectGetMinY(a->slot) :
	                                   CGRectGetMaxY(a->slot));
	w = fmax(0.0, sz.width - m.left - m.right);
	x = a->align == MKD_POPUP_ALIGN_CENTER ?
	            round(CGRectGetMidX(a->slot) - w / 2.0) :
	            round(CGRectGetMinX(a->slot));
	y = popup_edge_top(ed, a->top, sz.height, a->top ? m.top : m.bottom,
	                   sp);
	if (!CGRectIsEmpty(a->screen)) {
		mn_x = CGRectGetMinX(a->screen) + sp;
		mx_x = CGRectGetMaxX(a->screen) - sp - w;
		x = mx_x < mn_x ? mn_x : fmax(mn_x, fmin(x, mx_x));
		mn_y = CGRectGetMinY(a->screen) + sp + sz.height - m.bottom;
		mx_y = CGRectGetMaxY(a->screen) - sp + m.top;
		y = mx_y < mn_y ? mx_y : fmin(mx_y, fmax(y, mn_y));
	}
	return CGPointMake(x - m.left, y);
}

CGPoint
popup_place(CGRect sl, double edge, CGRect scr, CGSize sz,
            struct PopupMargin m, double sp)
{
	struct mkd_popup_anchor a = mkd_popup_slot(sl, scr, edge, sp);

	/* Passive system banners remain centered on their source. */
	a.align = MKD_POPUP_ALIGN_CENTER;
	return mkd_popup_place(&a, sz, m);
}

void
mkd_popup_layout_decode(id d, struct mkd_popup_layout *out)
{
	id r, p, sp;

	*out = (struct mkd_popup_layout){ CGRectNull, NAN, 0.0, 0 };
	if (!d)
		return;
	r = mkd_get(d, "frame");
	p = mkd_get(d, "popup");
	sp = mkd_get(d, "popupSpacing");
	if (mkd_kind(r, "NSString")) {
		out->frame = NSRectFromString(r);
		out->has_frame = 1;
	}
	if (mkd_kind(p, "NSNumber"))
		out->edge = mkd_double(p);
	if (mkd_kind(sp, "NSNumber"))
		out->spacing = popup_spacing_clamp(mkd_double(sp));
}

struct PopupMargin
mkd_popup_content(id win, int *rdy)
{
	id rt, ss, v;
	CGRect b, c = CGRectZero, f;
	CGFloat a, best = 0;
	unsigned long i, n;
	int fl;

	if (!win) {
		*rdy = 0;
		return (struct PopupMargin){ 0, 0, 0, 0 };
	}
	MV(win, "layoutIfNeeded");
	rt = MID(win, "contentView");
	MV(rt, "layoutSubtreeIfNeeded");
	ss = MID(rt, "subviews");
	n = mkd_count(ss);
	b = mkd_bounds(rt);
	*rdy = 1;
	for (i = 0; i < n; i++) {
		v = mkd_at(ss, i);
		f = mkd_frame(v);
		if (MB(v, "isHidden") || MD(v, "alphaValue") <= 0 ||
		    mkd_empty_rect(f) || CGRectEqualToRect(f, b))
			continue;
		if (!CGRectContainsRect(b, f)) {
			*rdy = 0;
		} else if ((a = f.size.width * f.size.height) > best) {
			c = f;
			best = a;
		}
	}
	if (mkd_empty_rect(c)) {
		c = b;
		*rdy = 0;
	}
	fl = MB(rt, "isFlipped");
	return (struct PopupMargin){
		fl ? CGRectGetMinY(c) : b.size.height - CGRectGetMaxY(c),
		CGRectGetMinX(c),
		fl ? b.size.height - CGRectGetMaxY(c) : CGRectGetMinY(c),
		b.size.width - CGRectGetMaxX(c)
	};
}
