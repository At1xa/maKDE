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
#include "tray-geometry.hpp"
#include "remote-surface.hpp"
#include "status-view.h"
#include "status-views.h"
#include "popup-material.h"
#include "status-registration.h"
#include "status-lifecycle.h"
#include "status-model.h"
#include "status-contract.h"
#include "status-order.h"
#include "status-accessibility.h"
#include "status-transport.h"
#include "popup-anchor.hpp"
#include "popup-content.h"
#include "native-events.hpp"
#include "../panel/icon-highlight.hpp"
#ifndef MAK4_STATUS_CLASS
#define MAK4_STATUS_CLASS MAK4StatusView
#endif
#define MAK4_JOIN_INNER(a,b) a##b
#define MAK4_JOIN(a,b) MAK4_JOIN_INNER(a,b)
#define MAK4_TEXT_INNER(a) #a
#define MAK4_TEXT(a) MAK4_TEXT_INNER(a)
#define MAK4_STATUS_PANEL MAK4_JOIN(MAK4_STATUS_CLASS,_Panel)
#define MAK4_STATUS_ENTRY MAK4_JOIN(MAK4_STATUS_CLASS,_Entry)


// Press diagnostics for the status command: presses that reached a host, and for the last
// ones the view hit, whether the host was key and whether this app was active.
static unsigned long hostPresses;
static NSMutableArray<NSString *> *recentPresses;
// Bounded main-thread trace; correlate native delivery without installing another monitor
// or changing tracking. Placement is an observation, not proof that a press succeeded.
static NSMutableArray<NSString *> *recentEvents;
static void traceStatusEvent(NSString *event) {
    if(!recentEvents)recentEvents=[NSMutableArray new];
    [recentEvents addObject:event];
    if(recentEvents.count>24)[recentEvents removeObjectAtIndex:0];
}
namespace {void hostPointer(NSWindow *host,NSEvent *event);}
// AppKit makes the event it dispatches NSApp.currentEvent; tracking clients and owners'
// actions read it (Control Center judges a status press by its type and time, 0x10036a970).
static void setCurrentEvent(NSEvent *event) {
    SEL setter=sel_registerName("_setCurrentEvent:");
    Method method=class_getInstanceMethod(NSApplication.class,setter);
    if(method && !strcmp(method_getTypeEncoding(method),"v24@0:8@16"))
        ((void(*)(id,SEL,id))objc_msgSend)(NSApp,setter,event);
}
@interface NSWindow (MAK4HostedSource)
- (void)_setOcclusionStateIsVisible:(BOOL)visible;
@end
@interface MAK4_STATUS_PANEL : NSPanel
// A custom item's content view: the native window's -itemContentView (an ivar getter).
@property(nonatomic,weak) NSView *itemContent;
@property(nonatomic) NSTimeInterval lastPointerEvent;
@property(nonatomic,strong) id pressMonitor;
// The item's frame in the panel host's composition; empty outside the panel.
@property(nonatomic) NSRect composedFrame;
@property(nonatomic) BOOL hostedInput;
- (NSEvent *)retargetItemEvent:(NSEvent *)event;
@end
@implementation MAK4_STATUS_PANEL
- (void)_setOcclusionStateIsVisible:(BOOL)visible {
    [super _setOcclusionStateIsVisible:self.hostedInput?YES:visible];
}
- (NSRect)constrainFrameRect:(NSRect)frame toScreen:(NSScreen *)screen {(void)screen;return frame;}
// Owners anchor popups to the item through this conversion: Control Center places a
// module at CGRectInset(NSAccessibilityFrameInView(item view), -2 or -10, 0)
// (0x10034f438, UUID 222bb887), and NSAccessibilityFrameInView is
// [view.window convertRectToScreen:[view convertRect:rect toView:nil]] (AppKit 14.5).
// The source stays offscreen; the conversion answers where the item is drawn.
- (NSRect)convertRectToScreen:(NSRect)rect {
    if(NSIsEmptyRect(self.composedFrame))return [super convertRectToScreen:rect];
    return NSOffsetRect(rect,NSMinX(self.composedFrame),NSMinY(self.composedFrame));
}
// -[NSStatusBarWindow _retargetEventIfNeeded:] (AppKit, macOS 14.5): a mouse press, release or
// drag inside the window goes to the nearest point of the item content view, x in
// [minX, maxX-1] and y in [minY+1, maxY]. Apple runs it in sendEvent: on the press and, until the
// release, from an early local monitor for the window's own events. So a press anywhere
// on the panel slot reaches the item, as anywhere on Apple's bar slot does. Command-presses stay
// native: they start item dragging (watchDrags).
- (void)sendEvent:(NSEvent *)event {
    if(event.type==NSEventTypeMouseMoved || event.type==NSEventTypeMouseEntered || event.type==NSEventTypeMouseExited){
        self.lastPointerEvent=event.timestamp;hostPointer(self,event);
    }
    if(event.type==NSEventTypeLeftMouseDown || event.type==NSEventTypeLeftMouseUp){
        traceStatusEvent([NSString stringWithFormat:@"%@/w%ld/t%.3f/x%.1f/y%.1f/c%ld/pointerMs%.1f",
            event.type==NSEventTypeLeftMouseDown?@"down":@"up",(long)self.windowNumber,event.timestamp,
            event.locationInWindow.x,event.locationInWindow.y,(long)event.clickCount,
            self.lastPointerEvent?1000*(event.timestamp-self.lastPointerEvent):-1]);
    }
    if(event.type==NSEventTypeLeftMouseDown){
        ++hostPresses;
        NSView *hit=[self.contentView hitTest:[self.contentView.superview convertPoint:event.locationInWindow fromView:nil]];
        if(!recentPresses)recentPresses=[NSMutableArray new];
        [recentPresses addObject:[NSString stringWithFormat:@"%s/key%d/active%d/clicks%ld",hit?object_getClassName(hit):"none",self.keyWindow,NSApp.active,(long)event.clickCount]];
        if(recentPresses.count>6)[recentPresses removeObjectAtIndex:0];
    }
    NSEvent *original=event;
    event=[self retargetItemEvent:event];
    if(event!=original){
        // NSStatusBarWindow sendEvent: +128: tracking clients read currentEvent too.
        setCurrentEvent(event);
    }
    if(!self.pressMonitor && self.itemContent &&
       (event.type==NSEventTypeLeftMouseDown || event.type==NSEventTypeRightMouseDown)){
        // Native sendEvent: +268 uses placement 1, before events reach a view's
        // nextEventMatchingMask: tracking loop. Correcting only in sendEvent: is too late.
        BOOL right=event.type==NSEventTypeRightMouseDown;
        NSEventMask mask=right?(NSEventMaskRightMouseUp|NSEventMaskRightMouseDragged|NSEventMaskPressure):
            (NSEventMaskLeftMouseUp|NSEventMaskLeftMouseDragged|NSEventMaskPressure);
        __weak MAK4_STATUS_PANEL *weak=self;
        NSEvent *(^handler)(NSEvent *)=^NSEvent *(NSEvent *next){
            MAK4_STATUS_PANEL *panel=weak;
            if(!panel || next.window!=panel)return next;
            if(next.type==(right?NSEventTypeRightMouseUp:NSEventTypeLeftMouseUp)){
                [NSEvent removeMonitor:panel.pressMonitor];panel.pressMonitor=nil;
            }
            return [panel retargetItemEvent:next];
        };
        SEL selector=sel_registerName("addLocalMonitorForEventsMatchingMask:placement:handler:");
        Method method=class_getClassMethod(NSEvent.class,selector);
        if(method && !strcmp(method_getTypeEncoding(method),"@40@0:8Q16q24@?32"))
            self.pressMonitor=((id(*)(id,SEL,NSEventMask,NSInteger,id))objc_msgSend)(NSEvent.class,selector,mask,1,handler);
    }
    [super sendEvent:event];
}
- (void)close {
    if(self.pressMonitor){[NSEvent removeMonitor:self.pressMonitor];self.pressMonitor=nil;}
    [super close];
}
- (NSEvent *)retargetItemEvent:(NSEvent *)event {
    NSView *content=self.itemContent;
    switch(event.type){
        case NSEventTypeLeftMouseDown:case NSEventTypeLeftMouseUp:case NSEventTypeLeftMouseDragged:
        case NSEventTypeRightMouseDown:case NSEventTypeRightMouseUp:case NSEventTypeRightMouseDragged:{
            if(!content || content.window!=self || (event.modifierFlags & NSEventModifierFlagCommand))break;
            NSPoint point=event.locationInWindow;
            if(!NSPointInRect(point,[self.contentView convertRect:self.contentView.bounds toView:nil]))break;
            NSRect bounds=content.bounds;NSPoint local=[content convertPoint:point fromView:nil];
            local.x=std::max(NSMinX(bounds),std::min(local.x,NSMaxX(bounds)-1));
            local.y=std::max(NSMinY(bounds)+1,std::min(local.y,NSMaxY(bounds)));
            point=[content convertPoint:local toView:nil];
            event=[NSEvent mouseEventWithType:event.type location:point modifierFlags:event.modifierFlags
                timestamp:event.timestamp windowNumber:self.windowNumber context:nil eventNumber:event.eventNumber
                clickCount:event.clickCount pressure:event.pressure];
            break;
        }
        default:break;
    }
    return event;
}
@end

// Transparent container above the shared panel background. The native content view keeps its
// own height and is centred inside it.
@interface MAK4_STATUS_CLASS : NSView
@property(nonatomic,weak) NSButton *slotButton;
@end
@implementation MAK4_STATUS_CLASS
- (BOOL)isOpaque {return NO;}
- (NSView *)hitTest:(NSPoint)point {
    NSPoint local=[self convertPoint:point fromView:self.superview];
    // NSStatusBarContentView confines its hit test to the native bar height.
    // The replacement owns this full slot; route it straight to its native button.
    if(self.slotButton && !self.slotButton.hidden && NSPointInRect(local,self.bounds))return self.slotButton;
    // A custom item's root follows the original status window, which WindowServer clips to 0x0
    // without native menu-bar outputs (AppKit keeps a height == 0 constraint on it). Its content
    // still draws centred, but no hit test enters a 0-high root; the slot goes to the content,
    // at the point retargetItemEvent: already clamped into it.
    NSView *content=[self.window isKindOfClass:MAK4_STATUS_PANEL.class]?((MAK4_STATUS_PANEL *)self.window).itemContent:nil;
    if(!self.slotButton && content.window==self.window && content!=self && NSPointInRect(local,self.bounds))
        if(NSView *hit=[content hitTest:[content.superview convertPoint:point fromView:self.superview]])return hit;
    return [super hitTest:point];
}
@end

// Everything needed to put one native status window back exactly as it was.
@interface MAK4_STATUS_ENTRY : NSObject {
@public
    NSWindow *original;
    uint64_t identity;
    BOOL lifecycle;
    NSView *root, *placeholder;
    NSView *nativeParent;
    NSArray<NSLayoutConstraint *> *nativeConstraints;
    BOOL savedTranslates;
    NSButton *button; // nil for a custom view, which handles its own events
    // Weak: the app owns its item, and releasing it must still remove it while hosted.
    __weak NSStatusItem *item;
    Class buttonClass, proxy, cellClass, cellProxy;
    NSRect savedFrame,savedButtonFrame;
    NSAutoresizingMaskOptions savedMask;
    BOOL savedPosts;
    NSPanel *host;
    MAK4_STATUS_CLASS *container;
    NSMutableArray *observers;
    NSRect native; // WindowServer frame in Cocoa coordinates, empty when not on screen
    NSRect panelSlot;
    CGFloat popupEdge; // where the host's panel meets its popups (screen y); NaN without one
    CGFloat popupSpacing; // the popup's distance from the screen edges (popup_place)
    uint32_t context; // the host's published layer context, 0 until published
    CALayer *active;  // a native button's Icon.active copy
    BOOL hovered,open;
    BOOL nativeInput,slotVisible;
    BOOL raster,dirty,pixelBound,retired,panelDrawn;
    // A windowless plain button: root is its wrapper view, sized by AppKit's length constraint;
    // the runtime pins its height and draws Icon.active itself while pressed, open or hovered.
    NSLayoutConstraint *buttonHeight;
    NSAppearance *savedAppearance;
    BOOL highlighted;
    uint8_t pressedButton; // the press in flight: 0 none, 1 left, 2 right
    NSSize rendered; // the cell size of the last render
    NSSize cell; // the host's tray cell, zero until it sends one
    NSPoint drawnOrigin; // where the root's pixels lie in the cell
    IOSurfaceRef pixels;
    struct Mak4StatusCanvas canvas;
    CGFloat pixelScale,slotScale;
    unsigned long renders,publishes;
}
@end
@implementation MAK4_STATUS_ENTRY
- (void)dealloc {mak4_status_canvas_clear(&canvas);if(pixels)CFRelease(pixels);}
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
bool hostButtons=true; // bar.json windowlessButtons: plain status buttons drawn by the panel
// KDE panel placement (bar.json "integrated"): native content trees are hosted in
// packed into the panel's status area instead of following native slots. The panel
// host allocates owners: each announces "PID WIDTH" and receives
// "PID RIGHT Y HEIGHT VISIBLE" (Cocoa screen coordinates). Apple's Clock is not
// hosted; the panel draws KDE's Digital Clock.
bool panelMode;
NSString *publishedSurfaces;
mach_port_t pixelHost=MACH_PORT_NULL;
struct mak4_status_owner *pixelTransport;
bool pixelRetryPending=false;
unsigned long pixelRenders,pixelPublishes,pixelUnchanged,pixelFailures;
kern_return_t pixelLastResult=KERN_SUCCESS;
CGFloat panelRight=-1,panelY=0,panelHeight=0,announcedWidth=-1;
bool announcedTrayGrid=false;
bool panelVisible=false,panelOverview=false;
uint64_t panelSpace=0;
NSMutableArray *panelObservers;
NSMutableArray<NSDictionary *> *inertClocks;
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
unsigned long sourceContexts,trayPublishes; // panel layout work, flat across Space changes
unsigned long modulePlacements;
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

// Calls a private object getter only when its runtime encoding matches the verified one.
id getter(id object,const char *name){
    if(!object)return nil;
    SEL selector=sel_registerName(name);Method method=class_getInstanceMethod(object_getClass(object),selector);
    if(!method || strcmp(method_getTypeEncoding(method),"@16@0:8"))return nil;
    return ((id(*)(id,SEL))objc_msgSend)(object,selector);
}
// NSStatusItemReplicant::parentItem (0x18456f014) identifies the source.
bool replicaItem(id item){Class type=objc_getClass("NSStatusItemReplicant");return type && [item isKindOfClass:type];}
NSStatusItem *logicalItem(NSStatusItem *item){
    for(unsigned depth=0;item && replicaItem(item) && depth<8;++depth){
        id parent=getter(item,"parentItem");
        if(![parent isKindOfClass:NSStatusItem.class] || parent==item)return nil;
        item=parent;
    }
    return replicaItem(item)?nil:item;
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
uint64_t itemIdentity(MAK4_STATUS_ENTRY *entry){return entry->identity ?: (uint64_t)entry->original.windowNumber;}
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
    for(MAK4_STATUS_ENTRY *entry in entries)if(entry->button==button && button && (entry->raster || [button window]==entry->host))return entry;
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
// A raster root's popover anchor: the columns its pixels are drawn in, the cell's full
// height, so a popover meets the panel's edge as an applet popup does.
NSRect drawnSlot(MAK4_STATUS_ENTRY *entry){
    if(NSIsEmptyRect(entry->panelSlot))return entry->panelSlot;
    NSRect slot=entry->panelSlot;
    slot.origin.x+=entry->drawnOrigin.x;slot.size.width=NSWidth(entry->root.bounds);
    return slot;
}
// Converted items for status-views.m, which answers AppKit for their windowless views.
MAK4_STATUS_ENTRY *rasterOwner(NSView *view){
    if(!installed)return nil;
    for(;view;view=view.superview)if(objc_getAssociatedObject(view,sel_registerName("mak4WindowlessTray")))
        for(MAK4_STATUS_ENTRY *entry in entries)if(entry->raster && entry->root==view)return entry;
    return nil;
}
unsigned long displayRequests,rasterMarks;
NSView *rasterRoot(NSView *view,NSRect *slot){
    ++displayRequests;
    MAK4_STATUS_ENTRY *entry=rasterOwner(view);
    if(entry && slot)*slot=drawnSlot(entry);
    return entry?entry->root:nil;
}
void rasterMark(NSView *root){
    if(MAK4_STATUS_ENTRY *entry=rasterOwner(root)){entry->dirty=YES;++rasterMarks;scheduleLayout();}
}
const struct StatusViewCalls rasterCalls={rasterRoot,rasterMark};
// A view naming a system applet (mak4TrayApplet) is drawn by the panel when the host says
// so: from the panel's own state, or from the icon and label the view reports. The view is
// told (icons.cpp), and the runtime renders nothing for it.
// A plain button, whose class is AppKit's, names its applet as an associated object instead.
NSString *viewString(NSView *root,const char *name){
    SEL selector=sel_registerName(name);
    id value=[root respondsToSelector:selector]?((id(*)(id,SEL))objc_msgSend)(root,selector):objc_getAssociatedObject(root,selector);
    return [value isKindOfClass:NSString.class]?value:nil;
}
void setPanelDrawn(MAK4_STATUS_ENTRY *entry,BOOL drawn){
    if(entry->panelDrawn==drawn)return;
    entry->panelDrawn=drawn;
    // The last published frame is kept only to compare the next one against.
    if(drawn && entry->pixels){CFRelease(entry->pixels);entry->pixels=nullptr;}
    SEL selector=sel_registerName("mak4PanelDraws:");
    if([entry->root respondsToSelector:selector])((void(*)(id,SEL,BOOL))objc_msgSend)(entry->root,selector,drawn);
    if(!drawn){entry->dirty=YES;scheduleLayout();}
}
void setSlot(MAK4_STATUS_ENTRY *entry,NSRect frame){
    if(NSIsEmptyRect(frame))return;
    entry->panelSlot=frame;
    if(entry->lifecycle)mak4_status_lifecycle_place(entry->item,frame);
    if([entry->host isKindOfClass:MAK4_STATUS_PANEL.class])((MAK4_STATUS_PANEL *)entry->host).composedFrame=frame;
    if(entry->raster)mak4_status_views_slot(entry->root,drawnSlot(entry));
}
// StatusNotifierItem.qml binds Icon.active to the pointer; the Global Menu keeps its open
// title active too. A native status button gets that Kirigami highlight as a copy drawn
// above it, instead of AppKit's selection box. The app's button is left unchanged.
bool ownTray(MAK4_STATUS_ENTRY *entry){return flag(getter(entry->item,"view"),"mak4OwnTrayView").value_or(false);}
void setActive(MAK4_STATUS_ENTRY *entry,bool active){
    // A windowless button has no host to hold a copy layer: its next render carries Icon.active.
    if(entry->raster){
        if(entry->button && entry->highlighted!=active){entry->highlighted=active;entry->dirty=YES;scheduleLayout();}
        return;
    }
    // Owned tray views draw Icon.active themselves (icons.cpp).
    NSView *button=entry->button ?: entry->root,*container=entry->container;
    if(!button || !container || button==container || ownTray(entry))return;
    if(!active){entry->active.hidden=YES;return;}
    NSRect bounds=button.bounds;
    NSBitmapImageRep *rep=[button bitmapImageRepForCachingDisplayInRect:bounds];
    if(!rep)return;
    [button cacheDisplayInRect:bounds toBitmapImageRep:rep];
    size_t width=rep.pixelsWide,height=rep.pixelsHigh;
    CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
    CGContextRef context=CGBitmapContextCreate(nullptr,width,height,8,width*4,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);if(!context)return;
    CGContextDrawImage(context,CGRectMake(0,0,width,height),rep.CGImage);
    kirigamiIcon::highlight((uint8_t *)CGBitmapContextGetData(context),width*height);
    CGImageRef image=CGBitmapContextCreateImage(context);CGContextRelease(context);
    if(!image)return;
    container.wantsLayer=YES;
    if(!entry->active){entry->active=[CALayer layer];entry->active.zPosition=1;}
    if(entry->active.superlayer!=container.layer)[container.layer addSublayer:entry->active];
    [CATransaction begin];[CATransaction setDisableActions:YES];
    entry->active.frame=[button convertRect:bounds toView:container];
    entry->active.contents=(__bridge_transfer id)image;
    entry->active.contentsScale=width/std::max(1.0,(double)NSWidth(bounds));
    entry->active.hidden=NO;
    [CATransaction commit];
}
void hostPointer(NSWindow *host,NSEvent *event){
    for(MAK4_STATUS_ENTRY *entry in entries)if(entry->host==host){
        BOOL inside=NSPointInRect(event.locationInWindow,[entry->container convertRect:entry->container.bounds toView:nil]);
        if(inside==entry->hovered)return;
        entry->hovered=inside;
        // Owned Oxygen views draw Icon.active from their tracking area; an offscreen source
        // never contains the real pointer, so the forwarded pointer drives it.
        if(ownTray(entry)){
            NSView *own=getter(entry->item,"view");
            if(inside)[own mouseEntered:event];else [own mouseExited:event];
        }else if(!entry->open)setActive(entry,inside);
        return;
    }
}
// Like the Global Menu's own titles: a press anywhere on the panel while an item's menu
// tracks closes it at once instead of through AppKit's outside-press fade. The host
// forwards the press, which opens the pressed item after this loop unwinds.
bool panelPress(NSPoint point){
    for(NSScreen *screen in NSScreen.screens)if(NSPointInRect(point,screen.frame))
        return point.y>=NSMaxY(screen.frame)-panelHeight-2*kdePanel::floatingGap-1;
    return false;
}
bool trayDown(id,NSEvent *event){
    if(!tracking.depth || !panelMode || tracking.popups.empty())return false;
    NSPoint point;
    if(event.window)point=[event.window convertPointToScreen:event.locationInWindow];
    else if(event.CGEvent){CGPoint global=CGEventGetLocation(event.CGEvent);point=NSMakePoint(global.x,NSMaxY(NSScreen.screens.firstObject.frame)-global.y);}
    else point=NSEvent.mouseLocation;
    if(!panelPress(point))return false;
    nativeMenuEvents::cancelPresentation(tracking.popups.front().menu);
    return true;
}
bool trayPassive(id,NSEvent *){return false;}
bool slotShown(MAK4_STATUS_ENTRY *entry){return entry->raster?entry->slotVisible:entry->host.visible;}
NSScreen *slotScreen(MAK4_STATUS_ENTRY *entry){
    for(NSScreen *screen in NSScreen.screens)if(NSIntersectsRect(screen.frame,entry->panelSlot))return screen;
    return entry->host.screen ?: NSScreen.mainScreen;
}
// Presents the item's real menu (or the one it pops up itself) from the rehosted item, in
// screen coordinates; a raster item has no window and presents from its panel slot.
bool present(MAK4_STATUS_ENTRY *entry,NSMenu *popped=nil){
    NSMenu *menu=popped ?: entry->item.menu;
    NSButton *button=entry->button;NSWindow *host=entry->host;
    if(!menu || !(host || entry->raster))return false;
    popupAnchor::prepare(menu);
    NSView *source=button ?: entry->root;
    NSRect rect=host?[host convertRectToScreen:[source convertRect:source.bounds toView:nil]]:entry->panelSlot;
    NSRect bar=panelMode?entry->panelSlot:host.frame,screen=slotScreen(entry).frame;
    bool topPanel=NSMidY(bar)>=NSMidY(screen);
    NSPoint anchor=popupAnchor::menuLocation(menu,NSMinX(rect),topPanel?NSMinY(bar):NSMaxY(bar),topPanel);
    if(panelMode && !std::isnan(entry->popupEdge))anchor=popupAnchor::menuLocation(menu,NSMinX(rect),entry->popupEdge,topPanel);
    traceStatusEvent([NSString stringWithFormat:@"present/%@/edge%g/pad%g/at%g/h%g/popped%d",entry->item.autosaveName,entry->popupEdge,popupAnchor::menuTopPadding(menu),anchor.y,menu.size.height,popped!=nil]);
    ++presents;++tracking.depth;tracking.popups.push_back({entry,menu});
    entry->open=YES;setActive(entry,YES);
    bool hooked=tracking.depth==1 && panelMode && nativeMenuEvents::install(trayPassive,trayPassive,nullptr,nullptr,trayDown);
    @try {[menu popUpMenuPositioningItem:nil atLocation:anchor inView:nil];}
    @finally {
        if(hooked)nativeMenuEvents::remove();
        entry->open=NO;
        entry->hovered=NSPointInRect(NSEvent.mouseLocation,entry->panelSlot);
        setActive(entry,entry->hovered);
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
void setActive(MAK4_STATUS_ENTRY *entry,bool active);
// AppKit highlights a status button while the item's own menu tracks
// (popUpStatusItemMenu: and the menu property: highlighted=1, state=1). On the panel
// that is Icon.active, as on Plasma's tray items, never AppKit's selection.
void proxyHighlight(id self,SEL selector,BOOL flag){
    MAK4_STATUS_ENTRY *entry=panelMode?hosted(self):nil;
    if(entry){entry->open=flag;setActive(entry,flag || entry->hovered);flag=NO;}
    ((void(*)(id,SEL,BOOL))class_getMethodImplementation(base(self),selector))(self,selector,flag);
}
void proxySetFrame(id self,SEL selector,NSRect frame){
    if(panelMode)if(MAK4_STATUS_ENTRY *entry=hosted(self);entry && !entry->raster)frame=entry->container.bounds;
    ((void(*)(id,SEL,NSRect))class_getMethodImplementation(base(self),selector))(self,selector,frame);
}
void proxySetFrameSize(id self,SEL selector,NSSize size){
    if(panelMode)if(MAK4_STATUS_ENTRY *entry=hosted(self);entry && !entry->raster)size=entry->container.bounds.size;
    ((void(*)(id,SEL,NSSize))class_getMethodImplementation(base(self),selector))(self,selector,size);
}
void proxySetFrameOrigin(id self,SEL selector,NSPoint point){
    if(panelMode)if(MAK4_STATUS_ENTRY *entry=hosted(self);entry && !entry->raster)point=NSZeroPoint;
    ((void(*)(id,SEL,NSPoint))class_getMethodImplementation(base(self),selector))(self,selector,point);
}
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
        class_addMethod(proxy,@selector(setFrame:),(IMP)proxySetFrame,method_getTypeEncoding(class_getInstanceMethod(NSView.class,@selector(setFrame:))));
        class_addMethod(proxy,@selector(setFrameSize:),(IMP)proxySetFrameSize,method_getTypeEncoding(class_getInstanceMethod(NSView.class,@selector(setFrameSize:))));
        class_addMethod(proxy,@selector(setFrameOrigin:),(IMP)proxySetFrameOrigin,method_getTypeEncoding(class_getInstanceMethod(NSView.class,@selector(setFrameOrigin:))));
        class_addMethod(proxy,@selector(class),(IMP)proxyClass,"#16@0:8");
        for(SEL selector:{@selector(highlight:),@selector(setHighlighted:)})
            class_addMethod(proxy,selector,(IMP)proxyHighlight,"v20@0:8B16");
        objc_registerClassPair(proxy);
    }
    if(class_getSuperclass(proxy)!=type)return nil;
    [proxies addObject:proxy];
    return proxy;
}
// NSControl mouseDown: highlights the cell (-[NSButtonCell highlight:withFrame:inView:]) and the
// item's menu runs inside that tracking, so the cell drew AppKit's selection the whole time.
// On the panel the request becomes Icon.active (setActive); the cell itself stays plain.
// Legacy custom views draw their own selection through this call; on the panel it is
// Icon.active instead, as for buttons.
struct {Method method=nullptr;IMP original=nullptr;bool hooked=false;} backgroundHook;
void itemBackground(NSStatusItem *self,SEL selector,NSRect rect,BOOL highlight){
    if(installed && panelMode)for(MAK4_STATUS_ENTRY *entry in entries)if(entry->item==self){
        if(entry->open!=highlight){entry->open=highlight;setActive(entry,highlight || entry->hovered);}
        highlight=NO;break;
    }
    ((void(*)(id,SEL,NSRect,BOOL))backgroundHook.original)(self,selector,rect,highlight);
}
void hookBackgrounds(){
    if(backgroundHook.hooked)return;
    Method method=class_getInstanceMethod(NSStatusItem.class,@selector(drawStatusBarBackgroundInRect:withHighlight:));
    if(!method || strcmp(method_getTypeEncoding(method),"v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48"))return;
    backgroundHook={method,method_getImplementation(method),true};
    method_setImplementation(method,(IMP)itemBackground);
}
void unhookBackgrounds(){
    if(!backgroundHook.hooked || method_getImplementation(backgroundHook.method)!=(IMP)itemBackground)return;
    method_setImplementation(backgroundHook.method,backgroundHook.original);backgroundHook.hooked=false;
}
Class cellBase(id cell){
    Class type=object_getClass(cell);
    return [proxies containsObject:type]?class_getSuperclass(type):type;
}
Class proxyCellClass(id self,SEL){return cellBase(self);}
void proxyCellHighlight(id self,SEL selector,BOOL flag,NSRect frame,NSView *view){
    MAK4_STATUS_ENTRY *entry=panelMode?hosted(view):nil;
    if(entry){entry->open=flag;setActive(entry,flag || entry->hovered);flag=NO;}
    ((void(*)(id,SEL,BOOL,NSRect,NSView *))class_getMethodImplementation(cellBase(self),selector))(self,selector,flag,frame,view);
}
Class cellProxyFor(Class type){
    Method native=class_getInstanceMethod(type,@selector(highlight:withFrame:inView:));
    if(!native)return nil;
    std::string name=std::string(MAK4_TEXT(MAK4_STATUS_CLASS))+"_"+class_getName(type);
    Class proxy=objc_getClass(name.c_str());
    if(!proxy){
        proxy=objc_allocateClassPair(type,name.c_str(),0);
        if(!proxy)return nil;
        class_addMethod(proxy,@selector(highlight:withFrame:inView:),(IMP)proxyCellHighlight,method_getTypeEncoding(native));
        class_addMethod(proxy,@selector(class),(IMP)proxyCellClass,"#16@0:8");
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
const char replacedKey=0; // a module placed again once its content is laid out
// The frame Control Center places a module from (NSAccessibilityFrameInView of the item
// view): the source window's, or for a windowless raster item the root's own bounds.
NSRect placementFrame(MAK4_STATUS_ENTRY *entry){return entry->raster?entry->root.bounds:entry->host.frame;}
NSPoint boundModule(NSWindow *window,NSPoint point,bool fresh){
    // Switching items re-places the open module before the new one; the press
    // belongs to the new window. Control Center creates a window per module, so only a
    // window placed for the first time takes the press; the old one, hidden while it is
    // dismissed, keeps its item.
    MAK4_STATUS_ENTRY *known=pressedEntry && fresh?nil:[modules objectForKey:window];
    MAK4_STATUS_ENTRY *remote=known ?: pressedEntry;
    NSRect native=remote?placementFrame(remote):NSZeroRect;
    if(panelMode && remote && point.y>=NSMinY(native)-8 && point.y<=NSMaxY(native)){
        point.x+=remote->panelSlot.origin.x-native.origin.x;
        point.y+=remote->panelSlot.origin.y-native.origin.y;
    }
    // The coordinator places the popup's top at the item's window; anything else is not ours.
    auto anchored=[&](MAK4_STATUS_ENTRY *entry){
        if(!entry || !(entry->raster || entry->host))return false;
        NSRect frame=panelMode?entry->panelSlot:placementFrame(entry);
        return slotShown(entry) && [entries containsObject:entry] && point.y>=NSMinY(frame)-8 && point.y<=NSMaxY(frame);
    };
    MAK4_STATUS_ENTRY *entry=known?nil:pressedEntry;
    if(anchored(entry)){
        pressedEntry=nil;[modules setObject:entry forKey:window];
        // The icon runtime follows the actual module window, including dismissal
        // outside the item. No click-only toggle that can drift out of sync.
        [NSNotificationCenter.defaultCenter postNotificationName:@"org.mak4.tray.popup-window" object:window userInfo:@{@"expander":@([entry->item.autosaveName isEqual:@"BentoBox"])}];
    }
    else {entry=known;if(!anchored(entry))return point;}
    NSWindow *host=entry->host;
    NSRect source=panelMode?entry->panelSlot:[host convertRectToScreen:[entry->root convertRect:entry->root.bounds toView:nil]];
    [moduleAnchors setObject:[NSValue valueWithPoint:NSMakePoint(point.y,NSMinY(source))] forKey:window];
    NSRect screen=slotScreen(entry).frame;
    // Placed as every panel popup (popup_place). The window is transparent around its
    // content: the content views that do not fill it, unless still outside it mid-layout.
    if(panelMode){
        int laidOut;
        struct PopupMargin margin=mak4_popup_content(window,&laidOut);
        bool topPanel=NSMidY(entry->panelSlot)>=NSMidY(screen);
        CGFloat edge=!std::isnan(entry->popupEdge)?entry->popupEdge:topPanel?NSMinY(entry->panelSlot):NSMaxY(entry->panelSlot);
        NSPoint requested=point;
        point=popup_place(entry->panelSlot,edge,screen,window.frame.size,margin,entry->popupSpacing);
        if(!NSEqualPoints(point,requested))++bounded;
        traceStatusEvent([NSString stringWithFormat:@"place/edge%g/margin%g,%g/%g,%g->%g,%g",edge,margin.left,margin.top,requested.x,requested.y,point.x,point.y]);
        // SwiftUI lays the content out after the first placement; place once more then.
        if(!laidOut && !objc_getAssociatedObject(window,&replacedKey)){
            objc_setAssociatedObject(window,&replacedKey,@YES,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            __weak NSWindow *later=window;
            dispatch_async(dispatch_get_main_queue(),^{
                if(NSWindow *module=later;module.visible)[module setFrameTopLeftPoint:NSMakePoint(NSMinX(module.frame),NSMaxY(module.frame))];
            });
        }
        return point;
    }
    CGFloat height=NSHeight(window.frame),width=NSWidth(window.frame);
    NSPoint requested=point;
    // Native module frames include shadows: the combined panel normally overhangs
    // the display by ten points. Keep that margin, but not an off-screen module.
    if(width<=NSWidth(screen)+20)
        point.x=std::max(NSMinX(screen)-10,std::min(point.x,NSMaxX(screen)+10-width));
    // Below the screen: above the host when the whole popup fits there, else clamped inside.
    NSRect slot=panelMode?entry->panelSlot:host.frame;
    if(point.y-height<NSMinY(screen) && NSMaxY(slot)+height<=NSMaxY(screen))point.y=NSMaxY(slot)+height;
    else point.y=std::min(NSMaxY(screen),std::max(point.y,NSMinY(screen)+height));
    if(!NSEqualPoints(point,requested))++bounded;
    return point;
}
void moduleSetTopLeft(NSWindow *self,SEL selector,NSPoint point){
    // Read before calling out, so a restore during the call cannot change what this call runs.
    IMP next=moduleHook.original ?: class_getMethodImplementation(class_getSuperclass(moduleHook.type),selector);
    ++modulePlacements;
    traceStatusEvent([NSString stringWithFormat:@"place/w%ld/t%.3f/press%lu/at%g,%g",(long)self.windowNumber,
        NSProcessInfo.processInfo.systemUptime,hostPresses,point.x,point.y]);
    // The first placement after a press is that item's module, wherever it is placed.
    bool fresh=installed && modules && ![modules objectForKey:self];
    if(fresh && pressedEntry)[modules setObject:pressedEntry forKey:self];
    if(installed && modules)point=boundModule(self,point,fresh);
    ((void(*)(id,SEL,NSPoint))next)(self,selector,point);
}
// Global monitors see only other processes' events. Natively a press on an owner's status
// item is an event of its own window; hosted, the press lands in the panel host first.
// Control Center's module monitor (0x10015c75c, mask 0x200000a, UUID 222bb887) dismisses
// the open module on any press whose window is not the module, so a press on another of
// its items closed the module before the forwarded press reached that item. Presses on
// this process's hosted items stay local, as they are natively; the item handles them.
struct {Method method=nullptr;IMP original=nullptr;bool hooked=false;} monitorHook;
const char *const monitorEncoding="@32@0:8Q16@?24";
bool ownsGlobalPress(NSEvent *event){
    if(!installed || !panelMode)return false;
    if(event.type!=NSEventTypeLeftMouseDown && event.type!=NSEventTypeRightMouseDown && event.type!=NSEventTypeOtherMouseDown)return false;
    NSPoint point=event.window?[event.window convertPointToScreen:event.locationInWindow]:event.locationInWindow;
    NSScreen *screen=nil;
    for(NSScreen *candidate in NSScreen.screens)if(NSPointInRect(point,candidate.frame)){screen=candidate;break;}
    // The panel holds the top edge; nothing below it can be an item.
    if(!screen || point.y<NSMaxY(screen.frame)-panelHeight-2*kdePanel::floatingGap-1)return false;
    for(MAK4_STATUS_ENTRY *entry in entries)if(NSPointInRect(point,entry->panelSlot) &&
        (entry->raster?entry->slotVisible:entry->host.visible && !entry->host.ignoresMouseEvents))return true;
    return false;
}
id addGlobalMonitor(id self,SEL selector,NSEventMask mask,id handler){
    IMP next=monitorHook.original;
    void (^original)(NSEvent *)=[handler copy];
    void (^wrapped)(NSEvent *)=nil;
    if(original)wrapped=^(NSEvent *event){if(!ownsGlobalPress(event))original(event);};
    return ((id(*)(id,SEL,NSEventMask,id))next)(self,selector,mask,wrapped);
}
// -[NSStatusItem popUpStatusItemMenu:] anchors the menu to the item's original status window,
// which WindowServer clips to 0x0 at the display's edge without native menu-bar outputs. A
// hosted item's own menu opens from its panel slot instead, as its menu property does.
struct {Method method=nullptr;IMP original=nullptr;bool hooked=false;} popUpHook;
void popUpStatusItemMenu(id self,SEL selector,NSMenu *menu){
    if(installed && panelMode && menu)for(MAK4_STATUS_ENTRY *entry in entries)
        if(entry->item==self && slotShown(entry) && present(entry,menu))return;
    ((void(*)(id,SEL,NSMenu *))popUpHook.original)(self,selector,menu);
}
void hookPopUps(){
    if(popUpHook.hooked)return;
    Method method=class_getInstanceMethod(NSStatusItem.class,@selector(popUpStatusItemMenu:));
    if(!method || strcmp(method_getTypeEncoding(method),"v24@0:8@16"))return;
    popUpHook.method=method;popUpHook.original=method_getImplementation(method);
    method_setImplementation(method,(IMP)popUpStatusItemMenu);popUpHook.hooked=true;
}
void unhookPopUps(){
    if(!popUpHook.hooked || method_getImplementation(popUpHook.method)!=(IMP)popUpStatusItemMenu)return;
    method_setImplementation(popUpHook.method,popUpHook.original);popUpHook.hooked=false;
}
void hookMonitors(){
    if(monitorHook.hooked)return;
    Method method=class_getClassMethod(NSEvent.class,@selector(addGlobalMonitorForEventsMatchingMask:handler:));
    if(!method || strcmp(method_getTypeEncoding(method),monitorEncoding))return;
    monitorHook.method=method;monitorHook.original=method_getImplementation(method);
    method_setImplementation(method,(IMP)addGlobalMonitor);monitorHook.hooked=true;
}
// Monitors added meanwhile keep their wrapper; it passes every event once this build is off.
void unhookMonitors(){
    if(!monitorHook.hooked || method_getImplementation(monitorHook.method)!=(IMP)addGlobalMonitor)return;
    method_setImplementation(monitorHook.method,monitorHook.original);monitorHook.hooked=false;
}
// With Apple's bar a module takes key focus and the front window resigns key. On the panel
// modules behave like the Global Menu's popups and leave the front window focused: the
// module window does not become key. Control Center dismisses a module when it resigns
// key (0x10015c714) and on outside presses (0x10015c75c); a module that is never key is
// still dismissed by the second, and switches through its presenter (0x10036a500).
struct {Class type=Nil;IMP original=nullptr;bool added=false,hooked=false;} moduleKeyHook;
BOOL moduleCanBecomeKey(NSWindow *self,SEL selector){
    if(installed && panelMode)return NO;
    IMP next=moduleKeyHook.original ?: class_getMethodImplementation(class_getSuperclass(moduleKeyHook.type),selector);
    return ((BOOL(*)(id,SEL))next)(self,selector);
}
void hookModuleKey(Class type){
    if(moduleKeyHook.hooked || !type)return;
    SEL selector=@selector(canBecomeKeyWindow);
    Method own=class_getInstanceMethod(type,selector),inherited=class_getInstanceMethod(class_getSuperclass(type),selector);
    if(!own || strcmp(method_getTypeEncoding(own),"B16@0:8"))return;
    moduleKeyHook.type=type;
    if(own==inherited){if(!class_addMethod(type,selector,(IMP)moduleCanBecomeKey,"B16@0:8"))return;moduleKeyHook.added=true;}
    else moduleKeyHook.original=method_setImplementation(own,(IMP)moduleCanBecomeKey);
    moduleKeyHook.hooked=true;
}
void unhookModuleKey(){
    if(!moduleKeyHook.hooked || moduleKeyHook.added)return; // an added method stays and forwards when off
    Method method=class_getInstanceMethod(moduleKeyHook.type,@selector(canBecomeKeyWindow));
    if(method_getImplementation(method)!=(IMP)moduleCanBecomeKey)return;
    method_setImplementation(method,moduleKeyHook.original);moduleKeyHook.hooked=false;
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
    NSMutableArray *identities=[NSMutableArray new];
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
            NSStatusItem *logical=logicalItem(item);
            [identities addObject:@{@"window":@(window.windowNumber),@"class":NSStringFromClass(object_getClass(item)),
                @"replica":@(replicaItem(item)),@"logicalName":logical.autosaveName ?: @""}];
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
    NSUInteger identityCount=identities.count;
    NSMutableDictionary *report=[@{@"windows":windows,@"logicalItems":identities,@"omittedWindows":@0,@"omittedLogicalItems":@0} mutableCopy];
    NSData *json;
    // The native injector reply is 4 KiB. Keep JSON complete rather than letting the
    // transport truncate it, and make any omitted windows explicit.
    do {
        report[@"omittedWindows"]=@(total-windows.count);
        report[@"omittedLogicalItems"]=@(identityCount-identities.count);
        json=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingSortedKeys error:nil];
        if(json.length<=3800)break;
        if(windows.count)[windows removeLastObject];
        else if(identities.count)[identities removeLastObject];else break;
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
void watchClose(MAK4_STATUS_ENTRY *entry,NSWindow *window){
    __weak MAK4_STATUS_ENTRY *weak=entry;
    watch(entry,NSWindowWillCloseNotification,window,^{if(MAK4_STATUS_ENTRY *strong=weak){
        mak4_status_registration_closed(window,strong->item);
        unhost(strong);[window orderOut:nil];
    }});
}
void lifecycleAdded(id value){
    MAK4_STATUS_ENTRY *entry=value;[entries addObject:entry];
    watch(entry,NSViewFrameDidChangeNotification,entry->root,^{if(!laying)scheduleLayout();});
}
void lifecycleRemoved(id value){unhost(value);}
const struct Mak4StatusLifecycleCalls lifecycleCalls={proxyFor,cellProxyFor,lifecycleAdded,lifecycleRemoved};
// Owners without either transport retain hosted sources.
bool restrictedOwner(){
    return !mak4_status_transport_available(pixelTransport,remoteSurface::ownPort().UTF8String,
        remoteSurface::channel(@"org.mak4.panel.status-pixels").UTF8String);
}
// A plain button, drawn by the panel with no window. The root is its wrapper, the view AppKit
// sizes to the item's length (verified own-process, AppKit 14.5); detached, it keeps following
// length and content changes. Its weak 22 pt height gets a required twin, so layout cannot
// stretch it, and the bar's appearance stays on it, so template images tint as natively.
void hostButton(MAK4_STATUS_ENTRY *entry,NSWindow *window,NSStatusItem *item,NSButton *button,Class proxy){
    NSView *root=button.superview;
    entry->original=window;entry->root=root;entry->button=button;entry->item=item;
    entry->buttonClass=object_getClass(button);entry->proxy=proxy;
    entry->savedFrame=root.frame;entry->savedButtonFrame=button.frame;entry->savedMask=root.autoresizingMask;
    entry->savedPosts=root.postsFrameChangedNotifications;entry->savedTranslates=root.translatesAutoresizingMaskIntoConstraints;
    entry->savedAppearance=root.appearance;
    entry->observers=[NSMutableArray new];entry->native=NSZeroRect;
    entry->raster=YES;entry->dirty=YES;entry->nativeParent=root.superview;
    NSMutableArray *constraints=[NSMutableArray new];
    for(NSView *ancestor=root.superview;ancestor;ancestor=ancestor.superview)
        for(NSLayoutConstraint *constraint in ancestor.constraints)
            if(constraint.firstItem==root || constraint.secondItem==root)[constraints addObject:constraint];
    entry->nativeConstraints=constraints;
    NSAppearance *appearance=root.effectiveAppearance;
    [NSLayoutConstraint deactivateConstraints:constraints];
    [root removeFromSuperview];
    root.appearance=appearance;
    entry->buttonHeight=[root.heightAnchor constraintEqualToConstant:NSHeight(entry->savedFrame)>0?NSHeight(entry->savedFrame):22];
    entry->buttonHeight.active=YES;
    root.postsFrameChangedNotifications=YES;
    object_setClass(button,proxy);
    id cell=button.cell;entry->cellClass=cell?object_getClass(cell):Nil;
    entry->cellProxy=cell?cellProxyFor(entry->cellClass):Nil;
    if(entry->cellProxy)object_setClass(cell,entry->cellProxy);
    objc_setAssociatedObject(root,sel_registerName("mak4WindowlessTray"),@YES,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [entries addObject:entry];
    entry->retired=mak4_status_registration_retire(item);
    watch(entry,NSViewFrameDidChangeNotification,root,^{if(!laying)scheduleLayout();});
    watchClose(entry,window);
    for(NSString *name in @[NSWindowDidMoveNotification,NSWindowDidResizeNotification,NSWindowDidChangeScreenNotification])
        watch(entry,name,window,^{scheduleLayout();});
}
void host(NSWindow *window){
    if(mak4_status_model_context((__bridge void *)window))return;
    NSButton *button=nil;NSStatusItem *item=nativeItem(window,&button,true);
    Class proxy=item?proxyFor(object_getClass(button)):nil;
    if(!item && hostCustom)item=customItem(window);
    if(!proxy && (button || !item)){++skipped;return;}
    // The panel draws its own clock. Apple's stays inert, including its per-Space
    // replicas, and leaves WindowServer's status bar: match the logical (parent) item,
    // not only the autosave name of the first window seen.
    NSStatusItem *logical=logicalItem(item);
    bool clock=[logical.autosaveName isEqual:@"Clock"];
    for(NSDictionary *saved in inertClocks)if(logical && logicalItem(getter(saved[@"window"],"statusItem"))==logical)clock=true;
    if(panelMode && clock){
        if(!inertClocks)inertClocks=[NSMutableArray new];
        bool saved=false,retired=false;
        for(NSDictionary *clock in inertClocks){
            if(clock[@"window"]==window)saved=true;
            if(clock[@"item"]==logical)retired=true;
        }
        if(!saved){
            NSMutableDictionary *record=[@{@"window":window,@"root":window.contentView,@"ignore":@(window.ignoresMouseEvents),@"ax":@(window.contentView.accessibilityHidden)} mutableCopy];
            if(!retired && logical && mak4_status_registration_retire(logical)){record[@"item"]=logical;mak4_status_lifecycle_inert(logical);}
            [inertClocks addObject:record];
        }
        window.ignoresMouseEvents=YES;window.contentView.accessibilityHidden=YES;
        ++skipped;return;
    }
    // Replicas have distinct identities and often empty autosave names. They
    // must not contribute a second applet width or reintroduce a clock copy.
    if(replicaItem(item)){++skipped;return;}
    // A closed native window can remain retained and visible after its root is
    // restored. Remember the removed item weakly across runtime builds; a new
    // item reusing the window is eligible normally.
    NSHashTable *closed=objc_getAssociatedObject(window,closedKey());
    if([closed containsObject:item])return;
    MAK4_STATUS_ENTRY *entry=[MAK4_STATUS_ENTRY new];entry->popupEdge=NAN;
    NSView *owned=getter(item,"view");
    NSView *wrapper=button.superview;
    if(panelMode && hostButtons && button && proxy && !owned && mak4_status_views_hooked() && !restrictedOwner() && wrapper.superview &&
       wrapper.subviews.count==1 && wrapper.subviews.firstObject==button){
        if(mak4_status_lifecycle_retire(item))return;
        hostButton(entry,window,item,button,proxy);
        return;
    }
    bool own=panelMode && flag(owned,"mak4OwnTrayView").value_or(false);
    bool windowed=panelMode && owned && mak4_status_requires_window(owned);
    // The panel draws owned views that declare it and third-party custom views.
    bool candidate=own?flag(owned,"mak4WindowlessTrayView").value_or(false):panelMode && hostCustom && !button && owned;
    bool rasterize=candidate && mak4_status_views_hooked() && !restrictedOwner();
    if(rasterize && mak4_status_lifecycle_retire(item))return;
    rasterize &= !windowed;
    NSView *root=own || rasterize || windowed?owned:window.contentView;
    entry->original=window;entry->root=root;entry->button=button;entry->item=item;
    entry->buttonClass=button?object_getClass(button):Nil;entry->proxy=proxy;
    entry->savedFrame=root.frame;entry->savedButtonFrame=button.frame;entry->savedMask=root.autoresizingMask;entry->savedPosts=root.postsFrameChangedNotifications;
    entry->savedTranslates=root.translatesAutoresizingMaskIntoConstraints;
    entry->observers=[NSMutableArray new];entry->native=NSZeroRect;
    bool windowless=rasterize;
    if(windowless){
        entry->raster=YES;entry->dirty=YES;entry->button=nil;
        entry->nativeParent=root.superview;
        NSMutableArray *constraints=[NSMutableArray new];
        for(NSView *ancestor=root;ancestor;ancestor=ancestor.superview)
            for(NSLayoutConstraint *constraint in ancestor.constraints)
                if(constraint.firstItem==root || constraint.secondItem==root)[constraints addObject:constraint];
        entry->nativeConstraints=constraints;
        [NSLayoutConstraint deactivateConstraints:constraints];
        [root removeFromSuperview];root.translatesAutoresizingMaskIntoConstraints=YES;
        root.postsFrameChangedNotifications=YES;
        objc_setAssociatedObject(root,sel_registerName("mak4WindowlessTray"),@YES,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [entries addObject:entry];
        // Drawn by the panel, the item leaves WindowServer's system status bar.
        entry->retired=mak4_status_registration_retire(item);
        watch(entry,NSViewFrameDidChangeNotification,root,^{if(!laying)scheduleLayout();});
        watchClose(entry,window);
        for(NSString *name in @[NSWindowDidMoveNotification,NSWindowDidResizeNotification,NSWindowDidChangeScreenNotification])
            watch(entry,name,window,^{scheduleLayout();});
        return;
    }
    NSRect frame=NSMakeRect(0,0,root.frame.size.width,height);
    NSPanel *panel=[[MAK4_STATUS_PANEL alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    panel.identifier=@"mak4.status-preview";panel.level=menuSurface::statusLevel;
    panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;
    panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
    panel.acceptsMouseMovedEvents=YES;
    panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
    MAK4_STATUS_CLASS *container=[[MAK4_STATUS_CLASS alloc] initWithFrame:frame];
    if(panelMode)container.slotButton=button;
    if(panelMode && !button)((MAK4_STATUS_PANEL *)panel).itemContent=windowed?root:getter(window,"itemContentView") ?: root;
    panel.contentView=container;
    entry->host=panel;entry->container=container;
    // A container keeps the host at the bar height; as a direct content view AppKit forces 24 pt.
    entry->placeholder=[[NSView alloc] initWithFrame:root.frame];
    if(own || windowed){
        entry->nativeParent=root.superview;
        NSMutableArray *constraints=[NSMutableArray new];
        for(NSView *ancestor=root;ancestor;ancestor=ancestor.superview)
            for(NSLayoutConstraint *constraint in ancestor.constraints)
                if(constraint.firstItem==root || constraint.secondItem==root)[constraints addObject:constraint];
        entry->nativeConstraints=constraints;
        [NSLayoutConstraint deactivateConstraints:constraints];
        [root removeFromSuperview];
        [entry->nativeParent addSubview:entry->placeholder];
        root.translatesAutoresizingMaskIntoConstraints=YES;
    }else window.contentView=entry->placeholder;
    [container addSubview:root];
    // Width must stay flexible: item length changes reach the root through the host's constraint
    // pass, which grows the window and relies on autoresizing to widen the root.
    root.autoresizingMask=NSViewWidthSizable|NSViewMinYMargin|NSViewMaxYMargin;
    root.postsFrameChangedNotifications=YES;
    if(button){
        object_setClass(button,proxy);
        id cell=button.cell;entry->cellClass=cell?object_getClass(cell):Nil;
        entry->cellProxy=panelMode && cell?cellProxyFor(entry->cellClass):Nil;
        if(entry->cellProxy)object_setClass(cell,entry->cellProxy);
    }
    else {++customs;watchDrags();}
    [entries addObject:entry];
    // Item length changes resize the root in place; window moves come from WindowServer. Frame
    // changes made by layout itself are already final.
    watch(entry,NSViewFrameDidChangeNotification,root,^{if(!laying)scheduleLayout();});
    // AppKit also moves the native window when item.visible changes, so that arrives here too.
    for(NSString *name in @[NSWindowDidMoveNotification,NSWindowDidResizeNotification,NSWindowDidChangeScreenNotification])
        watch(entry,name,window,^{scheduleLayout();});
    watchClose(entry,window);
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
    if(entry->raster){
        NSView *root=entry->root;
        if(entry->retired){mak4_status_registration_restore(entry->item);entry->retired=NO;}
        if(root)setPanelDrawn(entry,NO);
        if(!root){[entries removeObject:entry];return;}
        if(NSButton *button=(NSButton *)entry->button){
            entry->buttonHeight.active=NO;entry->buttonHeight=nil;
            entry->highlighted=NO;entry->pressedButton=0;
            if(object_getClass(button)==entry->proxy)object_setClass(button,entry->buttonClass);
            else ++keptClasses;
            if(entry->cellProxy && object_getClass(button.cell)==entry->cellProxy)object_setClass(button.cell,entry->cellClass);
            objc_setAssociatedObject(root,sel_registerName("mak4WindowlessTray"),nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            root.appearance=entry->savedAppearance;
            root.postsFrameChangedNotifications=entry->savedPosts;
            root.translatesAutoresizingMaskIntoConstraints=entry->savedTranslates;
            if(entry->nativeParent && root.superview!=entry->nativeParent)[entry->nativeParent addSubview:root];
            [NSLayoutConstraint activateConstraints:entry->nativeConstraints];
            [entries removeObject:entry];return;
        }
        bool owns=getter(entry->item,"view")==root;
        objc_setAssociatedObject(root,sel_registerName("mak4WindowlessTray"),nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        if(owns && entry->nativeParent)[entry->nativeParent addSubview:root];
        root.frame=entry->savedFrame;root.autoresizingMask=entry->savedMask;
        root.postsFrameChangedNotifications=entry->savedPosts;
        root.translatesAutoresizingMaskIntoConstraints=entry->savedTranslates;
        if(owns)[NSLayoutConstraint activateConstraints:entry->nativeConstraints];
        [entries removeObject:entry];return;
    }
    // Someone else (KVO) subclassed the proxy: keep its isa, the proxy forwards when unhosted.
    if(!entry->button){
        if(!--customs && dragMonitor){[NSEvent removeMonitor:dragMonitor];dragMonitor=nil;draggingEntry=nil;pressedEntry=nil;}
    }else if(object_getClass(entry->button)==entry->proxy)object_setClass(entry->button,entry->buttonClass);
    else ++keptClasses;
    if(entry->button && entry->cellProxy && object_getClass(entry->button.cell)==entry->cellProxy)object_setClass(entry->button.cell,entry->cellClass);
    [entry->active removeFromSuperlayer];entry->active=nil;
    NSView *root=entry->root;
    root.postsFrameChangedNotifications=entry->savedPosts;
    root.autoresizingMask=entry->savedMask;
    NSPanel *panel=entry->host;entry->host=nil;
    // Popovers anchored to the item are children of the host; they would stay behind.
    bool children=panel.childWindows.count;
    NSPoint hostedOrigin=[panel convertRectToScreen:[root convertRect:root.bounds toView:nil]].origin;
    if(root.superview==entry->container){
        NSSize size=root.frame.size;
        if(entry->nativeParent){
            [root removeFromSuperview];[entry->placeholder removeFromSuperview];
            [entry->nativeParent addSubview:root];root.translatesAutoresizingMaskIntoConstraints=entry->savedTranslates;
        }else entry->original.contentView=root;
        // Keep a length the item set while hosted; the native window follows the root.
        NSRect frame=entry->nativeParent?entry->savedFrame:NSMakeRect(entry->savedFrame.origin.x,entry->savedFrame.origin.y,size.width,entry->savedFrame.size.height);
        if(!NSEqualRects(root.frame,frame))root.frame=frame;
        if(entry->nativeParent)[NSLayoutConstraint activateConstraints:entry->nativeConstraints];
        if(entry->button){
            NSRect button=entry->savedButtonFrame;
            button.size.width+=NSWidth(root.frame)-NSWidth(entry->savedFrame);
            entry->button.frame=button;
        }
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
// A source window takes its whole cell, its content centred in it, both where panelLayout
// places it and where only the host's layout reaches the owner (applySourceLayout).
void placeSource(MAK4_STATUS_ENTRY *entry,NSRect frame,NSSize size){
    if(!NSEqualRects(entry->host.frame,frame))[entry->host setFrame:frame display:NO];
    // Standard status buttons own their whole KDE slot, including the top
    // and bottom edge. Custom native view trees retain their measured height.
    NSView *ownView=getter(entry->item,"view");
    bool own=flag(ownView,"mak4OwnTrayView").value_or(false);
    CGFloat innerHeight=(entry->button || own)?NSHeight(frame):size.height;
    NSRect inner=NSMakeRect(round((NSWidth(frame)-size.width)/2),round((NSHeight(frame)-innerHeight)/2),size.width,innerHeight);
    if(!NSEqualRects(entry->root.frame,inner))entry->root.frame=inner;
    if(own && ownView!=entry->root){
        NSView *wrapper=ownView.superview;
        if(wrapper!=entry->root)wrapper.frame=NSMakeRect((size.width-22)/2,0,22,innerHeight);
        ownView.frame=NSMakeRect(0,0,22,innerHeight);
    }
    // Only a button that is the slot's direct child takes the full slot. Some owners
    // wrap it (Qt: a 22x22 container centred in the slot); resizing such a button to
    // the slot moved its image up by the container's offset. It keeps its own frame;
    // the container's hitTest still routes the whole slot to it.
    if(entry->button){
        NSRect button=entry->button.superview==entry->root?NSMakeRect(0,0,size.width,innerHeight):entry->savedButtonFrame;
        if(!NSEqualRects(entry->button.frame,button))entry->button.frame=button;
    }
}
void announceWidth(CGFloat width,bool trayGrid){
    if(width==announcedWidth && trayGrid==announcedTrayGrid)return;
    NSString *message=[NSString stringWithFormat:@"%d %.2f %d",getpid(),(double)width,trayGrid?1:0];
    auto result=mak4_status_owner_message(pixelTransport,"status",message.UTF8String);
    if(result==MACH_SEND_TIMED_OUT)return;
    announcedWidth=width;announcedTrayGrid=trayGrid;
    if(result!=KERN_SUCCESS)[NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status") object:message userInfo:nil deliverImmediately:YES];
}
void panelLayout(std::vector<MAK4_STATUS_ENTRY *> &shown){
    NSMutableArray *surfaces=[NSMutableArray new];
    // A windowless button's width is its wrapper's, which AppKit's constraints resolve on request.
    for(MAK4_STATUS_ENTRY *entry:shown)if(entry->raster && entry->button)[entry->root layoutSubtreeIfNeeded];
    // Apple's order from the clock (status-order.c): retired native windows have no position.
    std::vector<Mak4StatusOrder> order(shown.size());
    for(size_t i=0;i<shown.size();++i)
        order[i]={mak4_status_preferred_position((__bridge void *)shown[i]->item),itemIdentity(shown[i]),i,(__bridge void *)shown[i]};
    mak4_status_order(order.data(),order.size());
    for(size_t i=0;i<shown.size();++i)shown[i]=(__bridge MAK4_STATUS_ENTRY *)order[i].value;
    bool ownGrid=!shown.empty();
    for(MAK4_STATUS_ENTRY *entry:shown)ownGrid &= flag(getter(entry->item,"view"),"mak4OwnTrayView").value_or(false);
    auto grid=kdeTray::grid((int)std::lround(panelHeight),(int)shown.size());
    CGFloat total=ownGrid?grid.width():0;
    if(!ownGrid)for(MAK4_STATUS_ENTRY *entry:shown)total+=flag(getter(entry->item,"view"),"mak4OwnTrayView").value_or(false)?grid.cellWidth:entry->root.frame.size.width;
    announceWidth(total,ownGrid);
    CGFloat x=panelRight;
    bool rasterOnly=!shown.empty();for(MAK4_STATUS_ENTRY *entry:shown)rasterOnly &= entry->raster;
    menuSpaces::Target active;
    if(!rasterOnly){
        NSArray *topology=nativePresentation::managedDisplays();
        auto targets=menuSpaces::targets(topology);
        for(const auto &target:targets)if(menuSpaces::current(target,topology)){active=target;break;}
    }
    // A destination-tagged layout must arrive before moving this live view.
    // Activation/Space notifications can otherwise apply the old desktop's
    // visible frame to the fullscreen wall for one compositor frame. Such a pass
    // keeps the published surfaces: publishing fewer would make the host drop
    // and recreate every tray layer on each desktop switch.
    if(panelRight<0){for(MAK4_STATUS_ENTRY *entry:shown){[entry->host orderOut:nil];entry->context=0;}}
    if(panelRight<0 || (!rasterOnly && (!active.space || (panelSpace && panelSpace!=active.parent))))return;
    NSUInteger gridIndex=0;
    for(MAK4_STATUS_ENTRY *entry:shown){
        NSSize size=entry->root.frame.size;
        if(flag(getter(entry->item,"view"),"mak4OwnTrayView").value_or(false))size.width=grid.cellWidth;
        CGFloat height=ownGrid?grid.cellHeight:panelHeight;
        if(ownGrid){size.width=grid.cellWidth;x=panelRight-(gridIndex/grid.rows+1)*grid.cellWidth;}
        else x-=size.width;
        CGFloat y=ownGrid?panelY+panelHeight-(gridIndex%grid.rows+1)*height:panelY;
        ++gridIndex;
        if(entry->raster){
            NSSize cell=entry->cell.width>0?entry->cell:NSMakeSize(size.width,height);
            NSRect frame=NSMakeRect(0,0,cell.width,cell.height);
            CGFloat scale=entry->slotScale>0?entry->slotScale:entry->original.backingScaleFactor;
            if(scale<=0)scale=1;
            // A windowless button keeps the size its constraints give it and is drawn centred in the cell.
            if(entry->button){if(!NSEqualSizes(entry->rendered,frame.size)){entry->rendered=frame.size;entry->dirty=YES;}}
            else{
                // A custom view keeps its width; an owned view is the whole cell.
                if(mak4_status_content_place(entry->root,size,cell,ownTray(entry)))entry->dirty=YES;
            }
            // Where mak4_status_render_cell centres the drawn view, as root coordinates in the cell.
            // A parentless root keeps a zero origin: AppKit draws nothing for one moved off it.
            NSView *drawn=entry->button?:entry->root;
            NSPoint origin=mak4_status_content_origin(entry->root,drawn,cell,scale);
            mak4_status_model_align((__bridge void *)entry->root,origin.x,origin.y);
            if(!NSEqualPoints(origin,entry->drawnOrigin)){entry->drawnOrigin=origin;mak4_status_views_slot(entry->root,drawnSlot(entry));}
            if(entry->pixelScale!=scale){entry->pixelScale=scale;entry->dirty=YES;}
            if(entry->dirty && entry->pixelBound && !entry->panelDrawn){
                IOSurfaceRef surface=nullptr;
                mak4_status_views_rendering(1);
                @try{surface=mak4_status_render_cached(&entry->canvas,entry->root,entry->button?:entry->root,NSWidth(frame),NSHeight(frame),scale,entry->highlighted,entry->pixels);}
                @finally{mak4_status_views_rendering(0);}
                ++pixelRenders;++entry->renders;
                if(surface){
                    int published=0;
                    pixelLastResult=pixelTransport?mak4_status_owner_publish(pixelTransport,itemIdentity(entry),surface,&entry->pixels,&published):
                        mak4_status_publish_pixels(remoteSurface::channel(@"org.mak4.panel.status-pixels").UTF8String,&pixelHost,itemIdentity(entry),surface,&entry->pixels,&published);
                    if(pixelLastResult==KERN_SUCCESS){entry->dirty=NO;if(published){++pixelPublishes;++entry->publishes;}else ++pixelUnchanged;}
                    else{
                        ++pixelFailures;
                        if(pixelLastResult==MACH_SEND_TIMED_OUT && !pixelRetryPending){
                            pixelRetryPending=true;
                            [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status-pixels-retry") object:[NSString stringWithFormat:@"%d",getpid()] userInfo:nil deliverImmediately:YES];
                        }
                    }
                    CFRelease(surface);
                }else ++pixelFailures;

            }
            if(entry->panelDrawn)entry->dirty=NO;
            NSMutableDictionary *surface=[@{@"window":@(itemIdentity(entry)),@"port":remoteSurface::ownPort(),@"raster":@YES,@"scale":@(scale),
                @"x":@(x-panelRight),@"y":@(y-panelY),@"width":@(size.width),@"height":@(height),@"length":@(ownTray(entry)?22:size.width)} mutableCopy];
            [surface addEntriesFromDictionary:mak4_status_accessibility(entry->button?:entry->root,entry->item.menu!=nil)];
            double position=mak4_status_preferred_position((__bridge void *)entry->item);
            if(std::isfinite(position))surface[@"position"]=@(position);
            if(NSString *applet=viewString(entry->button?:entry->root,"mak4TrayApplet")){
                surface[@"applet"]=applet;
                if(NSString *icon=viewString(entry->button?:entry->root,"mak4TrayAppletIcon"))surface[@"icon"]=icon;
                if(NSString *label=viewString(entry->button?:entry->root,"mak4TrayAppletLabel"))surface[@"label"]=label;
            }
            [surfaces addObject:surface];
            continue;
        }
        // A placed source takes its whole host cell; its content is centred in it.
        bool placed=entry->nativeInput && !NSIsEmptyRect(entry->panelSlot);
        NSRect sourceFrame=placed?entry->panelSlot:NSMakeRect(-20000-(CGFloat)gridIndex*1000,-20000,size.width,height);
        if(!placed)sourceFrame.size=NSMakeSize(size.width,height);
        placeSource(entry,sourceFrame,size);
        NSView *ownView=getter(entry->item,"view");
        bool own=flag(ownView,"mak4OwnTrayView").value_or(false);
        entry->host.alphaValue=1;
        // The live context keeps updating; only a new or hidden source needs one.
        uint32_t live=[[[entry->host.contentView.layer valueForKey:@"context"] valueForKey:@"contextId"] unsignedIntValue];
        if(!entry->context || live!=entry->context || (!entry->nativeInput && (!entry->host.visible || !(entry->host.occlusionState&NSWindowOcclusionStateVisible)))){
            ++sourceContexts;
            entry->context=remoteSurface::context(entry->host);
        }
        uint32_t context=entry->context;
        if(entry->nativeInput)entry->host.ignoresMouseEvents=!entry->slotVisible;
        // The tray cell holds the item's content: its own view, or the wrapper AppKit sizes to its
        // length, not the status window's padded content view.
        NSView *content=own?ownView:ownView?:entry->button.superview!=entry->root?entry->button.superview:entry->button;
        CGFloat length=own?22:content?NSWidth(content.frame):size.width;
        if(context){
            NSMutableDictionary *surface=[@{@"window":@(entry->host.windowNumber),@"context":@(context),@"port":remoteSurface::ownPort(),
                @"x":@(x-panelRight),@"y":@(y-panelY),@"width":@(size.width),@"height":@(height),@"length":@(length),@"sequence":@(itemIdentity(entry))} mutableCopy];
            double position=mak4_status_preferred_position((__bridge void *)entry->item);
            if(std::isfinite(position))surface[@"position"]=@(position);
            [surfaces addObject:surface];
        }
    }
    NSString *message=remoteSurface::encode(@{@"pid":@(getpid()),@"surfaces":surfaces});
    if(![publishedSurfaces isEqual:message]){
        auto result=mak4_status_owner_message(pixelTransport,"tray",message.UTF8String);
        if(result==MACH_SEND_TIMED_OUT)return;
        publishedSurfaces=message;++trayPublishes;
        if(result!=KERN_SUCCESS)remoteSurface::publish(@"tray",message);
    }
}
// Items keep the native right-to-left order and right inset, packed by their current widths.
// A visible item WindowServer has not placed yet goes leftmost on the first screen until a
// later event or refresh reads its real position.
void layout(){
    layoutPending=false;
    if(!installed)return;
    if(panelMode)mak4_status_lifecycle_sync(MAK4_STATUS_ENTRY.class,entries,&lifecycleCalls);
    ++layouts;laying=true;packedGroups=0;
    std::vector<MAK4_STATUS_ENTRY *> shown;
    for(MAK4_STATUS_ENTRY *entry in [entries copy]){
        NSStatusItem *item=entry->item;
        // Released by the app without removeStatusItem:; its window normally closes first.
        if(!item){unhost(entry);continue;}
        mak4_status_model_show((__bridge void *)entry->root,entry->slotVisible);
        if(entry->raster && !entry->button && getter(item,"view")!=entry->root){NSWindow *window=entry->original;unhost(entry);host(window);scheduleLayout();continue;}
        if(!item.visible){[entry->host orderOut:nil];continue;}
        shown.push_back(entry);
    }
    if(panelMode){panelLayout(shown);laying=false;return;}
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
bool restore(bool keepPanelCache=false);
// Process-wide retire slot. Selectors are uniqued across images, so every build sees the same key.
const void *retireKey(){return (const void *)sel_registerName("mak4MenubarStatusRetire");}
void (^const retireBlock)(void)=^{restore();};
bool restore(bool keepPanelCache){
    if(!mak4_status_lifecycle_unhook())return false;
    ++generation;
    installed=false;layoutPending=false;
    for(NSArray *pair in observers)[pair[0] removeObserver:pair[1]];
    observing-=observers.count;observers=nil;
    // An owner callback can raise while an item goes back; the others and every hook still
    // must, or the owner keeps routing its items to a panel that is gone.
    bool restored=true;
    for(MAK4_STATUS_ENTRY *entry in [entries copy]){
        @try{unhost(entry);}
        @catch(NSException *exception){
            fprintf(stderr,"Status restoration: %s\n",exception.reason.UTF8String);
            [entries removeObject:entry];restored=false;
        }
    }
    if(MACH_PORT_VALID(pixelHost))mach_port_deallocate(mach_task_self(),pixelHost);
    pixelHost=MACH_PORT_NULL;pixelRetryPending=false;
    for(NSDictionary *clock in inertClocks){
        NSWindow *window=clock[@"window"];NSView *root=clock[@"root"];
        window.ignoresMouseEvents=[clock[@"ignore"] boolValue];root.accessibilityHidden=[clock[@"ax"] boolValue];
        // A detached clock gets a fresh window, registered as it wakes; otherwise
        // its retired registration is installed again.
        if(clock[@"item"]){mak4_status_registration_restore(clock[@"item"]);mak4_status_lifecycle_active(clock[@"item"]);}
    }
    inertClocks=nil;
    for(id observer in panelObservers)[NSDistributedNotificationCenter.defaultCenter removeObserver:observer];
    panelObservers=nil;
    if(panelMode && announcedWidth>=0){
        NSString *message=[NSString stringWithFormat:@"%d -1",getpid()];
        if(pixelTransport)mak4_status_owner_message(pixelTransport,"status",message.UTF8String);
        else [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status") object:message userInfo:nil deliverImmediately:YES];
    }
    if(panelMode){
        NSString *message=remoteSurface::encode(@{@"pid":@(getpid()),@"surfaces":@[]});
        if(pixelTransport)mak4_status_owner_message(pixelTransport,"tray",message.UTF8String);else remoteSurface::publish(@"tray",message);
    }
    publishedSurfaces=nil;panelMode=false;announcedWidth=-1;panelRight=-1;
    panelBackground.clear();
    entries=nil;rejected=nil;configuration=nil;skipped=0;hostCustom=false;
    unhookModules();unhookModuleKey();unhookMonitors();unhookPopUps();mak4_status_views_unhook();mak4_status_registration_unhook();unhookBackgrounds();mak4_popup_material_remove();moduleState="off";
    if(!keepPanelCache){mak4_status_owner_stop(pixelTransport);pixelTransport=nullptr;menuPanel::clear();}
    if(objc_getAssociatedObject(NSApp,retireKey())==(id)retireBlock)
        objc_setAssociatedObject(NSApp,retireKey(),nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    return restored;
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
    NSUInteger inert=0;
    NSUInteger raster=0,boundPixels=0,capable=0,retiredItems=0;
    NSMutableString *rasterItems=[NSMutableString new];
    for(MAK4_STATUS_ENTRY *entry in entries){
        if(entry->retired)++retiredItems;
        if(entry->raster){
            ++raster;
            [rasterItems appendFormat:@" %@:%lu/%lu%@",entry->item.autosaveName.length?entry->item.autosaveName:@(itemIdentity(entry)).stringValue,
                entry->renders,entry->publishes,entry->panelDrawn?@"=panel":entry->dirty?@"*":@""];
        }
        if(entry->pixelBound)++boundPixels;
        if(flag(entry->root,"mak4WindowlessTrayView").value_or(false))++capable;
    }
    NSUInteger nativeInputs=0,visibleInputs=0;
    NSMutableString *sourceFrames=[NSMutableString new];
    for(MAK4_STATUS_ENTRY *entry in entries)if(entry->nativeInput){
        ++nativeInputs;if(entry->slotVisible && !entry->host.ignoresMouseEvents)++visibleInputs;
        [sourceFrames appendFormat:@" %ld=%@",(long)entry->host.windowNumber,NSStringFromRect(entry->host.frame)];
    }
    unsigned retiredClocks=0;
    for(NSDictionary *clock in inertClocks){
        if([clock[@"window"] ignoresMouseEvents] && [clock[@"root"] isAccessibilityHidden])++inert;
        if(clock[@"item"])++retiredClocks;
    }
    return (installed?"PASS: ":"ERROR: ")+std::string("status preview ")+(installed?"on":"off")+", hosted="+std::to_string(entries.count)+", custom="+std::to_string(customs)+
        ", raster="+std::to_string(raster)+", rasterItems="+rasterItems.UTF8String+", retired="+std::to_string(retiredItems)+", displayRequests="+std::to_string(displayRequests)+", rasterMarks="+std::to_string(rasterMarks)+", pixelRenders="+std::to_string(pixelRenders)+", pixelPublishes="+std::to_string(pixelPublishes)+", pixelUnchanged="+std::to_string(pixelUnchanged)+", pixelFailures="+std::to_string(pixelFailures)+
        ", integrated="+std::to_string(panelMode)+", pixelBound="+std::to_string(boundPixels)+", pixelCapable="+std::to_string(capable)+", restricted="+std::to_string(restrictedOwner())+", announcedWidth="+std::to_string(announcedWidth)+
        ", directTransport="+std::to_string(pixelTransport!=nullptr)+", pixelLastResult="+std::to_string(pixelLastResult)+
        ", nativeInputs="+std::to_string(nativeInputs)+", visibleInputs="+std::to_string(visibleInputs)+", inputFrames="+sourceFrames.UTF8String+
        ", inertClocks="+std::to_string(inert)+", retiredClocks="+std::to_string(retiredClocks)+", trayRight="+std::to_string((long long)llround(panelRight))+", panelSpace="+std::to_string(panelSpace)+
        ", skipped="+std::to_string(skipped)+", adopted="+std::to_string(autoAdopted)+", layouts="+std::to_string(layouts)+", packedGroups="+std::to_string(packedGroups)+", presses="+std::to_string(hostPresses)+", modulePlacements="+std::to_string(modulePlacements)+", recentPresses="+std::string(recentPresses?[recentPresses componentsJoinedByString:@","].UTF8String:"")+", presents="+std::to_string(presents)+
        ", unsupported="+std::to_string(unsupported)+", drags="+std::to_string(drags)+", keptClasses="+std::to_string(keptClasses)+
        ", moduleHook="+moduleState+", bounded="+std::to_string(bounded)+", sourceContexts="+std::to_string(sourceContexts)+", trayPublishes="+std::to_string(trayPublishes)+", observers="+std::to_string(observing)+", backgrounds="+std::to_string(panelBackground.windows.count)+", opacity="+std::to_string((int)std::lround(panelBackground.panelOpacity()*100))+"%, recentEvents="+std::string(recentEvents?[recentEvents componentsJoinedByString:@","].UTF8String:"")+".\n";
}
}
// The host's "PID RIGHT Y THICKNESS VISIBLE [SPACE OVERVIEW]" for this owner: through its
// control port once the host knows it, by distributed notification before.
void applyPanelLayout(id object){
    NSArray<NSString *> *parts=[object isKindOfClass:NSString.class]?[object componentsSeparatedByString:@" "]:nil;
    if(!installed || (parts.count!=5 && parts.count!=7) || parts[0].intValue!=getpid())return;
    panelRight=parts[1].doubleValue;panelY=parts[2].doubleValue;panelHeight=parts[3].doubleValue;panelVisible=parts[4].boolValue;
    panelSpace=parts.count==7?parts[5].longLongValue:0;panelOverview=parts.count==7?parts[6].boolValue:false;
    scheduleLayout();
}
// Input on a raster item's panel slot, in the root view's points with the panel event's
// time, delivered as the item's window would: presses and scrolling to the view under the
// point, crossings to the root.
// A windowless button never gets mouseDown: NSControl would track the press in a loop waiting
// for this process's own release, which goes to the panel instead. The press is judged here,
// as the button's cell would: Icon.active while held, the action on the events its
// sendActionOn: mask names, with the delivered event current.
void buttonInput(MAK4_STATUS_ENTRY *entry,NSEventType type,NSEvent *event){
    NSButton *button=(NSButton *)entry->button;
    if(type==NSEventTypeMouseEntered || type==NSEventTypeMouseExited){
        entry->hovered=type==NSEventTypeMouseEntered;
        if(!entry->hovered)entry->pressedButton=0;
        setActive(entry,entry->hovered || entry->open || entry->pressedButton);return;
    }
    if(type==NSEventTypeScrollWheel){[button scrollWheel:event];return;}
    if(!button.enabled)return;
    uint8_t which=type==NSEventTypeLeftMouseDown || type==NSEventTypeLeftMouseUp?1:2;
    bool down=type==NSEventTypeLeftMouseDown || type==NSEventTypeRightMouseDown;
    // -[NSControl sendActionOn:] returns the mask it replaces.
    NSEventMask mask=(NSEventMask)[button sendActionOn:NSEventMaskLeftMouseUp];[button sendActionOn:mask];
    if(down)entry->pressedButton=which;
    else if(entry->pressedButton==which)entry->pressedButton=0;
    else return;
    setActive(entry,entry->pressedButton || entry->hovered || entry->open);
    if(mask & NSEventMaskFromType(type))[button sendAction:button.action to:button.target];
}
void deliverInput(MAK4_STATUS_ENTRY *entry,NSEventType type,NSPoint point,NSTimeInterval time,CGFloat delta){
    NSView *root=entry->root;
    point.x-=entry->drawnOrigin.x;point.y-=entry->drawnOrigin.y; // cell to root
    if(!std::isfinite(point.x) || !std::isfinite(point.y))return;
    NSView *view=(__bridge NSView *)mak4_status_model_hit((__bridge void *)root,point.x,point.y);
    if(!mak4_status_model_input((__bridge void *)root,&point.x,&point.y))return;
    NSEvent *event=nil;
    switch(type){
    case NSEventTypeLeftMouseDown:
    case NSEventTypeLeftMouseUp:
    case NSEventTypeRightMouseDown:
    case NSEventTypeRightMouseUp:
        event=[NSEvent mouseEventWithType:type location:point modifierFlags:NSEvent.modifierFlags timestamp:time windowNumber:entry->original.windowNumber context:nil eventNumber:0 clickCount:1
            pressure:type==NSEventTypeLeftMouseDown || type==NSEventTypeRightMouseDown];
        break;
    case NSEventTypeMouseEntered:
    case NSEventTypeMouseExited:
        event=[NSEvent enterExitEventWithType:type location:point modifierFlags:NSEvent.modifierFlags timestamp:time windowNumber:entry->original.windowNumber context:nil eventNumber:0 trackingNumber:0 userData:nil];
        break;
    case NSEventTypeScrollWheel:{
        CGEventRef scroll=CGEventCreateScrollWheelEvent(nullptr,kCGScrollEventUnitLine,1,0);
        if(!scroll)return;
        CGEventSetDoubleValueField(scroll,kCGScrollWheelEventFixedPtDeltaAxis1,delta);
        event=[NSEvent eventWithCGEvent:scroll];CFRelease(scroll);
        break;
    }
    default:
        return;
    }
    if(type==NSEventTypeLeftMouseDown || type==NSEventTypeRightMouseDown){
        ++hostPresses;pressedEntry=entry;
        traceStatusEvent([NSString stringWithFormat:@"raster-down/w%ld/t%.3f/%s",(long)entry->original.windowNumber,time,object_getClassName(view)]);
    }
    NSEvent *previous=NSApp.currentEvent;
    setCurrentEvent(event);
    // An item with a menu opens it on a press, as a source-window item does (proxyMouseDown).
    if((type==NSEventTypeLeftMouseDown || type==NSEventTypeRightMouseDown) && present(entry)){
        setCurrentEvent(previous);return;
    }
    if(entry->button){buttonInput(entry,type,event);setCurrentEvent(previous);return;}
    switch(type){
    case NSEventTypeLeftMouseDown:[view mouseDown:event];break;
    case NSEventTypeLeftMouseUp:[view mouseUp:event];break;
    case NSEventTypeRightMouseDown:[view rightMouseDown:event];break;
    case NSEventTypeRightMouseUp:[view rightMouseUp:event];break;
    case NSEventTypeMouseEntered:[root mouseEntered:event];break;
    case NSEventTypeMouseExited:[root mouseExited:event];break;
    default:[view scrollWheel:event];break;
    }
    setCurrentEvent(previous);
}
// The host's slot for each item, from the control port or, for an owner without one, a notification.
void applySourceLayout(NSArray *frames){
    if(installed && panelMode)for(MAK4_STATUS_ENTRY *entry in entries){
        if(entry->raster){
            entry->slotVisible=NO;
            for(NSDictionary *frame in frames)if([frame[@"window"] unsignedLongLongValue]==itemIdentity(entry)){
                CGFloat scale=[frame[@"scale"] doubleValue];
                if(std::isfinite(scale) && scale>0 && scale!=entry->slotScale){entry->slotScale=scale;entry->dirty=YES;}
                // A host without cells leaves the owner's own sizes.
                NSSize cell=[frame[@"cell"] isKindOfClass:NSString.class]?NSSizeFromString(frame[@"cell"]):NSZeroSize;
                if(std::isfinite(cell.width) && std::isfinite(cell.height) && cell.width>0 && cell.height>0 && !NSEqualSizes(cell,entry->cell)){entry->cell=cell;entry->dirty=YES;}
                entry->pixelBound=YES;entry->slotVisible=[frame[@"visible"] boolValue];setSlot(entry,NSRectFromString(frame[@"frame"]));
                entry->popupEdge=[frame[@"popup"] isKindOfClass:NSNumber.class]?[frame[@"popup"] doubleValue]:NAN;
                entry->popupSpacing=[frame[@"popupSpacing"] doubleValue];
                setPanelDrawn(entry,[frame[@"drawn"] boolValue]);break;
            }
            mak4_status_model_show((__bridge void *)entry->root,entry->slotVisible);
            if(entry->dirty)scheduleLayout();
            continue;
        }
        entry->nativeInput=YES;
        ((MAK4_STATUS_PANEL *)entry->host).hostedInput=YES;
        [entry->host _setOcclusionStateIsVisible:YES];
        NSDictionary *placement=nil;
        for(NSDictionary *frame in frames)if([frame[@"window"] integerValue]==entry->host.windowNumber){placement=frame;break;}
        entry->slotVisible=placement && [placement[@"visible"] boolValue];
        entry->popupEdge=[placement[@"popup"] isKindOfClass:NSNumber.class]?[placement[@"popup"] doubleValue]:NAN;
        entry->popupSpacing=[placement[@"popupSpacing"] doubleValue];
        if(placement){
            setSlot(entry,NSRectFromString(placement[@"frame"]));
            if(entry->nativeInput){
                NSView *ownView=getter(entry->item,"view");
                bool own=flag(ownView,"mak4OwnTrayView").value_or(false);
                placeSource(entry,entry->panelSlot,own?entry->panelSlot.size:entry->root.frame.size);
            }

        }
        // A source without a slot (hidden panel, other display) is off screen.
        if(entry->nativeInput){
            entry->host.ignoresMouseEvents=!entry->slotVisible;
            if(!entry->slotVisible){if(entry->host.visible)[entry->host orderOut:nil];}
            else if(!entry->host.visible)[entry->host orderFrontRegardless];
        }
    }
}
extern "C" const char *mak4_menubar_status_call(const char *command,const char *directory){
    static thread_local std::string threadReply;
    // Each native injector worker copies its own response after main-queue delivery.
    // Another caller must not invalidate that pointer while its worker is copying.
    std::string *response=&threadReply;
    auto action=^{
        if(!strncmp(command,"remote-",7) && strcmp(command,"remote-capability") && mak4_status_owner_live(pixelTransport) && !mak4_status_owner_receiving(pixelTransport)){*response="ERROR: direct status session requires its control capability.\n";return;}
        if(!strcmp(command,"remote-transport-retry")){if(installed)scheduleLayout();*response="PASS: owner publication retry scheduled.\n";return;}
        if(!strcmp(command,"remote-pixels-retry") || !strcmp(command,"remote-pixels-retry-all")){
            bool all=!strcmp(command,"remote-pixels-retry-all");
            if(installed && panelMode)for(MAK4_STATUS_ENTRY *entry in entries)if(entry->raster && (all || itemIdentity(entry)==strtoull(directory,nullptr,10))){
                if(entry->pixels){CFRelease(entry->pixels);entry->pixels=nullptr;}entry->dirty=YES;
                announcedWidth=-1;publishedSurfaces=nil;scheduleLayout();if(!all)break;
            }
            *response="PASS: rejected status frame scheduled for publication.\n";return;
        }
        if(!strcmp(command,"remote-capability")){
            if(!mak4_status_owner_replace(&pixelTransport,directory,remoteSurface::ownPort().UTF8String,^(const char *verb,const char *argument){mak4_menubar_status_call(verb,argument);})){*response="ERROR: status capability handshake failed.\n";return;}
            for(MAK4_STATUS_ENTRY *entry in entries)if(entry->raster){if(entry->pixels){CFRelease(entry->pixels);entry->pixels=nullptr;}entry->dirty=YES;entry->pixelBound=NO;}
            if(installed){announcedWidth=-1;publishedSurfaces=nil;scheduleLayout();}
            *response="PASS: status pixel and control capabilities bound.\n";return;
        }
        if(!strcmp(command,"remote-status-layout")){applyPanelLayout(@(directory));*response="PASS: panel layout applied.\n";return;}
        if(!strcmp(command,"remote-ax")){
            NSArray<NSString *> *parts=mak4_status_accessibility_request(directory);
            if(!parts){*response="ERROR: malformed accessibility action.\n";return;}
            *response="ERROR: no accessible status item.\n";
            if(installed && panelMode)for(MAK4_STATUS_ENTRY *entry in [entries copy])if(entry->raster && entry->item.visible && slotShown(entry) && [@(itemIdentity(entry)).stringValue isEqual:parts[0]]){
                NSView *view=entry->button?:entry->root;
                *response="ERROR: accessibility action unavailable.\n";
                pressedEntry=entry;
                if(mak4_status_accessibility_request_context(view,entry->item.menu!=nil,parts,entry->original.windowNumber,
                    ^(NSEvent *event){setCurrentEvent(event);},^BOOL{return present(entry);}))*response="PASS: accessibility press delivered.\n";
                return;
            }
            return;
        }
        // "WINDOW TYPE X Y TIMESTAMP DELTA" from the host's raster slot (remote-view.hpp).
        if(!strcmp(command,"remote-input")){
            NSArray<NSString *> *parts=[@(directory) componentsSeparatedByString:@" "];
            if(parts.count!=6){*response="ERROR: malformed remote-input.\n";return;}
            if(installed && panelMode)for(MAK4_STATUS_ENTRY *entry in entries)if(entry->raster && itemIdentity(entry)==(uint64_t)parts[0].longLongValue){
                deliverInput(entry,(NSEventType)parts[1].integerValue,NSMakePoint(parts[2].doubleValue,parts[3].doubleValue),parts[4].doubleValue,parts[5].doubleValue);
                *response="PASS: input delivered.\n";return;
            }
            *response="ERROR: no such raster item.\n";return;
        }
        if(!strcmp(command,"remote-layout")){
            NSArray *frames=remoteSurface::decode(@(directory));
            if(![frames isKindOfClass:NSArray.class]){*response="ERROR: malformed source layout.\n";return;}
            applySourceLayout(frames);*response="PASS: source layout applied.\n";return;
        }
        if(!strcmp(command,"inspect")){*response=inventory();return;}
        if(!strcmp(command,"restore")){*response=restore()?"PASS: status preview removed; native status items restored.\n":"ERROR: native status restoration failed; windowless items retained.\n";return;}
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
            if(live && live!=retireBlock && objc_getAssociatedObject(NSApp,retireKey())==(id)live){*response="ERROR: previous status runtime could not restore its items.\n";return;}
            if(previous && previous!=&mak4_menubar_status_call)previous("restore","");
            if(!restore(true)){*response="ERROR: native status restoration failed.\n";return;}
            configuration=parsed;entries=[NSMutableArray new];observers=[NSMutableArray new];
            if(!proxies){
                // Shared so a build can recognise and repair proxies an earlier build left behind.
                const void *key=(const void *)sel_registerName("mak4MenubarStatusProxies");
                proxies=objc_getAssociatedObject(NSApp,key);
                if(!proxies){proxies=[NSMutableSet new];objc_setAssociatedObject(NSApp,key,proxies,OBJC_ASSOCIATION_RETAIN_NONATOMIC);}
            }
            if(NSScreen *first=NSScreen.screens.firstObject)height=menuSurface::surface(parsed,first).thickness;
            hostCustom=[parsed[@"customViews"] boolValue];
            hostButtons=parsed[@"windowlessButtons"]?[parsed[@"windowlessButtons"] boolValue]:YES;
            panelMode=[parsed[@"integrated"] boolValue];panelRight=-1;announcedWidth=-1;panelVisible=false;panelSpace=0;panelOverview=false;
            panelObservers=[NSMutableArray new];
            if(panelMode){
                NSDistributedNotificationCenter *center=NSDistributedNotificationCenter.defaultCenter;
                [panelObservers addObject:[center addObserverForName:remoteSurface::channel(@"org.mak4.panel.status-layout") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){if(!mak4_status_owner_live(pixelTransport))applyPanelLayout(note.object);}]];
                // An owner without a control port hears its slots here (panel-host.mm postSourceLayouts).
                [panelObservers addObject:[center addObserverForName:remoteSurface::channel(@"org.mak4.panel.source-layout") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
                    if(mak4_status_owner_live(pixelTransport))return;
                    NSDictionary *layout=[note.object isKindOfClass:NSString.class]?remoteSurface::decode(note.object):nil;
                    if([layout isKindOfClass:NSDictionary.class] && [layout[@"port"] isEqual:remoteSurface::ownPort()] && [layout[@"frames"] isKindOfClass:NSArray.class])
                        applySourceLayout(layout[@"frames"]);
                }]];
                // A (re)started panel host asks every owner for its width again.
                [panelObservers addObject:[center addObserverForName:remoteSurface::channel(@"org.mak4.panel.status-request") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){
                    if(installed){
                        if(MACH_PORT_VALID(pixelHost))mach_port_deallocate(mach_task_self(),pixelHost);
                        pixelHost=MACH_PORT_NULL;pixelRetryPending=false;
                        for(MAK4_STATUS_ENTRY *entry in entries)if(entry->raster){if(entry->pixels){CFRelease(entry->pixels);entry->pixels=nullptr;}entry->dirty=YES;entry->pixelBound=NO;}
                        announcedWidth=-1;publishedSurfaces=nil;scheduleLayout();
                    }
                }]];
                [panelObservers addObject:[center addObserverForName:remoteSurface::channel(@"org.mak4.panel.status-pixels-ready") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
                    if(installed && [note.object intValue]==getpid()){pixelRetryPending=false;for(MAK4_STATUS_ENTRY *entry in entries)if(entry->raster && entry->dirty){scheduleLayout();break;}}
                }]];
            }
            if(panelMode){
                hookMonitors();hookPopUps();mak4_status_views_hook(&rasterCalls);mak4_status_registration_hook();hookBackgrounds();
                // Popups over KWin's blur take the panel's body: the theme background at Oxygen's
                // 70% (panel-background.hpp).
                NSArray *background=parsed[@"background"];
                if([background isKindOfClass:NSArray.class] && background.count==3)
                    mak4_popup_material_install([background[0] doubleValue],[background[1] doubleValue],[background[2] doubleValue],0.7);
            }
            if(hostCustom && hookModules()){
                if(panelMode)hookModuleKey(objc_getClass(moduleClassName));
                moduleState="on";modules=[NSMapTable weakToWeakObjectsMapTable];
                moduleAnchors=[NSMapTable weakToStrongObjectsMapTable];
            }
            else if(hostCustom)moduleState="unavailable";
            installed=true;
            if(panelMode && hostButtons && !restrictedOwner())mak4_status_lifecycle_hook(scheduleLayout,hostCustom);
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
