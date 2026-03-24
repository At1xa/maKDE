// Independent menu surface. Keeps real menus in their owning process for actions.
// Native bar reservation and status windows are intentionally separate milestones.
#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include "native-events.hpp"
#include "surface-config.hpp"
#include "panel-background.hpp"
#include "clock.hpp"
#include <dlfcn.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#ifndef MAK4_BAR_VIEW
#define MAK4_BAR_VIEW MAK4BarView
#endif
#define MAK4_JOIN_INNER(a,b) a##b
#define MAK4_JOIN(a,b) MAK4_JOIN_INNER(a,b)
#define MAK4_BAR_PANEL MAK4_JOIN(MAK4_BAR_VIEW,_Panel)
#define MAK4_BAR_ITEM MAK4_JOIN(MAK4_BAR_VIEW,_Item)
@interface MAK4_BAR_PANEL : NSPanel
@end
@implementation MAK4_BAR_PANEL
- (NSRect)constrainFrameRect:(NSRect)frame toScreen:(NSScreen *)screen {(void)screen;return frame;}
@end

struct Entry {
    __strong NSMenuItem *item;
    __strong id source;      // title or attributed title the line was built from
    __strong NSString *title; // drawn text, also the accessibility label
    CTLineRef line;
    NSRect rect;
    double ascent, descent;
    Entry(NSMenuItem *i, id s, NSString *t, CTLineRef l, NSRect r, double a, double d):item(i),source(s),title(t),line(l),rect(r),ascent(a),descent(d){}
    Entry(Entry &&other) noexcept:item(other.item),source(other.source),title(other.title),line(other.line),rect(other.rect),ascent(other.ascent),descent(other.descent){other.line=nullptr;}
    Entry(const Entry &)=delete;
    Entry &operator=(const Entry &)=delete;
    ~Entry(){if(line)CFRelease(line);}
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
    __strong NSMenu *menu;
    __strong NSWindow *closing;
    __weak MAK4_BAR_VIEW *queuedView; // AXPress accepted but not yet opened
    NSInteger index=-1, pending=-1, queued=-1;
    unsigned long generation;
} session;
// AppKit menus pad only their top and bottom edges (NSMenu _hasPaddingOnEdge:); with a nil
// positioning item the location is the content frame's top-left, so the window sits this far above it.
CGFloat menuTopPadding(NSMenu *menu){
    // Verified NSContextMenuImpl: 5 pt iff _hasPaddingOnEdge:NSMaxYEdge, otherwise 0.
    SEL selector=sel_registerName("_hasPaddingOnEdge:");
    return [menu respondsToSelector:selector] && !((BOOL(*)(id,SEL,NSUInteger))objc_msgSend)(menu,selector,NSMaxYEdge)?0:5;
}
unsigned long rebuilds, lines, draws, observing;
void scheduleRebuild();
void drawClock(CGContextRef context,NSRect bounds,NSRect dirty);
bool mouseTrackingEvent(id,NSEvent *);
bool keyTrackingEvent(id,NSEvent *);
}

@interface MAK4_BAR_VIEW : NSView {
@public
    Model entries;
    NSRect screenFrame;
    BOOL attached;
}
@property NSColor *selection;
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
    if(!entry || !owner.window)return NSZeroRect;
    return [owner.window convertRectToScreen:[owner convertRect:entry->rect toView:nil]];
}
// AX requests must not wait for the menu's nested tracking loop, so the open is queued.
// The newest press wins, and AXCancel withdraws a press that has not opened yet.
- (BOOL)accessibilityPerformPress {
    MAK4_BAR_VIEW *owner=view;const Entry *entry=entryAt(owner,index);
    if(!entry || !entry->item.enabled)return NO;
    unsigned long token=++session.generation;session.queuedView=owner;session.queued=index;
    __weak MAK4_BAR_VIEW *weakView=owner;NSInteger target=index;
    dispatch_async(dispatch_get_main_queue(),^{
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
    [session.menu cancelTracking];return YES;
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
- (NSArray *)accessibilityChildren {return self.elements ?: @[];}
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
        if((NSInteger)i==_hovered){[self.selection setFill];NSRectFill(entry.rect);}
        CGContextSetAlpha(context,entry.item.enabled?1:0.45);
        CGContextSetTextPosition(context,entry.rect.origin.x+6,round((self.bounds.size.height-entry.ascent-entry.descent)/2+entry.descent));
        CTLineDraw(entry.line,context);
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
    if(!attached || !self.window)return -1;
    return [self indexAt:[self convertPoint:[self.window convertPointFromScreen:point] fromView:nil]];
}
- (void)mouseEntered:(NSEvent *)event {
    if(session.view==self)return;
    self.hovered=[event.trackingArea.userInfo[@"index"] integerValue];
}
- (void)mouseExited:(NSEvent *)event {
    if(session.view!=self && self.hovered==[event.trackingArea.userInfo[@"index"] integerValue])self.hovered=-1;
}
- (void)mouseDown:(NSEvent *)event {
    NSInteger index=[self indexAt:[self convertPoint:event.locationInWindow fromView:nil]];
    if(index>=0)[self openIndex:index];
}
// Kept for callers that predate -openIndex:.
- (void)invoke:(NSUInteger)index {[self openIndex:(NSInteger)index];}
- (void)openIndex:(NSInteger)index {
    if(!attached || !entryAt(self,index))return;
    if(session.view){
        // A request from inside tracking: close the open menu and let the outer loop open this one.
        if(session.view==self && session.index==index)return;
        session.pendingView=self;session.pending=index;
        [session.menu cancelTrackingWithoutAnimation];
        return;
    }
    MAK4_BAR_VIEW *view=self;
    while(view && index>=0){
        session.view=view;session.index=index;session.pendingView=nil;session.pending=-1;
        [view track:index];
        NSWindow *closing=session.closing;session.closing=nil;
        session.view=nil;session.index=-1;
        view.hovered=[view indexAtScreenPoint:NSEvent.mouseLocation];
        [closing orderOut:nil];[closing close];
        view=session.pendingView;index=session.pending;
        session.pendingView=nil;session.pending=-1;
        if(view && (!view->attached || !entryAt(view,index)))view=nil;
    }
}
- (void)track:(NSInteger)index {
    // Hold the model and anchor locally: opening a dynamic menu can rebuild entries.
    Model model=entries;const Entry *entry=entryAt(self,index);
    if(!entry || !self.window)return;
    NSMenuItem *item=entry->item;NSRect rect=entry->rect;
    [NSApp.mainMenu update];
    if(!item.enabled)return;
    self.hovered=index;
    if(NSMenu *menu=item.submenu){
        session.menu=menu;
        [menu update];
        // The location is the content frame's top-left; offset by the padding so the window
        // edge, not the first item, meets the bar. menu.size is the padded window size.
        NSRect screen=NSIsEmptyRect(screenFrame)?(self.window.screen ?: NSScreen.mainScreen).frame:screenFrame;
        CGFloat padding=menuTopPadding(menu);
        NSPoint anchor=NSMakePoint(NSMinX(rect),NSMinY(rect)-padding);
        if(NSMidY(self.window.frame)<NSMidY(screen))anchor.y=NSMaxY(rect)+menu.size.height-padding;
        nativeMenuEvents::install(mouseTrackingEvent,keyTrackingEvent);
        @try {[menu popUpMenuPositioningItem:nil atLocation:anchor inView:self];}
        @finally {nativeMenuEvents::remove();session.menu=nil;}
    }else if(NSMenu *menu=item.menu){
        // Goes through NSMenu so NSMenuWillSendAction/DidSendAction observers still fire.
        NSInteger position=[menu indexOfItem:item];
        if(position>=0)[menu performActionForItemAtIndex:position];
    }
}
@end

namespace {
NSMutableArray<NSPanel *> *panels;
NSMutableArray *observers;
NSMutableArray *appearanceObservers; // workspace notifications, on their own centre
NSDictionary *configuration;
NSFont *font;
NSColor *foreground;
CGFloat height, start, end; // the frame's thickness; the menu start and the right content inset
menuSurface::Background background; // only in the backgroundOwner
Model model;
bool installed, flushPending;
// KDE's Digital Clock on the right of the panel. The compact representation is one
// applet: its layout is kdeClock (DigitalClock.qml), its strings come from the locale.
// Lines are prepared once per minute and drawn per display, so all screens agree.
struct Clock {
    bool enabled = false, oneLine = false;
    double smallFont = 11, defaultFont = 13; // Qt's small/default font pixel sizes
    double contentHeight = 0, contentBottom = 0; // the panel content area the applet sits in
    CTLineRef time = nullptr, date = nullptr;
    __strong NSString *timeText = nil, *dateText = nil;
    double timeWidth = 0, dateWidth = 0, spaceAdvance = 0, separator = 0;
    double timeHeight = 0, dateHeight = 0;
    double timeAscent = 0, timeDescent = 0, dateAscent = 0, dateDescent = 0;
    NSSize content = {0, 0};
    NSTimeInterval lastMinute = -1;
} clockState;
NSTimer *clockTimer = nil;
bool ourTrackingSession(id tracking){
    if(!session.view || !session.menu)return false;
    SEL contextual=sel_registerName("_firstContextualImpl");
    if(![tracking respondsToSelector:contextual])return false;
    id impl=((id(*)(id,SEL))objc_msgSend)(tracking,contextual);
    SEL getter=sel_registerName("menu");
    return [impl respondsToSelector:getter] && ((id(*)(id,SEL))objc_msgSend)(impl,getter)==session.menu;
}
bool mouseTrackingEvent(id tracking,NSEvent *event){
    if(!ourTrackingSession(tracking))return false;
    NSPoint point;
    if(event.window)point=[event.window convertPointToScreen:event.locationInWindow];
    else if(event.CGEvent){CGPoint global=CGEventGetLocation(event.CGEvent);point=NSMakePoint(global.x,NSMaxY(NSScreen.screens.firstObject.frame)-global.y);}
    else point=NSEvent.mouseLocation;
    for(NSPanel *panel in panels){
        if(!panel.visible || !NSPointInRect(point,panel.frame))continue;
        MAK4_BAR_VIEW *view=(MAK4_BAR_VIEW *)panel.contentView;
        NSInteger index=[view indexAtScreenPoint:point];const Entry *entry=entryAt(view,index);
        if(!entry || !entry->item.enabled)return false;
        if(view!=session.view || index!=session.index)[view openIndex:index];
        return true;
    }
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
    for(NSMenuItem *item in items){
        if(item.hidden)continue;
        id title=source(item,item==application);
        NSMutableAttributedString *text=[title isKindOfClass:NSAttributedString.class]?[title mutableCopy]:[[NSMutableAttributedString alloc] initWithString:title];
        if(text.length)[text addAttributes:@{NSFontAttributeName:font,NSForegroundColorAttributeName:foreground} range:NSMakeRange(0,text.length)];
        CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
        CGFloat ascent,descent;
        double width=CTLineGetTypographicBounds(line,&ascent,&descent,nullptr);
        // KDE's MenuDelegate padding: the menubaritem frame's hint margins, 6 on each side
        // (breeze/widgets/menubaritem.svg; the delegate's rest.margins, MenuDelegate.qml:57-60).
        // The grid's columnSpacing is 0, so rects advance by the full item width.
        NSRect rect=NSMakeRect(x,0,ceil(width)+12,height);
        entries->emplace_back(item,title,text.string,line,rect,ascent,descent);x+=rect.size.width;
        ++lines;
    }
    ++rebuilds;
    return entries;
}
void flush(){
    flushPending=false;
    if(!installed)return;
    if(!current())model=build();
    for(NSPanel *panel in panels)[(MAK4_BAR_VIEW *)panel.contentView adopt:model];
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
    for(NSPanel *panel in panels){
        if(active)[panel orderFrontRegardless];else [panel orderOut:nil];
    }
}
void dispose(NSPanel *panel){
    MAK4_BAR_VIEW *view=(MAK4_BAR_VIEW *)panel.contentView;
    if([view isKindOfClass:MAK4_BAR_VIEW.class])[view detach];
    panel.identifier=nil;
    // The tracked panel is closed by -openIndex: once the popup has returned.
    if(session.view && session.view==view){session.closing=panel;[session.menu cancelTrackingWithoutAnimation];}
    else {[panel orderOut:nil];[panel close];}
}
// The clock's font keeps the menu font's family at KDE's pixel sizes (DigitalClock.qml:627-630
// sets fontHelper.font.family to Kirigami.Theme.defaultFont.family).
NSFont *clockFont(double pixel){
    NSFont *face=font?[NSFont fontWithName:font.fontName size:pixel]:nil;
    return face?:[NSFont systemFontOfSize:pixel];
}
CTLineRef clockLine(NSString *text,NSFont *face,double *width,double *ascent,double *descent){
    NSMutableAttributedString *string=[[NSMutableAttributedString alloc] initWithString:text];
    if(string.length)[string addAttributes:@{NSFontAttributeName:face,NSForegroundColorAttributeName:foreground} range:NSMakeRange(0,string.length)];
    CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)string);
    CGFloat above=0,below=0;double w=CTLineGetTypographicBounds(line,&above,&below,nullptr);
    if(width)*width=w;if(ascent)*ascent=above;if(descent)*descent=below;
    return line;
}
// One line uses fontSizeMode VerticalFit (DigitalClock.qml:290,306): shrink the font until the
// line fits the applet height. Two lines set font.pixelSize directly (188,207).
CTLineRef clockFitted(NSString *text,double pixel,double band,double *width,double *ascent,double *descent){
    CTLineRef line=clockLine(text,clockFont(pixel),width,ascent,descent);
    if(line && band>0 && *ascent+*descent>band){
        double scaled=pixel*band/(*ascent+*descent);
        CFRelease(line);
        line=clockLine(text,clockFont(scaled),width,ascent,descent);
    }
    return line;
}
void releaseClock(){
    if(clockState.time)CFRelease(clockState.time);
    if(clockState.date)CFRelease(clockState.date);
    clockState.time=clockState.date=nullptr;clockState.timeText=clockState.dateText=nil;
    clockState.timeWidth=clockState.dateWidth=clockState.spaceAdvance=clockState.separator=0;
    clockState.timeHeight=clockState.dateHeight=0;
    clockState.timeAscent=clockState.timeDescent=clockState.dateAscent=clockState.dateDescent=0;
    clockState.content=NSZeroSize;
}
void buildClock(){
    releaseClock();
    if(!clockState.enabled || clockState.contentHeight<=0)return;
    NSDate *now=NSDate.date;
    // Qt.formatTime/formatDate with the locale short formats (DigitalClock.qml:551,718); the
    // compact representation never shows seconds (showSeconds 1 is the tooltip's, 546).
    clockState.timeText=[NSDateFormatter localizedStringFromDate:now dateStyle:NSDateFormatterNoStyle timeStyle:NSDateFormatterShortStyle];
    clockState.dateText=[NSDateFormatter localizedStringFromDate:now dateStyle:NSDateFormatterShortStyle timeStyle:NSDateFormatterNoStyle];
    // The compact representation's defaults: adaptive, date shown, no time zone (the Local zone
    // with showLocalTimezone false, main.xml:9-12,22-25,106-114).
    kdeClock::Metrics metrics;
    metrics.height=clockState.contentHeight;metrics.smallFont=clockState.smallFont;metrics.defaultFont=clockState.defaultFont;
    metrics.showDate=true;metrics.timezoneVisible=false;metrics.horizontal=true;metrics.display=kdeClock::DateDisplay::Adaptive;
    kdeClock::Fonts fonts=kdeClock::fonts(metrics);
    clockState.oneLine=kdeClock::oneLine(metrics);
    clockState.timeHeight=fonts.timeHeight;clockState.dateHeight=fonts.dateHeight;
    if(clockState.oneLine){
        clockState.time=clockFitted(clockState.timeText,fonts.time,clockState.timeHeight,&clockState.timeWidth,&clockState.timeAscent,&clockState.timeDescent);
        clockState.date=clockFitted(clockState.dateText,fonts.date,clockState.dateHeight,&clockState.dateWidth,&clockState.dateAscent,&clockState.dateDescent);
        CTLineRef space=clockLine(@" ",clockFont(clockState.dateHeight),&clockState.spaceAdvance,nullptr,nullptr);
        if(space)CFRelease(space);
    }else{
        clockState.time=clockLine(clockState.timeText,clockFont(fonts.time),&clockState.timeWidth,&clockState.timeAscent,&clockState.timeDescent);
        clockState.date=clockLine(clockState.dateText,clockFont(fonts.date),&clockState.dateWidth,&clockState.dateAscent,&clockState.dateDescent);
    }
    kdeClock::Widths widths{clockState.timeWidth,0,clockState.dateWidth};
    kdeClock::Content content=kdeClock::content(metrics,fonts,widths,clockState.spaceAdvance);
    clockState.content=NSMakeSize(ceil(content.width),ceil(content.height));
    clockState.separator=content.separator;
    clockState.lastMinute=floor(now.timeIntervalSince1970/60.0);
}
// One timer to the next minute boundary; the clock only changes then (DigitalClock.qml uses a
// Timer capped at the next minute, 431-435). Rebuilt and rescheduled on every fire.
void scheduleClock(){
    if(clockTimer){[clockTimer invalidate];clockTimer=nil;}
    if(!installed || !clockState.enabled)return;
    NSDate *now=NSDate.date;
    NSTimeInterval next=floor(now.timeIntervalSince1970/60.0)*60.0+60.0;
    clockTimer=[NSTimer timerWithTimeInterval:std::max(0.05,next-now.timeIntervalSince1970) repeats:NO block:^(NSTimer *timer){
        (void)timer;
        if(!installed)return;
        NSDate *fired=NSDate.date;
        if(floor(fired.timeIntervalSince1970/60.0)!=clockState.lastMinute){buildClock();for(NSPanel *panel in panels)[panel.contentView setNeedsDisplay:YES];}
        scheduleClock();
    }];
    clockTimer.tolerance=1;
    [NSRunLoop.mainRunLoop addTimer:clockTimer forMode:NSRunLoopCommonModes];
}
void drawClock(CGContextRef context,NSRect bounds,NSRect dirty){
    if(!clockState.enabled || (!clockState.time && !clockState.date) || clockState.content.width<=0)return;
    CGFloat width=clockState.content.width,y=clockState.contentBottom,blockHeight=clockState.content.height;
    NSRect block=NSMakeRect(bounds.size.width-end-width,y,width,blockHeight);
    if(!NSIntersectsRect(block,dirty))return;
    auto baseline=[&](CGFloat bottom,CGFloat band,double ascent,double descent){
        return round(bottom+(band-ascent-descent)/2+descent);
    };
    if(!clockState.oneLine){
        // DigitalClock.qml:165-215: the time stacked above the date, both centred, the
        // largeSpacing split evenly by the centring.
        if(clockState.time){
            CGContextSetTextPosition(context,block.origin.x+round((width-clockState.timeWidth)/2),baseline(y+clockState.dateHeight,clockState.timeHeight,clockState.timeAscent,clockState.timeDescent));
            CTLineDraw(clockState.time,context);
        }
        if(clockState.date){
            CGContextSetTextPosition(context,block.origin.x+round((width-clockState.dateWidth)/2),baseline(y,clockState.dateHeight,clockState.dateAscent,clockState.dateDescent));
            CTLineDraw(clockState.date,context);
        }
    }else{
        // DigitalClock.qml:252,565-578: the date, a separator, then the time at the right.
        if(clockState.date){
            CGContextSetTextPosition(context,block.origin.x,baseline(y,blockHeight,clockState.dateAscent,clockState.dateDescent));
            CTLineDraw(clockState.date,context);
        }
        if(clockState.date && clockState.separator>0){
            CGFloat separatorHeight=0.8*blockHeight;
            CGContextSetFillColorWithColor(context,foreground.CGColor);
            CGContextFillRect(context,CGRectMake(round(block.origin.x+clockState.dateWidth+clockState.spaceAdvance+clockState.separator/2),y+(blockHeight-separatorHeight)/2,clockState.separator,separatorHeight));
        }
        if(clockState.time){
            CGContextSetTextPosition(context,block.origin.x+width-clockState.timeWidth,baseline(y,blockHeight,clockState.timeAscent,clockState.timeDescent));
            CTLineDraw(clockState.time,context);
        }
    }
}
void layout(){
    for(NSPanel *panel in panels)dispose(panel);
    [panels removeAllObjects];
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
    for(NSScreen *screen in NSScreen.screens){
        NSRect frame=menuSurface::surface(configuration,screen).frame;
        NSPanel *panel=[[MAK4_BAR_PANEL alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
        panel.identifier=@"mak4.menu-preview";panel.level=menuSurface::menuLevel;
        panel.opaque=NO;panel.backgroundColor=NSColor.clearColor;
        panel.hidesOnDeactivate=NO;panel.releasedWhenClosed=NO;panel.hasShadow=NO;
        panel.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary;
        MAK4_BAR_VIEW *view=[[MAK4_BAR_VIEW alloc] initWithFrame:NSMakeRect(0,0,frame.size.width,height)];
        view.selection=selection;view->screenFrame=screen.frame;
        panel.contentView=view;[view adopt:model];[panels addObject:panel];
    }
    if(menuSurface::ownsBackground(configuration))background.update(configuration);
    visibility(NSApp.active);
    scheduleClock();
}
void restore(bool keepPanelCache=false);
// Process-wide retire slot. Selectors are uniqued across images, so every build sees the same key.
const void *retireKey(){return (const void *)sel_registerName("mak4MenubarBarRetire");}
void (^const retireBlock)(void)=^{restore();};
void restore(bool keepPanelCache){
    installed=false;
    if(clockTimer){[clockTimer invalidate];clockTimer=nil;}
    releaseClock();
    nativeMenuEvents::remove();
    for(id observer in observers)[NSNotificationCenter.defaultCenter removeObserver:observer];
    observing-=observers.count;observers=nil;
    for(id observer in appearanceObservers)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:observer];
    appearanceObservers=nil;
    for(NSPanel *panel in panels)dispose(panel);
    background.clear();
    panels=nil;configuration=nil;model.reset();font=nil;foreground=nil;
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
        if(!strcmp(command,"restore")){restore();*response="PASS: menu preview removed; native bar unchanged.\n";return;}
        if(!strcmp(command,"set")){
            using Call=const char *(*)(const char *,const char *);
            Call previous=(Call)dlsym(RTLD_DEFAULT,"mak4_menubar_bar_call");
            NSString *file=[[NSString stringWithUTF8String:path ?: ""] stringByAppendingPathComponent:@"bar.json"];
            NSData *data=[NSData dataWithContentsOfFile:file];NSError *error=nil;
            id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:&error]:nil;
            if(![parsed isKindOfClass:NSDictionary.class]){*response="ERROR: missing or invalid bar.json.\n";return;}
            if(parsed[@"font"] && ![parsed[@"font"] isKindOfClass:NSString.class]){*response="ERROR: invalid font.\n";return;}
            if(auto error=menuSurface::validatePanel(parsed);!error.empty()){*response=error;return;}
            // The Digital Clock is part of the replacement surface; KDE's own default is shown
            // unless the configuration switches it off.
            clockState.enabled=parsed[@"clock"]?[parsed[@"clock"] boolValue]:true;
            // Retire whichever build is live through the shared slot; dlsym only finds the first
            // loaded image, which still covers builds that predate the slot.
            void (^live)(void)=objc_getAssociatedObject(NSApp,retireKey());
            if(live && live!=retireBlock)live();
            if(previous && previous!=&mak4_menubar_bar_call)previous("restore","");
            restore(true);configuration=parsed;panels=[NSMutableArray new];observers=[NSMutableArray new];installed=true;
            objc_setAssociatedObject(NSApp,retireKey(),retireBlock,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
            observe(NSApplicationDidBecomeActiveNotification,^(NSNotification *){visibility(true);});
            observe(NSApplicationDidResignActiveNotification,^(NSNotification *){visibility(false);});
            observe(NSApplicationDidChangeScreenParametersNotification,^(NSNotification *){layout();});
            for(NSString *name in @[NSMenuDidAddItemNotification,NSMenuDidRemoveItemNotification,NSMenuDidChangeItemNotification])
                observe(name,^(NSNotification *note){if(note.object==NSApp.mainMenu)scheduleRebuild();});
            if(menuSurface::ownsBackground(configuration)){
                // The window server's answer for whether a window covers the panel can change
                // when another app comes forward, the Space changes, or an app is hidden or
                // quits; re-target panelOpacity then (Panel.qml:191, 142-147).
                appearanceObservers=[NSMutableArray new];
                for(NSString *name in @[NSWorkspaceDidActivateApplicationNotification,NSWorkspaceActiveSpaceDidChangeNotification,NSWorkspaceDidHideApplicationNotification,NSWorkspaceDidUnhideApplicationNotification,NSWorkspaceDidLaunchApplicationNotification,NSWorkspaceDidTerminateApplicationNotification]){
                    id token=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
                        (void)note;if(installed)background.applyAppearance(configuration);
                    }];
                    [appearanceObservers addObject:token];
                }
            }
            layout();
        }
        if(!strcmp(command,"verify") || !strcmp(command,"set")){
            *response=(installed?"PASS: ":"ERROR: ")+std::string("menu preview ")+(installed?"on":"off")+", panels="+std::to_string(panels.count)+
                ", rebuilds="+std::to_string(rebuilds)+", lines="+std::to_string(lines)+", draws="+std::to_string(draws)+", observers="+std::to_string(observing)+
                ", mouseEvents="+std::to_string(nativeMenuEvents::mouseEvents)+", keyEvents="+std::to_string(nativeMenuEvents::keyEvents)+
                ", backgrounds="+std::to_string(background.windows.count)+", opacity="+std::to_string((int)std::lround(background.panelOpacity()*100))+"%"+", clock="+std::to_string(clockState.enabled?1:0)+
                ", clockWidth="+std::to_string((long long)llround(clockState.content.width))+".\n";
        }else *response="ERROR: unknown menu preview command.\n";
    };
    if(NSThread.isMainThread)action();else dispatch_sync(dispatch_get_main_queue(),action);
    return response->c_str();
}
#define MAK4_MENU_CONTROL_CALL mak4_menubar_bar_call
#include "control-port.hpp"
