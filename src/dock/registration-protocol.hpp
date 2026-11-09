// Native Dock 485b9145: _DSRegisterClient (0x100018a68), initial callback (0x100018e38).
#pragma once
#include "registration-protocol.h"
namespace dockCompatibility {
constexpr mach_msg_id_t registerClientMessage = MAK4_DOCK_REGISTER_CLIENT_MSG;
constexpr mach_msg_id_t clientGeometryMessage = MAK4_DOCK_CLIENT_GEOMETRY_MSG;
using ClientRegistration = mak4_dock_client_registration;
using ClientGeometry = mak4_dock_client_geometry;
inline ClientRegistration clientRegistration(mach_port_t service, mach_port_t callback, uint64_t serial) {
 ClientRegistration request;
 mak4_dock_client_registration_init(&request, service, callback, serial);
 return request;
}
inline bool clientGeometry(const mach_msg_header_t *message, size_t capacity, ClientGeometry &out) {
 return mak4_dock_client_geometry_decode(message, capacity, &out) != 0;
}
inline bool clientRegistration(const ClientRegistration &request) {
 return mak4_dock_client_registration_valid(&request) != 0;
}
}
