#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <string.h>
#include "protocol.h"
#define NDROK(x) (!memcmp(&(x), &NDR_record, sizeof(NDR_record)))
_Static_assert(sizeof(struct mak4_label_request) == 116 &&
                       offsetof(struct mak4_label_request, data) == 28 &&
                       offsetof(struct mak4_label_request, processSerial) ==
                               52 &&
                       offsetof(struct mak4_label_request, flags) == 112,
               "label layout");
int
mak4_dock_bool_preference(uint32_t k, int32_t *v, int32_t *st)
{
	return *v = k == 7, *st = k >= 8 ? -50 : 0, k == 1 || k == 5 || k >= 7;
}
int
mak4_dock_set_bool_preference(uint32_t k, int32_t *st)
{
	return *st = k >= 8 ? -50 : 0, k == 1 || k >= 5;
}
void
mak4_dock_client_registration_init(struct mak4_dock_client_registration *r,
                                   mach_port_t svc, mach_port_t cb, uint64_t s)
{
	*r = (struct mak4_dock_client_registration){
		.header = { MACH_MSGH_BITS(19, 0) | MACH_MSGH_BITS_COMPLEX,
		            sizeof(*r), svc, 0, 0,
		            MAK4_DOCK_REGISTER_CLIENT_MSG },
		.body = { 1 },
		.callback = { .name = cb,
		              .disposition = 19,
		              .type = MACH_MSG_PORT_DESCRIPTOR },
		.ndr = NDR_record,
		.processSerial = s
	};
}
int
mak4_dock_client_registration_valid(
	const struct mak4_dock_client_registration *r)
{
	return r->header.msgh_id == MAK4_DOCK_REGISTER_CLIENT_MSG &&
	       r->header.msgh_size == sizeof(*r) &&
	       (r->header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	       r->body.msgh_descriptor_count == 1 &&
	       r->callback.type == MACH_MSG_PORT_DESCRIPTOR &&
	       r->callback.disposition == 17 &&
	       MACH_PORT_VALID(r->callback.name) && NDROK(r->ndr);
}
int
mak4_dock_client_geometry_decode(const mach_msg_header_t *m, size_t cap,
                                 struct mak4_dock_client_geometry *out)
{
	if (cap < sizeof(*out) || m->msgh_size != sizeof(*out) ||
	    m->msgh_id != MAK4_DOCK_CLIENT_GEOMETRY_MSG ||
	    (m->msgh_bits & MACH_MSGH_BITS_COMPLEX))
		return 0;
	memcpy(out, m, sizeof(*out));
	return NDROK(out->ndr);
}
const char *
mak4_dock_label_decode(const struct mak4_label_request *r, CFStringRef *text)
{
	const unsigned char *b;
	uint32_t magic, kind;
	uint64_t chars;
	*text = 0;
	if (r->header.msgh_id != MAK4_PROCESS_LABEL_MESSAGE ||
	    r->header.msgh_size != sizeof(*r) ||
	    !(r->header.msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    r->body.msgh_descriptor_count != 1 ||
	    r->data.type != MACH_MSG_OOL_DESCRIPTOR || !NDROK(r->ndr) ||
	    r->flags != 1 || r->length != r->data.size ||
	    r->length > (1u << 20))
		return "invalid label request";
	if (!r->length)
		return 0;
	if (!r->data.address || r->length < 16)
		return "truncated label string";
	b = r->data.address;
	memcpy(&magic, b, 4);
	memcpy(&kind, b + 4, 4);
	memcpy(&chars, b + 8, 8);
	if (magic != 0x61656c61 || kind || chars > (r->length - 16) / 2)
		return "invalid AX string";
	*text = CFStringCreateWithBytes(0, b + 16, (CFIndex)(chars * 2),
	                                kCFStringEncodingUTF16LE, 0);
	return *text ? 0 : "invalid label text";
}
int
mak4_dock_forward_rewrite(mach_msg_header_t *m, mach_port_t fwd,
                          mach_port_t *vch)
{
	mach_msg_bits_t rep = MACH_MSGH_BITS_REMOTE(m->msgh_bits);
	mach_msg_bits_t cplx = m->msgh_bits & MACH_MSGH_BITS_COMPLEX;
	if (m->msgh_size < sizeof(*m) || !MACH_PORT_VALID(fwd))
		return 0;
	if (!MACH_PORT_VALID(m->msgh_remote_port))
		rep = 0;
	else if (rep != 18 && rep != 17)
		return 0;
	if (cplx) {
		uint8_t *end = (uint8_t *)m + m->msgh_size;
		mach_msg_body_t *bd = (void *)(m + 1);
		uint8_t *p = (void *)(bd + 1);
		mach_msg_size_t i, step;
		if (p > end)
			return 0;
		for (i = 0; i < bd->msgh_descriptor_count; i++, p += step) {
			mach_msg_descriptor_t *d = (void *)p;
			if (p + sizeof(mach_msg_type_descriptor_t) > end)
				return 0;
			if (d->type.type == MACH_MSG_PORT_DESCRIPTOR)
				step = sizeof(mach_msg_port_descriptor_t);
			else if (d->type.type == MACH_MSG_OOL_DESCRIPTOR ||
			         d->type.type == 3) {
				step = sizeof(mach_msg_ool_descriptor_t);
				d->out_of_line.deallocate = 1;
			} else if (d->type.type == 2) {
				step = sizeof(mach_msg_ool_ports_descriptor_t);
				d->ool_ports.deallocate = 1;
			} else
				return 0;
			if (p + step > end)
				return 0;
		}
	}
	*vch = MACH_MSGH_BITS_VOUCHER(m->msgh_bits) ? m->msgh_voucher_port : 0;
	m->msgh_voucher_port = 0;
	m->msgh_local_port = rep ? m->msgh_remote_port : 0;
	m->msgh_remote_port = fwd;
	m->msgh_bits = MACH_MSGH_BITS(19, rep) | cplx;
	return 1;
}
