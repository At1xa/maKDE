#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "popup-anchor.h"
#include "popup-material.h"
#include "popup-place.h"

/* NSMaxYEdge. */
#define MAXYEDGE 3

__attribute__((weak)) void
mak4_popup_material_install(double r, double g, double b, double opacity)
{
	(void)r;
	(void)g;
	(void)b;
	(void)opacity;
}

__attribute__((weak)) void
mak4_popup_material_ensure(void)
{
}

__attribute__((weak)) void
mak4_popup_material_remove(void)
{
}

__attribute__((weak)) int
mak4_popup_material_clear(void)
{
	return 1;
}

CGFloat
mak4_popup_menu_top_padding(id menu)
{
	SEL selector = sel_registerName("_hasPaddingOnEdge:");

	/* A hidden first item removes the padding. */
	if (MSG(long, menu, "numberOfItems") &&
	    MSG(BOOL, MSG1(id, menu, "itemAtIndex:", long, 0), "isHidden"))
		return 0;
	/* Verified NSContextMenuImpl: 5 pt iff _hasPaddingOnEdge:NSMaxYEdge,
	 * otherwise 0. */
	return MSG1(BOOL, menu, "respondsToSelector:", SEL, selector) &&
	                       !((BOOL (*)(id, SEL,
	                                   unsigned long))objc_msgSend)(
				       menu, selector, MAXYEDGE) ?
	               0 :
	               5;
}

static void
prepare_lazy(id menu, id delegate)
{
	long i, total;
	id item;

	total = MSG1(long, delegate, "numberOfItemsInMenu:", id, menu);
	while (MSG(long, menu, "numberOfItems") < total) {
		item = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
		            "initWithTitle:action:keyEquivalent:", id, STR(""),
		            SEL, NULL, id, STR(""));
		MSG1(void, menu, "addItem:", id, item);
		CFRelease(item);
	}
	while (MSG(long, menu, "numberOfItems") > total && total >= 0)
		MSG1(void, menu, "removeItemAtIndex:", long,
		     MSG(long, menu, "numberOfItems") - 1);
	for (i = 0; i < total; i++) {
		item = MSG1(id, menu, "itemAtIndex:", long, i);
		if (!MSG4(BOOL, delegate,
		          "menu:updateItem:atIndex:shouldCancel:", id, menu,
		          id, item, long, i, BOOL, NO))
			break;
	}
}

void
mak4_popup_menu_prepare(id menu)
{
	id delegate;
	SEL needs = sel_registerName("menuNeedsUpdate:");
	SEL count = sel_registerName("numberOfItemsInMenu:");
	SEL update = sel_registerName("menu:updateItem:atIndex:shouldCancel:");

	if (!menu)
		return;
	delegate = MSG(id, menu, "delegate");
	if (delegate &&
	    MSG1(BOOL, delegate, "respondsToSelector:", SEL, needs))
		MSG1(void, delegate, "menuNeedsUpdate:", id, menu);
	else if (delegate &&
	         MSG1(BOOL, delegate, "respondsToSelector:", SEL, count) &&
	         MSG1(BOOL, delegate, "respondsToSelector:", SEL, update))
		prepare_lazy(menu, delegate);
	MSG(void, menu, "update");
}

CGPoint
mak4_popup_menu_location(id menu, CGFloat x, CGFloat edge, int toppanel)
{
	CGFloat padding = mak4_popup_menu_top_padding(menu);

	return CGPointMake(x, popup_edge_top(edge, toppanel,
	                                     MSG(CGSize, menu, "size").height,
	                                     0) -
	                              padding);
}

int
mak4_popup_menu_present(id menu, CGFloat x, CGFloat edge, int toppanel)
{
	CGPoint anchor;

	if (!menu)
		return 0;
	mak4_popup_menu_prepare(menu);
	mak4_popup_material_ensure();
	anchor = mak4_popup_menu_location(menu, x, edge, toppanel);
	return MSG3(BOOL, menu,
	            "popUpMenuPositioningItem:atLocation:inView:", id, 0,
	            CGPoint, anchor, id, 0) != 0;
}
