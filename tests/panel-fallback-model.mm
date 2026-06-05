#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
static AXError fixtureAttribute(AXUIElementRef,CFStringRef,CFTypeRef *);
#define AXUIElementCopyAttributeValue fixtureAttribute
#include "../src/panel/panel-host.mm"
#undef AXUIElementCopyAttributeValue
#include "check.hpp"

static NSArray *fixtureItems;
static unsigned titleReads,enabledReads,geometryReads;
static AXError fixtureAttribute(AXUIElementRef element,CFStringRef attribute,CFTypeRef *value){
    id result=nil;
    if(CFEqual(attribute,kAXMenuBarAttribute))result=@{};
    else if(CFEqual(attribute,kAXChildrenAttribute))result=fixtureItems;
    else if(CFEqual(attribute,kAXTitleAttribute)){++titleReads;result=[(__bridge NSDictionary *)element objectForKey:@"title"];}
    else if(CFEqual(attribute,kAXEnabledAttribute)){++enabledReads;result=[(__bridge NSDictionary *)element objectForKey:@"enabled"];}
    else if(CFEqual(attribute,kAXPositionAttribute) || CFEqual(attribute,kAXSizeAttribute))++geometryReads;
    *value=result?CFRetain((__bridge CFTypeRef)result):nullptr;
    return result?kAXErrorSuccess:kAXErrorAttributeUnsupported;
}
int main(){@autoreleasepool{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    fixtureItems=@[@{@"title":@"Apple",@"enabled":@YES},@{@"title":@"File",@"enabled":@YES},@{@"title":@"Edit",@"enabled":@NO}];
    MAK4AXMenuView *view=[[MAK4AXMenuView alloc] initWithFrame:NSMakeRect(0,0,800,48)];
    view.font=[NSFont menuBarFontOfSize:14];view.contentLeft=10;
    [view showApplication:getpid() screen:NSZeroRect];
    NSArray *items=[view valueForKey:@"_items"];
    check::that(items.count==2 && [items[0][@"title"] isEqual:@"File"] && [items[1][@"title"] isEqual:@"Edit"],"Fallback keeps application menu order and excludes the Apple menu");
    check::that([items[0][@"enabled"] boolValue] && ![items[1][@"enabled"] boolValue],"Fallback preserves native enabled states");
    NSRect first=[items[0][@"rect"] rectValue],second=[items[1][@"rect"] rectValue];
    check::that(first.origin.x==10 && first.size.height==48 && first.size.width==ceil([@"File" sizeWithAttributes:@{NSFontAttributeName:view.font}].width)+12 && second.origin.x==NSMaxX(first) && view.menuEnd==NSMaxX(second),"Fallback uses its own font metrics, margins and contiguous hitboxes");
    check::that(titleReads==3 && enabledReads==3 && geometryReads==0,"Fallback reads title and state without native geometry IPC");
    MAK4AXMenuView *other=[[MAK4AXMenuView alloc] initWithFrame:NSMakeRect(0,0,800,32)];
    other.font=[NSFont menuBarFontOfSize:18];other.contentLeft=24;
    [other showItems:view.menuItems];
    NSArray *copies=other.menuItems;NSRect copied=[copies[0][@"rect"] rectValue];
    check::that(titleReads==3 && enabledReads==3 && copied.origin.x==24 && copied.size.height==32 && copied.size.width==ceil([@"File" sizeWithAttributes:@{NSFontAttributeName:other.font}].width)+12,"Another Space reuses native items without AX reads and computes its own geometry");
    check::that(copies[0][@"element"]==items[0][@"element"] && ![copies[1][@"enabled"] boolValue],"Space copies retain the exact action target and disabled state");
    [view clear];check::that(view.menuEnd==0 && !view.trackingAreas.count,"Clearing the fallback releases its menu slots and tracking areas");
    check::that(other.menuItems.count==2 && other.menuEnd>24,"Clearing one Space preserves another Space's menu snapshot");
    [other showItems:other.menuItems];check::that(other.menuItems.count==2,"Relayout can safely reuse the same view's snapshot");
    return check::finish("Fallback menu model");
}}
