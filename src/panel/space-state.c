#include <Block.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <notify.h>
#include <objc/message.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../objc.h"
#include "../menubar/skylight-build.h"
#include "../menubar/spaces.h"
#include "docking.h"
#include "reveal-events.h"
#include "space-fronts.h"
#include "space-reveal.h"
#include "space-state.h"
#include "window-query.h"

typedef struct mak4_space_entry E;
typedef struct mak4_space_state S;
typedef struct mak4_docking D;
typedef struct mak4_reveal_events R;
struct mak4_space_entry {
	E *next;
	char *key;
	pid_t front, owner;
	uint64_t rev_sp;
	double rev;
	int rev_ok, docked;
};
struct mak4_reveal_events {
	CFRunLoopSourceRef src;
	mach_port_t port;
	int tok, stop;
	unsigned refs;
	void (^cb)(void);
};
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RETV(c) \
        if (c)  \
        return
#define RET(c, v) \
        if (c)    \
        return (v)
#define REP(i, n) for ((i) = 0; (i) < (n); (i)++)
#define FOR(h) for (e = (h); e; e = e->next)
#define WOPT (kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements)

static E *
ef(E *e, const char *k)
{
	for (; e && strcmp(e->key, k); e = e->next)
		;
	return e;
}

static E *
eg(E **lk, const char *k)
{
	E *e;
	for (; *lk && strcmp((*lk)->key, k) < 0; lk = &(*lk)->next)
		;
	RET(*lk && !strcmp((*lk)->key, k), *lk);
	IF(!(e = calloc(1, sizeof(*e))) || !(e->key = strdup(k)), abort());
	e->next = *lk;
	return *lk = e;
}

static void
eprune(E **lk, CFSetRef ks)
{
	E *e;
	CFStringRef s;
	int k;
	while ((e = *lk)) {
		IF(!(s = CFStringCreateWithCString(0, e->key,
		                                   kCFStringEncodingUTF8)),
		   abort());
		k = CFSetContainsValue(ks, s);
		CFRelease(s);
		k ? (void)(lk = &e->next) :
		    (*lk = e->next, free(e->key), free(e));
	}
}

static void
eclr(E **h)
{
	E *e, *nx;
	for (e = *h; e; e = nx) {
		nx = e->next;
		free(e->key);
		free(e);
	}
	*h = 0;
}

double
mak4_space_reveal_read(uint64_t sp)
{
	static double (*fn)(uint64_t);
	static int in;
	double v;
	RET(!sp, -1);
	IF(!in, (in = 1, fn = mak4_skylight_sym("SLSGetSpaceMenuBarReveal")));
	return fn && (v = fn(sp)) >= 0 && v <= 1 ? v : -1;
}

double
mak4_space_reveal_default(S *s, const char *k, uint64_t sp, int ref,
                          double def)
{
	E *e = eg(&s->entries, k);
	double v;
	IF(e->rev_sp != sp, (e->rev_sp = sp, e->rev = def, e->rev_ok = 0));
	IF(!e->rev_ok, e->rev = def);
	if (ref || !e->rev_ok) {
		if ((v = mak4_space_reveal_read(sp)) >= 0) {
			e->rev = v;
			e->rev_ok = 1;
		} else {
			e->rev = def;
			e->rev_ok = 0;
		}
	}
	return e->rev;
}

void
mak4_space_reveals_invalidate(S *s)
{
	E *e;
	FOR(s->entries) e->rev_ok = 0;
}

void
mak4_space_reveals_reset(S *s)
{
	E *e;
	FOR(s->entries) e->rev = e->rev_ok = 0;
}

pid_t
mak4_space_owner(const S *s, const char *k)
{
	E *e = ef(s->entries, k);
	return e ? e->owner : 0;
}

pid_t
mak4_space_front(const S *s, const char *k)
{
	E *e = ef(s->entries, k);
	return e ? e->front : 0;
}

void
mak4_space_set_front(S *s, const char *k, pid_t p)
{
	eg(&s->entries, k)->front = p;
}

pid_t
mak4_space_select_owner(S *s, const char *k, pid_t f)
{
	E *e = eg(&s->entries, k);
	return e->owner = e->front > 0 ? e->front : f;
}

void
mak4_space_forget_pid(S *s, pid_t p)
{
	E *e;
	FOR(s->entries)
	e->front = e->front == p ? 0 : e->front,
	e->owner = e->owner == p ? 0 : e->owner;
}

void
mak4_space_clear(S *s)
{
	eclr(&s->entries);
}

int
mak4_docking_saved(const D *s, const char *k)
{
	E *e = ef(s->entries, k);
	return e ? e->docked : 0;
}

int
mak4_docking_current(const D *s, const char *k)
{
	return s && k && s->desktop && !strcmp(s->desktop, k);
}

int
mak4_docking_touch(D *s, int t)
{
	return mak4_docking_set(s, s ? s->desktop : 0, t);
}

void
mak4_docking_clear(D *s)
{
	eclr(&s->entries);
	free(s->desktop);
	memset(s, 0, sizeof(*s));
}

void
mak4_space_retain(S *s, D *d, CFSetRef ks)
{
	CFStringRef dk;
	RETV(!ks || !CFSetGetCount(ks));
	eprune(&s->entries, ks);
	eprune(&d->entries, ks);
	RETV(!d->desktop);
	IF(!(dk = CFStringCreateWithCString(0, d->desktop,
	                                    kCFStringEncodingUTF8)),
	   abort());
	IF(!CFSetContainsValue(ks, dk),
	   (free(d->desktop), d->desktop = 0, d->docked = 0));
	CFRelease(dk);
}

int
mak4_space_merge_fronts(S *dst, const S *src)
{
	E *e, *d;
	int ch = 0;
	FOR(src->entries)
	IF(e->front > 0 && (!(d = ef(dst->entries, e->key)) || !d->front),
	   (eg(&dst->entries, e->key)->front = e->front, ch = 1));
	return ch;
}

int
mak4_docking_adopt(D *s, const char *k)
{
	char *cp;
	RET(!s || !k || mak4_docking_current(s, k), 0);
	IF(!(cp = strdup(k)), abort());
	free(s->desktop);
	s->desktop = cp;
	s->docked = mak4_docking_saved(s, k);
	return 1;
}

int
mak4_docking_set(D *s, const char *k, int t)
{
	E *e;
	int nx = !!t, cur = mak4_docking_current(s, k);
	RET(!s || !k || !*k || (!(e = ef(s->entries, k)) && !nx), 0);
	e = e ? e : eg(&s->entries, k);
	RET(e->docked == nx, cur ? (s->docked = nx, 0) : 0);
	return e->docked = nx, s->docked = cur ? nx : s->docked, 1;
}

static double
wn(CFDictionaryRef w, CFStringRef k)
{
	CFNumberRef v = CFDictionaryGetValue(w, k);
	double n = 0;
	return v ? (CFNumberGetValue(v, kCFNumberDoubleType, &n), n) : 0;
}
static int
is_reg_app(pid_t p)
{
	id app;
	if (p <= 0 || p == getpid())
		return 0;
	app = MSG1(id, CLS("NSRunningApplication"),
	           "runningApplicationWithProcessIdentifier:", pid_t, p);
	return app && !ML(app, "activationPolicy");
}
static pid_t
topo_space_pid(id topo, uint64_t sp)
{
	unsigned long i, j, nd, ns;
	id d, sps, s, ws;
	uint64_t a, b, c;
	pid_t p;
	if (!topo || !sp)
		return 0;
	nd = mak4_count(topo);
	for (i = 0; i < nd; i++) {
		d = mak4_at(topo, i);
		if (!mak4_kind(d, "NSDictionary"))
			continue;
		sps = mak4_get(d, "Spaces");
		ns = mak4_count(sps);
		for (j = 0; j < ns; j++) {
			s = mak4_at(sps, j);
			if (!mak4_kind(s, "NSDictionary"))
				continue;
			a = mak4_u64v(mak4_get(s, "ManagedSpaceID"));
			b = mak4_u64v(mak4_get(s, "id64"));
			ws = mak4_get(s, "WallSpace");
			c = mak4_kind(ws, "NSDictionary") ?
			            mak4_u64v(mak4_get(ws, "id64")) :
			            0;
			if (a != sp && b != sp && c != sp)
				continue;
			p = (pid_t)mak4_int(mak4_get(s, "pid"));
			return is_reg_app(p) ? p : 0;
		}
	}
	return 0;
}
pid_t
mak4_space_window_owner(id topo, const struct mak4_space_target *tg,
                        pid_t cand, int *cand_on)
{
	CFArrayRef ids, ws;
	CFIndex i, n;
	pid_t top = 0, p;
	int hit = 0;
	if (cand_on)
		*cand_on = 0;
	if (!tg || !tg->space)
		return 0;
	if (tg->fullscreen) {
		p = topo_space_pid(topo ? topo :
		                          mak4_native_managed_displays(),
		                   tg->space);
		if (p > 0) {
			if (cand_on)
				*cand_on = p == cand;
			return p;
		}
	}
	ids = mak4_space_window_ids(tg->fullscreen && tg->parent ? tg->parent :
	                                                           tg->space);
	ws = ids ? mak4_window_descriptions(ids) : 0;
	n = ws ? CFArrayGetCount(ws) : 0;
	for (i = 0; i < n; i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(ws, i);
		if (wn(w, kCGWindowLayer) != 0 || wn(w, kCGWindowAlpha) <= 0)
			continue;
		p = (pid_t)wn(w, kCGWindowOwnerPID);
		if (!is_reg_app(p))
			continue;
		if (!top)
			top = p;
		if (cand > 0 && p == cand)
			hit = 1;
		if (top && (!cand || hit))
			break;
	}
	IF(ws, CFRelease(ws));
	IF(ids, CFRelease(ids));
	if (cand_on)
		*cand_on = hit;
	return top;
}
struct pending_front {
	uint64_t space, parent;
	char key[48];
};

static int
regular_owner(CFMutableDictionaryRef owners, pid_t pid)
{
	const void *key = (const void *)(uintptr_t)pid;
	CFBooleanRef value = CFDictionaryGetValue(owners, key);

	if (!value) {
		value = is_reg_app(pid) ? kCFBooleanTrue : kCFBooleanFalse;
		CFDictionarySetValue(owners, key, value);
	}
	return value == kCFBooleanTrue;
}

/* Walk windows front to back. Remove a target as soon as its owner is known.
 */
static void
seed_windows(S *state, struct pending_front *pending, size_t remaining)
{
	CFMutableDictionaryRef owners =
		CFDictionaryCreateMutable(NULL, 0, NULL, NULL);
	CFArrayRef windows;
	CFIndex i, j, count;

	if (!owners)
		return;
	windows = CGWindowListCopyWindowInfo(WOPT, 0);
	count = windows ? CFArrayGetCount(windows) : 0;
	for (i = 0; i < count && remaining; i++) {
		CFDictionaryRef info = CFArrayGetValueAtIndex(windows, i);
		CFArrayRef spaces;
		double window;
		pid_t pid;

		if (wn(info, kCGWindowLayer) || wn(info, kCGWindowAlpha) <= 0)
			continue;
		pid = (pid_t)wn(info, kCGWindowOwnerPID);
		window = wn(info, kCGWindowNumber);
		if (pid <= 0 || !(window > 0 && window <= UINT32_MAX) ||
		    !regular_owner(owners, pid))
			continue;
		spaces = mak4_window_spaces((uint32_t)window);
		if (!spaces)
			continue;
		for (j = 0; remaining && j < CFArrayGetCount(spaces); j++) {
			uint64_t space = 0;
			size_t k = 0;

			if (!CFNumberGetValue(
				    CFArrayGetValueAtIndex(spaces, j),
				    kCFNumberSInt64Type, &space) ||
			    !space)
				continue;
			while (k < remaining) {
				struct pending_front *target = &pending[k];

				if (target->space != space &&
				    target->parent != space) {
					k++;
					continue;
				}
				mak4_space_set_front(state, target->key, pid);
				*target = pending[--remaining];
			}
		}
		CFRelease(spaces);
	}
	if (windows)
		CFRelease(windows);
	CFRelease(owners);
}

void
mak4_space_seed_fronts(S *state, id topology,
                       const struct mak4_space_target *targets, size_t count)
{
	struct pending_front *pending;
	size_t i, remaining = 0;

	if (!count || !(pending = calloc(count, sizeof(*pending))))
		return;
	for (i = 0; i < count; i++) {
		const struct mak4_space_target *target = &targets[i];
		struct pending_front *entry = &pending[remaining];
		pid_t pid;

		mak4_space_key(target, entry->key);
		if (mak4_space_front(state, entry->key))
			continue;
		pid = target->fullscreen ?
		              topo_space_pid(topology, target->space) :
		              0;
		if (pid > 0) {
			mak4_space_set_front(state, entry->key, pid);
			continue;
		}
		entry->space = target->space;
		entry->parent = target->parent;
		remaining++;
	}
	if (remaining)
		seed_windows(state, pending, remaining);
	free(pending);
}

static mach_port_t
rev_port(void *ctx)
{
	return ((R *)ctx)->port;
}

static void *
rev_rx(void *bytes, CFIndex sz, CFAllocatorRef a, void *ctx)
{
	R *ev = ctx;
	mach_msg_header_t *m = bytes;
	(void)a;
	ev->refs++;
	IF(!ev->stop && sz == sizeof(*m) && m->msgh_size == sizeof(*m) &&
	           !(m->msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	           m->msgh_id == ev->tok,
	   ev->cb());
	mach_msg_destroy(m);
	IF(!--ev->refs, (Block_release(ev->cb), free(ev)));
	return 0;
}
R *
mak4_reveal_events_start(const char *nm, void (^cb)(void))
{
	R *ev;
	CFRunLoopSourceContext1 ctx = {
		1, 0, 0, 0, 0, 0, 0, rev_port, rev_rx
	};
	CFStringRef ms[3] = { kCFRunLoopCommonModes,
	                      CFSTR("NSEventTrackingRunLoopMode"),
	                      CFSTR("NSModalPanelRunLoopMode") };
	size_t i;
	RET(!nm || !*nm || !cb || !(ev = calloc(1, sizeof(*ev))), 0);
	ev->refs = 1;
	ev->cb = Block_copy(cb);
	ctx.info = ev;
	RET(!ev->cb || notify_register_mach_port(nm, &ev->port, 0, &ev->tok),
	    (Block_release(ev->cb), free(ev), (R *)0));
	RET(!(ev->src = CFRunLoopSourceCreate(0, 0, (void *)&ctx)),
	    (notify_cancel(ev->tok), Block_release(ev->cb), free(ev), (R *)0));
	REP(i, 3) CFRunLoopAddSource(CFRunLoopGetMain(), ev->src, ms[i]);
	return ev;
}

void
mak4_reveal_events_stop(R *ev)
{
	RETV(!ev || ev->stop);
	ev->stop = 1;
	CFRunLoopSourceInvalidate(ev->src);
	CFRelease(ev->src);
	notify_cancel(ev->tok);
	IF(!--ev->refs, (Block_release(ev->cb), free(ev)));
}
