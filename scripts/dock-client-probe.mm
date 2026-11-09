// A real AppKit client for the Dock service contract. It changes only its own
// badge and clears it before exit; local property state is not a render check.
#import <AppKit/AppKit.h>
#include <cstdio>
#include <dlfcn.h>
#include <initializer_list>
#include "../src/dock/registration-protocol.hpp"
#include "../src/dock/native-geometry.h"
int main(int argc,char **argv){@autoreleasepool{
 if(argc==4 && !strcmp(argv[1],"--spring-compat")){
  if(!getenv("MAK4_DOCK_TEST_SERVICE"))return 2;
  auto get=(float(*)())dlsym(RTLD_DEFAULT,"CoreDockGetSpringLoadingTime");
  auto enabled=(bool(*)())dlsym(RTLD_DEFAULT,"CoreDockIsSpringLoadingEnabled");
  auto set=(int32_t(*)(float,bool))dlsym(RTLD_DEFAULT,"CoreDockSetSpringLoadingTime");
  auto count=(uint32_t(*)())dlsym(RTLD_DEFAULT,"mak4_dock_float_count");
  if(!get || !enabled || !set || !count)return 2;
  float expected=strtof(argv[2],nullptr);bool expectedEnabled=atoi(argv[3]);uint32_t before=count();
  if(get()!=expected || enabled()!=expectedEnabled)return 1;
  for(bool persist:{false,true})if(set(0.125f,persist) || get()!=expected)return 1;
  if(count()-before!=5)return 1;
  printf("PASS: real HIServices spring clients read delay=%g enabled=%d; native no-op time setters retain shared settings.\n",expected,expectedEnabled);return 0;
 }
 if(argc==2 && !strcmp(argv[1],"--set-compat-booleans")){
  if(!getenv("MAK4_DOCK_TEST_SERVICE"))return 2; // setters run against our isolated daemon only
  auto minimize=(int32_t(*)(bool))dlsym(RTLD_DEFAULT,"CoreDockSetMinimizeInPlace");
  auto dashboard=(int32_t(*)(bool))dlsym(RTLD_DEFAULT,"CoreDockSetDashboardInDock");
  auto getMinimize=(bool(*)())dlsym(RTLD_DEFAULT,"CoreDockGetMinimizeInPlace");
  auto getDashboard=(bool(*)())dlsym(RTLD_DEFAULT,"CoreDockGetDashboardInDock");
  auto redirected=(uint32_t(*)())dlsym(RTLD_DEFAULT,"mak4_dock_boolean_set_count");
  if(!minimize || !dashboard || !getMinimize || !getDashboard || !redirected)return 2;
  uint32_t before=redirected();
  for(bool value:{true,false}){
   if(minimize(value) || dashboard(value) || getMinimize() || getDashboard())return 1;
  }
  if(redirected()-before!=4)return 1;
  puts("PASS: real HIServices setters accept independent replies; native constant preferences remain false.");return 0;
 }
 if(argc==4 && !strcmp(argv[1],"--get-compat-workspaces")){
  auto get=(int32_t(*)(int32_t *,int32_t *))dlsym(RTLD_DEFAULT,"CoreDockGetWorkspacesCount");
  if(!get)return 2;
  int32_t enabled=-1,count=-1;
  if(get(&enabled,&count) || enabled!=atoi(argv[2]) || count!=atoi(argv[3]))return 1;
  printf("PASS: real HIServices workspace getter reads enabled=%d count=%d from independent daemon.\n",enabled,count);return 0;
 }
 if(argc==2 && !strcmp(argv[1],"--get-compat-orientation")){
  auto get=(int32_t(*)(int32_t *,int32_t *))dlsym(RTLD_DEFAULT,"CoreDockGetOrientationAndPinning");
  dockCompatibility::ClientGeometry geometry{};
  mak4_dock_geometry nativeGeom;
  if(!get || !mak4_dock_geometry_read(&nativeGeom))return 2;
  geometry={};geometry.ndr=NDR_record;
  geometry.x=nativeGeom.frame.origin.x;geometry.y=nativeGeom.frame.origin.y;
  geometry.width=nativeGeom.frame.size.width;geometry.height=nativeGeom.frame.size.height;
  geometry.reason=nativeGeom.reason;geometry.orientation=nativeGeom.orientation;
  int32_t orientation=-1,pinning=-1;
  if(get(&orientation,&pinning) || orientation!=geometry.orientation || pinning!=2)return 1;
  puts("PASS: real HIServices client reads the published orientation and native center pinning.");return 0;
 }
 if(argc==2 && !strcmp(argv[1],"--register-compat-client")){
  auto send=(kern_return_t(*)(mach_port_t,uint64_t))dlsym(RTLD_DEFAULT,"mak4_dock_register_probe");
  if(!send)return 2;
  ProcessSerialNumber psn{};if(GetCurrentProcess(&psn))return 2;
  uint64_t serial;static_assert(sizeof serial==sizeof psn,"native PSN");memcpy(&serial,&psn,sizeof serial);
  mach_port_t callback=MACH_PORT_NULL;
  if(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&callback)!=KERN_SUCCESS)return 2;
  if(mach_port_insert_right(mach_task_self(),callback,callback,MACH_MSG_TYPE_MAKE_SEND)!=KERN_SUCCESS){mach_port_destroy(mach_task_self(),callback);return 2;}
  auto result=send(callback,serial);
  alignas(8) unsigned char bytes[1024]{};auto header=(mach_msg_header_t *)bytes;
  auto received=result?result:mach_msg(header,MACH_RCV_MSG|MACH_RCV_TIMEOUT,0,sizeof bytes,callback,3000,MACH_PORT_NULL);
  dockCompatibility::ClientGeometry geometry{};
  bool valid=received==MACH_MSG_SUCCESS && dockCompatibility::clientGeometry(header,sizeof bytes,geometry);
  if(received==MACH_MSG_SUCCESS)mach_msg_destroy(header);
  mach_port_destroy(mach_task_self(),callback);
  if(!valid){fprintf(stderr,"FAIL: native HIServices registration result=%x\n",received);return 1;}
  printf("PASS: real HIServices client registers with independent daemon; native geometry callback %g,%g,%g,%g reason=%d orientation=%d.\n",geometry.x,geometry.y,geometry.width,geometry.height,geometry.reason,geometry.orientation);
  return 0;
 }
 if(argc==2 && !strcmp(argv[1],"--get-compat-booleans")){
  auto minimize=(bool(*)(void))dlsym(RTLD_DEFAULT,"CoreDockGetMinimizeInPlace");
  auto dashboard=(bool(*)(void))dlsym(RTLD_DEFAULT,"CoreDockGetDashboardInDock");
  if(!minimize || !dashboard)return 2;
  // Dashboard's wrapper starts with true; a missing/error reply cannot pass.
  if(minimize() || dashboard())return 1;
  puts("PASS: native HIServices clients read both constant boolean getters.");return 0;
 }
 bool hold=false,leave=false;
 for(int i=3;i<argc;++i){if(!strcmp(argv[i],"--hold"))hold=true;else if(!strcmp(argv[i],"--exit-with-badge"))leave=true;else return 2;}
 bool encoded=argc>=3 && !strcmp(argv[1],"--label-base64");
 if(argc!=1 && (argc<3 || (!encoded && strcmp(argv[1],"--label")))){fputs("usage: dock-client-probe [--label TEXT]\n",stderr);return 2;}
 NSString *label=argc>=3?[NSString stringWithUTF8String:argv[2]]:@"mak4-contract-probe";
 if(encoded)label=[[NSString alloc] initWithData:[[NSData alloc] initWithBase64EncodedString:label options:0] encoding:NSUTF8StringEncoding];
 if(!label)return 2;
 [NSApplication sharedApplication];
 [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
 NSDockTile *tile=NSApp.dockTile;
 @try {
  tile.badgeLabel=label;
  if(![tile.badgeLabel isEqual:label])return 1;
  puts("PASS: AppKit badge API invoked for this probe only; inspect service counters separately.");
  fflush(stdout);if(hold)(void)getchar();
 }@finally{if(!leave)tile.badgeLabel=nil;}
 if(hold && !leave)(void)getchar();
 return 0;
}}
