// bar.json settings shared by the menu and status surfaces (surface.c): Plasma 6
// panel options and the resulting geometry, for Objective-C++ callers.
#pragma once
#import <AppKit/AppKit.h>
#include "panel-geometry.h"
#include "surface.h"
#include <string>
namespace { namespace menuSurface {
inline std::string validate(NSDictionary *config){
    const char *error=mak4_surface_validate(config);
    return error?error:std::string();
}
using Blur=mak4_blur;
inline Blur blurSettings(NSDictionary *config){return mak4_surface_blur(config);}
inline mak4_panel_config panelConfig(NSDictionary *config){return mak4_surface_config(config);}
using Surface=mak4_surface;
inline Surface surface(NSDictionary *config,NSRect screen,mak4_panel_insets fixed={}){return mak4_surface_layout(config,screen,fixed);}
inline NSColor *color(id values,NSColor *fallback){return mak4_surface_color(values,fallback);}
// The panel background: the configured colour, otherwise Oxygen's.
inline NSColor *background(NSDictionary *config){return color(config[@"background"],[NSColor colorWithSRGBRed:0.16 green:0.18 blue:0.20 alpha:1]);}
}}
