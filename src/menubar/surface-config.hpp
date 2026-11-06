// bar.json settings shared by the menu and status surfaces: Plasma 6 panel options and
// the resulting geometry. Every owner computes the same panel from the same file.
#pragma once
#import <AppKit/AppKit.h>
#include "panel-geometry.h"
#include "panel-theme.h"
#include <algorithm>
#include <cmath>
#include <string>
namespace { namespace menuSurface {
// Plasma's panel settings (PanelView): location, thickness, lengthMode, alignment, offset,
// minLength, maxLength, floating. Absent keys take the attached thin top bar.
inline std::string validate(NSDictionary *config){
    for(NSString *key in @[@"taskAssets"]){
        id path=config[key];
        if(path && (![path isKindOfClass:NSString.class] || ![path length]))return "ERROR: invalid "+std::string(key.UTF8String)+".\n";
    }
    auto number=[&](NSString *key){id v=config[key];return !v || ([v isKindOfClass:NSNumber.class] && std::isfinite([v doubleValue]) && [v doubleValue]>=0);};
    auto choice=[&](NSString *key,NSArray *values){id v=config[key];return !v || ([v isKindOfClass:NSString.class] && [values containsObject:v]);};
    for(NSString *key in @[@"thickness",@"offset",@"minLength",@"maxLength",@"fontSize",@"blurStrength",@"saturation",@"noiseStrength"])
        if(!number(key))return "ERROR: invalid panel "+std::string(key.UTF8String)+".\n";
    if(!choice(@"location",@[@"top",@"bottom"]))return "ERROR: invalid location.\n";
    if(!choice(@"opacityMode",@[@"adaptive",@"opaque",@"translucent"]))return "ERROR: invalid opacityMode.\n";
    // panelCovered pins the covered state (Panel.qml:191) so the opaque appearance can be
    // looked at without a window to cover the panel.
    for(NSString *key in @[@"floating",@"panelCovered"])
        if(config[key] && ![config[key] isKindOfClass:NSNumber.class])return "ERROR: invalid "+std::string(key.UTF8String)+".\n";
    if(!choice(@"lengthMode",@[@"fill",@"fit",@"custom"]))return "ERROR: invalid lengthMode.\n";
    if(!choice(@"alignment",@[@"left",@"center",@"right"]))return "ERROR: invalid alignment.\n";
    if(config[@"blurStrength"] && [config[@"blurStrength"] doubleValue]>15)return "ERROR: blurStrength is KWin's 0 (off) to 15.\n";
    if(config[@"saturation"] && ([config[@"saturation"] doubleValue]<100 || [config[@"saturation"] doubleValue]>500))return "ERROR: saturation is KWin's blur Saturation, 100 to 500.\n";
    if(config[@"noiseStrength"] && [config[@"noiseStrength"] doubleValue]>14)return "ERROR: noiseStrength is KWin's blur NoiseStrength, 0 to 14.\n";
    if(config[@"contrast"])return "ERROR: contrast was KWin's backgroundcontrast effect, which Plasma 6.8 no longer has; the blur's saturation replaces it.\n";
    for(NSString *key in @[@"floating",@"customViews",@"windowlessButtons",@"shadow",@"clock",@"integrated",@"fullscreenReveal"]){
        id v=config[key];
        if(v && v!=(id)kCFBooleanTrue && v!=(id)kCFBooleanFalse)return "ERROR: "+std::string(key.UTF8String)+" must be a boolean.\n";
    }
    for(NSString *key in @[@"edge",@"height",@"x",@"y",@"width",@"panelStyle"])
        if(config[key])return "ERROR: "+std::string(key.UTF8String)+" was replaced by Plasma's panel options (location, thickness, lengthMode, alignment, offset, minLength, maxLength, floating).\n";
    return {};
}
// KWin's Effect-blur settings (kwinrc) from the panel configuration: blurStrength (0 is off),
// saturation and noiseStrength, KWin's defaults where absent.
struct Blur {int strength=15,saturation=150,noise=5;};
inline Blur blurSettings(NSDictionary *config){
    Blur blur;
    if(config[@"blurStrength"])blur.strength=(int)std::lround([config[@"blurStrength"] doubleValue]);
    if(config[@"saturation"])blur.saturation=(int)std::lround([config[@"saturation"] doubleValue]);
    if(config[@"noiseStrength"])blur.noise=(int)std::lround([config[@"noiseStrength"] doubleValue]);
    // A Plasma theme can turn KWin's blur behind its panel off (BlurBehindEffect).
    id assets=config[@"panelAssets"];
    if(![assets isKindOfClass:NSString.class])assets=nil;
    if(!mak4_panel_theme_read([assets fileSystemRepresentation]).blurBehind)blur.strength=0;
    return blur;
}
inline mak4_panel_config panelConfig(NSDictionary *config){
    mak4_panel_config c=mak4_panel_default_config;
    c.location=[config[@"location"] isEqual:@"bottom"]?MAK4_PANEL_LOCATION_BOTTOM:MAK4_PANEL_LOCATION_TOP;
    if(config[@"thickness"])c.thickness=(int)std::lround([config[@"thickness"] doubleValue]);
    NSString *length=config[@"lengthMode"],*align=config[@"alignment"];
    c.length=[length isEqual:@"fit"]?MAK4_PANEL_FIT:[length isEqual:@"custom"]?MAK4_PANEL_CUSTOM:MAK4_PANEL_FILL;
    c.align=[align isEqual:@"left"]?MAK4_PANEL_ALIGN_LEFT:[align isEqual:@"right"]?MAK4_PANEL_ALIGN_RIGHT:MAK4_PANEL_ALIGN_CENTER;
    c.offset=(int)std::lround([config[@"offset"] doubleValue]);
    c.minLength=(int)std::lround([config[@"minLength"] doubleValue]);
    c.maxLength=(int)std::lround([config[@"maxLength"] doubleValue]);
    c.floating=[config[@"floating"] boolValue];
    if(config[@"floatingness"])c.floatingness=[config[@"floatingness"] doubleValue];
    return c;
}
// One display's panel in Cocoa screen coordinates.
struct Surface {
    NSRect window;     // the panel window, floating gaps included
    NSRect frame;      // the Oxygen background
    NSRect content;    // where applets (menus, status items) go
    unsigned borders;  // MAK4_PANEL_* border
    CGFloat thickness;
    mak4_panel_geometry geometry; // the same panel in Plasma's window coordinates (y down)
};
// fixed: the side prefix's KSvg fixed margins. Content length is not shared between owners
// yet, so fit and custom panels take their longest allowed length.
inline Surface surface(NSDictionary *config,NSRect screen,mak4_panel_insets fixed={}){
    mak4_panel_rect display{(int)std::lround(NSMinX(screen)),0,(int)std::lround(NSWidth(screen)),(int)std::lround(NSHeight(screen))};
    auto g=mak4_panel_layout(panelConfig(config),display,display.w,fixed,0);
    // Qt's y grows down from the screen's top edge; Cocoa's up from its bottom.
    auto cocoa=[&](mak4_panel_rect r){return NSMakeRect(r.x,NSMaxY(screen)-r.y-r.h,r.w,r.h);};
    NSRect window=cocoa(g.window);
    auto inner=[&](mak4_panel_rect r){return NSMakeRect(NSMinX(window)+r.x,NSMaxY(window)-r.y-r.h,r.w,r.h);};
    Surface s{window,inner(g.frame),NSZeroRect,g.borders,(CGFloat)g.frame.h,g};
    s.content=NSMakeRect(NSMinX(window)+g.content.left,NSMinY(window)+g.content.bottom,
        NSWidth(window)-g.content.left-g.content.right,NSHeight(window)-g.content.top-g.content.bottom);
    return s;
}
// An [r,g,b] array of finite sRGB components in [0,1], otherwise the fallback.
inline NSColor *color(id values,NSColor *fallback){
    if(![values isKindOfClass:NSArray.class] || [values count]!=3)return fallback;
    for(id value in values){
        if(![value isKindOfClass:NSNumber.class])return fallback;
        double component=[value doubleValue];
        if(!std::isfinite(component) || component<0 || component>1)return fallback;
    }
    return [NSColor colorWithSRGBRed:[values[0] doubleValue] green:[values[1] doubleValue] blue:[values[2] doubleValue] alpha:1];
}
// The panel background: the configured colour, otherwise Oxygen's.
inline NSColor *background(NSDictionary *config){return color(config[@"background"],[NSColor colorWithSRGBRed:0.16 green:0.18 blue:0.20 alpha:1]);}
}}
