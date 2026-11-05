// Own-process probe: native status teardown, action survival and public wake.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include "../src/menubar/appkit-method.h"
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
        item=[NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
        StatusProbeAction *target=[StatusProbeAction new];
        NSStatusBarButton *button=item.button;button.title=@"mak4 probe";button.target=target;button.action=@selector(press:);
        Ivar registration=registrationField();require(registration,"status registration field not identified");
        require(object_getIvar(item,registration)!=nil,"status registration absent before uninstall");
        NSWindow *original=button.window;
        NSInteger originalNumber=original.windowNumber;
        require(originalNumber>0 && listed(originalNumber),"native status window missing before uninstall");
        [button performClick:nil];require(target.presses==1,"baseline button action failed");
        ((void(*)(id,SEL))objc_msgSend)(item,sel_registerName("_uninstall"));
        bool windowStillListed=listed(originalNumber),windowVisible=original.visible;
        bool registrationCleared=object_getIvar(item,registration)==nil;
        [button performClick:nil];
        bool actionSurvives=target.presses==2;
        bool actionRegisters=object_getIvar(item,registration)!=nil;
        NSStatusBarButton *afterGetter=item.button;
        bool getterRegisters=object_getIvar(item,registration)!=nil;
        item.visible=NO;item.visible=YES;
        bool publicWake=object_getIvar(item,registration)!=nil;
        ((void(*)(id,SEL))objc_msgSend)(item,sel_registerName("_wakeStatusItem"));
        bool nativeWake=object_getIvar(item,registration)!=nil;
        NSDictionary *result=@{
            @"appKitUUID":@"61f710be91323cc2883d066365fba1ad",
            @"uninstallAddress":@"0x1845712f8",@"instructionPrefixBytes":@16,@"instructionPrefixSHA256":hash,
            @"wakeAddress":@"0x184570110",@"wakeInstructionPrefixSHA256":wakeHash,
            @"nativeWindowStillListedAfterUninstall":@(windowStillListed),@"nativeWindowVisibleAfterUninstall":@(windowVisible),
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
