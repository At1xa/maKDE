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
#include "reveal-state.h"
#include "hosted-panel.h"
#include "menu-accessibility.h"
#include "menu-model.h"
#include "menu-view.h"
#include "menu-session.h"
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
#include <map>
#include <string>
#include <stdexcept>
#include <vector>
#include "popup-menu.h"
#include "popup-hold.h"
@interface NSWindow (MAK4HostedMenuSource)
- (void)_setOcclusionStateIsVisible:(BOOL)visible;
@end
using Entry=Mak4MenuEntry;
using Model=NSObject *;


namespace {
auto &session=mak4_menu_session;
void publishMenus(bool retiring=false);
bool ourTrackingSession(id tracking);
void cancelPopup(){mak4_menu_session_cancel(0);}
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

static inline Mak4MenuView *viewData(NSView *view){return mak4_menu_view_data(view);}

static const Entry *entryAt(NSView *view, NSInteger index){
    if(!view || !viewData(view)->entries || index<0 || (size_t)index>=mak4_menu_model_count(viewData(view)->entries))return nullptr;
    return mak4_menu_model_entry(viewData(view)->entries,(size_t)index);
}
// A remote view's slot on the host's panel; empty when the host does not show it.
static NSRect hostedFrame(NSView *view){
    const struct mak4_menu_source *source=view && viewData(view)->remote?mak4_menu_sources_find(&sources,viewData(view)->source):nullptr;
    return source?NSRectFromCGRect(source->slot):NSZeroRect;
}
static CGFloat popupEdge(NSView *view){
    const struct mak4_menu_source *source=view && viewData(view)->remote?mak4_menu_sources_find(&sources,viewData(view)->source):nullptr;
    return source?source->popup:NAN;
}

static NSString *axLabel(NSView *view,NSInteger index){
    const Entry *entry=entryAt((NSView *)view,index);return entry?entry->title:nil;
}
static int axEnabled(NSView *view,NSInteger index){
    const Entry *entry=entryAt((NSView *)view,index);return entry && entry->item.enabled;
}
static int axSelected(NSView *view,NSInteger index){return mak4_menu_session_selected(view,index);}
static int axActive(NSView *view){return !menuSpaces::target(view.window).space || view.window.onActiveSpace;}
static int axGeometry(NSView *view,NSInteger index,Mak4MenuAXGeometry *geometry){
    auto owner=(NSView *)view;const Entry *entry=entryAt(owner,index);if(!entry)return 0;
    geometry->rect=entry->rect;geometry->remote=viewData(owner)->remote;geometry->slot=hostedFrame(owner);return 1;
}
static void axOpen(NSView *view,NSInteger index){[(NSView *)view openIndex:index];}
static int axCancel(NSView *view,NSInteger index){
    if(!axSelected(view,index) || !session.menu)return 0;
    mak4_menu_session_cancel(1);return 1;
}
static const Mak4MenuAXCalls axCalls{axLabel,axEnabled,axSelected,axActive,axGeometry,axOpen,axCancel};

static void trackView(NSView *self,NSInteger index);
static void openView(NSView *self,NSInteger index);
static void viewObserver(int delta){observing+=delta;}
static void viewClock(CGContextRef context,NSRect bounds,NSRect dirty){drawClock(context,bounds,dirty);++draws;}
static void sessionPublish(){publishMenus();}
static const Mak4MenuSessionCalls sessionCalls{trackView,sessionPublish,nativeMenuEvents::cancelPresentation};
static void viewPress(NSView *view,NSInteger index,double timestamp){
    mak4_menu_session_press(view,index,timestamp,&sessionCalls);
}
static const Mak4MenuViewCalls viewCalls{scheduleRebuild,viewObserver,viewClock,axSelected,axActive,hostedFrame,viewPress,openView};

static void openView(NSView *self,NSInteger index) {
    mak4_menu_session_open(self,index,&sessionCalls);
}
static void trackView(NSView *self,NSInteger index) {
    // Hold the model and anchor locally: opening a dynamic menu can rebuild entries.
    Model model NS_VALID_UNTIL_END_OF_SCOPE=viewData(self)->entries;
    const Entry *entry=mak4_menu_model_entry(model,(NSUInteger)index);
    if(!entry || (!viewData(self)->remote && !self.window))return;
    NSMenuItem *item=entry->item;NSRect rect=entry->rect;
    [NSApp.mainMenu update];
    if(!item.enabled)return;
    self.hovered=index;
    [self setNeedsDisplayInRect:rect];
    if(NSMenu *sourceMenu=item.submenu){
        [sourceMenu update];
        NSMenu *menu=[sourceMenu copy];
        session.popup=mak4_popup_menu_create(sourceMenu,menu);
        if(!session.popup)throw std::runtime_error("Cannot create popup menu");
        menu=mak4_popup_menu_display(session.popup);
        session.sourceMenu=sourceMenu;
        session.menu=menu;
        [menu update];
        // The location is the content frame's top-left; offset by the padding so the window
        // edge, not the first item, meets the bar. menu.size is the padded window size.
        NSRect screen=NSIsEmptyRect(viewData(self)->screenFrame)?(self.window.screen ?: NSScreen.mainScreen).frame:viewData(self)->screenFrame;
        CGFloat padding=popupAnchor::menuTopPadding(menu);
        NSRect slot=hostedFrame(self);CGFloat edge=popupEdge(self);
        bool topPanel=NSMidY(viewData(self)->remote?slot:self.window.frame)>=NSMidY(screen);
        NSPoint anchor=NSMakePoint(NSMinX(rect),NSMinY(rect)-padding);
        if(!topPanel)anchor.y=NSMaxY(rect)+menu.size.height-padding;
        if(viewData(self)->remote){anchor.x+=slot.origin.x;anchor.y+=slot.origin.y;}
        if(viewData(self)->remote && !std::isnan(edge))anchor=popupAnchor::menuLocation(menu,anchor.x,edge,topPanel);
        nativeMenuEvents::install(mouseTrackingEvent,keyTrackingEvent,beginTracking,cancelTrackingMenu,downTrackingEvent);
        if(timing.pressed>=0){
            double shown=NSProcessInfo.processInfo.systemUptime;
            timing.deliveryMs=(timing.delivered-timing.pressed)*1000;timing.prepareMs=(shown-timing.delivered)*1000;
            timing.totalMs=(shown-timing.pressed)*1000;timing.maxMs=std::max(timing.maxMs,timing.totalMs);
            ++timing.opens;timing.pressed=-1;
        }
        @try {[menu popUpMenuPositioningItem:nil atLocation:anchor inView:viewData(self)->remote?nil:self];}
        @finally {nativeMenuEvents::remove();mak4_menu_session_presentation_end();}
    }else if(NSMenu *menu=item.menu){
        // Goes through NSMenu so NSMenuWillSendAction/DidSendAction observers still fire.
        NSInteger position=[menu indexOfItem:item];
        if(position>=0)[menu performActionForItemAtIndex:position];
    }
}

namespace {
NSMutableArray<NSPanel *> *panels; // nonintegrated bars
NSMutableArray<NSView *> *sourceViews; // integrated: one windowless view per source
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
    if(!retiring && model)for(NSUInteger i=0;i<mak4_menu_model_count(model);++i){
        const Entry &entry=*mak4_menu_model_entry(model,i);
        [titles addObject:@{@"title":entry.title ?: @"",@"x":@(NSMinX(entry.rect)),@"width":@(NSWidth(entry.rect)),@"enabled":@(entry.item.enabled)}];
    }
    NSMutableArray *surfaces=[NSMutableArray new];
    if(!retiring)for(NSView *view in sourceViews){
        const struct mak4_menu_source *source=mak4_menu_sources_find(&sources,viewData(view)->source);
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
CGFloat menuEnd(){return mak4_menu_model_end(model,start);}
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
Mak4RevealState revealState;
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
double currentReveal(){return mak4_reveal_amount(&revealState, integrated, fullScreenApp());}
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
NSView *sourceView(uint32_t id){
    for(NSView *view in sourceViews)if(viewData(view)->source==id)return view;
    return nil;
}
// The integrated source and title under a screen point (menu-sources.c); -1 for none.
NSInteger titleAt(NSPoint point,NSView **view){
    std::vector<double> x,width;
    uint32_t id=0;
    if(model)for(NSUInteger i=0;i<mak4_menu_model_count(model);++i){
        const Entry &entry=*mak4_menu_model_entry(model,i);
        x.push_back(NSMinX(entry.rect));width.push_back(NSWidth(entry.rect));
    }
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
bool cancelTrackingMenu(id menu){if(menu!=session.menu && !mak4_popup_menu_owns(session.popup,menu))return false;cancelPopup();return true;}
NSPoint eventScreenPoint(NSEvent *event){
    // The event's own window (a popup, during tracking) converts it to the screen.
    return event.window?[event.window convertPointToScreen:event.locationInWindow]:NSEvent.mouseLocation;
}
bool downTrackingEvent(id tracking,NSEvent *event){
    if(!ourTrackingSession(tracking))return false;
    if(event.timestamp<session.openedAt)return true;
    NSPoint point=eventScreenPoint(event);
    NSView *view=nil;NSInteger index=-1;
    if(integrated)index=titleAt(point,&view);
    else for(NSPanel *panel in panels){
        if(!panel.visible || !panel.onActiveSpace || !NSPointInRect(point,panel.frame))continue;
        view=(NSView *)panel.contentView;index=[view indexAtScreenPoint:point];break;
    }
    if(const Entry *entry=entryAt(view,index);entry && entry->item.enabled){
        viewPress(view,index,event.timestamp);
        return true; // Do not repost this press and immediately reopen the title.
    }
    // Elsewhere on the panel (tray, tasks, clock) the host acts on the press; close at once.
    if(integrated)for(NSScreen *screen in NSScreen.screens)if(NSPointInRect(point,screen.frame) &&
        point.y>=NSMaxY(screen.frame)-height-2*MAK4_PANEL_FLOATING_GAP-1){
        mak4_menu_session_cancel(1);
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
        NSView *view=nil;NSInteger index=titleAt(point,&view);
        const Entry *entry=entryAt(view,index);
        return entry && entry->item.enabled;
    }
    for(NSPanel *panel in panels){
        NSView *view=(NSView *)panel.contentView;
        if(!panel.visible || !panel.onActiveSpace || !NSPointInRect(point,panel.frame))continue;
        NSInteger index=[view indexAtScreenPoint:point];const Entry *entry=entryAt(view,index);
        if(!entry || !entry->item.enabled){view.hovered=-1;return false;}
        view.hovered=index;
        return true;
    }
    for(NSPanel *panel in panels)((NSView *)panel.contentView).hovered=-1;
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
    NSView *view=session.view;if(!viewData(view)->entries || !mak4_menu_model_count(viewData(view)->entries))return false;
    NSInteger count=mak4_menu_model_count(viewData(view)->entries),step=right?1:-1;
    if(NSApp.userInterfaceLayoutDirection==NSUserInterfaceLayoutDirectionRightToLeft)step=-step;
    NSInteger next=session.index;
    for(NSInteger tried=0;tried<count;++tried){
        next=(next+step+count)%count;
        if(mak4_menu_model_entry(viewData(view)->entries,next)->item.enabled){if(next!=session.index)[view openIndex:next];return true;}
    }
    return false;
}
id source(NSMenuItem *item, int first){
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
        if(i>=mak4_menu_model_count(model) || mak4_menu_model_entry(model,i)->item!=item || ![mak4_menu_model_entry(model,i)->source isEqual:source(item,item==application)])return false;
        ++i;
    }
    return i==mak4_menu_model_count(model);
}
Model build(){
    Model prepared=mak4_menu_model_create(representedItems(),source,font,foreground,appletHover::foreground(foreground),start,height);
    if(!prepared)throw std::runtime_error("Cannot build menu model");
    for(NSUInteger i=0;i<mak4_menu_model_count(prepared);++i)
        if([mak4_menu_model_entry(prepared,i)->source isKindOfClass:NSAttributedString.class])++attributedTitles;
    lines+=mak4_menu_model_count(prepared);++rebuilds;
    return prepared;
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
        NSRect frame=panel.frame;frame.origin.x=NSMinX(surface.frame);frame.origin.y=NSMinY(surface.frame)+mak4_reveal_travel(reveal,surface.thickness,0,0,0);
        if(!NSEqualPoints(frame.origin,panel.frame.origin))[panel setFrameOrigin:frame.origin];
        panel.alphaValue=overviewActive?0:1;
        bool owned=NSApp.active;
        if(!overviewActive && owned && reveal>0){if(!panel.visible)[panel orderFrontRegardless];}
    }
}
void revealChanged(double reveal){
    if(!revealState.enabled || !mak4_reveal_update(&revealState, reveal))return;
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
    for(NSPanel *panel in panels)[(NSView *)panel.contentView adopt:model];
    for(NSView *view in sourceViews)[view adopt:model];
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
    if(active && integrated && revealState.enabled)mak4_reveal_seed(&revealState, fullScreenApp(),fullScreenApp()?fullScreenReveal():1);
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
    NSView *view=(NSView *)panel.contentView;
    if(mak4_menu_view_managed(view))[view detach];
    panel.identifier=nil;
    // The tracked panel is closed by -openIndex: once the popup has returned.
    mak4_menu_session_dispose(view,panel);
}
// A source's open menu closes; -openIndex: releases the view once tracking returns.
void disposeSource(NSView *view){
    [view detach];
    mak4_menu_session_dispose(view,nil);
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
    const double menuWidth=mak4_menu_model_end(model,start)-start;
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
    NSMutableArray<NSView *> *previous=sourceViews ?: [NSMutableArray new];
    sourceViews=[NSMutableArray new];
    for(size_t i=0;i<sources.n;++i){
        const struct mak4_menu_source *source=&sources.v[i];
        auto surface=menuSurface::surface(configuration,targets[i].screen,targets[i].fullscreen);
        NSView *view=nil;
        for(NSView *candidate in previous)if(viewData(candidate)->source==source->id){view=candidate;break;}
        if(view)[previous removeObjectIdenticalTo:view];
        else {
            view=mak4_menu_view_create(NSZeroRect,&viewCalls,&axCalls);
            if(!view)throw std::runtime_error("Cannot create menu view");
            viewData(view)->remote=YES;viewData(view)->source=source->id;
        }
        view.frame=NSMakeRect(0,0,std::max(1.0,(double)ceil(menuEnd())),NSHeight(surface.frame));
        viewData(view)->screenFrame=NSRectFromCGRect(source->screen);
        [view adopt:model];[sourceViews addObject:view];
    }
    for(NSView *view in previous)disposeSource(view);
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
    model=build();
    buildClock();
    if(integrated)layoutSources(targets);
    else for(const auto &target:targets){
        NSScreen *screen=target.screen;
        NSRect frame=menuSurface::surface(configuration,screen,target.fullscreen).frame;
        NSPanel *panel=mak4_hosted_panel_create(frame,nullptr);
        if(!panel)throw std::runtime_error("Cannot create hosted menu panel");
        panel.identifier=@"mak4.menu-preview";panel.level=menuSurface::menuLevel;
        panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;
        panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
        panel.acceptsMouseMovedEvents=YES;
        panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorStationary;
        NSView *view=mak4_menu_view_create(NSMakeRect(0,0,frame.size.width,height),&viewCalls,&axCalls);
        if(!view)throw std::runtime_error("Cannot create menu view");
        viewData(view)->screenFrame=screen.frame;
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
    mak4_popup_hold_remove();
    if(installed)announce(true);
    workArea::reserve(0);
    retireNativeTitles(false);
    installed=false;integrated=false;revealState={};fronts.clear();
    mak4_menu_signal_clear(&revealSignal);
    if(clockTimer){[clockTimer invalidate];clockTimer=nil;}
    releaseClock();
    clockState.clearFormats();
    nativeMenuEvents::remove();
    for(id observer in observers)[NSNotificationCenter.defaultCenter removeObserver:observer];
    observing-=observers.count;observers=nil;
    for(id observer in appearanceObservers){
        [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:observer];
        [NSDistributedNotificationCenter.defaultCenter removeObserver:observer]; // overview relay
    }
    observing-=appearanceObservers.count;appearanceObservers=nil;
    for(NSPanel *panel in panels)dispose(panel);
    for(NSView *view in sourceViews)disposeSource(view);
    sourceViews=nil;mak4_menu_sources_free(&sources);
    background.clear();
    panels=nil;spaceWindowKey.clear();configuration=nil;model=nil;font=nil;foreground=nil;overviewActive=false;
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
            NSView *view=installed && integrated && source>0 && source<=UINT32_MAX?sourceView((uint32_t)source):nil;
            if(view){
                mak4_menu_defer(^{
                    if(session.view && pressed<session.openedAt)return;
                    if(mak4_menu_session_closed(view,index,pressed))return;
                    if(session.view==view && session.index==index){mak4_menu_session_cancel(1);}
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
            void (^live)(void)=objc_getAssociatedObject(NSApp,retireKey());
            if(live && live!=retireBlock)live();
            restore(true);
            if([parsed[@"integrated"] boolValue] && !nativeTitles::start()){*response="ERROR: native title producer retirement unavailable; native titles left intact.\n";return;}
            configuration=parsed;panels=[NSMutableArray new];observers=[NSMutableArray new];installed=true;
            integrated=[parsed[@"integrated"] boolValue];
            // Windows keep clear of the panel's thickness, as under a Plasma panel.
            if(integrated){auto panel=menuSurface::panelConfig(parsed);workArea::reserve(panel.location==MAK4_PANEL_LOCATION_TOP?panel.thickness:0);}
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
                    observe(name,^(NSNotification *){clockState.clearFormats();clockEvent();});
                id wake=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceDidWakeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){clockState.clearFormats();clockEvent();}];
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
                ", opens="+std::to_string(timing.opens)+", menuSwitches="+std::to_string(mak4_popup_hold_status().switches)+", switchShown="+std::to_string(mak4_popup_hold_status().shown)+", switchEarly="+std::to_string(mak4_popup_hold_status().early)+", closesHeld="+std::to_string(mak4_popup_hold_status().count)+", openDeliveryMs="+std::to_string(timing.deliveryMs)+", openPrepareMs="+std::to_string(timing.prepareMs)+
                ", openTotalMs="+std::to_string(timing.totalMs)+", openMaxMs="+std::to_string(timing.maxMs)+
                ", fullScreen="+std::to_string(fullScreenApp()?1:0)+", reveal="+std::to_string(currentReveal())+".\n";
        }else *response="ERROR: unknown menu preview command.\n";
    };
    if(NSThread.isMainThread)action();else dispatch_sync(dispatch_get_main_queue(),action);
    return response->c_str();
}
#define MAK4_MENU_CONTROL_CALL mak4_menubar_bar_call
#include "control-port.hpp"
