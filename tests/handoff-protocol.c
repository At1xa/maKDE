#include <assert.h>
#include <mach/mach.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/dock/handoff-protocol.h"

static void
put(uint8_t *at, uint64_t server)
{
	uint32_t words[3] = { MAK4_DOCK_SERVER_START, MAK4_DOCK_SERVER_END,
	    MAK4_DOCK_SERVER_MAXSIZE };

	memcpy(at, &server, 8);
	memcpy(at + 8, words, 12);
	memset(at + 0x14, 0, 12);
}

int
main(void)
{
	uint8_t section[512];
	struct {
		mach_msg_header_t header;
		mach_msg_body_t body;
		mach_msg_port_descriptor_t port;
		mach_msg_ool_descriptor_t ool;
		uint32_t payload;
	} m;
	mach_port_t voucher = 1;

	memset(section, 0xab, sizeof(section));
	assert(!mak4_dock_subsystem_find(section, sizeof(section)));
	put(section + 0x40, 0x1000073000ULL);
	assert(mak4_dock_subsystem_find(section, sizeof(section)) ==
	    section + 0x40);
	/* A section that ends inside the struct does not match. */
	assert(!mak4_dock_subsystem_find(section, 0x40 + 0x1c));
	put(section + 0x100, 0);
	assert(mak4_dock_subsystem_find(section, sizeof(section)) ==
	    section + 0x40);
	put(section + 0x180, 0x1000074000ULL);
	assert(!mak4_dock_subsystem_find(section, sizeof(section)));
	assert(!mak4_dock_subsystem_find(NULL, 0));

	memset(&m, 0, sizeof(m));
	m.header.msgh_bits = MACH_MSGH_BITS_SET(MACH_MSG_TYPE_PORT_SEND_ONCE,
	    MACH_MSG_TYPE_PORT_SEND, MACH_MSG_TYPE_PORT_SEND, 0) |
	    MACH_MSGH_BITS_COMPLEX;
	m.header.msgh_size = sizeof(m);
	m.header.msgh_remote_port = 0x1203;
	m.header.msgh_local_port = 0x1307;
	m.header.msgh_voucher_port = 0x1407;
	m.header.msgh_id = 0x17901;
	m.body.msgh_descriptor_count = 2;
	m.port.name = 0x1503;
	m.port.disposition = MACH_MSG_TYPE_PORT_SEND;
	m.port.type = MACH_MSG_PORT_DESCRIPTOR;
	m.ool.type = MACH_MSG_OOL_DESCRIPTOR;
	m.ool.size = 16;
	assert(mak4_dock_forward_rewrite(&m.header, 0x2003, &voucher));
	assert(voucher == 0x1407);
	assert(m.header.msgh_remote_port == 0x2003);
	assert(m.header.msgh_local_port == 0x1203);
	assert(m.header.msgh_voucher_port == MACH_PORT_NULL);
	assert(MACH_MSGH_BITS_REMOTE(m.header.msgh_bits) ==
	    MACH_MSG_TYPE_COPY_SEND);
	assert(MACH_MSGH_BITS_LOCAL(m.header.msgh_bits) ==
	    MACH_MSG_TYPE_MOVE_SEND_ONCE);
	assert(!MACH_MSGH_BITS_VOUCHER(m.header.msgh_bits));
	assert(m.header.msgh_bits & MACH_MSGH_BITS_COMPLEX);
	assert(m.header.msgh_size == sizeof(m));
	assert(m.header.msgh_id == 0x17901);
	assert(m.port.name == 0x1503 &&
	    m.port.disposition == MACH_MSG_TYPE_MOVE_SEND);
	assert(m.ool.deallocate);

	/* One-way request: no reply right. */
	memset(&m, 0, sizeof(m));
	m.header.msgh_bits = MACH_MSGH_BITS(0, MACH_MSG_TYPE_PORT_SEND);
	m.header.msgh_size = sizeof(m.header);
	assert(mak4_dock_forward_rewrite(&m.header, 0x2003, &voucher));
	assert(voucher == MACH_PORT_NULL && !m.header.msgh_local_port);
	assert(m.header.msgh_bits == MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0));

	/* Descriptors beyond msgh_size are malformed. */
	memset(&m, 0, sizeof(m));
	m.header.msgh_bits = MACH_MSGH_BITS_COMPLEX;
	m.header.msgh_size = sizeof(m.header) + sizeof(m.body) + 4;
	m.body.msgh_descriptor_count = 1;
	m.port.type = MACH_MSG_PORT_DESCRIPTOR;
	assert(!mak4_dock_forward_rewrite(&m.header, 0x2003, &voucher));
	assert(!mak4_dock_forward_rewrite(&m.header, MACH_PORT_NULL, &voucher));
	puts("PASS: handoff protocol");
	return 0;
}
