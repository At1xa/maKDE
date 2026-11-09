// Transfer only this probe's WindowServer connection to its own child, then
// issue GetDockRectWithReason (read-only). Never sends SetUniversalOwner,
// releases a native process connection, injects an app, or changes reservations.
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include "../src/menubar/skylight-build.h"
#include <servers/bootstrap.h>
#include <bsm/libbsm.h>
#include <cstdio>
#include <stdexcept>
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
namespace {
constexpr mach_msg_id_t hello=0x4d4b3450;
static void need(bool ok,const char *message){if(!ok)throw std::runtime_error(message);}
struct Port {
 mach_port_t value=MACH_PORT_NULL;
 explicit Port(bool send=false){
  need(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&value)==KERN_SUCCESS,"allocate probe port");
  if(send)need(mach_port_insert_right(mach_task_self(),value,value,MACH_MSG_TYPE_MAKE_SEND)==KERN_SUCCESS,"make probe send right");
 }
 ~Port(){mach_port_destroy(mach_task_self(),value);}
 Port(const Port &)=delete;
};
#pragma pack(push,4)
struct Transfer {mach_msg_header_t header;mach_msg_body_t body;mach_msg_port_descriptor_t connection;};
struct RectReply {mach_msg_header_t header;NDR_record_t ndr;kern_return_t result;float x,y,width,height;int32_t reason,orientation;};
#pragma pack(pop)
static_assert(sizeof(Transfer)==40 && sizeof(RectReply)==60,"verified port descriptor / native rectangle reply");
static void baseline(mach_port_t connection){
 Port response;alignas(8) unsigned char bytes[1024]{};auto header=(mach_msg_header_t *)bytes;
 header->msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
 header->msgh_remote_port=connection;header->msgh_local_port=response.value;header->msgh_id=0x7307;header->msgh_size=sizeof *header;
 auto result=mach_msg(header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT|MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0)|MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT),sizeof *header,sizeof bytes,response.value,3000,MACH_PORT_NULL);
 auto reply=(RectReply *)bytes;
 auto audit=(const mach_msg_audit_trailer_t *)(bytes+round_msg(header->msgh_size));
 printf("parent baseline: mach=%x id=%x size=%u result=%d senderPID=%d\n",result,header->msgh_id,header->msgh_size,header->msgh_size>=36?reply->result:-1,result==MACH_MSG_SUCCESS && audit->msgh_trailer_size>=sizeof *audit?audit_token_to_pid(audit->msgh_audit):0);fflush(stdout);
 bool valid=result==MACH_MSG_SUCCESS && header->msgh_id==0x736b && header->msgh_size==sizeof *reply && reply->result==KERN_SUCCESS;
 if(result==MACH_MSG_SUCCESS)mach_msg_destroy(header);
 need(valid,"native query packet works in its original process");
}
static int child(const char *name){
 mach_port_t broker=MACH_PORT_NULL;
 need(bootstrap_look_up(bootstrap_port,name,&broker)==KERN_SUCCESS,"find parent probe");
 Port response;alignas(8) unsigned char bytes[1024]{};auto header=(mach_msg_header_t *)bytes;
 header->msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
 header->msgh_remote_port=broker;header->msgh_local_port=response.value;header->msgh_id=hello;header->msgh_size=sizeof *header;
 auto received=mach_msg(header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,sizeof *header,sizeof bytes,response.value,3000,MACH_PORT_NULL);
 mach_port_deallocate(mach_task_self(),broker);
 need(received==MACH_MSG_SUCCESS,"receive connection send right from parent");
 auto transfer=(Transfer *)bytes;
 bool valid=header->msgh_size==sizeof *transfer && header->msgh_id==hello+1 && (header->msgh_bits&MACH_MSGH_BITS_COMPLEX) && transfer->body.msgh_descriptor_count==1 && transfer->connection.type==MACH_MSG_PORT_DESCRIPTOR && transfer->connection.disposition==MACH_MSG_TYPE_PORT_SEND && MACH_PORT_VALID(transfer->connection.name);
 if(!valid){mach_msg_destroy(header);need(false,"parent connection descriptor");}
 mach_port_t connection=transfer->connection.name;transfer->connection.name=MACH_PORT_NULL;mach_msg_destroy(header);
 memset(bytes,0,sizeof bytes);
 header->msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
 header->msgh_remote_port=connection;header->msgh_local_port=response.value;
 // REA SLSGetDockRectWithOrientation: request 0x7307, reply 0x736b.
 header->msgh_id=0x7307;header->msgh_size=sizeof *header;
 received=mach_msg(header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,sizeof *header,sizeof bytes,response.value,3000,MACH_PORT_NULL);
 mach_port_deallocate(mach_task_self(),connection);
 auto reply=(RectReply *)bytes;
 valid=received==MACH_MSG_SUCCESS && header->msgh_id==0x736b && header->msgh_size==sizeof *reply && !(header->msgh_bits&MACH_MSGH_BITS_COMPLEX) && !memcmp(&reply->ndr,&NDR_record,sizeof NDR_record) && reply->result==KERN_SUCCESS;
 if(!valid)fprintf(stderr,"read-only reply: mach=%x id=%x size=%u bits=%x result=%d\n",received,header->msgh_id,header->msgh_size,header->msgh_bits,header->msgh_size>=36?reply->result:-1);
 if(valid)printf("PASS: child pid=%d queried parent's WindowServer connection; rect=%g,%g,%g,%g reason=%d orientation=%d\n",getpid(),reply->x,reply->y,reply->width,reply->height,reply->reason,reply->orientation);
 if(received==MACH_MSG_SUCCESS)mach_msg_destroy(header);
 need(valid,"read-only WindowServer request on transferred connection");return 0;
}
static mach_port_t connectionPort(uint32_t &cid){
 auto main=(uint32_t(*)())dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
 need(mak4_skylight_build((void *)main),"admit inspected SkyLight image");
 (void)CGMainDisplayID();cid=main();need(cid!=0,"own main connection");
 Dl_info info{};need(dladdr((void *)main,&info),"locate SkyLight");
 uint32_t requestFields[2];memcpy(requestFields,(char *)info.dli_fbase+(0x186000970ull-0x185c01000ull),sizeof requestFields);
 printf("native geometry request constant: reserved=%x id=%x\n",requestFields[0],requestFields[1]);fflush(stdout);
 // REA CGSGetConnectionPortById 0x185c052c4; actual image base 0x185c01000.
 void *entry=(char *)info.dli_fbase+0x42c4;
 const uint32_t prologue[]={0xd503237f,0xd10103ff,0xa90157f6,0xa9024ff4};
 need(!memcmp(entry,prologue,sizeof prologue),"admit connection-port accessor instructions");
#if __has_feature(ptrauth_calls)
 entry=ptrauth_sign_unauthenticated(entry,ptrauth_key_function_pointer,0);
#endif
 auto get=(mach_port_t(*)(uint32_t))entry;
 mach_port_t port=get(cid);mach_port_type_t type=0;
 need(mach_port_type(mach_task_self(),port,&type)==KERN_SUCCESS && (type&MACH_PORT_TYPE_SEND),"own borrowed WindowServer send right");
 printf("connection port type=%x parentPID=%d\n",type,getpid());fflush(stdout);
 return port; // owned by SkyLight; our descriptor uses COPY_SEND
}
}
int main(int argc,char **argv){@autoreleasepool{try{
 if(argc==3 && !strcmp(argv[1],"--child"))return child(argv[2]);
 if(argc!=1)return 2;
 uint32_t cid=0;mach_port_t connection=connectionPort(cid);
 baseline(connection);
 Port broker(true);NSString *name=[NSString stringWithFormat:@"org.mak4.connection-transfer.%d",getpid()];
 need(bootstrap_register(bootstrap_port,(char *)name.UTF8String,broker.value)==KERN_SUCCESS,"register only our probe name");
 NSTask *task=[NSTask new];task.executableURL=[NSURL fileURLWithPath:@(argv[0])];task.arguments=@[@"--child",name];
 @try{
  need([task launchAndReturnError:nil],"launch only our child probe");
  alignas(8) unsigned char bytes[1024+MAX_TRAILER_SIZE]{};auto header=(mach_msg_header_t *)bytes;
  auto received=mach_msg(header,MACH_RCV_MSG|MACH_RCV_TIMEOUT|MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0)|MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT),0,sizeof bytes,broker.value,5000,MACH_PORT_NULL);
  need(received==MACH_MSG_SUCCESS,"receive child request");
  auto offset=round_msg(header->msgh_size);
  auto audit=(const mach_msg_audit_trailer_t *)(bytes+offset);
  bool valid=header->msgh_size==sizeof *header && header->msgh_id==hello && offset+sizeof *audit<=sizeof bytes && audit->msgh_trailer_type==MACH_MSG_TRAILER_FORMAT_0 && audit->msgh_trailer_size>=sizeof *audit && audit_token_to_pid(audit->msgh_audit)==task.processIdentifier && MACH_MSGH_BITS_REMOTE(header->msgh_bits)==MACH_MSG_TYPE_PORT_SEND_ONCE;
  if(!valid){mach_msg_destroy(header);need(false,"kernel audit identifies our child only");}
  Transfer reply{};reply.header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE,0)|MACH_MSGH_BITS_COMPLEX;
  reply.header.msgh_remote_port=header->msgh_remote_port;reply.header.msgh_id=hello+1;reply.header.msgh_size=sizeof reply;
  header->msgh_remote_port=MACH_PORT_NULL;header->msgh_bits&=~MACH_MSGH_BITS_REMOTE_MASK;mach_msg_destroy(header);
  reply.body.msgh_descriptor_count=1;reply.connection.name=connection;reply.connection.type=MACH_MSG_PORT_DESCRIPTOR;reply.connection.disposition=MACH_MSG_TYPE_COPY_SEND;
  auto sent=mach_msg(&reply.header,MACH_SEND_MSG|MACH_SEND_TIMEOUT,sizeof reply,0,MACH_PORT_NULL,2000,MACH_PORT_NULL);
  if(sent!=MACH_MSG_SUCCESS)mach_port_deallocate(mach_task_self(),reply.header.msgh_remote_port);
  need(sent==MACH_MSG_SUCCESS,"transfer only our connection right");
  [task waitUntilExit];need(task.terminationStatus==0,"child accepted read-only connection transfer");
  printf("PASS: own connection=%u remains with parent; no ownership claim or native process change.\n",cid);
 }@finally{
  auto unregistered=bootstrap_register(bootstrap_port,(char *)name.UTF8String,MACH_PORT_NULL);
  if(unregistered!=KERN_SUCCESS)fprintf(stderr,"probe unregister: %x\n",unregistered);
  if(task.running){[task terminate];[task waitUntilExit];}
 }
 return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
