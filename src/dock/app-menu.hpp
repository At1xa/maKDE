// App Dock menus without the Dock (research/DOCK_COMPATIBILITY.md, App Dock menus).
// The panel host takes a send right to each app's Dock client callback port through the
// app's task port and sends CopyAppMenu and DoMenuCommandWithDisplay to it itself.
#pragma once
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <mach/mach_vm.h>
#include <map>

// Not anonymous: the host and its Dock item model share one registry.
namespace appMenu {
constexpr mach_msg_id_t copyAppMenu=0x17aed,doMenuCommand=0x17af6;
#pragma pack(push,4)
struct MenuCommand {mach_msg_header_t header;NDR_record_t ndr;uint32_t command;uint64_t tag;uint32_t unused[2];int32_t display;};
#pragma pack(pop)
static_assert(sizeof(MenuCommand)==56,"DoMenuCommandWithDisplay request");

// Signed for calling on arm64e; strip it before reading the code.
inline void *hiServices(const char *name){
    static void *image=dlopen("/System/Library/Frameworks/ApplicationServices.framework/Frameworks/HIServices.framework/HIServices",RTLD_NOW|RTLD_NOLOAD);
    return image?dlsym(image,name):nullptr;
}
inline const void *hiServicesCode(const char *name){return ptrauth_strip(hiServices(name),ptrauth_key_function_pointer);}
// CoreDockRegisterClientWithRunLoop stores the client port right after
// MSHGetMachPortFromSource: bl; adrp xN; str w0,[xN,#offset]. Null if the code differs.
inline const mach_port_t *clientPortSlot(){
    auto code=(const uint32_t *)hiServicesCode("CoreDockRegisterClientWithRunLoop");
    const void *getter=hiServicesCode("MSHGetMachPortFromSource");
    for(int i=0;code && getter && i<80;i++){
        int64_t jump=code[i]&0x3FFFFFF;if(jump&0x2000000)jump-=0x4000000;
        if((code[i]&0xFC000000)!=0x94000000 || (const void *)(code+i+jump)!=getter)continue;
        uint32_t adrp=code[i+1],store=code[i+2];
        if((adrp&0x9F000000)!=0x90000000 || (store&0xFFC0001F)!=0xB9000000 || ((store>>5)&31)!=(adrp&31))return nullptr;
        int64_t pages=((adrp>>29)&3)|(((adrp>>5)&0x7FFFF)<<2);if(pages&0x100000)pages-=0x200000;
        return (const mach_port_t *)((((uintptr_t)(code+i+1))&~0xfffUL)+(pages<<12)+((store>>10)&0xFFF)*4);
    }
    return nullptr;
}
// A send right to pid's Dock client port: the slot sits at the same shared-cache address in
// every process, and the name it holds must be a receive right there. Null without one
// (no task port, or an app that never registered with the Dock).
inline mach_port_t takePort(pid_t pid){
    const mach_port_t *slot=clientPortSlot();mach_port_t task=MACH_PORT_NULL,send=MACH_PORT_NULL;
    if(!slot || task_for_pid(mach_task_self(),pid,&task)!=KERN_SUCCESS)return MACH_PORT_NULL;
    mach_port_t name=MACH_PORT_NULL;mach_vm_size_t read=0;mach_port_type_t type=0;mach_msg_type_name_t acquired=0;
    if(mach_vm_read_overwrite(task,(mach_vm_address_t)slot,sizeof name,(mach_vm_address_t)&name,&read)==KERN_SUCCESS && read==sizeof name &&
       MACH_PORT_VALID(name) && mach_port_type(task,name,&type)==KERN_SUCCESS && (type&MACH_PORT_TYPE_RECEIVE))
        mach_port_extract_right(task,name,MACH_MSG_TYPE_MAKE_SEND,&send,&acquired);
    mach_port_deallocate(mach_task_self(),task);
    return send;
}
// In the panel host: each app's client port by pid, taken on first use.
class Registry {
    std::map<pid_t,mach_port_t> ports;
    void drop(pid_t pid){auto found=ports.find(pid);if(found==ports.end())return;mach_port_deallocate(mach_task_self(),found->second);ports.erase(found);}
public:
    // A send right to pid's client port, or null; a dead port is taken again.
    mach_port_t port(pid_t pid){
        auto found=ports.find(pid);mach_port_type_t type=0;
        if(found!=ports.end() && (mach_port_type(mach_task_self(),found->second,&type) || (type&MACH_PORT_TYPE_DEAD_NAME)))drop(pid);
        found=ports.find(pid);if(found!=ports.end())return found->second;
        mach_port_t taken=takePort(pid);if(taken)ports[pid]=taken;
        return taken;
    }
    size_t count() const {return ports.size();}

};
inline Registry &registry(){static Registry shared;return shared;}

// CopyAppMenu: the app's flattened Dock menu (items of name, command, tag, mark, enabled,
// separator, sub), or nil when the app does not answer within timeout milliseconds.
inline NSArray *copy(mach_port_t port,mach_msg_timeout_t timeout){
    auto unserialize=(int (*)(const void *,uint64_t,CFTypeRef *))hiServices("UnserializeCFType");
    if(!port || !unserialize)return nil;
    mach_port_t reply=MACH_PORT_NULL;
    if(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&reply))return nil;
    union {mach_msg_header_t header;uint8_t bytes[256];} message{};
    message.header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,MACH_MSG_TYPE_MAKE_SEND_ONCE);
    message.header.msgh_size=sizeof(mach_msg_header_t);message.header.msgh_remote_port=port;
    message.header.msgh_local_port=reply;message.header.msgh_id=copyAppMenu;
    kern_return_t result=mach_msg(&message.header,MACH_SEND_MSG|MACH_RCV_MSG|MACH_SEND_TIMEOUT|MACH_RCV_TIMEOUT,
        sizeof(mach_msg_header_t),sizeof message,reply,timeout,MACH_PORT_NULL);
    mach_port_mod_refs(mach_task_self(),reply,MACH_PORT_RIGHT_RECEIVE,-1);
    if(result!=KERN_SUCCESS)return nil;
    NSArray *items=nil;
    if(message.header.msgh_id==copyAppMenu+100 && (message.header.msgh_bits&MACH_MSGH_BITS_COMPLEX) && message.header.msgh_size==64){
        auto data=(mach_msg_ool_descriptor_t *)(message.bytes+28);
        uint32_t length=*(uint32_t *)(message.bytes+0x38);int32_t status=*(int32_t *)(message.bytes+0x3c);
        CFTypeRef decoded=nullptr;
        if(!status && length<=data->size && !unserialize(data->address,length,&decoded) && decoded){
            id object=CFBridgingRelease(decoded);
            if([object isKindOfClass:NSArray.class])items=object;
        }
    }
    mach_msg_destroy(&message.header);
    return items;
}
// DoMenuCommandWithDisplay: runs the item with this command and tag; the app does not reply.
inline bool perform(mach_port_t port,uint32_t command,uint64_t tag){
    if(!port)return false;
    MenuCommand message{};
    message.header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,0);message.header.msgh_size=sizeof message;
    message.header.msgh_remote_port=port;message.header.msgh_id=doMenuCommand;message.ndr=NDR_record;
    message.command=command;message.tag=tag;
    return mach_msg(&message.header,MACH_SEND_MSG|MACH_SEND_TIMEOUT,sizeof message,0,MACH_PORT_NULL,200,MACH_PORT_NULL)==KERN_SUCCESS;
}
}
