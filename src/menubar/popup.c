#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "popup-anchor.h"
#include "popup-place.h"

struct BotPop {
	id menu;
	struct mkd_popup_anchor anc;
	CGFloat x;
	int active, anchored;
};

static struct mkd_hook bhk[3];
static struct BotPop botpop;
static unsigned botdepth;
static Ivar biv_impl, biv_par;

static id
mkitem(void)
{
	return MSG3(id, MC("NSMenuItem", "alloc"),
	            "initWithTitle:action:keyEquivalent:", id, STR(""), SEL,
	            NULL, id, STR(""));
}

static void
scnt(id m, long tot)
{
	id it;
	while (ML(m, "numberOfItems") < tot) {
		it = mkitem();
		MV1(m, "addItem:", id, it);
		CFRelease(it);
	}
	while (tot >= 0 && ML(m, "numberOfItems") > tot)
		MV1(m, "removeItemAtIndex:", long, ML(m, "numberOfItems") - 1);
}

static void
run_menu_delegate(id d, id m)
{
	long i, n;
	if (!d)
		return;
	if (mkd_responds(d, "menuNeedsUpdate:")) {
		MV1(d, "menuNeedsUpdate:", id, m);
		return;
	}
	if (!mkd_responds(d, "numberOfItemsInMenu:") ||
	    !mkd_responds(d, "menu:updateItem:atIndex:shouldCancel:"))
		return;
	n = MSG1(long, d, "numberOfItemsInMenu:", id, m);
	scnt(m, n);
	for (i = 0; i < n; i++)
		if (!MSG4(BOOL, d, "menu:updateItem:atIndex:shouldCancel:", id,
		          m, id, MSG1(id, m, "itemAtIndex:", long, i), long, i,
		          BOOL, NO))
			break;
}

CGFloat
mkd_popup_menu_top_padding(id m)
{
	if (ML(m, "numberOfItems") &&
	    MB(MSG1(id, m, "itemAtIndex:", long, 0), "isHidden"))
		return 0;
	return mkd_responds(m, "_hasPaddingOnEdge:") &&
	                       !MSG1(BOOL, m,
	                             "_hasPaddingOnEdge:", unsigned long, 3) ?
	               0 :
	               5;
}

void
mkd_popup_menu_prepare(id m)
{
	if (!m)
		return;
	run_menu_delegate(MID(m, "delegate"), m);
	MV(m, "update");
}

static id
screen_at(CGFloat x, CGFloat edge, id w)
{
	id scs = mkd_screens(), sc;
	unsigned long i, n = mkd_count(scs);
	CGPoint pt = CGPointMake(x, edge);
	for (i = 0; i < n; i++)
		if (CGRectContainsPoint(mkd_frame((sc = mkd_at(scs, i))), pt))
			return sc;
	return w && (sc = MID(w, "screen")) ? sc :
	                                      MC("NSScreen", "mainScreen");
}

CGPoint
mkd_popup_menu_location(id m, CGFloat x, CGFloat edge, int top)
{
	CGFloat pad = mkd_popup_menu_top_padding(m),
		y = popup_edge_top(edge, top,
		                   top ? 0 : MSG(CGSize, m, "size").height, 0,
		                   0) -
		    pad,
		my;
	id sc;
	if (!top && (sc = screen_at(x, edge, 0)) &&
	    y + pad > (my = CGRectGetMaxY(mkd_frame(sc))))
		y = my - pad;
	return CGPointMake(x, y);
}

static double
popup_avail_height(const struct mkd_popup_anchor *a)
{
	double sp = popup_spacing_clamp(a->spacing),
	       e0 = popup_edge_top(a->edge, a->top, 0.0, 0.0, sp);
	if (CGRectIsEmpty(a->screen))
		return -1.0;
	return a->top ? fmin(e0, CGRectGetMaxY(a->screen) - sp) -
	                        (CGRectGetMinY(a->screen) + sp) :
	                (CGRectGetMaxY(a->screen) - sp) -
	                        fmax(e0, CGRectGetMinY(a->screen) + sp);
}

static CGRect
bot_rect(id w, CGRect r)
{
	struct PopupMargin zm = { 0, 0, 0, 0 };
	struct mkd_popup_anchor a;
	id impl, sc;
	CGRect sf;
	CGPoint pt;
	CGFloat mh, sp, ed;
	if (!botpop.active || !botpop.menu || !biv_impl || !biv_par ||
	    object_getIvar(w, biv_par) ||
	    !(impl = object_getIvar(w, biv_impl)) ||
	    !mkd_responds(impl, "menu") || MID(impl, "menu") != botpop.menu ||
	    r.size.width <= 0 || r.size.height <= 0)
		return r;
	a = botpop.anc;
	sp = popup_spacing_clamp(a.spacing);
	ed = isfinite(a.edge) ?
	             a.edge :
	             (a.top ? CGRectGetMinY(a.slot) : CGRectGetMaxY(a.slot));
	sf = a.screen;
	if (CGRectIsEmpty(sf) && (sc = screen_at(botpop.x, ed, w)))
		sf = mkd_frame(sc);
	if (!botpop.anchored) {
		if (!CGRectIsEmpty(sf) && (mh = CGRectGetMaxY(sf) - ed) > 0 &&
		    r.size.height > mh)
			r.size.height = mh;
		r.origin.y = ed;
		return r;
	}
	a.screen = sf;
	a.edge = ed;
	a.spacing = sp;
	if ((mh = popup_avail_height(&a)) > 0 && r.size.height > mh)
		r.size.height = mh;
	pt = mkd_popup_place(&a, r.size, zm);
	r.origin = CGPointMake(pt.x, pt.y - r.size.height);
	return r;
}

static CGRect
h_psafe(id s, SEL c, id scr)
{
	CGRect r = ((CGRect (*)(id, SEL, id))bhk[0].original)(s, c, scr), sf;
	CGFloat my, sp, lim;
	if (!botpop.active || !scr || !isfinite(botpop.anc.edge))
		return r;
	sf = mkd_frame(scr);
	sp = popup_spacing_clamp(botpop.anc.spacing);
	if (!botpop.anc.top) {
		lim = botpop.anc.edge + sp;
		if (lim > CGRectGetMinY(sf) && lim < CGRectGetMaxY(sf) &&
		    CGRectGetMinY(r) < lim)
			my = CGRectGetMaxY(r), r.origin.y = lim,
			r.size.height = my > lim ? my - lim : 0;
	} else if (botpop.anchored) {
		lim = botpop.anc.edge - sp;
		if (lim > CGRectGetMinY(sf) && lim < CGRectGetMaxY(sf) &&
		    CGRectGetMaxY(r) > lim)
			r.size.height = lim > CGRectGetMinY(r) ?
			                        lim - CGRectGetMinY(r) :
			                        0;
	}
	return r;
}

static void
h_pframe(id s, SEL c, CGRect r, BOOL d, BOOL a)
{
	((void (*)(id, SEL, CGRect, BOOL, BOOL))bhk[1].original)(
		s, c, bot_rect(s, r), d, a);
}

static void
h_pupd(id s, SEL c, CGRect r, CGPoint off, BOOL a, id cb)
{
	((void (*)(id, SEL, CGRect, CGPoint, BOOL, id))bhk[2].original)(
		s, c, bot_rect(s, r), off, a, cb);
}

static int
bot_install(void)
{
	static const struct mkd_hook_desc bd[3] = {
		{ "NSPopupMenuWindow", "_safePositioningRectForScreen:",
		  "{CGRect={CGPoint=dd}{CGSize=dd}}24@0:8@16", 0, 1,
		  (IMP)h_psafe },
		{ "NSPopupMenuWindow", "setFrame:display:animate:",
		  "v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48B52", 0, 1,
		  (IMP)h_pframe },
		{ "NSPopupMenuWindow",
		  "updateWindowFrameTo:offset:animated:completion:",
		  "v76@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16{CGPoint=dd}"
		  "48B64@?68",
		  0, 1, (IMP)h_pupd },
	};
	static const struct mkd_ivar_desc bi[2] = {
		{ 0, "_impl", NULL, 0, &biv_impl, NULL },
		{ 0, "_parentItem", NULL, 0, &biv_par, NULL },
	};
	Class pc;
	return bhk[0].method || ((pc = objc_getClass("NSPopupMenuWindow")) &&
	                         mkd_bind_ivars(&pc, bi, 2) &&
	                         mkd_hook_table_install(bhk, bd, 3));
}

int
mkd_popup_anchor_clear(void)
{
	return !botdepth && mkd_hook_table_remove(bhk, 3);
}

static void
bot_pop_end(struct BotPop *prev)
{
	botpop = *prev;
	botdepth -= botdepth != 0;
}

static int
pop_present_at(id m, CGPoint loc, const struct mkd_popup_anchor *a,
               int anchored)
{
	if (anchored || (a && !a->top)) {
		struct BotPop prev __attribute__((cleanup(bot_pop_end))) =
			botpop;
		bot_install(), botdepth++,
			botpop = (struct BotPop){
				m, a ? *a : (struct mkd_popup_anchor){ 0 },
				loc.x, 1, anchored
			};
		return MSG3(BOOL, m,
		            "popUpMenuPositioningItem:atLocation:inView:", id,
		            0, CGPoint, loc, id, 0) != 0;
	}
	return MSG3(BOOL, m, "popUpMenuPositioningItem:atLocation:inView:", id,
	            0, CGPoint, loc, id, 0) != 0;
}

int
mkd_popup_menu_present(id m, CGFloat x, CGFloat edge, int top)
{
	struct mkd_popup_anchor a = { CGRectZero, CGRectZero,
	                              edge,       0.0,
	                              top,        MKD_POPUP_ALIGN_LEFT };
	CGPoint loc;
	if (!m)
		return 0;
	mkd_popup_menu_prepare(m);
	loc = mkd_popup_menu_location(m, x, edge, top);
	return pop_present_at(m, loc, &a, 0);
}

int
mkd_popup_menu_present_anchored(id m, const struct mkd_popup_anchor *a)
{
	struct PopupMargin zm = { 0, 0, 0, 0 };
	struct mkd_popup_anchor eff;
	CGSize sz;
	CGPoint loc;
	double mh;
	if (!m || !a)
		return 0;
	mkd_popup_menu_prepare(m);
	eff = *a;
	eff.spacing = popup_spacing_clamp(eff.spacing);
	if (!isfinite(eff.edge))
		eff.edge = eff.top ? CGRectGetMinY(eff.slot) :
		                     CGRectGetMaxY(eff.slot);
	sz = MSG(CGSize, m, "size");
	if ((mh = popup_avail_height(&eff)) > 0 && sz.height > mh)
		sz.height = mh;
	loc = mkd_popup_place(&eff, sz, zm);
	loc.y -= mkd_popup_menu_top_padding(m);
	return pop_present_at(m, loc, &eff, 1);
}
