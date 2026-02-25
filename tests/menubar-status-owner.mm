// Disposable live owner for the native-injector integration test.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <csignal>
#include <cstdio>
#include <cstring>
int main(){@autoreleasepool{
    setvbuf(stdout,nullptr,_IONBF,0);
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    NSStatusItem *item=[NSStatusBar.systemStatusBar statusItemWithLength:48];
    item.button.title=@"M4 test";
    NSMenu *menu=[NSMenu new];[menu addItemWithTitle:@"Fixture" action:nil keyEquivalent:@""];item.menu=menu;
    NSWindow *native=item.button.window;NSView *root=native.contentView;
    Class buttonClass=object_getClass(item.button);
    NSAutoresizingMaskOptions mask=root.autoresizingMask;
    BOOL posts=root.postsFrameChangedNotifications;
    signal(SIGUSR1,SIG_IGN);
    dispatch_source_t request=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,SIGUSR1,0,dispatch_get_main_queue());
    dispatch_source_set_event_handler(request,^{
        bool loaded=false;unsigned count=0;Class *classes=objc_copyClassList(&count);
        for(unsigned i=0;i<count;++i)if(!strncmp(class_getName(classes[i]),"MAK4StatusView_",15))loaded=true;
        free(classes);
        NSDictionary *result=@{@"loaded":@(loaded),
            @"hosted":@([item.button.window.identifier isEqual:@"mak4.status-preview"]),
            @"restored":@(native.contentView==root && item.button.window==native &&
                object_getClass(item.button)==buttonClass && root.autoresizingMask==mask &&
                root.postsFrameChangedNotifications==posts),
            @"hostHeight":@(item.button.window.frame.size.height)};
        NSData *json=[NSJSONSerialization dataWithJSONObject:result options:NSJSONWritingSortedKeys error:nil];
        printf("%s\n",[[[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding] UTF8String]);
    });
    dispatch_resume(request);
    puts("ready");[NSApp run];
    (void)request;(void)item;
}}
