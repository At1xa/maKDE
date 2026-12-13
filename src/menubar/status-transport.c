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
#define SELF mach_task_self()
#define MQ dispatch_get_main_queue()
#define BTH(p) mak4_process_birth((p), 1)
#define MOD(p, r, d) mach_port_mod_refs(SELF, (p), (r), (d))
#define REL(p) \
        (MACH_PORT_VALID(p) ? (void)mach_port_deallocate(SELF, (p)) : (void)0)
#define RCVO                                                \
        (MACH_RCV_MSG | MACH_RCV_TIMEOUT |                  \
         MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) | \
         MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT))
#define LK(h) pthread_mutex_lock(&(h)->lock)
#define UL(h) pthread_mutex_unlock(&(h)->lock)
#define EQ(a, b) (!strcmp((a), (b)))
#define DS_M(p, q) \
        dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV, (p), 0, (q))

struct packet {
	mach_msg_header_t hdr;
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
struct mak4_status_host {
	mach_port_t rcv, pixels;
	dispatch_source_t src, bsrc;
	dispatch_queue_t bq;
	dispatch_semaphore_t bdone;
	pthread_mutex_t lock;
	struct endpoint *eps;
	void (^conn)(pid_t, const char *);
	void (^msg)(pid_t, const char *, const char *);
	int stopped;
	unsigned refs;
};
struct mak4_status_owner {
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
static uint8_t hlut255[256];
static int hlb;

static int
hright(mach_port_t p, mach_port_type_t w)
{
	mach_port_type_t t;
	return mach_port_type(SELF, p, &t) == KERN_SUCCESS && (t & w);
}

static kern_return_t
smsg(mach_msg_header_t *h)
{
	kern_return_t kr = mach_msg(h, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	                            h->msgh_size, 0, 0, 0, 0);
	if (kr != MACH_MSG_SUCCESS) {
		if (MACH_MSGH_BITS_LOCAL(h->msgh_bits) ==
		    MACH_MSG_TYPE_PORT_SEND)
			REL(h->msgh_local_port);
		h->msgh_local_port = 0, mach_msg_destroy(h);
	}
	return kr;
}

static int
is_send_possible(mach_msg_header_t *h, mach_port_t *port)
{
	mach_send_possible_notification_t *n = (void *)h;
	mach_msg_audit_trailer_t *a;
	if (h->msgh_id != MACH_NOTIFY_SEND_POSSIBLE ||
	    (h->msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    h->msgh_size !=
	            offsetof(mach_send_possible_notification_t, trailer))
		return 0;
	a = (void *)((unsigned char *)h + round_msg(h->msgh_size));
	if (a->msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0 ||
	    a->msgh_trailer_size < sizeof(*a) ||
	    audit_token_to_pid(a->msgh_audit) != 0)
		return 0;
	*port = n->not_port;
	return 1;
}

static int
audit_ok(mach_msg_header_t *h, pid_t *pid, int *pidver)
{
	mach_msg_audit_trailer_t *a =
		(void *)((unsigned char *)h + round_msg(h->msgh_size));
	if (h->msgh_remote_port &&
	    (!MACH_PORT_VALID(h->msgh_remote_port) ||
	     MACH_MSGH_BITS_REMOTE(h->msgh_bits) != MACH_MSG_TYPE_PORT_SEND))
		return 0;
	if (a->msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0 ||
	    a->msgh_trailer_size < sizeof(*a) ||
	    audit_token_to_euid(a->msgh_audit) != geteuid())
		return 0;
	*pid = audit_token_to_pid(a->msgh_audit);
	if (pidver)
		*pidver = audit_token_to_pidversion(a->msgh_audit);
	return 1;
}

size_t
mak4_status_pixels_row(size_t w, size_t h)
{
	size_t r;
	if (!w || !h || w > UINT32_MAX / 4 || h > UINT32_MAX)
		return 0;
	r = IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, w * 4);
	return !r || h > INT64_MAX / r || h > SIZE_MAX / r ? 0 : r;
}

IOSurfaceRef
mak4_status_pixels_create(size_t w, size_t h)
{
	const void *k[6] = {
		kIOSurfaceWidth,           kIOSurfaceHeight,
		kIOSurfaceBytesPerElement, kIOSurfaceBytesPerRow,
		kIOSurfaceAllocSize,       kIOSurfacePixelFormat
	};
	size_t r = mak4_status_pixels_row(w, h), i;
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
	s = IOSurfaceCreate(pr), CFRelease(pr);
	for (i = 0; i < 6; i++)
		CFRelease(num[i]);
	return s;
}

kern_return_t
mak4_status_send_pixels(mach_port_t h, uint64_t id, IOSurfaceRef surf,
                        mach_port_t ctl)
{
	mach_port_t p;
	struct Mak4StatusPixels m;
	kern_return_t kr;
	if (ctl && !MACH_PORT_VALID(ctl))
		return KERN_INVALID_RIGHT;
	if (!MACH_PORT_VALID(p = IOSurfaceCreateMachPort(surf)))
		return KERN_RESOURCE_SHORTAGE;
	m = (struct Mak4StatusPixels){
		.header = { MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
		                           ctl ? MACH_MSG_TYPE_MAKE_SEND : 0) |
		                    MACH_MSGH_BITS_COMPLEX,
		            sizeof(m), h, ctl, 0, MAK4_STATUS_PIXELS },
		.body = { 1 },
		.surface = { p, 0, 0, MACH_MSG_TYPE_COPY_SEND,
		             MACH_MSG_PORT_DESCRIPTOR },
		.identity = id,
	};
	return kr = smsg(&m.header), REL(p), kr;
}

static kern_return_t
pub_px(const char *svc, mach_port_t *h, mach_port_t ctl, uint64_t id,
       IOSurfaceRef cand, IOSurfaceRef *cur, int *pub)
{
	kern_return_t kr;
	*pub = 0;
	if (!cand)
		return KERN_INVALID_ARGUMENT;
	if (!svc) {
		if (!hright(*h, MACH_PORT_TYPE_SEND))
			return MACH_SEND_INVALID_DEST;
		if (ctl && !hright(ctl, MACH_PORT_TYPE_RECEIVE))
			return KERN_INVALID_RIGHT;
	}
	if (cand == *cur)
		return KERN_SUCCESS;
	if (svc && !MACH_PORT_VALID(*h) &&
	    (kr = bootstrap_look_up(bootstrap_port, svc, h)))
		return kr;
	if (!(kr = mak4_status_send_pixels(*h, id, cand, ctl))) {
		CFRetain(cand);
		if (*cur)
			CFRelease(*cur);
		*cur = cand, *pub = 1;
	} else if (svc && kr != MACH_SEND_TIMED_OUT) {
		REL(*h), *h = 0;
	}
	return kr;
}

kern_return_t
mak4_status_publish_pixels_to(mach_port_t h, mach_port_t c, uint64_t id,
                              IOSurfaceRef cd, IOSurfaceRef *cu, int *pb)
{
	return pub_px(NULL, &h, c, id, cd, cu, pb);
}

kern_return_t
mak4_status_publish_pixels(const char *s, mach_port_t *h, uint64_t id,
                           IOSurfaceRef cd, IOSurfaceRef *cu, int *pb)
{
	return pub_px(s, h, 0, id, cd, cu, pb);
}

kern_return_t
mak4_status_receive_pixels(mach_port_t pt, mach_msg_timeout_t to, pid_t *ow,
                           uint64_t *id, IOSurfaceRef *sf, mach_port_t *ctl)
{
	union {
		mach_msg_header_t hdr;
		unsigned char
			b[sizeof(struct Mak4StatusPixels) + MAX_TRAILER_SIZE];
	} m;
	struct Mak4StatusPixels *f = (void *)&m;
	kern_return_t kr;
	pid_t pid;
	*sf = NULL, *ow = 0, *id = 0;
	if (ctl)
		*ctl = 0;
	if ((kr = mach_msg(&m.hdr, RCVO, 0, sizeof(m), pt, to, 0)))
		return kr;
	kr = KERN_INVALID_ARGUMENT;
	if (m.hdr.msgh_id == MAK4_STATUS_PIXELS &&
	    m.hdr.msgh_size == sizeof(*f) &&
	    (m.hdr.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    f->body.msgh_descriptor_count == 1 &&
	    f->surface.type == MACH_MSG_PORT_DESCRIPTOR &&
	    f->surface.disposition == MACH_MSG_TYPE_PORT_SEND &&
	    audit_ok(&m.hdr, &pid, NULL) &&
	    (*sf = IOSurfaceLookupFromMachPort(f->surface.name))) {
		if (IOSurfaceGetPixelFormat(*sf) == BGRA) {
			*ow = pid, *id = f->identity, kr = KERN_SUCCESS;
			if (ctl)
				*ctl = m.hdr.msgh_remote_port,
				m.hdr.msgh_remote_port = 0;
		} else {
			CFRelease(*sf), *sf = NULL;
		}
	}
	return mach_msg_destroy(&m.hdr), kr;
}

int
mak4_status_pixels_available(const char *svc)
{
	mach_port_t p = 0;
	kern_return_t kr = bootstrap_look_up(bootstrap_port, svc, &p);
	return !kr ? (REL(p), 1) : 0;
}

kern_return_t
mak4_status_pixels_listen(const char *nm, mach_port_t *pt)
{
	name_t svc;
	kern_return_t kr;
	*pt = 0;
	if (!nm || strlen(nm) >= sizeof(svc))
		return KERN_INVALID_ARGUMENT;
	memcpy(svc, nm, strlen(nm) + 1);
	if ((kr = mach_port_allocate(SELF, MACH_PORT_RIGHT_RECEIVE, pt)))
		return kr;
	kr = mach_port_insert_right(SELF, *pt, *pt, MACH_MSG_TYPE_MAKE_SEND);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (!kr)
		kr = bootstrap_register(bootstrap_port, svc, *pt);
#pragma clang diagnostic pop
	if (kr)
		mak4_status_pixels_close(*pt), *pt = 0;
	return kr;
}

kern_return_t
mak4_status_pixels_close(mach_port_t p)
{
	kern_return_t kr = MOD(p, MACH_PORT_RIGHT_RECEIVE, -1);
	return kr ? kr : mach_port_deallocate(SELF, p);
}

void
mak4_status_pixels_highlight(unsigned char *px, size_t st, size_t w, size_t h)
{
	int c;
	size_t y;
	if (!hlb) {
		double e = 1 / (2 * fmax(.25, .7 * 255 / 255.) + .5);
		for (c = 0; c < 256; c++)
			hlut255[c] = (uint8_t)lround(
				fmin(1, pow(c / 255., e)) * 255);
		hlb = 1;
	}
	for (y = 0; y < h; y++) {
		unsigned char *p = px + y * st, *end = p + w * 4;
		for (; p < end; p += 4) {
			unsigned a = p[3];
			if (a <= 91)
				continue;
			if (a == 255) {
				p[0] = hlut255[p[0]];
				p[1] = hlut255[p[1]];
				p[2] = hlut255[p[2]];
			} else {
				double e = 1 / (2 * (.7 * a / 255.) + .5);
				p[0] = (uint8_t)lround(
					fmin(1, pow(p[0] / 255., e)) * 255);
				p[1] = (uint8_t)lround(
					fmin(1, pow(p[1] / 255., e)) * 255);
				p[2] = (uint8_t)lround(
					fmin(1, pow(p[2] / 255., e)) * 255);
			}
		}
	}
}

void
mak4_status_retry_cancel(struct mak4_status_retry *r)
{
	++r->generation, r->pending = 0;
}

void
mak4_status_retry_schedule(struct mak4_status_retry *r, void (*ch)(void))
{
	unsigned long g = r->generation;
	if (r->pending)
		return;
	r->pending = 1;
	dispatch_async(MQ, ^{
	  if (g == r->generation)
		  r->pending = 0, ch();
	});
}

static void
drop_ep(struct endpoint **cur)
{
	struct endpoint *ep = *cur;
	*cur = ep->next, REL(ep->ctl), free(ep->name), free(ep);
}

static void
drop_m(struct mak4_status_host *h, pid_t pid, mach_port_t ctl,
       struct endpoint *keep)
{
	struct endpoint **c = &h->eps, *ep;
	while ((ep = *c))
		if (ep != keep && (!pid || ep->pid == pid) &&
		    (!ctl || ep->ctl == ctl))
			drop_ep(c);
		else
			c = &ep->next;
}

static struct endpoint *
find_ep(struct mak4_status_host *h, pid_t pid, mach_port_t ctl, const char *nm,
        int pd)
{
	struct endpoint *ep;
	for (ep = h->eps; ep; ep = ep->next)
		if ((pd < 0 || ep->pending == pd) &&
		    (!pid || ep->pid == pid) && (!ctl || ep->ctl == ctl) &&
		    (!nm || EQ(ep->name, nm)))
			return ep;
	return NULL;
}

static kern_return_t
spkt(mach_port_t dst, mach_port_t rcv, const char *c, const char *a)
{
	struct packet p;
	size_t al = strlen(c) + 1, bl = strlen(a) + 1;
	size_t used, total;
	if (al > PKT_CAP || bl > PKT_CAP - al)
		return KERN_INVALID_ARGUMENT;
	used = sizeof(p.hdr) + sizeof(p.len) + al + bl;
	total = round_msg(used);
	p.len = (uint32_t)(al + bl);
	memcpy(p.bytes, c, al), memcpy(p.bytes + al, a, bl);
	if (total > used)
		memset(p.bytes + al + bl, 0, total - used);
	p.hdr = (mach_msg_header_t){
		MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
		               rcv ? MACH_MSG_TYPE_MAKE_SEND : 0),
		(mach_msg_size_t)total,
		dst,
		rcv,
		0,
		CTL_ID
	};
	return smsg(&p.hdr);
}

static kern_return_t
dpkt(mach_msg_header_t *hdr, struct received *r)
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
		r->cmd = p->bytes, r->arg = sep + 1;
		r->ctl = hdr->msgh_remote_port, hdr->msgh_remote_port = 0;
		kr = KERN_SUCCESS;
	}
	return mach_msg_destroy(hdr), kr;
}

static kern_return_t
rpkt(mach_port_t pt, mach_msg_timeout_t to, struct received *r,
     mach_port_t *sp)
{
	kern_return_t kr;
	memset(&r->m.pkt.hdr, 0, sizeof(r->m.pkt.hdr) + sizeof(r->m.pkt.len));
	r->cmd = NULL, r->arg = NULL, r->pid = 0, r->pidver = 0, r->ctl = 0;
	if (sp)
		*sp = MACH_PORT_NULL;
	kr = mach_msg(&r->m.pkt.hdr, RCVO, 0, sizeof(r->m), pt, to, 0);
	if (kr)
		return kr;
	if (sp && is_send_possible(&r->m.pkt.hdr, sp))
		return mach_msg_destroy(&r->m.pkt.hdr), KERN_SUCCESS;
	return dpkt(&r->m.pkt.hdr, r);
}

static void
relh(struct mak4_status_host *h)
{
	unsigned l;
	LK(h), l = --h->refs, UL(h);
	if (l)
		return;
	Block_release(h->conn), Block_release(h->msg);
	pthread_mutex_destroy(&h->lock), free(h);
}

static void
retry_ep(struct mak4_status_host *h, struct endpoint *ep)
{
	mach_port_t prev = MACH_PORT_NULL;
	if (h->stopped || ep->retry || !MACH_PORT_VALID(h->rcv) ||
	    !MACH_PORT_VALID(ep->ctl))
		return;
	ep->retry = 1;
	if (mach_port_request_notification(
		    SELF, ep->ctl, MACH_NOTIFY_SEND_POSSIBLE, 1, h->rcv,
		    MACH_MSG_TYPE_MAKE_SEND_ONCE, &prev) != KERN_SUCCESS)
		ep->retry = 0;
	REL(prev);
}

static void
handle_sp(struct mak4_status_host *h, mach_port_t sp, int async)
{
	struct endpoint *cur;
	char *nm = NULL;
	pid_t pid = 0;
	kern_return_t kr;
	int call = 0;
	LK(h);
	cur = h->stopped ? NULL : find_ep(h, 0, sp, NULL, 0);
	if (cur && cur->retry) {
		cur->retry = 0;
		if (hright(cur->ctl, MACH_PORT_TYPE_SEND) &&
		    cur->birth == BTH(cur->pid)) {
			if (cur->refresh) {
				kr = spkt(cur->ctl, 0,
				          "remote-pixels-retry-all", "");
				if (!kr)
					cur->refresh = 0;
				else {
					if (kr == MACH_SEND_TIMED_OUT)
						retry_ep(h, cur);
					goto out;
				}
			}
			if ((nm = strdup(cur->name))) {
				pid = cur->pid, call = 1;
				if (async)
					++h->refs;
			}
		}
	}
out:
	UL(h);
	if (!call)
		return;
	if (async)
		dispatch_async(MQ, ^{
		  if (!h->stopped)
			  h->msg(pid, "retry", nm);
		  free(nm), relh(h);
		});
	else
		h->msg(pid, "retry", nm), free(nm);
}

static void
enroll(struct mak4_status_host *h, struct received *r, int async)
{
	struct endpoint *ep, **c, *old;
	char *end, *nm = NULL;
	const char *sfx;
	pid_t cp = 0;
	unsigned pd = 0;
	if (!MACH_PORT_VALID(r->ctl))
		return;
	LK(h);
	if (h->stopped)
		goto ul;
	if (EQ(r->cmd, "goodbye")) {
		drop_m(h, r->pid, r->ctl, NULL);
		goto ul;
	}
	if (EQ(r->cmd, "confirm")) {
		ep = find_ep(h, r->pid, r->ctl, r->arg, 1);
		if (!ep || ep->pidver != r->pidver ||
		    spkt(r->ctl, 0, "bound", r->arg))
			goto ul;
		drop_m(h, r->pid, 0, ep), ep->pending = 0, cp = ep->pid;
		if ((nm = strdup(ep->name)) && async)
			++h->refs;
		UL(h);
		if (!nm)
			return;
		if (async)
			dispatch_async(MQ, ^{
			  if (!h->stopped)
				  h->conn(cp, nm);
			  free(nm), relh(h);
			});
		else
			h->conn(cp, nm), free(nm);
		return;
	}
	if (!EQ(r->cmd, "hello") || !(sfx = strrchr(r->arg, '.')) || !sfx[1] ||
	    strtol(sfx + 1, &end, 10) != r->pid || *end)
		goto ul;
	for (c = &h->eps; (old = *c);)
		if (old->birth == BTH(old->pid) &&
		    hright(old->ctl, MACH_PORT_TYPE_SEND) &&
		    !(old->pending && old->pid == r->pid))
			pd += old->pending, c = &old->next;
		else
			drop_ep(c);
	if (pd >= 64 || !(ep = calloc(1, sizeof(*ep))))
		goto ul;
	ep->name = strdup(r->arg), ep->pidver = r->pidver,
	ep->birth = BTH(r->pid);
	if (!ep->name || !ep->birth ||
	    spkt(r->ctl, h->pixels, "ready", r->arg)) {
		free(ep->name), free(ep);
		goto ul;
	}
	ep->ctl = r->ctl, r->ctl = 0, ep->pid = r->pid, ep->pending = 1;
	ep->next = h->eps, h->eps = ep;
ul:
	UL(h);
}

static void
drainh(struct mak4_status_host *h, int async)
{
	struct received r;
	struct endpoint *ep;
	kern_return_t kr;
	unsigned i;
	int st, ok;
	char *cm, *ag;
	pid_t pid;
	for (i = 0; i < 32; i++) {
		mach_port_t sp = MACH_PORT_NULL;
		LK(h), st = h->stopped, UL(h);
		if (st ||
		    (kr = rpkt(h->rcv, 0, &r, &sp)) == MACH_RCV_TIMED_OUT)
			break;
		if (kr)
			continue;
		if (sp != MACH_PORT_NULL) {
			handle_sp(h, sp, async);
			continue;
		}
		if (EQ(r.cmd, "status") || EQ(r.cmd, "tray")) {
			cm = ag = NULL, pid = r.pid;
			LK(h);
			ep = h->stopped ? NULL :
			                  find_ep(h, pid, r.ctl, NULL, 0);
			ok = ep && ep->pidver == r.pidver;
			if (ok && async) {
				cm = strdup(r.cmd), ag = strdup(r.arg);
				if (cm && ag)
					++h->refs;
				else
					free(cm), free(ag), cm = ag = NULL;
			}
			UL(h);
			if (async && cm)
				dispatch_async(MQ, ^{
				  if (!h->stopped)
					  h->msg(pid, cm, ag);
				  free(cm), free(ag), relh(h);
				});
			else if (!async && ok)
				h->msg(pid, r.cmd, r.arg);
		} else {
			enroll(h, &r, async);
		}
		REL(r.ctl);
	}
}

static void
finboot(struct mak4_status_host *h)
{
	if (!h->bsrc)
		return;
	dispatch_source_cancel(h->bsrc);
	dispatch_semaphore_wait(h->bdone, DISPATCH_TIME_FOREVER);
	dispatch_release(h->bsrc), dispatch_release(h->bq);
	dispatch_release(h->bdone);
	h->bsrc = NULL, h->bq = NULL, h->bdone = NULL;
}

struct mak4_status_host *
mak4_status_host_start(const char *svc, mach_port_t px,
                       void (^conn)(pid_t, const char *),
                       void (^msg)(pid_t, const char *, const char *))
{
	struct mak4_status_host *h;
	if (!conn || !msg || !MACH_PORT_VALID(px) ||
	    !(h = calloc(1, sizeof(*h))))
		return NULL;
	h->refs = 2;
	if (pthread_mutex_init(&h->lock, NULL))
		return free(h), (struct mak4_status_host *)NULL;
	h->bq = dispatch_queue_create(
		"org.mak4.status-host",
		dispatch_queue_attr_make_with_qos_class(
			DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
	h->bdone = dispatch_semaphore_create(0);
	if (!h->bq || !h->bdone || mak4_status_pixels_listen(svc, &h->rcv))
		goto fail;
	if (!(h->bsrc = DS_M(h->rcv, h->bq))) {
		mak4_status_pixels_close(h->rcv);
		goto fail;
	}
	h->pixels = px, h->conn = Block_copy(conn), h->msg = Block_copy(msg);
	dispatch_source_set_event_handler(h->bsrc, ^{
	  drainh(h, 1);
	});
	dispatch_source_set_cancel_handler(h->bsrc, ^{
	  dispatch_semaphore_signal(h->bdone);
	});
	dispatch_resume(h->bsrc);
	dispatch_async(MQ, ^{
	  finboot(h);
	  if (!h->stopped && (h->src = DS_M(h->rcv, MQ))) {
		  dispatch_source_set_event_handler(h->src, ^{
		    drainh(h, 0);
		  });
		  dispatch_source_set_cancel_handler(h->src, ^{
		    mak4_status_pixels_close(h->rcv);
		    dispatch_release(h->src), h->src = NULL, relh(h);
		  });
		  dispatch_resume(h->src), drainh(h, 0);
	  }
	  relh(h);
	});
	return h;
fail:
	if (h->bq)
		dispatch_release(h->bq);
	if (h->bdone)
		dispatch_release(h->bdone);
	return pthread_mutex_destroy(&h->lock), free(h),
	       (struct mak4_status_host *)NULL;
}

void
mak4_status_host_stop(struct mak4_status_host *h)
{
	if (!h)
		return;
	LK(h);
	if (h->stopped) {
		UL(h);
		return;
	}
	h->stopped = 1, drop_m(h, 0, 0, NULL), UL(h);
	if (h->bsrc)
		finboot(h), mak4_status_pixels_close(h->rcv), relh(h);
	else if (h->src)
		dispatch_source_cancel(h->src);
}

void
mak4_status_host_forget(struct mak4_status_host *h, pid_t pid)
{
	if (h)
		LK(h), drop_m(h, pid, 0, NULL), UL(h);
}

static int
hq(struct mak4_status_host *h, pid_t pid, mach_port_t ctl, const char *nm,
   const char *cmd, const char *arg)
{
	struct endpoint *ep;
	kern_return_t kr;
	int r = cmd ? -1 : 0;
	if (!h)
		return r;
	LK(h);
	if (h->stopped)
		goto out;
	if (!cmd) {
		for (ep = h->eps; ep; ep = ep->next)
			if (!ep->pending && (!pid || ep->pid == pid) &&
			    (!ctl || ep->ctl == ctl) &&
			    (!nm || EQ(ep->name, nm)) &&
			    ep->birth == BTH(ep->pid) &&
			    (ctl || hright(ep->ctl, MACH_PORT_TYPE_SEND))) {
				r = 1;
				break;
			}
		goto out;
	}
	if (!(ep = find_ep(h, pid, 0, nm, 0)))
		goto out;
	if ((kr = spkt(ep->ctl, 0, cmd, arg)) == MACH_SEND_TIMED_OUT &&
	    (EQ(cmd, "remote-layout") || EQ(cmd, "remote-status-layout")))
		retry_ep(h, ep);
	r = !kr;
out:
	return UL(h), r;
}

int
mak4_status_host_has(struct mak4_status_host *h, const char *nm)
{
	return nm && nm[0] ? hq(h, 0, 0, nm, NULL, NULL) : 0;
}

int
mak4_status_host_has_pid(struct mak4_status_host *h, pid_t p)
{
	return p > 0 ? hq(h, p, 0, NULL, NULL, NULL) : 0;
}

int
mak4_status_host_accepts(struct mak4_status_host *h, pid_t p, mach_port_t c)
{
	return p > 0 && c != MACH_PORT_NULL ? hq(h, p, c, NULL, NULL, NULL) :
	                                      0;
}

int
mak4_status_host_command(struct mak4_status_host *h, const char *nm,
                         const char *c, const char *a)
{
	return nm && nm[0] && c && c[0] ? hq(h, 0, 0, nm, c, a) : -1;
}

int
mak4_status_host_command_pid(struct mak4_status_host *h, pid_t p,
                             const char *c, const char *a)
{
	return p > 0 && c && c[0] ? hq(h, p, 0, NULL, c, a) : -1;
}

int
mak4_status_host_retry(struct mak4_status_host *h, pid_t pid, mach_port_t ctl,
                       uint64_t id)
{
	char arg[32];
	struct endpoint *ep;
	kern_return_t kr = KERN_FAILURE;
	if (!h)
		return 0;
	LK(h);
	if (!h->stopped && (ep = find_ep(h, pid, ctl, NULL, 0)) &&
	    ep->birth == BTH(pid)) {
		snprintf(arg, sizeof(arg), "%llu", (unsigned long long)id);
		if ((kr = spkt(ctl, 0, "remote-pixels-retry", arg)) ==
		    MACH_SEND_TIMED_OUT)
			ep->refresh = 1, retry_ep(h, ep);
	}
	return UL(h), !kr;
}

static void
relow(struct mak4_status_owner *o)
{
	if (--o->refs)
		return;
	REL(o->host), REL(o->pixels);
	if (o->cmd)
		Block_release(o->cmd);
	free(o);
}

static mach_port_t
oport(void *ctx)
{
	return ((struct mak4_status_owner *)ctx)->rcv;
}

static void *
oinp(void *msg, CFIndex sz, CFAllocatorRef al, void *ctx)
{
	struct mak4_status_owner *o = ctx;
	struct received r;
	mach_port_t sp;
	(void)al, ++o->refs;
	r.cmd = NULL, r.arg = NULL, r.pid = 0, r.pidver = 0, r.ctl = 0;
	if (sz >= (CFIndex)offsetof(mach_send_possible_notification_t,
	                            trailer) &&
	    is_send_possible(msg, &sp)) {
		mach_msg_destroy(msg);
		if (!o->stopped && o->retry && sp == o->host) {
			o->retry = 0;
			o->delivering++, o->cmd("remote-transport-retry", ""),
				o->delivering--;
		}
	} else if (sz >= (CFIndex)sizeof(mach_msg_header_t) &&
	           !dpkt(msg, &r)) {
		if (!o->stopped && r.pid == o->pid && !r.ctl)
			o->delivering++, o->cmd(r.cmd, r.arg), o->delivering--;
		REL(r.ctl);
	}
	return relow(o), NULL;
}

struct mak4_status_owner *
mak4_status_owner_bind(mach_port_t off, const char *nm,
                       void (^cmd)(const char *, const char *))
{
	struct mak4_status_owner *o;
	struct received r;
	kern_return_t kr;
	CFRunLoopSourceContext1 ctx = { .version = 1,
	                                .getPort = oport,
	                                .perform = oinp };
	CFStringRef ms[3];
	size_t i;
	if (!cmd || !MACH_PORT_VALID(off) ||
	    !hright(off, MACH_PORT_TYPE_SEND) || !(o = calloc(1, sizeof(*o))))
		return NULL;
	o->refs = 1;
	if (MOD(off, MACH_PORT_RIGHT_SEND, 1))
		goto fail;
	o->host = off;
	if (mach_port_allocate(SELF, MACH_PORT_RIGHT_RECEIVE, &o->rcv) ||
	    spkt(off, o->rcv, "hello", nm) || rpkt(o->rcv, 250, &r, NULL))
		goto fail;
	if (!EQ(r.cmd, "ready") || !EQ(r.arg, nm) || !MACH_PORT_VALID(r.ctl)) {
		REL(r.ctl);
		goto fail;
	}
	o->pixels = r.ctl, o->pid = r.pid, o->cmd = Block_copy(cmd);
	kr = spkt(off, o->rcv, "confirm", nm);
	if (!kr && !(kr = rpkt(o->rcv, 250, &r, NULL)) &&
	    (r.pid != o->pid || r.ctl || !EQ(r.cmd, "bound") ||
	     !EQ(r.arg, nm)))
		REL(r.ctl), kr = KERN_INVALID_ARGUMENT;
	ctx.info = o;
	if (kr || !(o->src = CFRunLoopSourceCreate(NULL, 0, (void *)&ctx)))
		goto fail;
	ms[0] = kCFRunLoopCommonModes,
	ms[1] = CFSTR("NSEventTrackingRunLoopMode");
	ms[2] = CFSTR("NSModalPanelRunLoopMode");
	for (i = 0; i < 3; i++)
		CFRunLoopAddSource(CFRunLoopGetMain(), o->src, ms[i]);
	return o;
fail:
	if (MACH_PORT_VALID(o->rcv))
		MOD(o->rcv, MACH_PORT_RIGHT_RECEIVE, -1);
	return relow(o), (struct mak4_status_owner *)NULL;
}

void
mak4_status_owner_stop(struct mak4_status_owner *o)
{
	if (!o || o->stopped)
		return;
	o->stopped = 1, spkt(o->host, o->rcv, "goodbye", "");
	CFRunLoopSourceInvalidate(o->src), CFRelease(o->src), o->src = NULL;
	MOD(o->rcv, MACH_PORT_RIGHT_RECEIVE, -1), o->rcv = 0, relow(o);
}

int
mak4_status_owner_live(struct mak4_status_owner *o)
{
	return o && !o->stopped && hright(o->host, MACH_PORT_TYPE_SEND) &&
	       hright(o->pixels, MACH_PORT_TYPE_SEND);
}

int
mak4_status_transport_available(struct mak4_status_owner *o, const char *loc,
                                const char *svc)
{
	CFStringRef n;
	CFMessagePortRef p;
	if (mak4_status_owner_live(o))
		return 1;
	if (!(n = CFStringCreateWithCString(NULL, loc, kCFStringEncodingUTF8)))
		return 0;
	p = CFMessagePortCreateRemote(NULL, n), CFRelease(n);
	return p ? (CFRelease(p), mak4_status_pixels_available(svc)) : 0;
}

int
mak4_status_owner_receiving(struct mak4_status_owner *o)
{
	return o && o->delivering;
}

int
mak4_status_owner_replace(struct mak4_status_owner **o, const char *off,
                          const char *nm,
                          void (^cmd)(const char *, const char *))
{
	struct mak4_status_owner *nx;
	char *e;
	unsigned long pt;
	errno = 0, pt = strtoul(off, &e, 10);
	if (!*off || *e || errno || pt > UINT32_MAX ||
	    !(nx = mak4_status_owner_bind((mach_port_t)pt, nm, cmd)))
		return 0;
	return mak4_status_owner_stop(*o), *o = nx, 1;
}

kern_return_t
mak4_status_owner_message(struct mak4_status_owner *o, const char *c,
                          const char *a)
{
	kern_return_t kr;
	if (!o || o->stopped)
		return MACH_SEND_INVALID_DEST;
	kr = spkt(o->host, o->rcv, c, a);
	if (kr == MACH_SEND_TIMED_OUT && !o->retry) {
		mach_port_t prev = MACH_PORT_NULL;
		o->retry = 1;
		if (mach_port_request_notification(
			    SELF, o->host, MACH_NOTIFY_SEND_POSSIBLE, 1,
			    o->rcv, MACH_MSG_TYPE_MAKE_SEND_ONCE,
			    &prev) != KERN_SUCCESS)
			o->retry = 0;
		REL(prev);
	}
	return kr;
}

kern_return_t
mak4_status_owner_publish(struct mak4_status_owner *o, uint64_t id,
                          IOSurfaceRef cd, IOSurfaceRef *cu, int *pb)
{
	return *pb = 0, !o || o->stopped ? MACH_SEND_INVALID_DEST :
	                                   pub_px(NULL, &o->pixels, o->rcv, id,
	                                          cd, cu, pb);
}
