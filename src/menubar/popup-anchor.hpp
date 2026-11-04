#pragma once
// Menus that open from the panel meet it at the host's popup edge (mak4_panel_geometry_popup_edge),
// which the host publishes with every source layout.
#import <AppKit/AppKit.h>
#import <objc/message.h>
#include "popup-place.h"

namespace { namespace popupAnchor {
// A nil positioning item anchors the first item's top. A hidden first item
// removes the padding between the anchor and the window's top.
inline CGFloat menuTopPadding(NSMenu *menu){
    if(menu.numberOfItems && [menu itemAtIndex:0].hidden)return 0;
    // Verified NSContextMenuImpl: 5 pt iff _hasPaddingOnEdge:NSMaxYEdge, otherwise 0.
    SEL selector=sel_registerName("_hasPaddingOnEdge:");
    return [menu respondsToSelector:selector] && !((BOOL(*)(id,SEL,NSUInteger))objc_msgSend)(menu,selector,NSMaxYEdge)?0:5;
}
// A delegate updates its menu in menuNeedsUpdate: before AppKit lays it out; run it first,
// as AppKit does, so the measured menu is the one shown.
inline void prepare(NSMenu *menu){
    if([menu.delegate respondsToSelector:@selector(menuNeedsUpdate:)])[menu.delegate menuNeedsUpdate:menu];
    [menu update];
}
// Screen location for popUpMenuPositioningItem:nil atLocation:inView:nil that puts the menu
// window's panel-side edge on edge (Cocoa y), below a top panel or above a bottom one.
// The location is the first item's top, menuTopPadding below the window's.
inline NSPoint menuLocation(NSMenu *menu,CGFloat x,CGFloat edge,bool topPanel){
    CGFloat padding=menuTopPadding(menu);
    return NSMakePoint(x,popup_edge_top(edge,topPanel,menu.size.height,0)-padding);
}
}}
