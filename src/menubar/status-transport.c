#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <bsm/libbsm.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/notify.h>
#include <math.h>
#include <pthread.h>
#include <servers/bootstrap.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc.h>
#include <unistd.h>

#include "../process.h"
#include "status-pixels.h"
#include "status-transport.h"

#define CTL_ID 0x4d345343
#define PKT_CAP 16384
#define BGRA 0x42475241
#define REL(p)                                                       \
        (MACH_PORT_VALID(p) ?                                        \
                 (void)mach_port_deallocate(mach_task_self(), (p)) : \
                 (void)0)
#define RCVO                                                \
        (MACH_RCV_MSG | MACH_RCV_TIMEOUT |                  \
         MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) | \
         MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT))
#define EQ(a, b) (!strcmp((a), (b)))
#define EPM(e, p, c, n, d)                                                \
        (((d) < 0 || (e)->pending == (d)) && (!(p) || (e)->pid == (p)) && \
         (!(c) || (e)->ctl == (c)) && (!(n) || EQ((e)->name, (n))))
#define ALIVE(e, s)                                         \
        ((!(s) || hright((e)->ctl, MACH_PORT_TYPE_SEND)) && \
         (e)->birth == mkd_process_birth(((e)->pid), 1))

typedef struct mkd_status_host Host;
typedef struct mkd_status_owner Owner;
typedef mach_msg_header_t Mhdr;
typedef mach_send_possible_notification_t Mspn;
struct packet {
	Mhdr hdr;
	uint32_t len;
	char bytes[PKT_CAP];
};
struct endpoint {
	struct endpoint *next;
	char *name;
	pid_t pid;
	int pidver;
	uint64_t birth;
	mach_port_t ctl;
	int pending, retry, refresh;
};
struct mkd_status_host {
	mach_port_t rcv, pixels;
	dispatch_source_t src, bsrc;
	dispatch_queue_t bq;
	dispatch_semaphore_t bdone;
	pthread_mutex_t lock;
	struct endpoint *eps;
	struct received *rx;
	void (^conn)(pid_t, const char *);
	void (^msg)(pid_t, const char *, const char *);
	int stopped;
	unsigned refs;
};
struct mkd_status_owner {
	mach_port_t rcv, host, pixels;
	pid_t pid;
	CFRunLoopSourceRef src;
	void (^cmd)(const char *, const char *);
	int stopped, retry, delivering;
	unsigned refs;
};
struct received {
	union {
		struct packet pkt;
		unsigned char b[sizeof(struct packet) + MAX_TRAILER_SIZE];
	} m;
	char *cmd, *arg;
	pid_t pid;
	int pidver;
	mach_port_t ctl;
};
static uint8_t hlut[164][256];
static uint8_t hlut_ready[164];

static int
hright(mach_port_t p, mach_port_type_t w)
{
	mach_port_type_t t;
	return mach_port_type(mach_task_self(), p, &t) == KERN_SUCCESS &&
	       (t & w);
}
static kern_return_t
smsg(Mhdr *h)
{
	kern_return_t kr = mach_msg(h, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	                            h->msgh_size, 0, 0, 0, 0);
	if (kr) {
		if (MACH_MSGH_BITS_LOCAL(h->msgh_bits) ==
		    MACH_MSG_TYPE_PORT_SEND)
			REL(h->msgh_local_port);
		h->msgh_local_port = 0;
		mach_msg_destroy(h);
	}
	return kr;
}
static void
req_sp(mach_port_t dst, mach_port_t rcv, int *flag)
{
	mach_port_t prev = 0;
	if (*flag || !MACH_PORT_VALID(dst) || !MACH_PORT_VALID(rcv))
		return;
	*flag = !mach_port_request_notification(
		mach_task_self(), dst, MACH_NOTIFY_SEND_POSSIBLE, 1, rcv,
		MACH_MSG_TYPE_MAKE_SEND_ONCE, &prev);
	REL(prev);
}
static mach_msg_audit_trailer_t *
audit_tr(Mhdr *h)
{
	mach_msg_audit_trailer_t *a =
		(void *)((unsigned char *)h + round_msg(h->msgh_size));
	return a->msgh_trailer_type == MACH_MSG_TRAILER_FORMAT_0 &&
	                       a->msgh_trailer_size >= sizeof(*a) ?
	               a :
	               NULL;
}
static int
is_spn(Mhdr *h, mach_port_t *port)
{
	Mspn *n = (void *)h;
	mach_msg_audit_trailer_t *a;
	if (h->msgh_id != MACH_NOTIFY_SEND_POSSIBLE ||
	    (h->msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    h->msgh_size != offsetof(Mspn, trailer) || !(a = audit_tr(h)) ||
	    audit_token_to_pid(a->msgh_audit) != 0)
		return 0;
	*port = n->not_port;
	return 1;
}
static int
audit_ok(Mhdr *h, pid_t *pid, int *pidver)
{
	mach_msg_audit_trailer_t *a;
	if ((h->msgh_remote_port && (!MACH_PORT_VALID(h->msgh_remote_port) ||
	                             MACH_MSGH_BITS_REMOTE(h->msgh_bits) !=
	                                     MACH_MSG_TYPE_PORT_SEND)) ||
	    !(a = audit_tr(h)) ||
	    audit_token_to_euid(a->msgh_audit) != geteuid())
		return 0;
	*pid = audit_token_to_pid(a->msgh_audit);
	if (pidver)
		*pidver = audit_token_to_pidversion(a->msgh_audit);
	return 1;
}
size_t
mkd_status_pixels_row(size_t w, size_t h)
{
	size_t r;
	if (!w || !h || w > UINT32_MAX / 4 || h > UINT32_MAX)
		return 0;
	r = IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, w * 4);
	return !r || h > INT64_MAX / r || h > SIZE_MAX / r ? 0 : r;
}
IOSurfaceRef
mkd_status_pixels_create(size_t w, size_t h)
{
	const void *k[6] = {
		kIOSurfaceWidth,           kIOSurfaceHeight,
		kIOSurfaceBytesPerElement, kIOSurfaceBytesPerRow,
		kIOSurfaceAllocSize,       kIOSurfacePixelFormat
	};
	size_t r = mkd_status_pixels_row(w, h), i;
	int64_t v[6] = { (int64_t)w, (int64_t)h,       4,
	                 (int64_t)r, (int64_t)(r * h), BGRA };
	CFNumberRef num[6];
	CFDictionaryRef pr;
	IOSurfaceRef s;
	if (!r)
		return NULL;
	for (i = 0; i < 6; i++)
		num[i] = CFNumberCreate(NULL, kCFNumberSInt64Type, &v[i]);
	pr = CFDictionaryCreate(NULL, k, (const void **)num, 6,
	                        &kCFTypeDictionaryKeyCallBacks,
	                        &kCFTypeDictionaryValueCallBacks);
	s = IOSurfaceCreate(pr);
	CFRelease(pr);
	for (i = 0; i < 6; i++)
		CFRelease(num[i]);
	return s;
}
kern_return_t
mkd_status_send_pixels(mach_port_t h, uint64_t id, IOSurfaceRef surf,
                        mach_port_t ctl)
{
	mach_port_t p;
	struct MkdStatusPixels m;
	kern_return_t kr;
	if (ctl && !MACH_PORT_VALID(ctl))
		return KERN_INVALID_RIGHT;
	if (!MACH_PORT_VALID(p = IOSurfaceCreateMachPort(surf)))
		return KERN_RESOURCE_SHORTAGE;
	m = (struct MkdStatusPixels){
		{ MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
		                 ctl ? MACH_MSG_TYPE_MAKE_SEND : 0) |
		          MACH_MSGH_BITS_COMPLEX,
		  sizeof(m), h, ctl, 0, MKD_STATUS_PIXELS },
		{ 1 },
		{ p, 0, 0, MACH_MSG_TYPE_COPY_SEND, MACH_MSG_PORT_DESCRIPTOR },
		id,
	};
	kr = smsg(&m.header);
	REL(p);
	return kr;
}
static kern_return_t
pub_px(const char *svc, mach_port_t *h, mach_port_t ctl, uint64_t id,
       IOSurfaceRef cand, IOSurfaceRef *cur, int *pub)
{
	kern_return_t kr;
	*pub = 0;
	if (!cand)
		return KERN_INVALID_ARGUMENT;
	if (!svc && !hright(*h, MACH_PORT_TYPE_SEND))
		return MACH_SEND_INVALID_DEST;
	if (!svc && ctl && !hright(ctl, MACH_PORT_TYPE_RECEIVE))
		return KERN_INVALID_RIGHT;
	if (cand == *cur)
		return KERN_SUCCESS;
	if (svc && !MACH_PORT_VALID(*h) &&
	    (kr = bootstrap_look_up(bootstrap_port, svc, h)))
		return kr;
	if (!(kr = mkd_status_send_pixels(*h, id, cand, ctl))) {
		CFRetain(cand);
		if (*cur)
			CFRelease(*cur);
		*cur = cand;
		*pub = 1;
	} else if (svc && kr != MACH_SEND_TIMED_OUT) {
		REL(*h);
		*h = 0;
	}
	return kr;
}
kern_return_t
mkd_status_publish_pixels_to(mach_port_t h, mach_port_t c, uint64_t id,
                              IOSurfaceRef cd, IOSurfaceRef *cu, int *pb)
{
	return pub_px(NULL, &h, c, id, cd, cu, pb);
}
kern_return_t
mkd_status_publish_pixels(const char *s, mach_port_t *h, uint64_t id,
                           IOSurfaceRef cd, IOSurfaceRef *cu, int *pb)
{
	return pub_px(s, h, 0, id, cd, cu, pb);
}
kern_return_t
mkd_status_receive_pixels(mach_port_t pt, mach_msg_timeout_t to, pid_t *ow,
                           uint64_t *id, IOSurfaceRef *sf, mach_port_t *ctl)
{
	union {
		Mhdr hdr;
		unsigned char
			b[sizeof(struct MkdStatusPixels) + MAX_TRAILER_SIZE];
	} m;
	struct MkdStatusPixels *f = (void *)&m;
	kern_return_t kr;
	pid_t pid;
	*sf = NULL;
	*ow = 0;
	*id = 0;
	if (ctl)
		*ctl = 0;
	if ((kr = mach_msg(&m.hdr, RCVO, 0, sizeof(m), pt, to, 0)))
		return kr;
	kr = KERN_INVALID_ARGUMENT;
	if (m.hdr.msgh_id == MKD_STATUS_PIXELS &&
	    m.hdr.msgh_size == sizeof(*f) &&
	    (m.hdr.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    f->body.msgh_descriptor_count == 1 &&
	    f->surface.type == MACH_MSG_PORT_DESCRIPTOR &&
	    f->surface.disposition == MACH_MSG_TYPE_PORT_SEND &&
	    audit_ok(&m.hdr, &pid, NULL) &&
	    (*sf = IOSurfaceLookupFromMachPort(f->surface.name))) {
		if (IOSurfaceGetPixelFormat(*sf) == BGRA) {
			*ow = pid;
			*id = f->identity;
			kr = KERN_SUCCESS;
			if (ctl) {
				*ctl = m.hdr.msgh_remote_port;
				m.hdr.msgh_remote_port = 0;
			}
		} else {
			CFRelease(*sf);
			*sf = NULL;
		}
	}
	mach_msg_destroy(&m.hdr);
	return kr;
}
int
mkd_status_pixels_available(const char *svc)
{
	mach_port_t p = 0;
	return !bootstrap_look_up(bootstrap_port, svc, &p) ? (REL(p), 1) : 0;
}
kern_return_t
mkd_status_pixels_listen(const char *nm, mach_port_t *pt)
{
	name_t svc;
	kern_return_t kr;
	*pt = 0;
	if (!nm || strlcpy(svc, nm, sizeof(svc)) >= sizeof(svc))
		return KERN_INVALID_ARGUMENT;
	if ((kr = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	                             pt)))
		return kr;
	kr = mach_port_insert_right(mach_task_self(), *pt, *pt,
	                            MACH_MSG_TYPE_MAKE_SEND);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (!kr)
		kr = bootstrap_register(bootstrap_port, svc, *pt);
#pragma clang diagnostic pop
	return kr ? (mkd_status_pixels_close(*pt), *pt = 0, kr) : kr;
}
kern_return_t
mkd_status_pixels_close(mach_port_t p)
{
	kern_return_t kr = mach_port_mod_refs(mach_task_self(), p,
	                                      MACH_PORT_RIGHT_RECEIVE, (-1));
	return kr ? kr : mach_port_deallocate(mach_task_self(), p);
}
#define HLPX(v, e) ((uint8_t)lround(fmin(1, pow((v) / 255., (e))) * 255))
void
mkd_status_pixels_highlight(unsigned char *px, size_t st, size_t w, size_t h)
{
	int c;
	size_t y;
	for (y = 0; y < h; y++) {
		unsigned char *p = px + y * st, *end = p + w * 4;
		for (; p < end; p += 4) {
			unsigned a = p[3];
			if (a > 91) {
				unsigned idx = a - 92;
				uint8_t *row = hlut[idx];
				if (!hlut_ready[idx]) {
					double e =
						a == 255 ?
							1.0 / 1.9 :
							1.0 / (2.0 * (.7 * a /
							              255.0) +
							       .5);
					for (c = 0; c < 256; c++)
						row[c] = HLPX(c, e);
					hlut_ready[idx] = 1;
				}
				p[0] = row[p[0]];
				p[1] = row[p[1]];
				p[2] = row[p[2]];
			}
		}
	}
}
void
mkd_status_retry_cancel(struct mkd_status_retry *r)
{
	++r->generation;
	r->pending = 0;
}
void
mkd_status_retry_schedule(struct mkd_status_retry *r, void (*ch)(void))
{
	unsigned long g = r->generation;
	if (r->pending)
		return;
	r->pending = 1;
	dispatch_async(dispatch_get_main_queue(), ^{
	  if (g == r->generation)
		  r->pending = 0, ch();
	});
}
static void
drop_ep(struct endpoint **cur)
{
	struct endpoint *ep = *cur;
	*cur = ep->next;
	REL(ep->ctl);
	free(ep->name);
	free(ep);
}
static void
drop_m(Host *h, pid_t pid, mach_port_t ctl, struct endpoint *keep)
{
	struct endpoint **c = &h->eps, *ep;
	while ((ep = *c))
		ep != keep &&EPM(ep, pid, ctl, NULL, -1) ?
			drop_ep(c) :
			(void)(c = &ep->next);
}
static struct endpoint *
find_ep(Host *h, pid_t pid, mach_port_t ctl, const char *nm, int pd)
{
	struct endpoint *ep;
	for (ep = h->eps; ep; ep = ep->next)
		if (EPM(ep, pid, ctl, nm, pd))
			return ep;
	return NULL;
}
static kern_return_t
spkt(mach_port_t dst, mach_port_t rcv, const char *c, const char *a)
{
	struct packet p;
	size_t al = strlen(c) + 1, bl = strlen(a) + 1, used, total;
	if (al > PKT_CAP || bl > PKT_CAP - al)
		return KERN_INVALID_ARGUMENT;
	used = sizeof(p.hdr) + sizeof(p.len) + al + bl;
	total = round_msg(used);
	p.len = (uint32_t)(al + bl);
	memcpy(p.bytes, c, al);
	memcpy(p.bytes + al, a, bl);
	if (total > used)
		memset(p.bytes + al + bl, 0, total - used);
	p.hdr = (Mhdr){ MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
	                               rcv ? MACH_MSG_TYPE_MAKE_SEND : 0),
	                (mach_msg_size_t)total,
	                dst,
	                rcv,
	                0,
	                CTL_ID };
	return smsg(&p.hdr);
}
static kern_return_t
dpkt(Mhdr *hdr, struct received *r)
{
	struct packet *p = (void *)hdr;
	char *sep;
	kern_return_t kr = KERN_INVALID_ARGUMENT;
	if (hdr->msgh_id == CTL_ID &&
	    !(hdr->msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    hdr->msgh_size >= sizeof(*hdr) + 6 &&
	    hdr->msgh_size <= sizeof(*p) && p->len >= 2 && p->len <= PKT_CAP &&
	    hdr->msgh_size == round_msg(sizeof(*hdr) + 4 + p->len) &&
	    (sep = memchr(p->bytes, 0, p->len)) &&
	    sep < p->bytes + p->len - 1 &&
	    memchr(sep + 1, 0, (size_t)(p->bytes + p->len - sep - 1)) ==
	            p->bytes + p->len - 1 &&
	    audit_ok(hdr, &r->pid, &r->pidver)) {
		r->cmd = p->bytes;
		r->arg = sep + 1;
		r->ctl = hdr->msgh_remote_port;
		hdr->msgh_remote_port = 0;
		kr = KERN_SUCCESS;
	}
	mach_msg_destroy(hdr);
	return kr;
}
static kern_return_t
rpkt(mach_port_t pt, mach_msg_timeout_t to, struct received *r,
     mach_port_t *sp)
{
	kern_return_t kr;
	memset(&r->m.pkt.hdr, 0, sizeof(r->m.pkt.hdr) + sizeof(r->m.pkt.len));
	r->cmd = r->arg = NULL;
	r->pid = r->pidver = 0;
	r->ctl = 0;
	if (sp)
		*sp = 0;
	if ((kr = mach_msg(&r->m.pkt.hdr, RCVO, 0, sizeof(r->m), pt, to, 0)))
		return kr;
	return sp && is_spn(&r->m.pkt.hdr, sp) ?
	               (mach_msg_destroy(&r->m.pkt.hdr), KERN_SUCCESS) :
	               dpkt(&r->m.pkt.hdr, r);
}
static void
relh(Host *h)
{
	unsigned l;
	pthread_mutex_lock(&h->lock);
	l = --h->refs;
	pthread_mutex_unlock(&h->lock);
	if (l)
		return;
	if (h->conn)
		Block_release(h->conn);
	if (h->msg)
		Block_release(h->msg);
	free(h->rx);
	pthread_mutex_destroy(&h->lock);
	free(h);
}
static void
h_dispatch(Host *h, int async, pid_t pid, const char *cmd, const char *arg)
{
	char *c = NULL, *a = strdup(arg);
	if (async && a && (!cmd || (c = strdup(cmd))))
		++h->refs;
	else if (async) {
		free(c);
		free(a);
		c = a = NULL;
	}
	pthread_mutex_unlock(&h->lock);
	if (!a)
		return;
	if (async)
		dispatch_async(dispatch_get_main_queue(), ^{
		  if (!h->stopped)
			  c ? h->msg(pid, c, a) : h->conn(pid, a);
		  free(c), free(a), relh(h);
		});
	else
		cmd ? h->msg(pid, cmd, a) : h->conn(pid, a), free(a);
}
static void
drainh(Host *h, int async)
{
	struct received *rp;
	struct endpoint *ep, **c, *old;
	kern_return_t kr;
	unsigned i, pd;
	int st, dis;
	const char *sfx;
	char *end;
	if (!h->rx && !(h->rx = malloc(sizeof(*h->rx))))
		return;
	rp = h->rx;
	for (i = 0; i < 32; i++) {
		mach_port_t sp = 0;
		pthread_mutex_lock(&h->lock);
		st = h->stopped;
		pthread_mutex_unlock(&h->lock);
		if (st ||
		    (kr = rpkt(h->rcv, 0, rp, &sp)) == MACH_RCV_TIMED_OUT)
			break;
		if (kr)
			continue;
		pthread_mutex_lock(&h->lock);
		dis = 0;
		if (h->stopped) {
		} else if (sp) {
			ep = find_ep(h, 0, sp, NULL, 0);
			if (ep && ep->retry && (ep->retry = 0, 1) &&
			    ALIVE(ep, 1)) {
				if (ep->refresh &&
				    (kr = spkt(ep->ctl, 0,
				               "remote-pixels-retry-all",
				               ""))) {
					if (kr == MACH_SEND_TIMED_OUT)
						req_sp(ep->ctl, h->rcv,
						       &ep->retry);
					goto next;
				}
				ep->refresh = 0;
				dis = 1;
				h_dispatch(h, async, ep->pid, "retry",
				           ep->name);
			}
		} else if (EQ(rp->cmd, "status") || EQ(rp->cmd, "tray") ||
		           EQ(rp->cmd, "popup")) {
			ep = find_ep(h, rp->pid, rp->ctl, NULL, 0);
			if (ep && ep->pidver == rp->pidver) {
				dis = 1;
				h_dispatch(h, async, rp->pid, rp->cmd,
				           rp->arg);
			}
		} else if (!MACH_PORT_VALID(rp->ctl)) {
		} else if (EQ(rp->cmd, "goodbye")) {
			drop_m(h, rp->pid, rp->ctl, NULL);
		} else if (EQ(rp->cmd, "confirm")) {
			ep = find_ep(h, rp->pid, rp->ctl, rp->arg, 1);
			if (ep && ep->pidver == rp->pidver &&
			    !spkt(rp->ctl, 0, "bound", rp->arg)) {
				drop_m(h, rp->pid, 0, ep);
				ep->pending = 0;
				dis = 1;
				h_dispatch(h, async, ep->pid, NULL, ep->name);
			}
		} else if (EQ(rp->cmd, "hello") &&
		           (sfx = strrchr(rp->arg, '.')) && sfx[1] &&
		           strtol(sfx + 1, &end, 10) == rp->pid && !*end) {
			for (pd = 0, c = &h->eps; (old = *c);) {
				if (ALIVE(old, 1) &&
				    !(old->pending && old->pid == rp->pid)) {
					pd += old->pending;
					c = &old->next;
				} else {
					drop_ep(c);
				}
			}
			if (pd < 64 && (ep = calloc(1, sizeof(*ep)))) {
				ep->name = strdup(rp->arg);
				ep->pidver = rp->pidver;
				ep->birth = mkd_process_birth(rp->pid, 1);
				if (ep->name && ep->birth &&
				    !spkt(rp->ctl, h->pixels, "ready",
				          rp->arg)) {
					ep->ctl = rp->ctl;
					rp->ctl = 0;
					ep->pid = rp->pid;
					ep->pending = 1;
					ep->next = h->eps;
					h->eps = ep;
				} else {
					free(ep->name);
					free(ep);
				}
			}
		}
next:
		if (!dis)
			pthread_mutex_unlock(&h->lock);
		REL(rp->ctl);
	}
}
static void
ev_host(void *p)
{
	drainh(p, ((Host *)p)->bsrc != NULL);
}
static void
cn_host(void *p)
{
	Host *h = p;
	if (h->bsrc) {
		dispatch_semaphore_signal(h->bdone);
		return;
	}
	mkd_status_pixels_close(h->rcv);
	dispatch_release(h->src);
	h->src = NULL;
	relh(h);
}
static int
mk_msrc(dispatch_source_t *sl, mach_port_t p, dispatch_queue_t q, void *ctx)
{
	dispatch_source_t s = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_MACH_RECV, p, 0, q);
	if (!s)
		return 0;
	dispatch_set_context(s, ctx);
	dispatch_source_set_event_handler_f(s, ev_host);
	dispatch_source_set_cancel_handler_f(s, cn_host);
	*sl = s;
	dispatch_resume(s);
	return 1;
}
static void
finboot(Host *h)
{
	if (!h->bsrc)
		return;
	dispatch_source_cancel(h->bsrc);
	dispatch_semaphore_wait(h->bdone, DISPATCH_TIME_FOREVER);
	dispatch_release(h->bsrc);
	dispatch_release(h->bq);
	dispatch_release(h->bdone);
	h->bsrc = NULL;
	h->bq = NULL;
	h->bdone = NULL;
}
Host *
mkd_status_host_start(const char *svc, mach_port_t px,
                       void (^conn)(pid_t, const char *),
                       void (^msg)(pid_t, const char *, const char *))
{
	Host *h;
	if (!conn || !msg || !MACH_PORT_VALID(px) ||
	    !(h = calloc(1, sizeof(*h))))
		return NULL;
	h->refs = 2;
	if (pthread_mutex_init(&h->lock, NULL)) {
		free(h);
		return (Host *)NULL;
	}
	h->bq = dispatch_queue_create(
		"org.makde.status-host",
		dispatch_queue_attr_make_with_qos_class(
			DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
	h->bdone = dispatch_semaphore_create(0);
	if (!h->bq || !h->bdone || mkd_status_pixels_listen(svc, &h->rcv))
		goto fail;
	h->pixels = px;
	h->conn = Block_copy(conn);
	h->msg = Block_copy(msg);
	if (!mk_msrc(&h->bsrc, h->rcv, h->bq, h))
		goto fail;
	dispatch_async(dispatch_get_main_queue(), ^{
	  finboot(h);
	  if (!h->stopped &&
	      mk_msrc(&h->src, h->rcv, dispatch_get_main_queue(), h))
		  drainh(h, 0);
	  relh(h);
	});
	return h;
fail:
	if (MACH_PORT_VALID(h->rcv))
		mkd_status_pixels_close(h->rcv);
	if (h->bq)
		dispatch_release(h->bq);
	if (h->bdone)
		dispatch_release(h->bdone);
	h->refs = 1;
	relh(h);
	return (Host *)NULL;
}
void
mkd_status_host_stop(Host *h)
{
	if (!h)
		return;
	pthread_mutex_lock(&h->lock);
	if (h->stopped) {
		pthread_mutex_unlock(&h->lock);
		return;
	}
	h->stopped = 1;
	drop_m(h, 0, 0, NULL);
	pthread_mutex_unlock(&h->lock);
	if (h->bsrc) {
		finboot(h);
		mkd_status_pixels_close(h->rcv);
		relh(h);
	} else if (h->src)
		dispatch_source_cancel(h->src);
}
void
mkd_status_host_forget(Host *h, pid_t pid)
{
	if (h) {
		pthread_mutex_lock(&h->lock);
		drop_m(h, pid, 0, NULL);
		pthread_mutex_unlock(&h->lock);
	}
}
static int
hq(Host *h, pid_t pid, mach_port_t ctl, const char *nm, const char *cmd,
   const char *arg, int ref)
{
	struct endpoint *ep;
	kern_return_t kr;
	int r = cmd && !ref ? -1 : 0;
	if (!h)
		return r;
	pthread_mutex_lock(&h->lock);
	if (h->stopped)
		goto out;
	if (!cmd) {
		for (ep = h->eps; ep; ep = ep->next)
			if (EPM(ep, pid, ctl, nm, 0) &&
			    (ctl ? hright(ep->ctl, MACH_PORT_TYPE_SEND) :
			           ALIVE(ep, 1))) {
				r = 1;
				break;
			}
		goto out;
	}
	if (!(ep = find_ep(h, pid, ctl, nm, 0)) || (ref && !ALIVE(ep, 0)))
		goto out;
	if ((kr = spkt(ep->ctl, 0, cmd, arg)) == MACH_SEND_TIMED_OUT &&
	    (ref || EQ(cmd, "remote-layout") ||
	     EQ(cmd, "remote-status-layout"))) {
		ep->refresh |= ref;
		req_sp(ep->ctl, h->rcv, &ep->retry);
	}
	r = !kr;
out:
	return pthread_mutex_unlock(&h->lock), r;
}
int
mkd_status_host_has(Host *h, const char *nm)
{
	return nm && nm[0] ? hq(h, 0, 0, nm, NULL, NULL, 0) : 0;
}
int
mkd_status_host_has_pid(Host *h, pid_t p)
{
	return p > 0 ? hq(h, p, 0, NULL, NULL, NULL, 0) : 0;
}
int
mkd_status_host_accepts(Host *h, pid_t p, mach_port_t c)
{
	return p > 0 && c ? hq(h, p, c, NULL, NULL, NULL, 0) : 0;
}
int
mkd_status_host_command(Host *h, const char *nm, const char *c, const char *a)
{
	return nm && nm[0] && c && c[0] ? hq(h, 0, 0, nm, c, a, 0) : -1;
}
int
mkd_status_host_command_pid(Host *h, pid_t p, const char *c, const char *a)
{
	return p > 0 && c && c[0] ? hq(h, p, 0, NULL, c, a, 0) : -1;
}
int
mkd_status_host_retry(Host *h, pid_t pid, mach_port_t ctl, uint64_t id)
{
	char arg[32];
	snprintf(arg, sizeof(arg), "%llu", (unsigned long long)id);
	return hq(h, pid, ctl, NULL, "remote-pixels-retry", arg, 1);
}
static void
relow(Owner *o)
{
	if (--o->refs)
		return;
	REL(o->host);
	REL(o->pixels);
	if (o->cmd)
		Block_release(o->cmd);
	free(o);
}
static mach_port_t
oport(void *ctx)
{
	return ((Owner *)ctx)->rcv;
}
static void *
oinp(void *msg, CFIndex sz, CFAllocatorRef al, void *ctx)
{
	Owner *o = ctx;
	struct received r = { .cmd = NULL };
	mach_port_t sp;
	const char *cmd = NULL, *arg = "";
	(void)al, ++o->refs;
	if (sz >= (CFIndex)offsetof(Mspn, trailer) && is_spn(msg, &sp)) {
		mach_msg_destroy(msg);
		if (!o->stopped && o->retry && sp == o->host) {
			o->retry = 0;
			cmd = "remote-transport-retry";
		}
	} else if (sz >= (CFIndex)sizeof(Mhdr) && !dpkt(msg, &r)) {
		if (!o->stopped && r.pid == o->pid && !r.ctl) {
			cmd = r.cmd;
			arg = r.arg;
		}
		REL(r.ctl);
	}
	if (cmd) {
		o->delivering++;
		o->cmd(cmd, arg);
		o->delivering--;
	}
	relow(o);
	return NULL;
}
static int
oxch(Owner *o, const char *req, const char *exp, const char *nm,
     struct received *r)
{
	r->ctl = 0;
	return !spkt(o->host, o->rcv, req, nm) &&
	                       !rpkt(o->rcv, 250, r, NULL) &&
	                       EQ(r->cmd, exp) && EQ(r->arg, nm) ?
	               1 :
	               (REL(r->ctl), 0);
}
Owner *
mkd_status_owner_bind(mach_port_t off, const char *nm,
                       void (^cmd)(const char *, const char *))
{
	Owner *o;
	struct received r;
	CFRunLoopSourceContext1 ctx = { .version = 1,
	                                .getPort = oport,
	                                .perform = oinp };
	static const char *const extra[2] = { "NSEventTrackingRunLoopMode",
	                                      "NSModalPanelRunLoopMode" };
	size_t i;
	if (!cmd || !MACH_PORT_VALID(off) ||
	    !hright(off, MACH_PORT_TYPE_SEND) || !(o = calloc(1, sizeof(*o))))
		return NULL;
	o->refs = 1;
	if (mach_port_mod_refs(mach_task_self(), off, MACH_PORT_RIGHT_SEND, 1))
		goto fail;
	o->host = off;
	if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	                       &o->rcv) ||
	    !oxch(o, "hello", "ready", nm, &r) || !MACH_PORT_VALID(r.ctl))
		goto fail;
	o->pixels = r.ctl;
	o->pid = r.pid;
	o->cmd = Block_copy(cmd);
	if (!oxch(o, "confirm", "bound", nm, &r) || r.pid != o->pid || r.ctl) {
		REL(r.ctl);
		goto fail;
	}
	ctx.info = o;
	if (!(o->src = CFRunLoopSourceCreate(NULL, 0, (void *)&ctx)))
		goto fail;
	CFRunLoopAddSource(CFRunLoopGetMain(), o->src, kCFRunLoopCommonModes);
	for (i = 0; i < 2; i++) {
		CFStringRef m = CFStringCreateWithCString(
			NULL, extra[i], kCFStringEncodingUTF8);
		if (m) {
			CFRunLoopAddSource(CFRunLoopGetMain(), o->src, m);
			CFRelease(m);
		}
	}
	return o;
fail:
	if (MACH_PORT_VALID(o->rcv))
		mach_port_mod_refs(mach_task_self(), o->rcv,
		                   MACH_PORT_RIGHT_RECEIVE, (-1));
	relow(o);
	return (Owner *)NULL;
}
void
mkd_status_owner_stop(Owner *o)
{
	if (!o || o->stopped)
		return;
	o->stopped = 1;
	spkt(o->host, o->rcv, "goodbye", "");
	CFRunLoopSourceInvalidate(o->src);
	CFRelease(o->src);
	o->src = NULL;
	mach_port_mod_refs(mach_task_self(), o->rcv, MACH_PORT_RIGHT_RECEIVE,
	                   (-1));
	o->rcv = 0;
	relow(o);
}
int
mkd_status_owner_live(Owner *o)
{
	return o && !o->stopped && hright(o->host, MACH_PORT_TYPE_SEND) &&
	       hright(o->pixels, MACH_PORT_TYPE_SEND);
}
int
mkd_status_transport_available(Owner *o, const char *loc, const char *svc)
{
	CFStringRef n;
	CFMessagePortRef p;
	if (mkd_status_owner_live(o))
		return 1;
	if (!(n = CFStringCreateWithCString(NULL, loc, kCFStringEncodingUTF8)))
		return 0;
	p = CFMessagePortCreateRemote(NULL, n);
	CFRelease(n);
	return p ? (CFRelease(p), mkd_status_pixels_available(svc)) : 0;
}
int
mkd_status_owner_receiving(Owner *o)
{
	return o && o->delivering;
}
int
mkd_status_owner_replace(Owner **o, const char *off, const char *nm,
                          void (^cmd)(const char *, const char *))
{
	Owner *nx;
	char *e;
	unsigned long pt;
	errno = 0;
	pt = strtoul(off, &e, 10);
	if (!*off || *e || errno || pt > UINT32_MAX ||
	    !(nx = mkd_status_owner_bind((mach_port_t)pt, nm, cmd)))
		return 0;
	mkd_status_owner_stop(*o);
	*o = nx;
	return 1;
}
kern_return_t
mkd_status_owner_message(Owner *o, const char *c, const char *a)
{
	kern_return_t kr;
	if (!o || o->stopped)
		return MACH_SEND_INVALID_DEST;
	if ((kr = spkt(o->host, o->rcv, c, a)) == MACH_SEND_TIMED_OUT)
		req_sp(o->host, o->rcv, &o->retry);
	return kr;
}
kern_return_t
mkd_status_owner_publish(Owner *o, uint64_t id, IOSurfaceRef cd,
                          IOSurfaceRef *cu, int *pb)
{
	return *pb = 0, !o || o->stopped ? MACH_SEND_INVALID_DEST :
	                                   pub_px(NULL, &o->pixels, o->rcv, id,
	                                          cd, cu, pb);
}
