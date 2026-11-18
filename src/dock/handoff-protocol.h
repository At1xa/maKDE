#ifndef MAK4_DOCK_HANDOFF_PROTOCOL_H
#define MAK4_DOCK_HANDOFF_PROTOCOL_H

/*
 * Requires mach/mach.h, stddef.h and stdint.h.
 *
 * The Dock (server-handoff.c) moves the receive right of com.apple.dock.server
 * to mak4-dockd with one message on the daemon's own service: the server right
 * (MOVE_RECEIVE) and a send right to a private Dock source serving the same
 * subsystem, which receives every request mak4-dockd does not answer, and a
 * send right to the Dock's return port. The daemon gives the server right
 * back there (MAK4_DOCK_RETURN_MSG) when it stops; this kernel refuses
 * port-destroyed requests on the right (EXC_GUARD), so a crash destroys it.
 */
enum {
	MAK4_DOCK_HANDOFF_MSG = 0x4d4b0d01,
	MAK4_DOCK_RETURN_MSG = 0x4d4b0d02,
	MAK4_DOCK_SERVER_START = 0x178f4,
	MAK4_DOCK_SERVER_END = 0x17928,
	MAK4_DOCK_SERVER_MAXSIZE = 0x48
};

struct mak4_dock_handoff {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t server, forward, back;
};

struct mak4_dock_return {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t server;
};

#ifdef __cplusplus
extern "C" {
#endif
/*
 * The Dock server's mig_subsystem in a section's bytes: server routine,
 * start, end, maxsize and a zero reserved word. NULL unless exactly one.
 */
const void *mak4_dock_subsystem_find(const uint8_t *data, size_t size);
/* Allocates the containing port-set names; caller frees *sets. */
kern_return_t mak4_dock_server_sets(mach_port_t port, mach_port_t **sets,
    size_t *nsets);
/*
 * Rewrites a received request (size msgh_size, trailer ignored) for a send
 * to forward: the client's reply right becomes the local port with its
 * received disposition, the voucher is returned in *voucher for the caller to
 * release, and out-of-line memory is deallocated on send. 0 if malformed.
 */
int mak4_dock_forward_rewrite(mach_msg_header_t *message, mach_port_t forward,
    mach_port_t *voucher);
#ifdef __cplusplus
}
#endif
#endif
