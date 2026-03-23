// The shared Plasma panel background: one click-through window per display below the surfaces,
// placed and bordered by the Plasma 6 rules, re-rendered only when geometry changes.
#import <AppKit/AppKit.h>
#include "../src/menubar/panel-background.hpp"
#include <stdexcept>
#include <cstdio>
static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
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
        CALayer *layer=layers.lastObject;CGImageRef shown=(__bridge CGImageRef)layer.contents;
        require(NSEqualRects(layer.frame,NSMakeRect(0,8,NSWidth(s.window),24)),"frame layer not above the shadow band");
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
        for(NSUInteger t=0;t+1<layers.count;++t)if(!layers[t].hidden){++tiles;bottom=layers[t];}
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
    layer=background.windows.firstObject.contentView.subviews.lastObject.layer.sublayers.lastObject;
    require(!layer.contents && layer.backgroundColor,"fallback colour not used");
    background.clear();
    require(!background.windows.count,"clear left windows");
    for(NSDictionary *invalid in @[@{@"edge":@"top"},@{@"height":@24},@{@"panelStyle":@"frame"},@{@"location":@"left"},
                                     @{@"floating":@1},@{@"blurStrength":@16},@{@"contrast":@"yes"},@{@"thickness":@-1},@{@"lengthMode":@"auto"},@{@"alignment":@"middle"},
                                     @{@"panelAssets":@"/nonexistent/mak4-panel"},@{@"backgroundOwner":@""}])
        require(!menuSurface::validatePanel(invalid).empty(),"invalid configuration accepted");
    menuPanel::clear();
    puts("PASS: one click-through Oxygen background per display below the surfaces; Plasma docked/floating/custom geometry and borders; cached idle updates; fallback colour; invalid configuration refused");
    return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
