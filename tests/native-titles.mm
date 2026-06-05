// Own-process lifecycle regression: creates native AppKit title windows without
// taking activation, touching another app, or changing desktop presentation.
#include "../src/menubar/native-title-owner.hpp"
#include <cstdio>
#include <stdexcept>
static unsigned actions;
@interface NativeTitleAction : NSObject
- (void)invoke:(id)sender;
@end
@implementation NativeTitleAction
- (void)invoke:(id)sender{(void)sender;++actions;}
@end
static void require(bool value,const char *message){if(!value)throw std::runtime_error(message);}
static id object(id owner,const char *name){return ((id(*)(id,SEL))objc_msgSend)(owner,sel_registerName(name));}
int main(){@autoreleasepool{try{
    [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NativeTitleAction *target=[NativeTitleAction new];
    NSMenu *menu=[NSMenu new];menu.autoenablesItems=NO;
    NSMenuItem *item=[menu addItemWithTitle:@"File" action:nil keyEquivalent:@""];
    item.submenu=[[NSMenu alloc] initWithTitle:@"File"];item.submenu.autoenablesItems=NO;
    NSMenuItem *action=[item.submenu addItemWithTitle:@"Action" action:@selector(invoke:) keyEquivalent:@"a"];action.target=target;
    NSApp.mainMenu=menu;
    id impl=object(objc_getClass("NSMenuBarPresentationInstance"),"menuBarImpl");require(impl,"no native menu implementation");
    Class display=objc_getClass("NSMenuBarDisplayWindow");
    Method initializer=nativeTitles::method(display,"initWithImpl:onDisplay:","@28@0:8@16I24");
    require(initializer,"unsupported native display ABI");
    uint32_t displayID=[NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    id host=((id(*)(id,SEL,id,uint32_t))objc_msgSend)([display alloc],sel_registerName("initWithImpl:onDisplay:"),impl,displayID);
    require([object(host,"replicantWindows") count]==4,"missing baseline title windows");
    Method lookup=nativeTitles::method(objc_getClass("NSMenuBarPresentationInstance"),"_activeInstanceOnDisplay:space:ignoringFullScreenSpaces:","@32@0:8I16Q20B28",true);
    id instance=((id(*)(id,SEL,uint32_t,uint64_t,BOOL))objc_msgSend)(objc_getClass("NSMenuBarPresentationInstance"),method_getName(lookup),displayID,0,YES);
    require(instance!=nil,"no native presentation for height-cache regression");
    Ivar activeHeight=class_getInstanceVariable(object_getClass(instance),"_activeMenuBarHeight");
    Ivar cachedHeight=class_getInstanceVariable(object_getClass(instance),"_cachedActiveMenuBarHeight");
    auto activeValue=(double *)((char *)(__bridge void *)instance+ivar_getOffset(activeHeight));
    auto cachedValue=(double *)((char *)(__bridge void *)instance+ivar_getOffset(cachedHeight));
    int32_t serverHeight=0;
    auto getHeight=(int(*)(uint32_t,int32_t *))dlsym(RTLD_DEFAULT,"SLSGetDisplayMenubarHeight");
    require(getHeight && !getHeight(displayID,&serverHeight),"cannot read baseline server height");
    *activeValue=serverHeight+24;*cachedValue=serverHeight+24;
    nativeTitles::refreshHeights();
    require(*activeValue==serverHeight && *cachedValue==serverHeight,"native presentation retained a stale panel height");
    *activeValue=0;*cachedValue=serverHeight+24;
    Ivar visible=class_getInstanceVariable(object_getClass(instance),"_isVisible");
    auto visibility=(BOOL *)((char *)(__bridge void *)instance+ivar_getOffset(visible));
    BOOL wasVisible=*visibility;
    nativeTitles::refreshHeights();
    require(*cachedValue==serverHeight && *visibility==wasVisible,"height refresh changed native menu visibility");
    for(unsigned cycle=0;cycle<8;++cycle){
        require(nativeTitles::start(),"title lifecycle admission failed");
        @try{
            nativeTitles::retire(host);
            require(nativeTitles::windowCount()==0,"native title windows survived retirement");
            for(unsigned i=0;i<16;++i){
                item.title=[NSString stringWithFormat:@"File %u/%u",cycle,i];[menu update];
                nativeTitles::perform(host,"_reconfigDisplay");
                require([object(host,"replicantWindows") count]==0,"display change recreated native title windows");
                require(NSApp.mainMenu==menu && menu.itemArray.firstObject==item,"original menu model changed");
                [NSApp sendAction:action.action to:action.target from:action];
                NSEvent *key=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:NSEventModifierFlagCommand
                    timestamp:0 windowNumber:0 context:nil characters:@"a" charactersIgnoringModifiers:@"a" isARepeat:NO keyCode:0];
                require([menu performKeyEquivalent:key],"menu shortcut failed during title retirement");
            }
        }@finally{nativeTitles::restore();}
        require([object(host,"replicantWindows") count]==4,"native title windows not rebuilt on restore");
    }
    require(actions==256,"native menu actions/shortcuts were lost");
    require(nativeTitles::blocked>=128,"native recreation gate was not exercised");
    nativeTitles::perform(host,"_removeAllReplicants");
    puts("PASS: native titles retired/restored eight times; 128 menu/display changes, actions and shortcuts preserved");return 0;
}catch(const std::exception &error){nativeTitles::restore();fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
