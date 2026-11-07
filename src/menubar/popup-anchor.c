#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "popup-anchor.h"
#include "popup-place.h"

/* NSMaxYEdge. */
#define MAXYEDGE 3

CGFloat
mak4_popup_menu_top_padding(id menu)
{
	SEL selector = sel_registerName("_hasPaddingOnEdge:");

	/* A hidden first item removes the padding. */
	if (MSG(long, menu, "numberOfItems") && MSG(BOOL, MSG1(id, menu,
	    "itemAtIndex:", long, 0), "isHidden"))
		return 0;
	/* Verified NSContextMenuImpl: 5 pt iff _hasPaddingOnEdge:NSMaxYEdge,
	 * otherwise 0. */
	return MSG1(BOOL, menu, "respondsToSelector:", SEL, selector) &&
	    !((BOOL (*)(id, SEL, unsigned long))objc_msgSend)(menu, selector,
	    MAXYEDGE) ? 0 : 5;
}

void
mak4_popup_menu_prepare(id menu)
{
	id delegate = MSG(id, menu, "delegate");

	if (delegate && MSG1(BOOL, delegate, "respondsToSelector:", SEL,
	    sel_registerName("menuNeedsUpdate:")))
		MSG1(void, delegate, "menuNeedsUpdate:", id, menu);
	MSG(void, menu, "update");
}

CGPoint
mak4_popup_menu_location(id menu, CGFloat x, CGFloat edge, int toppanel)
{
	CGFloat padding = mak4_popup_menu_top_padding(menu);

	return CGPointMake(x, popup_edge_top(edge, toppanel,
	    MSG(CGSize, menu, "size").height, 0) - padding);
}
