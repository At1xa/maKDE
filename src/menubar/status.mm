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
#include <optional>
#include <string>
#include <vector>
#include "surface-config.hpp"
#include "panel-background.hpp"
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

// Transparent container above the shared panel background. The native content view keeps its
// own height and is centred inside it.
@interface MAK4_STATUS_CLASS : NSView
@end
@implementation MAK4_STATUS_CLASS
- (BOOL)isOpaque {return NO;}
@end

// Everything needed to put one native status window back exactly as it was.
@interface MAK4_STATUS_ENTRY : NSObject {
@public
    NSWindow *original;
    NSView *root, *placeholder;
    NSButton *button; // nil for a custom view, which handles its own events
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
CGFloat height; // the panel frame's thickness
menuSurface::Background panelBackground; // only in the backgroundOwner
bool installed, layoutPending, laying;
unsigned long generation;
unsigned long layouts, presents, unsupported, drags, skipped, observing, keptClasses, customs;
bool hostCustom; // bar.json customViews: also rehost item.view owners (SwiftUI system items)
unsigned long packedGroups; // narrow/unknown native slots that require local compaction
id dragMonitor;  // app-local; exists only while a custom view is hosted
// The custom item whose Cmd-press in its host started a native drag. Its view never saw that
// press, so the rest of the gesture goes where it goes natively, to the native window.
__weak MAK4_STATUS_ENTRY *draggingEntry;
// The custom item whose host took the last ordinary left press, until a module popup is placed
// for it or another press happens.
__weak MAK4_STATUS_ENTRY *pressedEntry;
NSMapTable<NSWindow *,MAK4_STATUS_ENTRY *> *modules; // weak popup window -> weak entry it is bounded for
// The native requested top and source root's screen y before bounding. Retaining
// these lets restore undo our vertical placement without guessing a Swift ABI.
NSMapTable<NSWindow *,NSValue *> *moduleAnchors;
unsigned long bounded;
const char *moduleState="off";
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
// The same for a private BOOL getter; unverified reads as unknown.
std::optional<bool> flag(id object,const char *name){
    if(!object)return std::nullopt;
    SEL selector=sel_registerName(name);Method method=class_getInstanceMethod(object_getClass(object),selector);
    if(!method || strcmp(method_getTypeEncoding(method),"B16@0:8"))return std::nullopt;
    return ((BOOL(*)(id,SEL))objc_msgSend)(object,selector);
}
void scheduleLayout();
void unhost(MAK4_STATUS_ENTRY *entry);
const void *closedKey(){return (const void *)sel_registerName("mak4MenubarStatusClosedItems");}
void nativeFrames(const std::vector<MAK4_STATUS_ENTRY *> &shown);
// Popovers anchored to a hosted item are child windows of its host. On restore, move the open
// ones with the root so they stay attached and open, as when a native status window moves.
// (Hosting the other way needs nothing: AppKit itself closes a popover whose view leaves its
// window, so resurrecting that window would leave one the popover no longer manages.)
void carry(NSWindow *from,NSWindow *to,NSPoint before,NSPoint after){
    for(NSWindow *child in from.childWindows){
        if(!child.visible)continue;
        [from removeChildWindow:child];
        [child setFrameOrigin:NSMakePoint(NSMinX(child.frame)+after.x-before.x,NSMinY(child.frame)+after.y-before.y)];
        [to addChildWindow:child ordered:NSWindowAbove];
    }
}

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
// Cmd-drag reordering is the native window's own: -[NSStatusBarWindow sendEvent:] takes a
// left press with Command and none of these, starts the item's drag and has WindowServer drag
// that window under the cursor (verified disassembly, macOS 14.5). Anything else goes to super.
const NSEventModifierFlags dragExcluded=NSEventModifierFlagShift|NSEventModifierFlagControl|NSEventModifierFlagOption|
    NSEventModifierFlagNumericPad|NSEventModifierFlagHelp|NSEventModifierFlagFunction;
bool dragGesture(NSEvent *event){
    return event.type==NSEventTypeLeftMouseDown && (event.modifierFlags & NSEventModifierFlagCommand) && !(event.modifierFlags & dragExcluded);
}
enum class Drag {started, refused, click};
// Hands a Cmd-press in a host to the native status window. WindowServer follows the real cursor,
// and a cursor outside the native bar counts as dragged out of it, which removes items that allow
// removal; so this is only done while the press is inside the native window's vertical span (a
// host over the native bar). Elsewhere the press is refused, as before.
// A host mouse event at the same point of the item in its native window, where the placeholder
// stands for the root.
NSEvent *retarget(MAK4_STATUS_ENTRY *entry,NSEvent *event){
    NSView *root=entry->root,*placeholder=entry->placeholder;
    NSPoint point=[root convertPoint:event.locationInWindow fromView:nil];
    if(root.isFlipped!=placeholder.isFlipped)point.y=NSHeight(root.bounds)-point.y;
    return [NSEvent mouseEventWithType:event.type location:[placeholder convertPoint:point toView:nil] modifierFlags:event.modifierFlags
        timestamp:event.timestamp windowNumber:entry->original.windowNumber context:nil eventNumber:event.eventNumber clickCount:event.clickCount pressure:event.pressure];
}
Drag nativeDrag(MAK4_STATUS_ENTRY *entry,NSEvent *event){
    NSStatusItem *item=entry->item;
    auto dragging=flag(item,"_isDragging");
    if(!item || !dragging || *dragging)return Drag::refused;
    nativeFrames({entry});
    NSPoint cursor=[event.window convertPointToScreen:event.locationInWindow];
    if(NSIsEmptyRect(entry->native) || cursor.y<NSMinY(entry->native) || cursor.y>NSMaxY(entry->native))return Drag::refused;
    [entry->original sendEvent:retarget(entry,event)];
    // Not draggable (its behavior or kind): native passed the press to its content, here the
    // empty placeholder, so the host handles it as the ordinary click it is natively.
    if(!flag(item,"_isDragging").value_or(false))return Drag::click;
    ++drags;return Drag::started;
}
void proxyMouseDown(id self,SEL selector,NSEvent *event){
    if(MAK4_STATUS_ENTRY *entry=hosted(self)){
        if(dragGesture(event))switch(nativeDrag(entry,event)){
            case Drag::started:return;
            case Drag::refused:++unsupported;return;
            case Drag::click:break;
        }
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
// A custom-view item (item.view, such as Control Center's SwiftUI items) inside the native root.
// The whole root moves, so overlays added next to the view inside it travel with it.
NSStatusItem *customItem(NSWindow *window){
    Class rootClass=objc_getClass("NSStatusBarContentView");
    NSView *root=window.contentView;
    if(!rootClass || !root || object_getClass(root)!=rootClass)return nil;
    NSStatusItem *item=getter(window,"statusItem");
    if(![item isKindOfClass:NSStatusItem.class])return nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    NSView *candidate=item.view;
#pragma clang diagnostic pop
    return candidate && candidate!=root && [candidate isDescendantOf:root]?item:nil;
}
// Cmd-drag of a custom view goes to its native window like a button's (nativeDrag). Only events
// in our own hosts are consumed; everything else passes through unchanged.
void watchDrags(){
    if(dragMonitor)return;
    dragMonitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown|NSEventMaskLeftMouseDragged|NSEventMaskLeftMouseUp handler:^NSEvent *(NSEvent *event){
        if(!event.window)return event;
        if(MAK4_STATUS_ENTRY *entry=draggingEntry;entry && event.window==entry->host && event.type!=NSEventTypeLeftMouseDown){
            // The native drag completes on this release (measured: dropping it leaves the drag on).
            if(event.type==NSEventTypeLeftMouseUp)draggingEntry=nil;
            return retarget(entry,event);
        }
        if(event.type!=NSEventTypeLeftMouseDown)return event;
        pressedEntry=nil;
        for(MAK4_STATUS_ENTRY *entry in entries)if(!entry->button && entry->host==event.window){
            if(dragGesture(event))switch(nativeDrag(entry,event)){
                case Drag::started:draggingEntry=entry;return nil;
                case Drag::refused:++unsupported;return nil;
                case Drag::click:break;
            }
            pressedEntry=entry;return event;
        }
        return event;
    }];
}
// Control Center opens a custom item's module popup (ControlCenterApp.ModuleWindow) below the
// item's window through the public -[NSWindow setFrameTopLeftPoint:] (REA + live probe, macOS
// 14.5). Below a bottom or floating host that point leaves most of the popup off screen, so for a
// popup placed right after a press in a custom host is bounded to the screen. Native placement
// inside the ten-point shadow margin, size and content stay unchanged.
const char *const moduleClassName="ControlCenterApp.ModuleWindow";
const char *const topLeftEncoding="v32@0:8{CGPoint=dd}16";
// Kept after restore: a wrapper installed later on top of ours may still call through it.
struct {
    Class type=Nil;
    IMP original=nullptr; // the class's own implementation we replaced; null when we added ours
    bool added=false;     // an added method cannot be removed; ours then stays and forwards
    bool hooked=false;    // our wrapper is in the class's chain
} moduleHook;
NSPoint boundModule(NSWindow *window,NSPoint point){
    // The coordinator places the popup's top at the item's window; anything else is not ours.
    auto anchored=[&](MAK4_STATUS_ENTRY *entry){
        NSWindow *host=entry?entry->host:nil;
        return host && host.visible && [entries containsObject:entry] && point.y>=NSMinY(host.frame)-8 && point.y<=NSMaxY(host.frame);
    };
    MAK4_STATUS_ENTRY *entry=pressedEntry;
    if(anchored(entry)){pressedEntry=nil;[modules setObject:entry forKey:window];}
    else {entry=[modules objectForKey:window];if(!anchored(entry))return point;}
    NSWindow *host=entry->host;
    NSRect source=[host convertRectToScreen:[entry->root convertRect:entry->root.bounds toView:nil]];
    [moduleAnchors setObject:[NSValue valueWithPoint:NSMakePoint(point.y,NSMinY(source))] forKey:window];
    NSRect screen=(host.screen ?: NSScreen.mainScreen).frame;
    CGFloat height=NSHeight(window.frame),width=NSWidth(window.frame);
    NSPoint requested=point;
    // Native module frames include shadows: the combined panel normally overhangs
    // the display by ten points. Keep that margin, but not an off-screen module.
    if(width<=NSWidth(screen)+20)
        point.x=std::max(NSMinX(screen)-10,std::min(point.x,NSMaxX(screen)+10-width));
    // Below the screen: above the host when the whole popup fits there, else clamped inside.
    if(point.y-height<NSMinY(screen) && NSMaxY(host.frame)+height<=NSMaxY(screen))point.y=NSMaxY(host.frame)+height;
    else point.y=std::min(NSMaxY(screen),std::max(point.y,NSMinY(screen)+height));
    if(!NSEqualPoints(point,requested))++bounded;
    return point;
}
void moduleSetTopLeft(NSWindow *self,SEL selector,NSPoint point){
    // Read before calling out, so a restore during the call cannot change what this call runs.
    IMP next=moduleHook.original ?: class_getMethodImplementation(class_getSuperclass(moduleHook.type),selector);
    if(installed && modules)point=boundModule(self,point);
    ((void(*)(id,SEL,NSPoint))next)(self,selector,point);
}
// Hooks only the named class, and only when its method is NSWindow's public setter with the
// expected encoding. Never changes an object's class. Unavailable leaves native behavior.
bool hookModules(){
    if(moduleHook.hooked)return true;
    SEL selector=@selector(setFrameTopLeftPoint:);
    Class type=objc_getClass(moduleClassName);
    Method base=class_getInstanceMethod(NSWindow.class,selector),method=type?class_getInstanceMethod(type,selector):nullptr;
    if(!type || !base || !method || ![type isSubclassOfClass:NSWindow.class] || (moduleHook.type && moduleHook.type!=type) ||
        strcmp(method_getTypeEncoding(base),topLeftEncoding) || strcmp(method_getTypeEncoding(method),topLeftEncoding))return false;
    moduleHook.type=type;
    if(method==class_getInstanceMethod(class_getSuperclass(type),selector)){
        if(!class_addMethod(type,selector,(IMP)moduleSetTopLeft,topLeftEncoding))return false;
        moduleHook.added=true;
    }else {
        // Its own implementation (or another build's wrapper): wrap it, restored on restore.
        moduleHook.original=method_getImplementation(method);
        method_setImplementation(method,(IMP)moduleSetTopLeft);
    }
    moduleHook.hooked=true;
    return true;
}
void unhookModules(){
    pressedEntry=nil;modules=nil;moduleAnchors=nil;
    if(!moduleHook.hooked || moduleHook.added)return;
    // Someone wrapped ours meanwhile: stay in their chain, inactive and forwarding.
    Method method=class_getInstanceMethod(moduleHook.type,@selector(setFrameTopLeftPoint:));
    if(method_getImplementation(method)!=(IMP)moduleSetTopLeft)return;
    method_setImplementation(method,moduleHook.original);
    moduleHook.hooked=false;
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
        for(MAK4_STATUS_ENTRY *entry in entries)if(entry->original==window){root=entry->root;standard=entry->button!=nil;item=entry->item;}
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
    if(!item && hostCustom)item=customItem(window);
    if(!proxy && (button || !item)){++skipped;return;}
    // A closed native window can remain retained and visible after its root is
    // restored. Remember the removed item weakly across runtime builds; a new
    // item reusing the window is eligible normally.
    NSHashTable *closed=objc_getAssociatedObject(window,closedKey());
    if([closed containsObject:item])return;
    MAK4_STATUS_ENTRY *entry=[MAK4_STATUS_ENTRY new];
    NSView *root=window.contentView;
    entry->original=window;entry->root=root;entry->button=button;entry->item=item;
    entry->buttonClass=button?object_getClass(button):Nil;entry->proxy=proxy;
    entry->savedFrame=root.frame;entry->savedMask=root.autoresizingMask;entry->savedPosts=root.postsFrameChangedNotifications;
    entry->observers=[NSMutableArray new];entry->native=NSZeroRect;
    NSRect frame=NSMakeRect(0,0,root.frame.size.width,height);
    NSPanel *panel=[[MAK4_STATUS_PANEL alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    panel.identifier=@"mak4.status-preview";panel.level=menuSurface::statusLevel;
    panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;
    panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
    panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;
    MAK4_STATUS_CLASS *container=[[MAK4_STATUS_CLASS alloc] initWithFrame:frame];
    panel.contentView=container;
    entry->host=panel;entry->container=container;
    // A container keeps the host at the bar height; as a direct content view AppKit forces 24 pt.
    entry->placeholder=[[NSView alloc] initWithFrame:root.frame];
    window.contentView=entry->placeholder;
    [container addSubview:root];
    // Width must stay flexible: item length changes reach the root through the host's constraint
    // pass, which grows the window and relies on autoresizing to widen the root.
    root.autoresizingMask=NSViewWidthSizable|NSViewMinYMargin|NSViewMaxYMargin;
    root.postsFrameChangedNotifications=YES;
    if(button)object_setClass(button,proxy);
    else {++customs;watchDrags();}
    [entries addObject:entry];
    // Item length changes resize the root in place; window moves come from WindowServer. Frame
    // changes made by layout itself are already final.
    watch(entry,NSViewFrameDidChangeNotification,root,^{if(!laying)scheduleLayout();});
    // AppKit also moves the native window when item.visible changes, so that arrives here too.
    for(NSString *name in @[NSWindowDidMoveNotification,NSWindowDidResizeNotification,NSWindowDidChangeScreenNotification])
        watch(entry,name,window,^{scheduleLayout();});
    __weak MAK4_STATUS_ENTRY *weak=entry;
    watch(entry,NSWindowWillCloseNotification,window,^{if(MAK4_STATUS_ENTRY *strong=weak){
        NSHashTable *closed=objc_getAssociatedObject(window,closedKey());
        if(!closed){closed=[NSHashTable weakObjectsHashTable];objc_setAssociatedObject(window,closedKey(),closed,OBJC_ASSOCIATION_RETAIN_NONATOMIC);}
        if(strong->item)[closed addObject:strong->item];
        unhost(strong);[window orderOut:nil];
    }});
}
// Windows host() turned down this installation, so occlusion events do not retry them; weak.
NSHashTable<NSWindow *> *rejected;
unsigned long autoAdopted;
// One window, from an event: hosts it if it is an unknown, visible, supported status window.
void adoptWindow(NSWindow *window){
    static Class windowClass=objc_getClass("NSStatusBarWindow");
    // A removed item's window is closed and ordered out before its last occlusion event.
    if(!windowClass || ![window isKindOfClass:windowClass] || !window.visible || [rejected containsObject:window])return;
    for(MAK4_STATUS_ENTRY *entry in entries)if(entry->original==window)return;
    NSUInteger count=entries.count;
    host(window);
    if(entries.count==count)[rejected addObject:window];
    else {++autoAdopted;scheduleLayout();}
}
// Only this process's own native status windows; never a global window scan.
void adopt(){
    Class windowClass=objc_getClass("NSStatusBarWindow");
    if(!windowClass)return;
    skipped=0;[rejected removeAllObjects];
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
    if(!entry->button){
        if(!--customs && dragMonitor){[NSEvent removeMonitor:dragMonitor];dragMonitor=nil;draggingEntry=nil;pressedEntry=nil;}
    }else if(object_getClass(entry->button)==entry->proxy)object_setClass(entry->button,entry->buttonClass);
    else ++keptClasses;
    NSView *root=entry->root;
    root.postsFrameChangedNotifications=entry->savedPosts;
    root.autoresizingMask=entry->savedMask;
    NSPanel *panel=entry->host;entry->host=nil;
    // Popovers anchored to the item are children of the host; they would stay behind.
    bool children=panel.childWindows.count;
    NSPoint hostedOrigin=[panel convertRectToScreen:[root convertRect:root.bounds toView:nil]].origin;
    if(root.superview==entry->container){
        NSSize size=root.frame.size;
        entry->original.contentView=root;
        // Keep a length the item set while hosted; the native window follows the root.
        NSRect frame=NSMakeRect(entry->savedFrame.origin.x,entry->savedFrame.origin.y,size.width,entry->savedFrame.size.height);
        if(!NSEqualRects(root.frame,frame))root.frame=frame;
    }
    NSMutableArray<NSWindow *> *openModules=[NSMutableArray new];
    for(NSWindow *window in modules.keyEnumerator)
        if(window.visible && [modules objectForKey:window]==entry)[openModules addObject:window];
    if(children || openModules.count){
        // NSWindow.frame of a status window can be stale; ask WindowServer once.
        nativeFrames({entry});
        NSRect native=NSIsEmptyRect(entry->native)?entry->original.frame:entry->native;
        carry(panel,entry->original,hostedOrigin,NSMakePoint(NSMinX(native)+NSMinX(root.frame),NSMinY(native)+NSMinY(root.frame)));
        for(NSWindow *window in openModules){
            NSValue *value=[moduleAnchors objectForKey:window];
            [modules removeObjectForKey:window];[moduleAnchors removeObjectForKey:window];
            if(!value)continue;
            NSPoint anchor=value.pointValue;
            // Horizontal native clamping and shadow overhang stay as placed by
            // the coordinator. Only reverse our vertical source displacement.
            CGFloat top=anchor.x+NSMinY(native)+NSMinY(root.frame)-anchor.y;
            [window setFrameTopLeftPoint:NSMakePoint(NSMinX(window.frame),top)];
        }
    }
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
    ++layouts;laying=true;packedGroups=0;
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
        // item.visible expresses the application's preference, not whether the
        // native bar is revealed in this Space. An offscreen/unplaced native
        // slot must not create a permanently visible replacement in fullscreen.
        NSUInteger index=NSNotFound;
        if(!NSIsEmptyRect(entry->native))for(NSUInteger i=0;i<screens.count;++i)
            if(NSIntersectsRect(entry->native,screens[i].frame)){index=i;break;}
        if(index==NSNotFound){[entry->host orderOut:nil];continue;}
        groups[index].push_back(entry);
    }
    NSMutableIndexSet *backgroundScreens=[NSMutableIndexSet new];
    for(auto &group:groups){
        if(group.first>=screens.count)continue;
        // Plasma's applet area: along the panel inside the content insets, across it the frame.
        NSScreen *screen=screens[group.first];menuSurface::Surface surface=menuSurface::surface(configuration,screen);
        if(!menuSurface::sharesNativeBackground(surface.frame,screen.frame,NSHeight(group.second.front()->native)))
            [backgroundScreens addIndex:group.first];
        // Native slots keep their exact WindowServer positions relative to the frame's right edge,
        // so a full-width docked panel places every item where macOS does. Locally packed items
        // (slots that do not fit) start at Plasma's content inset instead.
        NSRect bar=NSMakeRect(NSMinX(surface.content),NSMinY(surface.frame),NSWidth(surface.content),NSHeight(surface.frame));
        NSRect slotArea=NSMakeRect(NSMinX(surface.frame),NSMinY(surface.frame),NSWidth(surface.frame),NSHeight(surface.frame));
        auto &list=group.second;
        std::stable_sort(list.begin(),list.end(),[](MAK4_STATUS_ENTRY *a,MAK4_STATUS_ENTRY *b){return NSMaxX(a->native)>NSMaxX(b->native);});
        CGFloat inset=NSIsEmptyRect(list.front()->native)?0:std::max(0.0,(double)(NSMaxX(screen.frame)-NSMaxX(list.front()->native)));
        // A narrow floating surface may not have room for the native bar's empty
        // slots. Preserve the inset only while this owner's items still fit.
        CGFloat occupied=0;
        for(MAK4_STATUS_ENTRY *entry:list)occupied+=entry->root.frame.size.width;
        inset=std::min(inset,std::max(0.0,(double)(bar.size.width-occupied)));
        CGFloat x=NSMaxX(bar)-inset;
        // Preserve each WindowServer slot, including gaps belonging to another
        // owner. Packing this process's items together overlaps interleaved owners.
        // Small floating bars retain local compaction when native slots do not fit;
        // that fallback is reported, because cross-owner compaction needs a broker.
        bool slots=true;
        CGFloat shift=NSMaxX(slotArea)-NSMaxX(screen.frame),previous=NSMaxX(slotArea);
        for(MAK4_STATUS_ENTRY *entry:list){
            CGFloat right=NSMaxX(entry->native)+shift,left=right-entry->root.frame.size.width;
            if(NSIsEmptyRect(entry->native) || left<NSMinX(slotArea)-0.5 || right>previous+0.5)slots=false;
            previous=left;
        }
        if(!slots)++packedGroups;
        for(MAK4_STATUS_ENTRY *entry:list){
            NSView *root=entry->root;NSSize size=root.frame.size;
            if(slots)x=NSMaxX(entry->native)+shift-size.width;else x-=size.width;
            CGFloat hostHeight=NSHeight(bar);
            NSRect frame=NSMakeRect(x,NSMinY(bar),size.width,hostHeight);
            // An attached top preview moves with the native reveal animation,
            // rather than snapping back to the fully revealed top strip.
            if([configuration[@"location"] isEqual:@"top"] || !configuration[@"location"])
                frame.origin.y+=NSMinY(entry->native)-(NSMaxY(screen.frame)-NSHeight(entry->native));
            if(!NSEqualRects(entry->host.frame,frame))[entry->host setFrame:frame display:NO];
            NSRect inner=NSMakeRect(0,round((hostHeight-size.height)/2),size.width,size.height);
            if(!NSEqualRects(root.frame,inner))root.frame=inner;
            if(!entry->host.visible)[entry->host orderFrontRegardless];
        }
    }
    if(menuSurface::ownsBackground(configuration)){
        if(backgroundScreens.count)panelBackground.update(configuration,backgroundScreens,menuSurface::statusBackgroundLevel);
        else panelBackground.clear();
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
void restore(bool keepPanelCache=false);
// Process-wide retire slot. Selectors are uniqued across images, so every build sees the same key.
const void *retireKey(){return (const void *)sel_registerName("mak4MenubarStatusRetire");}
void (^const retireBlock)(void)=^{restore();};
void restore(bool keepPanelCache){
    ++generation;
    installed=false;layoutPending=false;
    for(NSArray *pair in observers)[pair[0] removeObserver:pair[1]];
    observing-=observers.count;observers=nil;
    for(MAK4_STATUS_ENTRY *entry in [entries copy])unhost(entry);
    panelBackground.clear();
    entries=nil;rejected=nil;configuration=nil;skipped=0;hostCustom=false;
    unhookModules();moduleState="off";
    if(!keepPanelCache)menuPanel::clear();
    if(objc_getAssociatedObject(NSApp,retireKey())==(id)retireBlock)
        objc_setAssociatedObject(NSApp,retireKey(),nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
void observe(NSNotificationCenter *center,NSString *name){
    id token=[center addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification *note){
        (void)note;if(installed)scheduleLayout();
    }];
    [observers addObject:@[center,token]];++observing;
}
// New items arrive as public window events, verified on Darwin 23 for a new NSStatusBarWindow:
// DidResize while AppKit creates and sizes it, then DidChangeOcclusionState and DidMove from the
// run loop once WindowServer places it. Occlusion alone misses a window placed fully covered.
// NSWindowDidUpdateNotification also arrives, but after every event for every window. Unrelated
// windows cost one class check; adoption waits for the run loop, outside AppKit's item setup.
void observeNewItems(){
    unsigned long installation=generation;
    static Class windowClass=objc_getClass("NSStatusBarWindow");
    if(!windowClass)return;
    for(NSString *name in @[NSWindowDidChangeOcclusionStateNotification,NSWindowDidMoveNotification,NSWindowDidResizeNotification]){
        id token=[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification *note){
            NSWindow *window=note.object;
            if(!installed || installation!=generation || ![window isKindOfClass:windowClass] || [rejected containsObject:window])return;
            for(MAK4_STATUS_ENTRY *entry in entries)if(entry->original==window){scheduleLayout();return;}
            __weak NSWindow *weak=window;
            CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{
                if(installed && installation==generation)if(NSWindow *strong=weak)adoptWindow(strong);
            });
            CFRunLoopWakeUp(CFRunLoopGetMain());
        }];
        [observers addObject:@[NSNotificationCenter.defaultCenter,token]];++observing;
    }
}
std::string status(){
    return (installed?"PASS: ":"ERROR: ")+std::string("status preview ")+(installed?"on":"off")+", hosted="+std::to_string(entries.count)+", custom="+std::to_string(customs)+
        ", skipped="+std::to_string(skipped)+", adopted="+std::to_string(autoAdopted)+", layouts="+std::to_string(layouts)+", packedGroups="+std::to_string(packedGroups)+", presents="+std::to_string(presents)+
        ", unsupported="+std::to_string(unsupported)+", drags="+std::to_string(drags)+", keptClasses="+std::to_string(keptClasses)+
        ", moduleHook="+moduleState+", bounded="+std::to_string(bounded)+", observers="+std::to_string(observing)+", backgrounds="+std::to_string(panelBackground.windows.count)+", opacity="+std::to_string((int)std::lround(panelBackground.panelOpacity()*100))+"%.\n";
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
            if(auto error=menuSurface::validatePanel(parsed);!error.empty()){*response=error;return;}
            // Retire whichever build is live through the shared slot; dlsym only finds the first
            // loaded image, which still covers builds that predate the slot.
            void (^live)(void)=objc_getAssociatedObject(NSApp,retireKey());
            if(live && live!=retireBlock)live();
            if(previous && previous!=&mak4_menubar_status_call)previous("restore","");
            restore(true);
            configuration=parsed;entries=[NSMutableArray new];observers=[NSMutableArray new];
            if(!proxies){
                // Shared so a build can recognise and repair proxies an earlier build left behind.
                const void *key=(const void *)sel_registerName("mak4MenubarStatusProxies");
                proxies=objc_getAssociatedObject(NSApp,key);
                if(!proxies){proxies=[NSMutableSet new];objc_setAssociatedObject(NSApp,key,proxies,OBJC_ASSOCIATION_RETAIN_NONATOMIC);}
            }
            if(NSScreen *first=NSScreen.screens.firstObject)height=menuSurface::surface(parsed,first).thickness;
            hostCustom=[parsed[@"customViews"] boolValue];
            if(hostCustom && hookModules()){
                moduleState="on";modules=[NSMapTable weakToWeakObjectsMapTable];
                moduleAnchors=[NSMapTable weakToStrongObjectsMapTable];
            }
            else if(hostCustom)moduleState="unavailable";
            installed=true;
            objc_setAssociatedObject(NSApp,retireKey(),retireBlock,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            observe(NSNotificationCenter.defaultCenter,NSApplicationDidChangeScreenParametersNotification);
            observe(NSWorkspace.sharedWorkspace.notificationCenter,NSWorkspaceActiveSpaceDidChangeNotification);
            rejected=[NSHashTable weakObjectsHashTable];observeNewItems();
            if(menuSurface::ownsBackground(parsed)){
                // Whether a window covers the panel can only change when the window server's
                // answer can: another app comes forward, the Space changes, or an app is hidden
                // or quits. Re-read it then and re-target panelOpacity (Panel.qml:191, 142-147).
                for(NSString *name in @[NSWorkspaceDidActivateApplicationNotification,NSWorkspaceActiveSpaceDidChangeNotification,NSWorkspaceDidHideApplicationNotification,NSWorkspaceDidUnhideApplicationNotification,NSWorkspaceDidLaunchApplicationNotification,NSWorkspaceDidTerminateApplicationNotification]){
                    id watched=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification *note){
                        (void)note;if(installed)panelBackground.applyAppearance(configuration);
                    }];
                    [observers addObject:@[NSWorkspace.sharedWorkspace.notificationCenter,watched]];++observing;
                }
            }
            adopt();layout();
        }
        if(!strcmp(command,"verify") || !strcmp(command,"set"))*response=status();
        else *response="ERROR: unknown status preview command.\n";
    };
    if(NSThread.isMainThread)action();else dispatch_sync(dispatch_get_main_queue(),action);
    return response->c_str();
}
#define MAK4_MENU_CONTROL_CALL mak4_menubar_status_call
#include "control-port.hpp"
