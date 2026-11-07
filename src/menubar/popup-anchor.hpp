#pragma once
// Menus that open from the panel meet it at the host's popup edge (popup-anchor.c).
#import <AppKit/AppKit.h>
#include "popup-anchor.h"
#include "popup-place.h"

namespace { namespace popupAnchor {
inline CGFloat menuTopPadding(NSMenu *menu){return mak4_popup_menu_top_padding(menu);}
inline void prepare(NSMenu *menu){mak4_popup_menu_prepare(menu);}
inline NSPoint menuLocation(NSMenu *menu,CGFloat x,CGFloat edge,bool topPanel){return mak4_popup_menu_location(menu,x,edge,topPanel);}
}}
