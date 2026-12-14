#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <bsm/libbsm.h>
#include <ctype.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mig_errors.h>
#include <mach/ndr.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <servers/bootstrap.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../objc.h"
#include "compat-server.h"
#include "native-state.h"
#include "protocol.h"
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#define ERR(...) fprintf(stderr, "mak4-dockd: " __VA_ARGS__)
#define Z(c, e) ((c) ? (void)(e) : (void)0)
#define RV(c, v) \
        if (c)   \
        return (v)
#define MSRC(sv, t, h, m, ev, ...)                  \
        mk_src(                                     \
                sv, DISPATCH_SOURCE_TYPE_##t, h, m, \
                ^{                                  \
                  ev;                               \
                },                                  \
                ^{                                  \
                  __VA_ARGS__;                      \
                })
#define FB(sv, o) \
        ((Badge *)find_ow((sv)->badges, (sv)->bcnt, sizeof(Badge), (o)))
#define FC(sv, o) \
        ((Client *)find_ow((sv)->clients, (sv)->ccnt, sizeof(Client), (o)))
#define FN(R, n, a, ...)     \
        R n a                \
        {                    \
                __VA_ARGS__; \
        }
static const char svc_pfx[] = "org.mak4.dockd";
enum {
	MSG_INIT = 4096,
	MSG_MAX = 65536,
	FWD_POOL = 8
};
static const uint64_t FWD_TIMEOUT_NS = 5000000000ULL,
		      PREF_TTL_NS = 1000000000ULL;
typedef struct {
	pid_t pid;
	int ver;
} Owner;
typedef struct {
	Owner ow;
	CFStringRef lbl;
	dispatch_source_t w;
	audit_token_t aud;
} Badge;
typedef struct {
	Owner ow;
	mach_port_t port;
	dispatch_source_t death;
	uint64_t gen;
} Client;
typedef struct Fwd {
	mach_port_t rp, cli;
	mach_msg_bits_t disp;
	mach_msg_id_t id;
	dispatch_source_t rcv;
	uint64_t dl;
	int busy, pooled;
	struct Fwd *next;
} Fwd;
typedef struct {
	uint32_t highLongOfPSN, lowLongOfPSN;
} Psn;
typedef struct mak4_dock_server Srv;
struct mak4_dock_server {
	dispatch_queue_t q;
	dispatch_group_t grp;
	Mak4DockServerEventFn event_cb;
	Mak4DockServerBadgeFn badge_cb;
	void *ctx;
	char sname[sizeof(name_t)];
	mach_port_t sport, dport, dfwd;
	dispatch_source_t rcv, drcv, ftmr;
	int regd, stopg, pool_init, ftmr_armed;
	Badge *badges;
	Client *clients;
	size_t bcnt, bcap, ccnt, ccap;
	uint64_t cgen, pref_ts, ftmr_dl;
	struct mak4_spring_preferences spr;
	Fwd fpool[FWD_POOL], *fovs;
	int32_t corners[4], mods[4], mineff;
	union {
		uint64_t align;
		mach_msg_header_t header;
		unsigned char bytes[MSG_INIT + MAX_TRAILER_SIZE];
	} msgbuf;
};
static int32_t (*get_psn_pid)(const Psn *, pid_t *);
static pthread_once_t psn_once = PTHREAD_ONCE_INIT;
static int fwd_dock(Srv *sv, mach_msg_header_t *h);
static void accept_ho(Srv *sv, mach_msg_header_t *h, const audit_token_t *aud);
static void fwd_resched(Srv *sv, int disarm);
FN(static int, alive, (const audit_token_t *a),
   char p[PROC_PIDPATHINFO_MAXSIZE];
   return proc_pidpath_audittoken((audit_token_t *)a, p, sizeof(p)) > 0)
static void *
find_ow(void *a, size_t n, size_t el, Owner o)
{
	char *p = a;
	size_t i;
	for (i = 0; i < n; i++, p += el)
		RV(((Owner *)p)->pid == o.pid && ((Owner *)p)->ver == o.ver,
		   p);
	return 0;
}
static void *
grow(void **a, size_t *cap, size_t n, size_t el)
{
	void *g;
	size_t nx = *cap ? *cap * 2 : 16;
	return n < *cap                   ? *a :
	       (g = realloc(*a, nx * el)) ? (*a = g, *cap = nx, g) :
	                                    0;
}
static void
emit_badge(Srv *sv, Owner o, CFStringRef lbl)
{
	char buf[256], *dyn = 0, *dst = buf;
	const char *utf8 = 0;
	CFIndex cap = 256, need;
	if (!sv->badge_cb)
		return;
	if (lbl &&
	    !(utf8 = CFStringGetCStringPtr(lbl, kCFStringEncodingUTF8))) {
		need = CFStringGetLength(lbl) * 4 + 1;
		if (need > cap && !(dst = dyn = malloc((size_t)(cap = need))))
			return;
		if (!CFStringGetCString(lbl, dst, cap, kCFStringEncodingUTF8))
			return free(dyn);
		utf8 = dst;
	}
	sv->badge_cb((int)o.pid, utf8, o.ver, sv->ctx);
	free(dyn);
}
FN(static void, drop_badge, (Srv * sv, Owner o), Badge *f = FB(sv, o);
   Z(f, (mak4_cancel_source(&f->w), Z(f->lbl, CFRelease(f->lbl)),
         *f = sv->badges[--sv->bcnt], emit_badge(sv, o, 0))))
static dispatch_source_t
mk_src(Srv *sv, dispatch_source_type_t ty, uintptr_t h, unsigned long m,
       dispatch_block_t ev, dispatch_block_t ca)
{
	dispatch_source_t s = dispatch_source_create(ty, h, m, sv->q);
	Z(s, (dispatch_group_enter(sv->grp),
	      dispatch_source_set_event_handler(s, ev),
	      dispatch_source_set_cancel_handler(s, ^{
		Z(ca, ca());
		dispatch_group_leave(sv->grp);
	      })));
	return s;
}
static void
store_badge(Srv *sv, Owner o, CFStringRef txt, const audit_token_t *aud)
{
	Badge *f;
	if (!txt)
		return FB(sv, o) ? drop_badge(sv, o) : emit_badge(sv, o, 0);
	if (!(f = FB(sv, o))) {
		if (!alive(aud) || !grow((void **)&sv->badges, &sv->bcap,
		                         sv->bcnt, sizeof(*sv->badges))) {
			ERR("ignore/oom pid %d\n", o.pid);
			return;
		}
		f = &sv->badges[sv->bcnt++];
		memset(f, 0, sizeof(*f));
		f->ow = o;
		f->aud = *aud;
		if (!(f->w = MSRC(sv, PROC, (uintptr_t)o.pid,
		                  DISPATCH_PROC_EXIT, drop_badge(sv, o),
		                  (void)0))) {
			sv->bcnt--;
			ERR("watch pid %d\n", o.pid);
			return;
		}
		dispatch_source_set_registration_handler(f->w, ^{
		  Badge *b = FB(sv, o);
		  Z(b && !alive(&b->aud), drop_badge(sv, o));
		});
		dispatch_resume(f->w);
	}
	Z(f->lbl, CFRelease(f->lbl));
	f->lbl = CFStringCreateCopy(0, txt);
	emit_badge(sv, o, f->lbl);
}
static void
send_rep(mach_msg_header_t *req, mach_msg_header_t *rep, mach_msg_size_t sz)
{
	mach_msg_bits_t d = MACH_MSGH_BITS_REMOTE(req->msgh_bits);
	if (!MACH_PORT_VALID(req->msgh_remote_port) || (d != 18 && d != 17))
		return;
	rep->msgh_bits = MACH_MSGH_BITS(d == 18 ? 18 : 17, 0);
	rep->msgh_size = sz;
	rep->msgh_remote_port = req->msgh_remote_port;
	rep->msgh_id = (mach_msg_id_t)((uint32_t)req->msgh_id + 100u);
	req->msgh_remote_port = 0;
	req->msgh_bits &= ~MACH_MSGH_BITS_REMOTE_MASK;
	Z(mach_msg(rep, 0x11, sz, 0, 0, 0, 0), mach_msg_destroy(rep));
}
FN(static void, fail_req, (mach_msg_header_t * req, kern_return_t code),
   mig_reply_error_t r = { { 0 }, NDR_record, code };
   send_rep(req, &r.Head, sizeof(r)))
FN(static void, send_mig_err,
   (mach_port_t cli, mach_msg_bits_t disp, mach_msg_id_t id,
    kern_return_t code),
   mig_reply_error_t e = { { MACH_MSGH_BITS(disp, 0), sizeof(e), cli, 0, 0,
                             id + 100 },
                           NDR_record,
                           code };
   Z(mach_msg(&e.Head, 0x11, sizeof(e), 0, 0, 100, 0),
     Z(MACH_PORT_VALID(cli), mach_port_deallocate(mach_task_self(), cli))))
FN(static void, forget_cli, (Srv * sv, Owner o), Client *f = FC(sv, o);
   Z(f, (mak4_cancel_source(&f->death), *f = sv->clients[--sv->ccnt])))
FN(static void, forget_cli_gen, (Srv * sv, Owner o, uint64_t gn),
   Client *f = FC(sv, o);
   Z(f && f->gen == gn, forget_cli(sv, o)))
static void
res_psn(void)
{
	void *h = dlopen(
		"/System/Library/Frameworks/ApplicationServices.framework/"
		"Versions/A/Frameworks/HIServices.framework/HIServices",
		RTLD_LAZY);
	Z(!h, h = dlopen("/System/Library/Frameworks/"
	                 "ApplicationServices.framework/ApplicationServices",
	                 RTLD_LAZY));
	get_psn_pid = dlsym(h ? h : RTLD_DEFAULT, "GetProcessPID");
}
static void
reg_cli(Srv *sv, struct mak4_dock_client_registration *req, Owner o,
        const audit_token_t *aud)
{
	Psn psn;
	pid_t pid = 0;
	struct mak4_dock_geometry dg;
	struct mak4_dock_client_geometry gm = { 0 };
	mach_port_t cb = req->callback.name;
	dispatch_source_t dth;
	uint64_t gn;
	if (!mak4_dock_client_registration_valid(req))
		return fail_req(&req->header, MIG_BAD_ARGUMENTS);
	memcpy(&psn, &req->processSerial, sizeof(psn));
	pthread_once(&psn_once, res_psn);
	if (!get_psn_pid || get_psn_pid(&psn, &pid) || pid != o.pid ||
	    !alive(aud))
		return fail_req(&req->header, KERN_NO_ACCESS);
	if (!mak4_dock_geometry_read(&dg))
		return fail_req(&req->header, KERN_NOT_SUPPORTED);
	gm.header.msgh_bits = MACH_MSGH_BITS(19, 0);
	gm.header.msgh_size = sizeof(gm);
	gm.header.msgh_id = MAK4_DOCK_CLIENT_GEOMETRY_MSG;
	gm.ndr = NDR_record;
	gm.x = dg.frame.origin.x;
	gm.y = dg.frame.origin.y;
	gm.width = dg.frame.size.width;
	gm.height = dg.frame.size.height;
	gm.reason = dg.reason;
	gm.orientation = dg.orientation;
	gn = ++sv->cgen;
	forget_cli(sv, o);
	if (!grow((void **)&sv->clients, &sv->ccap, sv->ccnt,
	          sizeof(*sv->clients)) ||
	    !(dth = MSRC(sv, MACH_SEND, cb, DISPATCH_MACH_SEND_DEAD,
	                 forget_cli_gen(sv, o, gn),
	                 mach_port_deallocate(mach_task_self(), cb))))
		return fail_req(&req->header, KERN_RESOURCE_SHORTAGE);
	sv->clients[sv->ccnt++] = (Client){ o, cb, dth, gn },
	req->callback.name = 0, dispatch_resume(dth);
	if (mach_port_mod_refs(mach_task_self(), cb, 0, 1)) {
		forget_cli(sv, o);
		return fail_req(&req->header, KERN_INVALID_RIGHT);
	}
	dispatch_group_enter(sv->grp);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
	  struct mak4_dock_client_geometry m = gm;
	  kern_return_t kr;
	  m.header.msgh_remote_port = cb,
	  kr = mach_msg(&m.header, 0x11, sizeof(m), 0, 0, 2000, 0),
	  Z(MACH_PORT_VALID(cb), mach_port_deallocate(mach_task_self(), cb));
	  if (!kr)
		  return dispatch_group_leave(sv->grp);
	  dispatch_async(sv->q, ^{
	    Z(!sv->stopg, forget_cli_gen(sv, o, gn));
	    dispatch_group_leave(sv->grp);
	  });
	});
	if (MACH_PORT_VALID(sv->dfwd)) {
		struct mak4_dock_client_registration f = *req;
		f.header.msgh_bits =
			MACH_MSGH_BITS_COMPLEX | MACH_MSGH_BITS(19, 0);
		f.header.msgh_size = sizeof(f);
		f.header.msgh_remote_port = sv->dfwd;
		f.header.msgh_local_port = f.header.msgh_voucher_port = 0;
		f.callback.name = cb;
		f.callback.disposition = 19;
		mach_msg(&f.header, 0x11, sizeof(f), 0, 0, 100, 0);
	}
	fail_req(&req->header, KERN_SUCCESS);
}
static int32_t
rd_int(CFStringRef k, int32_t fb)
{
	CFPropertyListRef v =
		CFPreferencesCopyAppValue(k, CFSTR("com.apple.dock"));
	int32_t out = fb, r = 0;
	Z(v, (Z(CFGetTypeID(v) == CFNumberGetTypeID() &&
	                CFNumberGetValue((CFNumberRef)v, 3, &r) && r > 0,
	        out = r),
	      CFRelease(v)));
	return out;
}
static void
refresh_dock_prefs(Srv *sv)
{
	static const CFStringRef ck[8] = {
		CFSTR("wvous-tl-corner"),   CFSTR("wvous-bl-corner"),
		CFSTR("wvous-tr-corner"),   CFSTR("wvous-br-corner"),
		CFSTR("wvous-tl-modifier"), CFSTR("wvous-bl-modifier"),
		CFSTR("wvous-tr-modifier"), CFSTR("wvous-br-modifier")
	};
	uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	CFPropertyListRef eff;
	int i;
	if (sv->pref_ts && t - sv->pref_ts < PREF_TTL_NS)
		return;
	sv->pref_ts = t;
	CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
	for (i = 0; i < 4; i++) {
		sv->corners[i] = rd_int(ck[i], 1);
		sv->mods[i] = rd_int(ck[i + 4], 0);
	}
	sv->mineff = 1;
	Z((eff = CFPreferencesCopyAppValue(CFSTR("mineffect"),
	                                   CFSTR("com.apple.dock"))),
	  (Z(CFGetTypeID(eff) == CFStringGetTypeID(),
	     sv->mineff = !CFStringCompare(eff, CFSTR("scale"), 0) ? 2 :
	                  !CFStringCompare(eff, CFSTR("suck"), 0)  ? 3 :
	                                                             1),
	   CFRelease(eff)));
}
static int
handle_pref(Srv *sv, mach_msg_header_t *h)
{
	static const uint16_t tab[9][3] = {
		{ 0x10, 24, 56 }, { 0x12, 24, 72 }, { 0x15, 24, 44 },
		{ 0x0e, 24, 48 }, { 0x0a, 36, 44 }, { 0x0b, 44, 40 },
		{ 0x09, 40, 40 }, { 0x0c, 36, 44 }, { 0x08, 36, 44 },
	};
	union {
		mach_msg_header_t h;
		struct mak4_dock_expose_corners_reply ec;
		struct mak4_dock_expose_corners_mod_reply ecm;
		struct mak4_dock_workspace_count_reply ws;
		struct mak4_dock_orientation_pref_reply orp;
		struct mak4_dock_float_pref_reply fl;
		struct mak4_dock_set_bool_pref_reply sb;
		struct mak4_dock_bool_pref_reply bl;
	} u = { { 0 } };
	const struct mak4_dock_bool_pref_req *q = (const void *)h;
	struct mak4_dock_geometry dg;
	int k, ok = 1;
	for (k = 0; k < 9 && 0x17900 + tab[k][0] != h->msgh_id; k++)
		;
	RV(k == 9, 0);
	RV(h->msgh_size != tab[k][1] ||
	           (h->msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	           (tab[k][1] > 24 &&
	            memcmp(&q->ndr, &NDR_record, sizeof(NDR_record))),
	   (fail_req(h, MIG_BAD_ARGUMENTS), 1));
	u.bl.ndr = NDR_record;
	if (k <= 1) {
		refresh_dock_prefs(sv);
		memcpy(k ? u.ecm.corners : u.ec.corners, sv->corners, 16);
		Z(k, memcpy(u.ecm.modifiers, sv->mods, 16));
	} else if (k == 2) {
		ok = mak4_dock_workspace_read(&u.ws.count);
		u.ws.enabled = 1;
	} else if (k == 3) {
		ok = mak4_dock_geometry_read(&dg);
		u.orp.orientation = dg.orientation;
		u.orp.pinning = 2;
	} else if (k == 4) {
		ok = q->key > 2 || (q->key == 2 && sv->spr.available);
		Z(q->key == 2 && sv->spr.available,
		  u.fl.value = sv->spr.delay);
	} else if (k == 5)
		ok = q->key >= 2;
	else if (k == 6)
		ok = mak4_dock_set_bool_preference(q->key, &u.sb.status);
	else if (k == 7) {
		refresh_dock_prefs(sv);
		u.bl.value = sv->mineff;
	} else if (q->key == 6) {
		ok = sv->spr.available;
		u.bl.value = sv->spr.enabled;
	} else
		ok = mak4_dock_bool_preference(q->key, &u.bl.value,
		                               &u.bl.status);
	return ok ? send_rep(h, &u.h, tab[k][2]) :
	            fail_req(h, KERN_NOT_SUPPORTED),
	       1;
}
static int
handle_msg(Srv *sv, mach_msg_header_t *h, size_t cap, int dock)
{
	size_t off = round_msg(h->msgh_size);
	const mach_msg_audit_trailer_t *tr = (const void *)((char *)h + off);
	Owner o;
	CFStringRef txt = 0;
	const char *fail;
	int foreign;
	RV(h->msgh_size < sizeof(*h) || off + sizeof(*tr) > cap ||
	           tr->msgh_trailer_type ||
	           tr->msgh_trailer_size < sizeof(*tr),
	   (ERR("msg 0x%x no audit\n", h->msgh_id),
	    fail_req(h, KERN_NO_ACCESS), 0));
	o.pid = audit_token_to_pid(tr->msgh_audit);
	o.ver = audit_token_to_pidversion(tr->msgh_audit);
	foreign =
		audit_token_to_euid(tr->msgh_audit) != geteuid() || o.pid <= 0;
	RV(dock && (foreign || (h->msgh_id != MAK4_DOCK_REGISTER_CLIENT_MSG &&
	                        h->msgh_id != MAK4_PROCESS_LABEL_MESSAGE)),
	   fwd_dock(sv, h));
	RV(foreign, (ERR("foreign msg 0x%x pid %d\n", h->msgh_id, o.pid),
	             fail_req(h, KERN_NO_ACCESS), 0));
	RV(h->msgh_id == MAK4_DOCK_HANDOFF_MSG && !dock,
	   (accept_ho(sv, h, &tr->msgh_audit), 0));
	RV(h->msgh_id == MAK4_DOCK_REGISTER_CLIENT_MSG,
	   (h->msgh_size != sizeof(struct mak4_dock_client_registration) ?
	            fail_req(h, MIG_BAD_ARGUMENTS) :
	            reg_cli(sv, (void *)h, o, &tr->msgh_audit),
	    0));
	if (h->msgh_id == MAK4_PROCESS_LABEL_MESSAGE) {
		RV(h->msgh_size != sizeof(struct mak4_label_request) ||
		           MACH_PORT_VALID(h->msgh_remote_port),
		   (ERR("malformed label pid %d\n", o.pid),
		    fail_req(h, MIG_BAD_ARGUMENTS), 0));
		RV((fail = mak4_dock_label_decode((const void *)h, &txt)),
		   (ERR("label pid %d: %s\n", o.pid, fail), 0));
		store_badge(sv, o, txt, &tr->msgh_audit);
		Z(txt, CFRelease(txt));
		return 0;
	}
	Z(!handle_pref(sv, h),
	  (ERR("unimplemented msg 0x%x pid %d\n", h->msgh_id, o.pid),
	   fail_req(h, MIG_BAD_ID)));
	return 0;
}
static mach_msg_return_t
recv_msg(Srv *sv, mach_port_t port, mach_msg_option_t opts,
         mach_msg_header_t **out, size_t *cap, void **heap)
{
	mach_msg_header_t *hdr = &sv->msgbuf.header;
	mach_msg_return_t rc;
	size_t need;
	void *dyn;
	*out = 0;
	*cap = 0;
	*heap = 0;
	memset(hdr, 0, sizeof(*hdr));
	rc = mach_msg(hdr, opts | MACH_RCV_LARGE, 0, sizeof(sv->msgbuf.bytes),
	              port, 0, 0);
	if (rc != MACH_RCV_TOO_LARGE) {
		*out = hdr;
		*cap = sizeof(sv->msgbuf.bytes);
		return rc;
	}
	need = (size_t)round_msg(hdr->msgh_size) + MAX_TRAILER_SIZE;
	if (need <= MSG_MAX + MAX_TRAILER_SIZE && (dyn = malloc(need))) {
		memset(dyn, 0, sizeof(*hdr));
		rc = mach_msg(dyn, opts, 0, (mach_msg_size_t)need, port, 0, 0);
		return rc ? (free(dyn), rc) :
		            (*out = dyn, *cap = need, *heap = dyn, 0);
	}
	memset(hdr, 0, sizeof(*hdr));
	return mach_msg(hdr, opts, 0, sizeof(sv->msgbuf.bytes), port, 0, 0);
}
static void
drain(Srv *sv, mach_port_t port)
{
	mach_msg_option_t opts =
		0x102 | MACH_RCV_TRAILER_TYPE(0) |
		MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
	unsigned n;
	for (n = 0; n < 64 && !sv->stopg; n++) {
		mach_msg_header_t *hdr = 0;
		void *heap = 0;
		size_t cap = 0;
		mach_msg_return_t rc =
			recv_msg(sv, port, opts, &hdr, &cap, &heap);
		if (rc == MACH_RCV_TIMED_OUT)
			return;
		if (rc == MACH_RCV_TOO_LARGE) {
			ERR("oversized msg discarded\n");
			continue;
		}
		if (rc) {
			ERR("receive failed: 0x%x\n", rc);
			return;
		}
		Z(!handle_msg(sv, hdr, cap, port == sv->dport),
		  mach_msg_destroy(hdr));
		free(heap);
	}
}
static void
fwd_finish(Srv *sv, Fwd *f, mach_msg_header_t *r, mach_msg_return_t g)
{
	Fwd **pp;
	mach_port_t cli;
	mach_msg_bits_t disp;
	mach_msg_id_t id;
	if (!f || !f->busy)
		return;
	cli = f->cli;
	disp = f->disp;
	id = f->id;
	f->busy = 0;
	f->cli = 0;
	f->dl = 0;
	if (!f->pooled) {
		for (pp = &sv->fovs; *pp && *pp != f; pp = &(*pp)->next)
			;
		Z(*pp, *pp = f->next);
		mak4_cancel_source(&f->rcv);
	}
	if (!g && r && r->msgh_id != MACH_NOTIFY_SEND_ONCE) {
		r->msgh_remote_port = cli;
		r->msgh_local_port = r->msgh_voucher_port = 0;
		r->msgh_bits = MACH_MSGH_BITS(disp, 0) |
		               (r->msgh_bits & MACH_MSGH_BITS_COMPLEX);
		Z(mach_msg(r, 0x11, r->msgh_size, 0, 0, 100, 0),
		  mach_msg_destroy(r));
	} else {
		Z(!g && r, mach_msg_destroy(r));
		ERR("no Dock reply 0x%x: 0x%x\n", id,
		    g ? g : (r ? (mach_msg_return_t)r->msgh_id : 0));
		send_mig_err(cli, disp, id, MIG_SERVER_DIED);
	}
}
static void
fwd_resched(Srv *sv, int disarm)
{
	uint64_t best = UINT64_MAX, t = 0;
	Fwd *f;
	int i;
	if (!sv->ftmr || sv->stopg)
		return;
	for (i = 0; i < FWD_POOL; i++)
		Z(sv->fpool[i].busy && sv->fpool[i].dl < best,
		  best = sv->fpool[i].dl);
	for (f = sv->fovs; f; f = f->next)
		Z(f->busy && f->dl < best, best = f->dl);
	if (best == UINT64_MAX) {
		if (!disarm)
			return;
		sv->ftmr_armed = 0;
		sv->ftmr_dl = 0;
	} else if (sv->ftmr_armed && best >= sv->ftmr_dl)
		return;
	else {
		t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		sv->ftmr_armed = 1;
		sv->ftmr_dl = best;
	}
	dispatch_source_set_timer(
		sv->ftmr,
		best == UINT64_MAX ?
			DISPATCH_TIME_FOREVER :
			dispatch_time(DISPATCH_TIME_NOW,
			              (int64_t)(best > t ? best - t : 1)),
		DISPATCH_TIME_FOREVER, 50000000ULL);
}
static int
fwd_arm(Srv *sv, Fwd *f, mach_port_t rp, int pooled)
{
	f->rcv = MSRC(sv, MACH_RECV, rp, 0, mach_msg_header_t *hdr = 0;
	              void *heap = 0; size_t cap = 0;
	              mach_msg_return_t g =
	                      recv_msg(sv, f->rp, 0x102, &hdr, &cap, &heap);
	              Z(g != MACH_RCV_TIMED_OUT,
	                f->busy     ? fwd_finish(sv, f, hdr, g) :
	                (!g && hdr) ? mach_msg_destroy(hdr) :
	                              (void)0);
	              free(heap),
	              Z(MACH_PORT_VALID(rp),
	                mach_port_mod_refs(mach_task_self(), rp, 1, -1));
	              Z(!pooled, free(f)));
	return f->rcv ? (f->rp = rp, f->pooled = pooled,
	                 dispatch_resume(f->rcv), 1) :
	                0;
}
static int
fwd_dock(Srv *sv, mach_msg_header_t *h)
{
	mach_port_t vch = 0, cli = 0, rp = 0;
	mach_msg_bits_t disp = 0;
	mach_msg_id_t id = h->msgh_id;
	mach_msg_return_t sent;
	Fwd *f = 0;
	int i;
	Z(MACH_PORT_VALID(h->msgh_remote_port),
	  (cli = h->msgh_remote_port,
	   disp = MACH_MSGH_BITS_REMOTE(h->msgh_bits), h->msgh_remote_port = 0,
	   h->msgh_bits &= ~MACH_MSGH_BITS_REMOTE_MASK));
	RV(!mak4_dock_forward_rewrite(h, sv->dfwd, &vch),
	   (ERR("malformed Dock req 0x%x\n", id), h->msgh_remote_port = cli,
	    h->msgh_bits |= disp, 0));
	Z(MACH_PORT_VALID(vch), mach_port_deallocate(mach_task_self(), vch));
	if (cli) {
		if (!sv->pool_init) {
			sv->pool_init = 1;
			sv->ftmr = MSRC(
				sv, TIMER, 0, 0,
				uint64_t t = clock_gettime_nsec_np(
					CLOCK_UPTIME_RAW);
				Fwd * p; Fwd * nx; int j; sv->ftmr_armed = 0;
				sv->ftmr_dl = 0; for (j = 0; j < FWD_POOL; j++)
					Z(sv->fpool[j].busy &&
					          sv->fpool[j].dl <= t,
					  fwd_finish(sv, &sv->fpool[j], 0,
					             MACH_RCV_TIMED_OUT));
				for (p = sv->fovs; p; p = nx) {
					nx = p->next;
					Z(p->dl <= t,
					  fwd_finish(sv, p, 0,
					             MACH_RCV_TIMED_OUT));
				} fwd_resched(sv, 1),
				(void)0);
			Z(sv->ftmr,
			  (dispatch_source_set_timer(
				   sv->ftmr, DISPATCH_TIME_FOREVER,
				   DISPATCH_TIME_FOREVER, 50000000ULL),
			   dispatch_resume(sv->ftmr)));
			for (i = 0; i < FWD_POOL; i++) {
				mach_port_t p = 0;
				Z(!mach_port_allocate(mach_task_self(), 1,
				                      &p) &&
				          !fwd_arm(sv, &sv->fpool[i], p, 1),
				  Z(MACH_PORT_VALID(p),
				    mach_port_mod_refs(mach_task_self(), p, 1,
				                       -1)));
			}
		}
		for (i = 0; i < FWD_POOL && !f; i++)
			Z(!sv->fpool[i].busy &&
			          MACH_PORT_VALID(sv->fpool[i].rp),
			  (f = &sv->fpool[i], rp = f->rp));
		Z(!f && mach_port_allocate(mach_task_self(), 1, &rp), rp = 0);
		h->msgh_local_port = rp;
		h->msgh_bits |= MACH_MSGH_BITS(0, 21);
	}
	if ((sent = mach_msg(h, 0x11, h->msgh_size, 0, 0, 100, 0))) {
		Z(!f, Z(MACH_PORT_VALID(rp),
		        mach_port_mod_refs(mach_task_self(), rp, 1, -1)));
		Z(MACH_PORT_VALID(cli),
		  mach_port_deallocate(mach_task_self(), cli));
		Z(sent == MACH_SEND_INVALID_DEST,
		  (ERR("Dock gone; releasing com.apple.dock.server\n"),
		   mak4_cancel_source(&sv->drcv)));
		ERR("forward 0x%x to Dock: 0x%x\n", id, sent);
		return 0;
	}
	RV(!cli, 1);
	if (!f) {
		RV(!(f = calloc(1, sizeof(*f))) || !MACH_PORT_VALID(rp) ||
		           !fwd_arm(sv, f, rp, 0),
		   (free(f),
		    Z(MACH_PORT_VALID(rp),
		      mach_port_mod_refs(mach_task_self(), rp, 1, -1)),
		    send_mig_err(cli, disp, id, MIG_SERVER_DIED), 1));
		f->next = sv->fovs;
		sv->fovs = f;
	}
	f->cli = cli;
	f->disp = disp;
	f->id = id;
	f->busy = 1;
	f->dl = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + FWD_TIMEOUT_NS;
	fwd_resched(sv, 0);
	return 1;
}
static void
accept_ho(Srv *sv, mach_msg_header_t *h, const audit_token_t *aud)
{
	struct mak4_dock_handoff *m = (void *)h;
	char p[PROC_PIDPATHINFO_MAXSIZE];
	mach_port_limits_t lim = { 1024 };
	audit_token_t tok = *aud;
	mach_port_t port, fwd, back;
	if (h->msgh_size != sizeof(*m) ||
	    !(h->msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    m->body.msgh_descriptor_count != 3 ||
	    (m->back.type | m->server.type | m->forward.type) ||
	    m->back.disposition != 17 || m->server.disposition != 16 ||
	    m->forward.disposition != 17 ||
	    proc_pidpath_audittoken(&tok, p, sizeof(p)) <= 0 ||
	    strcmp(p, "/System/Library/CoreServices/Dock.app/Contents/MacOS/"
	              "Dock") ||
	    sv->dport) {
		ERR("Dock handoff rejected\n");
		return;
	}
	port = m->server.name;
	fwd = m->forward.name;
	back = m->back.name;
	if (!(sv->drcv =
	              MSRC(sv, MACH_RECV, port, 0, drain(sv, sv->dport),
	                   struct mak4_dock_return
	                           r = { { MACH_MSGH_BITS(17, 0) |
	                                           MACH_MSGH_BITS_COMPLEX,
	                                   sizeof(r), back, 0, 0,
	                                   MAK4_DOCK_RETURN_MSG },
	                                 { 1 },
	                                 { .name = port, .disposition = 16 } };
	                   kern_return_t s = mach_msg(
				   &r.header, 0x11, sizeof(r), 0, 0, 1000, 0);
	                   Z(s, (ERR("return Dock server: 0x%x\n", s),
	                         mach_msg_destroy(&r.header)));
	                   Z(MACH_PORT_VALID(fwd),
	                     mach_port_deallocate(mach_task_self(), fwd));
	                   Z(sv->dport == port, sv->dport = sv->dfwd = 0)))) {
		ERR("Dock handoff rejected\n");
		return;
	}
	sv->dport = port;
	sv->dfwd = fwd;
	m->server.name = m->forward.name = m->back.name = 0;
	mach_port_set_attributes(mach_task_self(), sv->dport, 1,
	                         (mach_port_info_t)&lim, 1);
	dispatch_resume(sv->drcv);
	Z(sv->event_cb, sv->event_cb("serving", sv->ctx));
}
struct mak4_dock_server *
mak4_dock_server_start(const char *service_name,
                       Mak4DockServerEventFn event_cb,
                       Mak4DockServerBadgeFn badge_cb, void *ctx,
                       int *out_errno)
{
	struct mak4_dock_server *sv = 0;
	kern_return_t rc;
	size_t pl = sizeof(svc_pfx) - 1, l, i;
	int err = EINVAL;
	if (!service_name || (l = strlen(service_name)) >= sizeof(name_t) ||
	    strncmp(service_name, svc_pfx, pl) ||
	    (l > pl && (service_name[pl] != '.' || l == pl + 1)))
		goto fail_sv;
	for (i = pl; i < l; i++)
		if (!isalnum((unsigned char)service_name[i]) &&
		    !strchr(".-_", service_name[i]))
			goto fail_sv;
	err = ENOMEM;
	if (!(sv = calloc(1, sizeof(*sv))))
		goto fail_sv;
	snprintf(sv->sname, sizeof(sv->sname), "%s", service_name);
	sv->event_cb = event_cb;
	sv->badge_cb = badge_cb;
	sv->ctx = ctx;
	sv->q = dispatch_queue_create(
		"org.mak4.dockd",
		dispatch_queue_attr_make_with_qos_class(
			DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
	sv->grp = dispatch_group_create();
	if (!sv->q || !sv->grp)
		goto fail_sv;
	if ((rc = mach_port_allocate(mach_task_self(), 1, &sv->sport)) ||
	    (rc = mach_port_insert_right(mach_task_self(), sv->sport,
	                                 sv->sport, 20)) ||
	    (rc = bootstrap_register(bootstrap_port, sv->sname, sv->sport))) {
		ERR("register %s: 0x%x\n", sv->sname, rc);
		err = EADDRINUSE;
		goto fail_sv;
	}
	sv->regd = 1;
	if (!(sv->rcv =
	              MSRC(sv, MACH_RECV, sv->sport, 0, drain(sv, sv->sport),
	                   mach_port_t sp = sv->sport;
	                   sv->sport = 0,
	                   Z(MACH_PORT_VALID(sp),
	                     mach_port_mod_refs(mach_task_self(), sp, 1, -1)),
	                   Z(MACH_PORT_VALID(sp),
	                     mach_port_deallocate(mach_task_self(), sp)))))
		goto fail_sv;
	mak4_spring_init(&sv->spr);
	Z(!mak4_spring_start(&sv->spr,
	                     CFSTR("com.apple.springing.prefchanged")),
	  ERR("spring preferences unavailable\n"));
	Z(sv->event_cb, sv->event_cb("listening", sv->ctx));
	dispatch_resume(sv->rcv);
	return sv;
fail_sv:
	Z(sv,
	  (Z(sv->regd, (void)bootstrap_register(bootstrap_port, sv->sname, 0)),
	   Z(MACH_PORT_VALID(sv->sport),
	     mach_port_mod_refs(mach_task_self(), sv->sport, 1, -1)),
	   Z(MACH_PORT_VALID(sv->sport),
	     mach_port_deallocate(mach_task_self(), sv->sport)),
	   Z(sv->grp, dispatch_release(sv->grp)),
	   Z(sv->q, dispatch_release(sv->q)), free(sv)));
	Z(out_errno, *out_errno = err);
	return (void *)0;
}
void
mak4_dock_server_stop(struct mak4_dock_server *sv)
{
	if (!sv)
		return;
	mak4_spring_stop(&sv->spr);
	dispatch_sync(sv->q, ^{
	  size_t i;
	  int k;
	  sv->stopg = 1,
	  Z(sv->regd, ((void)bootstrap_register(bootstrap_port, sv->sname, 0),
		       sv->regd = 0));
	  for (i = 0; i < sv->bcnt; i++)
		  mak4_cancel_source(&sv->badges[i].w),
			  Z(sv->badges[i].lbl, CFRelease(sv->badges[i].lbl));
	  for (sv->bcnt = 0; sv->ccnt;)
		  forget_cli(sv, sv->clients[0].ow);
	  for (k = 0; k < FWD_POOL; k++)
		  Z(sv->fpool[k].busy,
		    fwd_finish(sv, &sv->fpool[k], 0, MACH_RCV_TIMED_OUT)),
			  mak4_cancel_source(&sv->fpool[k].rcv),
			  sv->fpool[k].rp = 0;
	  while (sv->fovs)
		  fwd_finish(sv, sv->fovs, 0, MACH_RCV_TIMED_OUT);
	  mak4_cancel_source(&sv->ftmr), sv->ftmr_armed = 0, sv->ftmr_dl = 0,
					 mak4_cancel_source(&sv->drcv),
					 mak4_cancel_source(&sv->rcv);
	});
	dispatch_group_wait(sv->grp, dispatch_time(0, 3000000000LL));
	free(sv->badges);
	free(sv->clients);
	dispatch_release(sv->grp);
	dispatch_release(sv->q);
	free(sv);
}
