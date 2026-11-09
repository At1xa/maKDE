#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <cstdint>
#include <string>
#include "label-protocol.h"

namespace dockCompatibility {
constexpr mach_msg_id_t processLabelMessage=MAK4_PROCESS_LABEL_MESSAGE;
using LabelRequest=mak4_label_request;
inline bool decodeLabel(const LabelRequest &request,CFStringRef &text,std::string &error) {
 const char *failure=mak4_dock_label_decode(&request,&text);
 error=failure?failure:"";
 return !failure;
}
}
