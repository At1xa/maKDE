#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <bsm/libbsm.h>
#include <ctype.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mig_errors.h>
#include <mach/ndr.h>
#include <pthread.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
#include "native-state.h"
#include "protocol.h"
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#define MTS mach_task_self()
#define MPN MACH_PORT_NULL
#define MPV MACH_PORT_VALID
#define MQ dispatch_get_main_queue()
#define ERR(...) fprintf(stderr, "mak4-dockd: " __VA_ARGS__)
#define SEND(m, sz, to) mach_msg(m, 0x11, sz, 0, 0, to, 0)
#define FB(o) ((Badge *)find_ow(badges, bcnt, sizeof(*badges), o))
#define FC(o) ((Client *)find_ow(clients, ccnt, sizeof(*clients), o))
#define Z(c, e) ((c) ? (void)(e) : (void)0)
#define CSRC(s) Z(s, (dispatch_source_cancel(s), dispatch_release(s), (s) = 0))
#define MREL(p) Z(MPV(p), mach_port_deallocate(MTS, p))
#define MRXC(p) Z(MPV(p), mach_port_mod_refs(MTS, p, 1, -1))
#define DS(t, h, m) dispatch_source_create(DISPATCH_SOURCE_TYPE_##t, h, m, MQ)
#define DSE(s, ...)                             \
        dispatch_source_set_event_handler(s, ^{ \
          __VA_ARGS__;                          \
        })
#define DSC(s, ...)                              \
        dispatch_source_set_cancel_handler(s, ^{ \
          __VA_ARGS__;                           \
        })
#define DSR(s, ...)                                    \
        dispatch_source_set_registration_handler(s, ^{ \
          __VA_ARGS__;                                 \
        })
#define CPLX MACH_MSGH_BITS_COMPLEX
static const char pfx[] = "org.mak4.dockd";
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
	dispatch_source_t rcv, tmr;
	int done, refs;
	struct Fwd *next;
} Fwd;
typedef struct {
	uint32_t highLongOfPSN;
	uint32_t lowLongOfPSN;
} Psn;
enum {
	MSG_INIT = 4096,
	MSG_MAX = 65536
};
static Badge *badges;
static Client *clients;
static Fwd *fwds;
static int32_t (*get_psn_pid)(const Psn *, pid_t *);
static pthread_once_t psn_once = PTHREAD_ONCE_INIT;
static union {
	uint64_t align;
	mach_msg_header_t header;
	unsigned char bytes[MSG_INIT + MAX_TRAILER_SIZE];
} msgbuf;
static size_t bcnt, bcap, ccnt, ccap;
static uint64_t cgen;
static struct mak4_spring_preferences spr;
static char sname[sizeof(name_t)];
static mach_port_t sport, dport, dfwd;
static int regd, stopg, exst;
static dispatch_source_t rcv, sigs[2], pwatch, drcv;
static void stop_daemon(int st);
static int fwd_dock(mach_msg_header_t *h);
static void accept_ho(mach_msg_header_t *h, const audit_token_t *a);
static void *
find_ow(void *a, size_t n, size_t el, Owner o)
{
	char *p = a;
	size_t i;
	for (i = 0; i < n; i++, p += el)
		if (((Owner *)p)->pid == o.pid && ((Owner *)p)->ver == o.ver)
			return p;
	return 0;
}
static int
alive(const audit_token_t *a)
{
	char p[PROC_PIDPATHINFO_MAXSIZE];
	return proc_pidpath_audittoken((audit_token_t *)a, p, sizeof(p)) > 0;
}
static void *
grow(void **a, size_t *cap, size_t n, size_t el)
{
	void *g;
	size_t nx = *cap ? *cap * 2 : 16;
	if (n < *cap)
		return *a;
	return (g = realloc(*a, nx * el)) ? (*a = g, *cap = nx, g) : 0;
}
static void
emit(Owner o, CFStringRef lbl, const char *ev)
{
	int ok = printf("{\"pid\":%d,\"pidVersion\":%d,\"label\":", (int)o.pid,
	                o.ver) >= 0;
	if (ok && !lbl)
		ok = fputs("null", stdout) != EOF;
	else if (ok) {
		CFIndex i, n = CFStringGetLength(lbl);
		for (ok = putchar('"') != EOF, i = 0; ok && i < n; i++) {
			UniChar c = CFStringGetCharacterAtIndex(lbl, i);
			ok = c == '"' || c == '\\' ?
			             printf("\\%c", (char)c) >= 0 :
			     c < 0x20 || c > 0x7e ?
			             printf("\\u%04x", (unsigned)c) >= 0 :
			             putchar((char)c) != EOF;
		}
		ok = ok && putchar('"') != EOF;
	}
	Z(!ok || printf(",\"event\":\"%s\"}\n", ev) < 0 || fflush(stdout),
	  stop_daemon(1));
}
static void
drop_badge(Owner o, const char *ev)
{
	Badge *f = FB(o);
	if (f)
		CSRC(f->w), Z(f->lbl, CFRelease(f->lbl)), *f = badges[--bcnt],
							  emit(o, 0, ev);
}
static void
store_badge(Owner o, CFStringRef txt, const audit_token_t *aud)
{
	Badge *f;
	if (!txt)
		return FB(o) ? drop_badge(o, "clear") : emit(o, 0, "clear");
	if (!(f = FB(o))) {
		if (!alive(aud) ||
		    !grow((void **)&badges, &bcap, bcnt, sizeof(*badges)))
			return (void)ERR("ignore/oom pid %d\n", o.pid);
		f = &badges[bcnt++], memset(f, 0, sizeof(*f));
		f->ow = o, f->aud = *aud;
		if (!(f->w = DS(PROC, (uintptr_t)o.pid, DISPATCH_PROC_EXIT)))
			return bcnt--, (void)ERR("watch pid %d\n", o.pid);
		DSE(f->w, drop_badge(o, "exit"));
		DSR(f->w, Badge *b = FB(o);
		    Z(b && !alive(&b->aud), drop_badge(o, "exit")));
		dispatch_resume(f->w);
	}
	Z(f->lbl, CFRelease(f->lbl)), f->lbl = CFStringCreateCopy(0, txt);
	emit(o, f->lbl, "set");
}
static void
send_rep(mach_msg_header_t *req, mach_msg_header_t *rep, mach_msg_size_t sz)
{
	mach_msg_bits_t d = MACH_MSGH_BITS_REMOTE(req->msgh_bits);
	if (!MPV(req->msgh_remote_port) || (d != 18 && d != 17))
		return;
	rep->msgh_bits = MACH_MSGH_BITS(d == 18 ? 18 : 17, 0);
	rep->msgh_size = sz, rep->msgh_remote_port = req->msgh_remote_port;
	rep->msgh_id = (mach_msg_id_t)((uint32_t)req->msgh_id + 100u);
	req->msgh_remote_port = 0,
	req->msgh_bits &= ~MACH_MSGH_BITS_REMOTE_MASK;
	Z(SEND(rep, sz, 0), mach_msg_destroy(rep));
}
static void
fail_req(mach_msg_header_t *req, kern_return_t code)
{
	mig_reply_error_t r = { { 0 }, NDR_record, code };
	send_rep(req, &r.Head, sizeof(r));
}
static void
forget_cli(Owner o)
{
	Client *f = FC(o);
	Z(f, (CSRC(f->death), *f = clients[--ccnt]));
}
static void
res_psn(void)
{
	void *h = dlopen("/System/Library/Frameworks/ApplicationServices."
	                 "framework/Versions/A/Frameworks/HIServices."
	                 "framework/HIServices",
	                 RTLD_LAZY);
	if (!h)
		h = dlopen("/System/Library/Frameworks/ApplicationServices."
		           "framework/ApplicationServices",
		           RTLD_LAZY);
	get_psn_pid = h ? dlsym(h, "GetProcessPID") :
	                  dlsym(RTLD_DEFAULT, "GetProcessPID");
}
static void
reg_cli(struct mak4_dock_client_registration *req, Owner o,
        const audit_token_t *aud)
{
	Psn psn;
	pid_t pid = 0;
	struct mak4_dock_geometry dg;
	struct mak4_dock_client_geometry gm;
	mach_port_t cb;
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
	gm = (struct mak4_dock_client_geometry){
		{ MACH_MSGH_BITS(19, 0), sizeof(gm), 0, 0, 0,
		  MAK4_DOCK_CLIENT_GEOMETRY_MSG },
		NDR_record,
		dg.frame.origin.x,
		dg.frame.origin.y,
		dg.frame.size.width,
		dg.frame.size.height,
		dg.reason,
		dg.orientation,
		0
	};
	cb = req->callback.name;
	if (!(dth = DS(MACH_SEND, cb, DISPATCH_MACH_SEND_DEAD)))
		return fail_req(&req->header, KERN_RESOURCE_SHORTAGE);
	gn = ++cgen;
	DSE(dth, Client *f = FC(o); Z(f && f->gen == gn, forget_cli(o)));
	DSC(dth, mach_port_deallocate(MTS, cb));
	if (forget_cli(o),
	    !grow((void **)&clients, &ccap, ccnt, sizeof(*clients)))
		return CSRC(dth),
		       fail_req(&req->header, KERN_RESOURCE_SHORTAGE);
	clients[ccnt++] = (Client){ o, cb, dth, gn };
	req->callback.name = 0, dispatch_resume(dth);
	if (mach_port_mod_refs(MTS, cb, 0, 1))
		return forget_cli(o),
		       fail_req(&req->header, KERN_INVALID_RIGHT);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
	  struct mak4_dock_client_geometry m = gm;
	  mach_msg_return_t s;
	  m.header.msgh_remote_port = cb;
	  s = SEND(&m.header, sizeof(m), 2000), mach_port_deallocate(MTS, cb);
	  Z(s, dispatch_async(MQ, ^{
	      Client *f = FC(o);
	      Z(f && f->gen == gn, forget_cli(o));
	    }));
	});
	if (MPV(dfwd)) {
		struct mak4_dock_client_registration f = *req;
		f.header.msgh_bits = CPLX | MACH_MSGH_BITS(19, 0);
		f.header.msgh_size = sizeof(f),
		f.header.msgh_remote_port = dfwd;
		f.header.msgh_local_port = f.header.msgh_voucher_port = 0;
		f.callback.name = cb, f.callback.disposition = 19;
		SEND(&f.header, sizeof(f), 100);
	}
	fail_req(&req->header, KERN_SUCCESS);
}
static int32_t
rd_int(CFStringRef k, int32_t fb)
{
	CFPropertyListRef v =
		CFPreferencesCopyAppValue(k, CFSTR("com.apple.dock"));
	int32_t out = fb, r = 0;
	if (v) {
		if (CFGetTypeID(v) == CFNumberGetTypeID() &&
		    CFNumberGetValue((CFNumberRef)v, 3, &r) && r > 0)
			out = r;
		CFRelease(v);
	}
	return out;
}
static int
handle_pref(mach_msg_header_t *h)
{
	static const uint16_t tab[9][3] = {
		{ 0x10, 24, 56 }, { 0x12, 24, 72 }, { 0x15, 24, 44 },
		{ 0x0e, 24, 48 }, { 0x0a, 36, 44 }, { 0x0b, 44, 40 },
		{ 0x09, 40, 40 }, { 0x0c, 36, 44 }, { 0x08, 36, 44 },
	};
	static const CFStringRef ck[8] = {
		CFSTR("wvous-tl-corner"),   CFSTR("wvous-bl-corner"),
		CFSTR("wvous-tr-corner"),   CFSTR("wvous-br-corner"),
		CFSTR("wvous-tl-modifier"), CFSTR("wvous-bl-modifier"),
		CFSTR("wvous-tr-modifier"), CFSTR("wvous-br-modifier")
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
	CFPropertyListRef eff;
	int i, k;
	for (k = 0; k < 9 && 0x17900 + tab[k][0] != h->msgh_id; k++)
		;
	if (k == 9)
		return 0;
	if (h->msgh_size != tab[k][1] || (h->msgh_bits & CPLX) ||
	    (tab[k][1] > 24 &&
	     memcmp(&q->ndr, &NDR_record, sizeof(NDR_record))))
		return fail_req(h, MIG_BAD_ARGUMENTS), 1;
	u.bl.ndr = NDR_record;
	if (k <= 1) {
		CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
		for (i = 0; i < 4; i++)
			if (!k)
				u.ec.corners[i] = rd_int(ck[i], 1);
			else
				u.ecm.corners[i] = rd_int(ck[i], 1),
				u.ecm.modifiers[i] = rd_int(ck[i + 4], 0);
	} else if (k == 2) {
		if (!mak4_dock_workspace_read(&u.ws.count))
			return fail_req(h, KERN_NOT_SUPPORTED), 1;
		u.ws.enabled = 1;
	} else if (k == 3) {
		if (!mak4_dock_geometry_read(&dg))
			return fail_req(h, KERN_NOT_SUPPORTED), 1;
		u.orp.orientation = dg.orientation, u.orp.pinning = 2;
	} else if (k == 4) {
		if (q->key == 2 && spr.available)
			u.fl.value = spr.delay;
		else if (q->key <= 2)
			return fail_req(h, KERN_NOT_SUPPORTED), 1;
	} else if (k == 5) {
		if (q->key < 2)
			return fail_req(h, KERN_NOT_SUPPORTED), 1;
	} else if (k == 6) {
		if (!mak4_dock_set_bool_preference(q->key, &u.sb.status))
			return fail_req(h, KERN_NOT_SUPPORTED), 1;
	} else if (k == 7) {
		u.bl.value = 1;
		CFPreferencesAppSynchronize(CFSTR("com.apple.dock"));
		if ((eff = CFPreferencesCopyAppValue(
			     CFSTR("mineffect"), CFSTR("com.apple.dock")))) {
			if (CFGetTypeID(eff) == CFStringGetTypeID())
				u.bl.value = !CFStringCompare(
						     eff, CFSTR("scale"), 0) ?
				                     2 :
				             !CFStringCompare(
						     eff, CFSTR("suck"), 0) ?
				                     3 :
				                     1;
			CFRelease(eff);
		}
	} else if (q->key == 6) {
		if (!spr.available)
			return fail_req(h, KERN_NOT_SUPPORTED), 1;
		u.bl.value = spr.enabled;
	} else if (!mak4_dock_bool_preference(q->key, &u.bl.value,
	                                      &u.bl.status))
		return fail_req(h, KERN_NOT_SUPPORTED), 1;
	return send_rep(h, &u.h, tab[k][2]), 1;
}
static int
handle_msg(mach_msg_header_t *h, size_t cap, int dock)
{
	size_t off = round_msg(h->msgh_size);
	const mach_msg_audit_trailer_t *tr = (const void *)((char *)h + off);
	Owner o;
	CFStringRef txt = 0;
	const char *fail;
	if (h->msgh_size < sizeof(*h) || off + sizeof(*tr) > cap ||
	    tr->msgh_trailer_type || tr->msgh_trailer_size < sizeof(*tr))
		return ERR("msg 0x%x no audit\n", h->msgh_id),
		       fail_req(h, KERN_NO_ACCESS), 0;
	o.pid = audit_token_to_pid(tr->msgh_audit);
	o.ver = audit_token_to_pidversion(tr->msgh_audit);
	if (dock &&
	    ((h->msgh_id != MAK4_DOCK_REGISTER_CLIENT_MSG &&
	      h->msgh_id != MAK4_PROCESS_LABEL_MESSAGE) ||
	     audit_token_to_euid(tr->msgh_audit) != geteuid() || o.pid <= 0))
		return fwd_dock(h);
	if (audit_token_to_euid(tr->msgh_audit) != geteuid() || o.pid <= 0)
		return ERR("foreign msg 0x%x pid %d\n", h->msgh_id, o.pid),
		       fail_req(h, KERN_NO_ACCESS), 0;
	if (h->msgh_id == MAK4_DOCK_HANDOFF_MSG && !dock)
		return accept_ho(h, &tr->msgh_audit), 0;
	if (h->msgh_id == MAK4_DOCK_REGISTER_CLIENT_MSG)
		return h->msgh_size != sizeof(struct
		                              mak4_dock_client_registration) ?
		               fail_req(h, MIG_BAD_ARGUMENTS) :
		               reg_cli((void *)h, o, &tr->msgh_audit),
		       0;
	if (h->msgh_id == MAK4_PROCESS_LABEL_MESSAGE) {
		if (h->msgh_size != sizeof(struct mak4_label_request) ||
		    MPV(h->msgh_remote_port))
			return ERR("malformed label pid %d\n", o.pid),
			       fail_req(h, MIG_BAD_ARGUMENTS), 0;
		if ((fail = mak4_dock_label_decode((const void *)h, &txt)))
			return ERR("label pid %d: %s\n", o.pid, fail), 0;
		return store_badge(o, txt, &tr->msgh_audit),
		       Z(txt, CFRelease(txt)), 0;
	}
	if (!handle_pref(h))
		ERR("unimplemented msg 0x%x pid %d\n", h->msgh_id, o.pid),
			fail_req(h, MIG_BAD_ID);
	return 0;
}
static mach_msg_return_t
recv_msg(mach_port_t port, mach_msg_option_t opts, mach_msg_header_t **out,
         size_t *cap, void **heap)
{
	mach_msg_return_t rc;
	size_t need;
	void *dyn;
	*out = 0, *cap = 0, *heap = 0;
	memset(&msgbuf.header, 0, sizeof(msgbuf.header));
	rc = mach_msg(&msgbuf.header, opts | MACH_RCV_LARGE, 0,
	              sizeof(msgbuf.bytes), port, 0, 0);
	if (rc == MACH_RCV_TOO_LARGE) {
		need = (size_t)round_msg(msgbuf.header.msgh_size) +
		       MAX_TRAILER_SIZE;
		if (need <= MSG_MAX + MAX_TRAILER_SIZE &&
		    (dyn = malloc(need))) {
			memset(dyn, 0, sizeof(mach_msg_header_t));
			rc = mach_msg((mach_msg_header_t *)dyn, opts, 0,
			              (mach_msg_size_t)need, port, 0, 0);
			if (!rc)
				return *out = dyn, *cap = need, *heap = dyn, 0;
			return free(dyn), rc;
		}
		memset(&msgbuf.header, 0, sizeof(msgbuf.header));
		return mach_msg(&msgbuf.header, opts, 0, sizeof(msgbuf.bytes),
		                port, 0, 0);
	}
	return *out = &msgbuf.header, *cap = sizeof(msgbuf.bytes), rc;
}
static void
drain(mach_port_t port)
{
	mach_msg_option_t opts =
		0x102 | MACH_RCV_TRAILER_TYPE(0) |
		MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);
	unsigned n;
	for (n = 0; n < 64 && !stopg; n++) {
		mach_msg_header_t *hdr = 0;
		void *heap = 0;
		size_t cap = 0;
		mach_msg_return_t rc = recv_msg(port, opts, &hdr, &cap, &heap);
		if (rc == MACH_RCV_TIMED_OUT)
			return;
		if (rc == MACH_RCV_TOO_LARGE) {
			ERR("oversized msg discarded\n");
			continue;
		}
		if (rc)
			return (void)ERR("receive failed: 0x%x\n", rc);
		Z(!handle_msg(hdr, cap, port == dport), mach_msg_destroy(hdr));
		free(heap);
	}
}
static void
fwd_finish(Fwd *f, mach_msg_header_t *r, mach_msg_return_t g)
{
	Fwd **pp;
	mig_reply_error_t e;
	if (!f || f->done)
		return;
	f->done = 1;
	for (pp = &fwds; *pp && *pp != f; pp = &(*pp)->next)
		;
	if (*pp)
		*pp = f->next;
	CSRC(f->tmr), CSRC(f->rcv);
	if (!g && r && r->msgh_id != MACH_NOTIFY_SEND_ONCE) {
		r->msgh_remote_port = f->cli;
		r->msgh_local_port = r->msgh_voucher_port = 0;
		r->msgh_bits =
			MACH_MSGH_BITS(f->disp, 0) | (r->msgh_bits & CPLX);
		Z(SEND(r, r->msgh_size, 100), mach_msg_destroy(r));
	} else {
		if (!g && r)
			mach_msg_destroy(r);
		e = (mig_reply_error_t){ { MACH_MSGH_BITS(f->disp, 0),
		                           sizeof(e), f->cli, 0, 0,
		                           f->id + 100 },
		                         NDR_record,
		                         MIG_SERVER_DIED };
		ERR("no Dock reply 0x%x: 0x%x\n", f->id,
		    g ? g : (r ? (mach_msg_return_t)r->msgh_id : 0));
		Z(SEND(&e.Head, sizeof(e), 100),
		  mach_port_deallocate(MTS, f->cli));
	}
}
static void
fwd_recv(Fwd *f)
{
	mach_msg_header_t *hdr = 0;
	void *heap = 0;
	size_t cap = 0;
	mach_msg_return_t g;
	if (!f || f->done)
		return;
	g = recv_msg(f->rp, 0x102, &hdr, &cap, &heap);
	if (g != MACH_RCV_TIMED_OUT)
		fwd_finish(f, hdr, g);
	free(heap);
}
static void
fwd_watch(mach_port_t rp, mach_port_t cli, mach_msg_bits_t disp,
          mach_msg_id_t id)
{
	Fwd *f = calloc(1, sizeof(*f));
	mig_reply_error_t e = { { MACH_MSGH_BITS(disp, 0), sizeof(e), cli, 0,
	                          0, id + 100 },
	                        NDR_record,
	                        MIG_SERVER_DIED };
	if (f && MPV(rp)) {
		f->rp = rp, f->cli = cli, f->disp = disp, f->id = id;
		f->rcv = DS(MACH_RECV, rp, 0);
		f->tmr = f->rcv ? DS(TIMER, 0, 0) : 0;
		if (f->rcv && f->tmr) {
			f->refs = 2, f->next = fwds, fwds = f;
			DSE(f->rcv, fwd_recv(f));
			DSC(f->rcv, MRXC(rp); Z(!--f->refs, free(f)));
			dispatch_source_set_timer(
				f->tmr,
				dispatch_time(DISPATCH_TIME_NOW, 5000000000LL),
				DISPATCH_TIME_FOREVER, 50000000LL);
			DSE(f->tmr, fwd_finish(f, 0, MACH_RCV_TIMED_OUT));
			DSC(f->tmr, Z(!--f->refs, free(f)));
			dispatch_resume(f->rcv), dispatch_resume(f->tmr);
			return;
		}
		if (f->rcv) {
			f->refs = 1;
			DSC(f->rcv, MRXC(rp); Z(!--f->refs, free(f)));
			dispatch_source_cancel(f->rcv);
			dispatch_resume(f->rcv);
			dispatch_release(f->rcv), f->rcv = 0;
		} else
			MRXC(rp), free(f);
	} else
		free(f), MRXC(rp);
	ERR("no Dock reply 0x%x: 0x%x\n", id, KERN_RESOURCE_SHORTAGE);
	Z(SEND(&e.Head, sizeof(e), 100), mach_port_deallocate(MTS, cli));
}
static int
fwd_dock(mach_msg_header_t *h)
{
	mach_port_t vch = 0, cli = 0, rp = 0;
	mach_msg_bits_t disp = 0;
	mach_msg_id_t id = h->msgh_id;
	mach_msg_return_t sent;
	if (MPV(h->msgh_remote_port))
		cli = h->msgh_remote_port,
		disp = MACH_MSGH_BITS_REMOTE(h->msgh_bits),
		h->msgh_remote_port = 0,
		h->msgh_bits &= ~MACH_MSGH_BITS_REMOTE_MASK;
	if (!mak4_dock_forward_rewrite(h, dfwd, &vch))
		return ERR("malformed Dock req 0x%x\n", h->msgh_id),
		       h->msgh_remote_port = cli, h->msgh_bits |= disp, 0;
	MREL(vch);
	if (cli) {
		Z(mach_port_allocate(MTS, 1, &rp), rp = 0);
		h->msgh_local_port = rp, h->msgh_bits |= MACH_MSGH_BITS(0, 21);
	}
	if (!(sent = SEND(h, h->msgh_size, 100))) {
		Z(cli, fwd_watch(rp, cli, disp, id));
		return 1;
	}
	if (MRXC(rp), MREL(cli), sent == MACH_SEND_INVALID_DEST)
		ERR("Dock gone; releasing com.apple.dock.server\n"),
			CSRC(drcv);
	return ERR("forward 0x%x to Dock: 0x%x\n", h->msgh_id, sent), 0;
}
static void
rel_exit(void)
{
	MRXC(sport), MREL(sport), sport = 0, free(badges), badges = 0;
	free(clients), clients = 0, fflush(stdout), exit(exst);
}
static void
accept_ho(mach_msg_header_t *h, const audit_token_t *aud)
{
	static const char dpath[] =
		"/System/Library/CoreServices/Dock.app/Contents/MacOS/Dock";
	struct mak4_dock_handoff *m = (void *)h;
	char p[PROC_PIDPATHINFO_MAXSIZE];
	mach_port_limits_t lim = { 1024 };
	audit_token_t tok = *aud;
	mach_port_t port, fwd, back;
	if (h->msgh_size != sizeof(*m) || !(h->msgh_bits & CPLX) ||
	    m->body.msgh_descriptor_count != 3 || m->back.type ||
	    m->back.disposition != 17 || m->server.type ||
	    m->server.disposition != 16 || m->forward.type ||
	    m->forward.disposition != 17 ||
	    proc_pidpath_audittoken(&tok, p, sizeof(p)) <= 0 ||
	    strcmp(p, dpath) || dport)
		return (void)ERR("Dock handoff rejected\n");
	if (!(drcv = DS(MACH_RECV, m->server.name, 0)))
		return;
	dport = port = m->server.name, dfwd = fwd = m->forward.name;
	back = m->back.name;
	m->server.name = m->forward.name = m->back.name = 0;
	mach_port_set_attributes(MTS, dport, 1, (mach_port_info_t)&lim, 1);
	DSE(drcv, drain(dport));
	DSC(drcv, struct mak4_dock_return r = { { MACH_MSGH_BITS(17, 0) | CPLX,
	                                          sizeof(r), back, 0, 0,
	                                          MAK4_DOCK_RETURN_MSG },
	                                        { 1 },
	                                        { .name = port,
	                                          .disposition = 16,
	                                          .type = 0 } };
	    kern_return_t s = SEND(&r.header, sizeof(r), 1000);
	    Z(s, (ERR("return Dock server: 0x%x\n", s),
	          mach_msg_destroy(&r.header)));
	    mach_port_deallocate(MTS, fwd); Z(dport == port, dport = dfwd = 0);
	    Z(stopg, rcv ? (void)CSRC(rcv) : rel_exit()));
	dispatch_resume(drcv), ERR("serving com.apple.dock.server\n");
	puts("{\"event\":\"serving\"}"), fflush(stdout);
}
static void
stop_daemon(int st)
{
	size_t i;
	if (stopg)
		return;
	stopg = 1, exst = st, mak4_spring_stop(&spr);
	Z(regd,
	  ((void)bootstrap_register(bootstrap_port, sname, 0), regd = 0));
	for (i = 0; i < bcnt; i++)
		CSRC(badges[i].w), Z(badges[i].lbl, CFRelease(badges[i].lbl));
	for (bcnt = 0; ccnt;)
		forget_cli(clients[0].ow);
	while (fwds)
		fwd_finish(fwds, 0, MACH_RCV_TIMED_OUT);
	CSRC(sigs[0]), CSRC(sigs[1]), CSRC(pwatch);
	drcv ? (void)CSRC(drcv) : rcv ? (void)CSRC(rcv) : rel_exit();
}
int
main(int argc, char **argv)
{
	static const int sn[2] = { SIGTERM, SIGINT };
	kern_return_t rc;
	const char *pe;
	size_t pl = sizeof(pfx) - 1, l, i;
	if (argc != 2)
		return fprintf(stderr, "usage: %s SERVICE_NAME\n", argv[0]), 2;
	l = strlen(argv[1]);
	if (l >= sizeof(name_t) || strncmp(argv[1], pfx, pl) ||
	    (l > pl && (argv[1][pl] != '.' || l == pl + 1)))
		return ERR("invalid service name\n"), 2;
	for (i = pl; i < l; i++)
		if (!isalnum((unsigned char)argv[1][i]) && argv[1][i] != '.' &&
		    argv[1][i] != '-' && argv[1][i] != '_')
			return ERR("invalid service name\n"), 2;
	snprintf(sname, sizeof(sname), "%s", argv[1]);
	signal(SIGPIPE, SIG_IGN), setvbuf(stdout, 0, _IOLBF, 0);
	for (i = 0; i < 2; i++)
		signal(sn[i], SIG_IGN),
			sigs[i] = DS(SIGNAL, (uintptr_t)sn[i], 0),
			DSE(sigs[i], stop_daemon(0)), dispatch_resume(sigs[i]);
	if ((rc = mach_port_allocate(MTS, 1, &sport)) ||
	    (rc = mach_port_insert_right(MTS, sport, sport, 20)) ||
	    (rc = bootstrap_register(bootstrap_port, sname, sport)))
		ERR("register %s: 0x%x\n", sname, rc), stop_daemon(1);
	regd = 1, rcv = DS(MACH_RECV, sport, 0), DSE(rcv, drain(sport));
	DSC(rcv, rel_exit()), dispatch_resume(rcv);
	if ((pe = getenv("MAK4_DOCK_PARENT_PID"))) {
		char *end = 0;
		long pr = strtol(pe, &end, 10);
		pid_t par = (pid_t)pr;
		if (!end || *end || pr <= 1 || pr > INT32_MAX ||
		    pr != getppid() ||
		    !(pwatch = DS(PROC, (uintptr_t)par, DISPATCH_PROC_EXIT)))
			ERR("invalid parent\n"), stop_daemon(1),
				dispatch_main();
		DSE(pwatch, stop_daemon(0));
		DSR(pwatch, Z(getppid() != par, stop_daemon(0)));
		dispatch_resume(pwatch);
	}
	mak4_spring_init(&spr);
	Z(!mak4_spring_start(&spr, CFSTR("com.apple.springing.prefchanged")),
	  ERR("spring preferences unavailable\n"));
	ERR("listening on %s\n", sname);
	puts("{\"event\":\"listening\"}"), fflush(stdout);
	malloc_zone_pressure_relief(NULL, 0);
	CFRunLoopRun(), stop_daemon(1), dispatch_main();
}
