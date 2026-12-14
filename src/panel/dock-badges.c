#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/compat-server.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-badges.h"

extern id NSPOSIXErrorDomain;

struct owner {
	int pid, ver;
	CFStringRef label;
};

struct badges {
	char *svc;
	struct mak4_dock_server *srv;
	struct mak4_weak *weak;
	struct owner *owns;
	size_t nown, ocap, gen;
	int serving;
	Mak4DockBadgesChangedFn changed;
	Mak4DockBadgesDiedFn died;
	void *changed_ctx, *died_ctx;
};

static Class b_cls;
static ptrdiff_t b_off;

static struct badges *
badges_data(id o)
{
	return (struct badges *)((char *)o + b_off);
}

static void
main_only(void)
{
	if (!mak4_mainthread())
		mak4_raise(STR("NSInternalInconsistencyException"),
		           "Badges run on the main thread");
}

static void
publish(struct badges *s, int clear)
{
	id dict;
	size_t i;

	if (clear) {
		if (!s->nown)
			return;
		for (i = 0; i < s->nown; i++)
			CFRelease(s->owns[i].label);
		s->nown = 0;
	}
	if (!s->changed)
		return;
	dict = mak4_dict();
	for (i = 0; i < s->nown; i++)
		mak4_set(dict, mak4_integer(s->owns[i].pid),
		         (id)s->owns[i].label);
	s->changed(dict, s->changed_ctx);
}

static void
badges_async(struct badges *s, size_t gen, void (^fn)(struct badges *))
{
	struct mak4_weak *w = mak4_weak_retain(s->weak);

	dispatch_async(dispatch_get_main_queue(), ^{
	  id o = mak4_weak_load(w);
	  struct badges *b = o && __atomic_load_n(&badges_data(o)->gen,
		                                  __ATOMIC_ACQUIRE) == gen ?
		                     badges_data(o) :
		                     NULL;
	  fn(b);
	  mak4_rel(o);
	  mak4_weak_release(w);
	});
}

static void
on_srv_event(const char *ev, void *ctx)
{
	struct badges *s = ctx;

	if (strcmp(ev, "serving"))
		return;
	badges_async(s, __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE),
	             ^(struct badges *b) {
		       if (b)
			       b->serving = 1;
		     });
}

static void
apply_badge(struct badges *b, int pid, const char *copy, int ver)
{
	struct owner *cur = NULL, *grown;
	CFStringRef cf;
	size_t i, cap;
	int changed = 0;

	for (i = 0; i < b->nown && !cur; i++)
		if (b->owns[i].pid == pid)
			cur = &b->owns[i];
	if (copy) {
		cf = CFStringCreateWithCString(NULL, copy,
		                               kCFStringEncodingUTF8);
		if (!cf)
			return;
		if (!cur || cur->ver != ver || !CFEqual(cur->label, cf)) {
			if (!cur) {
				if (b->nown >= b->ocap) {
					cap = b->ocap ? b->ocap * 2 : 8;
					grown = realloc(b->owns,
					                cap * sizeof(*grown));
					if (grown) {
						b->owns = grown;
						b->ocap = cap;
					}
				}
				if (b->nown < b->ocap) {
					cur = &b->owns[b->nown++];
					cur->pid = pid;
					cur->label = NULL;
				}
			}
			if (cur) {
				if (cur->label)
					CFRelease(cur->label);
				cur->ver = ver;
				cur->label = (CFStringRef)CFRetain(cf);
				changed = 1;
			}
		}
		CFRelease(cf);
	} else if (cur && cur->ver == ver) {
		CFRelease(cur->label);
		*cur = b->owns[--b->nown];
		changed = 1;
	}
	if (changed)
		publish(b, 0);
}

static void
on_srv_badge(int pid, const char *lbl, int ver, void *ctx)
{
	struct badges *s = ctx;
	char *copy = lbl ? strdup(lbl) : NULL;

	if (pid <= 0 || (lbl && !copy))
		return;
	badges_async(s, __atomic_load_n(&s->gen, __ATOMIC_ACQUIRE),
	             ^(struct badges *b) {
		       if (b)
			       apply_badge(b, pid, copy, ver);
		       free(copy);
		     });
}

static void
stop_run(struct badges *s, int sync)
{
	struct mak4_dock_server *srv = s->srv;

	__atomic_add_fetch(&s->gen, 1, __ATOMIC_RELEASE);
	s->srv = NULL;
	if (srv)
		mak4_dock_server_stop(srv);
	s->serving = 0;
	if (sync)
		publish(s, 1);
}

static void
b_dealloc(id self, SEL cmd)
{
	struct badges *s = badges_data(self);
	size_t i;

	stop_run(s, 0);
	for (i = 0; i < s->nown; i++)
		CFRelease(s->owns[i].label);
	mak4_weak_release(s->weak);
	free(s->owns);
	free(s->svc);
	MSUPER(void, self, objc_getClass("NSObject"), cmd);
}

id
mak4_dock_badges_create(const char *daemon, const char *service)
{
	static const struct mak4_method_desc m = { "dealloc", (IMP)b_dealloc,
	                                           0 };
	id o;

	(void)daemon;
	if (!b_cls)
		b_cls = mak4_define_class("NSObject", "MAK4DockBadges_",
		                          sizeof(struct badges), &m, 1,
		                          &b_off);
	if (!b_cls || !(o = MID(MID((id)b_cls, "alloc"), "init")))
		return 0;
	badges_data(o)->weak = mak4_weak_new(o);
	badges_data(o)->svc = service ? strdup(service) : NULL;
	return mak4_ar(o);
}

void
mak4_dock_badges_set_changed(id o, Mak4DockBadgesChangedFn fn, void *ctx)
{
	if (!o)
		return;
	badges_data(o)->changed = fn;
	badges_data(o)->changed_ctx = ctx;
}

void
mak4_dock_badges_set_died(id o, Mak4DockBadgesDiedFn fn, void *ctx)
{
	if (!o)
		return;
	badges_data(o)->died = fn;
	badges_data(o)->died_ctx = ctx;
}

int
mak4_dock_badges_running(id o)
{
	return o && badges_data(o)->srv != NULL;
}

void
mak4_dock_badges_stop(id o)
{
	if (!o)
		return;
	main_only();
	stop_run(badges_data(o), 1);
}

int
mak4_dock_badges_start(id o, id *error)
{
	struct badges *s;
	int err = EINVAL;

	if (!o)
		return 0;
	main_only();
	s = badges_data(o);
	if (s->srv)
		return 1;
	if (!s->svc || !s->weak)
		goto err_out;
	s->serving = 0;
	__atomic_add_fetch(&s->gen, 1, __ATOMIC_RELEASE);
	if ((s->srv = mak4_dock_server_start(s->svc, on_srv_event,
	                                     on_srv_badge, s, &err)))
		return 1;
err_out:
	if (error)
		*error = MSG3(id, CLS("NSError"),
		              "errorWithDomain:code:userInfo:", id,
		              NSPOSIXErrorDomain, long, (long)err, id, 0);
	return 0;
}
