// Dock 485b9145..., _DSGetBooleanPreference server stub 0x1001195a0.
// Request/reply sizes also observed through the native HIServices client.
#pragma once
#include <mach/mach.h>
#include <mach/ndr.h>
#include <cstddef>
namespace dockCompatibility {
constexpr mach_msg_id_t booleanPreferenceMessage=0x17908;
constexpr mach_msg_id_t setBooleanPreferenceMessage=0x17909;
constexpr mach_msg_id_t floatPreferenceMessage=0x1790a;
constexpr mach_msg_id_t setFloatPreferenceMessage=0x1790b;
constexpr mach_msg_id_t orientationPreferenceMessage=0x1790e;
constexpr mach_msg_id_t workspaceCountMessage=0x17915;
#pragma pack(push,4)
struct BooleanPreferenceRequest {
 mach_msg_header_t header;
 NDR_record_t ndr;
 uint32_t key;
};
struct BooleanPreferenceReply {
 mach_msg_header_t header;
 NDR_record_t ndr;
 kern_return_t result;
 int32_t value,status;
};
struct SetBooleanPreferenceRequest {
 mach_msg_header_t header;
 NDR_record_t ndr;
 uint32_t key;
 int32_t value;
};
struct SetBooleanPreferenceReply {
 mach_msg_header_t header;
 NDR_record_t ndr;
 kern_return_t result;
 int32_t status;
};
using FloatPreferenceRequest=BooleanPreferenceRequest;
struct FloatPreferenceReply {
 mach_msg_header_t header;
 NDR_record_t ndr;
 kern_return_t result;
 float value;
 int32_t status;
};
struct SetFloatPreferenceRequest {
 mach_msg_header_t header;
 NDR_record_t ndr;
 uint32_t key;
 float value;
 int32_t persist;
};
using SetFloatPreferenceReply=SetBooleanPreferenceReply;
struct OrientationPreferenceReply {
 mach_msg_header_t header;
 NDR_record_t ndr;
 kern_return_t result;
 int32_t orientation,pinning,status;
};
struct WorkspaceCountReply {
 mach_msg_header_t header;
 NDR_record_t ndr;
 kern_return_t result;
 int32_t enabled,count;
};
#pragma pack(pop)
static_assert(sizeof(BooleanPreferenceRequest)==36 && offsetof(BooleanPreferenceRequest,key)==32,"native boolean getter request");
static_assert(sizeof(BooleanPreferenceReply)==44 && offsetof(BooleanPreferenceReply,value)==36,"native boolean getter reply");
static_assert(sizeof(SetBooleanPreferenceRequest)==40 && offsetof(SetBooleanPreferenceRequest,value)==36,"native boolean setter request");
static_assert(sizeof(SetBooleanPreferenceReply)==40 && offsetof(SetBooleanPreferenceReply,status)==36,"native boolean setter reply");
static_assert(sizeof(FloatPreferenceReply)==44 && offsetof(FloatPreferenceReply,value)==36,"native float getter reply");
static_assert(sizeof(SetFloatPreferenceRequest)==44 && offsetof(SetFloatPreferenceRequest,persist)==40,"native float setter request");
static_assert(sizeof(OrientationPreferenceReply)==48 && offsetof(OrientationPreferenceReply,orientation)==36,"native orientation getter reply");
static_assert(sizeof(WorkspaceCountReply)==44 && offsetof(WorkspaceCountReply,count)==40,"native workspace getter reply");
// Only the constant getter implementations have been ported. Other keys
// need their own state owners; do not substitute stale Apple Dock preferences.
inline bool booleanPreference(uint32_t key,int32_t &value,int32_t &status){
 value=0;status=0;
 if(key==1 || key==5)return true; // 0x100066000 / 0x100066088: always false
 if(key==7){value=1;return true;} // 0x1000660ac: always true
 if(key>=8){status=-50;return true;} // 0x1000653b4: paramErr
 return false;
}
// Native setter dispatch 0x100065408. These four entries ignore the value and
// return noErr without storing preferences or posting notifications. This is
// the recovered behavior, not success for an unimplemented state mutation.
inline bool setBooleanPreference(uint32_t key,int32_t &status){
 status=0;
 if(key==1 || key==5 || key==6 || key==7)return true; // 0x100066134 / 66204 / 6620c / 66214
 if(key>=8){status=-50;return true;}
 return false;
}
}
