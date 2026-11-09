// The Plasma panel background shared by the menu and status surfaces. As in Plasma, there is
// one background per panel and the applets sit above it: one owner process (backgroundOwner,
// Control Center by default) shows it in a click-through window below every surface, which
// are themselves transparent. Translucent Oxygen pixels are therefore composited once.
#pragma once
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include "surface-config.hpp"
#include "panel-appearance.h"
#include "panel-theme.h"
#include "window-coverage.h"
#include "panel-image.hpp"
#include "raster-cache.h"
#include "raster-policy.h"
#include "mask-image.h"
#include "native-presentation.hpp"
#include "space-windows.hpp"
#include <string>

namespace { namespace menuSurface {
// Window levels: background, then the menu surface, then status hosts.
constexpr NSInteger backgroundLevel=NSStatusWindowLevel+1,menuLevel=NSStatusWindowLevel+2,statusLevel=NSStatusWindowLevel+3;
// A status-only preview has no replacement for native app-menu titles. Its
// background must stay beneath the native bar, which continues to own those
// titles and mouse tracking until coordinated native-bar suppression exists.
constexpr NSInteger statusBackgroundLevel=NSMainMenuWindowLevel-1;
// While native-bar reservation is retained, an attached status preview entirely
// inside that strip already has the injected/native background underneath it.
// Drawing another translucent frame would change its appearance.
inline bool sharesNativeBackground(NSRect frame,NSRect screen,CGFloat nativeHeight){
    NSRect strip=NSMakeRect(NSMinX(screen),NSMaxY(screen)-nativeHeight,NSWidth(screen),nativeHeight);
    return nativeHeight>0 && NSContainsRect(strip,frame);
}
inline NSString *assets(NSDictionary *config){return config[@"panelAssets"];}
// Oxygen draws the panel body at 70% opacity (widgets/panel-background.svg); the opaque pixels
// Plasma cross-fades in as panelOpacity rises are the same frame at 100%
// (solid/widgets/panel-background.svg, Panel.qml:166-180). The theme's solid/ override
// convention is kept, so the export is a solid/ subdirectory of the panel assets.
inline NSString *opaqueAssets(NSDictionary *config){
    NSString *path=assets(config);
    return path?[path stringByAppendingPathComponent:@"solid"]:nil;
}
inline const char *location(NSDictionary *config){return [config[@"location"] isEqual:@"bottom"]?"bottom":"top";}
// KSvg fixed margins of the panel's frame; none without Oxygen assets.
inline mak4_panel_insets fixedMargins(NSDictionary *config,std::string *error=nullptr){
    double m[4]={};std::string failure;
    if(assets(config) && !menuPanel::margins([assets(config) UTF8String],location(config),m,failure) && error)*error=failure;
    return {(int)std::lround(m[0]),(int)std::lround(m[1]),(int)std::lround(m[2]),(int)std::lround(m[3])};
}
// Plasma docks a floating panel while a window touches it (Panel.qml:191, 196-214: floatPanel
// false when screenCovered). The panel host decides it (panel-host.mm updateTouching) and
// tells the other surfaces; a fullscreen desktop is always docked.
inline bool docked=false;
inline double floatingness=1;
inline NSDictionary *presentationConfiguration(NSDictionary *config,bool fullscreen){
    if([config[@"integrated"] boolValue] && [config[@"floating"] boolValue]){
        NSMutableDictionary *resolved=[config mutableCopy];
        resolved[@"floatingness"]=@(fullscreen?0:floatingness);
        return resolved;
    }
    return config;
}
inline NSDictionary *presentationConfiguration(NSDictionary *config,NSScreen *screen){return presentationConfiguration(config,nativePresentation::fullscreen([screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]));}
inline Surface surface(NSDictionary *config,NSScreen *screen){return surface(presentationConfiguration(config,screen),screen.frame,fixedMargins(config));}
inline Surface surface(NSDictionary *config,NSScreen *screen,bool fullscreen){return surface(presentationConfiguration(config,fullscreen),screen.frame,fixedMargins(config));}
// Retained Oxygen background for a surface; nullptr without assets or on failure.
inline CGImageRef image(NSDictionary *config,const Surface &s,CGFloat scale,std::string &error){
    if(!assets(config))return nullptr;
    return menuPanel::image([assets(config) UTF8String],location(config),s.borders,NSWidth(s.frame),NSHeight(s.frame),scale,error);
}
// The opaque twin of image(), drawn over it as panelOpacity rises; nullptr when it is missing,
// which leaves the translucent frame alone.
inline CGImageRef opaqueImage(NSDictionary *config,const Surface &s,CGFloat scale,std::string &error){
    NSString *path=opaqueAssets(config);
    if(!path)return nullptr;
    return menuPanel::image([path UTF8String],location(config),s.borders,NSWidth(s.frame),NSHeight(s.frame),scale,error);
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
        Surface s=surface(config,screen);
        CGImageRef rendered=image(config,s,screen.backingScaleFactor,error);
        if(!rendered)return "ERROR: Oxygen panel: "+error+"\n";
        CGImageRelease(rendered);
        // The opaque twin is optional: a checkout without it still draws the translucent frame,
        // but if its directory exists a failure to render is a real error.
        if([NSFileManager.defaultManager fileExistsAtPath:opaqueAssets(config)]){
            error.clear();
            CGImageRef opaque=opaqueImage(config,s,screen.backingScaleFactor,error);
            if(opaque)CGImageRelease(opaque);
            else if(!error.empty())return "ERROR: Oxygen opaque panel: "+error+"\n";
        }
    }
    return {};
}
// backgroundOwner names a bundle identifier (or, for bundle-less processes, a process name).
inline bool ownsBackground(NSDictionary *config){
    NSString *owner=config[@"backgroundOwner"] ?: @"com.apple.controlcenter";
    return [owner isEqual:NSBundle.mainBundle.bundleIdentifier ?: NSProcessInfo.processInfo.processName];
}
// KWin 6.8's blur behind a Plasma panel (plugins/blur, kwinrc Effect-blur): BlurStrength 1-15
// (default 15), Saturation 100-500 (default 150) and NoiseStrength 0-14 (default 5).
// Without WindowServer's Kawase hook, Core Animation's gaussianBlur stands in: inputRadius is
// the Gaussian sigma of KWin's blur at each strength, measured on an impulse with KWin's
// shaders (make kawase-sigma; radius 2/4/8/16 pt -> sigma 3.6/7.5/15.5/31.4 px at 2x).
constexpr double blurSigma[16]={0,2.01,2.61,6.97,8.23,14.79,18.09,21.51,24.64,27.85,43.65,52.38,61.63,71.02,80.08,89.54};
// WindowServer's Kawase hook (kawase.c), when on, renders every blurred backdrop,
// this one included, with KWin's own passes, saturation and noise instead. The
// backdrop is captured at device resolution, as KWin's render target, which blur.cpp copies to
// logical size itself. KWin reads only the blur shape's bounding rect, with clamp-to-edge
// textures (expandSize only enlarges repaints), so the backdrop has no margin.
// The blur's onscreen pass multiplies its result by colorTransformMatrix(Saturation / 100, 1.0)
// (blur.cpp): the colorMatrix filter after the blur. Plasma still sends the theme's
// [ContrastEffect] values, but KWin 6.8 has no backgroundcontrast effect to receive them.
struct ColorMatrix {float m[20];};
inline ColorMatrix saturationMatrix(double saturation){
    const double l[3]={.2126,.7152,.0722};
    ColorMatrix out{};
    for(int row=0;row<3;++row)
        for(int col=0;col<3;++col)out.m[row*5+col]=float((1-saturation)*l[col]+(row==col?saturation:0));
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
inline bool kwinFilters(NSVisualEffectView *view,Blur blur){
    const double sigma=blurSigma[blur.strength];
    CALayer *backdrop=view.layer?findBackdrop(view.layer):nil;
    Class filterClass=NSClassFromString(@"CAFilter");
    if(!backdrop || !filterClass)return false;
    auto filter=[&](NSString *type){return ((id(*)(Class,SEL,NSString *))objc_msgSend)(filterClass,sel_registerName("filterWithType:"),type);};
    NSMutableArray *filters=[NSMutableArray new];
    // Without inputNormalizeEdges, blur_surface fails on a layer shorter than 2.8 x radius,
    // which the 48 pt panel is from strength 6 up (make probe-backdrop-edge). It also comes
    // closest to KWin's clamp-to-edge (make probe-backdrop-kwin).
    SEL wrap=sel_registerName("valueWithCAColorMatrix:");
    if(sigma){
        id gaussian=filter(@"gaussianBlur");
        [gaussian setValue:@(sigma) forKey:@"inputRadius"];[gaussian setValue:@YES forKey:@"inputNormalizeEdges"];[filters addObject:gaussian];
        if(blur.saturation!=100 && [NSValue respondsToSelector:wrap]){
            id matrix=filter(@"colorMatrix");
            [matrix setValue:((NSValue *(*)(Class,SEL,ColorMatrix))objc_msgSend)(NSValue.class,wrap,saturationMatrix(blur.saturation/100.0)) forKey:@"inputColorMatrix"];
            [filters addObject:matrix];
        }
    }
    [CATransaction begin];[CATransaction setDisableActions:YES];
    backdrop.filters=filters;
    if([backdrop respondsToSelector:sel_registerName("setMarginWidth:")])[backdrop setValue:@0 forKey:@"marginWidth"];
    if([backdrop respondsToSelector:sel_registerName("setScale:")])[backdrop setValue:@1 forKey:@"scale"];
    for(CALayer *sibling in backdrop.superlayer.sublayers)if(sibling!=backdrop)sibling.hidden=YES; // AppKit's material tints
    [CATransaction commit];
    return true;
}
// AppKit creates the backdrop a run-loop turn after the view first displays: retry briefly,
// only after a reconfiguration, never while idle.
inline void applyKWinFilters(NSVisualEffectView *view,NSString *key,Blur blur,int attempts=20){
    if(!view.window || ![view.identifier isEqual:key] || kwinFilters(view,blur) || attempts<=0)return;
    __weak NSVisualEffectView *weak=view;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,25*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        if(NSVisualEffectView *strong=weak)applyKWinFilters(strong,key,blur,attempts-1);
    });
}
// One click-through window per display holding, bottom to top, what KWin draws for a panel:
// the blurred backdrop inside the panel mask, the panel shadow
// (PanelShadows tiles placed by ShadowItem), then the cached Oxygen frame. Layer contents are
// cached images, so WindowServer composites them without drawing in this process.
// The panel background's opacity animation (Panel.qml:142-147): the layer keeps the new value
// and cross-fades from whatever it shows now, with Kirigami's OutCubic as Core Animation
// control points, so the same curves animate here as in Plasma.
inline void animateOpacity(CALayer *layer,double target){
    if(!layer)return;
    // QML's Behavior runs when the target changes, not for repeated assignments of
    // the same target. Keep an in-flight fade's original deadline.
    if(layer.opacity==(float)target)return;
    double from=layer.presentationLayer?layer.presentationLayer.opacity:layer.opacity;
    [CATransaction begin];[CATransaction setDisableActions:YES];
    layer.opacity=(float)target;
    [CATransaction commit];
    if(std::fabs(from-target)<1e-6){[layer removeAnimationForKey:@"panelOpacity"];return;}
    CABasicAnimation *animation=[CABasicAnimation animationWithKeyPath:@"opacity"];
    animation.fromValue=@(from);animation.toValue=@(target);
    animation.duration=MAK4_PANEL_LONG_DURATION/1000.0;
    animation.timingFunction=[CAMediaTimingFunction functionWithControlPoints:(float)mak4_panel_out_cubic[0] :(float)mak4_panel_out_cubic[1] :(float)mak4_panel_out_cubic[2] :(float)mak4_panel_out_cubic[3]];
    [layer addAnimation:animation forKey:@"panelOpacity"];
}
// Panel.qml:151-179 keeps the translucent frame at full opacity during a fade,
// then makes it invisible at panelOpacity == 1. A discrete layer animation holds
// it until that endpoint without a completion block or an idle timer. Fading back
// shows it immediately. Missing optional solid artwork keeps the translucent frame.
inline void animatePanelOpacity(CALayer *translucent,CALayer *opaque,double target,bool animate=true){
    if(!translucent || !opaque)return;
    if(!animate){
        [CATransaction begin];[CATransaction setDisableActions:YES];
        opaque.opacity=(float)target;
        translucent.opacity=target==1 && opaque.contents?0:1;
        [opaque removeAnimationForKey:@"panelOpacity"];
        [translucent removeAnimationForKey:@"translucentVisibility"];
        [CATransaction commit];
        return;
    }
    const bool changed=opaque.opacity!=(float)target;
    animateOpacity(opaque,target);
    const float visible=target==1 && opaque.contents?0:1;
    if(!changed && translucent.opacity==visible)return;
    [CATransaction begin];[CATransaction setDisableActions:YES];
    translucent.opacity=visible;
    [translucent removeAnimationForKey:@"translucentVisibility"];
    if(!visible && [opaque animationForKey:@"panelOpacity"]){
        CAKeyframeAnimation *hold=[CAKeyframeAnimation animationWithKeyPath:@"opacity"];
        hold.values=@[@1,@0];hold.keyTimes=@[@0,@1];hold.calculationMode=kCAAnimationDiscrete;
        hold.duration=MAK4_PANEL_LONG_DURATION/1000.0;
        [translucent addAnimation:hold forKey:@"translucentVisibility"];
    }
    [CATransaction commit];
}
struct Background {
    NSMutableArray<NSPanel *> *windows=[NSMutableArray new];
    NSMutableArray<NSValue *> *regions=[NSMutableArray new]; // per window, the coverage region
    std::vector<menuSpaces::Target> spaceTargets;
    bool embedded=false;
    std::vector<NSRect> baseFrames;
    std::vector<double> poses; // per window floatingness; empty uses the shared value
    struct ScreenSpec { NSRect frame; double scale; };
    static void renderEndpoint(NSDictionary *config, const mak4_panel_insets &margins, const ScreenSpec &screen, double value, int kind) {
        @autoreleasepool {
            NSMutableDictionary *pose = [config mutableCopy];
            pose[@"integrated"] = @NO;
            pose[@"floatingness"] = @(value);
            auto s = surface(pose, screen.frame, margins);
            std::string error;
            CGImageRef rendered = nullptr;
            if (kind == 0) rendered = image(pose, s, screen.scale, error);
            else if (kind == 1) rendered = opaqueImage(pose, s, screen.scale, error);
            else rendered = menuPanel::stretchMask([assets(pose) UTF8String], location(pose), s.borders, NSWidth(s.frame), NSHeight(s.frame), screen.scale, error);
            mak4_panel_raster_use(nullptr, rendered, s.geometry.frame.x, MAK4_PANEL_FLOATING_GAP);
            if (rendered) CGImageRelease(rendered);
        }
    }
    static dispatch_group_t prepareAsync(NSDictionary *config) {
        if (!assets(config)) return nil;
        NSDictionary *snapshot = [config copy];
        mak4_panel_insets margins = fixedMargins(snapshot);
        std::vector<ScreenSpec> specs;
        for (NSScreen *screen in NSScreen.screens)
            specs.push_back({screen.frame, screen.backingScaleFactor});
        if (specs.empty()) return nil;
        dispatch_group_t group = dispatch_group_create();
        dispatch_queue_t queue = dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0);
        size_t total = specs.size() * 6;
        for (size_t i = 0; i < total; ++i) {
            ScreenSpec spec = specs[i / 6];
            double value = ((i % 6) / 3) ? 1.0 : 0.0;
            int kind = int(i % 3);
            dispatch_group_async(group, queue, ^{
                renderEndpoint(snapshot, margins, spec, value, kind);
            });
        }
        return group;
    }
    void prepare(NSDictionary *config){
        dispatch_group_t group = prepareAsync(config);
        if (group) dispatch_group_wait(group, DISPATCH_TIME_FOREVER);
    }
    NSView *content(NSPanel *panel) const {
        if(!embedded)return panel.contentView;
        for(NSView *view in panel.contentView.subviews)
            if([view.identifier isEqual:@"mak4.panel-artwork"])return view;
        return nil;
    }
    // Layers of one window: [8 shadow tiles, frame, opaque frame].
    enum {ShadowLayers=8};
    void update(NSDictionary *config,NSIndexSet *visibleScreens=nil,NSInteger level=backgroundLevel,const std::vector<menuSpaces::Target> *targets=nullptr,NSArray<NSPanel *> *hosts=nil,bool updateAppearance=true){
        NSArray *coverageSnapshot=updateAppearance?coverage(config):nil;
        if(embedded!=(hosts!=nil)){clear();embedded=hosts!=nil;}
        NSArray<NSScreen *> *screens=NSScreen.screens;
        if(hosts){
            windows=[hosts mutableCopy];
            NSMutableArray<NSScreen *> *expanded=[NSMutableArray new];
            for(const auto &target:*targets)[expanded addObject:target.screen];
            screens=expanded;spaceTargets=*targets;
        }else if(targets){
            NSMutableArray<NSScreen *> *expanded=[NSMutableArray new];
            NSMutableArray<NSPanel *> *next=[NSMutableArray new];
            NSMutableArray *remaining=[windows mutableCopy];
            for(const auto &target:*targets){
                [expanded addObject:target.screen];
                NSPanel *found=nil;
                for(NSPanel *panel in remaining)if(menuSpaces::target(panel).key()==target.key()){found=panel;break;}
                [next addObject:found ?: (NSPanel *)NSNull.null];
                if(found)[remaining removeObjectIdenticalTo:found];
            }
            for(NSPanel *panel in remaining){panel.identifier=nil;[panel orderOut:nil];[panel close];}
            windows=next;screens=expanded;spaceTargets=*targets;
        }else if(!spaceTargets.empty()){clear();spaceTargets.clear();}
        while(windows.count>screens.count){[windows.lastObject orderOut:nil];[windows.lastObject close];[windows removeLastObject];}
        NSColor *fallback=background(config);
        Blur blur=blurSettings(config);
        bool shadows=config[@"shadow"]?[config[@"shadow"] boolValue]:true;
        menuPanel::Shadow tiles{};std::string error;
        bool haveShadow=shadows && assets(config) && menuPanel::shadow([assets(config) UTF8String],tiles,error);
        [regions removeAllObjects];
        baseFrames.clear();
        const double shared=floatingness;
        mak4_raster_transition transition{};
        for(NSUInteger i=0;i<screens.count;++i){
            if(i<poses.size())floatingness=poses[i];
            NSScreen *screen=screens[i];Surface s=targets?surface(config,screen,(*targets)[i].fullscreen):surface(config,screen);
            mak4_panel_shadow shadow{};
            if(haveShadow){
                mak4_panel_size sizes[8];for(int t=0;t<8;++t)sizes[t]={tiles.sizes[t][0],tiles.sizes[t][1]};
                shadow=mak4_panel_shadow_layout(s.geometry,sizes,{tiles.hints[0],tiles.hints[1],tiles.hints[2],tiles.hints[3]});
            }
            const mak4_panel_insets p=shadow.padding;
            // The window grows by the shadow padding; Plasma's y-down rectangles map into it.
            NSRect frame=NSMakeRect(NSMinX(s.window)-p.left,NSMinY(s.window)-p.bottom,NSWidth(s.window)+p.left+p.right,NSHeight(s.window)+p.top+p.bottom);
            // Embedded panels keep one native window envelope for the entire
            // floating transition. Only its composed contents change geometry.
            if(embedded && [config[@"floating"] boolValue] && !(*targets)[i].fullscreen){
                NSMutableDictionary *pose=[config mutableCopy];pose[@"integrated"]=@NO;
                const mak4_panel_insets margins=fixedMargins(config);
                for(int gap=0;gap<=MAK4_PANEL_FLOATING_GAP;++gap){
                    pose[@"floatingness"]=@(double(gap)/MAK4_PANEL_FLOATING_GAP);
                    Surface candidate=surface(pose,screen.frame,margins);
                    mak4_panel_insets padding{};
                    if(haveShadow){
                        mak4_panel_size sizes[8];for(int t=0;t<8;++t)sizes[t]={tiles.sizes[t][0],tiles.sizes[t][1]};
                        padding=mak4_panel_shadow_layout(candidate.geometry,sizes,{tiles.hints[0],tiles.hints[1],tiles.hints[2],tiles.hints[3]}).padding;
                    }
                    NSRect extent=NSMakeRect(NSMinX(candidate.window)-padding.left,NSMinY(candidate.window)-padding.bottom,
                        NSWidth(candidate.window)+padding.left+padding.right,NSHeight(candidate.window)+padding.top+padding.bottom);
                    frame=NSUnionRect(frame,extent);
                }
            }
            baseFrames.push_back(frame);
            auto local=[&](double x,double y,double w,double h){return NSMakeRect(NSMinX(s.window)-NSMinX(frame)+x,NSMaxY(s.window)-NSMinY(frame)-y-h,w,h);};
            if(i==windows.count || (id)windows[i]==NSNull.null || !content(windows[i])){
                NSPanel *panel=embedded?windows[i]:[[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
                if(!embedded){
                panel.identifier=@"mak4.panel-background";panel.level=backgroundLevel;
                panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;panel.ignoresMouseEvents=YES;
                panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
                if(targets)menuSpaces::bind(panel,(*targets)[i]);
                else panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
                }
                // Subviews: the effect view (backdrop) below an overlay holding shadow and frame.
                NSView *view=[[NSView alloc] initWithFrame:NSMakeRect(0,0,NSWidth(frame),NSHeight(frame))];
                view.identifier=@"mak4.panel-artwork";
                view.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
                NSVisualEffectView *effect=[[NSVisualEffectView alloc] initWithFrame:NSZeroRect];
                effect.blendingMode=NSVisualEffectBlendingModeBehindWindow;effect.state=NSVisualEffectStateActive;effect.hidden=YES;
                NSView *overlay=[[NSView alloc] initWithFrame:view.bounds];
                overlay.wantsLayer=YES;overlay.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
                NSMutableArray *layers=[NSMutableArray new];
                for(int t=0;t<ShadowLayers+2;++t){
                    CALayer *layer=[CALayer layer];
                    // Panel.qml:141 has no initialiser, so panelOpacity starts at 0 (translucent).
                    if(t==ShadowLayers+1)layer.opacity=0;
                    [layers addObject:layer];
                }
                overlay.layer.sublayers=layers;
                [view addSubview:effect];[view addSubview:overlay];
                if(embedded)[panel.contentView addSubview:view positioned:NSWindowBelow relativeTo:nil];
                else {panel.contentView=view;if(i==windows.count)[windows addObject:panel];else windows[i]=panel;}
            }
            NSPanel *panel=windows[i];
            if(targets)menuSpaces::bind(panel,(*targets)[i]);
            if(!embedded)panel.level=level;
            if(!NSEqualRects(panel.frame,frame))[panel setFrame:frame display:NO];
            NSView *artwork=content(panel);artwork.frame=panel.contentView.bounds;
            NSVisualEffectView *effect=(NSVisualEffectView *)artwork.subviews.firstObject;
            NSArray<CALayer *> *layers=artwork.subviews.lastObject.layer.sublayers;
            CALayer *frameLayer=layers[ShadowLayers];
            CALayer *opaqueLayer=layers[ShadowLayers+1];
            NSRect panelRect=local(s.geometry.frame.x,s.geometry.frame.y,s.geometry.frame.w,s.geometry.frame.h);
            [regions addObject:[NSValue valueWithRect:NSRectFromCGRect(mak4_coverage_region(NSRectToCGRect(s.window),NSRectToCGRect(screen.frame),location(config),1))]];
            CGFloat scale=screen.backingScaleFactor;
            CGImageRef rendered=image(config,s,scale,error);
            mak4_panel_raster_use(&transition,rendered,s.geometry.frame.x,MAK4_PANEL_FLOATING_GAP);
            [CATransaction begin];[CATransaction setDisableActions:YES];
            // Backdrop inside the panel mask; reconfigured only when its inputs change.
            double sigma=blurSigma[rendered?std::clamp(blur.strength,0,15):0];
            auto mask=mak4_panel_mask_scale_matches(panel,scale)?menuPanel::stretchMask:menuPanel::mask;
            CGImageRef shape=sigma?mask([assets(config) UTF8String],location(config),s.borders,NSWidth(s.frame),NSHeight(s.frame),scale,error):nullptr;
            mak4_panel_raster_use(&transition,shape,s.geometry.frame.x,MAK4_PANEL_FLOATING_GAP);
            NSString *key=[NSString stringWithFormat:@"%g/%d/%d/%p/%@",sigma,blur.saturation,blur.noise,shape,NSStringFromRect(panelRect)];
            bool reconfigure=![effect.identifier isEqual:key];
            if(reconfigure){effect.identifier=key;effect.hidden=!shape;effect.frame=panelRect;effect.maskImage=mak4_panel_mask_image(shape,panelRect.size,scale);}
            if(shape)CGImageRelease(shape);
            for(int t=0;t<ShadowLayers;++t){
                CALayer *tile=layers[t];const mak4_panel_shadow_tile &st=shadow.tiles[t];
                if(!haveShadow || !(st.dest.w>0 && st.dest.h>0)){tile.contents=nil;tile.hidden=YES;continue;}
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
                if((__bridge id)rendered!=frameLayer.contents)frameLayer.contents=(__bridge id)rendered;
                frameLayer.contentsScale=scale;frameLayer.backgroundColor=nil;
                CGImageRelease(rendered);
            }else {frameLayer.contents=nil;frameLayer.backgroundColor=fallback.CGColor;}
            // The opaque twin sits above the translucent frame; applyAppearance() fades it in.
            if(!NSEqualRects(opaqueLayer.frame,panelRect))opaqueLayer.frame=panelRect;
            opaqueLayer.contentsScale=scale;opaqueLayer.hidden=NO;
            std::string opaqueError;
            CGImageRef opaque=opaqueImage(config,s,scale,opaqueError);
            mak4_panel_raster_use(&transition,opaque,s.geometry.frame.x,MAK4_PANEL_FLOATING_GAP);
            if(opaque){
                if((__bridge id)opaque!=opaqueLayer.contents)opaqueLayer.contents=(__bridge id)opaque;
                CGImageRelease(opaque);
            }else opaqueLayer.contents=nil;
            [CATransaction commit];
            if(!embedded && (!visibleScreens || [visibleScreens containsIndex:i])){
                if(!panel.visible)[panel orderFrontRegardless];
            }else if(!embedded && panel.visible)[panel orderOut:nil];
            // AppKit builds the effect view's backdrop when its window displays; swap the filters then.
            if(reconfigure && !effect.hidden)applyKWinFilters(effect,key,blur);
        }
        floatingness=shared;
        mak4_panel_raster_settle(&transition);
        if(updateAppearance)applyAppearance(config,coverageSnapshot);
    }
    // panelOpacity for every display: Panel.qml's target from the opacity setting, the floating
    // flag and whether a window covers the panel. Putting panelCovered in the config pins the
    // covered state, so both appearances can be looked at without a window to cover the panel.
    // The window snapshot applyAppearance needs, or nil when coverage cannot matter:
    // a fixed opacity mode or a pinned state never queries WindowServer. One snapshot
    // serves every display. Take it before moving or relayering this process's own
    // windows: the query first waits for those pending changes to commit (~12 ms),
    // and coverage only counts ordinary application windows, never these surfaces.
    static NSArray *coverage(NSDictionary *config){
        return CFBridgingRelease(mak4_background_coverage((__bridge CFDictionaryRef)config));
    }
    void applyAppearance(NSDictionary *config){applyAppearance(config,coverage(config));}
    void applyAppearance(NSDictionary *config,NSArray *coverage,NSIndexSet *indices=nil,
        bool (^covered)(NSRect,uint64_t)=nil,bool animate=true){
        if(!config || windows.count!=regions.count)return;
        struct mak4_panel_appearance appearance={MAK4_PANEL_ADAPTIVE,0,0,1,0};
        id mode=config[@"opacityMode"];
        appearance.mode=mak4_panel_opacity_mode(mode?[mode UTF8String]:nullptr,mak4_panel_theme_read([assets(config) fileSystemRepresentation]).adaptiveTransparency);
        const bool pinned=config[@"panelCovered"]!=nil;
        const bool pinnedCovered=[config[@"panelCovered"] boolValue];
        const double reference=mak4_coverage_primary_height();
        NSArray<NSScreen *> *screens=NSScreen.screens;
        for(NSUInteger i=0;i<windows.count;++i){
            if(indices && ![indices containsIndex:i])continue;
            NSDictionary *resolved=i<spaceTargets.size()?presentationConfiguration(config,spaceTargets[i].fullscreen):i<screens.count?presentationConfiguration(config,screens[i]):config;
            appearance.floating=[resolved[@"floating"] boolValue];
            uint64_t space=i<spaceTargets.size()?spaceTargets[i].space:0;
            appearance.screenCovered=pinned?pinnedCovered:covered?covered(regions[i].rectValue,space):mak4_windows_cover((__bridge CFArrayRef)coverage,NSRectToCGRect(regions[i].rectValue),reference);
            NSArray<CALayer *> *layers=content(windows[i]).subviews.lastObject.layer.sublayers;
            animatePanelOpacity(layers[ShadowLayers],layers[ShadowLayers+1],mak4_panel_appearance_resolve(appearance).opaque?1.0:0.0,animate);
        }
    }
    void clear(){for(NSPanel *panel in windows){if(embedded)[content(panel) removeFromSuperview];else {[panel orderOut:nil];[panel close];}}[windows removeAllObjects];[regions removeAllObjects];spaceTargets.clear();baseFrames.clear();}
    // The panelOpacity the first display's opaque layer targets (0 translucent, 1 opaque), for
    // the preview's status line.
    double panelOpacity() const {
        if(!windows.count || windows.count!=regions.count)return 0;
        CALayer *opaque=content(windows[0]).subviews.lastObject.layer.sublayers[ShadowLayers+1];
        return opaque.opacity;
    }
};
}}
