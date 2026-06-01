#pragma once
#import <AppKit/AppKit.h>
#include "icon-highlight.hpp"
namespace appletHover {
// StatusNotifierItem.qml binds Icon.active to containsMouse. Apply that same
// effect to the global-menu foreground, as requested, with no selection box.
inline NSColor *foreground(NSColor *color){
 NSColor *rgb=[color colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
 if(!rgb)return color;
 double alpha=rgb.alphaComponent;if(alpha<=0)return color;
 auto channel=[&](double value){return std::min(1.,kirigamiIcon::component(value*alpha,alpha)/alpha);};
 return [NSColor colorWithSRGBRed:channel(rgb.redComponent) green:channel(rgb.greenComponent) blue:channel(rgb.blueComponent) alpha:alpha];
}
}
