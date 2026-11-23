#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <servers/bootstrap.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "handoff-protocol.h"
#include "server-handoff.h"

#pragma clang diagnostic ignored "-Wdeprecated-declarations"

typedef CFRunLoopSourceRef (*Create)(CFAllocatorRef, CFIndex, const void *, uint32_t, mach_port_t, void *);
typedef mach_port_t (*PortOf)(CFRunLoopSourceRef);
typedef int (*Broadcast)(uint32_t, void *, uint32_t);

static const char dock_server[] = "com.apple.dock.server", prefix[] = "org.mak4.dockd";
static const void *subsystem;
static CFRunLoopSourceRef forward;
static void (*returned_hook)(void);
static mach_port_t server = MACH_PORT_NULL, notify = MACH_PORT_NULL, *native_sets;
static size_t native_count;
static dispatch_source_t returns;
static int away;
static unsigned handoffs, returned;
static char holder[128];

static void unwatch(void);

static void
reregister(void)
{
	Broadcast post = (Broadcast)dlsym(RTLD_DEFAULT, "CGSPostBroadcastNotification");
	uint32_t zero = 0;
	if (post) post(0x4b0, &zero, sizeof(zero));
}

static CFRunLoopSourceRef
serve(mach_port_t port, uint32_t flags)
{
	Create create = (Create)dlsym(RTLD_DEFAULT, "MSHCreateMIGServerSource");
	PortOf portof = (PortOf)dlsym(RTLD_DEFAULT, "MSHGetMachPortFromSource");
	CFRunLoopSourceRef source;
	mach_port_limits_t limits = { 1024 };

	if (!create || !portof || !(source = create(NULL, 0, subsystem, flags, port, NULL)))
		return NULL;
	mach_port_set_attributes(mach_task_self(), portof(source), MACH_PORT_LIMITS_INFO,
	    (mach_port_info_t)&limits, MACH_PORT_LIMITS_INFO_COUNT);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	return source;
}

static int
find(void)
{
	const struct mach_header_64 *image = NULL;
	unsigned long size = 0;
	uint8_t *data;
	uint32_t i, n = _dyld_image_count();

	if (subsystem) return 1;
	for (i = 0; i < n; i++) {
		image = (const struct mach_header_64 *)_dyld_get_image_header(i);
		if (image && image->filetype == MH_EXECUTE) break;
	}
	if (i == n) return 0;
	data = getsectiondata(image, "__DATA_CONST", "__const", &size);
	return (subsystem = mak4_dock_subsystem_find(data, size)) != NULL;
}

static void
reserve(mach_port_t right)
{
	for (size_t i = 0; i < native_count; i++) {
		kern_return_t kr = mach_port_insert_member(mach_task_self(), right, native_sets[i]);
		if (kr != KERN_SUCCESS) fprintf(stderr, "mak4: restore Dock server port-set membership: 0x%x\n", kr);
	}
}

static void
comeback(void)
{
	union { struct mak4_dock_return r; uint8_t bytes[sizeof(struct mak4_dock_return) + MAX_TRAILER_SIZE]; } m;
	mach_port_t right;
	memset(&m, 0, sizeof(m));
	if (mach_msg(&m.r.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(m), notify, 0, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
		return;
	if (m.r.header.msgh_id != MAK4_DOCK_RETURN_MSG || !(m.r.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    m.r.body.msgh_descriptor_count != 1 || m.r.server.type != MACH_MSG_PORT_DESCRIPTOR ||
	    m.r.server.disposition != MACH_MSG_TYPE_PORT_RECEIVE) {
		mach_msg_destroy(&m.r.header);
		return;
	}
	right = m.r.server.name;
	if (right != server) {
		if (MACH_PORT_VALID(server)) mach_port_deallocate(mach_task_self(), server);
		server = right;
	}
	reserve(right);
	away = 0; ++returned; holder[0] = 0;
	reregister();
	unwatch();
	if (returned_hook) returned_hook();
}

static int
watch(void)
{
	if (returns) return 1;
	if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &notify) != KERN_SUCCESS) return 0;
	if (!(returns = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV, notify, 0, dispatch_get_main_queue()))) {
		mach_port_mod_refs(mach_task_self(), notify, MACH_PORT_RIGHT_RECEIVE, -1);
		notify = MACH_PORT_NULL;
		return 0;
	}
	dispatch_source_set_event_handler(returns, ^{ comeback(); });
	dispatch_resume(returns);
	return 1;
}

static void
unwatch(void)
{
	mach_port_t port = notify;
	if (!returns || away) return;
	dispatch_source_set_cancel_handler(returns, ^{ mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_RECEIVE, -1); });
	dispatch_source_cancel(returns);
	dispatch_release(returns);
	returns = NULL; notify = MACH_PORT_NULL;
}

static int
copiedin(kern_return_t kr)
{
	switch (kr) {
	case MACH_SEND_INVALID_DEST: case MACH_SEND_INVALID_HEADER: case MACH_SEND_INVALID_TYPE:
	case MACH_SEND_INVALID_RIGHT: case MACH_SEND_INVALID_MEMORY: case MACH_SEND_INVALID_DATA:
	case MACH_SEND_INVALID_NOTIFY: return 0;
	}
	return 1;
}

static void
init_port_desc(mach_msg_port_descriptor_t *d, mach_port_t name, mach_msg_type_name_t disp)
{
	d->name = name; d->disposition = disp; d->type = MACH_MSG_PORT_DESCRIPTOR;
}

int
mak4_dock_server_handoff(const char *service, char *out, size_t size)
{
	struct mak4_dock_handoff m;
	mach_port_t daemon, name;
	mach_port_type_t type = 0;
	mach_port_status_t status;
	mach_msg_type_number_t count = MACH_PORT_RECEIVE_STATUS_COUNT;
	PortOf portof;
	kern_return_t kr;

	if (strncmp(service, prefix, sizeof(prefix) - 1) || strlen(service) >= sizeof(holder))
		return snprintf(out, size, "ERROR: service must start with %s.\n", prefix), 1;
	if (away) {
		snprintf(out, size, strcmp(service, holder) ? "ERROR: Dock server is held by %s.\n" : "PASS: Dock server already with %s.\n", holder);
		return strcmp(service, holder) != 0;
	}
	if (!find()) return snprintf(out, size, "ERROR: Dock server subsystem not found.\n"), 1;
	portof = (PortOf)dlsym(RTLD_DEFAULT, "MSHGetMachPortFromSource");
	if (!forward && !(forward = serve(MACH_PORT_NULL, 0))) return snprintf(out, size, "ERROR: cannot create the forward source.\n"), 1;
	if (server == MACH_PORT_NULL) {
		if ((kr = bootstrap_look_up(bootstrap_port, dock_server, &name)) != KERN_SUCCESS)
			return snprintf(out, size, "ERROR: look up %s: 0x%x.\n", dock_server, kr), 1;
		server = name;
	}
	if (mach_port_type(mach_task_self(), server, &type) != KERN_SUCCESS || !(type & MACH_PORT_TYPE_RECEIVE))
		return snprintf(out, size, "ERROR: Dock does not hold %s.\n", dock_server), 1;
	free(native_sets);
	kr = mak4_dock_server_sets(server, &native_sets, &native_count);
	if (kr != KERN_SUCCESS || !native_count)
		return snprintf(out, size, "ERROR: Dock server 0x%x has no receiving port set (0x%x).\n", server, kr), 1;
	kr = mach_port_get_attributes(mach_task_self(), server, MACH_PORT_RECEIVE_STATUS, (mach_port_info_t)&status, &count);
	if (kr != KERN_SUCCESS || status.mps_flags & (MACH_PORT_STATUS_FLAG_GUARDED | MACH_PORT_STATUS_FLAG_STRICT_GUARD | MACH_PORT_STATUS_FLAG_GUARD_IMMOVABLE_RECEIVE))
		return snprintf(out, size, "ERROR: %s receive right is guarded (status 0x%x, flags 0x%x).\n", dock_server, kr, kr ? 0 : status.mps_flags), 1;
	if ((kr = bootstrap_look_up(bootstrap_port, service, &daemon)) != KERN_SUCCESS)
		return snprintf(out, size, "ERROR: look up %s: 0x%x.\n", service, kr), 1;
	if (!watch()) return mach_port_deallocate(mach_task_self(), daemon), snprintf(out, size, "ERROR: cannot watch for the return.\n"), 1;
	memset(&m, 0, sizeof(m));
	m.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0) | MACH_MSGH_BITS_COMPLEX;
	m.header.msgh_size = sizeof(m); m.header.msgh_remote_port = daemon; m.header.msgh_id = MAK4_DOCK_HANDOFF_MSG;
	m.body.msgh_descriptor_count = 3;
	init_port_desc(&m.server, server, MACH_MSG_TYPE_MOVE_RECEIVE);
	init_port_desc(&m.forward, portof(forward), MACH_MSG_TYPE_MAKE_SEND);
	init_port_desc(&m.back, notify, MACH_MSG_TYPE_MAKE_SEND);
	kr = mach_msg(&m.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(m), 0, MACH_PORT_NULL, 0, MACH_PORT_NULL);
	mach_port_deallocate(mach_task_self(), daemon);
	if (kr != MACH_MSG_SUCCESS) {
		if (copiedin(kr) && MACH_PORT_VALID(m.forward.name)) { mach_port_deallocate(mach_task_self(), m.forward.name); reserve(m.server.name); }
		unwatch();
		return snprintf(out, size, "ERROR: send to %s: 0x%x.\n", service, kr), 1;
	}
	away = 1; ++handoffs;
	snprintf(holder, sizeof(holder), "%s", service);
	reregister();
	snprintf(out, size, "PASS: Dock server handed to %s.\n", service);
	return 0;
}

void
mak4_dock_server_status(char *out, size_t size)
{
	mach_port_t name = MACH_PORT_NULL;
	mach_port_status_t st;
	mach_msg_type_number_t count = MACH_PORT_RECEIVE_STATUS_COUNT;
	mach_port_type_t type = 0;

	memset(&st, 0, sizeof(st));
	if (bootstrap_look_up(bootstrap_port, dock_server, &name) == KERN_SUCCESS) {
		mach_port_type(mach_task_self(), name, &type);
		if (type & MACH_PORT_TYPE_RECEIVE)
			mach_port_get_attributes(mach_task_self(), name, MACH_PORT_RECEIVE_STATUS, (mach_port_info_t)&st, &count);
		mach_port_deallocate(mach_task_self(), name);
	}
	snprintf(out, size, "PASS: Dock %s %s, handoffs=%u, returns=%u; name 0x%x receive=%d sets=%u queued=%u seqno=%u.\n",
	    away ? "server with" : "serves", away ? holder : dock_server, handoffs, returned,
	    name, !!(type & MACH_PORT_TYPE_RECEIVE), st.mps_pset, st.mps_msgcount, st.mps_seqno);
}

int mak4_dock_server_away(void) { return away; }
void mak4_dock_server_on_return(void (*hook)(void)) { returned_hook = hook; }

void
mak4_dock_server_release(void)
{
	if (away) return;
	unwatch();
	free(native_sets); native_sets = NULL; native_count = 0;
	if (forward) { CFRunLoopSourceInvalidate(forward); CFRelease(forward); forward = NULL; }
}
