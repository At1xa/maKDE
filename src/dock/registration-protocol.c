#include <string.h>

#include "registration-protocol.h"

void
mak4_dock_client_registration_init(struct mak4_dock_client_registration *request,
    mach_port_t service, mach_port_t callback, uint64_t serial)
{
	memset(request, 0, sizeof(*request));
	request->header.msgh_bits =
	    MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0) | MACH_MSGH_BITS_COMPLEX;
	request->header.msgh_size = sizeof(*request);
	request->header.msgh_remote_port = service;
	request->header.msgh_id = MAK4_DOCK_REGISTER_CLIENT_MSG;
	request->body.msgh_descriptor_count = 1;
	request->callback.name = callback;
	request->callback.disposition = MACH_MSG_TYPE_COPY_SEND;
	request->callback.type = MACH_MSG_PORT_DESCRIPTOR;
	request->ndr = NDR_record;
	request->processSerial = serial;
}

int
mak4_dock_client_registration_valid(const struct mak4_dock_client_registration *request)
{
	return request->header.msgh_id == MAK4_DOCK_REGISTER_CLIENT_MSG &&
	    request->header.msgh_size == sizeof(*request) &&
	    (request->header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    request->body.msgh_descriptor_count == 1 &&
	    request->callback.type == MACH_MSG_PORT_DESCRIPTOR &&
	    request->callback.disposition == MACH_MSG_TYPE_PORT_SEND &&
	    MACH_PORT_VALID(request->callback.name) &&
	    memcmp(&request->ndr, &NDR_record, sizeof(NDR_record)) == 0;
}

int
mak4_dock_client_geometry_decode(const mach_msg_header_t *message, size_t capacity,
    struct mak4_dock_client_geometry *out)
{
	if (capacity < sizeof(*out) ||
	    message->msgh_size != sizeof(*out) ||
	    message->msgh_id != MAK4_DOCK_CLIENT_GEOMETRY_MSG ||
	    (message->msgh_bits & MACH_MSGH_BITS_COMPLEX))
		return 0;
	memcpy(out, message, sizeof(*out));
	return memcmp(&out->ndr, &NDR_record, sizeof(NDR_record)) == 0;
}
