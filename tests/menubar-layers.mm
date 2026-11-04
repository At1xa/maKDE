// Real CoreAnimation layers, controlled context inventory; no WindowServer load.
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#include "../src/menubar/runtime.cpp"
@interface MAK4TestContext : NSObject
@property(retain) CALayer *layer;
@end
@implementation MAK4TestContext
- (void)dealloc { [_layer release]; [super dealloc]; }
@end
static NSMutableArray *contexts;
static id allContexts(id,SEL) { return contexts; }
static CALayer *makeRoot(CGFloat width=1440) {
    CALayer *root=[CALayer layer]; root.bounds=CGRectMake(0,0,width,24); root.contentsScale=2;
    CALayer *backdrop=[CALayer layer]; backdrop.name=@"SLMenuBarBackdropLayer"; backdrop.frame=root.bounds;
    [root addSublayer:backdrop];
    MAK4TestContext *context=[[[MAK4TestContext alloc] init] autorelease]; context.layer=root; [contexts addObject:context];
    // Names arrive after layer contents/context creation in this fixture.
    root.name=@"SLMenuBarOnScreenRootLayer";
    return root;
}
static IOSurfaceRef surface(size_t width) {
    NSDictionary *properties=@{(id)kIOSurfaceWidth:@(width),(id)kIOSurfaceHeight:@24,(id)kIOSurfaceBytesPerElement:@4};
    auto image=IOSurfaceCreate((CFDictionaryRef)properties); need(image,"test surface allocation failed"); return image;
}
static void command(const char *name,const char *path) { std::ostringstream report; execute(name,path,report); }
static void settle() { for(unsigned i=0;i<5;i++) CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.01,true); }
static void discovery(CALayer *root) {
    mak4_layer_roots cache{};
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==1,"initial root discovery failed");
    for(unsigned i=0;i<100;i++)need(CFArrayGetCount(mak4_layer_roots_get(&cache))==1,"stable inventory lost its root");
    need(cache.scans==1,"stable inventory caused tree rediscovery");
    MAK4TestContext *context=[contexts objectAtIndex:0];
    CALayer *wrapper=[CALayer layer];[wrapper addSublayer:root];context.layer=wrapper;
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==1&&cache.scans==2,"context top replacement was not discovered");
    [root removeFromSuperlayer];
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==0&&cache.scans==3,"detached nested root stayed cached");
    [wrapper addSublayer:root];cache.dirty=1;
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==1,"tree invalidation missed an inserted root");
    root.name=@"ordinary";
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==0,"renamed root stayed cached");
    root.name=@"SLMenuBarOnScreenRootLayer";cache.dirty=1;
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==1,"renamed root was not rediscovered");
    context.layer=nil;
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==0,"empty context kept a stale root");
    context.layer=root;
    need(CFArrayGetCount(mak4_layer_roots_get(&cache))==1,"context recovery missed the root");
    mak4_layer_roots_clear(&cache);
    need(!cache.contexts&&!cache.tops&&!cache.roots&&!cache.owners,"root cache retained discovery objects after cleanup");
}
int main(int argc,char **argv) { @autoreleasepool {
    try {
        need(argc==2,"usage: menubar-layers-test ASSETS");
        contexts=[[NSMutableArray alloc] init];
        Method inventory=class_getClassMethod(objc_getClass("CAContext"),sel_registerName("allContexts"));
        need(inventory,"CAContext inventory unavailable");
        IMP originalInventory=method_setImplementation(inventory,(IMP)allContexts);
        CALayer *root=makeRoot(); CALayer *backdrop=(CALayer *)child(root,"SLMenuBarBackdropLayer");
        discovery(root);
        Class rootClass=object_getClass(root),backdropClass=object_getClass(backdrop);
        command("set",argv[1]); command("verify",argv[1]);
        auto scans=layerRoots.scans;
        command("verify",argv[1]);command("set",argv[1]);
        need(layerRoots.scans==scans,"repeated verify/apply rescanned unchanged native trees");
        auto panel=child(root,panelName); auto initial=msg(panel,"contents");
        CALayer *text=[CALayer layer];text.name=@"SLMenuBarTextGroupLayer";
        root.sublayers=@[backdrop,text];settle();command("verify",argv[1]);
        need(child(root,panelName)==panel && msg(panel,"contents")==initial,"native child rebuild lost the cached Oxygen layer");
        need([root.sublayers indexOfObject:(id)panel]<[root.sublayers indexOfObject:text],"Oxygen layer covers native titles after reorder");
        CALayer *replacement=[CALayer layer];replacement.name=@"SLMenuBarBackdropLayer";replacement.frame=root.bounds;replacement.opacity=0.4;
        Class replacementClass=object_getClass(replacement);
        root.sublayers=@[replacement,text];settle();command("verify",argv[1]);
        need(bars.front().backdrop==replacement && replacement.opacity==0,"replacement native backdrop was not adopted");
        need(object_getClass(backdrop)==backdropClass && backdrop.opacity==1,"retired backdrop class/material was not restored");
        root.sublayers=@[backdrop,text];settle();command("verify",argv[1]);
        need(bars.front().backdrop==backdrop && object_getClass(replacement)==replacementClass && fabs(replacement.opacity-0.4)<1e-6,"backdrop reuse did not restore the replaced material");
        CALayer *peer=makeRoot(); settle();
        need(msg(child(peer,panelName),"contents")==initial,"equal-size bars did not share their bitmap");
        [contexts removeLastObject];
        backdrop.opacity=1; need(backdrop.opacity==0,"native material update escaped clamp");
        root.bounds=CGRectMake(0,0,1280,30); command("verify",argv[1]);
        need(CGImageGetWidth((CGImageRef)msg(panel,"contents"))==2560,"resize did not render matching panel");
        need(msg(panel,"contents")!=initial,"resized bar kept old panel bitmap");
        CALayer *second=makeRoot(1000); settle();
        need(child(second,panelName),"new menu-bar root did not get panel from creation event");
        command("verify",argv[1]);
        auto secondBackdrop=(CALayer *)child(second,"SLMenuBarBackdropLayer");
        auto one=surface(1000); secondBackdrop.contents=(id)one; CFRelease(one); settle();
        need(CGImageGetWidth((CGImageRef)msg(child(second,panelName),"contents"))==1000,"1x surface scale not observed");
        auto two=surface(2000); secondBackdrop.contents=(id)two; CFRelease(two); settle();
        need(CGImageGetWidth((CGImageRef)msg(child(second,panelName),"contents"))==2000,"surface-only Retina transition not observed");
        // Removing a context and creating another must prune the old retained root.
        [root retain]; [contexts removeObjectAtIndex:0]; CALayer *third=makeRoot(900); settle();
        need(!child(root,panelName),"retired menu-bar root still retained its panel");
        need(object_getClass(root)==rootClass&&object_getClass(backdrop)==backdropClass,"retired layer classes not restored");
        need(backdrop.opacity==1,"retired native material not restored"); [root release];
        need(object_getClass(replacement)==replacementClass && fabs(replacement.opacity-0.4)<1e-6,"replacement backdrop state was not restored on retirement");
        auto thirdPanel=child(third,panelName); auto unchanged=msg(thirdPanel,"contents"); settle();
        need(msg(thirdPanel,"contents")==unchanged,"idle fixture caused image work");
        third.name=@"ordinary";settle();
        need(!child(third,panelName),"root rename kept the old styled root attached");
        third.name=@"SLMenuBarOnScreenRootLayer";settle();
        need(child(third,panelName),"root rename recovery did not restore styling");
        command("restore",argv[1]);
        need(!layerRoots.contexts&&!layerRoots.roots,"restore retained native discovery roots");
        need(!child(second,panelName)&&!child(third,panelName),"restore kept replacement panels");
        need(method_getImplementation(class_getInstanceMethod(objc_getClass("CALayer"),sel_registerName("setName:")))!= (IMP)named,"global creation hook not restored");
        command("set-over",argv[1]); ((CALayer *)child(second,"SLMenuBarBackdropLayer")).opacity=0.75;
        need(((CALayer *)child(second,"SLMenuBarBackdropLayer")).opacity==0.75,"set-over changed native material");
        makeRoot(800); command("restore",argv[1]); settle();
        for(MAK4TestContext *context in contexts) need(!child(context.layer,panelName),"queued event resurrected restored panel");
        command("dump",argv[1]);
        need(layerRoots.contexts,"diagnostic discovery did not populate its cache");
        need(retired()&&!layerRoots.contexts&&!layerRoots.roots,"runtime retirement retained diagnostic discovery objects");
        method_setImplementation(inventory,originalInventory); [contexts release];
        puts("PASS: event-driven menu-bar creation, resize, retirement, material clamp, set-over and complete restore; queued events remain inert after off.");
        return 0;
    } catch(const std::exception &error) { fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
} }
