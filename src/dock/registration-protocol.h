/* Native Dock 485b9145: _DSRegisterClient (0x100018a68), initial callback (0x100018e38). */
#ifndef MAK4_DOCK_REGISTRATION_PROTOCOL_H
#define MAK4_DOCK_REGISTRATION_PROTOCOL_H

#include <mach/mach.h>
#include <mach/ndr.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	MAK4_DOCK_REGISTER_CLIENT_MSG = 0x17907,
	MAK4_DOCK_CLIENT_GEOMETRY_MSG = 0x17af0
};

#pragma pack(push, 4)
struct mak4_dock_client_registration {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t callback;
	NDR_record_t ndr;
	uint64_t processSerial;
};

struct mak4_dock_client_geometry {
	mach_msg_header_t header;
	NDR_record_t ndr;
	double x, y, width, height;
	int32_t reason, orientation, reserved;
};
#pragma pack(pop)

void mak4_dock_client_registration_init(struct mak4_dock_client_registration *request,
    mach_port_t service, mach_port_t callback, uint64_t serial);
int mak4_dock_client_registration_valid(const struct mak4_dock_client_registration *request);
int mak4_dock_client_geometry_decode(const mach_msg_header_t *message, size_t capacity,
    struct mak4_dock_client_geometry *out);

#ifdef __cplusplus
}
#endif

#endif
