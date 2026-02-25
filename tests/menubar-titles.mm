// Compare the real AppKit menu-title view with the replacement in one process.
// No injection into desktop processes and no admin writes.
#import <AppKit/AppKit.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <signal.h>
#include <CommonCrypto/CommonDigest.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>
#include <algorithm>

@interface NSView (MenuTestInternals)
- (instancetype)initWithItem:(NSMenuItem *)item appearance:(NSString *)appearance;
- (double)idealWidth;
- (NSRect)_titleFieldFrameRect;
@end
static void require(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
static unsigned actions = 0;
@interface MenuTestAction : NSObject
- (void)invoke:(id)sender;
@end
@implementation MenuTestAction
- (void)invoke:(id)sender { (void)sender; ++actions; }
@end
using Call = const char *(*)(const char *, const char *);
static void call(Call entry, const char *cmd) { const char *reply = entry(cmd, ""); require(reply && !strncmp(reply, "PASS:", 5), reply ?: "no reply"); }
static NSData *pixels(NSView *view, double scale, const char *path = nullptr) {
    size_t width = (size_t)ceil(view.bounds.size.width * scale), height = (size_t)ceil(view.bounds.size.height * scale);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(nullptr,width,height,8,width*4,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space); require(context, "bitmap context failed");
    CGContextScaleCTM(context,scale,scale);
    NSGraphicsContext *old = NSGraphicsContext.currentContext;
    NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
    [view drawRect:view.bounds];
    NSGraphicsContext.currentContext = old;
    NSData *result = [NSData dataWithBytes:CGBitmapContextGetData(context) length:width*height*4];
    if (path) {
        CGImageRef image = CGBitmapContextCreateImage(context);
        NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:image];
        [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[NSString stringWithUTF8String:path] atomically:YES];
        CGImageRelease(image);
    }
    CGContextRelease(context); return result;
}
static double bench(NSView *view) {
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(nullptr,1024,64,8,4096,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space); require(context,"benchmark bitmap failed");
    NSGraphicsContext *old = NSGraphicsContext.currentContext;
    NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
    [view drawRect:view.bounds];
    auto begin = std::chrono::steady_clock::now();
    for(unsigned i=0;i<10000;i++) [view drawRect:view.bounds];
    double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
    NSGraphicsContext.currentContext = old; CGContextRelease(context); return ms;
}
int main(int argc,char **argv) { @autoreleasepool {
    try {
        require(argc == 2 || argc == 3,"usage: menubar-titles-test DYLIB [UPGRADE_DYLIB] | --serve");
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        NSMenu *bar = [NSMenu new];
        NSMenuItem *appItem=[[NSMenuItem alloc] initWithTitle:@"Test App" action:nil keyEquivalent:@""];
        appItem.submenu=[NSMenu new]; [bar addItem:appItem];
        NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@"File" action:nil keyEquivalent:@""];
        NSMenu *submenu = [NSMenu new];
        MenuTestAction *action = [MenuTestAction new];
        NSMenuItem *command = [[NSMenuItem alloc] initWithTitle:@"Invoke" action:@selector(invoke:) keyEquivalent:@"j"];
        command.target = action; [submenu addItem:command]; item.submenu = submenu; [bar addItem:item]; NSApp.mainMenu=bar;
        Class type=NSClassFromString(@"NSMenuBarItemView"); require(type,"AppKit menu view unavailable");
        id impl=[bar valueForKey:@"_menuImpl"];
        id rep=((id(*)(id,SEL,unsigned))objc_msgSend)(impl,sel_registerName("ensureRepresentationViewForDisplayID:"),CGMainDisplayID());
        NSView *view=nil;
        for(NSView *candidate in [rep subviews]) {
            NSMenuItem *model=((id(*)(id,SEL))objc_msgSend)(candidate,sel_registerName("menuItem"));
            if(model==item) { view=candidate; break; }
        }
        require(view,"main menu's real title view unavailable");
        view.frame=NSMakeRect(0,0,[view idealWidth],24); [view layoutSubtreeIfNeeded];
        if (!strcmp(argv[1],"--serve")) {
            signal(SIGUSR1,SIG_IGN);
            auto source=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,SIGUSR1,0,dispatch_get_main_queue());
            dispatch_source_set_event_handler(source,^{
                NSData *data=pixels(view,2);
                unsigned char hash[CC_SHA256_DIGEST_LENGTH]; CC_SHA256(data.bytes,(CC_LONG)data.length,hash);
                char hex[65]; for(unsigned i=0;i<sizeof hash;i++) snprintf(hex+i*2,3,"%02x",hash[i]);
                double ms=bench(view);
                printf("{\"draw_ms\":%.3f,\"pixels_sha256\":\"%s\"}\n",ms,hex); fflush(stdout);
            });
            dispatch_resume(source);
            dispatch_async(dispatch_get_main_queue(),^{ puts("ready"); fflush(stdout); });
            [NSApp run]; return 0;
        }
        auto titleBounds=[view _titleFieldFrameRect];
        require(titleBounds.size.width>0,"native title geometry is empty");
        NSRect originalFrame=view.frame;
        NSData *stock=pixels(view,2,"/private/tmp/mak4-title-stock.png");
        void *image=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL); require(image,dlerror() ?: "dlopen failed");
        auto entry=(Call)dlsym(image,"mak4_menubar_titles_call"); require(entry,"entry missing");
        std::vector<double> stockTimes,ownTimes;
        for(unsigned round=0;round<7;round++) {
            call(entry,"restore"); stockTimes.push_back(bench(view));
            call(entry,"set"); ownTimes.push_back(bench(view));
        }
        call(entry,"verify");
        NSData *own=pixels(view,2,"/private/tmp/mak4-title-own.png");
        require(![own isEqualToData:stock],"replacement did not change title pixels");
        // Menu model, action routing and key equivalents remain in the owner.
        [submenu performActionForItemAtIndex:0]; require(actions==1,"menu action lost");
        NSEvent *key=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:NSEventModifierFlagCommand timestamp:0 windowNumber:0 context:nil characters:@"j" charactersIgnoringModifiers:@"j" isARepeat:NO keyCode:38];
        require([bar performKeyEquivalent:key] && actions==2,"key equivalent lost");
        NSMenuItem *sameItem=((id(*)(id,SEL))objc_msgSend)(view,sel_registerName("menuItem"));
        require(sameItem==item,"native model replaced");
        item.title=@"Changed ✓";
        NSData *changed=pixels(view,2); require(![changed isEqualToData:own],"title change did not invalidate cache");
        item.enabled=NO;
        require(![pixels(view,2) isEqualToData:changed],"enabled state did not update");
        item.enabled=YES;
        item.attributedTitle=[[NSAttributedString alloc] initWithString:@"Styled" attributes:@{NSFontAttributeName:[NSFont boldSystemFontOfSize:12]}];
        NSData *styled=pixels(view,2);
        item.attributedTitle=[[NSAttributedString alloc] initWithString:@"Styled" attributes:@{NSFontAttributeName:[NSFontManager.sharedFontManager convertFont:[NSFont systemFontOfSize:12] toHaveTrait:NSItalicFontMask]}];
        require(![pixels(view,2) isEqualToData:styled],"attributed title/font did not invalidate cache");
        item.attributedTitle=nil;
        for(NSString *title in @[@"ملف", @"文件", @"🎵", @"A very long title which must be truncated"]) {
            item.title=title; view.frame=NSMakeRect(0,0,120,24); [view layoutSubtreeIfNeeded]; pixels(view,2);
            view.frame=NSMakeRect(0,0,50,24); [view layoutSubtreeIfNeeded];
            NSData *resized=pixels(view,2);
            // Resizing an already cached title must agree with building its
            // line afresh at exactly the same native geometry and scale.
            call(entry,"restore"); call(entry,"set");
            require([pixels(view,2) isEqualToData:resized],"resize left a stale title line");
            NSData *retina=pixels(view,2), *one=pixels(view,1);
            require(retina.length==one.length*4,"1x/2x bitmap dimensions are wrong");
        }
        item.title=@"File";
        if(argc==3) {
            void *upgrade=dlopen(argv[2],RTLD_NOW|RTLD_LOCAL); require(upgrade,dlerror() ?: "upgrade load failed");
            auto next=(Call)dlsym(upgrade,"mak4_menubar_titles_call"); require(next,"upgrade entry missing");
            call(next,"set"); require(!strncmp(entry("verify",""),"ERROR:",6),"older renderer was not retired"); call(next,"restore");
        } else call(entry,"restore");
        view.frame=originalFrame; [view layoutSubtreeIfNeeded];
        NSData *restored=pixels(view,2,"/private/tmp/mak4-title-restored.png");
        require([restored isEqualToData:stock],"restore did not reproduce native title pixels");
        require(!strncmp(entry("verify",""),"ERROR:",6),"verify passed after restore");
        std::sort(stockTimes.begin(),stockTimes.end()); std::sort(ownTimes.begin(),ownTimes.end());
        printf("{\"draws_per_round\":10000,\"rounds\":7,\"stock_median_ms\":%.3f,\"mak4_median_ms\":%.3f,\"stock_min_ms\":%.3f,\"mak4_max_ms\":%.3f,\"restore_exact\":true,\"menu_action\":true,\"shortcut\":true,\"dynamic_titles\":true}\n",stockTimes[3],ownTimes[3],stockTimes.front(),ownTimes.back());
        require(ownTimes[3]<=stockTimes[3],"mak4 title draw is slower than stock AppKit");
        puts("PASS: replacement title renderer, native menu model/actions/shortcuts, dynamic titles, stock restoration and drawing performance.");
        return 0;
    } catch(const std::exception &error) { fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
} }
