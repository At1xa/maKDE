// Check WindowServer's entitlement gate while Apple's Dock still owns the role.
// Never stops Dock or registers an Apple service. A successful acquisition is an
// unexpected result: exit immediately so our connection and role are released.
#import <AppKit/AppKit.h>
#import <Security/SecTask.h>
#include "../../src/menubar/native-presentation.hpp"
#include <cstdio>
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=2 || strcmp(argv[1],"--check-occupied-role")){
  fputs("usage: dock-owner-probe --check-occupied-role\n",stderr);return 2;
 }
 NSArray<NSRunningApplication *> *docks=[NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"];
 if(docks.count!=1 || docks.firstObject.terminated){fputs("Native Dock must already be running.\n",stderr);return 2;}
 pid_t nativePID=docks.firstObject.processIdentifier;
 auto connection=(uint32_t(*)())dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
 auto claim=(int(*)(uint32_t))dlsym(RTLD_DEFAULT,"SLSSetUniversalOwner");
 if(!nativePresentation::matchingSkyLight((void *)connection) || !nativePresentation::matchingSkyLight((void *)claim)){
  fputs("Unsupported SkyLight image; no role request sent.\n",stderr);return 2;
 }
 SecTaskRef task=SecTaskCreateFromSelf(nullptr);
 CFTypeRef value=task?SecTaskCopyValueForEntitlement(task,CFSTR("com.apple.private.skylight.universal-owner"),nullptr):nullptr;
 bool entitled=value && CFEqual(value,kCFBooleanTrue);
 if(value)CFRelease(value);if(task)CFRelease(task);
 (void)CGMainDisplayID();uint32_t cid=connection();
 if(!cid)return 2;
 int result=claim(cid);
 printf("nativeDockPID=%d connection=%u entitlement=%s roleResult=%d\n",nativePID,cid,entitled?"true":"false",result);
 if(result==0){fputs("Unexpected role acquisition; exiting to release our connection.\n",stderr);return 1;}
 if(docks.firstObject.terminated || docks.firstObject.processIdentifier!=nativePID){fputs("Native Dock changed during check; result inconclusive.\n",stderr);return 1;}
 // Verified __XSetUniversalOwner: 1002 precedes owner lookup when unentitled;
 // 1000 means the entitlement passed and the existing live owner was retained.
 if((entitled && result==1000) || (!entitled && result==1002))return 0;
 return 1;
}}
