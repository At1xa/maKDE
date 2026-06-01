// Read-only retirement evidence. Include every Space and every alpha/position:
// hidden native windows are still native production. Absence is not proof that
// the lazy producers or reveal owner have been retired.
#import <AppKit/AppKit.h>
#include "../../src/menubar/native-presentation.hpp"
#include <cerrno>
#include <cstdlib>

int main(int argc, char **argv) { @autoreleasepool {
    char *end=nullptr;
    errno=0;
    double expected=argc==2?strtod(argv[1],&end):0;
    if(argc!=2 || end==argv[1] || *end || errno ||
       !std::isfinite(expected) || expected<=0) {
        fprintf(stderr,"usage: menu-retirement-audit PANEL_HEIGHT\n");
        return 64;
    }
    NSArray *windows=CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionAll,kCGNullWindowID));
    if(!windows) { fprintf(stderr,"window inventory unavailable\n"); return 2; }
    NSMutableArray *bars=[NSMutableArray new], *slots=[NSMutableArray new];
    for(NSDictionary *window in windows) {
        NSString *owner=window[(id)kCGWindowOwnerName] ?: @"";
        NSString *name=window[(id)kCGWindowName] ?: @"";
        int layer=[window[(id)kCGWindowLayer] intValue];
        bool bar=[owner isEqual:@"Window Server"] && [name isEqual:@"Menubar"];
        // These are original system status slots on the inspected 14.5 build.
        // Other applications' layer-25 windows are deliberately not classified.
        bool slot=layer==25 && ([owner isEqual:@"Control Centre"] ||
            [owner isEqual:@"Control Center"] || [owner isEqual:@"TextInputMenuAgent"]);
        if(!bar && !slot)continue;
        NSDictionary *record=@{@"owner":owner,@"name":name,
            @"pid":window[(id)kCGWindowOwnerPID] ?: @0,
            @"window":window[(id)kCGWindowNumber] ?: @0,
            @"layer":@(layer),@"alpha":window[(id)kCGWindowAlpha] ?: NSNull.null,
            @"onscreen":window[(id)kCGWindowIsOnscreen] ?: NSNull.null,
            @"bounds":window[(id)kCGWindowBounds] ?: @{}};
        [(bar?bars:slots) addObject:record];
    }
    NSMutableArray *displays=[NSMutableArray new];
    bool heightMismatch=false, heightUnknown=false;
    for(NSScreen *screen in NSScreen.screens) {
        uint32_t display=[screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        int published=nativePresentation::menuBarHeight(display);
        heightUnknown|=published<0;
        heightMismatch|=published>=0 && fabs(published-expected)>0.01;
        [displays addObject:@{@"display":@(display),@"nativePublishedHeight":@(published),
            @"expectedPanelHeight":@(expected)}];
    }
    if(!displays.count)heightUnknown=true;
    bool observed=bars.count || slots.count;
    NSDictionary *report=@{@"nativeProductionObserved":@(observed),
        @"windowServerBars":bars,@"systemStatusSlots":slots,@"displays":displays,
        @"heightMismatch":@(heightMismatch),@"heightUnknown":@(heightUnknown),
        @"retirementVerified":@NO,@"revealOwnershipVerified":@NO,
        @"verdict":observed?@"native-production-observed":@"producer-retirement-unproven"};
    NSError *error=nil;
    NSData *data=[NSJSONSerialization dataWithJSONObject:report
        options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:&error];
    if(!data) { fprintf(stderr,"%s\n",error.description.UTF8String); return 2; }
    fwrite(data.bytes,1,data.length,stdout);fputc('\n',stdout);
    // Never report acceptance just because a window census happens to be empty.
    return 1;
} }
