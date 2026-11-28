#include <string.h>
#include "registration-protocol.h"

void mak4_dock_client_registration_init(struct mak4_dock_client_registration *r, mach_port_t service, mach_port_t callback, uint64_t serial) {
	memset(r, 0, sizeof(*r));
	r->header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0) | MACH_MSGH_BITS_COMPLEX;
	r->header.msgh_size = sizeof(*r); r->header.msgh_remote_port = service; r->header.msgh_id = MAK4_DOCK_REGISTER_CLIENT_MSG;
	r->body.msgh_descriptor_count = 1;
	r->callback.name = callback; r->callback.disposition = MACH_MSG_TYPE_COPY_SEND; r->callback.type = MACH_MSG_PORT_DESCRIPTOR;
	r->ndr = NDR_record; r->processSerial = serial;
}

int mak4_dock_client_registration_valid(const struct mak4_dock_client_registration *r) {
	return r->header.msgh_id == MAK4_DOCK_REGISTER_CLIENT_MSG && r->header.msgh_size == sizeof(*r) &&
	    (r->header.msgh_bits & MACH_MSGH_BITS_COMPLEX) && r->body.msgh_descriptor_count == 1 &&
	    r->callback.type == MACH_MSG_PORT_DESCRIPTOR && r->callback.disposition == MACH_MSG_TYPE_PORT_SEND &&
	    MACH_PORT_VALID(r->callback.name) && memcmp(&r->ndr, &NDR_record, sizeof(NDR_record)) == 0;
}

int mak4_dock_client_geometry_decode(const mach_msg_header_t *m, size_t cap, struct mak4_dock_client_geometry *out) {
	if (cap < sizeof(*out) || m->msgh_size != sizeof(*out) || m->msgh_id != MAK4_DOCK_CLIENT_GEOMETRY_MSG ||
	    (m->msgh_bits & MACH_MSGH_BITS_COMPLEX)) return 0;
	memcpy(out, m, sizeof(*out));
	return memcmp(&out->ndr, &NDR_record, sizeof(NDR_record)) == 0;
}
