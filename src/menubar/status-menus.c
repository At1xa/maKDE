/* MenuBarAgent Global Menu controller over native
 * MBMenuBarItemXPCServer/Client. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "remote.h"
#include "status-menus.h"
#include "status-windows.h"

extern id NSApp;
extern size_t malloc_size(const void *);

#define ALGN(p) ((p) && !((uintptr_t)(p) & 7))
#define MAX_APPS 128
#define MAX_ITEMS 64

struct mb_item {
	id item_id;
	id title;
};

struct mb_app {
	pid_t pid;
	uint64_t psn;
	id cc_weak;
	id raw_items;
	struct mb_item *items;
	size_t nitems;
	int published;
	int dirty_items;
};

struct swift_dict {
	int64_t count;
	size_t nbuck;
	const uint64_t *keys;
	const void *vals;
	const uint64_t *bmap;
};

enum {
	HK_SET_ITEMS = 0,
	HK_SET_HI,
	HK_NAV,
	HK_START_TRK,
	HK_STOP_TRK,
	HK_CNT
};

typedef id (*swift_nsstring_fn)(uint64_t, uint64_t);

static int active;
static Class cc_cls;
static ptrdiff_t off_pid = -1, off_psn = -1, off_conn = -1;
static struct mkd_hook hooks[HK_CNT];
static IMP hook_orig[HK_CNT];
static struct mb_app apps[MAX_APPS];
static size_t napps;
static uint64_t trk_seq, trigger_seq;
static char diag_buf[128] = "init";

/* A panel click owns one tracking session across all title changes. Native
 * item IDs survive title-list updates, unlike array positions. */
static struct {
	pid_t pid;
	uint64_t serial;
	uint64_t session_seq;
	unsigned switching;
	int stopped_during_sw;
	dispatch_source_t stop_grace_tmr;
	id item, session, confirmed_item;
} current;

static void
app_free_items(struct mb_app *a)
{
	size_t i;

	for (i = 0; i < a->nitems; i++) {
		mkd_rel(a->items[i].item_id);
		mkd_rel(a->items[i].title);
	}
	free(a->items);
	a->items = NULL;
	a->nitems = 0;
}

static void
app_reset_slot(struct mb_app *a, pid_t pid)
{
	mkd_assign(&a->raw_items, nil);
	objc_storeWeak(&a->cc_weak, nil);
	app_free_items(a);
	memset(a, 0, sizeof(*a));
	a->pid = pid;
}

static struct mb_app *
find_app_pid(pid_t pid, int create)
{
	size_t i;

	if (pid <= 0)
		return NULL;
	for (i = 0; i < napps; i++)
		if (apps[i].pid == pid)
			return &apps[i];
	if (!create)
		return NULL;
	if (napps < MAX_APPS) {
		struct mb_app *a = &apps[napps++];

		memset(a, 0, sizeof(*a));
		a->pid = pid;
		return a;
	}
	/* Reclaim a slot whose XPC client connection has already exited. */
	for (i = 0; i < napps; i++) {
		if (!objc_loadWeak(&apps[i].cc_weak)) {
			app_reset_slot(&apps[i], pid);
			return &apps[i];
		}
	}
	return NULL;
}

static struct mb_app *
find_app_psn(uint64_t psn)
{
	size_t i;

	if (!psn)
		return NULL;
	for (i = 0; i < napps; i++)
		if (apps[i].psn == psn)
			return &apps[i];
	return NULL;
}

static id
app_remote_target(struct mb_app *a)
{
	id cc, conn, tgt = nil;

	if (!a || off_conn < 0)
		return nil;
	cc = objc_loadWeakRetained(&a->cc_weak);
	if (!cc)
		return nil;
	conn = (id)__atomic_load_n((uintptr_t *)((char *)cc + off_conn),
	                           __ATOMIC_ACQUIRE);
	if (conn) {
		CFRetain(conn);
		tgt = MID(conn, "remoteTarget");
		if (tgt)
			mkd_ar((id)CFRetain(tgt));
		CFRelease(conn);
	}
	CFRelease(cc);
	return tgt;
}

static void
publish_app(struct mb_app *a, int withdraw)
{
	id msg, surfs, s, titles, port;
	size_t i;

	if (!a || a->pid <= 0)
		return;
	port = mkd_remote_own_port();
	if (!port)
		return;
	msg = mkd_dict();
	mkd_put(msg, "pid", mkd_integer(a->pid));
	if (withdraw || !a->nitems) {
		mkd_put(msg, "end", mkd_number(-1.0));
		mkd_put(msg, "surfaces", MC("NSArray", "array"));
		a->published = 0;
	} else {
		long open_idx = -1;

		if (a->pid == current.pid && current.item) {
			for (i = 0; i < a->nitems; i++) {
				if (mkd_eq(current.item,
				           a->items[i].item_id)) {
					open_idx = (long)i;
					break;
				}
			}
		}
		titles = mkd_arr();
		for (i = 0; i < a->nitems; i++) {
			id t = mkd_dict();

			mkd_put(t, "title",
			        a->items[i].title ? a->items[i].title :
			                            STR(""));
			mkd_add(titles, t);
		}
		s = mkd_dict();
		mkd_put(s, "target", STR(""));
		mkd_put(s, "port", port);
		mkd_put(s, "window", mkd_integer(0));
		mkd_put(s, "inset", mkd_number(0.0));
		mkd_put(s, "width", mkd_number(0.0));
		mkd_put(s, "height", mkd_number(24.0));
		mkd_put(s, "open", mkd_integer(open_idx));
		mkd_put(s, "titles", titles);
		surfs = mkd_arr();
		mkd_add(surfs, s);
		mkd_put(msg, "end", mkd_number(0.0));
		mkd_put(msg, "surfaces", surfs);
		a->published = 1;
	}
	if (!mkd_status_pubmsg("menu", mkd_remote_encode(msg)))
		a->published = 0;
}

static void
menu_notice(pid_t pid, uint64_t serial, long direction)
{
	id b = mkd_dict();

	mkd_put(b, "pid", mkd_integer(pid));
	mkd_put(b, "kind", direction < 0 ? STR("menu") : STR("navigate"));
	mkd_put(b, "id", mkd_u64(serial));
	if (direction < 0)
		mkd_put(b, "open", mkd_integer(0));
	else
		mkd_put(b, "direction", mkd_integer(direction));
	mkd_status_pubmsg("menu-popup", mkd_remote_encode(b));
}

static void
menu_ack(pid_t pid, uint64_t serial, uint64_t gen, int ok)
{
	id b = mkd_dict();

	mkd_put(b, "pid", mkd_integer(pid));
	mkd_put(b, "kind", STR("menu-ack"));
	mkd_put(b, "id", mkd_u64(serial));
	mkd_put(b, "gen", mkd_u64(gen));
	mkd_put(b, "ok", mkd_integer(ok ? 1 : 0));
	mkd_status_pubmsg("menu-popup", mkd_remote_encode(b));
}

static void
cancel_stop_grace_tmr(void)
{
	dispatch_source_t t = current.stop_grace_tmr;

	if (!t)
		return;
	current.stop_grace_tmr = NULL;
	dispatch_source_cancel(t);
	dispatch_release(t);
}

static void
end_menu(int dismiss)
{
	id target;

	cancel_stop_grace_tmr();
	if (!current.pid)
		return;
	if (dismiss &&
	    (target = app_remote_target(find_app_pid(current.pid, 0)))) {
		/* Source 5 (touch) is required so AppKit dismisses its
		 * NSMenuBarTrackingSession immediately instead of keeping a
		 * stale tracking session that toggles the next open closed. */
		MV2(target, "closeMenuForItemID:source:", id, current.item, id,
		    mkd_integer(5));
		MV(target, "menuTrackingSessionDidEnd");
	}
	menu_notice(current.pid, current.serial, -1);
	mkd_assign(&current.session, nil);
	mkd_assign(&current.item, nil);
	mkd_assign(&current.confirmed_item, nil);
	current.pid = 0;
	current.session_seq = 0;
	current.switching = 0;
	current.stopped_during_sw = 0;
}

static void
arm_stop_grace_tmr(pid_t pid, uint64_t serial)
{
	dispatch_source_t t;

	cancel_stop_grace_tmr();
	t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                           dispatch_get_main_queue());
	if (!t)
		return;
	current.stop_grace_tmr = t;
	dispatch_group_enter(mkd_calls());
	dispatch_source_set_cancel_handler(t, ^{
	  dispatch_group_leave(mkd_calls());
	});
	dispatch_source_set_event_handler(t, ^{
	  if (current.stop_grace_tmr == t) {
		  current.stop_grace_tmr = NULL;
		  dispatch_source_cancel(t);
		  dispatch_release(t);
	  }
	  if (active && current.pid == pid && current.serial == serial &&
	      !current.switching && current.stopped_during_sw &&
	      !current.session)
		  end_menu(0);
	});
	dispatch_source_set_timer(
		t, dispatch_time(DISPATCH_TIME_NOW, 120LL * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER, 10LL * NSEC_PER_MSEC);
	dispatch_resume(t);
}

static void
app_commit_items(struct mb_app *a, struct mb_item *arr, size_t cnt)
{
	size_t i;
	int same_titles = 0;

	if (a->pid == current.pid) {
		for (i = 0; i < cnt; i++)
			if (mkd_eq(current.item, arr[i].item_id))
				break;
		if (i == cnt)
			end_menu(1);
	}
	if (a->published && cnt > 0 && a->nitems == cnt) {
		same_titles = 1;
		for (i = 0; i < cnt; i++) {
			id ot = a->items[i].title;
			id nt = arr[i].title;

			if (ot != nt && !mkd_eq(ot, nt)) {
				same_titles = 0;
				break;
			}
		}
	}
	app_free_items(a);
	a->items = arr;
	a->nitems = cnt;
	if (!same_titles)
		publish_app(a, cnt == 0);
}

static int
is_apple_title(id title)
{
	const char *s = title ? mkd_utf8(title) : NULL;

	if (!s || !*s)
		return 0;
	/* Apple menu title is U+F8FF ("\xef\xa3\xbf") or "Apple". */
	return !strcmp(s, "\xef\xa3\xbf") || !strcmp(s, "Apple");
}

static void
apply_mb_items(pid_t pid, uint64_t psn, id cc, id ns_items)
{
	struct mb_app *a = find_app_pid(pid, 1);
	struct mb_item *arr = NULL;
	unsigned long i, n;
	size_t cnt = 0;

	if (!a)
		return;
	if (psn)
		a->psn = psn;
	if (cc)
		objc_storeWeak(&a->cc_weak, cc);
	mkd_assign(&a->raw_items, ns_items);
	a->dirty_items = 1;
	n = mkd_count(ns_items);
	if (n > MAX_ITEMS)
		n = MAX_ITEMS;
	if (n && !(arr = calloc(n, sizeof(*arr))))
		return;
	for (i = 0; i < n; i++) {
		id it = mkd_at(ns_items, i), iid, content, title;
		unsigned long long tags;

		if (!it)
			continue;
		tags = MSG(unsigned long long, it, "tags");
		if (tags & 1ULL)
			continue; /* Skip Apple menu item. */
		iid = MID(it, "itemID");
		content = MID(it, "content");
		title = content ? MID(content, "title") : nil;
		if (!iid || !title || !mkd_length(title) ||
		    is_apple_title(title))
			continue;
		arr[cnt].item_id = (id)CFRetain(iid);
		arr[cnt].title = (id)CFRetain(title);
		cnt++;
	}
	app_commit_items(a, arr, cnt);
}

typedef __attribute__((NSObject)) CFDataRef MkdCfData;

struct trig_guard {
	id item;
	int handled;
};

static CFAllocatorRef trig_alloc;

static void
trig_dealloc(void *ptr, void *info)
{
	struct trig_guard *tg = ptr;

	(void)info;
	if (!tg)
		return;
	mkd_rel(tg->item);
	free(tg);
	dispatch_group_leave(mkd_calls());
}

static MkdCfData
trig_guard_new(id item)
{
	struct trig_guard *tg;
	CFDataRef data;

	if (!trig_alloc) {
		CFAllocatorContext ctx = { 0 };

		ctx.deallocate = trig_dealloc;
		trig_alloc = CFAllocatorCreate(kCFAllocatorDefault, &ctx);
		if (!trig_alloc)
			return NULL;
	}
	tg = calloc(1, sizeof(*tg));
	if (!tg)
		return NULL;
	tg->item = item ? (id)CFRetain(item) : nil;
	dispatch_group_enter(mkd_calls());
	data = CFDataCreateWithBytesNoCopy(kCFAllocatorDefault,
	                                   (const UInt8 *)tg, sizeof(*tg),
	                                   trig_alloc);
	if (!data) {
		mkd_rel(tg->item);
		free(tg);
		dispatch_group_leave(mkd_calls());
		return NULL;
	}
	return (MkdCfData)data;
}

static void
trigger_app_item(id target, id item, int source, CGRect slot,
                 uint32_t panel_ctx, pid_t pid, uint64_t serial, uint64_t gen)
{
	id frames = mkd_dict(), contexts = mkd_arr(), location, value;
	CGRect frame = slot;
	uint64_t sequence = ++trigger_seq;
	int is_switch = (source != 0);
	MkdCfData guard;
	struct trig_guard *tg;
	void (^done)(id, id);

	cancel_stop_grace_tmr();
	guard = trig_guard_new(item);
	if (!guard)
		return;
	tg = (struct trig_guard *)(uintptr_t)CFDataGetBytePtr(
		(CFDataRef)guard);
	if (is_switch)
		current.switching++;
	done = ^(id response, id error) {
	  int has_err = (error != nil);

	  (void)response;
	  if (__atomic_exchange_n(&tg->handled, 1, __ATOMIC_ACQ_REL))
		  return;
	  dispatch_async(dispatch_get_main_queue(), ^{
	    if (!active || pid != current.pid || serial != current.serial) {
		    (void)guard;
		    return;
	    }
	    if (is_switch && current.switching > 0)
		    current.switching--;
	    if (has_err) {
		    if (sequence == trigger_seq) {
			    if (!is_switch || !current.session) {
				    end_menu(1);
			    } else {
				    mkd_assign(&current.item,
					       current.confirmed_item);
				    menu_ack(pid, serial, gen, 0);
			    }
		    }
	    } else {
		    if (sequence == trigger_seq)
			    mkd_assign(&current.confirmed_item, tg->item);
		    menu_ack(pid, serial, gen, 1);
		    if (current.switching == 0 && current.stopped_during_sw &&
			!current.session)
			    arm_stop_grace_tmr(pid, serial);
	    }
	    (void)guard;
	  });
	};

	/* AppKit expands the title by ten points on each side. Supply the
	 * inverse inset so its hit area matches the panel's measured slot. */
	frame.origin.x += 10;
	frame.size.width = fmax(0, slot.size.width - 20);
	value = MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect, frame);
	MSG2(void, frames, "setObject:forKey:", id, value, id, item);
	MV1(target, "layoutDidUpdateWithFrames:", id, frames);
	if (!source)
		MV(target, "menuTrackingSessionDidBegin");
	location = MSG1(id, CLS("NSValue"), "valueWithPoint:", CGPoint,
	                CGPointMake(CGRectGetMidX(slot), CGRectGetMidY(slot)));
	if (panel_ctx)
		mkd_add(contexts, mkd_u64(panel_ctx));
	/* Closing before a switch makes AppKit reject the new action while
	 * the previous tracking session is dismissing. */
	MSG5(void, target,
	     "triggerActionForItemID:source:eventLocation:contextIDs:"
	     "completionHandler:",
	     id, item, id, mkd_integer(source), id, location, id, contexts, id,
	     (id)done);
	CFRelease((CFDataRef)guard);
}

static void
read_cc_ids(id self, pid_t *pid_out, uint64_t *psn_out)
{
	int32_t pid = 0;
	uint64_t psn = 0;

	if (self && off_pid >= 0)
		memcpy(&pid, (const char *)self + off_pid, sizeof(pid));
	if (self && off_psn >= 0)
		memcpy(&psn, (const char *)self + off_psn, sizeof(psn));
	*pid_out = (pid_t)pid;
	*psn_out = psn;
}

static void
calls_leave(int *on)
{
	if (*on)
		dispatch_group_leave(mkd_calls());
}

static void
hk_set_items(id self, SEL cmd, id items, id handler)
{
	int in_call __attribute__((cleanup(calls_leave))) = 1;
	pid_t pid = 0;
	uint64_t psn = 0;
	id copy;

	(void)in_call;
	dispatch_group_enter(mkd_calls());
	if (!__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
		IMP orig = __atomic_load_n(&hook_orig[HK_SET_ITEMS],
		                           __ATOMIC_ACQUIRE);

		if (orig)
			((void (*)(id, SEL, id, id))orig)(self, cmd, items,
			                                  handler);
		return;
	}
	if (handler)
		((void (^)(id))handler)(nil);
	read_cc_ids(self, &pid, &psn);
	if (pid <= 0)
		return;
	copy = items ? (id)CFRetain(items) : nil;
	CFRetain(self);
	dispatch_group_enter(mkd_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  if (active)
		  apply_mb_items(pid, psn, self, copy);
	  mkd_rel(copy);
	  CFRelease(self);
	  dispatch_group_leave(mkd_calls());
	});
}

static void
hk_set_hi(id self, SEL cmd, id item_id, id hi_num, id fence, id handler)
{
	int in_call __attribute__((cleanup(calls_leave))) = 1;

	(void)in_call;
	dispatch_group_enter(mkd_calls());
	if (!__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
		IMP orig = __atomic_load_n(&hook_orig[HK_SET_HI],
		                           __ATOMIC_ACQUIRE);

		if (orig)
			((void (*)(id, SEL, id, id, id, id))orig)(
				self, cmd, item_id, hi_num, fence, handler);
		return;
	}
	/* Leaving a title clears its highlight even while AppKit is still
	 * tracking. Only stopMenuTrackingForSessionID ends the session. */
	if (fence)
		MV(fence, "invalidate");
	if (handler)
		((void (^)(id))handler)(nil);
}

static void
hk_nav(id self, SEL cmd, id dir_num, id handler)
{
	int in_call __attribute__((cleanup(calls_leave))) = 1;
	pid_t pid = 0;
	uint64_t psn = 0;
	long dir = dir_num ? mkd_int(dir_num) : 0;

	(void)in_call;
	dispatch_group_enter(mkd_calls());
	if (!__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
		IMP orig =
			__atomic_load_n(&hook_orig[HK_NAV], __ATOMIC_ACQUIRE);

		if (orig)
			((void (*)(id, SEL, id, id))orig)(self, cmd, dir_num,
			                                  handler);
		return;
	}
	if (handler)
		((void (^)(id))handler)(nil);
	read_cc_ids(self, &pid, &psn);
	if (pid <= 0)
		return;
	dispatch_group_enter(mkd_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  if (active && current.pid == pid)
		  menu_notice(pid, current.serial, dir != 0);
	  dispatch_group_leave(mkd_calls());
	});
}

static void
hk_start_trk(id self, SEL cmd, id item_id, id handler)
{
	int in_call __attribute__((cleanup(calls_leave))) = 1;
	pid_t pid = 0;
	uint64_t psn = 0;
	uint64_t n = 0;
	char tok[32];
	id sid = nil;

	(void)in_call;
	dispatch_group_enter(mkd_calls());
	if (!__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
		IMP orig = __atomic_load_n(&hook_orig[HK_START_TRK],
		                           __ATOMIC_ACQUIRE);

		if (orig)
			((void (*)(id, SEL, id, id))orig)(self, cmd, item_id,
			                                  handler);
		return;
	}
	if (handler) {
		n = __atomic_add_fetch(&trk_seq, 1ULL, __ATOMIC_RELAXED);
		snprintf(tok, sizeof(tok), "mkd-%llu", (unsigned long long)n);
		sid = STR(tok);
		((void (^)(id, id))handler)(sid, nil);
	}
	read_cc_ids(self, &pid, &psn);
	if (pid <= 0 || !sid)
		return;
	CFRetain(sid);
	dispatch_group_enter(mkd_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  if (active && pid == current.pid && n > current.session_seq) {
		  mkd_assign(&current.session, sid);
		  current.session_seq = n;
		  current.stopped_during_sw = 0;
		  cancel_stop_grace_tmr();
	  }
	  CFRelease(sid);
	  dispatch_group_leave(mkd_calls());
	});
}

static void
hk_stop_trk(id self, SEL cmd, id sess_id, id handler)
{
	int in_call __attribute__((cleanup(calls_leave))) = 1;
	pid_t pid = 0;
	uint64_t psn = 0;
	id sid;

	(void)in_call;
	dispatch_group_enter(mkd_calls());
	if (!__atomic_load_n(&active, __ATOMIC_ACQUIRE)) {
		IMP orig = __atomic_load_n(&hook_orig[HK_STOP_TRK],
		                           __ATOMIC_ACQUIRE);

		if (orig)
			((void (*)(id, SEL, id, id))orig)(self, cmd, sess_id,
			                                  handler);
		return;
	}
	if (handler)
		((void (^)(id))handler)(nil);
	read_cc_ids(self, &pid, &psn);
	if (pid <= 0)
		return;
	sid = sess_id ? (id)CFRetain(sess_id) : nil;
	dispatch_group_enter(mkd_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  if (active && pid == current.pid && sid && current.session &&
	      mkd_eq(current.session, sid)) {
		  if (current.switching > 0) {
			  mkd_assign(&current.session, nil);
			  current.stopped_during_sw = 1;
		  } else {
			  end_menu(0);
		  }
	  }
	  mkd_rel(sid);
	  dispatch_group_leave(mkd_calls());
	});
}

static Class
find_client_conn_class(void)
{
	Protocol *proto = objc_getProtocol("MBMenuBarItemXPCServer");
	unsigned int n = 0, i;
	Class *list, found = Nil;

	if (!proto)
		return Nil;
	list = objc_copyClassList(&n);
	if (!list)
		return Nil;
	for (i = 0; i < n; i++) {
		if (class_conformsToProtocol(list[i], proto) &&
		    class_getInstanceVariable(list[i], "pid") &&
		    class_getInstanceVariable(list[i], "connection")) {
			found = list[i];
			break;
		}
	}
	free(list);
	return found;
}

static int
swift_dict_open(const void *storage, struct swift_dict *out)
{
	int64_t count = 0;
	uint8_t scale = 0;
	const uint64_t *keys;
	const void *vals;

	if (!ALGN(storage) || malloc_size(storage) < 0x48)
		return 0;
	memcpy(&count, (const char *)storage + 0x10, sizeof(count));
	memcpy(&scale, (const char *)storage + 0x20, sizeof(scale));
	keys = *(const uint64_t *const *)((const char *)storage + 0x30);
	vals = *(const void *const *)((const char *)storage + 0x38);
	if (count <= 0 || count > 1024 || scale > 14 || !ALGN(keys) ||
	    !ALGN(vals))
		return 0;
	out->count = count;
	out->nbuck = (size_t)1 << scale;
	out->keys = keys;
	out->vals = vals;
	out->bmap = (const uint64_t *)((const char *)storage + 0x40);
	return 1;
}

static size_t
dict_value_stride(const void *storage)
{
	const void *isa, *val_meta, *vwt;
	size_t stride = 0;

	if (!ALGN(storage) || malloc_size(storage) < 0x48)
		return 0;
	isa = ptrauth_strip(*(void *const *)storage,
	                    ptrauth_key_process_independent_data);
	if (!ALGN(isa))
		return 0;
	val_meta = *(void *const *)((const char *)isa + 0xb8);
	if (!ALGN(val_meta))
		return 0;
	vwt = ptrauth_strip(*(void *const *)((const char *)val_meta - 8),
	                    ptrauth_key_process_independent_data);
	if (!ALGN(vwt))
		return 0;
	memcpy(&stride, (const char *)vwt + 0x48, sizeof(stride));
	return stride;
}

static void
snapshot_app_items(struct mb_app *a, const void *arr_storage,
                   swift_nsstring_fn to_nsstring)
{
	int64_t count = 0;
	const char *base;
	struct mb_item *arr;
	size_t cnt = 0;
	int64_t i;

	if (!a || !ALGN(arr_storage) || !to_nsstring ||
	    malloc_size(arr_storage) < 0x20)
		return;
	memcpy(&count, (const char *)arr_storage + 0x10, sizeof(count));
	if (count <= 0 || count > MAX_ITEMS)
		return;
	if (malloc_size(arr_storage) < 0x20 + (size_t)count * 56)
		return;
	arr = calloc((size_t)count, sizeof(*arr));
	if (!arr)
		return;
	base = (const char *)arr_storage + 0x20;
	for (i = 0; i < count; i++) {
		const char *it = base + (size_t)i * 56;
		uint64_t id0 = 0, id1 = 0, c0 = 0, c1 = 0, tags = 0;
		uint8_t ctag = 0;
		id iid, title;

		memcpy(&tags, it + 0x28, sizeof(tags));
		if (tags & 1ULL)
			continue;
		memcpy(&ctag, it + 0x20, sizeof(ctag));
		if (ctag != 0)
			continue; /* Non-title (image) content. */
		memcpy(&id0, it + 0x00, 8);
		memcpy(&id1, it + 0x08, 8);
		memcpy(&c0, it + 0x10, 8);
		memcpy(&c1, it + 0x18, 8);
		iid = to_nsstring(id0, id1);
		title = to_nsstring(c0, c1);
		if (!iid || !title || !mkd_length(title) ||
		    is_apple_title(title)) {
			mkd_rel(iid);
			mkd_rel(title);
			continue;
		}
		arr[cnt].item_id = iid;
		arr[cnt].title = title;
		cnt++;
	}
	app_commit_items(a, arr, cnt);
}

static void
snapshot_existing(void)
{
	id app = NSApp ? NSApp : MC("NSApplication", "sharedApplication");
	id del = app ? MID(app, "delegate") : nil;
	Class wc_cls = objc_getClass("_TtC11MenuBarCore19WorkspaceController");
	Class srv_cls =
		objc_getClass("_TtC11MenuBarCore20MenuBarItemXPCServer");
	Class ctl_cls =
		objc_getClass("_TtC11MenuBarCore21AppMenuItemController");
	Ivar iv_wc, iv_env, iv_win, iv_ctl, iv_srv_st, iv_app_st;
	ptrdiff_t o_wc, o_env, o_win, o_ctl, o_srv_st, o_app_st;
	void *wc, *srv = NULL, *sqs, *cdict, *ctl, *adict;
	struct swift_dict sd;
	size_t b, stride;
	swift_nsstring_fn to_nsstring;

	if (!del || !wc_cls || !srv_cls || !ctl_cls || !cc_cls) {
		snprintf(diag_buf, sizeof(diag_buf),
		         "no-cls(d=%d,wc=%d,sv=%d,ct=%d,cc=%d)", !!del,
		         !!wc_cls, !!srv_cls, !!ctl_cls, !!cc_cls);
		return;
	}
	iv_wc = class_getInstanceVariable(object_getClass(del),
	                                  "workspaceController");
	iv_env = class_getInstanceVariable(wc_cls, "environment");
	iv_win = class_getInstanceVariable(wc_cls,
	                                   "windowDisplayItemControllers");
	iv_ctl = class_getInstanceVariable(wc_cls, "appMenuItemController");
	iv_srv_st = class_getInstanceVariable(srv_cls, "state");
	iv_app_st = class_getInstanceVariable(ctl_cls, "appStates");
	if (!iv_wc || !iv_env || !iv_win || !iv_ctl || !iv_srv_st ||
	    !iv_app_st) {
		snprintf(diag_buf, sizeof(diag_buf),
		         "no-iv(%d,%d,%d,%d,%d,%d)", !!iv_wc, !!iv_env,
		         !!iv_win, !!iv_ctl, !!iv_srv_st, !!iv_app_st);
		return;
	}
	o_wc = ivar_getOffset(iv_wc);
	o_env = ivar_getOffset(iv_env);
	o_win = ivar_getOffset(iv_win);
	o_ctl = ivar_getOffset(iv_ctl);
	o_srv_st = ivar_getOffset(iv_srv_st);
	o_app_st = ivar_getOffset(iv_app_st);
	wc = *(void **)((char *)del + o_wc);
	if (!ALGN(wc) || malloc_size(wc) < (size_t)o_ctl + 8) {
		snprintf(diag_buf, sizeof(diag_buf), "bad-wc(%p,%zu)", wc,
		         wc ? malloc_size(wc) : (size_t)0);
		return;
	}
	/* 1. Find MenuBarItemXPCServer inside WorkspaceController.environment.
	 */
	srv = mkd_status_mbc_env_find(wc, o_env, o_win, srv_cls,
	                              (size_t)o_srv_st + 8, NULL);
	if (srv) {
		sqs = *(void **)((char *)srv + o_srv_st);
		cdict = ALGN(sqs) && malloc_size(sqs) >= 24 ?
		                *(void **)((char *)sqs + 16) :
		                NULL;
		if (swift_dict_open(cdict, &sd)) {
			const id *cvals = (const id *)sd.vals;

			for (b = 0; b < sd.nbuck; b++) {
				id cc;
				pid_t pid = 0;
				uint64_t psn = 0;
				struct mb_app *a;

				if (!((sd.bmap[b >> 6] >> (b & 63)) & 1ULL))
					continue;
				cc = cvals[b];
				if (!cc || object_getClass(cc) != cc_cls)
					continue;
				read_cc_ids(cc, &pid, &psn);
				if (!psn)
					psn = sd.keys[b];
				if (pid <= 0)
					continue;
				a = find_app_pid(pid, 1);
				if (a) {
					a->psn = psn;
					objc_storeWeak(&a->cc_weak, cc);
				}
			}
		}
	}
	/* 2. Snapshot already-pushed items from
	 * AppMenuItemController.appStates. */
	to_nsstring = (swift_nsstring_fn)dlsym(
		RTLD_DEFAULT,
		"$sSS10FoundationE19_bridgeToObjectiveCSo8NSStringCyF");
	ctl = *(void **)((char *)wc + o_ctl);
	if (!to_nsstring || !ALGN(ctl) ||
	    malloc_size(ctl) < (size_t)o_app_st + 8) {
		snprintf(diag_buf, sizeof(diag_buf),
		         "no-ctl(ns=%d,ctl=%p,sz=%zu,srv=%d,cc=%zu)",
		         !!to_nsstring, ctl,
		         ctl ? malloc_size(ctl) : (size_t)0, !!srv, napps);
		return;
	}
	adict = *(void **)((char *)ctl + o_app_st);
	stride = dict_value_stride(adict);
	if (!stride || stride > 512) {
		snprintf(diag_buf, sizeof(diag_buf),
		         "bad-adict(p=%p,st=%zu,srv=%d,cc=%zu)", adict, stride,
		         !!srv, napps);
		return;
	}
	if (!swift_dict_open(adict, &sd)) {
		snprintf(diag_buf, sizeof(diag_buf), "empty-adict(cc=%zu)",
		         napps);
		return;
	}
	for (b = 0; b < sd.nbuck; b++) {
		struct mb_app *a;
		void *items_storage = NULL;

		if (!((sd.bmap[b >> 6] >> (b & 63)) & 1ULL))
			continue;
		a = find_app_psn(sd.keys[b]);
		if (!a)
			continue;
		memcpy(&items_storage, (const char *)sd.vals + b * stride,
		       sizeof(items_storage));
		snapshot_app_items(a, items_storage, to_nsstring);
	}
	snprintf(diag_buf, sizeof(diag_buf), "ok(srv=%d,cc=%zu,ad=%lld)",
	         !!srv, napps, (long long)sd.count);
}

void
mkd_status_menus_start(void)
{
	static const char *const sels[HK_CNT] = {
		"setItems:completionHandler:",
		"setItemWithItemID:isHighlighted:fence:completionHandler:",
		"navigateInDirection:completionHandler:",
		"startMenuTrackingForItemID:completionHandler:",
		"stopMenuTrackingForSessionID:completionHandler:"
	};
	static const IMP imps[HK_CNT] = { (IMP)hk_set_items, (IMP)hk_set_hi,
	                                  (IMP)hk_nav, (IMP)hk_start_trk,
	                                  (IMP)hk_stop_trk };
	Ivar iv;
	int i;

	if (active) {
		mkd_status_menus_republish(0);
		return;
	}
	cc_cls = find_client_conn_class();
	if (!cc_cls) {
		snprintf(diag_buf, sizeof(diag_buf), "no-cc-cls");
		return;
	}
	iv = class_getInstanceVariable(cc_cls, "pid");
	off_pid = iv ? ivar_getOffset(iv) : -1;
	iv = class_getInstanceVariable(cc_cls, "processSerialNumber");
	off_psn = iv ? ivar_getOffset(iv) : -1;
	iv = class_getInstanceVariable(cc_cls, "connection");
	off_conn = iv ? ivar_getOffset(iv) : -1;
	if (off_pid < 0 || off_conn < 0) {
		snprintf(diag_buf, sizeof(diag_buf), "no-cc-iv(%td,%td,%td)",
		         off_pid, off_psn, off_conn);
		return;
	}
	for (i = 0; i < HK_CNT; i++) {
		Method m = class_getInstanceMethod(cc_cls,
		                                   sel_registerName(sels[i]));
		if (m) {
			__atomic_store_n(&hook_orig[i],
			                 method_getImplementation(m),
			                 __ATOMIC_RELEASE);
			mkd_hook_install(&hooks[i], m, imps[i]);
			__atomic_store_n(&hook_orig[i], hooks[i].original,
			                 __ATOMIC_RELEASE);
		}
	}
	__atomic_store_n(&active, 1, __ATOMIC_RELEASE);
	snapshot_existing();
}

void
mkd_status_menus_republish(int pending_only)
{
	size_t i;

	if (!active)
		return;
	if (!pending_only) {
		for (i = 0; i < napps; i++)
			apps[i].published = 0;
	}
	for (i = 0; i < napps; i++) {
		if (!apps[i].nitems || apps[i].published)
			continue;
		publish_app(&apps[i], 0);
		if (!apps[i].published)
			break;
	}
}

void
mkd_status_menus_stop(void)
{
	void (*orig_set)(id, SEL, id, id);
	SEL sel_set;
	size_t i;

	(void)mkd_hook_table_remove(hooks, HK_CNT);
	if (!active)
		return;
	orig_set = (void (*)(id, SEL, id, id))__atomic_load_n(
		&hook_orig[HK_SET_ITEMS], __ATOMIC_ACQUIRE);
	sel_set = MKD_SEL("setItems:completionHandler:");
	end_menu(1);
	cancel_stop_grace_tmr();
	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);
	for (i = 0; i < napps; i++) {
		if (apps[i].dirty_items && orig_set) {
			id cc = objc_loadWeakRetained(&apps[i].cc_weak);

			if (cc) {
				MkdCfData guard = trig_guard_new(nil);

				if (guard) {
					void (^noop)(id) = ^(id err) {
					  (void)err;
					  (void)guard;
					};
					orig_set(cc, sel_set,
					         apps[i].raw_items, (id)noop);
					CFRelease((CFDataRef)guard);
				}
				CFRelease(cc);
			}
		}
		if (apps[i].published)
			publish_app(&apps[i], 1);
		app_reset_slot(&apps[i], 0);
	}
	napps = 0;
	if (trig_alloc) {
		CFRelease(trig_alloc);
		trig_alloc = NULL;
	}
}

int
mkd_status_menus_ready(void)
{
	int i;

	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) ||
	    current.stop_grace_tmr || trig_alloc)
		return 0;
	for (i = 0; i < HK_CNT; i++)
		if (hooks[i].method)
			return 0;
	return 1;
}

const char *
mkd_status_menus_open(const char *arg)
{
	int pid, source, nf;
	long index;
	unsigned int context;
	unsigned long long serial, gen = 0;
	CGRect slot;
	struct mb_app *app;
	id target, item;

	if (!active || !arg)
		return "ERROR: Global Menu inactive.\n";
	nf = sscanf(arg, "%d %ld %lf %lf %lf %lf %u %d %llu %llu", &pid,
	            &index, &slot.origin.x, &slot.origin.y, &slot.size.width,
	            &slot.size.height, &context, &source, &serial, &gen);
	if ((nf != 9 && nf != 10) || pid <= 0 || index < 0 || !serial ||
	    !isfinite(slot.origin.x) || !isfinite(slot.origin.y) ||
	    !isfinite(slot.size.width) || !isfinite(slot.size.height) ||
	    CGRectIsEmpty(slot) || (source != 0 && source != 2 && source != 3))
		return "ERROR: malformed remote-open.\n";
	if (source && (current.pid != pid || current.serial != serial))
		return "ERROR: inactive menu session.\n";
	app = find_app_pid(pid, 0);
	if (!app || (size_t)index >= app->nitems ||
	    !(target = app_remote_target(app))) {
		if (source)
			end_menu(0);
		else
			menu_notice(pid, serial, -1);
		return "ERROR: menu item unavailable.\n";
	}
	item = app->items[index].item_id;
	if (source && mkd_eq(current.item, item)) {
		if (gen)
			menu_ack(pid, serial, gen, 1);
		return "PASS: current menu item.\n";
	}
	if (!source) {
		end_menu(1);
		current.session_seq = 0;
		current.switching = 0;
		current.stopped_during_sw = 0;
		mkd_assign(&current.confirmed_item, nil);
	}
	current.pid = pid;
	current.serial = serial;
	mkd_assign(&current.item, item);
	trigger_app_item(target, item, source, slot, context, pid, serial,
	                 gen);
	return "PASS: menu item triggered.\n";
}

const char *
mkd_status_menus_close(void)
{
	end_menu(1);
	return "PASS: menu closed.\n";
}

int
mkd_status_menus_count(void)
{
	return (int)napps;
}

const char *
mkd_status_menus_diag(void)
{
	return diag_buf;
}
