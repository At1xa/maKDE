// Independent Dock compatibility daemon: badges, registration and verified getters.
// Receives HIServices requests on its own org.mak4.dockd*
// service, authenticated by the kernel audit trailer, and reports badge state as
// JSON lines on stdout. It never claims, looks up or reads native Dock services.
// Event driven only: Mach receive, process exit and signal dispatch sources.
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <mach/mach.h>
#include <mach/mig_errors.h>
#include <servers/bootstrap.h>
#include <bsm/libbsm.h>
#include <dispatch/dispatch.h>
#include <ApplicationServices/ApplicationServices.h>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include "label-protocol.h"
#include "preference-protocol.hpp"
#include "registration-protocol.hpp"
#include "native-geometry.h"

static bool readDockGeometry(dockCompatibility::ClientGeometry &out) {
 mak4_dock_geometry geometry;
 if(!mak4_dock_geometry_read(&geometry))return false;
 out={};out.ndr=NDR_record;
 out.x=geometry.frame.origin.x;out.y=geometry.frame.origin.y;
 out.width=geometry.frame.size.width;out.height=geometry.frame.size.height;
 out.reason=geometry.reason;out.orientation=geometry.orientation;
 return true;
}
#include "native-spaces.h"
#include "spring-preferences.h"
using LabelRequest = mak4_label_request;
// bootstrap_register is deprecated but is the unprivileged way to publish our own name.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace {
constexpr char servicePrefix[]="org.mak4.dockd";
// Implemented requests fit in 116 bytes inline; anything larger than this
// buffer is dequeued and destroyed by the kernel (MACH_RCV_TOO_LARGE without
// MACH_RCV_LARGE), including its rights and OOL memory.
constexpr size_t inlineLimit=4096;
constexpr unsigned drainBatch=64; // the receive source stays armed while messages remain

using Owner=std::pair<pid_t,int>; // audited pid, pid version
struct Badge {CFStringRef label=nullptr;dispatch_source_t watcher=nullptr;audit_token_t audit{};};
std::map<Owner,Badge> badges;
struct Client {mach_port_t port;dispatch_source_t death;uint64_t generation;};
std::map<Owner,Client> clients;
uint64_t clientGeneration=0;
mak4_spring_preferences springPreferences;
std::string service;
mach_port_t port=MACH_PORT_NULL;
bool registered=false,stopping=false;
dispatch_source_t receiver=nullptr,terminate=nullptr,interrupt=nullptr;
dispatch_source_t parentWatch=nullptr;
void stop(int status);

void json(std::string &out,CFStringRef text){
 out+='"';
 for(CFIndex i=0;i<CFStringGetLength(text);++i){UniChar c=CFStringGetCharacterAtIndex(text,i);
  if(c=='"' || c=='\\'){out+='\\';out+=(char)c;}
  else if(c<0x20 || c>0x7e){char escaped[8];snprintf(escaped,sizeof escaped,"\\u%04x",c);out+=escaped;}
  else out+=(char)c;
 }
 out+='"';
}
void emit(const Owner &owner,CFStringRef label,const char *event){
 std::string line="{\"pid\":"+std::to_string(owner.first)+",\"pidVersion\":"+std::to_string(owner.second)+",\"label\":";
 if(label)json(line,label);else line+="null";
 line+=",\"event\":\"";line+=event;line+="\"}\n";
 // A closed consumer is a shutdown request, not a reason to keep stale state.
 if(fwrite(line.data(),1,line.size(),stdout)!=line.size() || fflush(stdout))stop(1);
}
void drop(const Owner &owner,const char *event){
 auto found=badges.find(owner);if(found==badges.end())return;
 dispatch_source_cancel(found->second.watcher);
 dispatch_release(found->second.watcher);
 if(found->second.label)CFRelease(found->second.label);
 badges.erase(found);
 emit(owner,nullptr,event);
}
// True while the process at owner.first is still the audited incarnation.
bool alive(const audit_token_t &audit){
 CFDataRef token=CFDataCreate(nullptr,(const UInt8 *)&audit,sizeof audit);
 const void *key=kSecGuestAttributeAudit,*value=token;
 CFDictionaryRef attributes=CFDictionaryCreate(nullptr,&key,&value,1,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
 SecCodeRef guest=nullptr;
 OSStatus result=SecCodeCopyGuestWithAttributes(nullptr,attributes,kSecCSDefaultFlags,&guest);
 if(guest)CFRelease(guest);CFRelease(attributes);CFRelease(token);
 return result==errSecSuccess;
}
bool watch(const Owner &owner,Badge &badge){
 Owner identity=owner; // blocks must capture a value, not this reference parameter
 badge.watcher=dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,(uintptr_t)owner.first,DISPATCH_PROC_EXIT,dispatch_get_main_queue());
 if(!badge.watcher)return false;
 // Handlers capture the full owner, so an exit for one incarnation can never
 // remove state stored for a later process that reused the pid.
 dispatch_source_set_event_handler(badge.watcher,^{drop(identity,"exit");});
 // Runs once the kernel watch is installed. If the audited process is already
 // gone (or the pid was reused before installation), the watch may belong to
 // someone else, so the badge is removed instead of trusted.
 dispatch_source_set_registration_handler(badge.watcher,^{auto found=badges.find(identity);if(found!=badges.end() && !alive(found->second.audit))drop(identity,"exit");});
 dispatch_resume(badge.watcher);
 return true;
}
void store(const Owner &owner,CFStringRef text,const audit_token_t &audit){
 if(!text){
  if(badges.count(owner))drop(owner,"clear");
  else emit(owner,nullptr,"clear");
  return;
 }
 auto found=badges.find(owner);
 if(found==badges.end()){
  if(!alive(audit)){fprintf(stderr,"mak4-dockd: label from exited pid %d ignored\n",owner.first);return;}
  found=badges.emplace(owner,Badge{}).first;
  found->second.audit=audit;
  // Without an exit watch the badge could outlive its owner, so it is not kept.
  if(!watch(owner,found->second)){badges.erase(found);fprintf(stderr,"mak4-dockd: cannot watch pid %d\n",owner.first);return;}
 }
 if(found->second.label)CFRelease(found->second.label);
 found->second.label=CFStringCreateCopy(nullptr,text);
 emit(owner,found->second.label,"set");
}

// Consume the reply right exactly once, for both typed replies and MIG errors.
void sendReply(mach_msg_header_t *request,mach_msg_header_t *reply,mach_msg_size_t size){
 auto disposition=MACH_MSGH_BITS_REMOTE(request->msgh_bits);
 if(!MACH_PORT_VALID(request->msgh_remote_port) || (disposition!=MACH_MSG_TYPE_PORT_SEND_ONCE && disposition!=MACH_MSG_TYPE_PORT_SEND))return;
 reply->msgh_bits=MACH_MSGH_BITS(disposition==MACH_MSG_TYPE_PORT_SEND_ONCE?MACH_MSG_TYPE_MOVE_SEND_ONCE:MACH_MSG_TYPE_MOVE_SEND,0);
 reply->msgh_size=size;
 reply->msgh_remote_port=request->msgh_remote_port;
 reply->msgh_id=(mach_msg_id_t)((uint32_t)request->msgh_id+100u);
 request->msgh_remote_port=MACH_PORT_NULL;
 request->msgh_bits&=~MACH_MSGH_BITS_REMOTE_MASK;
 // A zero send timeout never waits; a full or dead client loses its reply.
 auto sent=mach_msg(reply,MACH_SEND_MSG|MACH_SEND_TIMEOUT,size,0,MACH_PORT_NULL,0,MACH_PORT_NULL);
 if(sent!=MACH_MSG_SUCCESS)mach_msg_destroy(reply);
}
void fail(mach_msg_header_t *request,kern_return_t code){
 mig_reply_error_t reply{};reply.NDR=NDR_record;reply.RetCode=code;
 sendReply(request,&reply.Head,sizeof reply);
}
void forgetClient(const Owner &owner){
 auto found=clients.find(owner);if(found==clients.end())return;
 // The cancellation handler releases the send right after the source has
 // stopped using it. No scan or process-liveness timer is needed.
 dispatch_source_cancel(found->second.death);dispatch_release(found->second.death);
 clients.erase(found);
}
void registerClient(dockCompatibility::ClientRegistration &request,const Owner &owner,const audit_token_t &audit){
 using namespace dockCompatibility;
 if(!clientRegistration(request)){fail(&request.header,MIG_BAD_ARGUMENTS);return;}
 ProcessSerialNumber serial{};memcpy(&serial,&request.processSerial,sizeof serial);
 pid_t pid=0;
 if(GetProcessPID(&serial,&pid)!=noErr || pid!=owner.first || !alive(audit)){
  fail(&request.header,KERN_NO_ACCESS);return;
 }
 ClientGeometry geometry{};
 if(!readDockGeometry(geometry)){fail(&request.header,KERN_NOT_SUPPORTED);return;}
 mach_port_t callback=request.callback.name;
 auto death=dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_SEND,callback,DISPATCH_MACH_SEND_DEAD,dispatch_get_main_queue());
 if(!death){fail(&request.header,KERN_RESOURCE_SHORTAGE);return;}
 Owner identity=owner;uint64_t generation=++clientGeneration;
 dispatch_source_set_event_handler(death,^{
  auto found=clients.find(identity);
  if(found!=clients.end() && found->second.generation==generation)forgetClient(identity);
 });
 dispatch_source_set_cancel_handler(death,^{mach_port_deallocate(mach_task_self(),callback);});
 forgetClient(owner);
 clients.emplace(owner,Client{callback,death,generation});
 request.callback.name=MACH_PORT_NULL; // our source now owns the received right
 dispatch_resume(death);
 // Native Dock queues the initial callback off its main loop with a 2000 ms
 // send deadline (0x100018e18). A full client's queue cannot block our server.
 if(mach_port_mod_refs(mach_task_self(),callback,MACH_PORT_RIGHT_SEND,1)!=KERN_SUCCESS){
  forgetClient(owner);fail(&request.header,KERN_INVALID_RIGHT);return;
 }
 dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT,0),^{
  ClientGeometry message=geometry;
  message.header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,0);
  message.header.msgh_remote_port=callback;message.header.msgh_size=sizeof message;
  message.header.msgh_id=clientGeometryMessage;
  auto sent=mach_msg(&message.header,MACH_SEND_MSG|MACH_SEND_TIMEOUT,sizeof message,0,MACH_PORT_NULL,2000,MACH_PORT_NULL);
  mach_port_deallocate(mach_task_self(),callback);
  if(sent!=MACH_MSG_SUCCESS)dispatch_async(dispatch_get_main_queue(),^{
   auto found=clients.find(identity);
   if(found!=clients.end() && found->second.generation==generation)forgetClient(identity);
  });
 });
 fail(&request.header,KERN_SUCCESS); // optional synchronous MIG acknowledgment
}
void handle(mach_msg_header_t *header,size_t capacity){
 size_t offset=round_msg(header->msgh_size);
 auto trailer=(const mach_msg_audit_trailer_t *)((const char *)header+offset);
 if(header->msgh_size<sizeof *header || offset+sizeof *trailer>capacity || trailer->msgh_trailer_type!=MACH_MSG_TRAILER_FORMAT_0 || trailer->msgh_trailer_size<sizeof *trailer){
  fprintf(stderr,"mak4-dockd: message 0x%x without audit trailer rejected\n",header->msgh_id);
  fail(header,KERN_NO_ACCESS);return;
 }
 Owner owner{audit_token_to_pid(trailer->msgh_audit),audit_token_to_pidversion(trailer->msgh_audit)};
 if(audit_token_to_euid(trailer->msgh_audit)!=geteuid() || owner.first<=0){
  fprintf(stderr,"mak4-dockd: message 0x%x from foreign sender pid %d rejected\n",header->msgh_id,owner.first);
  fail(header,KERN_NO_ACCESS);return;
 }
 if(header->msgh_id==dockCompatibility::registerClientMessage){
  if(header->msgh_size!=sizeof(dockCompatibility::ClientRegistration)){fail(header,MIG_BAD_ARGUMENTS);return;}
  registerClient(*(dockCompatibility::ClientRegistration *)header,owner,trailer->msgh_audit);return;
 }
 if(header->msgh_id==dockCompatibility::workspaceCountMessage){
  using namespace dockCompatibility;
  if(header->msgh_size!=sizeof(mach_msg_header_t) || (header->msgh_bits&MACH_MSGH_BITS_COMPLEX)){fail(header,MIG_BAD_ARGUMENTS);return;}
  WorkspaceCountReply reply{};reply.ndr=NDR_record;
  if(!mak4_dock_workspace_read(&reply.count)){fail(header,KERN_NOT_SUPPORTED);return;}
  reply.enabled=1;
  sendReply(header,&reply.header,sizeof reply);return;
 }
 if(header->msgh_id==dockCompatibility::orientationPreferenceMessage){
  using namespace dockCompatibility;
  if(header->msgh_size!=sizeof(mach_msg_header_t) || (header->msgh_bits&MACH_MSGH_BITS_COMPLEX)){fail(header,MIG_BAD_ARGUMENTS);return;}
  ClientGeometry geometry{};
  if(!readDockGeometry(geometry)){fail(header,KERN_NOT_SUPPORTED);return;}
  OrientationPreferenceReply reply{};reply.ndr=NDR_record;
  reply.orientation=geometry.orientation;
  reply.pinning=2; // Native Dock 0x1000658e4 always returns center pinning.
  sendReply(header,&reply.header,sizeof reply);return;
 }
 if(header->msgh_id==dockCompatibility::floatPreferenceMessage){
  using namespace dockCompatibility;
  if(header->msgh_size!=sizeof(FloatPreferenceRequest) || (header->msgh_bits&MACH_MSGH_BITS_COMPLEX)){fail(header,MIG_BAD_ARGUMENTS);return;}
  auto request=(const FloatPreferenceRequest *)header;
  if(memcmp(&request->ndr,&NDR_record,sizeof NDR_record)){fail(header,MIG_BAD_ARGUMENTS);return;}
  FloatPreferenceReply reply{};reply.ndr=NDR_record;
  if(request->key==2){
   if(!springPreferences.available){fail(header,KERN_NOT_SUPPORTED);return;}
   reply.value=springPreferences.delay;
  }else if(request->key<=2){fail(header,KERN_NOT_SUPPORTED);return;}
  // Native 0x100065548: out-of-range float keys return zero and noErr.
  sendReply(header,&reply.header,sizeof reply);return;
 }
 if(header->msgh_id==dockCompatibility::setFloatPreferenceMessage){
  using namespace dockCompatibility;
  if(header->msgh_size!=sizeof(SetFloatPreferenceRequest) || (header->msgh_bits&MACH_MSGH_BITS_COMPLEX)){fail(header,MIG_BAD_ARGUMENTS);return;}
  auto request=(const SetFloatPreferenceRequest *)header;
  if(memcmp(&request->ndr,&NDR_record,sizeof NDR_record)){fail(header,MIG_BAD_ARGUMENTS);return;}
  // 0x100378d38 key 2 -> 0x1000662bc (ret): ignores value and persist.
  if(request->key<2){fail(header,KERN_NOT_SUPPORTED);return;}
  SetFloatPreferenceReply reply{};reply.ndr=NDR_record;
  sendReply(header,&reply.header,sizeof reply);return;
 }
 if(header->msgh_id==dockCompatibility::setBooleanPreferenceMessage){
  using namespace dockCompatibility;
  if(header->msgh_size!=sizeof(SetBooleanPreferenceRequest) || (header->msgh_bits&MACH_MSGH_BITS_COMPLEX)){
   fail(header,MIG_BAD_ARGUMENTS);return;
  }
  auto request=(const SetBooleanPreferenceRequest *)header;
  if(memcmp(&request->ndr,&NDR_record,sizeof NDR_record)){fail(header,MIG_BAD_ARGUMENTS);return;}
  SetBooleanPreferenceReply reply{};reply.ndr=NDR_record;
  if(!setBooleanPreference(request->key,reply.status)){fail(header,KERN_NOT_SUPPORTED);return;}
  sendReply(header,&reply.header,sizeof reply);return;
 }
 if(header->msgh_id==dockCompatibility::booleanPreferenceMessage){
  using namespace dockCompatibility;
  if(header->msgh_size!=sizeof(BooleanPreferenceRequest) || (header->msgh_bits&MACH_MSGH_BITS_COMPLEX)){
   fail(header,MIG_BAD_ARGUMENTS);return;
  }
  auto request=(const BooleanPreferenceRequest *)header;
  if(memcmp(&request->ndr,&NDR_record,sizeof NDR_record)){fail(header,MIG_BAD_ARGUMENTS);return;}
  BooleanPreferenceReply reply{};reply.ndr=NDR_record;
  if(request->key==6){
   if(!springPreferences.available){fail(header,KERN_NOT_SUPPORTED);return;}
   reply.value=springPreferences.enabled;
  }else if(!booleanPreference(request->key,reply.value,reply.status)){fail(header,KERN_NOT_SUPPORTED);return;}
  sendReply(header,&reply.header,sizeof reply);return;
 }
 if(header->msgh_id!=MAK4_PROCESS_LABEL_MESSAGE){
  fprintf(stderr,"mak4-dockd: unimplemented message 0x%x from pid %d\n",header->msgh_id,owner.first);
  fail(header,MIG_BAD_ID);return;
 }
 // Native label sends are one-way; a reply right means a different contract.
 if(header->msgh_size!=sizeof(LabelRequest) || MACH_PORT_VALID(header->msgh_remote_port)){
  fprintf(stderr,"mak4-dockd: malformed label message from pid %d\n",owner.first);
  fail(header,MIG_BAD_ARGUMENTS);return;
 }
 // The request's process serial is client supplied; ownership is the audited sender.
 CFStringRef text=nullptr;std::string error;
 if(const char *failure=mak4_dock_label_decode((const LabelRequest *)header,&text)){
  error=failure;
  fprintf(stderr,"mak4-dockd: label from pid %d rejected: %s\n",owner.first,error.c_str());return;
 }
 store(owner,text,trailer->msgh_audit);
 if(text)CFRelease(text);
}
void drain(){
 alignas(8) static unsigned char bytes[inlineLimit+MAX_TRAILER_SIZE];
 auto header=(mach_msg_header_t *)bytes;
 auto options=MACH_RCV_MSG|MACH_RCV_TIMEOUT|MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0)|MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
 for(unsigned count=0;count<drainBatch && !stopping;++count){
  memset(bytes,0,sizeof bytes);
  // Zero timeout is a non-blocking poll of a queue the kernel reported ready.
  auto received=mach_msg(header,options,0,sizeof bytes,port,0,MACH_PORT_NULL);
  if(received==MACH_RCV_TIMED_OUT)return;
  if(received==MACH_RCV_TOO_LARGE){fputs("mak4-dockd: oversized message discarded\n",stderr);continue;}
  if(received!=MACH_MSG_SUCCESS){fprintf(stderr,"mak4-dockd: receive failed: 0x%x\n",received);return;}
  @autoreleasepool{handle(header,sizeof bytes);}
  // Releases transferred rights and OOL memory, including the label payload.
  mach_msg_destroy(header);
 }
}

int exitStatus=0;
void release(){
 if(port!=MACH_PORT_NULL){
  mach_port_mod_refs(mach_task_self(),port,MACH_PORT_RIGHT_RECEIVE,-1);
  mach_port_deallocate(mach_task_self(),port); // our make-send right; the name dies with it
  port=MACH_PORT_NULL;
 }
 fflush(stdout);
 exit(exitStatus);
}
void stop(int status){
 if(stopping)return;
 stopping=true;exitStatus=status;
 mak4_spring_stop(&springPreferences);
 if(registered){
  // Clears only our own name; the native Dock namespace is never touched.
  auto result=bootstrap_register(bootstrap_port,(char *)service.c_str(),MACH_PORT_NULL);
  if(result!=KERN_SUCCESS)fprintf(stderr,"mak4-dockd: unregister %s: 0x%x\n",service.c_str(),result);
  registered=false;
 }
 for(auto &entry:badges){dispatch_source_cancel(entry.second.watcher);dispatch_release(entry.second.watcher);if(entry.second.label)CFRelease(entry.second.label);}
 badges.clear();
 while(!clients.empty())forgetClient(clients.begin()->first);
 for(auto source:{terminate,interrupt,parentWatch})if(source){dispatch_source_cancel(source);dispatch_release(source);}
 parentWatch=nullptr;
 terminate=interrupt=nullptr;
 // The receive right is destroyed only after its source has stopped using it.
 if(receiver){dispatch_source_cancel(receiver);dispatch_release(receiver);receiver=nullptr;}
 else release();
}
dispatch_source_t onSignal(int number){
 signal(number,SIG_IGN);
 auto source=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,(uintptr_t)number,0,dispatch_get_main_queue());
 dispatch_source_set_event_handler(source,^{stop(0);});
 dispatch_resume(source);
 return source;
}
bool validName(const char *name){
 size_t prefix=sizeof servicePrefix-1,length=strlen(name);
 if(length>=sizeof(name_t) || strncmp(name,servicePrefix,prefix))return false;
 if(length>prefix && (name[prefix]!='.' || length==prefix+1))return false;
 for(size_t i=prefix;i<length;++i){
  char c=name[i];
  if(!(isalnum((unsigned char)c) || c=='.' || c=='-' || c=='_'))return false;
 }
 return true;
}
}

int main(int argc,char **argv){
 if(argc!=2){fprintf(stderr,"usage: %s SERVICE_NAME  (org.mak4.dockd or org.mak4.dockd.<suffix>)\n",argv[0]);return 2;}
 if(!validName(argv[1])){fprintf(stderr,"mak4-dockd: service name must be %s or %s.<suffix>\n",servicePrefix,servicePrefix);return 2;}
 service=argv[1];
 signal(SIGPIPE,SIG_IGN);
 setvbuf(stdout,nullptr,_IOLBF,0);
 terminate=onSignal(SIGTERM);interrupt=onSignal(SIGINT);
 auto result=mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&port);
 if(result!=KERN_SUCCESS){fprintf(stderr,"mak4-dockd: allocate receiver: 0x%x\n",result);port=MACH_PORT_NULL;stop(1);}
 result=mach_port_insert_right(mach_task_self(),port,port,MACH_MSG_TYPE_MAKE_SEND);
 if(result!=KERN_SUCCESS){
  fprintf(stderr,"mak4-dockd: create send right: 0x%x\n",result);
  mach_port_mod_refs(mach_task_self(),port,MACH_PORT_RIGHT_RECEIVE,-1);port=MACH_PORT_NULL;stop(1);
 }
 // bootstrap_register refuses names that are already active, so an existing
 // owner of SERVICE_NAME is never displaced.
 result=bootstrap_register(bootstrap_port,(char *)service.c_str(),port);
 if(result!=KERN_SUCCESS){fprintf(stderr,"mak4-dockd: register %s: 0x%x\n",service.c_str(),result);stop(1);}
 registered=true;
 receiver=dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,port,0,dispatch_get_main_queue());
 dispatch_source_set_event_handler(receiver,^{drain();});
 dispatch_source_set_cancel_handler(receiver,^{release();});
 dispatch_resume(receiver);
 if(const char *value=getenv("MAK4_DOCK_PARENT_PID")){
  char *end=nullptr;long parsed=strtol(value,&end,10);
  if(!end || *end || parsed<=1 || parsed>INT32_MAX || parsed!=getppid()){fputs("mak4-dockd: invalid parent\n",stderr);stop(1);dispatch_main();}
  pid_t parent=(pid_t)parsed;
  parentWatch=dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,(uintptr_t)parent,DISPATCH_PROC_EXIT,dispatch_get_main_queue());
  if(!parentWatch){stop(1);dispatch_main();}
  dispatch_source_set_event_handler(parentWatch,^{stop(0);});
  dispatch_source_set_registration_handler(parentWatch,^{if(getppid()!=parent)stop(0);});
  dispatch_resume(parentWatch);
 }
 mak4_spring_init(&springPreferences);
 if(!mak4_spring_start(&springPreferences,CFSTR("com.apple.springing.prefchanged")))fputs("mak4-dockd: spring preferences unavailable\n",stderr);
 fprintf(stderr,"mak4-dockd: listening on %s\n",service.c_str());
 // CF distributed notifications require the native run loop. It also services
 // the existing main-queue Mach/process/signal dispatch sources on macOS.
 CFRunLoopRun();
 stop(1);dispatch_main();
}
