#import <AppKit/AppKit.h>
#include <signal.h>
#include <cstdio>
static NSMutableArray<NSStatusItem *> *items;
static NSMutableArray<NSWindow *> *native;
static void add(){
    NSStatusItem *item=[NSStatusBar.systemStatusBar statusItemWithLength:36];
    item.button.title=@"M4";[items addObject:item];[native addObject:item.button.window];
}
static void snapshot(){
    NSMutableArray *result=[NSMutableArray new];
    for(NSUInteger i=0;i<items.count;++i){
        int number=native[i].windowNumber;const void *value=(void *)(uintptr_t)number;
        CFArrayRef ids=CFArrayCreate(nullptr,&value,1,nullptr);
        CFArrayRef descriptions=CGWindowListCreateDescriptionFromArray(ids);CFRelease(ids);
        CGRect frame=CGRectNull;
        for(NSDictionary *info in (__bridge NSArray *)descriptions)
            CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)info[(id)kCGWindowBounds],&frame);
        if(descriptions)CFRelease(descriptions);
        NSWindow *host=items[i].button.window;
        [result addObject:@{@"nativeID":@(number),@"nativeX":@(frame.origin.x),@"nativeWidth":@(frame.size.width),
            @"hostID":@(host.windowNumber),@"hostX":@(NSMinX(host.frame)),@"hostWidth":@(NSWidth(host.frame)),
            @"hosted":@([host.identifier isEqual:@"mak4.status-preview"])}];
    }
    NSData *data=[NSJSONSerialization dataWithJSONObject:result options:0 error:nil];
    fwrite(data.bytes,1,data.length,stdout);putchar('\n');fflush(stdout);
}
int main(){@autoreleasepool{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];items=[NSMutableArray new];native=[NSMutableArray new];add();
    signal(SIGUSR1,SIG_IGN);signal(SIGUSR2,SIG_IGN);
    dispatch_source_t report=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,SIGUSR1,0,dispatch_get_main_queue());
    dispatch_source_set_event_handler(report,^{snapshot();});dispatch_resume(report);
    dispatch_source_t append=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,SIGUSR2,0,dispatch_get_main_queue());
    dispatch_source_set_event_handler(append,^{add();puts("added");fflush(stdout);});dispatch_resume(append);
    puts("ready");fflush(stdout);[NSApp run];
}}
