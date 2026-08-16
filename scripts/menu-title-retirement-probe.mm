// Disposable, own-process AppKit title-window lifecycle experiment. Never injects.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>
static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
static id object(id owner,const char *name){return ((id(*)(id,SEL))objc_msgSend)(owner,sel_registerName(name));}
static void perform(id owner,const char *name){((void(*)(id,SEL))objc_msgSend)(owner,sel_registerName(name));}
static unsigned blocked;
static void noReplicants(id,SEL){++blocked;}
int main(){@autoreleasepool{try{
    setvbuf(stdout,nullptr,_IONBF,0);[NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NSMenu *menu=[NSMenu new];NSMenuItem *item=[menu addItemWithTitle:@"File" action:nil keyEquivalent:@""];
    item.submenu=[[NSMenu alloc] initWithTitle:@"File"];[item.submenu addItemWithTitle:@"Action" action:nil keyEquivalent:@"a"];
    NSApp.mainMenu=menu;
    Class presentation=objc_getClass("NSMenuBarPresentationInstance"),display=objc_getClass("NSMenuBarDisplayWindow");
    id impl=object(presentation,"menuBarImpl");require(impl,"no native main menu implementation");
    Method ensure=class_getInstanceMethod(display,sel_registerName("_ensureReplicantWindows"));
    Method remove=class_getInstanceMethod(display,sel_registerName("_removeAllReplicants"));
    require(ensure && !strcmp(method_getTypeEncoding(ensure),"v16@0:8") && remove && !strcmp(method_getTypeEncoding(remove),"v16@0:8"),"unsupported lifecycle ABI");
    uint32_t displayID=[NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    id host=((id(*)(id,SEL,id,uint32_t))objc_msgSend)([display alloc],sel_registerName("initWithImpl:onDisplay:"),impl,displayID);
    require(host,"no display host");
    NSArray *before=object(host,"replicantWindows");printf("baseline=%lu\n",(unsigned long)before.count);require(before.count>0,"no baseline title windows");
    NSArray<NSWindow *> *old=[before copy];
    IMP original=method_setImplementation(ensure,(IMP)noReplicants);
    @try{
        perform(host,"_removeAllReplicants");
        require([object(host,"replicantWindows") count]==0,"native title windows survived removal");
        for(unsigned i=0;i<32;i++){
            item.title=[NSString stringWithFormat:@"File %u",i];[menu update];
            perform(host,"_reconfigDisplay");
            require([object(host,"replicantWindows") count]==0,"native titles recreated");
            CFRunLoopRunInMode(kCFRunLoopDefaultMode,.001,true);
        }
        for(NSWindow *window in old)printf("retired #%ld visible=%d content=%s\n",(long)window.windowNumber,window.visible,window.contentView?object_getClassName(window.contentView):"nil");
        require(NSApp.mainMenu==menu && menu.itemArray.firstObject==item,"original menu identity changed");
        printf("blocked=%u\n",blocked);
    }@finally{method_setImplementation(ensure,original);}
    perform(host,"_reconfigDisplay");
    require([object(host,"replicantWindows") count]>0,"native title restoration failed");
    printf("PASS: native title windows retired, recreation blocked, original menu retained, native windows restored\n");
    perform(host,"_removeAllReplicants");return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
