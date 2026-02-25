// Opt-in status surface preview. Rehosts this process's native status item views in themed
// panels on the configured bar edge. The native bar, its reservation and the original status
// windows stay in place; each original window keeps an empty placeholder until restore.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <dlfcn.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#ifndef MAK4_STATUS_CLASS
#define MAK4_STATUS_CLASS MAK4StatusView
#endif
#define MAK4_JOIN_INNER(a,b) a##b
#define MAK4_JOIN(a,b) MAK4_JOIN_INNER(a,b)
#define MAK4_TEXT_INNER(a) #a
#define MAK4_TEXT(a) MAK4_TEXT_INNER(a)
#define MAK4_STATUS_PANEL MAK4_JOIN(MAK4_STATUS_CLASS,_Panel)
#define MAK4_STATUS_ENTRY MAK4_JOIN(MAK4_STATUS_CLASS,_Entry)

@interface MAK4_STATUS_PANEL : NSPanel
@end
@implementation MAK4_STATUS_PANEL
- (NSRect)constrainFrameRect:(NSRect)frame toScreen:(NSScreen *)screen {(void)screen;return frame;}
@end

// Themed container. The native content view keeps its own height and is centred inside it.
@interface MAK4_STATUS_CLASS : NSView
@property NSColor *background;
@end
@implementation MAK4_STATUS_CLASS
- (BOOL)isOpaque {return self.background.alphaComponent==1;}
- (void)drawRect:(NSRect)dirty {[self.background setFill];NSRectFill(dirty);}
@end

// Everything needed to put one native status window back exactly as it was.
@interface MAK4_STATUS_ENTRY : NSObject {
@public
    NSWindow *original;
    NSView *root, *placeholder;
    NSButton *button;
    // Weak: the app owns its item, and releasing it must still remove it while hosted.
    __weak NSStatusItem *item;
    Class buttonClass, proxy;
    NSRect savedFrame;
    NSAutoresizingMaskOptions savedMask;
    BOOL savedPosts;
    NSPanel *host;
    MAK4_STATUS_CLASS *container;
    NSMutableArray *observers;
    NSRect native; // WindowServer frame in Cocoa coordinates, empty when not on screen
}
@end
@implementation MAK4_STATUS_ENTRY
@end

namespace {
NSMutableArray<MAK4_STATUS_ENTRY *> *entries;
NSMutableArray *observers;
NSMutableSet *proxies; // button subclasses created by any build, shared through NSApp
NSDictionary *configuration;
NSColor *background;
CGFloat height;
bool installed, layoutPending, laying;
unsigned long generation;
unsigned long layouts, presents, unsupported, skipped, observing, keptClasses;
// A popup runs a nested loop that services the main queue, so restore/set can arrive while it
// tracks. Hosts released meanwhile stay alive until the popup and its event dispatch return.
struct Popup {
    __strong MAK4_STATUS_ENTRY *entry;
    __strong NSMenu *menu;
};
struct Tracking {
    std::vector<Popup> popups; // innermost last
    __strong NSMutableArray<NSWindow *> *closing;
    int depth=0;
    bool woken=false;
} tracking;
// Wakes the popup loop so it sees a cancel. Tagged so it can be found and removed later.
const short wakeSubtype=0x4d34;
NSEvent *wakeEvent(){
    return [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:wakeSubtype data1:(NSInteger)&tracking data2:0];
}
bool isWake(NSEvent *event){return event.subtype==wakeSubtype && event.data1==(NSInteger)&tracking;}
// A wake event the loop did not consume makes the next tracking session of the menu ignore its
// own cancel, so drop ours and put any other application-defined events back in order.
void dropWake(){
    NSMutableArray<NSEvent *> *others=[NSMutableArray new];
    while(NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskApplicationDefined untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES])
        if(!isWake(event))[others addObject:event];
    for(NSEvent *event in others.reverseObjectEnumerator)[NSApp postEvent:event atStart:YES];
}

// AppKit menus pad only their top and bottom edges (NSMenu _hasPaddingOnEdge:); with a nil
// positioning item the location is the content frame's top-left.
CGFloat menuTopPadding(NSMenu *menu){
    // Verified NSContextMenuImpl: 5 pt iff _hasPaddingOnEdge:NSMaxYEdge, otherwise 0.
    SEL selector=sel_registerName("_hasPaddingOnEdge:");
    return [menu respondsToSelector:selector] && !((BOOL(*)(id,SEL,NSUInteger))objc_msgSend)(menu,selector,NSMaxYEdge)?0:5;
}
// Calls a private object getter only when its runtime encoding matches the verified one.
id getter(id object,const char *name){
    if(!object)return nil;
    SEL selector=sel_registerName(name);Method method=class_getInstanceMethod(object_getClass(object),selector);
    if(!method || strcmp(method_getTypeEncoding(method),"@16@0:8"))return nil;
    return ((id(*)(id,SEL))objc_msgSend)(object,selector);
}
NSColor *color(NSArray *values, NSColor *fallback){
    if(![values isKindOfClass:NSArray.class] || values.count!=3)return fallback;
    for(id value in values)if(![value isKindOfClass:NSNumber.class] || [value doubleValue]<0 || [value doubleValue]>1)return fallback;
    return [NSColor colorWithSRGBRed:[values[0] doubleValue] green:[values[1] doubleValue] blue:[values[2] doubleValue] alpha:1];
}
void scheduleLayout();
void unhost(MAK4_STATUS_ENTRY *entry);

MAK4_STATUS_ENTRY *hosted(id button){
    for(MAK4_STATUS_ENTRY *entry in entries)if(entry->button==button && button && [button window]==entry->host)return entry;
    return nil;
}
// The native class under our proxy, also after restore or when KVO subclassed the proxy.
Class base(id object){
    for(Class type=object_getClass(object);type;type=class_getSuperclass(type))
        if([proxies containsObject:type])return class_getSuperclass(type);
    return object_getClass(object);
}
void forward(id self,SEL selector,id argument){
    ((void(*)(id,SEL,id))class_getMethodImplementation(base(self),selector))(self,selector,argument);
}
// Presents the item's real menu from the rehosted button, in screen coordinates.
bool present(MAK4_STATUS_ENTRY *entry){
    NSMenu *menu=entry->item.menu;
    NSButton *button=entry->button;NSWindow *host=entry->host;
    if(!menu || !host)return false;
    [menu update];
    NSRect rect=[host convertRectToScreen:[button convertRect:button.bounds toView:nil]];
    NSRect bar=host.frame,screen=(host.screen ?: NSScreen.mainScreen).frame;
    CGFloat padding=menuTopPadding(menu);
    NSPoint anchor=NSMakePoint(NSMinX(rect),NSMinY(bar)-padding);
    if(NSMidY(bar)<NSMidY(screen))anchor.y=NSMaxY(bar)+menu.size.height-padding;
    ++presents;++tracking.depth;tracking.popups.push_back({entry,menu});
    [button highlight:YES];
    @try {[menu popUpMenuPositioningItem:nil atLocation:anchor inView:nil];}
    @finally {
        [button highlight:NO];
        tracking.popups.pop_back();
        if(tracking.depth==1){
            // Draining wake events services the main queue, so restore/set can run here; the
            // depth still counts this popup, which keeps their closes deferred.
            while(tracking.woken){tracking.woken=false;dropWake();}
            NSArray *closing=tracking.closing;tracking.closing=nil;
            for(NSWindow *window in closing){[window orderOut:nil];[window close];}
            // The host may still be dispatching this event; drop it on a later turn.
            if(closing.count)dispatch_async(dispatch_get_main_queue(),^{(void)closing;});
        }
        --tracking.depth;
    }
    return true;
}
void proxyMouseDown(id self,SEL selector,NSEvent *event){
    if(MAK4_STATUS_ENTRY *entry=hosted(self)){
        // Cmd-drag reordering assumes an NSStatusBarWindow; unsupported while rehosted.
        if(event.modifierFlags & NSEventModifierFlagCommand){++unsupported;return;}
        if(present(entry))return;
    }
    forward(self,selector,event);
}
void proxyRightMouseDown(id self,SEL selector,NSEvent *event){
    MAK4_STATUS_ENTRY *entry=hosted(self);
    if(entry && present(entry))return;
    forward(self,selector,event);
}
void proxyPerformClick(id self,SEL selector,id sender){
    MAK4_STATUS_ENTRY *entry=hosted(self);
    if(entry && present(entry))return;
    forward(self,selector,sender);
}
// Like KVO, the proxy reports the native class so app-side class checks are unchanged.
Class proxyClass(id self,SEL selector){(void)selector;return base(self);}
// One scoped subclass per native button class; menu-less buttons fall through to it.
Class proxyFor(Class type){
    std::string name=std::string(MAK4_TEXT(MAK4_STATUS_CLASS))+"_"+class_getName(type);
    Class proxy=objc_getClass(name.c_str());
    if(!proxy){
        proxy=objc_allocateClassPair(type,name.c_str(),0);
        if(!proxy)return nil;
        class_addMethod(proxy,@selector(mouseDown:),(IMP)proxyMouseDown,"v24@0:8@16");
        class_addMethod(proxy,@selector(rightMouseDown:),(IMP)proxyRightMouseDown,"v24@0:8@16");
        class_addMethod(proxy,@selector(performClick:),(IMP)proxyPerformClick,"v24@0:8@16");
        class_addMethod(proxy,@selector(class),(IMP)proxyClass,"#16@0:8");
        objc_registerClassPair(proxy);
    }
    if(class_getSuperclass(proxy)!=type)return nil;
    [proxies addObject:proxy];
    return proxy;
}
// The status item behind a native window, or nil when its content is not the known layout.
// With repair, a bare proxy left on an unhosted button (KVO deregistered after restore kept its
// class) gets its native class back first; nothing hosts that button at this point.
NSStatusItem *nativeItem(NSWindow *window,NSButton **button,bool repair){
    Class rootClass=objc_getClass("NSStatusBarContentView"),buttonClass=objc_getClass("NSStatusBarButton");
    NSView *root=window.contentView;
    if(!rootClass || !buttonClass || !root || object_getClass(root)!=rootClass || root.subviews.count!=1)return nil;
    NSView *wrapper=root.subviews.firstObject;
    if(object_getClass(wrapper)!=NSView.class || wrapper.subviews.count!=1)return nil;
    NSButton *candidate=(NSButton *)wrapper.subviews.firstObject;
    if(repair && [candidate isKindOfClass:buttonClass] && [proxies containsObject:object_getClass(candidate)])
        object_setClass(candidate,class_getSuperclass(object_getClass(candidate)));
    if(![candidate isKindOfClass:buttonClass] || object_getClass(candidate)!=[candidate class])return nil;
    NSStatusItem *item=getter(candidate,"_statusItem");
    if(![item isKindOfClass:NSStatusItem.class])item=getter(window,"statusItem");
    if(![item isKindOfClass:NSStatusItem.class] || item.button!=candidate)return nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    if(item.view)return nil;
#pragma clang diagnostic pop
    *button=candidate;return item;
}
// Bounded, read-only inventory for reverse engineering custom owners. Do not read titles,
// accessibility values or app content, and never move a view just to inspect it.
NSDictionary *viewTree(NSView *view,unsigned depth,unsigned &remaining){
    if(!view || !remaining)return @{};
    --remaining;
    NSMutableArray *children=[NSMutableArray new];
    if(depth<6)for(NSView *child in view.subviews){
        if(!remaining)break;
        [children addObject:viewTree(child,depth+1,remaining)];
    }
    return @{@"class":NSStringFromClass(object_getClass(view)),
        @"frame":NSStringFromRect(view.frame),@"children":children,
        @"truncated":@(children.count<view.subviews.count)};
}
std::string inventory(){
    NSMutableArray *windows=[NSMutableArray new];
    Class windowClass=objc_getClass("NSStatusBarWindow");
    for(NSWindow *window in NSApp.windows){
        if(!windowClass || ![window isKindOfClass:windowClass])continue;
        NSButton *button=nil;NSStatusItem *item=getter(window,"statusItem");
        bool standard=nativeItem(window,&button,false)!=nil;
        NSView *root=window.contentView;
        for(MAK4_STATUS_ENTRY *entry in entries)if(entry->original==window){root=entry->root;standard=true;item=entry->item;}
        unsigned remaining=128;
        NSMutableDictionary *record=[@{@"windowClass":NSStringFromClass(object_getClass(window)),
            @"visible":@(window.visible),@"standard":@(standard),@"viewTree":viewTree(root,0,remaining)} mutableCopy];
        if([item isKindOfClass:NSStatusItem.class]){
            record[@"autosaveName"]=item.autosaveName ?: @"";
            record[@"hasMenu"]=@(item.menu!=nil);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            record[@"customViewClass"]=item.view?NSStringFromClass(object_getClass(item.view)):@"";
#pragma clang diagnostic pop
        }
        [windows addObject:record];
    }
    NSUInteger total=windows.count;
    NSMutableDictionary *report=[@{@"windows":windows,@"omittedWindows":@0} mutableCopy];
    NSData *json;
    // The native injector reply is 4 KiB. Keep JSON complete rather than letting the
    // transport truncate it, and make any omitted windows explicit.
    do {
        report[@"omittedWindows"]=@(total-windows.count);
        json=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingSortedKeys error:nil];
        if(json.length<=3800 || !windows.count)break;
        [windows removeLastObject];
    }while(true);
    return "PASS: native status inventory; views unchanged.\n"+std::string(json?[[[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding] UTF8String]:"{}")+"\n";
}
void watch(MAK4_STATUS_ENTRY *entry,NSString *name,id object,void (^callback)(void)){
    __weak MAK4_STATUS_ENTRY *weak=entry;
    id token=[NSNotificationCenter.defaultCenter addObserverForName:name object:object queue:nil usingBlock:^(NSNotification *note){
        (void)note;if(installed && weak && [entries containsObject:weak])callback();
    }];
    [entry->observers addObject:token];++observing;
}
void host(NSWindow *window){
    NSButton *button=nil;NSStatusItem *item=nativeItem(window,&button,true);
    Class proxy=item?proxyFor(object_getClass(button)):nil;
    if(!proxy){++skipped;return;}
    MAK4_STATUS_ENTRY *entry=[MAK4_STATUS_ENTRY new];
    NSView *root=window.contentView;
    entry->original=window;entry->root=root;entry->button=button;entry->item=item;
    entry->buttonClass=object_getClass(button);entry->proxy=proxy;
    entry->savedFrame=root.frame;entry->savedMask=root.autoresizingMask;entry->savedPosts=root.postsFrameChangedNotifications;
    entry->observers=[NSMutableArray new];entry->native=NSZeroRect;
    NSRect frame=NSMakeRect(0,0,root.frame.size.width,height);
    NSPanel *panel=[[MAK4_STATUS_PANEL alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    panel.identifier=@"mak4.status-preview";panel.level=NSStatusWindowLevel+2;
    panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
    panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;
    MAK4_STATUS_CLASS *container=[[MAK4_STATUS_CLASS alloc] initWithFrame:frame];
    container.background=background;panel.contentView=container;
    entry->host=panel;entry->container=container;
    // A container keeps the host at the bar height; as a direct content view AppKit forces 24 pt.
    entry->placeholder=[[NSView alloc] initWithFrame:root.frame];
    window.contentView=entry->placeholder;
    [container addSubview:root];
    // Width must stay flexible: item length changes reach the root through the host's constraint
    // pass, which grows the window and relies on autoresizing to widen the root.
    root.autoresizingMask=NSViewWidthSizable|NSViewMinYMargin|NSViewMaxYMargin;
    root.postsFrameChangedNotifications=YES;
    object_setClass(button,proxy);
    [entries addObject:entry];
    // Item length changes resize the root in place; window moves come from WindowServer. Frame
    // changes made by layout itself are already final.
    watch(entry,NSViewFrameDidChangeNotification,root,^{if(!laying)scheduleLayout();});
    // AppKit also moves the native window when item.visible changes, so that arrives here too.
    for(NSString *name in @[NSWindowDidMoveNotification,NSWindowDidResizeNotification,NSWindowDidChangeScreenNotification])
        watch(entry,name,window,^{scheduleLayout();});
    __weak MAK4_STATUS_ENTRY *weak=entry;
    watch(entry,NSWindowWillCloseNotification,window,^{if(MAK4_STATUS_ENTRY *strong=weak)unhost(strong);});
}
// Only this process's own native status windows; never a global window scan.
void adopt(){
    Class windowClass=objc_getClass("NSStatusBarWindow");
    if(!windowClass)return;
    skipped=0;
    for(NSWindow *window in NSApp.windows){
        // A removed item's window is closed but can stay listed while something retains it.
        if(![window isKindOfClass:windowClass] || !window.visible)continue;
        bool known=false;
        for(MAK4_STATUS_ENTRY *entry in entries)known=known || entry->original==window;
        if(!known)host(window);
    }
}
void unhost(MAK4_STATUS_ENTRY *entry){
    if(![entries containsObject:entry])return;
    for(id token in entry->observers)[NSNotificationCenter.defaultCenter removeObserver:token];
    observing-=entry->observers.count;entry->observers=nil;
    // Someone else (KVO) subclassed the proxy: keep its isa, the proxy forwards when unhosted.
    if(object_getClass(entry->button)==entry->proxy)object_setClass(entry->button,entry->buttonClass);
    else ++keptClasses;
    NSView *root=entry->root;
    root.postsFrameChangedNotifications=entry->savedPosts;
    root.autoresizingMask=entry->savedMask;
    if(root.superview==entry->container){
        NSSize size=root.frame.size;
        entry->original.contentView=root;
        // Keep a length the item set while hosted; the native window follows the root.
        NSRect frame=NSMakeRect(entry->savedFrame.origin.x,entry->savedFrame.origin.y,size.width,entry->savedFrame.size.height);
        if(!NSEqualRects(root.frame,frame))root.frame=frame;
    }
    NSPanel *panel=entry->host;entry->host=nil;
    if(tracking.depth){
        if(!tracking.closing)tracking.closing=[NSMutableArray new];
        [tracking.closing addObject:panel];
        // The menu this entry presented, at any nesting level and even if the item swapped it.
        for(Popup &popup:tracking.popups)if(popup.entry==entry){
            [popup.menu cancelTrackingWithoutAnimation];
            // Rehosting in the same turn can leave the loop asleep; one event makes it see the cancel.
            if(!tracking.woken){tracking.woken=true;[NSApp postEvent:wakeEvent() atStart:NO];}
        }
    }else {[panel orderOut:nil];[panel close];}
    [entries removeObject:entry];
}
NSRect barFrame(NSScreen *screen){
    NSRect frame=screen.frame;frame.size.height=height;
    NSString *edge=configuration[@"edge"] ?: @"bottom";
    if([edge isEqual:@"top"])frame.origin.y=NSMaxY(screen.frame)-height;
    else if([edge isEqual:@"floating"]){
        frame.origin.x+=[configuration[@"x"] doubleValue];frame.origin.y+=[configuration[@"y"] doubleValue];
        double width=[configuration[@"width"] doubleValue];if(width>0)frame.size.width=std::min(width,(double)screen.frame.size.width);
    }
    return frame;
}
// NSWindow.frame of a status window can be stale; WindowServer owns its real position.
// One WindowServer query for exactly these windows; never a global window list.
void nativeFrames(const std::vector<MAK4_STATUS_ENTRY *> &shown){
    std::vector<const void *> numbers;
    for(MAK4_STATUS_ENTRY *entry:shown){
        entry->native=NSZeroRect;
        if(entry->original.windowNumber>0)numbers.push_back((const void *)(uintptr_t)entry->original.windowNumber);
    }
    if(numbers.empty())return;
    CFArrayRef ids=CFArrayCreate(nullptr,numbers.data(),numbers.size(),nullptr);
    CFArrayRef list=CGWindowListCreateDescriptionFromArray(ids);CFRelease(ids);
    double primary=NSMaxY(NSScreen.screens.firstObject.frame);
    for(NSDictionary *info in (__bridge NSArray *)list){
        CGRect bounds;NSInteger number=[info[(id)kCGWindowNumber] integerValue];
        if(![info[(id)kCGWindowIsOnscreen] boolValue] || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&bounds))continue;
        for(MAK4_STATUS_ENTRY *entry:shown)if(entry->original.windowNumber==number)
            entry->native=NSMakeRect(bounds.origin.x,primary-bounds.origin.y-bounds.size.height,bounds.size.width,bounds.size.height);
    }
    if(list)CFRelease(list);
}
// Items keep the native right-to-left order and right inset, packed by their current widths.
// A visible item WindowServer has not placed yet goes leftmost on the first screen until a
// later event or refresh reads its real position.
void layout(){
    layoutPending=false;
    if(!installed)return;
    ++layouts;laying=true;
    std::vector<MAK4_STATUS_ENTRY *> shown;
    for(MAK4_STATUS_ENTRY *entry in [entries copy]){
        NSStatusItem *item=entry->item;
        // Released by the app without removeStatusItem:; its window normally closes first.
        if(!item){unhost(entry);continue;}
        if(!item.visible){[entry->host orderOut:nil];continue;}
        shown.push_back(entry);
    }
    nativeFrames(shown);
    std::map<NSUInteger,std::vector<MAK4_STATUS_ENTRY *>> groups;
    NSArray<NSScreen *> *screens=NSScreen.screens;
    for(MAK4_STATUS_ENTRY *entry:shown){
        NSPoint middle=NSMakePoint(NSMidX(entry->native),NSMidY(entry->native));NSUInteger index=0;
        if(!NSIsEmptyRect(entry->native))for(NSUInteger i=0;i<screens.count;++i)if(NSPointInRect(middle,screens[i].frame))index=i;
        groups[index].push_back(entry);
    }
    for(auto &group:groups){
        if(group.first>=screens.count)continue;
        NSScreen *screen=screens[group.first];NSRect bar=barFrame(screen);
        auto &list=group.second;
        std::stable_sort(list.begin(),list.end(),[](MAK4_STATUS_ENTRY *a,MAK4_STATUS_ENTRY *b){return NSMaxX(a->native)>NSMaxX(b->native);});
        CGFloat inset=NSIsEmptyRect(list.front()->native)?0:std::max(0.0,(double)(NSMaxX(screen.frame)-NSMaxX(list.front()->native)));
        CGFloat x=NSMaxX(bar)-inset;
        for(MAK4_STATUS_ENTRY *entry:list){
            NSView *root=entry->root;NSSize size=root.frame.size;x-=size.width;
            NSRect frame=NSMakeRect(x,NSMinY(bar),size.width,height);
            if(!NSEqualRects(entry->host.frame,frame))[entry->host setFrame:frame display:NO];
            NSRect inner=NSMakeRect(0,round((height-size.height)/2),size.width,size.height);
            if(!NSEqualRects(root.frame,inner))root.frame=inner;
            if(!entry->host.visible)[entry->host orderFrontRegardless];
        }
    }
    laying=false;
}
// Bursts of frame and move notifications collapse into one pass.
void scheduleLayout(){
    if(!NSThread.isMainThread){dispatch_async(dispatch_get_main_queue(),^{scheduleLayout();});return;}
    if(layoutPending)return;
    layoutPending=true;
    unsigned long scheduled=generation;
    CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{if(scheduled==generation)layout();});
    CFRunLoopWakeUp(CFRunLoopGetMain());
}
void restore();
// Process-wide retire slot. Selectors are uniqued across images, so every build sees the same key.
const void *retireKey(){return (const void *)sel_registerName("mak4MenubarStatusRetire");}
void (^const retireBlock)(void)=^{restore();};
void restore(){
    ++generation;
    installed=false;layoutPending=false;
    for(NSArray *pair in observers)[pair[0] removeObserver:pair[1]];
    observing-=observers.count;observers=nil;
    for(MAK4_STATUS_ENTRY *entry in [entries copy])unhost(entry);
    entries=nil;configuration=nil;background=nil;skipped=0;
    if(objc_getAssociatedObject(NSApp,retireKey())==(id)retireBlock)
        objc_setAssociatedObject(NSApp,retireKey(),nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
void observe(NSNotificationCenter *center,NSString *name){
    id token=[center addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification *note){
        (void)note;if(installed)scheduleLayout();
    }];
    [observers addObject:@[center,token]];++observing;
}
std::string status(){
    return (installed?"PASS: ":"ERROR: ")+std::string("status preview ")+(installed?"on":"off")+", hosted="+std::to_string(entries.count)+
        ", skipped="+std::to_string(skipped)+", layouts="+std::to_string(layouts)+", presents="+std::to_string(presents)+
        ", unsupported="+std::to_string(unsupported)+", keptClasses="+std::to_string(keptClasses)+", observers="+std::to_string(observing)+".\n";
}
}
extern "C" const char *mak4_menubar_status_call(const char *command,const char *directory){
    static thread_local std::string threadReply;
    // Each native injector worker copies its own response after main-queue delivery.
    // Another caller must not invalidate that pointer while its worker is copying.
    std::string *response=&threadReply;
    auto action=^{
        if(!strcmp(command,"inspect")){*response=inventory();return;}
        if(!strcmp(command,"restore")){restore();*response="PASS: status preview removed; native status items restored.\n";return;}
        if(!strcmp(command,"refresh")){
            if(!installed){*response="ERROR: status preview off.\n";return;}
            adopt();layout();*response=status();return;
        }
        if(!strcmp(command,"set")){
            using Call=const char *(*)(const char *,const char *);
            Call previous=(Call)dlsym(RTLD_DEFAULT,"mak4_menubar_status_call");
            NSString *file=[[NSString stringWithUTF8String:directory ?: ""] stringByAppendingPathComponent:@"bar.json"];
            NSData *data=[NSData dataWithContentsOfFile:file];NSError *error=nil;
            id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:&error]:nil;
            if(![parsed isKindOfClass:NSDictionary.class]){*response="ERROR: missing or invalid bar.json.\n";return;}
            for(NSString *key in @[@"height",@"x",@"y",@"width"])
                if(parsed[key] && (![parsed[key] isKindOfClass:NSNumber.class] || !std::isfinite([parsed[key] doubleValue]))){*response="ERROR: invalid bar geometry.\n";return;}
            if(parsed[@"edge"] && ![@[@"top",@"bottom",@"floating"] containsObject:parsed[@"edge"]]){*response="ERROR: invalid edge.\n";return;}
            // Retire whichever build is live through the shared slot; dlsym only finds the first
            // loaded image, which still covers builds that predate the slot.
            void (^live)(void)=objc_getAssociatedObject(NSApp,retireKey());
            if(live && live!=retireBlock)live();
            if(previous && previous!=&mak4_menubar_status_call)previous("restore","");
            restore();
            configuration=parsed;entries=[NSMutableArray new];observers=[NSMutableArray new];
            if(!proxies){
                // Shared so a build can recognise and repair proxies an earlier build left behind.
                const void *key=(const void *)sel_registerName("mak4MenubarStatusProxies");
                proxies=objc_getAssociatedObject(NSApp,key);
                if(!proxies){proxies=[NSMutableSet new];objc_setAssociatedObject(NSApp,key,proxies,OBJC_ASSOCIATION_RETAIN_NONATOMIC);}
            }
            height=parsed[@"height"]?[parsed[@"height"] doubleValue]:32;
            height=std::max(24.0,std::min(96.0,(double)height));
            background=color(parsed[@"background"],[NSColor colorWithSRGBRed:0.16 green:0.18 blue:0.20 alpha:1]);
            installed=true;
            objc_setAssociatedObject(NSApp,retireKey(),retireBlock,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            observe(NSNotificationCenter.defaultCenter,NSApplicationDidChangeScreenParametersNotification);
            observe(NSWorkspace.sharedWorkspace.notificationCenter,NSWorkspaceActiveSpaceDidChangeNotification);
            adopt();layout();
        }
        if(!strcmp(command,"verify") || !strcmp(command,"set"))*response=status();
        else *response="ERROR: unknown status preview command.\n";
    };
    if(NSThread.isMainThread)action();else dispatch_sync(dispatch_get_main_queue(),action);
    return response->c_str();
}
