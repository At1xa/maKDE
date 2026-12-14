#include <Block.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <notify.h>
#include <objc/message.h>
#include <pthread.h>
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

struct mak4_space_entry {
	struct mak4_space_entry *next;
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

static struct mak4_space_entry *
entry_find(struct mak4_space_entry *e, const char *key)
{
	for (; e && strcmp(e->key, key); e = e->next)
		;
	return e;
}

static struct mak4_space_entry *
entry_get(struct mak4_space_entry **link, const char *key)
{
	struct mak4_space_entry *e;

	for (; *link && strcmp((*link)->key, key) < 0; link = &(*link)->next)
		;
	if (*link && !strcmp((*link)->key, key))
		return *link;
	if (!(e = calloc(1, sizeof(*e))) || !(e->key = strdup(key)))
		abort();
	e->next = *link;
	*link = e;
	return e;
}

static void
entry_prune(struct mak4_space_entry **link, CFSetRef keep)
{
	struct mak4_space_entry *e;
	CFStringRef s;
	int kept;

	while ((e = *link)) {
		s = CFStringCreateWithCString(NULL, e->key,
		                              kCFStringEncodingUTF8);
		if (!s)
			abort();
		kept = CFSetContainsValue(keep, s);
		CFRelease(s);
		if (kept) {
			link = &e->next;
		} else {
			*link = e->next;
			free(e->key);
			free(e);
		}
	}
}

static void
entry_clear(struct mak4_space_entry **head)
{
	struct mak4_space_entry *e, *next;

	for (e = *head; e; e = next) {
		next = e->next;
		free(e->key);
		free(e);
	}
	*head = NULL;
}

static pthread_once_t reveal_once = PTHREAD_ONCE_INIT;
static double (*reveal_fn)(uint64_t);

static void
resolve_reveal(void)
{
	reveal_fn = mak4_skylight_sym("SLSGetSpaceMenuBarReveal");
}

double
mak4_space_reveal_read(uint64_t space)
{
	double v;

	if (!space)
		return -1;
	pthread_once(&reveal_once, resolve_reveal);
	if (!reveal_fn)
		return -1;
	v = reveal_fn(space);
	return v >= 0 && v <= 1 ? v : -1;
}

double
mak4_space_reveal_default(struct mak4_space_state *state, const char *key,
                          uint64_t space, int refresh, double fallback)
{
	struct mak4_space_entry *e = entry_get(&state->entries, key);
	double v;

	if (e->rev_sp != space) {
		e->rev_sp = space;
		e->rev = fallback;
		e->rev_ok = 0;
	}
	if (!e->rev_ok)
		e->rev = fallback;
	if (refresh || !e->rev_ok) {
		if ((v = mak4_space_reveal_read(space)) >= 0) {
			e->rev = v;
			e->rev_ok = 1;
		} else {
			e->rev = fallback;
			e->rev_ok = 0;
		}
	}
	return e->rev;
}

void
mak4_space_reveals_invalidate(struct mak4_space_state *state)
{
	struct mak4_space_entry *e;

	for (e = state->entries; e; e = e->next)
		e->rev_ok = 0;
}

void
mak4_space_reveals_reset(struct mak4_space_state *state)
{
	struct mak4_space_entry *e;

	for (e = state->entries; e; e = e->next) {
		e->rev = 0;
		e->rev_ok = 0;
	}
}

pid_t
mak4_space_owner(const struct mak4_space_state *state, const char *key)
{
	struct mak4_space_entry *e = entry_find(state->entries, key);

	return e ? e->owner : 0;
}

pid_t
mak4_space_front(const struct mak4_space_state *state, const char *key)
{
	struct mak4_space_entry *e = entry_find(state->entries, key);

	return e ? e->front : 0;
}

void
mak4_space_set_front(struct mak4_space_state *state, const char *key,
                     pid_t pid)
{
	entry_get(&state->entries, key)->front = pid;
}

pid_t
mak4_space_select_owner(struct mak4_space_state *state, const char *key,
                        pid_t fallback)
{
	struct mak4_space_entry *e = entry_get(&state->entries, key);

	e->owner = e->front > 0 ? e->front : fallback;
	return e->owner;
}

void
mak4_space_forget_pid(struct mak4_space_state *state, pid_t pid)
{
	struct mak4_space_entry *e;

	for (e = state->entries; e; e = e->next) {
		if (e->front == pid)
			e->front = 0;
		if (e->owner == pid)
			e->owner = 0;
	}
}

void
mak4_space_clear(struct mak4_space_state *state)
{
	entry_clear(&state->entries);
}

int
mak4_docking_saved(const struct mak4_docking *state, const char *key)
{
	struct mak4_space_entry *e = entry_find(state->entries, key);

	return e ? e->docked : 0;
}

int
mak4_docking_current(const struct mak4_docking *state, const char *key)
{
	return state && key && state->desktop && !strcmp(state->desktop, key);
}

int
mak4_docking_touch(struct mak4_docking *state, int docked)
{
	return mak4_docking_set(state, state ? state->desktop : NULL, docked);
}

void
mak4_docking_clear(struct mak4_docking *state)
{
	entry_clear(&state->entries);
	free(state->desktop);
	memset(state, 0, sizeof(*state));
}

void
mak4_space_retain(struct mak4_space_state *state, struct mak4_docking *docking,
                  CFSetRef keep)
{
	CFStringRef dk;

	if (!keep || !CFSetGetCount(keep))
		return;
	entry_prune(&state->entries, keep);
	entry_prune(&docking->entries, keep);
	if (!docking->desktop)
		return;
	dk = CFStringCreateWithCString(NULL, docking->desktop,
	                               kCFStringEncodingUTF8);
	if (!dk)
		abort();
	if (!CFSetContainsValue(keep, dk)) {
		free(docking->desktop);
		docking->desktop = NULL;
		docking->docked = 0;
	}
	CFRelease(dk);
}

int
mak4_space_merge_fronts(struct mak4_space_state *dst,
                        const struct mak4_space_state *src)
{
	struct mak4_space_entry *e, *d;
	int changed = 0;

	for (e = src->entries; e; e = e->next) {
		if (e->front <= 0)
			continue;
		d = entry_find(dst->entries, e->key);
		if (!d || !d->front) {
			entry_get(&dst->entries, e->key)->front = e->front;
			changed = 1;
		}
	}
	return changed;
}

int
mak4_docking_adopt(struct mak4_docking *state, const char *key)
{
	char *copy;

	if (!state || !key || mak4_docking_current(state, key))
		return 0;
	if (!(copy = strdup(key)))
		abort();
	free(state->desktop);
	state->desktop = copy;
	state->docked = mak4_docking_saved(state, key);
	return 1;
}

int
mak4_docking_set(struct mak4_docking *state, const char *key, int docked)
{
	struct mak4_space_entry *e;
	int next = !!docked;
	int current = mak4_docking_current(state, key);

	if (!state || !key || !*key)
		return 0;
	e = entry_find(state->entries, key);
	if (!e && !next)
		return 0;
	if (!e)
		e = entry_get(&state->entries, key);
	if (e->docked == next) {
		if (current)
			state->docked = next;
		return 0;
	}
	e->docked = next;
	if (current)
		state->docked = next;
	return 1;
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
	if (ws)
		CFRelease(ws);
	if (ids)
		CFRelease(ids);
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

static pid_t
space_front_pid(uint64_t space, CFMutableDictionaryRef owners)
{
	CFArrayRef ids, ws;
	CFIndex i, n;
	pid_t top = 0;

	if (!space)
		return 0;
	ids = mak4_space_window_ids(space);
	ws = ids ? mak4_window_descriptions(ids) : NULL;
	n = ws ? CFArrayGetCount(ws) : 0;
	for (i = 0; i < n; i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(ws, i);
		pid_t pid;

		if (wn(w, kCGWindowLayer) != 0 || wn(w, kCGWindowAlpha) <= 0)
			continue;
		pid = (pid_t)wn(w, kCGWindowOwnerPID);
		if (pid > 0 && regular_owner(owners, pid)) {
			top = pid;
			break;
		}
	}
	if (ws)
		CFRelease(ws);
	if (ids)
		CFRelease(ids);
	return top;
}

/* Query each pending Space directly rather than probing every window on the
 * system with SLSCopySpacesForWindows. */
static void
seed_windows(struct mak4_space_state *state, struct pending_front *pending,
             size_t remaining)
{
	CFMutableDictionaryRef owners =
		CFDictionaryCreateMutable(NULL, 0, NULL, NULL);
	size_t i;

	if (!owners)
		return;
	for (i = 0; i < remaining; i++) {
		pid_t pid = space_front_pid(pending[i].space, owners);

		if (!pid && pending[i].parent &&
		    pending[i].parent != pending[i].space)
			pid = space_front_pid(pending[i].parent, owners);
		if (pid > 0)
			mak4_space_set_front(state, pending[i].key, pid);
	}
	CFRelease(owners);
}

void
mak4_space_seed_fronts(struct mak4_space_state *state, id topology,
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
	return ((struct mak4_reveal_events *)ctx)->port;
}

static void *
rev_rx(void *bytes, CFIndex sz, CFAllocatorRef a, void *ctx)
{
	struct mak4_reveal_events *ev = ctx;
	mach_msg_header_t *m = bytes;

	(void)a;
	ev->refs++;
	if (!ev->stop && sz == (CFIndex)sizeof(*m) &&
	    m->msgh_size == sizeof(*m) &&
	    !(m->msgh_bits & MACH_MSGH_BITS_COMPLEX) && m->msgh_id == ev->tok)
		ev->cb();
	mach_msg_destroy(m);
	if (!--ev->refs) {
		Block_release(ev->cb);
		free(ev);
	}
	return NULL;
}

struct mak4_reveal_events *
mak4_reveal_events_start(const char *name, void (^cb)(void))
{
	struct mak4_reveal_events *ev;
	CFRunLoopSourceContext1 ctx = {
		1, 0, 0, 0, 0, 0, 0, rev_port, rev_rx
	};
	CFStringRef modes[3] = { kCFRunLoopCommonModes,
	                         CFSTR("NSEventTrackingRunLoopMode"),
	                         CFSTR("NSModalPanelRunLoopMode") };
	size_t i;

	if (!name || !*name || !cb || !(ev = calloc(1, sizeof(*ev))))
		return NULL;
	ev->refs = 1;
	ev->cb = Block_copy(cb);
	ctx.info = ev;
	if (!ev->cb ||
	    notify_register_mach_port(name, &ev->port, 0, &ev->tok)) {
		if (ev->cb)
			Block_release(ev->cb);
		free(ev);
		return NULL;
	}
	ev->src = CFRunLoopSourceCreate(NULL, 0, (void *)&ctx);
	if (!ev->src) {
		notify_cancel(ev->tok);
		Block_release(ev->cb);
		free(ev);
		return NULL;
	}
	for (i = 0; i < 3; i++)
		CFRunLoopAddSource(CFRunLoopGetMain(), ev->src, modes[i]);
	return ev;
}

void
mak4_reveal_events_stop(struct mak4_reveal_events *ev)
{
	if (!ev || ev->stop)
		return;
	ev->stop = 1;
	CFRunLoopSourceInvalidate(ev->src);
	CFRelease(ev->src);
	notify_cancel(ev->tok);
	if (!--ev->refs) {
		Block_release(ev->cb);
		free(ev);
	}
}
