// Registers this probe's PSN and callback only. No UI, application injection,
// native receive rights or other applications' registrations are touched.
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#include <servers/bootstrap.h>
#include <cstdio>
#include "../src/dock/registration-protocol.h"
int main(){@autoreleasepool{
 ProcessSerialNumber psn{};if(GetCurrentProcess(&psn))return 1;
 mach_port_t dock=0,callback=0;
 if(bootstrap_look_up(bootstrap_port,"com.apple.dock.server",&dock))return 2;
 if(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&callback))return 3;
 if(mach_port_insert_right(mach_task_self(),callback,callback,MACH_MSG_TYPE_MAKE_SEND))return 4;
 uint64_t serial;static_assert(sizeof serial==sizeof psn,"opaque PSN");memcpy(&serial,&psn,sizeof serial);
 mak4_dock_client_registration request{}; mak4_dock_client_registration_init(&request,dock,callback,serial);
 auto sent=mach_msg(&request.header,MACH_SEND_MSG|MACH_SEND_TIMEOUT,sizeof request,0,0,2000,0);
 printf("requestSize=%zu psn=%u:%u sent=%x\n",sizeof request,psn.highLongOfPSN,psn.lowLongOfPSN,sent);
 alignas(8) unsigned char bytes[1024]{};auto header=(mach_msg_header_t *)bytes;
 auto received=sent?sent:mach_msg(header,MACH_RCV_MSG|MACH_RCV_TIMEOUT,0,sizeof bytes,callback,3000,0);
 mak4_dock_client_geometry geometry{};
 bool valid=received==MACH_MSG_SUCCESS && mak4_dock_client_geometry_decode(header,sizeof bytes,&geometry)!=0;
 if(valid)printf("PASS: native initial callback id=%x size=%u rect=%g,%g,%g,%g reason=%d orientation=%d reserved=%d\n",header->msgh_id,header->msgh_size,geometry.x,geometry.y,geometry.width,geometry.height,geometry.reason,geometry.orientation,geometry.reserved);
 else fprintf(stderr,"FAIL: native registration callback result=%x id=%x size=%u\n",received,header->msgh_id,header->msgh_size);
 if(received==MACH_MSG_SUCCESS)mach_msg_destroy(header);
 mach_port_destroy(mach_task_self(),callback);mach_port_deallocate(mach_task_self(),dock);
 return valid?0:1;
}}
