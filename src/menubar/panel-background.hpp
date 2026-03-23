// The Plasma panel background shared by the menu and status surfaces. As in Plasma, there is
// one background per panel and the applets sit above it: one owner process (backgroundOwner,
// Control Center by default) shows it in a click-through window below every surface, which
// are themselves transparent. Translucent Oxygen pixels are therefore composited once.
#pragma once
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include "surface-config.hpp"
#include "panel-image.hpp"
#include <string>

namespace { namespace menuSurface {
// Window levels: background, then the menu surface, then status hosts.
constexpr NSInteger backgroundLevel=NSStatusWindowLevel+1,menuLevel=NSStatusWindowLevel+2,statusLevel=NSStatusWindowLevel+3;
inline NSString *assets(NSDictionary *config){return config[@"panelAssets"];}
inline const char *location(NSDictionary *config){return [config[@"location"] isEqual:@"bottom"]?"bottom":"top";}
// KSvg fixed margins of the panel's frame; none without Oxygen assets.
inline kdePanel::Insets fixedMargins(NSDictionary *config,std::string *error=nullptr){
    double m[4]={};std::string failure;
    if(assets(config) && !menuPanel::margins([assets(config) UTF8String],location(config),m,failure) && error)*error=failure;
    return {(int)std::lround(m[0]),(int)std::lround(m[1]),(int)std::lround(m[2]),(int)std::lround(m[3])};
}
inline Surface surface(NSDictionary *config,NSScreen *screen){return surface(config,screen.frame,fixedMargins(config));}
// Retained Oxygen background for a surface; nullptr without assets or on failure.
inline CGImageRef image(NSDictionary *config,const Surface &s,CGFloat scale,std::string &error){
    if(!assets(config))return nullptr;
    return menuPanel::image([assets(config) UTF8String],location(config),s.borders,NSWidth(s.frame),NSHeight(s.frame),scale,error);
}
// Everything a surface checks before changing any view.
inline std::string validatePanel(NSDictionary *config){
    if(auto error=validate(config);!error.empty())return error;
    id path=assets(config),owner=config[@"backgroundOwner"];
    if(path && (![path isKindOfClass:NSString.class] || ![path length]))return "ERROR: invalid panelAssets.\n";
    if(owner && (![owner isKindOfClass:NSString.class] || ![owner length]))return "ERROR: invalid backgroundOwner.\n";
    if(!path)return {};
    std::string error;
    fixedMargins(config,&error);
    if(!error.empty())return "ERROR: Oxygen panel: "+error+"\n";
    for(NSScreen *screen in NSScreen.screens){
        CGImageRef rendered=image(config,surface(config,screen),screen.backingScaleFactor,error);
        if(!rendered)return "ERROR: Oxygen panel: "+error+"\n";
        CGImageRelease(rendered);
    }
    return {};
}
// backgroundOwner names a bundle identifier (or, for bundle-less processes, a process name).
inline bool ownsBackground(NSDictionary *config){
    NSString *owner=config[@"backgroundOwner"] ?: @"com.apple.controlcenter";
    return [owner isEqual:NSBundle.mainBundle.bundleIdentifier ?: NSProcessInfo.processInfo.processName];
}
// KWin's effects behind a Plasma panel, reproduced with WindowServer's own backdrop filters.
// Blur (kwin blur, chain position 20): BlurStrength 1-15, default 15. The dual Kawase result
// for each strength, measured on an impulse with KWin's shaders, as a Gaussian sigma in pixels
// (research/tools/kawase-sigma); Core Animation's gaussianBlur inputRadius is that sigma in
// points (measured edge spread at 2x: radius 2/4/8/16 -> sigma 3.6/7.5/15.5/31.4 px). The noise pass adds at most
// 4/255 before the contrast matrix scales it by 0.15, below one 8-bit step, so it is omitted.
constexpr double blurSigma[16]={0,2.01,2.61,6.97,8.23,14.79,18.09,21.51,24.64,27.85,43.65,52.38,61.63,71.02,80.08,89.54};
// Per strength, KWin's downsample iterations; its blurOffsets expandSize (how far beyond the
// region real content is sampled) is the backdrop's marginWidth, and the backdrop is captured
// at KWin's downsampled resolution (floored at a quarter).
constexpr int blurIterations[16]={0,1,1,2,2,3,3,3,3,3,4,4,4,4,4,4};
constexpr double blurExpand[5]={0,10,20,50,150};
// Background contrast (kwin backgroundcontrast, position 21) with Oxygen's plasmarc values
// (contrast 0.3, intensity 0.5, saturation 1.9). ContrastEffect::colorMatrix() applied as
// tex * M: contrast first, then saturation, then intensity.
struct ColorMatrix {float m[20];};
inline ColorMatrix contrastMatrix(double contrast=0.3,double intensity=0.5,double saturation=1.9){
    const double l[3]={.2126,.7152,.0722},t=(1-contrast)/2;
    ColorMatrix out{};
    for(int row=0;row<3;++row){
        for(int col=0;col<3;++col)out.m[row*5+col]=float(intensity*contrast*((1-saturation)*l[col]+(row==col?saturation:0)));
        out.m[row*5+3]=float(intensity*t); // KWin's translation multiplies the (opaque) alpha
    }
    out.m[18]=1;
    return out;
}
// AppKit's NSVisualEffectView sets up the WindowServer backdrop (a bare CABackdropLayer in our
// own window is ignored); its public maskImage takes the Oxygen panel mask. Only its private
// filter list is replaced with KWin's, and its own tint layers are hidden. Absent private
// classes leave the effect view's stock material rather than failing.
inline CALayer *findBackdrop(CALayer *layer){
    if([NSStringFromClass(layer.class) isEqual:@"CABackdropLayer"])return layer;
    for(CALayer *child in layer.sublayers)if(CALayer *found=findBackdrop(child))return found;
    return nil;
}
inline bool kwinFilters(NSVisualEffectView *view,int strength,bool contrast){
    const double sigma=blurSigma[strength];
    CALayer *backdrop=view.layer?findBackdrop(view.layer):nil;
    Class filterClass=NSClassFromString(@"CAFilter");
    if(!backdrop || !filterClass)return false;
    auto filter=[&](NSString *type){return ((id(*)(Class,SEL,NSString *))objc_msgSend)(filterClass,sel_registerName("filterWithType:"),type);};
    NSMutableArray *filters=[NSMutableArray new];
    if(sigma){id blur=filter(@"gaussianBlur");[blur setValue:@(sigma) forKey:@"inputRadius"];[filters addObject:blur];}
    SEL wrap=sel_registerName("valueWithCAColorMatrix:");
    if(contrast && [NSValue respondsToSelector:wrap]){
        id matrix=filter(@"colorMatrix");
        [matrix setValue:((NSValue *(*)(Class,SEL,ColorMatrix))objc_msgSend)(NSValue.class,wrap,contrastMatrix()) forKey:@"inputColorMatrix"];
        [filters addObject:matrix];
    }
    [CATransaction begin];[CATransaction setDisableActions:YES];
    backdrop.filters=filters;
    const int iterations=blurIterations[strength];
    if([backdrop respondsToSelector:sel_registerName("setMarginWidth:")])[backdrop setValue:@(blurExpand[iterations]) forKey:@"marginWidth"];
    if([backdrop respondsToSelector:sel_registerName("setScale:")])[backdrop setValue:@(std::max(0.25,1.0/(1<<iterations))) forKey:@"scale"];
    for(CALayer *sibling in backdrop.superlayer.sublayers)if(sibling!=backdrop)sibling.hidden=YES; // AppKit's material tints
    [CATransaction commit];
    return true;
}
// AppKit creates the backdrop a run-loop turn after the view first displays: retry briefly,
// only after a reconfiguration, never while idle.
inline void applyKWinFilters(NSVisualEffectView *view,NSString *key,int strength,bool contrast,int attempts=20){
    if(!view.window || ![view.identifier isEqual:key] || kwinFilters(view,strength,contrast) || attempts<=0)return;
    __weak NSVisualEffectView *weak=view;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,25*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        if(NSVisualEffectView *strong=weak)applyKWinFilters(strong,key,strength,contrast,attempts-1);
    });
}
inline NSImage *maskImage(CGImageRef mask,NSSize size){return mask?[[NSImage alloc] initWithCGImage:mask size:size]:nil;}
// One click-through window per display holding, bottom to top, what KWin draws for a panel:
// the blurred and contrast-adjusted backdrop inside the panel mask, the panel shadow
// (PanelShadows tiles placed by ShadowItem), then the cached Oxygen frame. Layer contents are
// cached images, so WindowServer composites them without drawing in this process.
struct Background {
    NSMutableArray<NSPanel *> *windows=[NSMutableArray new];
    unsigned long renders=0;
    // Layers of one window: [backdrop?, 8 shadow tiles, frame].
    enum {ShadowLayers=8};
    void update(NSDictionary *config){
        NSArray<NSScreen *> *screens=NSScreen.screens;
        while(windows.count>screens.count){[windows.lastObject orderOut:nil];[windows.lastObject close];[windows removeLastObject];}
        NSColor *fallback=color(config[@"background"],[NSColor colorWithSRGBRed:0.16 green:0.18 blue:0.20 alpha:1]);
        int strength=config[@"blurStrength"]?(int)std::lround([config[@"blurStrength"] doubleValue]):15;
        bool contrast=config[@"contrast"]?[config[@"contrast"] boolValue]:true,shadows=config[@"shadow"]?[config[@"shadow"] boolValue]:true;
        menuPanel::Shadow tiles{};std::string error;
        bool haveShadow=shadows && assets(config) && menuPanel::shadow([assets(config) UTF8String],tiles,error);
        for(NSUInteger i=0;i<screens.count;++i){
            NSScreen *screen=screens[i];Surface s=surface(config,screen);
            kdePanel::Shadow shadow{};
            if(haveShadow){
                kdePanel::Size sizes[8];for(int t=0;t<8;++t)sizes[t]={tiles.sizes[t][0],tiles.sizes[t][1]};
                shadow=kdePanel::shadow(s.geometry,sizes,{tiles.hints[0],tiles.hints[1],tiles.hints[2],tiles.hints[3]});
            }
            const kdePanel::Insets p=shadow.padding;
            // The window grows by the shadow padding; Plasma's y-down rectangles map into it.
            NSRect frame=NSMakeRect(NSMinX(s.window)-p.left,NSMinY(s.window)-p.bottom,NSWidth(s.window)+p.left+p.right,NSHeight(s.window)+p.top+p.bottom);
            auto local=[&](double x,double y,double w,double h){return NSMakeRect(x+p.left,NSHeight(frame)-(y+p.top)-h,w,h);};
            if(i==windows.count){
                NSPanel *panel=[[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
                panel.identifier=@"mak4.panel-background";panel.level=backgroundLevel;
                panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;panel.ignoresMouseEvents=YES;
                panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
                panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
                // Subviews: the effect view (backdrop) below an overlay holding shadow and frame.
                NSView *view=[[NSView alloc] initWithFrame:NSMakeRect(0,0,NSWidth(frame),NSHeight(frame))];
                NSVisualEffectView *effect=[[NSVisualEffectView alloc] initWithFrame:NSZeroRect];
                effect.blendingMode=NSVisualEffectBlendingModeBehindWindow;effect.state=NSVisualEffectStateActive;effect.hidden=YES;
                NSView *overlay=[[NSView alloc] initWithFrame:view.bounds];
                overlay.wantsLayer=YES;overlay.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
                NSMutableArray *layers=[NSMutableArray new];
                for(int t=0;t<ShadowLayers+1;++t)[layers addObject:[CALayer layer]];
                overlay.layer.sublayers=layers;
                [view addSubview:effect];[view addSubview:overlay];
                panel.contentView=view;[windows addObject:panel];
            }
            NSPanel *panel=windows[i];
            if(!NSEqualRects(panel.frame,frame))[panel setFrame:frame display:NO];
            NSVisualEffectView *effect=(NSVisualEffectView *)panel.contentView.subviews.firstObject;
            NSArray<CALayer *> *layers=panel.contentView.subviews.lastObject.layer.sublayers;
            CALayer *frameLayer=layers.lastObject;
            NSRect panelRect=local(s.geometry.frame.x,s.geometry.frame.y,s.geometry.frame.w,s.geometry.frame.h);
            CGFloat scale=screen.backingScaleFactor;
            CGImageRef rendered=image(config,s,scale,error);
            [CATransaction begin];[CATransaction setDisableActions:YES];
            // Backdrop inside the panel mask; reconfigured only when its inputs change.
            strength=rendered?std::clamp(strength,0,15):0;double sigma=blurSigma[strength];bool adjust=contrast && rendered;
            CGImageRef shape=(sigma || adjust)?menuPanel::mask([assets(config) UTF8String],location(config),s.borders,NSWidth(s.frame),NSHeight(s.frame),scale,error):nullptr;
            NSString *key=[NSString stringWithFormat:@"%g/%d/%p/%@",sigma,adjust,shape,NSStringFromRect(panelRect)];
            bool reconfigure=![effect.identifier isEqual:key];
            if(reconfigure){effect.identifier=key;effect.hidden=!shape;effect.frame=panelRect;effect.maskImage=maskImage(shape,panelRect.size);}
            if(shape)CGImageRelease(shape);
            for(int t=0;t<ShadowLayers;++t){
                CALayer *tile=layers[t];const kdePanel::ShadowTile &st=shadow.tiles[t];
                if(!haveShadow || !st.dest.valid()){tile.contents=nil;tile.hidden=YES;continue;}
                tile.hidden=NO;
                tile.frame=local(st.dest.x,st.dest.y,st.dest.w,st.dest.h);
                tile.contents=(__bridge id)tiles.tiles[t];
                // contentsRect is unit space with a bottom-left origin; crop is y-down in points.
                double tw=tiles.sizes[t][0],th=tiles.sizes[t][1];
                tile.contentsRect=CGRectMake(st.crop.x/tw,1-(st.crop.y+st.crop.h)/th,st.crop.w/tw,st.crop.h/th);
                tile.contentsGravity=kCAGravityResize;tile.contentsScale=scale;
            }
            if(!NSEqualRects(frameLayer.frame,panelRect))frameLayer.frame=panelRect;
            if(rendered){
                if((__bridge id)rendered!=frameLayer.contents){frameLayer.contents=(__bridge id)rendered;++renders;}
                frameLayer.contentsScale=scale;frameLayer.backgroundColor=nil;
                CGImageRelease(rendered);
            }else {frameLayer.contents=nil;frameLayer.backgroundColor=fallback.CGColor;}
            [CATransaction commit];
            if(!panel.visible)[panel orderFrontRegardless];
            // AppKit builds the effect view's backdrop when its window displays; swap the filters then.
            if(reconfigure && !effect.hidden)applyKWinFilters(effect,key,strength,adjust);
        }
    }
    void clear(){for(NSPanel *panel in windows){[panel orderOut:nil];[panel close];}[windows removeAllObjects];}
};
}}
