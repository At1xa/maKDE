// Passive native service queue census; not a replacement protocol receiver.
#include "port.hpp"
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <fstream>
#include <map>
namespace {
struct Sample {mach_port_seqno_t sequence;mach_port_msgcount_t queued;};
std::map<std::string,Sample> baseline;
std::vector<std::string> services(){
 std::ifstream input("/System/Library/LaunchAgents/com.apple.Dock.plist",std::ios::binary);
 need(input.good(),"cannot read native Dock service manifest");
 std::string bytes((std::istreambuf_iterator<char>(input)),{});
 CFDataRef data=CFDataCreate(nullptr,(const UInt8 *)bytes.data(),bytes.size());
 CFPropertyListRef plist=CFPropertyListCreateWithData(nullptr,data,kCFPropertyListImmutable,nullptr,nullptr);CFRelease(data);
 need(plist && CFGetTypeID(plist)==CFDictionaryGetTypeID(),"invalid Dock service manifest");
 CFDictionaryRef names=(CFDictionaryRef)CFDictionaryGetValue((CFDictionaryRef)plist,CFSTR("MachServices"));
 if(!names || CFGetTypeID(names)!=CFDictionaryGetTypeID()){CFRelease(plist);throw std::runtime_error("missing MachServices");}
 std::vector<const void *> keys(CFDictionaryGetCount(names));CFDictionaryGetKeysAndValues(names,keys.data(),nullptr);
 std::vector<std::string> result;
 for(const void *key:keys){
  if(CFGetTypeID(key)!=CFStringGetTypeID())continue;
  char name[BOOTSTRAP_MAX_NAME_LEN];
  if(CFStringGetCString((CFStringRef)key,name,sizeof name,kCFStringEncodingUTF8))result.emplace_back(name);
 }
 CFRelease(plist);std::sort(result.begin(),result.end());return result;
}
void census(bool reset,bool advance,std::ostringstream &out){
 auto names=services();unsigned owned=0;
 std::map<std::string,Sample> current;
 out<<"Dock service census pid="<<getpid()<<"; queue counters only, no request payloads or replacement claims.\n";
 for(auto &name:names){
  mach_port_t port=MACH_PORT_NULL;
  kern_return_t lookup=bootstrap_look_up(bootstrap_port,name.c_str(),&port);
  out<<name;
  if(lookup!=KERN_SUCCESS){out<<" lookup="<<lookup<<"\n";continue;}
  mach_port_type_t type=0;kern_return_t typed=mach_port_type(mach_task_self(),port,&type);
  if(typed!=KERN_SUCCESS || !(type&MACH_PORT_TYPE_RECEIVE))out<<" receive=not-owned\n";
  else {
   mach_port_status_t status{};mach_msg_type_number_t count=MACH_PORT_RECEIVE_STATUS_COUNT;
   kern_return_t read=mach_port_get_attributes(mach_task_self(),port,MACH_PORT_RECEIVE_STATUS,(mach_port_info_t)&status,&count);
   if(read!=KERN_SUCCESS)out<<" status-error="<<read<<"\n";
   else {
    ++owned;current[name]={status.mps_seqno,status.mps_msgcount};
    out<<" receive=owned sequence="<<status.mps_seqno<<" queued="<<status.mps_msgcount;
    auto previous=baseline.find(name);
    if(!reset && previous!=baseline.end())out<<" received-since-snapshot="<<(mach_port_seqno_t)(status.mps_seqno-previous->second.sequence);
    else out<<" received-since-snapshot=unknown";
    out<<"\n";
   }
  }
  // Drop only the send reference added by lookup. Never touch receive rights.
  mach_port_deallocate(mach_task_self(),port);
 }
 if(reset || advance)baseline=std::move(current);
 out<<"PASS: "<<owned<<"/"<<names.size()<<" declared service receive rights observed in native Dock.\n";
}
}
namespace runtime {
// Nothing hooked: released, the image unloads itself (unload.h).
static void release(){baseline.clear();unload();}
static void handle(const std::vector<std::string> &args,std::ostringstream &out){
 need(args.size()==1,"dock-services takes snapshot, diff, verify or restore");
 if(args[0]=="snapshot")census(true,true,out);
 else if(args[0]=="diff")census(false,true,out);
 else if(args[0]=="verify")census(false,false,out);
 else if(args[0]=="restore"){release();out<<"PASS: service census baseline cleared; native endpoints unchanged.\n";}
 else throw std::runtime_error("dock-services takes snapshot, diff, status or off");
}
}
