// Redirect recovered badge and getter messages in our own probe only.
// This does not interpose user apps or claim native service ownership.
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <mach-o/loader.h>
#include <dlfcn.h>
#include <cstdlib>
#include <cstring>
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
namespace {
uint32_t booleanSetRequests=0;
uint32_t floatRequests=0;
bool admitted(){
 void *symbol=dlsym(RTLD_DEFAULT,"CoreDockSetProcessLabel");Dl_info image{};
 if(!symbol || !dladdr(symbol,&image))return false;
 auto header=(const mach_header_64 *)image.dli_fbase;
 if(!header || header->magic!=MH_MAGIC_64)return false;
 const unsigned char expected[]={0xd0,0x41,0x16,0x16,0xd5,0x8f,0x31,0x32,0x9e,0xe0,0xd4,0x23,0x4e,0x59,0xc6,0xbf};
 auto command=(const load_command *)(header+1);
 const char *end=(const char *)(header+1)+header->sizeofcmds;
 for(uint32_t i=0;i<header->ncmds;++i){
  if((const char *)command+sizeof(*command)>end || command->cmdsize<sizeof(*command) || (const char *)command+command->cmdsize>end)return false;
  if(command->cmd==LC_UUID && command->cmdsize>=sizeof(uuid_command))return !memcmp(((const uuid_command *)command)->uuid,expected,sizeof expected);
  command=(const load_command *)((const char *)command+command->cmdsize);
 }
 return false;
}
mach_msg_return_t redirected(mach_msg_header_t *message,mach_msg_option_t options,mach_msg_size_t sendSize,mach_msg_size_t receiveSize,mach_port_name_t receiveName,mach_msg_timeout_t timeout,mach_port_name_t notify){
 const char *target=getenv("MAK4_DOCK_TEST_SERVICE");
 mach_msg_id_t requestID=message?message->msgh_id:0;
 bool recovered=message && ((sendSize==116 && requestID==0x17925) || (sendSize==36 && (requestID==0x17908 || requestID==0x1790a)) || (sendSize==40 && requestID==0x17909) || (sendSize==44 && requestID==0x1790b) || (sendSize==24 && (requestID==0x1790e || requestID==0x17915)));
 bool selected=target && !strcmp(getprogname(),"dock-client-probe") && (options&MACH_SEND_MSG) && recovered;
 if(!selected)return mach_msg(message,options,sendSize,receiveSize,receiveName,timeout,notify);
 bool isolated=!strncmp(target,"org.mak4.dock-contract.",23) || !strncmp(target,"org.mak4.dockd.",15);
 if(!isolated || !admitted())return MACH_SEND_INVALID_DEST;
 mach_port_t port=MACH_PORT_NULL;
 if(bootstrap_look_up(bootstrap_port,target,&port)!=KERN_SUCCESS)return MACH_SEND_INVALID_DEST;
 mach_port_t original=message->msgh_remote_port;message->msgh_remote_port=port;
 auto result=mach_msg(message,options,sendSize,receiveSize,receiveName,timeout,notify);
 if(sendSize==40 && recovered && result==MACH_MSG_SUCCESS)++booleanSetRequests;
 if((requestID==0x1790a || requestID==0x1790b) && result==MACH_MSG_SUCCESS)++floatRequests;
 // A synchronous mach_msg has replaced the request with its reply; do not
 // overwrite that reply's header with the original request's destination.
 if(!(options&MACH_RCV_MSG))message->msgh_remote_port=original;
 mach_port_deallocate(mach_task_self(),port);
 return result;
}
__attribute__((used,section("__DATA,__interpose"))) static const struct {const void *replacement,*original;} interpose={
 (const void *)&redirected,(const void *)&mach_msg
};
}
// The real-client test must prove it used this receiver, rather than passing
// because Apple's native implementation has the same no-op behavior.
extern "C" uint32_t mak4_dock_boolean_set_count(){return booleanSetRequests;}
extern "C" uint32_t mak4_dock_float_count(){return floatRequests;}
// Exercise the real private HIServices producer in this probe only. Its ABI and
// offset are admitted by the same UUID check; no user application is patched.
extern "C" kern_return_t mak4_dock_register_probe(mach_port_t callback,uint64_t serial){
 const char *target=getenv("MAK4_DOCK_TEST_SERVICE");
 if(strcmp(getprogname(),"dock-client-probe") || !target || strncmp(target,"org.mak4.dockd.",15) || !admitted())return KERN_NOT_SUPPORTED;
 Dl_info info{};if(!dladdr(dlsym(RTLD_DEFAULT,"CoreDockSetProcessLabel"),&info))return KERN_NOT_SUPPORTED;
 // REA 0x186939d8c; HIServices image base 0x186931000. The native caller
 // _registerWithDock (0x186939d08) passes port, 2000, opaque PSN, callback.
 void *entry=(char *)info.dli_fbase+0x8d8c;
 const uint32_t prologue[]={0xd503237f,0xd10183ff,0xa9044ff4,0xa9057bfd};
 if(memcmp(entry,prologue,sizeof prologue))return KERN_NOT_SUPPORTED;
#if __has_feature(ptrauth_calls)
 entry=ptrauth_sign_unauthenticated(entry,ptrauth_key_function_pointer,0);
#endif
 auto send=reinterpret_cast<kern_return_t(*)(mach_port_t,mach_msg_timeout_t,uint64_t,mach_port_t)>(entry);
 mach_port_t port=MACH_PORT_NULL;
 auto lookup=bootstrap_look_up(bootstrap_port,target,&port);if(lookup!=KERN_SUCCESS)return lookup;
 auto result=send(port,2000,serial,callback);mach_port_deallocate(mach_task_self(),port);return result;
}
