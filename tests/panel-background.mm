// The panel background composed inside the host's own window (src/menubar/panel-background.hpp):
// Oxygen frame and KWin shadow layers, the floating animation, panelOpacity, KWin's blur
// saturation matrix and the window-coverage rule. Uses an unshown window of this process only.
#import <AppKit/AppKit.h>
#include "../src/menubar/window-coverage.h"
static NSWindow *queryWindow;
static NSRect queryBefore;
static unsigned coverageQueries;
static bool queryOrdered=true;
static CFArrayRef observeCoverage(CFDictionaryRef config){
    if(queryWindow && mak4_coverage_needed(config)){
        ++coverageQueries;
        queryOrdered &= NSEqualRects(queryWindow.frame,queryBefore);
    }
    return mak4_background_coverage(config);
}
#define mak4_background_coverage observeCoverage
#include "../src/menubar/panel-background.hpp"
#undef mak4_background_coverage
#include "../src/dock/frame.hpp"
#include "check.hpp"

static void maskStorage(const char *directory) {
    oxygenPanel::Assets assets(directory);
    bool coverage=true,frames=true,compact=true;
    for(auto side:{"north","south"})for(double scale:{1.,2.})for(unsigned borders=0;borders<16;++borders){
        oxygenPanel::Owned<CGContextRef,CGContextRelease> oldMask(oxygenPanel::context(128*scale,48*scale));
        for(auto &[part,r]:oxygenPanel::layout(assets,std::string("mask-")+side,128,48,borders))
            if(auto piece=oxygenPanel::piece(assets,std::string("mask-")+side+"-"+part,part))oxygenPanel::draw(oldMask,*piece,r,48,scale);
        oxygenPanel::Owned<CGImageRef,CGImageRelease> reference(CGBitmapContextCreateImage(oldMask));
        oxygenPanel::Owned<CGImageRef,CGImageRelease> mask(oxygenPanel::renderMask(assets,side,128,48,scale,borders));
        auto expected=imagePixels(reference),actual=imagePixels(mask);
        for(size_t i=3;i<expected.size();i+=4)coverage&=expected[i]==actual[i];
        compact&=CGImageGetBitsPerPixel(mask)==8 && CGImageGetBytesPerRow(mask)==CGImageGetWidth(mask);
        oxygenPanel::Owned<CGContextRef,CGContextRelease> oldFrame(oxygenPanel::context(128*scale,48*scale));
        auto full=CGRectMake(0,0,128,48);
        oxygenPanel::draw(oldFrame,assets.at(std::string(side)+"-center"),full,48,scale);
        CGContextSetBlendMode(oldFrame,kCGBlendModeDestinationIn);oxygenPanel::draw(oldFrame,reference,full,48,scale);
        CGContextSetBlendMode(oldFrame,kCGBlendModeNormal);
        for(auto &[part,r]:oxygenPanel::layout(assets,side,128,48,borders))if(part!="center")
            if(auto piece=oxygenPanel::piece(assets,std::string(side)+"-"+part,part))oxygenPanel::draw(oldFrame,*piece,r,48,scale);
        oxygenPanel::Owned<CGImageRef,CGImageRelease> oldImage(CGBitmapContextCreateImage(oldFrame));
        oxygenPanel::Owned<CGImageRef,CGImageRelease> image(oxygenPanel::render(assets,side,128,48,scale,borders));
        frames&=imagePixels(oldImage)==imagePixels(image);
    }
    check::that(compact,"Panel masks use one byte per pixel instead of four");
    check::that(coverage,"Alpha-only masks preserve all 64 side/scale/border combinations");
    check::that(frames,"Alpha-only masking preserves composed Oxygen frame pixels exactly");
}

// Renders a layer tree into 64x24 RGBA. renderInContext reads model values, so this is the
// settled composition, independent of animation timing.
static NSData *pixels(CALayer *layer) {
    const size_t w = 64, h = 24;
    NSMutableData *data = [NSMutableData dataWithLength:w * h * 4];
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(data.mutableBytes, w, h, 8, w * 4, space, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    [layer renderInContext:context];
    CGContextRelease(context);
    return data;
}

static NSDictionary *merged(NSDictionary *base, NSDictionary *extra) {
    NSMutableDictionary *out = [base mutableCopy];
    [out addEntriesFromDictionary:extra];
    return out;
}

// Layers of the artwork view: [8 shadow tiles, translucent frame, opaque frame].
static NSArray<CALayer *> *layersOf(menuSurface::Background &background, NSPanel *host) {
    return background.content(host).subviews.lastObject.layer.sublayers;
}

static void spaceOpacity() {
    CALayer *translucent=[CALayer layer],*opaque=[CALayer layer];
    opaque.opacity=0;
    menuSurface::animatePanelOpacity(translucent,opaque,1);
    check::that([opaque animationForKey:@"panelOpacity"]!=nil,"Coverage changes animate opacity within a Space");
    menuSurface::animatePanelOpacity(translucent,opaque,0,false);
    check::that(opaque.opacity==0 && translucent.opacity==1 && ![opaque animationForKey:@"panelOpacity"] && ![translucent animationForKey:@"translucentVisibility"],
                "Entering a desktop clears stale opacity animations immediately");
    menuSurface::Background background;
    for(uint64_t space:{41,42}){
        NSPanel *panel=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,64,24) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
        panel.releasedWhenClosed=NO;
        NSView *artwork=[[NSView alloc] initWithFrame:panel.contentView.bounds];artwork.wantsLayer=YES;
        NSMutableArray *layers=[NSMutableArray new];
        for(unsigned i=0;i<menuSurface::Background::ShadowLayers+2;++i)[layers addObject:[CALayer layer]];
        artwork.layer.sublayers=layers;[panel.contentView addSubview:artwork];
        [background.windows addObject:panel];[background.regions addObject:[NSValue valueWithRect:artwork.bounds]];
        menuSpaces::Target target;target.space=space;background.spaceTargets.push_back(target);
    }
    NSDictionary *config=@{@"opacityMode":@"adaptive",@"floating":@YES};
    __block NSUInteger calls=0;
    background.applyAppearance(config,nil,nil,^bool(NSRect,uint64_t space){++calls;return space==41;},false);
    CALayer *first=layersOf(background,background.windows[0])[menuSurface::Background::ShadowLayers+1];
    CALayer *second=layersOf(background,background.windows[1])[menuSurface::Background::ShadowLayers+1];
    check::that(calls==2 && first.opacity==1 && second.opacity==0,"Each Space resolves opacity from its own coverage");
    calls=0;
    background.applyAppearance(config,nil,[NSIndexSet indexSetWithIndex:1],^bool(NSRect,uint64_t){++calls;return true;},false);
    check::that(calls==1 && first.opacity==1 && second.opacity==1,"Updating the destination preserves the inactive Space's opacity");
    background.clear();
}

static void validation(NSDictionary *docked) {
    check::section("Configuration");
    check::that(menuSurface::validatePanel(docked).empty(), "the docked Oxygen configuration is accepted");
    bool refused = true;
    for (NSDictionary *invalid in @[@{@"edge": @"top"}, @{@"height": @24}, @{@"panelStyle": @"frame"}, @{@"location": @"left"},
                                     @{@"floating": @1}, @{@"blurStrength": @16}, @{@"contrast": @YES}, @{@"saturation": @99}, @{@"noiseStrength": @15}, @{@"thickness": @-1},
                                     @{@"panelAssets": @"/nonexistent/mak4-panel"}, @{@"opacityMode": @"opacity"}, @{@"panelCovered": @"yes"}])
        refused &= !menuSurface::validatePanel(invalid).empty();
    check::that(refused, "legacy keys, wrong types, out-of-range values and missing assets are refused");
}

static void composition(NSDictionary *docked, std::vector<menuSpaces::Target> &targets, NSPanel *host, NSView *root, NSView *tasks) {
    check::section("Composition inside the host window (48 pt docked)");
    menuSurface::Background background;
    background.update(docked, nil, NSStatusWindowLevel, &targets, @[host]);
    NSScreen *screen = targets[0].screen;
    auto s = menuSurface::surface(docked, screen, false);
    NSView *artwork = background.content(host);
    check::that(background.windows.count == 1 && background.windows[0] == host, "no window other than the host is allocated");
    check::that(host.contentView == root && tasks.superview == root && artwork.superview == root, "artwork joins the host's content view");
    check::that(root.subviews.firstObject == artwork, "artwork is below the task content");
    // KWin shadow: Oxygen's 8 pt hint margin below a docked top panel only.
    check::that(NSEqualRects(host.frame, NSMakeRect(NSMinX(s.window), NSMinY(s.window) - 8, NSWidth(s.window), NSHeight(s.window) + 8)),
                "host frame is the panel plus the 8 pt shadow margin below it");
    check::equal(s.borders, unsigned(kdePanel::BottomBorder), "docked full-width panel draws only its bottom border");
    NSArray<CALayer *> *layers = layersOf(background, host);
    CALayer *frame = layers[menuSurface::Background::ShadowLayers], *opaque = layers[menuSurface::Background::ShadowLayers + 1];
    check::that(NSEqualRects(frame.frame, NSMakeRect(0, 8, NSWidth(s.window), 48)), "frame layer sits above the shadow band");
    check::that(NSEqualRects(opaque.frame, frame.frame) && opaque.contents, "the opaque Oxygen frame is stacked over it");
    NSUInteger tiles = 0;
    CALayer *bottom = nil;
    for (NSUInteger t = 0; t < menuSurface::Background::ShadowLayers; ++t)
        if (!layers[t].hidden) { ++tiles; bottom = layers[t]; }
    check::that(tiles == 1 && NSEqualRects(bottom.frame, NSMakeRect(0, 0, NSWidth(s.window), 16)) && bottom.contents,
                "the shadow is one 16 pt bottom tile, half under the panel");
    std::string error;
    CGImageRef expected = menuSurface::image(docked, s, screen.backingScaleFactor, error);
    CGImageRef shown = (__bridge CGImageRef)frame.contents;
    check::that(shown && shown == expected, "the frame layer shows the cached Oxygen image");
    check::that(CGImageGetWidth(shown) == size_t(NSWidth(s.frame) * screen.backingScaleFactor) &&
                CGImageGetHeight(shown) == size_t(48 * screen.backingScaleFactor), "the image is at the display's pixel size");
    if (expected) CGImageRelease(expected);

    unsigned long renders = background.renders;
    background.update(docked, nil, NSStatusWindowLevel, &targets, @[host]);
    check::that(background.renders == renders && background.content(host) == artwork && [layersOf(background, host) isEqual:layers],
                "an unchanged update renders nothing and keeps every layer");

    background.update(@{@"location": @"top", @"thickness": @48, @"background": @[@1, @0, @0]}, nil, NSStatusWindowLevel, &targets, @[host]);
    frame = layersOf(background, host)[menuSurface::Background::ShadowLayers];
    check::that(!frame.contents && frame.backgroundColor, "without Oxygen assets the frame is the configured colour");

    background.clear();
    check::that(tasks.superview == root && root.subviews.count == 1 && !background.windows.count, "clear() removes only the artwork");
}

static void animation(NSDictionary *docked, std::vector<menuSpaces::Target> &targets, NSPanel *host) {
    check::section("Floating animation (gap 8 -> 0, 9 poses)");
    menuSurface::Background background;
    NSMutableDictionary *config = [merged(docked, @{@"integrated": @YES, @"floating": @YES}) mutableCopy];
    NSScreen *screen = targets[0].screen;
    menuPanel::clear();
    background.prepare(config);
    size_t initial[5], repeated[5];menuPanel::cacheUsage(initial);
    check::that(initial[1]>0 && initial[1]<=NSScreen.screens.count*6,
                "Preparation retains only endpoint frame/opaque/mask sets per display");
    CGImageRef prepared[9]{};
    for (int gap : {0,8}) {
        menuSurface::floatingness = gap / 8.0;
        std::string error;
        prepared[gap] = menuSurface::image(config, menuSurface::surface(config, screen, false), screen.backingScaleFactor, error);
    }
    background.prepare(config);
    menuPanel::cacheUsage(repeated);
    check::that(repeated[3]==initial[3],"Repeated endpoint preparation renders no new images");
    bool cached = true;
    for (int gap : {0,8}) {
        menuSurface::floatingness = gap / 8.0;
        std::string error;
        CGImageRef again = menuSurface::image(config, menuSurface::surface(config, screen, false), screen.backingScaleFactor, error);
        cached &= again && again == prepared[gap];
        if (again) CGImageRelease(again);
        if (prepared[gap]) CGImageRelease(prepared[gap]);
    }
    check::that(cached, "Both prepared endpoints remain cached");

    menuSurface::floatingness = 1;
    background.update(config, nil, NSStatusWindowLevel, &targets, @[host]);
    NSView *artwork = background.content(host);
    NSArray *layers = layersOf(background, host);
    NSRect envelope = host.frame;
    bool fixed = true, reused = true, thickness = true, pixels=true;
    double maximum=0;
    size_t peakBytes=initial[0],usage[5];
    for (int gap = 8; gap >= 0; --gap) {
        menuSurface::floatingness = gap / 8.0;
        double started=CACurrentMediaTime();
        background.update(config, nil, NSStatusWindowLevel, &targets, @[host]);
        maximum=std::max(maximum,CACurrentMediaTime()-started);
        std::string error;
        CGImageRef expected=menuSurface::image(config,menuSurface::surface(config,screen,false),screen.backingScaleFactor,error);
        CALayer *shown=layers[menuSurface::Background::ShadowLayers];
        pixels&=expected && (__bridge CGImageRef)shown.contents==expected;
        if(expected)CGImageRelease(expected);
        fixed &= NSEqualRects(host.frame, envelope);
        reused &= background.content(host) == artwork && [layersOf(background, host) isEqual:layers];
        thickness &= NSHeight(menuSurface::surface(config, screen, false).frame) == 48;
        menuPanel::cacheUsage(usage);peakBytes=std::max(peakBytes,usage[0]);
    }
    check::that(fixed, "the host window frame stays fixed while docking");
    check::that(reused, "artwork view and layers are reused for every pose");
    check::that(thickness, "the body stays 48 pt for every pose");
    check::that(pixels,"All nine poses show the expected artwork on their first transition");
    printf("  First-transition CPU update maximum: %.3f ms\n",maximum*1000);
    menuPanel::cacheUsage(usage);
    check::that(usage[0]<peakBytes,"Settling releases intermediate raster storage");
    size_t settledBytes=usage[0];double repeatedMaximum=0;
    for(int cycle=0;cycle<2;++cycle)for(int step=0;step<17;++step){
        int gap=step<=8?step:16-step;menuSurface::floatingness=gap/8.0;
        double started=CACurrentMediaTime();
        background.update(config,nil,NSStatusWindowLevel,&targets,@[host]);
        repeatedMaximum=std::max(repeatedMaximum,CACurrentMediaTime()-started);
    }
    menuPanel::cacheUsage(usage);
    check::that(usage[0]==settledBytes,"Repeated transitions do not retain intermediate rasters after settling");
    check::that(repeatedMaximum<.05,"Repeated cold-pose CPU updates stay below 50 ms in the fixture");
    printf("  Settled raster bytes: %zu; repeated CPU maximum: %.3f ms\n",settledBytes,repeatedMaximum*1000);
    menuSurface::floatingness = 1;
    background.clear();
}

static void opacity(NSDictionary *docked, std::vector<menuSpaces::Target> &targets, NSPanel *host) {
    check::section("panelOpacity (Panel.qml:196-214); panelCovered pins the covered state");
    menuSurface::Background background;
    auto opaqueOpacity = [&](NSDictionary *extra) {
        background.update(merged(docked, extra), nil, NSStatusWindowLevel, &targets, @[host]);
        return layersOf(background, host)[menuSurface::Background::ShadowLayers + 1].opacity;
    };
    check::equal(opaqueOpacity(@{@"panelCovered": @NO}), 0.f, "adaptive, uncovered: translucent");
    check::equal(opaqueOpacity(@{@"panelCovered": @YES}), 1.f, "adaptive, covered: opaque");
    NSArray<CALayer *> *layers = layersOf(background, host);
    CALayer *translucent = layers[menuSurface::Background::ShadowLayers], *solid = layers[menuSurface::Background::ShadowLayers + 1];
    check::equal(translucent.opacity, 0.f, "settled opaque stops painting the translucent frame");
    CAKeyframeAnimation *hold = (CAKeyframeAnimation *)[translucent animationForKey:@"translucentVisibility"];
    check::that([hold.calculationMode isEqual:kCAAnimationDiscrete] && [hold.values isEqual:@[@1, @0]] && std::fabs(hold.duration - 0.2) < 1e-9,
                "the translucent frame is held visible until the 200 ms fade ends");
    CAAnimation *fade = [solid animationForKey:@"panelOpacity"];
    background.applyAppearance(merged(docked, @{@"panelCovered": @YES}));
    check::that(fade && [solid animationForKey:@"panelOpacity"] == fade && [translucent animationForKey:@"translucentVisibility"] == hold,
                "an unchanged appearance does not restart the fade");
    // Drawing both frames would change translucent edge pixels even where the body is opaque.
    CALayer *composite = [CALayer layer], *under = [CALayer layer], *over = [CALayer layer], *reference = [CALayer layer];
    composite.frame = CGRectMake(0, 0, 64, 24);
    for (CALayer *l in @[under, over, reference]) l.frame = composite.bounds;
    under.contents = translucent.contents;
    under.opacity = translucent.opacity;
    over.contents = solid.contents;
    reference.contents = solid.contents;
    composite.sublayers = @[under, over];
    check::that([pixels(composite) isEqual:pixels(reference)], "settled opaque pixels equal the solid Oxygen frame alone");
    check::that(opaqueOpacity(@{@"panelCovered": @NO}) == 0 && translucent.opacity == 1 && ![translucent animationForKey:@"translucentVisibility"],
                "fading back shows the translucent frame at once");
    background.applyAppearance(merged(docked,@{@"panelCovered":@YES}),nil,nil,nil,false);
    check::that(solid.opacity==1 && translucent.opacity==0 && ![solid animationForKey:@"panelOpacity"] && ![translucent animationForKey:@"translucentVisibility"],
                "Space changes settle both frame layers without a cross-Space fade");
    background.applyAppearance(merged(docked,@{@"panelCovered":@NO}),nil,NSIndexSet.indexSet,nil,false);
    check::that(solid.opacity==1,"Inactive Space appearance is retained");
    __block uint64_t evaluated=0;
    background.applyAppearance(docked,nil,nil,^bool(NSRect,uint64_t space){evaluated=space;return false;},false);
    check::that(evaluated==targets[0].space && solid.opacity==0 && translucent.opacity==1,
                "Coverage uses the panel's own Space and clears opacity immediately");
    check::equal(opaqueOpacity(@{@"opacityMode": @"opaque"}), 1.f, "opaque mode is opaque");
    check::equal(opaqueOpacity(@{@"opacityMode": @"translucent", @"panelCovered": @YES}), 0.f, "translucent mode ignores covering");
    background.clear();
}

static void saturation() {
    check::section("KWin blur colorTransformMatrix(Saturation / 100, 1.0), default Saturation 150");
    menuSurface::ColorMatrix m = menuSurface::saturationMatrix(1.5);
    check::that(std::fabs(m.m[0] - (1.5 - 0.5 * .2126)) < 1e-6 && std::fabs(m.m[1] - (-0.5 * .7152)) < 1e-6,
                "m[0], m[1] = (1 - 1.5) x luma + 1.5 on the diagonal");
    check::that(m.m[3] == 0 && m.m[4] == 0 && m.m[18] == 1 && m.m[19] == 0, "contrast 1.0: no translation; alpha passes through");
    check::that(std::fabs(m.m[0] + m.m[1] + m.m[2] - 1) < 1e-6, "grey stays grey: each colour row sums to 1");
}

static void coverage() {
    check::section("Coverage: the panel moved 1 pt in from its edge (panelview.cpp:812-830, Panel.qml:120)");
    NSRect screen = NSMakeRect(0, 0, 1440, 900), region = NSMakeRect(0, 875, 1440, 24);
    check::that(NSEqualRects(menuSurface::dodgeRegion(NSMakeRect(0, 876, 1440, 24), screen, "top", 1), region), "a top panel's region is 1 pt lower");
    auto window = [](NSRect frame, int level, double alpha) {
        CGRect cg = CGRectMake(NSMinX(frame), 900 - NSMaxY(frame), NSWidth(frame), NSHeight(frame));
        return @{(__bridge NSString *)kCGWindowBounds: (__bridge_transfer NSDictionary *)CGRectCreateDictionaryRepresentation(cg),
                 (__bridge NSString *)kCGWindowLayer: @(level), (__bridge NSString *)kCGWindowAlpha: @(alpha),
                 (__bridge NSString *)kCGWindowOwnerPID: @(getpid())};
    };
    NSDictionary *ordinary = window(NSMakeRect(0, 200, 1440, 680), 0, 1);
    check::that(menuSurface::windowCovers(@[ordinary], region, 900), "an ordinary window reaching the region covers the panel, even our own");
    check::that(!menuSurface::windowCovers(@[window(region, menuSurface::backgroundLevel, 1)], region, 900), "windows above layer 0 do not count");
    check::that(!menuSurface::windowCovers(@[window(region, 0, 0)], region, 900), "transparent windows do not count");
    check::that(!menuSurface::windowCovers(@[window(NSMakeRect(0, 20, 600, 400), 0, 1)], region, 900), "distant windows do not count");
    check::that(!menuSurface::windowCovers(nil, region, 900) && !menuSurface::windowCovers(@[ordinary], NSZeroRect, 900),
                "no snapshot or an empty region never covers");
}

static void snapshotOrdering(NSDictionary *docked,std::vector<menuSpaces::Target> &targets,NSPanel *host){
    menuSurface::Background background;
    background.update(merged(docked,@{@"opacityMode":@"opaque"}),nil,NSStatusWindowLevel,&targets,@[host]);
    queryWindow=host;queryBefore=host.frame;coverageQueries=0;queryOrdered=true;
    background.update(merged(docked,@{@"opacityMode":@"adaptive",@"thickness":@32}),nil,NSStatusWindowLevel,&targets,@[host]);
    check::that(coverageQueries==1 && queryOrdered && !NSEqualRects(host.frame,queryBefore),"One adaptive snapshot precedes the background's own window mutations");
    queryBefore=host.frame;coverageQueries=0;
    background.update(merged(docked,@{@"opacityMode":@"adaptive"}),nil,NSStatusWindowLevel,&targets,@[host],false);
    check::that(coverageQueries==0,"Host animation updates acquire no background snapshot");
    background.update(merged(docked,@{@"opacityMode":@"adaptive",@"panelCovered":@NO}),nil,NSStatusWindowLevel,&targets,@[host]);
    check::that(coverageQueries==0,"Pinned coverage acquires no snapshot");
    queryWindow=nil;background.clear();
}

int main() {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        spaceOpacity();
        NSString *assets = [NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"assets/oxygen-panel"];
        maskStorage(assets.fileSystemRepresentation);
        // No blur: the effect view stays hidden, so results do not depend on a visible window.
        NSDictionary *docked = @{@"panelAssets": assets, @"location": @"top", @"thickness": @48, @"blurStrength": @0};
        auto targets = menuSpaces::targets();
        if (targets.empty()) { puts("SKIP: no native menu Space"); return 2; }
        targets.resize(1);
        targets[0].fullscreen = false;
        NSPanel *host = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 400, 48) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        host.releasedWhenClosed = NO;
        host.identifier = @"mak4.panel";
        NSView *root = host.contentView, *tasks = [[NSView alloc] initWithFrame:root.bounds];
        [root addSubview:tasks];

        validation(docked);
        snapshotOrdering(docked,targets,host);
        composition(docked, targets, host, root, tasks);
        animation(docked, targets, host);
        opacity(docked, targets, host);
        saturation();
        coverage();

        [host close];
        menuPanel::clear();
        return check::finish("Panel background");
    }
}
