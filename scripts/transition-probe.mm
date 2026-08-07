// Compare native Dock transaction broadcasts with AX/Workspace events.
// Event-driven; --overview opens and closes Mission Control once. No injection.
#import <AppKit/AppKit.h>
#include "../src/menubar/native-overview.h"
#include <dlfcn.h>
#include <cstring>
static CFAbsoluteTime started;
static void received(uint32_t type,void *bytes,uint32_t size,void *){
 uint32_t value=0;if(bytes && size>=sizeof value)memcpy(&value,bytes,sizeof value);
 printf("%.6f native type=0x%x bytes=%u first=%u\n",CFAbsoluteTimeGetCurrent()-started,type,size,value);fflush(stdout);
}
int main(int argc,char **argv){@autoreleasepool{
 bool overview=argc==2 && !strcmp(argv[1],"--overview");if(argc>1 && !overview)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];[NSApp finishLaunching];
 if([NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier isEqual:@"com.apple.loginwindow"])return 2;
 using Notify=void(*)(uint32_t,void *,uint32_t,void *);
 using Register=int(*)(int,Notify,uint32_t,void *);
 auto connection=(int(*)())dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
 auto add=(Register)dlsym(RTLD_DEFAULT,"SLSRegisterConnectionNotifyProc"),remove=(Register)dlsym(RTLD_DEFAULT,"SLSRemoveConnectionNotifyProc");
 if(!add || !remove || !connection)return 2;int cid=connection();
 started=CFAbsoluteTimeGetCurrent();
 NSPanel *window=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,1,1) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];window.releasedWhenClosed=NO;
 cid=connection();printf("connection=%d\n",cid);
 const uint32_t types[]={0x4b0,0x4b1,0x4b2,0x4b3,0x4b4,0x4b5,0x515,0x516};
 for(uint32_t type:types)printf("register 0x%x -> %d\n",type,add(cid,received,type,nullptr));
 struct mak4_overview state={};mak4_overview_start(&state,1,^(int active){printf("%.6f AX overview=%d\n",CFAbsoluteTimeGetCurrent()-started,active);fflush(stdout);});
 if(mak4_overview_active(&state)){for(uint32_t type:types)remove(cid,received,type,nullptr);[window close];return 2;}
 id token=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){printf("%.6f Workspace Space changed\n",CFAbsoluteTimeGetCurrent()-started);fflush(stdout);}];
 auto pump=[](double seconds){
  NSDate *until=[NSDate dateWithTimeIntervalSinceNow:seconds];
  while(until.timeIntervalSinceNow>0){
   NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:.01] inMode:NSDefaultRunLoopMode dequeue:YES];
   if(event)[NSApp sendEvent:event];[NSApp updateWindows];
  }
 };
 NSURL *mission=[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"];
 @try{
  if(overview){
   pump(.2);printf("%.6f request overview enter\n",CFAbsoluteTimeGetCurrent()-started);fflush(stdout);[NSWorkspace.sharedWorkspace openURL:mission];
   pump(1.5);printf("%.6f request overview exit\n",CFAbsoluteTimeGetCurrent()-started);fflush(stdout);[NSWorkspace.sharedWorkspace openURL:mission];pump(1.5);
  }else pump(15);
 }@finally{
  if(overview && mak4_overview_active(&state)){[NSWorkspace.sharedWorkspace openURL:mission];pump(1);}
  [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:token];mak4_overview_stop(&state);
  for(uint32_t type:types)remove(cid,received,type,nullptr);[window close];
 }
 return 0;
}}
