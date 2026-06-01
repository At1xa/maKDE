// HIServices UUID d0411616d58f31329ee0d4234e59c6bf, _DSSetProcessLabel.
// Verified against native AppKit sends; other message families are unsupported.
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <cstddef>
#include <cstring>
#include <string>
namespace dockCompatibility {
constexpr mach_msg_id_t processLabelMessage=0x17925;
#pragma pack(push,4)
struct LabelRequest {
 mach_msg_header_t header;
 mach_msg_body_t body;
 mach_msg_ool_descriptor_t data;
 NDR_record_t ndr;
 uint64_t processSerial;
 uint32_t length;
 double rectangle[4],size[2];
 uint32_t flags;
};
#pragma pack(pop)
static_assert(sizeof(LabelRequest)==116 && offsetof(LabelRequest,data)==28 && offsetof(LabelRequest,processSerial)==52 && offsetof(LabelRequest,flags)==112,"verified HIServices request layout");
// Caller authenticates the audit trailer and destroys the Mach message after
// decoding. A successful clear returns null; returned text is caller-owned.
inline bool decodeLabel(const LabelRequest &request,CFStringRef &text,std::string &error){
 text=nullptr;error.clear();
 auto reject=[&](const char *reason){error=reason;return false;};
 if(request.header.msgh_id!=processLabelMessage || request.header.msgh_size!=sizeof(LabelRequest) || !(request.header.msgh_bits&MACH_MSGH_BITS_COMPLEX))return reject("unsupported label request header");
 if(request.body.msgh_descriptor_count!=1 || request.data.type!=MACH_MSG_OOL_DESCRIPTOR)return reject("unsupported label descriptor");
 if(memcmp(&request.ndr,&NDR_record,sizeof NDR_record))return reject("unsupported label byte order");
 if(request.flags!=1)return reject("unsupported label slot");
 if(request.length!=request.data.size || request.length>1024*1024)return reject("invalid label byte count");
 if(!request.length)return true;
 if(!request.data.address || request.length<16)return reject("truncated label string");
 auto bytes=(const unsigned char *)request.data.address;
 uint32_t magic=0,kind=0;uint64_t characters=0;
 memcpy(&magic,bytes,4);memcpy(&kind,bytes+4,4);memcpy(&characters,bytes+8,8);
 // Native AX string serialization: 'alea', kind zero, UTF-16 character count,
 // then little-endian UTF-16. The OOL allocation can contain unused page space.
 if(magic!=0x61656c61 || kind!=0)return reject("unsupported AX string encoding");
 if(characters>(request.length-16)/2)return reject("truncated label characters");
 text=CFStringCreateWithBytes(nullptr,bytes+16,(CFIndex)(characters*2),kCFStringEncodingUTF16LE,false);
 return text?true:reject("invalid label text");
}
}
