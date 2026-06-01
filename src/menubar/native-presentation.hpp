#pragma once
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#import <objc/message.h>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <dlfcn.h>
#include <mach-o/loader.h>

namespace nativePresentation {
inline bool matchingSkyLight(void *symbol){
 Dl_info info{};if(!symbol || !dladdr(symbol,&info))return false;
 auto header=static_cast<const mach_header_64 *>(info.dli_fbase);if(!header || header->magic!=MH_MAGIC_64)return false;
 const uint8_t expected[]={0x99,0x5b,0xcb,0xdd,0x56,0x56,0x3d,0x16,0xbf,0xa1,0x0a,0xb3,0x57,0xc2,0xa1,0x3e};
 const char *cursor=(const char *)(header+1),*end=cursor+header->sizeofcmds;
 for(uint32_t i=0;i<header->ncmds && cursor+sizeof(load_command)<=end;++i){
  auto command=reinterpret_cast<const load_command *>(cursor);
  if(command->cmdsize<sizeof(load_command) || command->cmdsize>size_t(end-cursor))return false;
  if(command->cmd==LC_UUID && command->cmdsize>=sizeof(uuid_command))return !memcmp(reinterpret_cast<const uuid_command *>(command)->uuid,expected,sizeof expected);
  cursor+=command->cmdsize;
 }
 return false;
}
// REA 0x185eac5bc: a display id and int32 output, read from WindowServer's
// shared display metrics. This is the native contract, not panel geometry.
inline int menuBarHeight(uint32_t display){
 using Getter=int(*)(uint32_t,int32_t *);
 static Getter getter=[]()->Getter{
  void *p=dlsym(RTLD_DEFAULT,"SLSGetDisplayMenubarHeight");
  return matchingSkyLight(p)?reinterpret_cast<Getter>(p):nullptr;
 }();
 int32_t height=0;
 return getter && getter(display,&height)==0 && height>0?height:-1;
}
// SLSCopyManagedDisplaySpaces (REA 0x185e263b0), also used by Dock at
// 0x1002bcef0. The host has no _NSFullScreenSpace instances of other apps;
// WindowServer's Current Space / WallSpace dictionary supplies their menu ID.
inline NSArray *managedDisplays(){
 using Copy=CFArrayRef(*)(uint32_t);using Connection=uint32_t(*)();
 static Copy copy=[](){void *p=dlsym(RTLD_DEFAULT,"SLSCopyManagedDisplaySpaces");return matchingSkyLight(p)?reinterpret_cast<Copy>(p):nullptr;}();
 static Connection connection=[](){void *p=dlsym(RTLD_DEFAULT,"SLSMainConnectionID");return matchingSkyLight(p)?reinterpret_cast<Connection>(p):nullptr;}();
 if(!copy || !connection)return nil;
 id result=CFBridgingRelease(copy(connection()));return [result isKindOfClass:NSArray.class]?result:nil;
}
inline NSDictionary *displaySpace(NSArray *displays,uint32_t display){
 CFUUIDRef uuid=CGDisplayCreateUUIDFromDisplayID(display);if(!uuid)return nil;
 NSString *identifier=CFBridgingRelease(CFUUIDCreateString(nullptr,uuid));CFRelease(uuid);
 for(NSDictionary *entry in displays){
  if(![entry isKindOfClass:NSDictionary.class])continue;
  NSString *name=entry[@"Display Identifier"];
  if(![name isEqual:identifier] && !(displays.count==1 && [name isEqual:@"Main"]))continue;
  NSDictionary *current=entry[@"Current Space"];
  return [current isKindOfClass:NSDictionary.class]?current:nil;
 }
 return nil;
}
inline uint64_t wallSpace(NSArray *displays,uint32_t display){
 NSDictionary *current=displaySpace(displays,display);
 if([current[@"type"] intValue]!=4)return 0;
 NSDictionary *wall=current[@"WallSpace"];
 return [wall isKindOfClass:NSDictionary.class] && [wall[@"type"] intValue]==6?[wall[@"id64"] unsignedLongLongValue]:0;
}
// REA/AppKit 0x18429d628: currentSpaceForDisplay -> CGSSpaceGetType is 1 or 4.
inline bool fullscreen(uint32_t display){
 Class c=objc_getClass("NSMenuUtils");SEL s=sel_registerName("isDisplayFullScreen:");
 Method m=c?class_getClassMethod(c,s):nullptr;
 return m && !strcmp(method_getTypeEncoding(m),"B20@0:8I16") && ((BOOL(*)(id,SEL,uint32_t))objc_msgSend)(c,s,display);
}
// AppKit's _isFrontMenuBarVisible (REA 0x184a82334) obtains the current Space
// through +[NSMenuUtils activeSpaceOnDisplay:] with a null display output pointer.
// Check the runtime encodings before using either private query.
inline uint64_t space(){
 Class c=objc_getClass("NSMenuUtils");SEL s=sel_registerName("activeSpaceOnDisplay:");
 Method m=c?class_getClassMethod(c,s):nullptr;
 if(!m || strcmp(method_getTypeEncoding(m),"Q24@0:8^I16"))return 0;
 return ((uint64_t(*)(id,SEL,uint32_t *))objc_msgSend)(c,s,nullptr);
}
inline bool visible(){
 Class c=objc_getClass("NSMenuBarPresentationInstance");SEL s=sel_registerName("_isFrontMenuBarVisible");
 Method m=c?class_getClassMethod(c,s):nullptr;
 return m && !strcmp(method_getTypeEncoding(m),"B16@0:8") && ((BOOL(*)(id,SEL))objc_msgSend)(c,s);
}
inline uint64_t fullscreenSpaceID(NSScreen *screen,const char *name){
 Class c=objc_getClass("_NSFullScreenSpace");SEL s=sel_registerName("visibleFullScreenSpaceOnScreen:");
 Method m=c?class_getClassMethod(c,s):nullptr;
 if(!m || strcmp(method_getTypeEncoding(m),"@24@0:8@16"))return 0;
 id instance=((id(*)(id,SEL,id))objc_msgSend)(c,s,screen);
 SEL tile=sel_registerName(name);Method getter=instance?class_getInstanceMethod(object_getClass(instance),tile):nullptr;
 return getter && !strcmp(method_getTypeEncoding(getter),"Q16@0:8")?((uint64_t(*)(id,SEL))objc_msgSend)(instance,tile):0;
}
inline uint64_t fullscreenTileSpace(NSScreen *screen){return fullscreenSpaceID(screen,"tileSpaceID");}
inline uint64_t fullscreenWallSpace(NSScreen *screen){return fullscreenSpaceID(screen,"wallSpaceID");}
// AppKit _synchronizeMenuBarReveal (0x1844c6c44) passes a Space ID in x0
// and consumes d0. SkyLight 0x185d58ec8 returns that Space's float as double.
// Restrict this C ABI to the inspected image, not merely a matching symbol name.
inline double spaceReveal(uint64_t space,double fallback){
 using Getter=double(*)(uint64_t);
 static Getter getter=[]()->Getter{
  void *symbol=dlsym(RTLD_DEFAULT,"SLSGetSpaceMenuBarReveal");
  return matchingSkyLight(symbol)?reinterpret_cast<Getter>(symbol):nullptr;
 }();
 if(!getter || !space)return fallback;double value=getter(space);
 return std::isfinite(value) && value>=0 && value<=1?value:fallback;
}
}
