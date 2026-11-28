#ifndef MAK4_DOCK_HANDOFF_PROTOCOL_H
#define MAK4_DOCK_HANDOFF_PROTOCOL_H

enum {
	MAK4_DOCK_HANDOFF_MSG = 0x4d4b0d01, MAK4_DOCK_RETURN_MSG = 0x4d4b0d02,
	MAK4_DOCK_SERVER_START = 0x178f4, MAK4_DOCK_SERVER_END = 0x17928, MAK4_DOCK_SERVER_MAXSIZE = 0x48
};

struct mak4_dock_handoff { mach_msg_header_t header; mach_msg_body_t body; mach_msg_port_descriptor_t server, forward, back; };
struct mak4_dock_return { mach_msg_header_t header; mach_msg_body_t body; mach_msg_port_descriptor_t server; };

const void *mak4_dock_subsystem_find(const uint8_t *data, size_t size);
kern_return_t mak4_dock_server_sets(mach_port_t port, mach_port_t **sets, size_t *nsets);
int mak4_dock_forward_rewrite(mach_msg_header_t *message, mach_port_t forward, mach_port_t *voucher);
#endif
