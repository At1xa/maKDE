#pragma once
// Menus that open from the panel meet it at the host's popup edge (kdePanel::popupEdge),
// which the host publishes with every source layout.
#import <AppKit/AppKit.h>
#import <objc/message.h>
#include <algorithm>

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
// Cocoa y of a popup window's top that puts its content's panel-side edge on edge, below a
// top panel or above a bottom one; margin is the window's transparent band on that side.
inline CGFloat edgeTop(CGFloat edge,bool topPanel,CGFloat height,CGFloat margin){
    return topPanel?edge+margin:edge+height-margin;
}
// An applet popup (libplasma TransientPlacementHelper::popupRect): its content centred on
// the applet, its panel-side edge on edge, slid inside the screen less spacing (the system
// tray's margin: largeSpacing while the panel prefers floating applets, else 0). Returns the
// window's top-left (Cocoa); margin is the window's transparent area around its content.
inline NSPoint place(NSRect slot,CGFloat edge,NSRect screen,NSSize size,NSEdgeInsets margin,CGFloat spacing){
    bool topPanel=NSMidY(slot)>=NSMidY(screen);
    CGFloat width=size.width-margin.left-margin.right;
    CGFloat x=round(NSMidX(slot)-width/2);
    if(x+width>NSMaxX(screen)-spacing)x=NSMaxX(screen)-spacing-width;
    if(x<NSMinX(screen)+spacing)x=NSMinX(screen)+spacing;
    return NSMakePoint(x-margin.left,edgeTop(edge,topPanel,size.height,topPanel?margin.top:margin.bottom));
}
// Screen location for popUpMenuPositioningItem:nil atLocation:inView:nil that puts the menu
// window's panel-side edge on edge (Cocoa y), below a top panel or above a bottom one.
// The location is the first item's top, menuTopPadding below the window's.
inline NSPoint menuLocation(NSMenu *menu,CGFloat x,CGFloat edge,bool topPanel){
    CGFloat padding=menuTopPadding(menu);
    return NSMakePoint(x,edgeTop(edge,topPanel,menu.size.height,0)-padding);
}
}}
