// Independent menu surface. Keeps real menus in their owning process for actions.
// Native bar reservation and status windows are intentionally separate milestones.
#include "remote-surface.hpp"
#include "popup-anchor.hpp"
#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include "native-events.hpp"
#include "surface-config.hpp"
#include "panel-background.hpp"
#include "clock.hpp"
#include "reveal-state.hpp"
#include "menu-signal.h"
#include "menu-sources.h"
#include "native-presentation.hpp"
#include "work-area.hpp"
#include "native-title-owner.hpp"
#include "../panel/clock-renderer.hpp"
#include "../panel/row-geometry.h"
#include "../panel/applet-hover.hpp"
#include <dlfcn.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <map>
#include <string>
#include <stdexcept>
#include <vector>
#ifndef MAK4_BAR_VIEW
#define MAK4_BAR_VIEW MAK4BarView
#endif
#define MAK4_JOIN_INNER(a,b) a##b
#define MAK4_JOIN(a,b) MAK4_JOIN_INNER(a,b)
#define MAK4_BAR_PANEL MAK4_JOIN(MAK4_BAR_VIEW,_Panel)
#define MAK4_BAR_ITEM MAK4_JOIN(MAK4_BAR_VIEW,_Item)
#include "popup-menu.hpp"
@interface NSWindow (MAK4HostedMenuSource)
- (void)_setOcclusionStateIsVisible:(BOOL)visible;
@end
@interface MAK4_BAR_PANEL : NSPanel
@end
@implementation MAK4_BAR_PANEL
- (NSRect)constrainFrameRect:(NSRect)frame toScreen:(NSScreen *)screen {(void)screen;return frame;}
@end

struct Entry {
    __strong NSMenuItem *item;
    __strong id source;      // title or attributed title the line was built from
    __strong NSString *title; // drawn text, also the accessibility label
    CTLineRef line,highlightedLine;
    NSRect rect;
    double ascent, descent;
    Entry(NSMenuItem *i, id s, NSString *t, CTLineRef l, CTLineRef h, NSRect r, double a, double d):item(i),source(s),title(t),line(l),highlightedLine(h),rect(r),ascent(a),descent(d){}
    Entry(Entry &&other) noexcept:item(other.item),source(other.source),title(other.title),line(other.line),highlightedLine(other.highlightedLine),rect(other.rect),ascent(other.ascent),descent(other.descent){other.line=nullptr;other.highlightedLine=nullptr;}
    Entry(const Entry &)=delete;
    Entry &operator=(const Entry &)=delete;
    ~Entry(){if(line)CFRelease(line);if(highlightedLine)CFRelease(highlightedLine);}
};
// One immutable model is shared by every panel; views keep it alive while a popup holds an entry.
using Model=std::shared_ptr<const std::vector<Entry>>;
static char mainMenuKey;

@class MAK4_BAR_VIEW;
namespace {
// A popup runs a nested loop that services the main queue, so restore/set/layout can arrive
// mid-tracking. The session keeps the tracked view alive and defers its window's close.
struct Session {
    __strong MAK4_BAR_VIEW *view, *pendingView;
    __strong NSMenu *menu,*sourceMenu;
    __strong MAK4_POPUP_MENU *popup;
    __strong id tracker;
    __strong NSWindow *closing;
    __weak MAK4_BAR_VIEW *queuedView; // AXPress accepted but not yet opened
    NSInteger index=-1, pending=-1, queued=-1;
    unsigned long generation;
    // Presses stamped before the popup opened belong to the gesture that opened it.
    NSTimeInterval openedAt=0;
    __weak MAK4_BAR_VIEW *closedView;
    NSInteger closedIndex=-1;
    NSTimeInterval closedAt=-1;
    bool woken=false;
} session;
void publishMenus(bool retiring=false);
// A popup runs a nested event loop. Opening it from a main-dispatch block
// prevents that loop from servicing AppKit's own main-queue dismissal work.
// Run-loop blocks allow that reentrancy and still defer until tracking unwinds.
void queuePopup(dispatch_block_t block){
    CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,block);
    CFRunLoopWakeUp(CFRunLoopGetMain());
}
constexpr short wakeSubtype=0x4d35;
bool ourTrackingSession(id tracking);
void cancelPopup(){
    if(!session.menu)return;
    // The independent presentation has no native main-menu parent. Its public
    // cancellation now ends the correct AppKit session without private teardown.
    nativeMenuEvents::cancelPresentation(session.menu);
    if(!session.woken){
        session.woken=true;
        [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
            windowNumber:0 context:nil subtype:wakeSubtype data1:(NSInteger)&session data2:0] atStart:NO];
    }
}
void dropPopupWake(){
    if(!session.woken)return;
    session.woken=false;NSMutableArray<NSEvent *> *others=[NSMutableArray new];
    while(NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskApplicationDefined untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES])
        if(event.subtype!=wakeSubtype || event.data1!=(NSInteger)&session)[others addObject:event];
    for(NSEvent *event in others.reverseObjectEnumerator)[NSApp postEvent:event atStart:YES];
}
// Switching menus: cancelling the open popup closes its window (-close on its
// NSPopupMenuWindow; every popup gets a new window) a few milliseconds before AppKit
// orders the next one in, so a frame could show neither. Both changes reach the
// screen about 30 ms after AppKit makes them, in order (scripts/menu-window-probe.m).
// During a switch the closes are held, and run when AppKit makes the next popup
// visible (-[NSPopupMenuWindow _setVisible:]): the new popup and the old one's
// removal then land in the same frame, translucency intact.
struct CloseHold {
    IMP close=nullptr,visible=nullptr;
    NSMutableArray<NSWindow *> *windows; // held, in close order; nil when no switch is pending
    bool holding=false;
    CFRunLoopTimerRef timer=nullptr; // releases when no popup shows
    unsigned long switches=0,shown=0,early=0; // holds; released with the next popup, or without
} closeHold;
void releaseClosed(){
    if(closeHold.timer){CFRunLoopTimerInvalidate(closeHold.timer);CFRelease(closeHold.timer);closeHold.timer=nullptr;}
    closeHold.holding=false;
    NSArray<NSWindow *> *windows=closeHold.windows;closeHold.windows=nil;
    for(NSWindow *window in windows)((void(*)(id,SEL))closeHold.close)(window,@selector(close));
}
void heldClose(NSWindow *self,SEL selector){
    if(closeHold.holding){[closeHold.windows addObject:self];return;}
    ((void(*)(id,SEL))closeHold.close)(self,selector);
}
void shownPopup(NSWindow *self,SEL selector,BOOL visible){
    ((void(*)(id,SEL,BOOL))closeHold.visible)(self,selector,visible);
    if(visible && closeHold.holding && closeHold.windows.count && ![closeHold.windows containsObject:self]){
        ++closeHold.shown;releaseClosed();
    }
}
// Overrides -close and -_setVisible: on NSPopupMenuWindow only.
bool hookPopupWindows(){
    if(closeHold.close)return true;
    Class popup=objc_getClass("NSPopupMenuWindow");
    SEL setVisible=sel_registerName("_setVisible:");
    Method close=popup?class_getInstanceMethod(popup,@selector(close)):nullptr;
    Method own=nullptr;unsigned count=0;
    Method *methods=popup?class_copyMethodList(popup,&count):nullptr;
    for(unsigned i=0;i<count;++i)if(method_getName(methods[i])==setVisible)own=methods[i];
    free(methods);
    if(!close || strcmp(method_getTypeEncoding(close),"v16@0:8") || !own || strcmp(method_getTypeEncoding(own),"v20@0:8B16"))return false;
    closeHold.visible=method_setImplementation(own,(IMP)shownPopup);
    closeHold.close=method_getImplementation(close);
    if(!class_addMethod(popup,@selector(close),(IMP)heldClose,"v16@0:8"))
        closeHold.close=method_setImplementation(class_getInstanceMethod(popup,@selector(close)),(IMP)heldClose);
    return true;
}
void holdClosing(){
    if(closeHold.holding || !hookPopupWindows())return;
    closeHold.windows=[NSMutableArray new];closeHold.holding=true;++closeHold.switches;
    // No popup within 100 ms: close anyway, whatever the cause.
    closeHold.timer=CFRunLoopTimerCreateWithHandler(nullptr,CFAbsoluteTimeGetCurrent()+0.1,0,0,0,^(CFRunLoopTimerRef){
        CFRelease(closeHold.timer);closeHold.timer=nullptr;
        if(closeHold.holding){++closeHold.early;releaseClosed();}
    });
    CFRunLoopAddTimer(CFRunLoopGetMain(),closeHold.timer,kCFRunLoopCommonModes);
}
unsigned long rebuilds, lines, draws, observing;
// A panel press's timeline (systemUptime, as the press event's timestamp): delivered
// when its queued open starts, prepared when the menu is handed to AppKit.
struct OpenTiming {double pressed=-1, delivered=0, deliveryMs=-1, prepareMs=-1, totalMs=-1, maxMs=0; unsigned long opens=0;} timing;
void retireNativeTitles(bool on){
    if(on){if(!nativeTitles::start())throw std::runtime_error("Native title producer retirement unavailable; integrated replacement cannot start.");}
    else nativeTitles::restore();
}
void scheduleRebuild();
void drawClock(CGContextRef context,NSRect bounds,NSRect dirty);
void buildClock();
void scheduleClock();
void clockEvent();
bool mouseTrackingEvent(id,NSEvent *);
bool keyTrackingEvent(id,NSEvent *);
bool downTrackingEvent(id,NSEvent *);
void beginTracking(id);
bool cancelTrackingMenu(id);
// Integrated: the panel host draws the titles. Each Space target is a windowless source
// (menu-sources.c) whose view keeps the model and opens the menus at the pushed slot.
struct mak4_menu_sources sources;
}

@interface MAK4_BAR_VIEW : NSView {
@public
    Model entries;
    NSRect screenFrame;
    uint32_t source; // integrated (remote): its menu-sources.c entry; no window
    BOOL remote;
    BOOL attached;
}
@property NSColor *selection;
@property NSString *panelAssets;
@property (nonatomic) NSInteger hovered;
@property (copy) NSArray *elements;
- (void)adopt:(const Model &)model;
- (void)detach;
- (void)invoke:(NSUInteger)index;
- (void)openIndex:(NSInteger)index;
- (NSInteger)indexAtScreenPoint:(NSPoint)point;
@end

static const Entry *entryAt(MAK4_BAR_VIEW *view, NSInteger index){
    if(!view || !view->entries || index<0 || (size_t)index>=view->entries->size())return nullptr;
    return &(*view->entries)[(size_t)index];
}
// A remote view's slot on the host's panel; empty when the host does not show it.
static NSRect hostedFrame(MAK4_BAR_VIEW *view){
    const struct mak4_menu_source *source=view && view->remote?mak4_menu_sources_find(&sources,view->source):nullptr;
    return source?NSRectFromCGRect(source->slot):NSZeroRect;
}
static CGFloat popupEdge(MAK4_BAR_VIEW *view){
    const struct mak4_menu_source *source=view && view->remote?mak4_menu_sources_find(&sources,view->source):nullptr;
    return source?source->popup:NAN;
}

@interface MAK4_BAR_ITEM : NSAccessibilityElement {
@public
    __weak MAK4_BAR_VIEW *view;
    NSInteger index;
}
@end
@implementation MAK4_BAR_ITEM
- (BOOL)isAccessibilityElement {return YES;}
- (NSAccessibilityRole)accessibilityRole {return NSAccessibilityMenuBarItemRole;}
- (id)accessibilityParent {return view;}
- (NSString *)accessibilityLabel {const Entry *entry=entryAt(view,index);return entry?entry->title:nil;}
- (NSString *)accessibilityTitle {return self.accessibilityLabel;}
- (BOOL)isAccessibilityEnabled {const Entry *entry=entryAt(view,index);return entry && entry->item.enabled;}
- (BOOL)isAccessibilitySelected {MAK4_BAR_VIEW *owner=view;return owner && session.view==owner && session.index==index;}
// Derived on every query so the frame follows the panel when it moves.
- (NSRect)accessibilityFrame {
    MAK4_BAR_VIEW *owner=view;const Entry *entry=entryAt(owner,index);
    if(!entry)return NSZeroRect;
    if(owner->remote){
        NSRect frame=hostedFrame(owner);
        if(NSIsEmptyRect(frame))return NSZeroRect;
        return NSOffsetRect(entry->rect,frame.origin.x,frame.origin.y);
    }
    if(!owner.window)return NSZeroRect;
    return [owner.window convertRectToScreen:[owner convertRect:entry->rect toView:nil]];
}
// AX requests must not wait for the menu's nested tracking loop, so the open is queued.
// The newest press wins, and AXCancel withdraws a press that has not opened yet.
- (BOOL)accessibilityPerformPress {
    MAK4_BAR_VIEW *owner=view;const Entry *entry=entryAt(owner,index);
    if(!entry || !entry->item.enabled || (menuSpaces::target(owner.window).space && !owner.window.onActiveSpace))return NO;
    unsigned long token=++session.generation;session.queuedView=owner;session.queued=index;
    __weak MAK4_BAR_VIEW *weakView=owner;NSInteger target=index;
    queuePopup(^{
        if(token!=session.generation)return;
        session.queuedView=nil;session.queued=-1;
        [weakView openIndex:target];
    });
    return YES;
}
- (BOOL)accessibilityPerformCancel {
    MAK4_BAR_VIEW *owner=view;
    if(owner && session.queuedView==owner && session.queued==index){
        ++session.generation;session.queuedView=nil;session.queued=-1;return YES;
    }
    if(![self isAccessibilitySelected] || !session.menu)return NO;
    session.pendingView=nil;session.pending=-1;
    cancelPopup();return YES;
}
@end

@implementation MAK4_BAR_VIEW
- (instancetype)initWithFrame:(NSRect)frame {
    if((self=[super initWithFrame:frame])){
        _hovered=-1;
        self.accessibilityRole=NSAccessibilityGroupRole;
        self.accessibilityLabel=@"mak4 application menus";
        [NSApp addObserver:self forKeyPath:@"mainMenu" options:0 context:&mainMenuKey];
        attached=YES;++observing;
    }
    return self;
}
- (void)dealloc {[self detach];}
// Exact teardown: removing KVO twice throws, so the flag guards it.
- (void)detach {
    if(attached){[NSApp removeObserver:self forKeyPath:@"mainMenu" context:&mainMenuKey];attached=NO;--observing;}
    for(NSTrackingArea *area in self.trackingAreas)if(area.owner==self)[self removeTrackingArea:area];
    self.elements=nil;entries.reset();_hovered=-1;
}
- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
    if(context==&mainMenuKey){scheduleRebuild();return;}
    [super observeValueForKeyPath:key ofObject:object change:change context:context];
}
- (void)adopt:(const Model &)model {
    if(!attached)return;
    if(entries==model){self.needsDisplay=YES;return;}
    Model previous=entries;
    bool sameItems=previous && previous->size()==model->size();
    for(size_t i=0;sameItems && i<model->size();++i)sameItems=(*previous)[i].item==(*model)[i].item;
    bool changed=!sameItems;
    for(size_t i=0;!changed && i<model->size();++i)changed=![(*previous)[i].title isEqual:(*model)[i].title];
    entries=model;
    // Preserve AX identity by menu-item identity, including inserts and reordering.
    NSUInteger count=model->size();
    if(!sameItems){
        NSMapTable *known=[NSMapTable mapTableWithKeyOptions:NSPointerFunctionsStrongMemory|NSPointerFunctionsObjectPointerPersonality valueOptions:NSPointerFunctionsStrongMemory];
        if(previous)for(NSUInteger i=0;i<self.elements.count && i<previous->size();++i){
            MAK4_BAR_ITEM *element=self.elements[i];[known setObject:element forKey:(*previous)[i].item];
            element->index=-1;
        }
        NSMutableArray *elements=[NSMutableArray arrayWithCapacity:count];
        for(NSUInteger i=0;i<count;++i){
            MAK4_BAR_ITEM *element=[known objectForKey:(*model)[i].item] ?: [MAK4_BAR_ITEM new];
            element->view=self;element->index=(NSInteger)i;
            [elements addObject:element];
        }
        self.elements=elements;
    }
    if(_hovered>=(NSInteger)count)_hovered=-1;
    [self updateTrackingAreas];
    self.needsDisplay=YES;
    if(changed)NSAccessibilityPostNotification(self,NSAccessibilityLayoutChangedNotification);
}
- (NSArray *)accessibilityChildren {if(menuSpaces::target(self.window).space && !self.window.onActiveSpace)return @[];return self.elements ?: @[];}
- (id)accessibilityHitTest:(NSPoint)point {
    NSInteger index=[self indexAtScreenPoint:point];
    return index>=0 && (NSUInteger)index<self.elements.count ? self.elements[(NSUInteger)index] : self;
}
- (BOOL)isFlipped { return NO; }
// Transparent: the panel background below is Plasma's single shared one.
- (BOOL)isOpaque { return NO; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event;return YES; }
// One area per entry: events arrive only at item boundaries instead of on every mouse move.
- (void)updateTrackingAreas {
    for(NSTrackingArea *area in self.trackingAreas)if(area.owner==self)[self removeTrackingArea:area];
    if(attached && entries)for(size_t i=0;i<entries->size();++i)
        [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:(*entries)[i].rect options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways owner:self userInfo:@{@"index":@(i)}]];
    [super updateTrackingAreas];
    if(self.window.visible && self.window.onActiveSpace)
        self.hovered=[self indexAtScreenPoint:NSEvent.mouseLocation];
}
- (void)setHovered:(NSInteger)hovered {
    if(hovered==_hovered)return;
    if(const Entry *entry=entryAt(self,_hovered))[self setNeedsDisplayInRect:entry->rect];
    _hovered=hovered;
    if(const Entry *entry=entryAt(self,_hovered))[self setNeedsDisplayInRect:entry->rect];
}
- (void)drawRect:(NSRect)dirty {
    CGContextRef context=NSGraphicsContext.currentContext.CGContext;
    CGContextSaveGState(context);
    CGContextSetTextMatrix(context,CGAffineTransformIdentity);
    if(entries)for(size_t i=0;i<entries->size();++i){
        const Entry &entry=(*entries)[i];
        if(!NSIntersectsRect(entry.rect,dirty))continue;
        bool highlighted=entry.item.enabled && ((session.view==self && session.index==(NSInteger)i) || (NSInteger)i==_hovered);
        CGContextSetAlpha(context,entry.item.enabled?1:0.45);
        CGContextSetTextPosition(context,entry.rect.origin.x+6,round((self.bounds.size.height-entry.ascent-entry.descent)/2+entry.descent));
        // The tray applets' Icon.active brightening for hover/down, with no box.
        CTLineDraw(highlighted?entry.highlightedLine:entry.line,context);
    }
    // A disabled menu title must not dim the separate Digital Clock applet.
    CGContextSetAlpha(context,1);
    drawClock(context,self.bounds,dirty);
    CGContextRestoreGState(context);++draws;
}
- (NSInteger)indexAt:(NSPoint)point {
    if(entries)for(size_t i=0;i<entries->size();++i)if(NSPointInRect(point,(*entries)[i].rect))return (NSInteger)i;
    return -1;
}
- (NSInteger)indexAtScreenPoint:(NSPoint)point {
    if(!attached)return -1;
    if(remote){
        NSRect frame=hostedFrame(self);
        return NSIsEmptyRect(frame)?-1:[self indexAt:NSMakePoint(point.x-frame.origin.x,point.y-frame.origin.y)];
    }
    if(!self.window)return -1;
    return [self indexAt:[self convertPoint:[self.window convertPointFromScreen:point] fromView:nil]];
}
- (void)mouseEntered:(NSEvent *)event {
    self.hovered=[event.trackingArea.userInfo[@"index"] integerValue];
}
- (void)mouseExited:(NSEvent *)event {
    if(self.hovered==[event.trackingArea.userInfo[@"index"] integerValue])self.hovered=-1;
}
- (void)mouseDown:(NSEvent *)event {
    NSInteger index=[self indexAt:[self convertPoint:event.locationInWindow fromView:nil]];
    if(index<0)return;
    if(session.view==self && session.index==index){session.pendingView=nil;session.pending=-1;cancelPopup();}
    // This press already closed this title's popup during tracking.
    else if(!session.view && session.closedView==self && session.closedIndex==index && event.timestamp<=session.closedAt)return;
    else [self openIndex:index];
}
- (void)mouseMoved:(NSEvent *)event {
    if(remote)self.hovered=[self indexAt:event.locationInWindow];
}
// Kept for callers that predate -openIndex:.
- (void)invoke:(NSUInteger)index {[self openIndex:(NSInteger)index];}
- (void)openIndex:(NSInteger)index {
    if(!attached || !entryAt(self,index))return;
    if(session.view){
        // A request from inside tracking: close the open menu and let the outer loop open this one.
        if(session.view==self && session.index==index)return;
        session.pendingView=self;session.pending=index;
        holdClosing();
        cancelPopup();
        return;
    }
    MAK4_BAR_VIEW *view=self;
    while(view && view->attached && entryAt(view,index)){
        session.view=view;session.index=index;session.pendingView=nil;session.pending=-1;
        session.openedAt=NSProcessInfo.processInfo.systemUptime;
        publishMenus();
        [view track:index];
        session.closedView=view;session.closedIndex=index;session.closedAt=NSProcessInfo.processInfo.systemUptime;
        dropPopupWake();
        NSWindow *closing=session.closing;session.closing=nil;
        session.view=nil;session.index=-1;
        // A queued switch keeps its title open on the panel; nothing to show in between.
        bool switching=session.pendingView && session.pendingView->attached && entryAt(session.pendingView,session.pending);
        if(!switching){if(closeHold.holding)++closeHold.early;releaseClosed();publishMenus();}
        view.hovered=[view indexAtScreenPoint:NSEvent.mouseLocation];
        [view setNeedsDisplay:YES];
        [closing orderOut:nil];[closing close];
        MAK4_BAR_VIEW *next=session.pendingView;NSInteger nextIndex=session.pending;
        session.pendingView=nil;session.pending=-1;
        view=next;index=nextIndex;
    }
}
- (void)track:(NSInteger)index {
    // Hold the model and anchor locally: opening a dynamic menu can rebuild entries.
    Model model=entries;const Entry *entry=entryAt(self,index);
    if(!entry || (!remote && !self.window))return;
    NSMenuItem *item=entry->item;NSRect rect=entry->rect;
    [NSApp.mainMenu update];
    if(!item.enabled)return;
    self.hovered=index;
    [self setNeedsDisplayInRect:rect];
    if(NSMenu *sourceMenu=item.submenu){
        [sourceMenu update];
        NSMenu *menu=[sourceMenu copy];
        session.popup=[[MAK4_POPUP_MENU alloc] initWithSource:sourceMenu display:menu];
        menu=session.popup.display;
        session.sourceMenu=sourceMenu;
        session.menu=menu;
        [menu update];
        // The location is the content frame's top-left; offset by the padding so the window
        // edge, not the first item, meets the bar. menu.size is the padded window size.
        NSRect screen=NSIsEmptyRect(screenFrame)?(self.window.screen ?: NSScreen.mainScreen).frame:screenFrame;
        CGFloat padding=popupAnchor::menuTopPadding(menu);
        NSRect slot=hostedFrame(self);CGFloat edge=popupEdge(self);
        bool topPanel=NSMidY(remote?slot:self.window.frame)>=NSMidY(screen);
        NSPoint anchor=NSMakePoint(NSMinX(rect),NSMinY(rect)-padding);
        if(!topPanel)anchor.y=NSMaxY(rect)+menu.size.height-padding;
        if(remote){anchor.x+=slot.origin.x;anchor.y+=slot.origin.y;}
        if(remote && !std::isnan(edge))anchor=popupAnchor::menuLocation(menu,anchor.x,edge,topPanel);
        nativeMenuEvents::install(mouseTrackingEvent,keyTrackingEvent,beginTracking,cancelTrackingMenu,downTrackingEvent);
        if(timing.pressed>=0){
            double shown=NSProcessInfo.processInfo.systemUptime;
            timing.deliveryMs=(timing.delivered-timing.pressed)*1000;timing.prepareMs=(shown-timing.delivered)*1000;
            timing.totalMs=(shown-timing.pressed)*1000;timing.maxMs=std::max(timing.maxMs,timing.totalMs);
            ++timing.opens;timing.pressed=-1;
        }
        @try {[menu popUpMenuPositioningItem:nil atLocation:anchor inView:remote?nil:self];}
        @finally {nativeMenuEvents::remove();session.menu=nil;session.sourceMenu=nil;session.tracker=nil;session.popup=nil;}
    }else if(NSMenu *menu=item.menu){
        // Goes through NSMenu so NSMenuWillSendAction/DidSendAction observers still fire.
        NSInteger position=[menu indexOfItem:item];
        if(position>=0)[menu performActionForItemAtIndex:position];
    }
}
@end

namespace {
NSMutableArray<NSPanel *> *panels; // nonintegrated bars
NSMutableArray<MAK4_BAR_VIEW *> *sourceViews; // integrated: one windowless view per source
std::string spaceWindowKey;
NSMutableArray *observers;
NSMutableArray *appearanceObservers; // workspace notifications, on their own centre
NSDictionary *configuration;
NSFont *font;
NSColor *foreground;
CGFloat height, start, end; // the frame's thickness; the menu start and the right content inset
menuSurface::Background background; // only in the backgroundOwner
Model model;
bool installed, flushPending;
// Integrated panel (bar.json "integrated"): the panel host places tasks before
// the menus, so each window covers only the menu region and its right edge is
// announced as content width. Sandboxed owners post an object string.
bool integrated;
NSString *publishedMenus;
CGFloat menuEnd();
// The panel draws each Space's titles itself from these entries (panel-host.mm); a press there
// comes back as remote-open, and the menu opens from this process at the pushed slot.
void publishMenus(bool retiring){
    if(!integrated)return;
    NSMutableArray *titles=[NSMutableArray new];
    if(!retiring && model)for(const Entry &entry:*model)
        [titles addObject:@{@"title":entry.title ?: @"",@"x":@(NSMinX(entry.rect)),@"width":@(NSWidth(entry.rect)),@"enabled":@(entry.item.enabled)}];
    NSMutableArray *surfaces=[NSMutableArray new];
    if(!retiring)for(MAK4_BAR_VIEW *view in sourceViews){
        const struct mak4_menu_source *source=mak4_menu_sources_find(&sources,view->source);
        if(!source)continue;
        NSRect slot=hostedFrame(view);
        [surfaces addObject:@{@"window":@(source->id),@"port":remoteSurface::ownPort(),
            @"target":@(source->key),@"width":@(std::max(1.0,(double)ceil(menuEnd()))),
            @"height":@(NSIsEmptyRect(slot)?NSHeight(view.frame):NSHeight(slot)),@"inset":@(start),@"titles":titles,
            @"open":@(session.view==view?session.index:-1)}];
    }
    NSString *message=remoteSurface::encode(@{@"pid":@(getpid()),@"end":@(retiring?-1:menuEnd()),@"surfaces":surfaces});
    if(![publishedMenus isEqual:message]){publishedMenus=message;
        remoteSurface::publish(@"menu",message);}
}
bool overviewActive;

// The front app of each Space (target key -> pid), from the panel host (panel-host.mm recordFront).
std::map<std::string,pid_t> fronts;
double currentReveal();
CGFloat menuEnd(){return model && !model->empty()?NSMaxX(model->back().rect):start;}
void announce(bool retiring=false){
    if(!integrated)return;
    publishMenus(retiring);
    NSString *object=[NSString stringWithFormat:@"%d %.2f",getpid(),retiring?-1.0:(double)menuEnd()];
    remoteSurface::announce(object);
}
// Fullscreen menu-bar reveal. Admission re-checks the
// analyzed encodings of +[NSCGSSpace addMenuBarRevealChangedNotificationHandler:]
// (v24@0:8@?16) and +[NSMenuBarPresentationInstance _getReveal:fullScreenRevealPtr:]
// (v32@0:8^d16^d24). AppKit's observer block (descriptor v16@?0@"NSNotification"8)
// reads userInfo "space" (unsignedIntegerValue) and "reveal" (doubleValue) and calls
// the registered handler as (block, x1=space, d0=reveal) inside its own
// CATransaction (disassembled __57+[NSCGSSpace ...]_block_invoke, macOS 14.5).
// The observer descriptor is NOT the handler type: retaining x1 crashed LibreWolf.
typedef void (^RevealHandler)(NSUInteger space,double reveal);
unsigned long reveals,fractionalReveals;
unsigned long attributedTitles; // menu titles an app supplied as attributed strings
unsigned long nativeRevealEvents,lastRevealSpace;
menuReveal::State revealState;
struct Mak4MenuSignal revealSignal;
bool revealAdmitted(){
    Class space=objc_getClass("NSCGSSpace"),presentation=objc_getClass("NSMenuBarPresentationInstance");
    Method add=space?class_getClassMethod(space,sel_registerName("addMenuBarRevealChangedNotificationHandler:")):nullptr;
    Method get=presentation?class_getClassMethod(presentation,sel_registerName("_getReveal:fullScreenRevealPtr:")):nullptr;
    return add && get && !strcmp(method_getTypeEncoding(add),"v24@0:8@?16") && !strcmp(method_getTypeEncoding(get),"v32@0:8^d16^d24");
}
// Whether the native bar is currently revealed over this app's fullscreen Space.
double fullScreenReveal(){
    double user=0,full=0;if(!revealState.enabled || !revealAdmitted())return 0;
    ((void(*)(id,SEL,double *,double *))objc_msgSend)(objc_getClass("NSMenuBarPresentationInstance"),sel_registerName("_getReveal:fullScreenRevealPtr:"),&user,&full);
    // Follow the native menu on the wall Space, rather than the independently
    // revealed toolbar/content tile used by AppKit's companion controller.
    return nativePresentation::spaceReveal(nativePresentation::fullscreenWallSpace(NSScreen.mainScreen),full);
}
bool fullScreenApp(){return nativePresentation::fullscreen([NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]);}
double currentReveal(){return revealState.reveal(integrated,fullScreenApp());}
void revealChanged(double reveal);
void watchReveal(){
    static bool registered;
    if(!revealState.enabled || registered || !revealAdmitted())return;
    registered=true;
    RevealHandler handler=^(NSUInteger space,double amount){
        ++nativeRevealEvents;lastRevealSpace=space;
        // The host validates the wall and reads its current amount. The owner
        // only wakes it, without a topology query or geometry decision.
        if(installed && integrated && NSApp.active){
            revealChanged(amount);
        }
    };
    ((void(*)(id,SEL,id))objc_msgSend)(objc_getClass("NSCGSSpace"),sel_registerName("addMenuBarRevealChangedNotificationHandler:"),handler);
}
MAK4_BAR_VIEW *sourceView(uint32_t id){
    for(MAK4_BAR_VIEW *view in sourceViews)if(view->source==id)return view;
    return nil;
}
// The integrated source and title under a screen point (menu-sources.c); -1 for none.
NSInteger titleAt(NSPoint point,MAK4_BAR_VIEW **view){
    std::vector<double> x,width;
    uint32_t id=0;
    if(model)for(const Entry &entry:*model){x.push_back(NSMinX(entry.rect));width.push_back(NSWidth(entry.rect));}
    long index=mak4_menu_sources_hit(&sources,NSPointToCGPoint(point),x.data(),width.data(),x.size(),height,&id);
    *view=id?sourceView(id):nil;
    return *view?index:-1;
}
// KDE's Digital Clock on the right of the panel. The compact representation is one
// applet: its layout is kdeClock (DigitalClock.qml), its strings come from the locale.
// Lines are prepared once per minute and drawn per display, so all screens agree.
panelClock::Renderer clockState;
NSTimer *clockTimer = nil;
bool clockDirty=true;
bool ourTrackingSession(id tracking){
    if(!session.view || !session.menu)return false;
    if(tracking && tracking==session.tracker)return true;
    // _firstContextualImpl follows the item under the pointer and can be nil
    // after leaving the popup. The session's root menu remains stable throughout
    // tracking. Read the named object ivar; never depend on a fixed offset.
    Ivar root=tracking?class_getInstanceVariable(object_getClass(tracking),"_rootMenu"):nullptr;
    if(root && ivar_getTypeEncoding(root)[0]=='@' && object_getIvar(tracking,root)==session.menu)return true;
    SEL contextual=sel_registerName("_firstContextualImpl");
    if(![tracking respondsToSelector:contextual])return false;
    id impl=((id(*)(id,SEL))objc_msgSend)(tracking,contextual);
    SEL getter=sel_registerName("menu");
    return [impl respondsToSelector:getter] && ((id(*)(id,SEL))objc_msgSend)(impl,getter)==session.menu;
}
void beginTracking(id tracking){if(ourTrackingSession(tracking))session.tracker=tracking;}
bool cancelTrackingMenu(id menu){if(menu!=session.menu && ![session.popup ownsSource:menu])return false;cancelPopup();return true;}
NSPoint eventScreenPoint(NSEvent *event){
    // The event's own window (a popup, during tracking) converts it to the screen.
    return event.window?[event.window convertPointToScreen:event.locationInWindow]:NSEvent.mouseLocation;
}
bool downTrackingEvent(id tracking,NSEvent *event){
    if(!ourTrackingSession(tracking))return false;
    if(event.timestamp<session.openedAt)return true;
    NSPoint point=eventScreenPoint(event);
    MAK4_BAR_VIEW *view=nil;NSInteger index=-1;
    if(integrated)index=titleAt(point,&view);
    else for(NSPanel *panel in panels){
        if(!panel.visible || !panel.onActiveSpace || !NSPointInRect(point,panel.frame))continue;
        view=(MAK4_BAR_VIEW *)panel.contentView;index=[view indexAtScreenPoint:point];break;
    }
    if(const Entry *entry=entryAt(view,index);entry && entry->item.enabled){
        if(view==session.view && index==session.index){session.pendingView=nil;session.pending=-1;cancelPopup();}
        else [view openIndex:index];
        return true; // Do not repost this press and immediately reopen the title.
    }
    // Elsewhere on the panel (tray, tasks, clock) the host acts on the press; close at once.
    if(integrated)for(NSScreen *screen in NSScreen.screens)if(NSPointInRect(point,screen.frame) &&
        point.y>=NSMaxY(screen.frame)-height-2*kdePanel::floatingGap-1){
        session.pendingView=nil;session.pending=-1;cancelPopup();
        return true;
    }
    return false; // Popup selection and outside-click behavior remain AppKit's.
}
bool mouseTrackingEvent(id tracking,NSEvent *event){
    if(!ourTrackingSession(tracking))return false;
    NSPoint point;
    if(event.window)point=eventScreenPoint(event);
    else if(event.CGEvent){CGPoint global=CGEventGetLocation(event.CGEvent);point=NSMakePoint(global.x,NSMaxY(NSScreen.screens.firstObject.frame)-global.y);}
    else point=NSEvent.mouseLocation;
    // Root popup selection changes only on a press or explicit keyboard/AX
    // navigation. Consume movement over the bar without replacing the popup.
    if(integrated){
        MAK4_BAR_VIEW *view=nil;NSInteger index=titleAt(point,&view);
        const Entry *entry=entryAt(view,index);
        return entry && entry->item.enabled;
    }
    for(NSPanel *panel in panels){
        MAK4_BAR_VIEW *view=(MAK4_BAR_VIEW *)panel.contentView;
        if(!panel.visible || !panel.onActiveSpace || !NSPointInRect(point,panel.frame))continue;
        NSInteger index=[view indexAtScreenPoint:point];const Entry *entry=entryAt(view,index);
        if(!entry || !entry->item.enabled){view.hovered=-1;return false;}
        view.hovered=index;
        return true;
    }
    for(NSPanel *panel in panels)((MAK4_BAR_VIEW *)panel.contentView).hovered=-1;
    return false;
}
bool keyTrackingEvent(id tracking,NSEvent *event){
    if(!ourTrackingSession(tracking) || (event.keyCode!=123 && event.keyCode!=124))return false;
    NSMenuItem *selected=session.menu.highlightedItem;
    if(selected.view)return false;
    bool right=event.keyCode==124;
    if(right && selected.submenu)return false; // Native Right opens the selected nested submenu.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    if(!right && session.menu.attachedMenu)return false; // Native Left first closes an open nested submenu.
#pragma clang diagnostic pop
    MAK4_BAR_VIEW *view=session.view;if(!view->entries || view->entries->empty())return false;
    NSInteger count=view->entries->size(),step=right?1:-1;
    if(NSApp.userInterfaceLayoutDirection==NSUserInterfaceLayoutDirectionRightToLeft)step=-step;
    NSInteger next=session.index;
    for(NSInteger tried=0;tried<count;++tried){
        next=(next+step+count)%count;
        if((*view->entries)[next].item.enabled){if(next!=session.index)[view openIndex:next];return true;}
    }
    return false;
}
id source(NSMenuItem *item, bool first){
    if(item.attributedTitle.length)return item.attributedTitle;
    if(first && item.submenu)return NSRunningApplication.currentApplication.localizedName ?: item.title ?: @"";
    return item.title ?: @"";
}
// The app's own menus; the Apple menu is out of scope.
NSArray<NSMenuItem *> *representedItems(){return NSApp.mainMenu.itemArray ?: @[];}
// True when the visible top-level items still match the model, so no lines need rebuilding.
bool current(){
    if(!model)return false;
    NSArray<NSMenuItem *> *items=representedItems();NSMenuItem *application=NSApp.mainMenu.itemArray.firstObject;size_t i=0;
    for(NSMenuItem *item in items){
        if(item.hidden)continue;
        if(i>=model->size() || (*model)[i].item!=item || ![(*model)[i].source isEqual:source(item,item==application)])return false;
        ++i;
    }
    return i==model->size();
}
Model build(){
    auto entries=std::make_shared<std::vector<Entry>>();
    NSArray<NSMenuItem *> *items=representedItems();NSMenuItem *application=NSApp.mainMenu.itemArray.firstObject;
    entries->reserve(items.count);
    CGFloat x=start;
    NSColor *highlighted=appletHover::foreground(foreground);
    for(NSMenuItem *item in items){
        if(item.hidden)continue;
        id title=source(item,item==application);
        // Only the text is the app's: the panel draws every title with its own font and colour, like
        // a KDE menubar item. An attributed title's baseline offset or paragraph style would move it.
        if([title isKindOfClass:NSAttributedString.class])++attributedTitles;
        NSString *plain=[title isKindOfClass:NSAttributedString.class]?[title string]:title;
        NSMutableAttributedString *text=[[NSMutableAttributedString alloc] initWithString:plain ?: @""];
        if(text.length)[text addAttributes:@{NSFontAttributeName:font,NSForegroundColorAttributeName:foreground} range:NSMakeRange(0,text.length)];
        CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
        if(text.length)[text addAttribute:NSForegroundColorAttributeName value:highlighted range:NSMakeRange(0,text.length)];
        CTLineRef highlightedLine=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
        CGFloat ascent,descent;
        double width=CTLineGetTypographicBounds(line,&ascent,&descent,nullptr);
        // KDE's MenuDelegate padding: the menubaritem frame's hint margins, 6 on each side
        // (breeze/widgets/menubaritem.svg; the delegate's rest.margins, MenuDelegate.qml:57-60).
        // The grid's columnSpacing is 0, so rects advance by the full item width.
        NSRect rect=NSMakeRect(x,0,ceil(width)+12,height);
        entries->emplace_back(item,title,text.string,line,highlightedLine,rect,ascent,descent);x+=rect.size.width;
        ++lines;
    }
    ++rebuilds;
    return entries;
}
void layout();
// Desktop outputs persist on their own Space; fullscreen outputs start hidden.
// Integrated sources have no window: the host places and reveals their titles.
void applyReveal(){
    if(integrated)return;
    double amount=1;
    for(NSPanel *panel in panels){
        auto target=menuSpaces::target(panel);
        NSScreen *screen=target.screen ?: panel.screen ?: NSScreen.mainScreen;
        double reveal=amount;
        auto surface=menuSurface::surface(configuration,screen,target.fullscreen);
        NSRect frame=panel.frame;frame.origin.x=NSMinX(surface.frame);frame.origin.y=NSMinY(surface.frame)+menuReveal::travel(reveal,surface.thickness);
        if(!NSEqualPoints(frame.origin,panel.frame.origin))[panel setFrameOrigin:frame.origin];
        panel.alphaValue=overviewActive?0:1;
        bool owned=NSApp.active;
        if(!overviewActive && owned && reveal>0){if(!panel.visible)[panel orderFrontRegardless];}
    }
}
void revealChanged(double reveal){
    if(!revealState.enabled || !revealState.update(reveal))return;
    ++reveals;
    if(reveal>0 && reveal<1)++fractionalReveals;
    if(!installed || !integrated || !NSApp.active)return;
    if(!mak4_menu_signal_send(&revealSignal,(__bridge CFStringRef)remoteSurface::channel(@"org.mak4.panel.host"),lastRevealSpace))
        remoteSurface::announce([NSString stringWithFormat:@"%d r%llu",getpid(),(unsigned long long)lastRevealSpace]);
}
void flush(){
    flushPending=false;
    if(!installed)return;
    bool rebuilt=!current();
    if(rebuilt)model=build();
    for(NSPanel *panel in panels)[(MAK4_BAR_VIEW *)panel.contentView adopt:model];
    for(MAK4_BAR_VIEW *view in sourceViews)[view adopt:model];
    if(rebuilt && integrated)publishMenus();
    if(rebuilt && NSApp.active)announce();
    if(integrated)retireNativeTitles(true); // a rebuilt menu bar may bring new views
}
// Apps that rebuild menus post one notification per item; collapse them into one pass.
void scheduleRebuild(){
    if(!NSThread.isMainThread){dispatch_async(dispatch_get_main_queue(),^{scheduleRebuild();});return;}
    if(flushPending)return;
    flushPending=true;
    CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{flush();});
    CFRunLoopWakeUp(CFRunLoopGetMain());
}
void visibility(bool active){
    if(integrated){
        auto wanted=menuSpaces::targets();
        if(!wanted.empty() && menuSpaces::signature(wanted)!=spaceWindowKey){layout();return;}
    }
    if(active && clockState.enabled){
        if(clockDirty || floor(NSDate.date.timeIntervalSince1970/60.0)!=clockState.lastMinute)buildClock();
        scheduleClock();
    }else if(clockTimer){[clockTimer invalidate];clockTimer=nil;}
    if(active && integrated && revealState.enabled)revealState.seed(fullScreenApp(),fullScreenApp()?fullScreenReveal():1);
    // Resolve the destination Space's geometry/visibility before ordering a
    // previously hidden window in. Showing its previous desktop frame first
    // exposes the floating bar briefly during fullscreen activation.
    if(integrated){applyReveal();if(active)retireNativeTitles(true);}
    for(NSPanel *panel in panels){
        if(active){[panel.contentView setNeedsDisplay:YES];if(!integrated && currentReveal()>0)[panel orderFrontRegardless];}
        else if(!integrated)[panel orderOut:nil];
    }
    if(active)announce();
}
void dispose(NSPanel *panel){
    MAK4_BAR_VIEW *view=(MAK4_BAR_VIEW *)panel.contentView;
    if([view isKindOfClass:MAK4_BAR_VIEW.class])[view detach];
    panel.identifier=nil;
    // The tracked panel is closed by -openIndex: once the popup has returned.
    if(session.view && session.view==view){session.closing=panel;cancelPopup();}
    else {[panel orderOut:nil];[panel close];}
}
// A source's open menu closes; -openIndex: releases the view once tracking returns.
void disposeSource(MAK4_BAR_VIEW *view){
    [view detach];
    if(session.view && session.view==view)cancelPopup();
}
void releaseClock(){clockState.clear();clockState.setFont(nullptr);clockState.setForeground(nullptr);}
void buildClock(){clockState.setFont((__bridge CTFontRef)font);clockState.setForeground(foreground.CGColor);clockState.build();clockDirty=false;}
// One timer to the next minute boundary; the clock only changes then (DigitalClock.qml uses a
// Timer capped at the next minute, 431-435). Rebuilt and rescheduled on every fire.
void scheduleClock(){
    if(clockTimer){[clockTimer invalidate];clockTimer=nil;}
    if(!installed || !clockState.enabled || !NSApp.active)return;
    NSDate *now=NSDate.date;
    NSTimeInterval next=floor(now.timeIntervalSince1970/60.0)*60.0+60.0;
    clockTimer=[NSTimer timerWithTimeInterval:std::max(0.05,next-now.timeIntervalSince1970) repeats:NO block:^(NSTimer *timer){
        (void)timer;
        if(!installed || !NSApp.active)return;
        NSDate *fired=NSDate.date;
        if(floor(fired.timeIntervalSince1970/60.0)!=clockState.lastMinute){buildClock();for(NSPanel *panel in panels)[panel.contentView setNeedsDisplay:YES];}
        scheduleClock();
    }];
    clockTimer.tolerance=1;
    [NSRunLoop.mainRunLoop addTimer:clockTimer forMode:NSRunLoopCommonModes];
}
void clockEvent(){
    clockDirty=true;
    if(!installed || !clockState.enabled || !NSApp.active)return;
    buildClock();scheduleClock();
    for(NSPanel *panel in panels)[panel.contentView setNeedsDisplay:YES];
}
void drawClock(CGContextRef context,NSRect bounds,NSRect dirty){
    const double menuWidth=model && !model->empty()?NSMaxX(model->back().rect)-start:0;
    auto allocation=mak4_row_layout(NSWidth(bounds)-start-end,{menuWidth,0,0,clockState.content.width});
    if(allocation.fits)clockState.draw(context,bounds,dirty,end);
}

// One windowless view per Space target, keyed through menu-sources.c so the host's
// slots and source ids survive a relayout.
void layoutSources(const std::vector<menuSpaces::Target> &targets){
    std::vector<std::string> keys;std::vector<const char *> names;std::vector<CGRect> screens;
    for(const auto &target:targets){keys.push_back(target.key());screens.push_back(NSRectToCGRect(target.screen.frame));}
    for(const auto &key:keys)names.push_back(key.c_str());
    // This runs in the owner app: on allocation failure the previous sources stay.
    if(mak4_menu_sources_sync(&sources,names.data(),screens.data(),names.size())<0)return;
    NSMutableArray<MAK4_BAR_VIEW *> *previous=sourceViews ?: [NSMutableArray new];
    sourceViews=[NSMutableArray new];
    for(size_t i=0;i<sources.n;++i){
        const struct mak4_menu_source *source=&sources.v[i];
        auto surface=menuSurface::surface(configuration,targets[i].screen,targets[i].fullscreen);
        MAK4_BAR_VIEW *view=nil;
        for(MAK4_BAR_VIEW *candidate in previous)if(candidate->source==source->id){view=candidate;break;}
        if(view)[previous removeObjectIdenticalTo:view];
        else {
            view=[[MAK4_BAR_VIEW alloc] initWithFrame:NSZeroRect];
            view->remote=YES;view->source=source->id;
        }
        view.frame=NSMakeRect(0,0,std::max(1.0,(double)ceil(menuEnd())),NSHeight(surface.frame));
        view->screenFrame=NSRectFromCGRect(source->screen);
        [view adopt:model];[sourceViews addObject:view];
    }
    for(MAK4_BAR_VIEW *view in previous)disposeSource(view);
}
void layout(){
    NSMutableArray<NSPanel *> *previous=[panels mutableCopy];
    panels=[NSMutableArray new];
    std::vector<menuSpaces::Target> targets;
    if(integrated)targets=menuSpaces::targets();
    else for(NSScreen *screen in NSScreen.screens)targets.push_back({screen,0,0,0,false});
    spaceWindowKey=menuSpaces::signature(targets);
    // Plasma's applet area starts at the content inset, the same on every display.
    NSScreen *first=NSScreen.screens.firstObject;
    if(first){menuSurface::Surface s=menuSurface::surface(configuration,first);height=s.thickness;start=NSMinX(s.content)-NSMinX(s.frame);end=NSMaxX(s.frame)-NSMaxX(s.content);clockState.contentHeight=NSHeight(s.content);clockState.contentBottom=NSMinY(s.content)-NSMinY(s.frame);}
    CGFloat size=configuration[@"fontSize"]?[configuration[@"fontSize"] doubleValue]:14;
    size=std::max(8.0,std::min(32.0,(double)size));
    NSString *fontName=configuration[@"font"];
    font=fontName?[NSFont fontWithName:fontName size:size]:nil;
    if(!font)font=[NSFont menuBarFontOfSize:size];
    foreground=menuSurface::color(configuration[@"text"],NSColor.whiteColor);
    NSColor *selection=menuSurface::color(configuration[@"selection"],[NSColor colorWithSRGBRed:0.22 green:0.40 blue:0.60 alpha:1]);
    model=build();
    buildClock();
    if(integrated)layoutSources(targets);
    else for(const auto &target:targets){
        NSScreen *screen=target.screen;
        NSRect frame=menuSurface::surface(configuration,screen,target.fullscreen).frame;
        NSPanel *panel=[[MAK4_BAR_PANEL alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
        panel.identifier=@"mak4.menu-preview";panel.level=menuSurface::menuLevel;
        panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;
        panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
        panel.acceptsMouseMovedEvents=YES;
        panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorStationary;
        MAK4_BAR_VIEW *view=[[MAK4_BAR_VIEW alloc] initWithFrame:NSMakeRect(0,0,frame.size.width,height)];
        view.selection=selection;view.panelAssets=menuSurface::assets(configuration);view->screenFrame=screen.frame;
        panel.contentView=view;[view adopt:model];[panels addObject:panel];
    }
    for(NSPanel *panel in previous)dispose(panel);
    if(menuSurface::ownsBackground(configuration))background.update(configuration);
    visibility(NSApp.active);
}
void restore(bool keepPanelCache=false);
// Process-wide retire slot. Selectors are uniqued across images, so every build sees the same key.
const void *retireKey(){return (const void *)sel_registerName("mak4MenubarBarRetire");}
void (^const retireBlock)(void)=^{restore();};
void restore(bool keepPanelCache){
    releaseClosed();
    if(installed)announce(true);
    workArea::reserve(0);
    retireNativeTitles(false);
    installed=false;integrated=false;revealState={};fronts.clear();
    mak4_menu_signal_clear(&revealSignal);
    if(clockTimer){[clockTimer invalidate];clockTimer=nil;}
    releaseClock();
    panelClock::dateFormats().clear();
    nativeMenuEvents::remove();
    for(id observer in observers)[NSNotificationCenter.defaultCenter removeObserver:observer];
    observing-=observers.count;observers=nil;
    for(id observer in appearanceObservers){
        [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:observer];
        [NSDistributedNotificationCenter.defaultCenter removeObserver:observer]; // overview relay
    }
    observing-=appearanceObservers.count;appearanceObservers=nil;
    for(NSPanel *panel in panels)dispose(panel);
    for(MAK4_BAR_VIEW *view in sourceViews)disposeSource(view);
    sourceViews=nil;mak4_menu_sources_free(&sources);
    background.clear();
    panels=nil;spaceWindowKey.clear();configuration=nil;model.reset();font=nil;foreground=nil;overviewActive=false;
    if(!keepPanelCache)menuPanel::clear();
    if(objc_getAssociatedObject(NSApp,retireKey())==(id)retireBlock)
        objc_setAssociatedObject(NSApp,retireKey(),nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
void observe(NSString *name, void (^callback)(NSNotification *)){
    id token=[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
        if(installed)callback(note);
    }];
    [observers addObject:token];++observing;
}
}
extern "C" const char *mak4_menubar_bar_call(const char *command,const char *path){
    static thread_local std::string threadReply;
    std::string *response=&threadReply; // keep each injector worker's returned pointer independent
    auto action=^{
        // A press on a title the panel draws ("WINDOW INDEX TIMESTAMP"), judged like mouseDown:
        // tracking may already have acted on the same press (downTrackingEvent), which opened
        // or closed a menu after the press's timestamp. The same title closes its open menu,
        // another opens through openIndex.
        if(!strcmp(command,"remote-open")){
            NSArray<NSString *> *parts=[@(path) componentsSeparatedByString:@" "];
            if(parts.count!=3){*response="ERROR: malformed remote-open.\n";return;}
            long long source=parts[0].longLongValue;NSInteger index=parts[1].integerValue;
            NSTimeInterval pressed=parts[2].doubleValue;
            MAK4_BAR_VIEW *view=installed && integrated && source>0 && source<=UINT32_MAX?sourceView((uint32_t)source):nil;
            if(view){
                queuePopup(^{
                    if(session.view && pressed<session.openedAt)return;
                    if(!session.view && session.closedView==view && session.closedIndex==index && pressed<=session.closedAt)return;
                    if(session.view==view && session.index==index){session.pendingView=nil;session.pending=-1;cancelPopup();}
                    else {timing.pressed=pressed;timing.delivered=NSProcessInfo.processInfo.systemUptime;[view openIndex:index];}
                });
                *response="PASS: menu opening.\n";return;
            }
            *response="ERROR: no such menu source.\n";return;
        }
        // The slot of each source the host shows ([{window, frame}], screen points); a source
        // not listed has no slot to anchor its popups.
        if(!strcmp(command,"remote-layout")){
            NSArray *frames=remoteSurface::decode(@(path));
            if(![frames isKindOfClass:NSArray.class]){*response="ERROR: malformed source layout.\n";return;}
            if(installed && integrated){
                mak4_menu_sources_unplace(&sources);
                for(NSDictionary *frame in frames){
                    if(![frame isKindOfClass:NSDictionary.class] || ![frame[@"window"] isKindOfClass:NSNumber.class] ||
                       ![frame[@"frame"] isKindOfClass:NSString.class])continue;
                    long long source=[frame[@"window"] longLongValue];
                    if(source<=0 || source>UINT32_MAX)continue;
                    double popup=[frame[@"popup"] isKindOfClass:NSNumber.class]?[frame[@"popup"] doubleValue]:NAN;
                    mak4_menu_sources_place(&sources,(uint32_t)source,NSRectToCGRect(NSRectFromString(frame[@"frame"])),popup);
                }
            }
            *response="PASS: source layout applied.\n";return;
        }
        if(!strcmp(command,"restore")){restore();*response="PASS: menu preview removed; native title lifecycle restored, nativeTitleWindows="+std::to_string(nativeTitles::windowCount())+".\n";return;}
        if(!strcmp(command,"set")){
            using Call=const char *(*)(const char *,const char *);
            Call previous=(Call)dlsym(RTLD_DEFAULT,"mak4_menubar_bar_call");
            NSString *file=[[NSString stringWithUTF8String:path ?: ""] stringByAppendingPathComponent:@"bar.json"];
            NSData *data=[NSData dataWithContentsOfFile:file];NSError *error=nil;
            id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:&error]:nil;
            if(![parsed isKindOfClass:NSDictionary.class]){*response="ERROR: missing or invalid bar.json.\n";return;}
            if(parsed[@"font"] && ![parsed[@"font"] isKindOfClass:NSString.class]){*response="ERROR: invalid font.\n";return;}
            if(auto error=menuSurface::validatePanel(parsed);!error.empty()){*response=error;return;}
            if([parsed[@"integrated"] boolValue] && !nativeTitles::admitted(true)){*response="ERROR: native title producer retirement unavailable; integrated replacement not applied.\n";return;}
            // The Digital Clock is part of the replacement surface; KDE's own default is shown
            // unless the configuration switches it off.
            clockState.enabled=parsed[@"clock"]?[parsed[@"clock"] boolValue]:true;
            // Retire whichever build is live through the shared slot; dlsym only finds the first
            // loaded image, which still covers builds that predate the slot.
            void (^live)(void)=objc_getAssociatedObject(NSApp,retireKey());
            if(live && live!=retireBlock)live();
            if(previous && previous!=&mak4_menubar_bar_call)previous("restore","");
            restore(true);
            if([parsed[@"integrated"] boolValue] && !nativeTitles::start()){*response="ERROR: native title producer retirement unavailable; native titles left intact.\n";return;}
            configuration=parsed;panels=[NSMutableArray new];observers=[NSMutableArray new];installed=true;
            integrated=[parsed[@"integrated"] boolValue];
            // Windows keep clear of the panel's thickness, as under a Plasma panel.
            if(integrated){auto panel=menuSurface::panelConfig(parsed);workArea::reserve(panel.location==kdePanel::Location::Top?panel.thickness:0);}
            revealState.enabled=[parsed[@"fullscreenReveal"] boolValue]; // Opt-in; absent defaults off.
            if(integrated && revealState.enabled){
                watchReveal();
                for(NSString *name in @[NSWindowDidEnterFullScreenNotification,NSWindowDidExitFullScreenNotification])
                    observe(name,^(NSNotification *){if(NSApp.active)visibility(true);});
            }
            objc_setAssociatedObject(NSApp,retireKey(),retireBlock,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            observe(NSApplicationDidBecomeActiveNotification,^(NSNotification *){visibility(true);});
            observe(NSApplicationDidResignActiveNotification,^(NSNotification *){visibility(false);});
            observe(NSApplicationDidChangeScreenParametersNotification,^(NSNotification *){layout();});
            appearanceObservers=[NSMutableArray new];
            if(integrated){
                retireNativeTitles(true);
                observe(NSApplicationDidChangeScreenParametersNotification,^(NSNotification *){retireNativeTitles(true);});
                id spaces=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){if(installed && integrated){retireNativeTitles(true);visibility(NSApp.active);}}];
                [appearanceObservers addObject:spaces];++observing;
                id request=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.menu-request" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){
                    if(installed && integrated){publishedMenus=nil;publishMenus();if(NSApp.active)visibility(true);}
                }];
                [appearanceObservers addObject:request];++observing;
                id frontsObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.fronts" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
                    if(!installed || !integrated || ![note.object isKindOfClass:NSString.class])return;
                    std::map<std::string,pid_t> next;
                    for(NSString *part in [note.object componentsSeparatedByString:@" "]){
                        NSRange split=[part rangeOfString:@"=" options:NSBackwardsSearch];
                        if(split.location==NSNotFound)continue;
                        next[[part substringToIndex:split.location].UTF8String]=[part substringFromIndex:split.location+1].intValue;
                    }
                    if(next==fronts)return;
                    fronts=std::move(next);applyReveal();
                }];
                [appearanceObservers addObject:frontsObserver];++observing;
                id overview=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.overview" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
                    if(![note.object isEqual:@"0"] && ![note.object isEqual:@"1"])return;
                    overviewActive=[note.object isEqual:@"1"];if(overviewActive)cancelPopup();
                    if(installed && integrated)applyReveal();
                }];
                [appearanceObservers addObject:overview];++observing;
            }
            if(clockState.enabled){
                for(NSString *name in @[NSCurrentLocaleDidChangeNotification,NSSystemTimeZoneDidChangeNotification,NSSystemClockDidChangeNotification])
                    observe(name,^(NSNotification *){panelClock::dateFormats().clear();clockEvent();});
                id wake=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceDidWakeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){panelClock::dateFormats().clear();clockEvent();}];
                [appearanceObservers addObject:wake];++observing;
            }
            for(NSString *name in @[NSMenuDidAddItemNotification,NSMenuDidRemoveItemNotification,NSMenuDidChangeItemNotification])
                observe(name,^(NSNotification *note){if(note.object==NSApp.mainMenu)scheduleRebuild();});
            if(menuSurface::ownsBackground(configuration)){
                // The window server's answer for whether a window covers the panel can change
                // when another app comes forward, the Space changes, or an app is hidden or
                // quits; re-target panelOpacity then (Panel.qml:191, 142-147).
                for(NSString *name in @[NSWorkspaceDidActivateApplicationNotification,NSWorkspaceActiveSpaceDidChangeNotification,NSWorkspaceDidHideApplicationNotification,NSWorkspaceDidUnhideApplicationNotification,NSWorkspaceDidLaunchApplicationNotification,NSWorkspaceDidTerminateApplicationNotification]){
                    id token=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
                        (void)note;if(installed)background.applyAppearance(configuration);
                    }];
                    [appearanceObservers addObject:token];++observing;
                }
            }
            layout();
        }
        if(!strcmp(command,"verify") || !strcmp(command,"set")){
            *response=(installed?"PASS: ":"ERROR: ")+std::string("menu preview ")+(installed?"on":"off")+", panels="+std::to_string(panels.count)+", sources="+std::to_string(sources.n)+
                ", rebuilds="+std::to_string(rebuilds)+", lines="+std::to_string(lines)+", draws="+std::to_string(draws)+", observers="+std::to_string(observing)+
                ", mouseEvents="+std::to_string(nativeMenuEvents::mouseEvents)+", keyEvents="+std::to_string(nativeMenuEvents::keyEvents)+
                ", backgrounds="+std::to_string(background.windows.count)+", opacity="+std::to_string((int)std::lround(background.panelOpacity()*100))+"%"+", clock="+std::to_string(clockState.enabled?1:0)+
                ", clockWidth="+std::to_string((long long)llround(clockState.content.width))+", clockTimers="+std::to_string(clockTimer.valid?1:0)+", workArea="+std::to_string((long long)llround(workArea::reserved))+", integrated="+std::to_string(integrated?1:0)+", menuEnd="+std::to_string((long long)llround(menuEnd()))+", reveals="+std::to_string(reveals)+", attributedTitles="+std::to_string(attributedTitles)+
                ", nativeRevealEvents="+std::to_string(nativeRevealEvents)+", lastRevealSpace="+std::to_string(lastRevealSpace)+
                ", active="+std::to_string(NSApp.active?1:0)+", overview="+std::to_string(overviewActive?1:0)+
                ", managedSpace="+std::to_string(nativePresentation::space())+
                ", tileSpace="+std::to_string(nativePresentation::fullscreenTileSpace(NSScreen.mainScreen))+", fractionalReveals="+std::to_string(fractionalReveals)+
                ", wallSpace="+std::to_string(nativePresentation::fullscreenWallSpace(NSScreen.mainScreen))+
                ", nativeTitlesRetired="+std::to_string(nativeTitles::active?1:0)+", nativeTitleWindows="+std::to_string(nativeTitles::windowCount())+
                ", retiredTitleWindows="+std::to_string(nativeTitles::retired)+", blockedTitleCreates="+std::to_string(nativeTitles::blocked)+
                ", opens="+std::to_string(timing.opens)+", menuSwitches="+std::to_string(closeHold.switches)+", switchShown="+std::to_string(closeHold.shown)+", switchEarly="+std::to_string(closeHold.early)+", closesHeld="+std::to_string(closeHold.windows.count)+", openDeliveryMs="+std::to_string(timing.deliveryMs)+", openPrepareMs="+std::to_string(timing.prepareMs)+
                ", openTotalMs="+std::to_string(timing.totalMs)+", openMaxMs="+std::to_string(timing.maxMs)+
                ", fullScreen="+std::to_string(fullScreenApp()?1:0)+", reveal="+std::to_string(currentReveal())+".\n";
        }else *response="ERROR: unknown menu preview command.\n";
    };
    if(NSThread.isMainThread)action();else dispatch_sync(dispatch_get_main_queue(),action);
    return response->c_str();
}
#define MAK4_MENU_CONTROL_CALL mak4_menubar_bar_call
#include "control-port.hpp"
