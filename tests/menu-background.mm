// The shared Plasma panel background: one click-through window per display below the surfaces,
// placed and bordered by the Plasma 6 rules, re-rendered only when geometry changes.
#import <AppKit/AppKit.h>
#include "../src/menubar/panel-background.hpp"
#include <stdexcept>
#include <cstdio>
static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
// renderInContext reads model values, so this checks the settled composition
// independently of WindowServer's backdrop capture and animation timing.
static NSData *pixels(CALayer *layer){
    const size_t w=64,h=24;
    NSMutableData *data=[NSMutableData dataWithLength:w*h*4];
    CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
    CGContextRef context=CGBitmapContextCreate(data.mutableBytes,w,h,8,w*4,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    require(context,"pixel comparison context missing");
    [layer renderInContext:context];CGContextRelease(context);
    return data;
}
int main(){@autoreleasepool{try{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NSString *assets=[NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"assets/oxygen-panel"];
    NSString *me=NSBundle.mainBundle.bundleIdentifier ?: NSProcessInfo.processInfo.processName;
    NSDictionary *docked=@{@"panelAssets":assets,@"backgroundOwner":me,@"location":@"top",@"thickness":@24};
    require(menuSurface::validatePanel(docked).empty(),"Oxygen config rejected");
    require(menuSurface::ownsBackground(docked) && !menuSurface::ownsBackground(@{}),"backgroundOwner not matched by process");
    menuSurface::Background background;
    background.update(docked);
    NSArray<NSScreen *> *screens=NSScreen.screens;
    require(background.windows.count==screens.count,"not one background per display");
    for(NSUInteger i=0;i<screens.count;++i){
        NSPanel *panel=background.windows[i];NSScreen *screen=screens[i];
        menuSurface::Surface s=menuSurface::surface(docked,screen);
        require([panel.identifier isEqual:@"mak4.panel-background"] && panel.level==menuSurface::backgroundLevel && panel.level<menuSurface::menuLevel,"wrong identity or level");
        require(panel.ignoresMouseEvents && !panel.opaque && panel.visible,"background must be visible, transparent and click-through");
        // KWin's shadow: Oxygen's 8 pt hint margin below a docked top panel, nowhere else.
        NSRect withShadow=NSMakeRect(NSMinX(s.window),NSMinY(s.window)-8,NSWidth(s.window),NSHeight(s.window)+8);
        require(NSEqualRects(panel.frame,withShadow) && NSMaxY(s.window)==NSMaxY(screen.frame) && NSWidth(s.window)==NSWidth(screen.frame),"docked top panel and its shadow not across the top edge");
        require(s.borders==kdePanel::BottomBorder,"docked full-width top panel must draw only its bottom border");
        NSArray<CALayer *> *layers=panel.contentView.subviews.lastObject.layer.sublayers;
        CALayer *layer=layers[menuSurface::Background::ShadowLayers];
        CGImageRef shown=(__bridge CGImageRef)layer.contents;
        require(NSEqualRects(layer.frame,NSMakeRect(0,8,NSWidth(s.window),24)),"frame layer not above the shadow band");
        // Above the translucent frame: the opaque twin, faded in by panelOpacity.
        CALayer *opaque=layers[menuSurface::Background::ShadowLayers+1];
        require(NSEqualRects(opaque.frame,layer.frame) && opaque.contents,"opaque Oxygen twin not above the frame");
        // Below it: AppKit's backdrop (in the Oxygen mask) carrying KWin's blur and contrast.
        NSVisualEffectView *effect=(NSVisualEffectView *)panel.contentView.subviews.firstObject;
        require([effect isKindOfClass:NSVisualEffectView.class] && !effect.hidden && effect.maskImage && NSEqualRects(effect.frame,layer.frame),"backdrop view missing");
        CALayer *backdrop=nil;
        for(int turn=0;turn<40 && !(backdrop && backdrop.filters.count==2);++turn){
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.025]];
            backdrop=effect.layer?menuSurface::findBackdrop(effect.layer):nil;
        }
        require(backdrop && backdrop.filters.count==2 && fabs([[backdrop.filters[0] valueForKey:@"inputRadius"] doubleValue]-89.54)<0.01,"KWin blur and contrast filters not on the backdrop");
        require([[backdrop valueForKey:@"marginWidth"] doubleValue]==150 && [[backdrop valueForKey:@"scale"] doubleValue]==0.25,"KWin's expandSize/downsampling not used");
        NSUInteger tiles=0;CALayer *bottom=nil;
        for(NSUInteger t=0;t<menuSurface::Background::ShadowLayers;++t)if(!layers[t].hidden){++tiles;bottom=layers[t];}
        require(tiles==1 && NSEqualRects(bottom.frame,NSMakeRect(0,0,NSWidth(s.window),16)) && bottom.contents,"docked shadow is not one 16 pt bottom tile, half under the panel");
        std::string error;CGImageRef expected=menuSurface::image(docked,s,screen.backingScaleFactor,error);
        require(shown && shown==expected,"layer does not show the cached Oxygen image");
        require(CGImageGetWidth(shown)==(size_t)(NSWidth(s.frame)*screen.backingScaleFactor) && CGImageGetHeight(shown)==(size_t)(24*screen.backingScaleFactor),"image not at pixel size");
        CGImageRelease(expected);
    }
    // KWin's contrast matrix for Oxygen: 0.15 * saturation(1.9) plus 0.175 (0.5 * 0.35).
    menuSurface::ColorMatrix m=menuSurface::contrastMatrix();
    require(fabs(m.m[0]-0.15*(1.9-0.9*.2126))<1e-6 && fabs(m.m[1]-0.15*(-0.9*.7152))<1e-6 && fabs(m.m[3]-0.175)<1e-6 && m.m[18]==1 && m.m[19]==0,"contrast matrix differs from KWin");
    float sum=m.m[0]+m.m[1]+m.m[2]+m.m[3];
    require(fabs(sum-(0.15+0.175))<1e-6,"grey must stay grey: 0.15 x + 0.175");
    // Unchanged geometry: same cached image and backdrop, nothing re-rendered or replaced.
    unsigned long renders=background.renders;NSArray *windows=[background.windows copy];
    NSString *configured=background.windows.firstObject.contentView.subviews.firstObject.identifier;
    background.update(docked);
    require(background.renders==renders && [windows isEqualToArray:background.windows] && [background.windows.firstObject.contentView.subviews.firstObject.identifier isEqual:configured],"unchanged update did work");
    // Status-only previews must neither cover native app menus nor stay visible
    // after the native slots disappear (fullscreen/autohide).
    background.update(docked,[NSIndexSet indexSet],menuSurface::statusBackgroundLevel);
    for(NSPanel *panel in background.windows)
        require(!panel.visible && panel.level<NSMainMenuWindowLevel && panel.ignoresMouseEvents,"hidden-native status preview covered the menu bar");
    background.update(docked,[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(0,screens.count)],menuSurface::statusBackgroundLevel);
    for(NSPanel *panel in background.windows)
        require(panel.visible && panel.level<NSMainMenuWindowLevel && !panel.keyWindow && panel.ignoresMouseEvents,"status-only background obscures native menus or takes focus");
    NSRect nativeScreen=NSMakeRect(0,0,1440,900);
    require(menuSurface::sharesNativeBackground(NSMakeRect(0,876,1440,24),nativeScreen,24),"attached native-height preview must reuse the native background");
    require(!menuSurface::sharesNativeBackground(NSMakeRect(0,852,1440,48),nativeScreen,24) && !menuSurface::sharesNativeBackground(NSMakeRect(0,0,1440,24),nativeScreen,24),"thick/detached previews need their own background");
    // panelOpacity drives the opaque twin (Panel.qml:196-214); panelCovered pins the covered
    // state, so this does not depend on whatever windows happen to be on screen.
    auto opacity=[&](NSDictionary *extra){
        NSMutableDictionary *c=[docked mutableCopy];
        for(NSString *key in extra)c[key]=extra[key];
        background.update(c);
        CALayer *l=background.windows.firstObject.contentView.subviews.lastObject.layer.sublayers[menuSurface::Background::ShadowLayers+1];
        return l.opacity;
    };
    require(opacity(@{@"panelCovered":@NO})==0,"an uncovered adaptive panel must be translucent");
    require(opacity(@{@"panelCovered":@YES})==1,"a covered adaptive panel must be opaque");
    NSArray<CALayer *> *appearanceLayers=background.windows.firstObject.contentView.subviews.lastObject.layer.sublayers;
    CALayer *translucent=appearanceLayers[menuSurface::Background::ShadowLayers];
    CALayer *solid=appearanceLayers[menuSurface::Background::ShadowLayers+1];
    require(translucent.opacity==0,"settled opaque mode must stop painting the translucent frame");
    CAKeyframeAnimation *hold=(CAKeyframeAnimation *)[translucent animationForKey:@"translucentVisibility"];
    require([hold.calculationMode isEqual:kCAAnimationDiscrete] && [hold.values isEqual:@[@1,@0]] && fabs(hold.duration-0.2)<1e-9,"translucent frame must remain visible until the fade endpoint");
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.025]];
    CAAnimation *fade=[solid animationForKey:@"panelOpacity"];
    CAAnimation *visibility=[translucent animationForKey:@"translucentVisibility"];
    require(fade && visibility,"fade disappeared before its deadline");
    NSMutableDictionary *covered=[docked mutableCopy];covered[@"panelCovered"]=@YES;
    background.applyAppearance(covered);
    require([solid animationForKey:@"panelOpacity"]==fade && [translucent animationForKey:@"translucentVisibility"]==visibility,"unchanged appearance restarted the fade");
    // Compare the settled composite with the solid artwork alone. Drawing both
    // frames would change translucent edge pixels even when their body is opaque.
    CALayer *composite=[CALayer layer];composite.frame=CGRectMake(0,0,64,24);
    CALayer *under=[CALayer layer],*over=[CALayer layer],*reference=[CALayer layer];
    for(CALayer *l in @[under,over,reference])l.frame=composite.bounds;
    under.contents=translucent.contents;under.opacity=translucent.opacity;
    over.contents=solid.contents;reference.contents=solid.contents;
    composite.sublayers=@[under,over];
    require([pixels(composite) isEqual:pixels(reference)],"settled opaque edges differ from Oxygen's solid frame");
    require(opacity(@{@"panelCovered":@NO})==0 && translucent.opacity==1 && ![translucent animationForKey:@"translucentVisibility"],"fading back must show the translucent frame immediately");
    require(opacity(@{@"opacityMode":@"opaque"})==1,"the opaque setting must be opaque");
    require(opacity(@{@"opacityMode":@"translucent",@"panelCovered":@YES})==0,"the translucent setting must ignore covering");
    // Floating: the window keeps 8 pt gaps; the frame is inside them with every border.
    NSMutableDictionary *floating=[docked mutableCopy];floating[@"floating"]=@YES;floating[@"location"]=@"bottom";
    background.update(floating);
    NSScreen *screen=screens.firstObject;menuSurface::Surface s=menuSurface::surface(floating,screen);
    CALayer *layer=background.windows.firstObject.contentView.subviews.lastObject.layer.sublayers.lastObject;
    // Floating: the gap absorbs the shadow margin (Panel.qml's negative shadow margins).
    require(NSEqualRects(background.windows.firstObject.frame,s.window) && NSMinY(s.window)==NSMinY(screen.frame) && NSHeight(s.window)==40,"floating window wrong");
    require(NSEqualRects(layer.frame,NSMakeRect(8,8,NSWidth(screen.frame)-16,24)) && s.borders==kdePanel::AllBorders,"floating frame or borders wrong");
    require(background.renders>renders,"geometry change not rendered");
    // A centred custom length panel docked at the top draws its free ends.
    NSDictionary *centred=@{@"panelAssets":assets,@"location":@"top",@"thickness":@30,@"lengthMode":@"custom",@"alignment":@"center",@"minLength":@600,@"maxLength":@600};
    s=menuSurface::surface(centred,screen);
    require(NSWidth(s.window)==600 && s.borders==(kdePanel::BottomBorder|kdePanel::LeftBorder|kdePanel::RightBorder),"custom length panel borders wrong");
    // Without Oxygen assets the frame is the configured colour.
    background.update(@{@"location":@"top",@"background":@[@1,@0,@0]});
    layer=background.windows.firstObject.contentView.subviews.lastObject.layer.sublayers[menuSurface::Background::ShadowLayers];
    require(!layer.contents && layer.backgroundColor,"fallback colour not used");
    background.clear();
    // Integrated composition owns artwork views, never a second panel window.
    auto targets=menuSpaces::targets();
    require(!targets.empty(),"missing Space target for embedded composition");
    targets.resize(1);
    NSPanel *host=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,400,48)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    host.releasedWhenClosed=NO;host.identifier=@"mak4.panel";
    NSView *root=host.contentView,*task=[[NSView alloc] initWithFrame:root.bounds];[root addSubview:task];
    auto embeddedConfig=[docked mutableCopy];embeddedConfig[@"blurStrength"]=@0;embeddedConfig[@"contrast"]=@NO;
    background.update(embeddedConfig,nil,NSStatusWindowLevel,&targets,@[host]);
    require(background.windows.count==1 && background.windows[0]==host,"embedded artwork allocated another window");
    require(host.contentView==root && task.superview==root && background.content(host).superview==root,"embedded artwork replaced task composition");
    require(root.subviews.firstObject==background.content(host),"artwork is above task content");
    NSView *artwork=background.content(host);
    NSArray *layers=artwork.subviews.lastObject.layer.sublayers;
    embeddedConfig[@"integrated"]=@YES;embeddedConfig[@"floating"]=@YES;
    background.prepare(embeddedConfig);
    CGImageRef prepared[9]{};
    for(int gap=0;gap<=8;++gap){
        menuSurface::floatingness=gap/8.0;
        auto pose=menuSurface::surface(embeddedConfig,targets[0].screen,false);std::string error;
        prepared[gap]=menuSurface::image(embeddedConfig,pose,targets[0].screen.backingScaleFactor,error);
    }
    background.prepare(embeddedConfig);
    for(int gap=0;gap<=8;++gap){
        menuSurface::floatingness=gap/8.0;
        auto pose=menuSurface::surface(embeddedConfig,targets[0].screen,false);std::string error;
        CGImageRef cached=menuSurface::image(embeddedConfig,pose,targets[0].screen.backingScaleFactor,error);
        require(cached==prepared[gap],"animation artwork cache evicted a prepared pose");
        if(cached)CGImageRelease(cached);if(prepared[gap])CGImageRelease(prepared[gap]);
    }
    for(int gap=8;gap>=0;--gap){
        menuSurface::floatingness=gap/8.0;
        background.update(embeddedConfig,nil,NSStatusWindowLevel,&targets,@[host]);
        auto animated=menuSurface::surface(embeddedConfig,targets[0].screen,targets[0].fullscreen);
        require(background.content(host)==artwork && [artwork.subviews.lastObject.layer.sublayers isEqual:layers],"floating animation replaced artwork or layers");
        require(host.contentView==root && task.superview==root && background.windows[0]==host,"floating animation replaced host composition");
        require(NSHeight(animated.frame)==24,"floating animation changed panel body thickness");
    }
    menuSurface::floatingness=1;
    background.clear();
    require(task.superview==root && root.subviews.count==1,"clearing artwork destroyed the host contents");
    [host close];
    require(!background.windows.count,"clear left windows");
    // The coverage region is the panel moved 1 px in from its screen edge, intersected with the
    // display (PanelView::geometryByDistance, panelview.cpp:812-830; Panel.qml:120's +1).
    NSRect screenFrame=NSMakeRect(0,0,1440,900);
    require(NSEqualRects(menuSurface::dodgeRegion(NSMakeRect(0,876,1440,24),screenFrame,"top",1),NSMakeRect(0,875,1440,24)),"top coverage region wrong");
    require(NSEqualRects(menuSurface::dodgeRegion(NSMakeRect(0,0,1440,24),screenFrame,"bottom",1),NSMakeRect(0,1,1440,24)),"bottom coverage region wrong");
    auto windowInfo=[&](NSRect frame,int level,double alpha){
        CGRect cg=CGRectMake(NSMinX(frame),900-NSMaxY(frame),NSWidth(frame),NSHeight(frame));
        return @{
            (__bridge NSString *)kCGWindowBounds:(__bridge_transfer NSDictionary *)CGRectCreateDictionaryRepresentation(cg),
            (__bridge NSString *)kCGWindowLayer:@(level),
            (__bridge NSString *)kCGWindowAlpha:@(alpha),
            (__bridge NSString *)kCGWindowOwnerPID:@(getpid())};
    };
    NSRect region=NSMakeRect(0,875,1440,24);
    NSDictionary *ownWindow=windowInfo(NSMakeRect(0,200,1440,680),0,1);
    require(menuSurface::windowCovers(@[ownWindow],region,900),"an ordinary window of the background owner must count as coverage");
    require(!menuSurface::windowCovers(@[windowInfo(region,menuSurface::backgroundLevel,1),windowInfo(region,0,0),windowInfo(NSMakeRect(0,20,600,400),0,1)],region,900),"panel layers, transparent windows and distant windows must not cover the panel");
    require(!menuSurface::windowCovers(nil,region,900) && !menuSurface::windowCovers(@[ownWindow],NSZeroRect,900),"missing snapshots and empty regions must not cover the panel");
    for(NSDictionary *invalid in @[@{@"edge":@"top"},@{@"height":@24},@{@"panelStyle":@"frame"},@{@"location":@"left"},
                                     @{@"floating":@1},@{@"blurStrength":@16},@{@"contrast":@"yes"},@{@"thickness":@-1},@{@"lengthMode":@"auto"},@{@"alignment":@"middle"},
                                     @{@"panelAssets":@"/nonexistent/mak4-panel"},@{@"backgroundOwner":@""},
                                     @{@"opacityMode":@"opacity"},@{@"panelCovered":@"yes"}])
        require(!menuSurface::validatePanel(invalid).empty(),"invalid configuration accepted");
    menuPanel::clear();
    puts("PASS: one click-through Oxygen background per display below the surfaces; Plasma docked/floating/custom geometry and borders; adaptive panel opacity; cached idle updates; fallback colour; invalid configuration refused");
    return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
