#pragma once
// Menus that open from the panel meet it at the host's popup edge (kdePanel::popupEdge),
// which the host publishes with every source layout.
#import <AppKit/AppKit.h>
#import <objc/message.h>

namespace { namespace popupAnchor {
// AppKit menus pad only their top and bottom edges (NSMenu _hasPaddingOnEdge:); with a nil
// positioning item the location is the content frame's top-left, so the window sits this far above it.
inline CGFloat menuTopPadding(NSMenu *menu){
    // Verified NSContextMenuImpl: 5 pt iff _hasPaddingOnEdge:NSMaxYEdge, otherwise 0.
    SEL selector=sel_registerName("_hasPaddingOnEdge:");
    return [menu respondsToSelector:selector] && !((BOOL(*)(id,SEL,NSUInteger))objc_msgSend)(menu,selector,NSMaxYEdge)?0:5;
}
// Screen location for popUpMenuPositioningItem:nil atLocation:inView:nil that puts the menu
// window's panel-side edge on edge (Cocoa y), below a top panel or above a bottom one.
inline NSPoint menuLocation(NSMenu *menu,CGFloat x,CGFloat edge,bool topPanel){
    CGFloat padding=menuTopPadding(menu);
    return NSMakePoint(x,topPanel?edge-padding:edge+menu.size.height-padding);
}
}}
