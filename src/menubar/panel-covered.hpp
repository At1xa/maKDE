// Which panel is covered by a normal window. Panel.qml:86-121 asks TaskManager for every
// visible window of the current desktop and activity that intersects the panel's dodge
// geometry (filterHidden/filterMinimized true, RegionFilterMode.Intersect), debounces the raw
// count by 10 ms so a dialog created at the screen centre cannot flash the panel, and
// Panel.qml:191 calls the panel covered when such a window exists. KWin hands Plasma those
// window rectangles directly; macOS publishes no equivalent list, so this asks the window
// server for the on-screen windows and is only called when AppKit reports an event that can
// change them (an app is activated, hidden or quits, the Space changes, a display is
// reconfigured). Dragging a window against the panel with no such event is not seen.
#pragma once
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
namespace { namespace menuSurface {
// PanelView::dogdeGeometryByDistance (plasma-workspace/shell/panelview.cpp:760-766, 812-830):
// the panel rectangle moved `distance` px in from its own screen edge, intersected with the
// display. Panel.qml:120 passes +1 for a NormalPanel ("+1 is for overlap detection").
inline NSRect dodgeRegion(NSRect window,NSRect screen,const char *location,int distance){
    NSRect region=window;
    if(location && !std::strcmp(location,"bottom"))region.origin.y+=distance;else region.origin.y-=distance;
    return NSIntersectionRect(region,screen);
}
// True when a layer-0 window overlaps `region`. Coordinates are Cocoa's
// (origin bottom-left of the primary display); CGWindowBounds is y-down from the top of the
// primary display, so y is mirrored. The desktop, hidden, minimized and transparent windows
// are not on the list or are skipped; our own surfaces sit above layer 0.
// The caller shares one WindowServer snapshot across all displays in an update.
inline NSArray *coverageWindows(){
    return (__bridge_transfer NSArray *)CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly|kCGWindowListExcludeDesktopElements,kCGNullWindowID);
}
inline bool windowCovers(NSArray *list,NSRect region,double primaryHeight){
    if(!list || NSIsEmptyRect(region))return false;
    for(NSDictionary *info in list){
        if([info[(__bridge NSString *)kCGWindowLayer] intValue]!=0)continue; // the Dock, menu bar, our surfaces
        // A background owner can also have ordinary application windows. Filter
        // our surfaces by their layer, not by excluding the entire owner process.
        if([info[(__bridge NSString *)kCGWindowAlpha] doubleValue]<=0)continue;
        CGRect bounds=CGRectNull;
        if(!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(__bridge NSString *)kCGWindowBounds],&bounds))continue;
        NSRect frame=NSMakeRect(bounds.origin.x,primaryHeight-bounds.origin.y-bounds.size.height,bounds.size.width,bounds.size.height);
        if(NSIntersectsRect(frame,region))return true;
    }
    return false;
}
// The primary display's height, the reference both coordinate systems share.
inline double primaryHeight(){NSScreen *first=NSScreen.screens.firstObject;return first?NSMaxY(first.frame):0;}
}}
