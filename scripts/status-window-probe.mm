// Own-process status-window release and reconstruction probe.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include "../src/menubar/appkit-method.h"
#include "../src/menubar/native-presentation.hpp"
#import <CommonCrypto/CommonDigest.h>
#include <ptrauth.h>
#include <cstdio>
#include <stdexcept>

@interface StatusProbeAction : NSObject
@property unsigned presses;
- (void)press:(id)sender;
@end
@implementation StatusProbeAction
- (void)press:(id)sender{(void)sender;++_presses;}
@end

static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
static bool listed(NSInteger number){
    NSArray *windows=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
    for(NSDictionary *window in windows)if([window[(id)kCGWindowNumber] integerValue]==number)return true;
    return false;
}
static NSString *prefixHash(IMP implementation){
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(ptrauth_strip((void *)implementation,ptrauth_key_function_pointer),16,digest);
    NSMutableString *text=[NSMutableString new];
    for(unsigned char byte:digest)[text appendFormat:@"%02x",byte];
    return text;
}
static Ivar registrationField(){
    for(Class type=NSStatusItem.class;type;type=class_getSuperclass(type)){
        unsigned count=0;Ivar *fields=class_copyIvarList(type,&count);Ivar found=nullptr;
        for(unsigned i=0;i<count;++i)if(ivar_getOffset(fields[i])==8 && ivar_getTypeEncoding(fields[i])[0]=='@')found=fields[i];
        free(fields);if(found)return found;
    }
    return nullptr;
}
int main(){@autoreleasepool{
    NSStatusItem *item=nil;
    @try{try{
        [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];[NSApp finishLaunching];
        Method uninstall=mak4_appkit_method(NSStatusItem.class,"_uninstall","v16@0:8",0);
        require(uninstall,"unsupported AppKit status uninstall ABI/UUID");
        NSString *hash=prefixHash(method_getImplementation(uninstall));
        require([hash isEqual:@"38bcb13f72f538f64686dd080e835e7dfab4c04de7543c2757b61bfd06282b87"],"status uninstall instruction mismatch");
        Method wake=mak4_appkit_method(NSStatusItem.class,"_wakeStatusItem","v16@0:8",0);
        require(wake,"unsupported AppKit status wake ABI/UUID");
        NSString *wakeHash=prefixHash(method_getImplementation(wake));
        require([wakeHash isEqual:@"e18de28eeb4c5f23a6d681cab26c317ade3a5333a416d016e8cae843ea184813"],"status wake instruction mismatch");
        @autoreleasepool { item=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength]; }
        StatusProbeAction *target=[StatusProbeAction new];
        NSStatusBarButton *button=item.button;button.title=@"mak4 probe";button.target=target;button.action=@selector(press:);
        Ivar registration=registrationField();require(registration,"status registration field not identified");
        require(object_getIvar(item,registration)!=nil,"status registration absent before uninstall");
        __weak NSWindow *weakOriginal=nil;
        NSInteger originalNumber=0;
        bool windowStillListed=false,windowVisible=false,registrationCleared=false;
        Ivar windowField=class_getInstanceVariable(NSStatusItem.class,"_fWindow");
        @autoreleasepool {
        NSWindow *original=button.window;weakOriginal=original;
        originalNumber=original.windowNumber;
        require(originalNumber>0 && listed(originalNumber),"native status window missing before uninstall");
        [button performClick:nil];require(target.presses==1,"baseline button action failed");
        ((void(*)(id,SEL))objc_msgSend)(item,sel_registerName("_uninstall"));
        windowStillListed=listed(originalNumber);windowVisible=original.visible;
        registrationCleared=object_getIvar(item,registration)==nil;
        [button removeFromSuperview];
        original.contentView=nil;
        require(windowField && ivar_getOffset(windowField)==32,"unexpected status window field");
        Method removeWindow=mak4_appkit_method(NSApplication.class,"_removeWindow:","v24@0:8@16",0);
        require(removeWindow,"unsupported application window removal");
        require([prefixHash(method_getImplementation(removeWindow)) isEqual:@"65d7ba44b98e055e8cb254eb402005b0767118df7b265a5f74aa2b83bd1ee869"],"window removal instruction mismatch");
        ((void(*)(id,SEL,id))objc_msgSend)(NSApp,method_getName(removeWindow),original);
        void *releaseSymbol=dlsym(RTLD_DEFAULT,"SLSReleaseWindow");
        void *connectionSymbol=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
        require(nativePresentation::matchingSkyLight(releaseSymbol) && nativePresentation::matchingSkyLight(connectionSymbol),"unsupported SkyLight release");
        const uint32_t releasePrefix[]={0xd503237f,0xa9be4ff4,0xa9017bfd,0x910043fd};
        require(!memcmp(ptrauth_strip(releaseSymbol,ptrauth_key_function_pointer),releasePrefix,sizeof releasePrefix),"unsupported release instructions");
        uint32_t connection=((uint32_t(*)())connectionSymbol)();
        ((int(*)(uint32_t,uint32_t))releaseSymbol)(connection,(uint32_t)originalNumber);
        object_setIvar(item,windowField,nil);original=nil;
        }
        for(int i=0;i<10;++i)[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.02]];
        bool listedAfterClose=listed(originalNumber);
        bool originalStillAlive=weakOriginal!=nil;
        BOOL appListsOriginal=[NSApp.windows containsObject:weakOriginal];
        [button performClick:nil];
        bool actionSurvives=target.presses==2;
        bool actionRegisters=object_getIvar(item,registration)!=nil;
        NSStatusBarButton *afterGetter=item.button;
        bool getterRegisters=object_getIvar(item,registration)!=nil;
        item.visible=NO;item.visible=YES;
        bool publicWake=object_getIvar(item,registration)!=nil;
        Class windowClass=objc_getClass("NSStatusBarWindow");
        Method initialize=mak4_appkit_method(windowClass,"initForStatusItem:","@24@0:8@16",0);
        require(initialize,"unsupported status window initializer");
        require([prefixHash(method_getImplementation(initialize)) isEqual:@"8bd84b2e6eded6657387b1a8dd73902edec0552b37c5ba1214d5e9c76188b296"],"window initializer instruction mismatch");
        id replacement=((id(*)(id,SEL,id))objc_msgSend)([windowClass alloc],method_getName(initialize),item);
        require(replacement,"status window initializer failed");
        object_setIvar(item,windowField,replacement);
        Method attach=mak4_appkit_method(windowClass,"setStatusBarView:","v24@0:8@16",0);
        require(attach,"unsupported status view attachment");
        require([prefixHash(method_getImplementation(attach)) isEqual:@"3d6495cb095f35452c11c0c33ea099bf558dd40c7ad73cbe346c520e775472d7"],"view attachment instruction mismatch");
        ((void(*)(id,SEL,id))objc_msgSend)(replacement,method_getName(attach),button);
        ((void(*)(id,SEL))objc_msgSend)(item,sel_registerName("_wakeStatusItem"));
        bool nativeWake=object_getIvar(item,registration)!=nil;
        NSWindow *newWindow=replacement;
        NSInteger newNumber=newWindow.windowNumber;
        bool newListed=newNumber>0 && listed(newNumber);
        [button performClick:nil];bool actionAfterWake=target.presses==3;
        require(windowStillListed && listedAfterClose && originalStillAlive && nativeWake && newListed && newNumber!=originalNumber && item.button.window==newWindow && actionAfterWake,"status window lifecycle observations changed");
        NSDictionary *result=@{
            @"appKitUUID":@"61f710be91323cc2883d066365fba1ad",
            @"uninstallAddress":@"0x1845712f8",@"instructionPrefixBytes":@16,@"instructionPrefixSHA256":hash,
            @"wakeAddress":@"0x184570110",@"wakeInstructionPrefixSHA256":wakeHash,
            @"nativeWindowStillListedAfterUninstall":@(windowStillListed),@"nativeWindowVisibleAfterUninstall":@(windowVisible),
            @"nativeWindowStillListedAfterRelease":@(listedAfterClose),@"wokenWindowNumber":@(newNumber),@"wokenWindowListed":@(newListed),@"originalWindowNumber":@(originalNumber),
            @"originalWindowObjectAlive":@(originalStillAlive),@"applicationListsOriginal":@(appListsOriginal),@"buttonWindowRestored":@(item.button.window==newWindow),@"actionAfterWake":@(actionAfterWake),
            @"registrationFieldCleared":@(registrationCleared),
            @"registrationField":@(ivar_getName(registration)),
            @"retainedButtonActionSurvives":@(actionSurvives),@"buttonIdentitySurvives":@(afterGetter==button),
            @"retainedButtonActionRegisters":@(actionRegisters),@"buttonGetterRegisters":@(getterRegisters),
            @"publicVisibilityRestoresRegistration":@(publicWake),
            @"nativeWakeRestoresRegistration":@(nativeWake),
            @"retirementEstablished":@NO};
        NSData *data=[NSJSONSerialization dataWithJSONObject:result options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:nil];
        fwrite(data.bytes,1,data.length,stdout);fputc('\n',stdout);
        return 0;
    }catch(const std::exception &error){fprintf(stderr,"ERROR: %s\n",error.what());return 1;}}
    @finally{if(item)[NSStatusBar.systemStatusBar removeStatusItem:item];}
}}
