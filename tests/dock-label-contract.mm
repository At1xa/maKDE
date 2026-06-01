// Exercise real AppKit wire messages against our isolated Mach receiver.
#import <Foundation/Foundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <servers/bootstrap.h>
#include <bsm/libbsm.h>
#include <cstdio>
#include <stdexcept>
#include "../src/dock/label-protocol.hpp"
using dockCompatibility::LabelRequest;
static void need(bool ok,const char *message){if(!ok)throw std::runtime_error(message);}
int main(int argc,char **argv){@autoreleasepool{try{
 if(argc!=3 && argc!=4){fputs("usage: dock-label-contract PROBE REDIRECT_DYLIB [LABEL]\n",stderr);return 2;}
 NSString *expected=argc==4?[NSString stringWithUTF8String:argv[3]]:@"mak4-contract-probe";
 mach_port_t port=MACH_PORT_NULL;
 need(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&port)==KERN_SUCCESS,"allocate test receiver");
 need(mach_port_insert_right(mach_task_self(),port,port,MACH_MSG_TYPE_MAKE_SEND)==KERN_SUCCESS,"create test send right");
 NSString *name=[NSString stringWithFormat:@"org.mak4.dock-contract.%d",getpid()];
 need(bootstrap_register(bootstrap_port,(char *)name.UTF8String,port)==KERN_SUCCESS,"register isolated service");
 NSTask *client=[NSTask new];client.executableURL=[NSURL fileURLWithPath:@(argv[1])];
 // ASCII transport avoids NSTask's filesystem encoding normalizing arguments.
 client.arguments=@[@"--label-base64",[[expected dataUsingEncoding:NSUTF8StringEncoding] base64EncodedStringWithOptions:0]];
 NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];
 environment[@"DYLD_INSERT_LIBRARIES"]=@(argv[2]);environment[@"MAK4_DOCK_TEST_SERVICE"]=name;client.environment=environment;
 unsigned received=0;BOOL setSeen=NO,clearSeen=NO;
 @try {
  need([client launchAndReturnError:nil],"launch own AppKit probe");
  while(received<2){
   alignas(8) unsigned char bytes[4096]={};auto header=(mach_msg_header_t *)bytes;
   auto options=MACH_RCV_MSG|MACH_RCV_TIMEOUT|MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0)|MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
   need(mach_msg(header,options,0,sizeof bytes,port,10000,MACH_PORT_NULL)==MACH_MSG_SUCCESS,"receive real AppKit label request");
   @try {
    auto request=(LabelRequest *)bytes;
    need(header->msgh_size==sizeof(LabelRequest),"label message size");
    auto trailer=(mach_msg_audit_trailer_t *)(bytes+round_msg(header->msgh_size));
    need(trailer->msgh_trailer_size>=sizeof(*trailer) && audit_token_to_pid(trailer->msgh_audit)==client.processIdentifier,"kernel audit sender is our probe");
    CFStringRef decoded=nullptr;std::string error;
    bool valid=dockCompatibility::decodeLabel(*request,decoded,error);need(valid,error.c_str());
    NSString *label=CFBridgingRelease(decoded);
    if(received==0){
     need([label isEqual:expected],"native label text decoded exactly");setSeen=YES;
    }
    else {need(!label,"native label clear decoded");clearSeen=YES;}
    printf("label id=%d sender=%d slot=%u state=%s\n",header->msgh_id,client.processIdentifier,request->flags,label?label.UTF8String:"cleared");
    if(received==0){
     auto invalid=*request;invalid.length=UINT32_MAX;
     CFStringRef ignored=nullptr;
     need(!dockCompatibility::decodeLabel(invalid,ignored,error),"oversized native payload is rejected before dereference");
     invalid=*request;invalid.flags=999;
     need(!dockCompatibility::decodeLabel(invalid,ignored,error),"unsupported badge slots are rejected");
     unsigned char truncated[16]={0x61,0x6c,0x65,0x61};uint64_t length=UINT64_MAX;memcpy(truncated+8,&length,8);
     invalid=*request;invalid.data.address=truncated;invalid.length=invalid.data.size=sizeof truncated;
     need(!dockCompatibility::decodeLabel(invalid,ignored,error),"overflowing character count is rejected");
    }
    ++received;
   }@finally{mach_msg_destroy(header);}
  }
  [client waitUntilExit];need(client.terminationStatus==0 && setSeen && clearSeen,"probe set and clear received");
  puts("PASS: independent receiver decoded real AppKit badge set/clear and authenticated both requests; no native endpoint was replaced.");
 }@finally{
  if(client.running){[client terminate];}
  kern_return_t unregister=bootstrap_register(bootstrap_port,(char *)name.UTF8String,MACH_PORT_NULL);(void)unregister;
  mach_port_destroy(mach_task_self(),port);
 }
 return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
