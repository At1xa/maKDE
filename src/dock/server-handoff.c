#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <servers/bootstrap.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "protocol.h"
#include "server-handoff.h"
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#define ER(...) return snprintf(out, size, "ERROR: " __VA_ARGS__), 1
#define IDESC(d, n, dp) ((d).name = (n), (d).disposition = (dp), (d).type = 0)
#define Z(c, e) ((c) ? (void)(e) : (void)0)
#define DSE(s, b)                               \
        dispatch_source_set_event_handler(s, ^{ \
          b;                                    \
        })
#define DSC(s, b)                                \
        dispatch_source_set_cancel_handler(s, ^{ \
          b;                                     \
        })
typedef CFRunLoopSourceRef (*CreateFn)(CFAllocatorRef, CFIndex, const void *,
                                       uint32_t, mach_port_t, void *);
typedef mach_port_t (*PortOfFn)(CFRunLoopSourceRef);
static const char dksrv[] = "com.apple.dock.server", pfx[] = "org.mak4.dockd";
static const void *subsys;
static CFRunLoopSourceRef fwd_src;
static void (*ret_hook)(void);
static mach_port_t srv = MACH_PORT_NULL, ntfy = MACH_PORT_NULL, *nsets;
static size_t ncnt;
static dispatch_source_t rets;
static int away;
static unsigned handoffs, returned;
static char holder[128];
static void unwatch(void);
static void
rereg(void)
{
	int (*post)(uint32_t, void *, uint32_t) =
		dlsym(RTLD_DEFAULT, "CGSPostBroadcastNotification");
	uint32_t z = 0;
	Z(post, post(0x4b0, &z, 4));
}
static void
reserve(mach_port_t r)
{
	size_t i;
	for (i = 0; i < ncnt; i++)
		mach_port_insert_member(mach_task_self(), r, nsets[i]);
}
static void
comeback(void)
{
	union {
		struct mak4_dock_return r;
		uint8_t b[sizeof(struct mak4_dock_return) + MAX_TRAILER_SIZE];
	} m;
	mach_port_t r;
	memset(&m, 0, sizeof(m));
	if (mach_msg(&m.r.header, 0x102, 0, sizeof(m), ntfy, 0, 0))
		return;
	if (m.r.header.msgh_id != MAK4_DOCK_RETURN_MSG ||
	    !(m.r.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    m.r.body.msgh_descriptor_count != 1 || m.r.server.type ||
	    m.r.server.disposition != 16)
		return (void)mach_msg_destroy(&m.r.header);
	if ((r = m.r.server.name) != srv)
		Z(MACH_PORT_VALID(srv),
		  mach_port_deallocate(mach_task_self(), srv)),
			srv = r;
	reserve(r), away = 0, returned++, holder[0] = 0, rereg(), unwatch();
	Z(ret_hook, ret_hook());
}
static void
unwatch(void)
{
	mach_port_t p = ntfy;
	if (!rets || away)
		return;
	DSC(rets, mach_port_mod_refs(mach_task_self(), p, 1, -1));
	dispatch_source_cancel(rets), dispatch_release(rets), rets = 0;
	ntfy = MACH_PORT_NULL;
}
int
mak4_dock_server_handoff(const char *svc, char *out, size_t size)
{
	struct mak4_dock_handoff m;
	mach_port_t dmn, nm;
	mach_port_type_t ty = 0;
	mach_port_status_t st;
	mach_msg_type_number_t cnt = MACH_PORT_RECEIVE_STATUS_COUNT;
	CreateFn create = dlsym(RTLD_DEFAULT, "MSHCreateMIGServerSource");
	PortOfFn portof = dlsym(RTLD_DEFAULT, "MSHGetMachPortFromSource");
	mach_port_limits_t lim = { 1024 };
	kern_return_t kr;
	if (strncmp(svc, pfx, sizeof(pfx) - 1) ||
	    strlen(svc) >= sizeof(holder))
		ER("service must start with %s.\n", pfx);
	if (away)
		return snprintf(out, size,
		                strcmp(svc, holder) ?
		                        "ERROR: Dock server is held by %s.\n" :
		                        "PASS: Dock server already with %s.\n",
		                holder),
		       strcmp(svc, holder) != 0;
	if (!subsys) {
		const struct mach_header_64 *img = 0;
		const uint8_t *d;
		unsigned long sz = 0;
		size_t i;
		uint32_t k, n = _dyld_image_count();
		const void *fd = 0;
		for (k = 0; k < n; k++)
			if ((img = (const void *)_dyld_get_image_header(k)) &&
			    img->filetype == MH_EXECUTE)
				break;
		d = k < n ? getsectiondata(img, "__DATA_CONST", "__const",
		                           &sz) :
		            0;
		for (i = 0; d && i + 32 <= sz; i += 8) {
			uint32_t a, b, c;
			uint64_t sr, rs;
			memcpy(&a, d + i + 8, 4), memcpy(&b, d + i + 12, 4);
			memcpy(&c, d + i + 16, 4), memcpy(&sr, d + i, 8);
			memcpy(&rs, d + i + 24, 8);
			if (a != MAK4_DOCK_SERVER_START ||
			    b != MAK4_DOCK_SERVER_END ||
			    c != MAK4_DOCK_SERVER_MAXSIZE || !sr || rs)
				continue;
			if (fd)
				ER("Dock server subsystem ambiguous.\n");
			fd = d + i;
		}
		if (!(subsys = fd))
			ER("Dock server subsystem not found.\n");
	}
	if (!fwd_src) {
		if (!create || !portof ||
		    !(fwd_src = create(0, 0, subsys, 0, MACH_PORT_NULL, 0)))
			ER("cannot create the forward source.\n");
		mach_port_set_attributes(mach_task_self(), portof(fwd_src), 1,
		                         (mach_port_info_t)&lim, 1);
		CFRunLoopAddSource(CFRunLoopGetMain(), fwd_src,
		                   kCFRunLoopCommonModes);
	}
	if (srv == MACH_PORT_NULL) {
		if ((kr = bootstrap_look_up(bootstrap_port, dksrv, &nm)))
			ER("look up %s: 0x%x.\n", dksrv, kr);
		if (mach_port_type(mach_task_self(), nm, &ty) ||
		    !(ty & MACH_PORT_TYPE_RECEIVE)) {
			mach_port_deallocate(mach_task_self(), nm);
			ER("Dock does not hold %s.\n", dksrv);
		}
		srv = nm;
	} else if (mach_port_type(mach_task_self(), srv, &ty) ||
	           !(ty & MACH_PORT_TYPE_RECEIVE))
		ER("Dock does not hold %s.\n", dksrv);
	{
		mach_port_name_array_t nms, mb;
		mach_port_type_array_t tys;
		mach_msg_type_number_t nc, nt, nmb, i, j;
		mach_port_t *fd = 0;
		free(nsets), nsets = 0, ncnt = 0;
		if ((kr = mach_port_names(mach_task_self(), &nms, &nc, &tys,
		                          &nt)))
			ER("port names: 0x%x.\n", kr);
		if (!(fd = malloc(nc * sizeof(*fd))))
			kr = KERN_RESOURCE_SHORTAGE;
		for (i = 0; !kr && i < nc; i++) {
			if (!(tys[i] & MACH_PORT_TYPE_PORT_SET))
				continue;
			if ((kr = mach_port_get_set_status(mach_task_self(),
			                                   nms[i], &mb, &nmb)))
				break;
			for (j = 0; j < nmb; j++)
				if (mb[j] == srv)
					fd[ncnt++] = nms[i];
			vm_deallocate(mach_task_self(), (uintptr_t)mb,
			              nmb * sizeof(*mb));
		}
		vm_deallocate(mach_task_self(), (uintptr_t)nms,
		              nc * sizeof(*nms));
		vm_deallocate(mach_task_self(), (uintptr_t)tys,
		              nt * sizeof(*tys));
		if (kr || !ncnt)
			return free(fd),
			       ncnt = 0,
			       snprintf(out, size,
			                "ERROR: Dock server no port set.\n"),
			       1;
		nsets = fd;
	}
	kr = mach_port_get_attributes(mach_task_self(), srv, 2,
	                              (mach_port_info_t)&st, &cnt);
	if (kr ||
	    (st.mps_flags & (MACH_PORT_STATUS_FLAG_GUARDED |
	                     MACH_PORT_STATUS_FLAG_STRICT_GUARD |
	                     MACH_PORT_STATUS_FLAG_GUARD_IMMOVABLE_RECEIVE)))
		ER("%s receive right is guarded.\n", dksrv);
	if ((kr = bootstrap_look_up(bootstrap_port, svc, &dmn)))
		ER("look up %s: 0x%x.\n", svc, kr);
	if (!rets) {
		if (mach_port_allocate(mach_task_self(), 1, &ntfy) ||
		    !(rets = dispatch_source_create(
			      DISPATCH_SOURCE_TYPE_MACH_RECV, ntfy, 0,
			      dispatch_get_main_queue()))) {
			Z(MACH_PORT_VALID(ntfy),
			  mach_port_mod_refs(mach_task_self(), ntfy, 1, -1));
			ntfy = MACH_PORT_NULL,
			mach_port_deallocate(mach_task_self(), dmn);
			ER("cannot watch for the return.\n");
		}
		DSE(rets, comeback()), dispatch_resume(rets);
	}
	memset(&m, 0, sizeof(m));
	m.header = (mach_msg_header_t){ MACH_MSGH_BITS(19, 0) |
	                                        MACH_MSGH_BITS_COMPLEX,
	                                sizeof(m),
	                                dmn,
	                                0,
	                                0,
	                                MAK4_DOCK_HANDOFF_MSG };
	m.body.msgh_descriptor_count = 3, IDESC(m.server, srv, 16);
	IDESC(m.forward, portof(fwd_src), 20), IDESC(m.back, ntfy, 20);
	kr = mach_msg(&m.header, 0x11, sizeof(m), 0, 0, 0, 0);
	mach_port_deallocate(mach_task_self(), dmn);
	if (kr) {
		if (kr != MACH_SEND_INVALID_DEST &&
		    kr != MACH_SEND_INVALID_HEADER &&
		    kr != MACH_SEND_INVALID_TYPE &&
		    kr != MACH_SEND_INVALID_RIGHT &&
		    kr != MACH_SEND_INVALID_MEMORY &&
		    kr != MACH_SEND_INVALID_DATA &&
		    kr != MACH_SEND_INVALID_NOTIFY &&
		    MACH_PORT_VALID(m.forward.name))
			mach_port_deallocate(mach_task_self(), m.forward.name),
				reserve(m.server.name);
		unwatch();
		ER("send to %s: 0x%x.\n", svc, kr);
	}
	away = 1, handoffs++, snprintf(holder, sizeof(holder), "%s", svc);
	return rereg(),
	       snprintf(out, size, "PASS: Dock server handed to %s.\n", svc),
	       0;
}
void
mak4_dock_server_status(char *out, size_t size)
{
	mach_port_t nm = MACH_PORT_NULL;
	mach_port_status_t st = { 0 };
	mach_msg_type_number_t cnt = MACH_PORT_RECEIVE_STATUS_COUNT;
	mach_port_type_t ty = 0;
	kern_return_t lkr, tkr = KERN_FAILURE, akr = KERN_FAILURE;
	int recv, dead, ok;
	if (!(lkr = bootstrap_look_up(bootstrap_port, dksrv, &nm))) {
		if (!(tkr = mach_port_type(mach_task_self(), nm, &ty)) &&
		    (ty & MACH_PORT_TYPE_RECEIVE))
			akr = mach_port_get_attributes(mach_task_self(), nm, 2,
			                               (mach_port_info_t)&st,
			                               &cnt);
		mach_port_deallocate(mach_task_self(), nm);
	}
	recv = !lkr && !tkr && !!(ty & MACH_PORT_TYPE_RECEIVE);
	dead = !lkr && !tkr && !!(ty & MACH_PORT_TYPE_DEAD_NAME);
	ok = away ? (!lkr && !tkr && !dead && !recv) :
	            (recv && !dead && !akr && st.mps_pset > 0);
	snprintf(out, size,
	         "%s: Dock %s %s, handoffs=%u, returns=%u; name 0x%x "
	         "receive=%d dead=%d sets=%u queued=%u seqno=%u.\n",
	         ok ? "PASS" : "ERROR",
	         away ? "server with" : (ok ? "serves" : "lost"),
	         away ? holder : dksrv, handoffs, returned, nm, recv, dead,
	         st.mps_pset, st.mps_msgcount, st.mps_seqno);
}
int
mak4_dock_server_away(void)
{
	return away;
}
void
mak4_dock_server_on_return(void (*hook)(void))
{
	ret_hook = hook;
}
void
mak4_dock_server_release(void)
{
	if (away)
		return;
	unwatch(), free(nsets), nsets = 0, ncnt = 0;
	Z(fwd_src, (CFRunLoopSourceInvalidate(fwd_src), CFRelease(fwd_src),
	            fwd_src = 0));
}
