#include <mach/mach.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "handoff-protocol.h"

kern_return_t
mak4_dock_server_sets(mach_port_t port, mach_port_t **sets, size_t *nsets)
{
	mach_port_name_array_t names, members;
	mach_port_type_array_t types;
	mach_msg_type_number_t count, ntypes, nmembers;
	kern_return_t kr;
	unsigned i, j;
	mach_port_t *found;

	*sets = NULL;
	*nsets = 0;
	kr = mach_port_names(mach_task_self(), &names, &count, &types,
	    &ntypes);
	if (kr != KERN_SUCCESS)
		return kr;
	found = malloc(count * sizeof(*found));
	if (!found) {
		kr = KERN_RESOURCE_SHORTAGE;
		goto done;
	}
	for (i = 0; i < count; i++) {
		if (!(types[i] & MACH_PORT_TYPE_PORT_SET))
			continue;
		kr = mach_port_get_set_status(mach_task_self(), names[i],
		    &members, &nmembers);
		if (kr != KERN_SUCCESS)
			break;
		for (j = 0; j < nmembers; j++) {
			if (members[j] != port)
				continue;
			found[(*nsets)++] = names[i];
		}
		vm_deallocate(mach_task_self(), (vm_address_t)members,
		    nmembers * sizeof(*members));
	}
	if (kr == KERN_SUCCESS)
		*sets = found;
	else {
		free(found);
		*nsets = 0;
	}
done:
	vm_deallocate(mach_task_self(), (vm_address_t)names,
	    count * sizeof(*names));
	vm_deallocate(mach_task_self(), (vm_address_t)types,
	    ntypes * sizeof(*types));
	return kr;
}

const void *
mak4_dock_subsystem_find(const uint8_t *data, size_t size)
{
	const void *found = NULL;
	uint32_t start, end, maxsize;
	uint64_t server, reserved;
	size_t i;

	for (i = 0; data && i + 0x20 <= size; i += 8) {
		memcpy(&start, data + i + 8, 4);
		memcpy(&end, data + i + 0xc, 4);
		memcpy(&maxsize, data + i + 0x10, 4);
		if (start != MAK4_DOCK_SERVER_START ||
		    end != MAK4_DOCK_SERVER_END ||
		    maxsize != MAK4_DOCK_SERVER_MAXSIZE)
			continue;
		memcpy(&server, data + i, 8);
		memcpy(&reserved, data + i + 0x18, 8);
		if (!server || reserved)
			continue;
		if (found)
			return NULL;
		found = data + i;
	}
	return found;
}

int
mak4_dock_forward_rewrite(mach_msg_header_t *m, mach_port_t forward,
    mach_port_t *voucher)
{
	mach_msg_bits_t reply = MACH_MSGH_BITS_REMOTE(m->msgh_bits);
	mach_msg_bits_t complex = m->msgh_bits & MACH_MSGH_BITS_COMPLEX;
	mach_msg_body_t *body;
	mach_msg_descriptor_t *d;
	uint8_t *p, *end;
	mach_msg_size_t i, step;

	if (m->msgh_size < sizeof(*m) || !MACH_PORT_VALID(forward))
		return 0;
	if (!MACH_PORT_VALID(m->msgh_remote_port))
		reply = 0;
	else if (reply != MACH_MSG_TYPE_PORT_SEND_ONCE &&
	    reply != MACH_MSG_TYPE_PORT_SEND)
		return 0;
	if (complex) {
		end = (uint8_t *)m + m->msgh_size;
		body = (mach_msg_body_t *)(m + 1);
		p = (uint8_t *)(body + 1);
		if (p > end)
			return 0;
		for (i = 0; i < body->msgh_descriptor_count; i++, p += step) {
			d = (mach_msg_descriptor_t *)p;
			if (p + sizeof(mach_msg_type_descriptor_t) > end)
				return 0;
			switch (d->type.type) {
			case MACH_MSG_PORT_DESCRIPTOR:
				step = sizeof(mach_msg_port_descriptor_t);
				break;
			case MACH_MSG_OOL_DESCRIPTOR:
			case MACH_MSG_OOL_VOLATILE_DESCRIPTOR:
				step = sizeof(mach_msg_ool_descriptor_t);
				d->out_of_line.deallocate = 1;
				break;
			case MACH_MSG_OOL_PORTS_DESCRIPTOR:
				step = sizeof(mach_msg_ool_ports_descriptor_t);
				d->ool_ports.deallocate = 1;
				break;
			default:
				/*
				 * Refuse guarded and unknown descriptors.
				 * The caller destroys the request, producing
				 * a send-once error for the client.
				 */
				return 0;
			}
			if (p + step > end)
				return 0;
		}
	}
	*voucher = MACH_MSGH_BITS_VOUCHER(m->msgh_bits) ?
	    m->msgh_voucher_port : MACH_PORT_NULL;
	m->msgh_voucher_port = MACH_PORT_NULL;
	m->msgh_local_port = reply ? m->msgh_remote_port : MACH_PORT_NULL;
	m->msgh_remote_port = forward;
	/* Received PORT_SEND{,_ONCE} equal MOVE_SEND{,_ONCE}. */
	m->msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, reply) |
	    complex;
	return 1;
}
