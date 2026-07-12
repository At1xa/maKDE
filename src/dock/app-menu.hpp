// App Dock menus without the Dock (research/DOCK_COMPATIBILITY.md, App Dock menus).
// Inside an app, the Global Menu runtime hands the app's Dock client callback port to
// the panel host; the host sends CopyAppMenu and DoMenuCommandWithDisplay to it itself.
#pragma once
#import <Foundation/Foundation.h>
#include <bsm/libbsm.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <servers/bootstrap.h>
#include <map>

namespace { namespace appMenu {
constexpr char service[]="org.mak4.panel.dock-clients";
constexpr mach_msg_id_t announceMessage=0x6d6b3464; // 'mk4d'
constexpr mach_msg_id_t copyAppMenu=0x17aed,doMenuCommand=0x17af6;
struct Announce {mach_msg_header_t header;mach_msg_body_t body;mach_msg_port_descriptor_t port;};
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
// The app's own Dock client port, a receive right in this process; null before AppKit registers.
inline mach_port_t clientPort(){
    const mach_port_t *slot=clientPortSlot();mach_port_type_t type=0;
    if(!slot || !MACH_PORT_VALID(*slot) || mach_port_type(mach_task_self(),*slot,&type) || !(type&MACH_PORT_TYPE_RECEIVE))return MACH_PORT_NULL;
    return *slot;
}
// In the app: give the panel host a send right to the client port. False when either is missing
// (no host, or a sandbox that cannot look the service up).
inline bool announce(){
    mach_port_t port=clientPort(),host=MACH_PORT_NULL;
    if(!port || bootstrap_look_up(bootstrap_port,service,&host)!=KERN_SUCCESS)return false;
    Announce message{};
    message.header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,0)|MACH_MSGH_BITS_COMPLEX;
    message.header.msgh_size=sizeof message;message.header.msgh_remote_port=host;message.header.msgh_id=announceMessage;
    message.body.msgh_descriptor_count=1;
    message.port.name=port;message.port.disposition=MACH_MSG_TYPE_MAKE_SEND;message.port.type=MACH_MSG_PORT_DESCRIPTOR;
    kern_return_t result=mach_msg(&message.header,MACH_SEND_MSG|MACH_SEND_TIMEOUT,sizeof message,0,MACH_PORT_NULL,100,MACH_PORT_NULL);
    mach_port_deallocate(mach_task_self(),host);
    return result==KERN_SUCCESS;
}

// In the panel host: each app's client port by the audited sender pid.
class Registry {
    mach_port_t receive=MACH_PORT_NULL;
    dispatch_source_t source=nil;
    std::map<pid_t,mach_port_t> ports;
    void drop(pid_t pid){auto found=ports.find(pid);if(found==ports.end())return;mach_port_deallocate(mach_task_self(),found->second);ports.erase(found);}
    void receiveOne(){
        union {Announce message;uint8_t bytes[sizeof(Announce)+sizeof(mach_msg_audit_trailer_t)+64];} buffer{};
        mach_msg_option_t options=MACH_RCV_MSG|MACH_RCV_TIMEOUT|MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0)|MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
        if(mach_msg(&buffer.message.header,options,0,sizeof buffer,receive,0,MACH_PORT_NULL)!=KERN_SUCCESS)return;
        Announce &message=buffer.message;
        bool valid=message.header.msgh_id==announceMessage && message.header.msgh_size==sizeof(Announce) &&
            (message.header.msgh_bits&MACH_MSGH_BITS_COMPLEX) && message.body.msgh_descriptor_count==1 &&
            message.port.type==MACH_MSG_PORT_DESCRIPTOR && message.port.disposition==MACH_MSG_TYPE_PORT_SEND && MACH_PORT_VALID(message.port.name);
        if(!valid){mach_msg_destroy(&message.header);return;}
        auto trailer=(const mach_msg_audit_trailer_t *)((const uint8_t *)&message+round_msg(message.header.msgh_size));
        pid_t pid=audit_token_to_pid(trailer->msgh_audit);
        drop(pid);ports[pid]=message.port.name;
    }
public:
    bool start(){
        if(receive)return true;
        if(mach_port_allocate(mach_task_self(),MACH_PORT_RIGHT_RECEIVE,&receive))return false;
        mach_port_insert_right(mach_task_self(),receive,receive,MACH_MSG_TYPE_MAKE_SEND);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        // The unprivileged way to publish a name of our own in the user's session.
        bool registered=bootstrap_register(bootstrap_port,(char *)service,receive)==KERN_SUCCESS;
#pragma clang diagnostic pop
        if(!registered){mach_port_mod_refs(mach_task_self(),receive,MACH_PORT_RIGHT_RECEIVE,-1);mach_port_deallocate(mach_task_self(),receive);receive=MACH_PORT_NULL;return false;}
        source=dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,receive,0,dispatch_get_main_queue());
        dispatch_source_set_event_handler(source,^{receiveOne();});
        dispatch_resume(source);
        return true;
    }
    // A send right to pid's client port, or null; a dead port is forgotten.
    mach_port_t port(pid_t pid){
        auto found=ports.find(pid);if(found==ports.end())return MACH_PORT_NULL;
        mach_port_type_t type=0;
        if(mach_port_type(mach_task_self(),found->second,&type) || (type&MACH_PORT_TYPE_DEAD_NAME)){drop(pid);return MACH_PORT_NULL;}
        return found->second;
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
}}
