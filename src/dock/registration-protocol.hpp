// Native Dock 485b9145: _DSRegisterClient (0x100018a68), initial callback
// (0x100018e38). Captured with a real, independently registered client.
#pragma once
#include <mach/mach.h>
#include <mach/ndr.h>
#include <cstddef>
#include <cstring>
namespace dockCompatibility {
constexpr mach_msg_id_t registerClientMessage=0x17907;
constexpr mach_msg_id_t clientGeometryMessage=0x17af0;
#pragma pack(push,4)
struct ClientRegistration {
 mach_msg_header_t header;
 mach_msg_body_t body;
 mach_msg_port_descriptor_t callback;
 NDR_record_t ndr;
 uint64_t processSerial;
};
struct ClientGeometry {
 mach_msg_header_t header;
 NDR_record_t ndr;
 double x,y,width,height;
 int32_t reason,orientation,reserved;
};
#pragma pack(pop)
static_assert(sizeof(ClientRegistration)==56 && offsetof(ClientRegistration,processSerial)==48,"native client registration layout");
static_assert(sizeof(ClientGeometry)==76 && offsetof(ClientGeometry,reason)==64,"native client geometry callback layout");
// Sender owns both send rights; COPY_SEND transfers another reference. The
// receiver must retain the callback right before destroying this request.
inline ClientRegistration clientRegistration(mach_port_t service,mach_port_t callback,uint64_t serial){
 ClientRegistration request{};
 request.header.msgh_bits=MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,0)|MACH_MSGH_BITS_COMPLEX;
 request.header.msgh_size=sizeof request;request.header.msgh_remote_port=service;
 request.header.msgh_id=registerClientMessage;request.body.msgh_descriptor_count=1;
 request.callback.name=callback;request.callback.disposition=MACH_MSG_TYPE_COPY_SEND;
 request.callback.type=MACH_MSG_PORT_DESCRIPTOR;request.ndr=NDR_record;request.processSerial=serial;
 return request;
}
inline bool clientGeometry(const mach_msg_header_t *message,size_t capacity,ClientGeometry &out){
 if(capacity<sizeof(ClientGeometry) || message->msgh_size!=sizeof(ClientGeometry) || message->msgh_id!=clientGeometryMessage || (message->msgh_bits&MACH_MSGH_BITS_COMPLEX))return false;
 memcpy(&out,message,sizeof out);
 return !memcmp(&out.ndr,&NDR_record,sizeof NDR_record);
}
// Validate a received request, after the kernel translates COPY_SEND to
// PORT_SEND. Ownership of the transferred right stays with the request until
// the receiver explicitly takes it by clearing callback.name.
inline bool clientRegistration(const ClientRegistration &request){
 return request.header.msgh_id==registerClientMessage && request.header.msgh_size==sizeof request &&
  (request.header.msgh_bits&MACH_MSGH_BITS_COMPLEX) && request.body.msgh_descriptor_count==1 &&
  request.callback.type==MACH_MSG_PORT_DESCRIPTOR && request.callback.disposition==MACH_MSG_TYPE_PORT_SEND &&
  MACH_PORT_VALID(request.callback.name) && !memcmp(&request.ndr,&NDR_record,sizeof NDR_record);
}
}
