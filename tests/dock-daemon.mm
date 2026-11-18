#import <Foundation/Foundation.h>
#include <mach/mach.h>
#include <mach/mig_errors.h>
#include <mach/ndr.h>
#include <mach/notify.h>
#include <servers/bootstrap.h>
#include <ApplicationServices/ApplicationServices.h>
#include <poll.h>
#include <unistd.h>
#include <stdexcept>
#include <initializer_list>
#include "../src/dock/preference-protocol.h"
#include "../src/dock/registration-protocol.h"
namespace dockCompatibility {
constexpr mach_msg_id_t booleanPreferenceMessage = MAK4_DOCK_BOOL_PREF_MSG;
constexpr mach_msg_id_t setBooleanPreferenceMessage = MAK4_DOCK_SET_BOOL_PREF_MSG;
constexpr mach_msg_id_t floatPreferenceMessage = MAK4_DOCK_FLOAT_PREF_MSG;
constexpr mach_msg_id_t setFloatPreferenceMessage = MAK4_DOCK_SET_FLOAT_PREF_MSG;
constexpr mach_msg_id_t orientationPreferenceMessage = MAK4_DOCK_ORIENTATION_PREF_MSG;
constexpr mach_msg_id_t workspaceCountMessage = MAK4_DOCK_WORKSPACE_COUNT_MSG;
constexpr mach_msg_id_t registerClientMessage = MAK4_DOCK_REGISTER_CLIENT_MSG;
using BooleanPreferenceRequest = mak4_dock_bool_pref_req;
using BooleanPreferenceReply = mak4_dock_bool_pref_reply;
using SetBooleanPreferenceRequest = mak4_dock_set_bool_pref_req;
using SetBooleanPreferenceReply = mak4_dock_set_bool_pref_reply;
using FloatPreferenceRequest = mak4_dock_bool_pref_req;
using FloatPreferenceReply = mak4_dock_float_pref_reply;
using SetFloatPreferenceRequest = mak4_dock_set_float_pref_req;
using SetFloatPreferenceReply = mak4_dock_set_bool_pref_reply;
using OrientationPreferenceReply = mak4_dock_orientation_pref_reply;
using WorkspaceCountReply = mak4_dock_workspace_count_reply;
using ClientRegistration = mak4_dock_client_registration;
using ClientGeometry = mak4_dock_client_geometry;
inline ClientRegistration clientRegistration(mach_port_t s, mach_port_t c, uint64_t id) {
 ClientRegistration r; mak4_dock_client_registration_init(&r, s, c, id); return r;
}
inline bool clientGeometry(const mach_msg_header_t *m, size_t n, ClientGeometry &o) {
 return mak4_dock_client_geometry_decode(m, n, &o) != 0;
}
}
#include <dlfcn.h>
#include "../src/dock/native-spaces.h"
#include "../src/dock/spring-preferences.h"
static void need(bool ok,const char *message){if(!ok)throw std::runtime_error(message);}
static void springSnapshots(){
 mak4_spring_preferences state;
 mak4_spring_init(&state);
 mak4_spring_update(&state,nullptr,nullptr);need(state.enabled && state.delay==0.668f,"absent global spring preferences use native initializer defaults");
 mak4_spring_update(&state,kCFBooleanFalse,(__bridge CFTypeRef)@0.5);need(!state.enabled && state.delay==1,"global spring delay is doubled, not copied verbatim");
 mak4_spring_update(&state,(__bridge CFTypeRef)@"true",(__bridge CFTypeRef)@"0.8");need(!state.enabled && state.delay==0.668f,"invalid enabled retains previous state; invalid delay restores native fallback");
 for(NSNumber *delay in @[@-3,@0,@0.05,@0.1,@0.25,@1.5]){
  mak4_spring_update(&state,kCFBooleanTrue,(__bridge CFTypeRef)delay);
  need(state.enabled && state.delay==fmaxf(0.2f,delay.floatValue*2),"spring delay uses native minimum and single-precision doubling");
 }
 puts("PASS: spring settings defaults, shared-source conversion, clamp and invalid-type refresh behavior.");
 NSString *name=[NSString stringWithFormat:@"org.mak4.dockd.test.spring.%d",getpid()];
 need(mak4_spring_start(&state,(__bridge CFStringRef)name),"start spring observer on an isolated notification name");
 float expected=state.delay;state.delay=-1;
 CFNotificationCenterPostNotification(CFNotificationCenterGetDistributedCenter(),(__bridge CFStringRef)name,nullptr,nullptr,true);
 NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:3];
 while(state.delay<0 && deadline.timeIntervalSinceNow>0)CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.01,true);
 need(state.available && state.delay==expected,"real distributed notification refreshes shared settings without writing user preferences");
 mak4_spring_stop(&state);state.delay=-1;
 CFNotificationCenterPostNotification(CFNotificationCenterGetDistributedCenter(),(__bridge CFStringRef)name,nullptr,nullptr,true);
 CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.1,false);
 need(!state.available && state.delay==-1,"stop removes spring observer before its owner is released");
 puts("PASS: isolated distributed spring notification refresh and observer teardown; user settings untouched.");
}
static void workspaceSnapshots(){
 int32_t count=-1;
 auto parse=[&](NSArray *displays){return mak4_dock_workspace_count((__bridge CFArrayRef)displays,&count)!=0;};
 NSArray *mixed=@[@{@"Spaces":@[@{@"type":@0,@"id64":@1},@{@"type":@4,@"id64":@2,@"WallSpace":@{@"type":@6,@"id64":@3}}]},@{@"Spaces":@[@{@"type":@0,@"id64":@4},@{@"type":@0,@"id64":@5}]}];
 need(parse(mixed) && count==3,"workspace count spans displays and excludes fullscreen/wall spaces");
 need(parse(@[@{@"Spaces":@[@{@"type":@0,@"id64":@6}]}]) && count==1,"fresh snapshot removes departed workspaces without a stale cache");
 for(NSArray *bad in @[@[],@[@{}],@[@{@"Spaces":@[]}],@[@{@"Spaces":@[@{}]}],@[@{@"Spaces":@[@{@"type":@"0",@"id64":@1}]}],@[@{@"Spaces":@[@{@"type":@0,@"id64":@0}]}],@[@{@"Spaces":@[@{@"type":@0,@"id64":@1},@{@"type":@0,@"id64":@1}]}],@[@{@"Spaces":@[@{@"type":@4,@"id64":@2}]}]])
  need(!parse(bad) && count==0,"malformed, duplicate or unavailable workspace state clears the count");
 puts("PASS: workspace snapshots cover multiple displays, fullscreen exclusion, changes and malformed state.");
}
static void workspaceContract(mach_port_t service,int32_t enabled,int32_t count){
 for(unsigned variant=0;variant<4;++variant){
  mach_port_t reply=MACH_PORT_NULL;
  need(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&reply)==KERN_SUCCESS,"allocate workspace reply port");
  alignas(8) unsigned char bytes[1024]{};auto header=(mach_msg_header_t *)bytes;
  header->msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
  header->msgh_remote_port=service;header->msgh_local_port=reply;
  header->msgh_id=dockCompatibility::workspaceCountMessage;
  mach_msg_size_t size=variant==1?28:variant==2?36:variant==3?28:24;
  if(variant==3)header->msgh_bits|=MACH_MSGH_BITS_COMPLEX; // valid zero-descriptor complex envelope
  header->msgh_size=size;
  auto result=mach_msg(header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,size,sizeof bytes,reply,2000,MACH_PORT_NULL);
  mach_port_destroy(mach_task_self(),reply);
  auto response=(dockCompatibility::WorkspaceCountReply *)bytes;
  need(result==MACH_MSG_SUCCESS && header->msgh_id==dockCompatibility::workspaceCountMessage+100,"workspace RPC replies promptly with native id");
  if(variant==0)need(header->msgh_size==44 && !response->result && !memcmp(&response->ndr,&NDR_record,sizeof NDR_record) && response->enabled==enabled && response->count==count,"workspace reply matches independent native HIServices reference");
  else need(header->msgh_size==sizeof(mig_reply_error_t) && response->result==MIG_BAD_ARGUMENTS,"workspace getter rejects extra fields and complex messages");
 }
 puts("PASS: isolated workspace RPC matches native count, wire sizes, reply id and malformed-message handling.");
}
struct Port {
 mach_port_t name=MACH_PORT_NULL;
 explicit Port(bool send=true){
  need(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&name)==KERN_SUCCESS,"allocate contract port");
  if(send)need(mach_port_insert_right(mach_task_self(),name,name,MACH_MSG_TYPE_MAKE_SEND)==KERN_SUCCESS,"create contract send right");
 }
 Port(const Port &)=delete;
 ~Port(){mach_port_destroy(mach_task_self(),name);}
};
static void noSenders(const Port &callback,const Port &notification){
 mach_port_t previous=MACH_PORT_NULL;
 need(mach_port_request_notification(mach_task_self(),callback.name,MACH_NOTIFY_NO_SENDERS,0,notification.name,MACH_MSG_TYPE_MAKE_SEND_ONCE,&previous)==KERN_SUCCESS,"request kernel callback-right release notification");
 if(MACH_PORT_VALID(previous))mach_port_deallocate(mach_task_self(),previous);
}
static void released(const Port &notification,bool expected){
 mach_no_senders_notification_t message{};
 auto result=mach_msg(&message.not_header,MACH_RCV_MSG|MACH_RCV_TIMEOUT,0,sizeof message,notification.name,expected?3000:0,MACH_PORT_NULL);
 need(expected?(result==MACH_MSG_SUCCESS && message.not_header.msgh_id==MACH_NOTIFY_NO_SENDERS):result==MACH_RCV_TIMED_OUT,expected?"kernel confirms callback send rights released":"callback retained while client is registered");
}
static void registration(mach_port_t service,mach_port_t callback,uint64_t serial,unsigned variant=0,kern_return_t expected=KERN_SUCCESS){
 Port reply(false);
 alignas(8) unsigned char bytes[1024]{};
 auto request=(dockCompatibility::ClientRegistration *)bytes;
 *request=dockCompatibility::clientRegistration(service,callback,serial);
 request->header.msgh_bits|=MACH_MSGH_BITS(0,MACH_MSG_TYPE_MAKE_SEND_ONCE);
 request->header.msgh_local_port=reply.name;
 mach_msg_size_t size=sizeof *request;
 if(variant==1)size-=4;
 if(variant==2)size+=4;
 if(variant==3)request->header.msgh_bits&=~MACH_MSGH_BITS_COMPLEX;
 if(variant==4)request->ndr.int_rep^=1;
 if(variant==5)request->body.msgh_descriptor_count=0;
 if(variant==6)request->processSerial=UINT64_MAX;
 if(variant==7)request->callback.name=MACH_PORT_NULL;
 request->header.msgh_size=size;
 auto result=mach_msg(&request->header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,size,sizeof bytes,reply.name,3000,MACH_PORT_NULL);
 auto response=(mig_reply_error_t *)bytes;
 need(result==MACH_MSG_SUCCESS && response->Head.msgh_id==dockCompatibility::registerClientMessage+100 && response->Head.msgh_size==sizeof *response && response->RetCode==expected,"registration acknowledgment or rejection matches native MIG shape");
}
static dockCompatibility::ClientGeometry geometry(const Port &callback){
 alignas(8) unsigned char bytes[1024]{};auto header=(mach_msg_header_t *)bytes;
 need(mach_msg(header,MACH_RCV_MSG|MACH_RCV_TIMEOUT,0,sizeof bytes,callback.name,3000,MACH_PORT_NULL)==MACH_MSG_SUCCESS,"initial geometry callback arrives");
 dockCompatibility::ClientGeometry result{};
 bool valid=dockCompatibility::clientGeometry(header,sizeof bytes,result);mach_msg_destroy(header);
 need(valid,"initial geometry uses the native 76-byte callback and NDR");return result;
}
static bool sameGeometry(const dockCompatibility::ClientGeometry &a,const dockCompatibility::ClientGeometry &b){
 auto close=[](double x,double y){return fabs(x-y)<.001;}; // native server stores float rectangles
 return close(a.x,b.x) && close(a.y,b.y) && close(a.width,b.width) && close(a.height,b.height) && a.reason==b.reason && a.orientation==b.orientation && a.reserved==b.reserved;
}
static void registrationContract(mach_port_t service,const Port &persistent,const Port &death){
 ProcessSerialNumber psn{};need(GetCurrentProcess(&psn)==noErr,"resolve this client's native PSN");
 uint64_t serial;static_assert(sizeof serial==sizeof psn,"opaque native serial");memcpy(&serial,&psn,sizeof serial);
 Port first,firstDeath(false);noSenders(first,firstDeath);
 // Compare the independent implementation with native Dock's own callback,
 // rather than constructing the expected geometry from our implementation.
 mach_port_t native=MACH_PORT_NULL;
 need(bootstrap_look_up(bootstrap_port,"com.apple.dock.server",&native)==KERN_SUCCESS,"find native Dock for independent reference");
 Port reference;
 auto request=dockCompatibility::clientRegistration(native,reference.name,serial);
 need(mach_msg(&request.header,MACH_SEND_MSG|MACH_SEND_TIMEOUT,sizeof request,0,MACH_PORT_NULL,2000,MACH_PORT_NULL)==MACH_MSG_SUCCESS,"register only this test client's PSN with native Dock");
 auto expected=geometry(reference);mach_port_deallocate(mach_task_self(),native);
 registration(service,first.name,serial);
 need(sameGeometry(expected,geometry(first)),"independent registration matches native Dock's rectangle, reason and orientation");
 for(unsigned variant=1;variant<=7;++variant)registration(service,first.name,serial,variant,variant==6?KERN_NO_ACCESS:MIG_BAD_ARGUMENTS);
 ProcessSerialNumber foreign{};pid_t foreignPID=0;
 need(GetFrontProcess(&foreign)==noErr && GetProcessPID(&foreign,&foreignPID)==noErr && foreignPID!=getpid(),"resolve another application's valid PSN without activating it");
 uint64_t foreignSerial;memcpy(&foreignSerial,&foreign,sizeof foreignSerial);
 registration(service,first.name,foreignSerial,0,KERN_NO_ACCESS);
 for(mach_msg_size_t size:{24u,28u,36u}){
  Port reply(false);alignas(8) unsigned char bytes[1024]{};
  auto header=(mach_msg_header_t *)bytes;
  header->msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
  header->msgh_remote_port=service;header->msgh_local_port=reply.name;
  header->msgh_id=dockCompatibility::orientationPreferenceMessage;header->msgh_size=size;
  auto result=mach_msg(header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,size,sizeof bytes,reply.name,3000,MACH_PORT_NULL);
  auto response=(dockCompatibility::OrientationPreferenceReply *)bytes;
  need(result==MACH_MSG_SUCCESS && header->msgh_id==dockCompatibility::orientationPreferenceMessage+100,"orientation RPC replies with native id");
  if(size==24)need(header->msgh_size==sizeof *response && !response->result && response->orientation==expected.orientation && response->pinning==2 && !response->status,"orientation reply matches native field order and system state");
  else need(header->msgh_size==sizeof(mig_reply_error_t) && response->result==MIG_BAD_ARGUMENTS,"orientation rejects extra fields without a misleading success");
 }
 mach_port_deallocate(mach_task_self(),first.name);released(firstDeath,false);
 noSenders(persistent,death);
 registration(service,persistent.name,serial);need(sameGeometry(expected,geometry(persistent)),"re-registration delivers initial geometry to the new callback");
 released(firstDeath,true); // replacing a callback must release the old right
 mach_port_deallocate(mach_task_self(),persistent.name);released(death,false);
 puts("PASS: native registration geometry, malformed requests, PSN ownership and callback replacement/right lifetime.");
}
static NSString *line(NSFileHandle *file){
 NSMutableData *data=[NSMutableData data];NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:5];
 while(data.length<4*1024*1024){
  int remaining=(int)(deadline.timeIntervalSinceNow*1000);need(remaining>0,"daemon event deadline");
  pollfd input{file.fileDescriptor,POLLIN,0};need(poll(&input,1,remaining)>0,"daemon output readiness");
  char byte;need(read(file.fileDescriptor,&byte,1)==1,"daemon output ended unexpectedly");
  if(byte=='\n')return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
  [data appendBytes:&byte length:1];
 }
 throw std::runtime_error("oversized daemon event");
}
static NSDictionary *event(NSPipe *output){
 NSString *text=line(output.fileHandleForReading);
 id value=[NSJSONSerialization JSONObjectWithData:[text dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
 need([value isKindOfClass:NSDictionary.class],"valid daemon JSON event");return value;
}
static void booleanSetters(mach_port_t service){
 using namespace dockCompatibility;
 for(uint32_t key:{1u,5u,6u,7u,8u,UINT32_MAX,0u,2u,3u,4u})for(int32_t value:{0,1,-1,INT32_MAX}){
  Port reply(false);alignas(8) unsigned char bytes[1024]{};
  auto request=(SetBooleanPreferenceRequest *)bytes;
  request->header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
  request->header.msgh_remote_port=service;request->header.msgh_local_port=reply.name;
  request->header.msgh_id=setBooleanPreferenceMessage;request->header.msgh_size=sizeof *request;
  request->ndr=NDR_record;request->key=key;request->value=value;
  auto result=mach_msg(&request->header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,sizeof *request,sizeof bytes,reply.name,2000,MACH_PORT_NULL);
  auto response=(SetBooleanPreferenceReply *)bytes;
  need(result==MACH_MSG_SUCCESS && response->header.msgh_id==setBooleanPreferenceMessage+100,"setter replies promptly using native message id");
  if(key==0 || key==2 || key==3 || key==4)need(response->header.msgh_size==36 && response->result==KERN_NOT_SUPPORTED,"stateful setter explicitly rejected without claiming a mutation");
  else need(response->header.msgh_size==40 && !response->result && !memcmp(&response->ndr,&NDR_record,sizeof NDR_record) && response->status==(key>=8?-50:0),"no-op setter and invalid key use native OSStatus and field order");
 }
 for(unsigned variant=0;variant<4;++variant){
  Port reply(false);alignas(8) unsigned char bytes[1024]{};
  auto request=(SetBooleanPreferenceRequest *)bytes;
  request->header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
  request->header.msgh_remote_port=service;request->header.msgh_local_port=reply.name;
  request->header.msgh_id=setBooleanPreferenceMessage;request->ndr=NDR_record;request->key=1;request->value=1;
  mach_msg_size_t size=variant==0?36:variant==1?44:40;
  if(variant==2)request->ndr.int_rep^=1;
  if(variant==3){request->header.msgh_bits|=MACH_MSGH_BITS_COMPLEX;((mach_msg_body_t *)(bytes+sizeof(mach_msg_header_t)))->msgh_descriptor_count=0;}
  request->header.msgh_size=size;
  auto result=mach_msg(&request->header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,size,sizeof bytes,reply.name,2000,MACH_PORT_NULL);
  auto response=(mig_reply_error_t *)bytes;
  need(result==MACH_MSG_SUCCESS && response->Head.msgh_id==setBooleanPreferenceMessage+100 && response->Head.msgh_size==36 && response->RetCode==MIG_BAD_ARGUMENTS,"setter rejects short, long, foreign-byte-order and complex requests");
 }
 puts("PASS: native no-op boolean setters, arbitrary values, invalid keys, unsupported state and malformed messages.");
}
static void springContract(mach_port_t service,float expected,bool enabled){
 using namespace dockCompatibility;
 // Verify literal native field offsets and sizes, independently of the daemon helpers.
 for(auto operation:{floatPreferenceMessage,setFloatPreferenceMessage,booleanPreferenceMessage}){
  for(uint32_t key:(operation==booleanPreferenceMessage?std::initializer_list<uint32_t>{6}:std::initializer_list<uint32_t>{2,3,UINT32_MAX,0,1})){
   Port reply(false);alignas(8) unsigned char bytes[1024]{};
   auto request=(SetFloatPreferenceRequest *)bytes;
   request->header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
   request->header.msgh_remote_port=service;request->header.msgh_local_port=reply.name;
   request->header.msgh_id=operation;request->ndr=NDR_record;request->key=key;
   request->value=9.5f;request->persist=-1;
   mach_msg_size_t size=operation==setFloatPreferenceMessage?44:36;request->header.msgh_size=size;
   auto result=mach_msg(&request->header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,size,sizeof bytes,reply.name,2000,MACH_PORT_NULL);
   auto header=(mach_msg_header_t *)bytes;auto error=(mig_reply_error_t *)bytes;
   need(result==MACH_MSG_SUCCESS && header->msgh_id==operation+100,"spring RPC uses native response id without timeout");
   if(key<2){need(header->msgh_size==36 && error->RetCode==KERN_NOT_SUPPORTED,"unimplemented magnification and tile-size state rejected explicitly");continue;}
   need(!error->RetCode,"spring RPC has successful native MIG result");
   if(operation==setFloatPreferenceMessage)need(header->msgh_size==40 && !((SetFloatPreferenceReply *)bytes)->status,"native float no-op setter and out-of-range keys reply noErr");
   else if(operation==booleanPreferenceMessage)need(header->msgh_size==44 && ((BooleanPreferenceReply *)bytes)->value==enabled && !((BooleanPreferenceReply *)bytes)->status,"boolean key 6 reports native shared spring setting");
   else need(header->msgh_size==44 && ((FloatPreferenceReply *)bytes)->value==(key==2?expected:0) && !((FloatPreferenceReply *)bytes)->status,"float getter matches native delay; out-of-range returns zero without paramErr");
  }
  if(operation==booleanPreferenceMessage)continue; // boolean malformed envelopes are covered separately
  for(unsigned variant=0;variant<4;++variant){
   Port reply(false);alignas(8) unsigned char bytes[1024]{};auto request=(SetFloatPreferenceRequest *)bytes;
   request->header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
   request->header.msgh_remote_port=service;request->header.msgh_local_port=reply.name;
   request->header.msgh_id=operation;request->ndr=NDR_record;request->key=2;
   mach_msg_size_t size=operation==setFloatPreferenceMessage?44:36;
   if(variant==0)size-=4;if(variant==1)size+=4;if(variant==2)request->ndr.int_rep^=1;
   if(variant==3){request->header.msgh_bits|=MACH_MSGH_BITS_COMPLEX;((mach_msg_body_t *)(bytes+24))->msgh_descriptor_count=0;}
   request->header.msgh_size=size;
   auto result=mach_msg(&request->header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,size,sizeof bytes,reply.name,2000,MACH_PORT_NULL);
   auto error=(mig_reply_error_t *)bytes;
   need(result==MACH_MSG_SUCCESS && error->Head.msgh_id==operation+100 && error->Head.msgh_size==36 && error->RetCode==MIG_BAD_ARGUMENTS,"float getter/setter reject malformed sizes, NDR and complex envelopes");
  }
 }
 puts("PASS: native spring boolean/float getters and no-op setter, unsupported state, bounds and malformed messages.");
}
int main(int argc,char **argv){@autoreleasepool{try{
 if(argc!=4)return 2;
 if(!strcmp(argv[1],"--exit-parent")){
  NSTask *orphan=[NSTask new];orphan.executableURL=[NSURL fileURLWithPath:@(argv[2])];orphan.arguments=@[@(argv[3])];
  NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];environment[@"MAK4_DOCK_PARENT_PID"]=[NSString stringWithFormat:@"%d",getpid()];orphan.environment=environment;
  NSPipe *ready=[NSPipe pipe];orphan.standardError=ready;orphan.standardOutput=[NSFileHandle fileHandleWithNullDevice];
  need([orphan launchAndReturnError:nil],"start parent-exit fixture");need([line(ready.fileHandleForReading) containsString:@"listening on"],"parent-exit daemon ready");
  return 0; // Deliberately leave the daemon to its kernel parent-exit event.
 }
 NSString *name=[NSString stringWithFormat:@"org.mak4.dockd.test.%d",getpid()];
 workspaceSnapshots();
 springSnapshots();
 auto nativeSpring=(float(*)())dlsym(RTLD_DEFAULT,"CoreDockGetSpringLoadingTime");
 auto nativeSpringEnabled=(bool(*)())dlsym(RTLD_DEFAULT,"CoreDockIsSpringLoadingEnabled");
 need(nativeSpring && nativeSpringEnabled,"find native spring-setting reference clients");
 float springDelay=nativeSpring();bool springEnabled=nativeSpringEnabled();
 auto nativeWorkspaces=(int32_t(*)(int32_t *,int32_t *))dlsym(RTLD_DEFAULT,"CoreDockGetWorkspacesCount");
 int32_t workspaceEnabled=-1,workspaceTotal=-1;
 need(nativeWorkspaces && !nativeWorkspaces(&workspaceEnabled,&workspaceTotal) && workspaceEnabled==1 && workspaceTotal>0,"read native HIServices workspace reference without redirecting it");
 NSTask *server=[NSTask new];server.executableURL=[NSURL fileURLWithPath:@(argv[1])];server.arguments=@[name];
 NSPipe *output=[NSPipe pipe],*diagnostic=[NSPipe pipe];server.standardOutput=output;server.standardError=diagnostic;
 NSMutableDictionary *serverEnvironment=[NSProcessInfo.processInfo.environment mutableCopy];serverEnvironment[@"MAK4_DOCK_PARENT_PID"]=[NSString stringWithFormat:@"%d",getpid()];server.environment=serverEnvironment;
 @try {
  need([server launchAndReturnError:nil],"start isolated daemon");
  need([line(diagnostic.fileHandleForReading) containsString:@"listening on"],"daemon service ready");
  need([event(output)[@"event"] isEqual:@"listening"],"daemon publishes readiness before client events");
  mach_port_t service=MACH_PORT_NULL;
  need(bootstrap_look_up(bootstrap_port,name.UTF8String,&service)==KERN_SUCCESS,"find isolated daemon");
  Port registeredCallback,callbackDeath(false);
  @try {
   registrationContract(service,registeredCallback,callbackDeath);
   workspaceContract(service,workspaceEnabled,workspaceTotal);
   booleanSetters(service);
   springContract(service,springDelay,springEnabled);
   for(uint32_t key:{1u,5u,7u,8u,UINT32_MAX,0u,4u}){
    alignas(8) unsigned char bytes[1024]={};
    auto request=(dockCompatibility::BooleanPreferenceRequest *)bytes;
    mach_port_t reply=MACH_PORT_NULL;need(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&reply)==KERN_SUCCESS,"allocate getter reply receiver");
    request->header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
    request->header.msgh_remote_port=service;request->header.msgh_local_port=reply;
    request->header.msgh_size=sizeof *request;request->header.msgh_id=0x17908;request->ndr=NDR_record;request->key=key;
    auto result=mach_msg(&request->header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,sizeof *request,sizeof bytes,reply,2000,MACH_PORT_NULL);
    mach_port_mod_refs(mach_task_self(),reply,MACH_PORT_RIGHT_RECEIVE,-1);
    auto response=(dockCompatibility::BooleanPreferenceReply *)bytes;
    need(result==MACH_MSG_SUCCESS && response->header.msgh_id==0x1796c,"getter reply uses native message id without timing out");
    if(key==0 || key==4)need(response->header.msgh_size==36 && response->result==KERN_NOT_SUPPORTED,"unimplemented preference state returns an explicit error");
    else need(response->header.msgh_size==44 && !response->result && response->value==(key==7?1:0) && response->status==(key>=8?-50:0),"constant getter remains unchanged after setters; invalid keys match native value/OSStatus fields");
   }
   puts("PASS: isolated native boolean RPC sizes, reply ids, values, invalid keys and unsupported state.");
   for(unsigned variant=0;variant<3;++variant){
    alignas(8) unsigned char bytes[1024]={};
    auto request=(dockCompatibility::BooleanPreferenceRequest *)bytes;
    mach_port_t reply=MACH_PORT_NULL;need(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&reply)==KERN_SUCCESS,"allocate malformed getter reply receiver");
    request->header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
    request->header.msgh_remote_port=service;request->header.msgh_local_port=reply;
    request->header.msgh_id=0x17908;request->ndr=NDR_record;request->key=1;
    mach_msg_size_t size=variant==0?32:variant==1?40:36;
    request->header.msgh_size=size;if(variant==2)request->ndr.int_rep^=1;
    auto result=mach_msg(&request->header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,size,sizeof bytes,reply,2000,MACH_PORT_NULL);
    mach_port_mod_refs(mach_task_self(),reply,MACH_PORT_RIGHT_RECEIVE,-1);
    auto error=(mig_reply_error_t *)bytes;
    need(result==MACH_MSG_SUCCESS && error->Head.msgh_id==0x1796c && error->Head.msgh_size==36 && error->RetCode==MIG_BAD_ARGUMENTS,"short, long and foreign-byte-order getters rejected without stale success");
   }
   // A real RPC for an unimplemented family must return an error, never success.
   alignas(8) unsigned char bytes[1024]={};auto request=(mig_reply_error_t *)bytes;
   mach_port_t reply=MACH_PORT_NULL;need(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&reply)==KERN_SUCCESS,"allocate reply receiver");
   request->Head.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
   request->Head.msgh_remote_port=service;request->Head.msgh_local_port=reply;request->Head.msgh_size=sizeof(mach_msg_header_t);request->Head.msgh_id=INT32_MAX;
   auto result=mach_msg(&request->Head,MACH_SEND_MSG|MACH_RCV_MSG|MACH_RCV_TIMEOUT,sizeof(mach_msg_header_t),sizeof bytes,reply,2000,MACH_PORT_NULL);
   mach_port_mod_refs(mach_task_self(),reply,MACH_PORT_RIGHT_RECEIVE,-1);
   need(result==MACH_MSG_SUCCESS && request->RetCode==MIG_BAD_ID,"unknown daemon RPC explicitly rejected");
  }@finally{mach_port_deallocate(mach_task_self(),service);}
  NSTask *getters=[NSTask new];getters.executableURL=[NSURL fileURLWithPath:@(argv[2])];getters.arguments=@[@"--get-compat-booleans"];
  NSMutableDictionary *getterEnvironment=[NSProcessInfo.processInfo.environment mutableCopy];
  getterEnvironment[@"DYLD_INSERT_LIBRARIES"]=@(argv[3]);getterEnvironment[@"MAK4_DOCK_TEST_SERVICE"]=name;getters.environment=getterEnvironment;
  need([getters launchAndReturnError:nil],"launch real HIServices getter client");[getters waitUntilExit];need(getters.terminationStatus==0,"real HIServices getters accept independent replies");
  NSTask *setters=[NSTask new];setters.executableURL=getters.executableURL;setters.arguments=@[@"--set-compat-booleans"];setters.environment=getterEnvironment;
  need([setters launchAndReturnError:nil],"launch real HIServices boolean setter client");[setters waitUntilExit];need(setters.terminationStatus==0,"real HIServices setters accept independent reply and keep constant getters unchanged");
  NSTask *spring=[NSTask new];spring.executableURL=getters.executableURL;
  spring.arguments=@[@"--spring-compat",[NSString stringWithFormat:@"%a",(double)springDelay],springEnabled?@"1":@"0"];spring.environment=getterEnvironment;
  need([spring launchAndReturnError:nil],"launch real HIServices spring clients");[spring waitUntilExit];need(spring.terminationStatus==0,"real HIServices spring clients reach isolated receiver and preserve settings");
  NSTask *orientation=[NSTask new];orientation.executableURL=getters.executableURL;orientation.arguments=@[@"--get-compat-orientation"];orientation.environment=getterEnvironment;
  need([orientation launchAndReturnError:nil],"launch real HIServices orientation client");[orientation waitUntilExit];need(orientation.terminationStatus==0,"real HIServices orientation getter accepts independent reply");
  NSTask *workspaces=[NSTask new];workspaces.executableURL=getters.executableURL;
  workspaces.arguments=@[@"--get-compat-workspaces",[@(workspaceEnabled) stringValue],[@(workspaceTotal) stringValue]];workspaces.environment=getterEnvironment;
  need([workspaces launchAndReturnError:nil],"launch real HIServices workspace client");[workspaces waitUntilExit];need(workspaces.terminationStatus==0,"real HIServices workspace getter accepts independent reply");
  NSTask *registration=[NSTask new];registration.executableURL=[NSURL fileURLWithPath:@(argv[2])];registration.arguments=@[@"--register-compat-client"];
  registration.environment=getterEnvironment;
  need([registration launchAndReturnError:nil],"launch real HIServices registration producer");[registration waitUntilExit];need(registration.terminationStatus==0,"real HIServices producer accepts independent registration");
  for(NSNumber *withoutClear in @[@NO,@YES]){
   NSString *label=@"7 • Küçük 🐧";
   NSTask *client=[NSTask new];client.executableURL=[NSURL fileURLWithPath:@(argv[2])];
   NSMutableArray *args=[NSMutableArray arrayWithArray:@[@"--label-base64",[[label dataUsingEncoding:NSUTF8StringEncoding] base64EncodedStringWithOptions:0],@"--hold"]];
   if(withoutClear.boolValue)[args addObject:@"--exit-with-badge"];client.arguments=args;
   NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];
   environment[@"DYLD_INSERT_LIBRARIES"]=@(argv[3]);environment[@"MAK4_DOCK_TEST_SERVICE"]=name;client.environment=environment;
   NSPipe *input=[NSPipe pipe];client.standardInput=input;
   @try {
    need([client launchAndReturnError:nil],"launch native badge client");
    NSDictionary *set=event(output);
    need([set[@"event"] isEqual:@"set"] && [set[@"pid"] intValue]==client.processIdentifier && [set[@"label"] isEqual:label],"daemon stores exact label under audited sender");
    if(withoutClear.boolValue)[input.fileHandleForWriting closeFile];
    else [input.fileHandleForWriting writeData:[@"c" dataUsingEncoding:NSUTF8StringEncoding]];
    NSDictionary *removed=event(output);
    need([removed[@"event"] isEqual:(withoutClear.boolValue?@"exit":@"clear")] && [removed[@"pid"] isEqual:set[@"pid"]] && [removed[@"pidVersion"] isEqual:set[@"pidVersion"]] && removed[@"label"]==NSNull.null,"badge removed by native clear or owner exit, retaining incarnation identity");
    if(!withoutClear.boolValue)[input.fileHandleForWriting closeFile];
    [client waitUntilExit];need(client.terminationStatus==0,"native client exits cleanly");
   }@finally{if(client.running)[client terminate];}
  }
  [server terminate];[server waitUntilExit];need(server.terminationStatus==0,"daemon stops on SIGTERM");
  released(callbackDeath,true);
  mach_port_t dead=MACH_PORT_NULL;auto result=bootstrap_look_up(bootstrap_port,name.UTF8String,&dead);
  if(result==KERN_SUCCESS)mach_port_deallocate(mach_task_self(),dead);
  need(result!=KERN_SUCCESS,"daemon service removed on stop");
  NSString *orphanName=[name stringByAppendingString:@".parent-exit"];
  NSTask *parent=[NSTask new];parent.executableURL=[NSURL fileURLWithPath:@(argv[0])];
  parent.arguments=@[@"--exit-parent",@(argv[1]),orphanName];need([parent launchAndReturnError:nil],"launch parent-exit fixture");[parent waitUntilExit];need(parent.terminationStatus==0,"parent-exit fixture completed");
  NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:5];
  do{
   dead=MACH_PORT_NULL;result=bootstrap_look_up(bootstrap_port,orphanName.UTF8String,&dead);
   if(result==KERN_SUCCESS){mach_port_deallocate(mach_task_self(),dead);usleep(10000);}
  }while(result==KERN_SUCCESS && deadline.timeIntervalSinceNow>0);
  need(result!=KERN_SUCCESS,"temporary daemon stops when its test parent exits");
  puts("PASS: independent daemon stores/clears native Unicode badges, expires exited owners, rejects unsupported RPC and releases its service.");
 }@finally{if(server.running){[server terminate];[server waitUntilExit];}}
 return 0;
}catch(const std::exception &error){fprintf(stderr,"FAIL: %s\n",error.what());return 1;}}}
