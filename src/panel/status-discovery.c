#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libproc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc.h>
#include <unistd.h>

#include "../menubar/notification-owner.h"
#include "../process.h"
#include "status-discovery.h"

static inline int
cf_int(CFTypeRef n, int *out)
{
	return n && CFNumberGetValue((CFNumberRef)n, kCFNumberIntType, out);
}

static inline CFStringRef
sym_cfstr(void *h, const char *name)
{
	CFStringRef *kp = dlsym(h, name);
	return kp ? *kp : NULL;
}

static pthread_once_t ls_once = PTHREAD_ONCE_INIT;
static struct {
	CFArrayRef (*apps)(int);
	CFDictionaryRef (*info)(int, CFTypeRef, CFArrayRef);
	CFStringRef k_pid, k_type, k_fg, k_ui;
	CFArrayRef fk;
	int ok;
} ls;
struct discover_ctx {
	CFArrayRef apps;
	CFSetRef ow;
	CFSetRef hosted;
	pid_t self;
	pid_t *hits;
};

static void
ls_init_once(void)
{
	const void *fk[3];
	void *h;

	h = dlopen("/System/Library/Frameworks/CoreServices.framework/"
	           "Frameworks/LaunchServices.framework/LaunchServices",
	           RTLD_LAZY);
	if (!h)
		return;
	ls.apps = dlsym(h, "_LSCopyRunningApplicationArray");
	ls.info = dlsym(h, "_LSCopyApplicationInformation");
	ls.k_pid = sym_cfstr(h, "_kLSPIDKey");
	ls.k_type = sym_cfstr(h, "_kLSApplicationTypeKey");
	ls.k_fg = sym_cfstr(h, "_kLSApplicationForegroundTypeKey");
	ls.k_ui = sym_cfstr(h, "_kLSApplicationUIElementTypeKey");
	if (!ls.apps || !ls.info || !ls.k_pid || !ls.k_type || !ls.k_fg ||
	    !ls.k_ui)
		return;
	fk[0] = ls.k_pid;
	fk[1] = ls.k_type;
	fk[2] = kCFBundleIdentifierKey;
	ls.fk = CFArrayCreate(NULL, fk, 3, &kCFTypeArrayCallBacks);
	ls.ok = (ls.fk != NULL);
}

static int
ls_init(void)
{
	pthread_once(&ls_once, ls_init_once);
	return ls.ok;
}
static int
elig(pid_t pid, char *p, size_t sz)
{
	char b[PROC_PIDPATHINFO_MAXSIZE];
	const char *n;
	if (!p) {
		p = b;
		sz = sizeof(b);
	}
	if (pid <= 0 || proc_pidpath(pid, p, (uint32_t)sz) <= 0)
		return 0;
	n = (n = strrchr(p, '/')) ? n + 1 : p;
	return strcmp(n, "WindowServer") && strcmp(n, "panel-items") &&
	       !strstr(p, ".appex/") && !strstr(p, ".xpc/");
}
static int
extras(pid_t pid)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid), bar;
	CFTypeRef value = NULL;
	CFIndex count;
	pid_t owner;
	int found = 0;

	if (!app)
		return 0;
	/* Cold AX connections can take longer than a frame. Both queries
	 * run on workers, and the timeout is local to each AX element. */
	AXUIElementSetMessagingTimeout(app, 0.5f);
	if (!AXUIElementCopyAttributeValue(app, CFSTR("AXExtrasMenuBar"),
	                                   &value) &&
	    value && CFGetTypeID(value) == AXUIElementGetTypeID()) {
		bar = (AXUIElementRef)value;
		AXUIElementSetMessagingTimeout(bar, 0.5f);
		found = !AXUIElementGetPid(bar, &owner) && owner == pid &&
		        !AXUIElementGetAttributeValueCount(
				bar, kAXChildrenAttribute, &count) &&
		        count > 0;
	}
	if (value)
		CFRelease(value);
	CFRelease(app);
	return found;
}
static int
pid_set(CFMutableSetRef ow, CFSetRef hosted, int pid, int add)
{
	CFNumberRef num = CFNumberCreate(0, kCFNumberIntType, &pid);
	int r;
	if (!num)
		return 0;
	r = add ? (CFSetAddValue(ow, num), 1) :
	          !CFSetContainsValue(ow, num) &&
	                    (!hosted || !CFSetContainsValue(hosted, num));
	CFRelease(num);
	return r;
}
static void
discover_app_work(void *arg, size_t idx)
{
	struct discover_ctx *c = arg;
	CFTypeRef asn = CFArrayGetValueAtIndex(c->apps, (CFIndex)idx), ty, bid;
	CFDictionaryRef d = ls.info(-2, asn, ls.fk);
	int pid = 0, ok;

	if (!d && !(d = ls.info(-2, asn, NULL)))
		return;
	ty = CFDictionaryGetValue(d, ls.k_type);
	bid = CFDictionaryGetValue(d, kCFBundleIdentifierKey);
	ok = cf_int(CFDictionaryGetValue(d, ls.k_pid), &pid) && pid > 0 &&
	     pid != c->self && ty &&
	     (CFEqual(ty, ls.k_fg) || CFEqual(ty, ls.k_ui)) &&
	     (!bid || CFGetTypeID(bid) != CFStringGetTypeID() ||
	      !CFEqual(bid, CFSTR("com.apple.dock")));
	CFRelease(d);
	if (!ok || !pid_set((CFMutableSetRef)c->ow, c->hosted, pid, 0) ||
	    !elig(pid, NULL, 0))
		return;
	if (extras((pid_t)pid))
		c->hits[idx] = (pid_t)pid;
}
static int
scan_wins(pid_t match, CFMutableSetRef out)
{
	CFArrayRef ws = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, 0);
	CFIndex i, n;
	int found = 0;
	if (!ws)
		return 0;
	for (i = 0, n = CFArrayGetCount(ws); i < n; i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(ws, i);
		CFNumberRef pn = CFDictionaryGetValue(w, kCGWindowOwnerPID);
		int lay = 0, own = 0;
		if (!cf_int(CFDictionaryGetValue(w, kCGWindowLayer), &lay) ||
		    lay != 25 || !cf_int(pn, &own))
			continue;
		if (out) {
			if (elig(own, NULL, 0))
				CFSetAddValue(out, pn);
		} else if (own == (int)match) {
			found = 1;
			break;
		}
	}
	CFRelease(ws);
	return found;
}
static int
scene_client(pid_t pid, const char *path, dispatch_group_t group)
{
	if (!mkd_status_client_image(path))
		return 0;
	/* AppKit builds a cold client's scene accessibility tree on the
	 * first external query, even when AXExtrasMenuBar returns no value. */
	if (!AXIsProcessTrusted())
		return 1;
	if (group)
		dispatch_group_async(
			group, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0),
			^{
			  (void)extras(pid);
			});
	else
		(void)extras(pid);
	return 1;
}

struct probe_task {
	struct probe_task *next;
	pid_t pid;
	uint64_t birth;
	const unsigned *delays;
	void (^done)(int);
	dispatch_source_t timer;
	int cancelled;
	int finished;
	unsigned refs;
};

static pthread_mutex_t probe_lock = PTHREAD_MUTEX_INITIALIZER;
static struct probe_task *probe_head;

static void
probe_release(struct probe_task *t)
{
	unsigned refs;

	pthread_mutex_lock(&probe_lock);
	refs = --t->refs;
	pthread_mutex_unlock(&probe_lock);
	if (refs)
		return;
	if (t->done)
		Block_release(t->done);
	free(t);
}

static int
probe_unlink_locked(struct probe_task *t)
{
	struct probe_task **link;

	for (link = &probe_head; *link; link = &(*link)->next) {
		if (*link == t) {
			*link = t->next;
			t->next = NULL;
			return 1;
		}
	}
	return 0;
}

static void
probe_deliver_cancel(struct probe_task *t)
{
	if (pthread_main_np()) {
		t->done(0);
		probe_release(t);
		return;
	}
	dispatch_async(dispatch_get_main_queue(), ^{
	  t->done(0);
	  probe_release(t);
	});
}

static void
probe_drain_dropped(struct probe_task *dropped)
{
	struct probe_task *t;

	while ((t = dropped)) {
		dispatch_source_t timer;

		dropped = t->next;
		t->next = NULL;
		pthread_mutex_lock(&probe_lock);
		timer = t->timer;
		t->timer = NULL;
		pthread_mutex_unlock(&probe_lock);
		if (timer) {
			dispatch_source_cancel(timer);
			dispatch_release(timer);
		}
		probe_deliver_cancel(t);
	}
}

static void
probe_finish(struct probe_task *t, int found)
{
	dispatch_source_t timer;

	pthread_mutex_lock(&probe_lock);
	if (t->finished) {
		pthread_mutex_unlock(&probe_lock);
		return;
	}
	t->finished = 1;
	if (!probe_unlink_locked(t))
		t->refs++;
	timer = t->timer;
	t->timer = NULL;
	pthread_mutex_unlock(&probe_lock);
	if (timer) {
		dispatch_source_cancel(timer);
		dispatch_release(timer);
	}
	dispatch_async(dispatch_get_main_queue(), ^{
	  int ok = found && t->birth &&
		   mkd_process_birth(t->pid, 1) == t->birth;

	  t->done(ok);
	  probe_release(t);
	});
}

/* Returns 1 if status owner found, 0 if eligible without a status item yet,
 * -1 if ineligible (no further retries). */
static int
probe_pid_status(pid_t pid)
{
	char p[PROC_PIDPATHINFO_MAXSIZE];
	if (!elig(pid, p, sizeof(p)))
		return -1;
	if (scene_client(pid, p, NULL) || mkd_notification_owner_image(p) ||
	    scan_wins(pid, NULL) || (AXIsProcessTrusted() && extras(pid)))
		return 1;
	return 0;
}

static void probe_schedule(struct probe_task *t);

static void
probe_run(struct probe_task *t)
{
	int alive, st = 0;

	pthread_mutex_lock(&probe_lock);
	if (t->cancelled || t->finished) {
		pthread_mutex_unlock(&probe_lock);
		probe_release(t);
		return;
	}
	pthread_mutex_unlock(&probe_lock);
	alive = t->birth && mkd_process_birth(t->pid, 1) == t->birth;
	if (alive)
		st = probe_pid_status(t->pid);
	if (alive && st == 0 && t->delays && t->delays[1]) {
		t->delays++;
		probe_schedule(t);
		probe_release(t);
		return;
	}
	probe_finish(t, st > 0);
	probe_release(t);
}

/* Workspace insertions precede accessory setup. Scene items can appear
 * without a server window or a later status-list notification. */
static void
probe_schedule(struct probe_task *t)
{
	dispatch_queue_t queue =
		dispatch_get_global_queue(QOS_CLASS_UTILITY, 0);
	uint64_t ms = t->delays ? *t->delays : 0;
	dispatch_source_t src;
	uint64_t leeway;

	if (!ms) {
		pthread_mutex_lock(&probe_lock);
		if (t->cancelled || t->finished) {
			pthread_mutex_unlock(&probe_lock);
			return;
		}
		t->refs++;
		pthread_mutex_unlock(&probe_lock);
		dispatch_async(queue, ^{
		  probe_run(t);
		});
		return;
	}
	src = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
	if (!src) {
		probe_finish(t, 0);
		return;
	}
	pthread_mutex_lock(&probe_lock);
	if (t->cancelled || t->finished) {
		pthread_mutex_unlock(&probe_lock);
		dispatch_release(src);
		return;
	}
	t->refs++;
	t->timer = src;
	pthread_mutex_unlock(&probe_lock);
	dispatch_source_set_cancel_handler(src, ^{
	  probe_release(t);
	});
	dispatch_source_set_event_handler(src, ^{
	  int run = 0, own = 0;

	  pthread_mutex_lock(&probe_lock);
	  if (t->timer == src) {
		  t->timer = NULL;
		  own = 1;
		  if (!t->cancelled && !t->finished) {
			  t->refs++;
			  run = 1;
		  }
	  }
	  pthread_mutex_unlock(&probe_lock);
	  if (own) {
		  dispatch_source_cancel(src);
		  dispatch_release(src);
	  }
	  if (run)
		  probe_run(t);
	});
	leeway = (ms / 5ULL) * NSEC_PER_MSEC;
	if (leeway > 50ULL * NSEC_PER_MSEC)
		leeway = 50ULL * NSEC_PER_MSEC;
	dispatch_source_set_timer(src,
	                          dispatch_time(DISPATCH_TIME_NOW,
	                                        (int64_t)(ms * NSEC_PER_MSEC)),
	                          DISPATCH_TIME_FOREVER, leeway);
	dispatch_resume(src);
}

static const unsigned default_delay_ms[] = { 100, 400, 1500, 0 };
static const unsigned *test_delay_ms;

void
mkd_status_discovery_set_delays_for_test(const unsigned *delays)
{
	__atomic_store_n(&test_delay_ms, delays, __ATOMIC_RELEASE);
}

void
mkd_status_probe_cancel(pid_t pid)
{
	struct probe_task **link, *t, *dropped = NULL;

	if (pid <= 0)
		return;
	pthread_mutex_lock(&probe_lock);
	link = &probe_head;
	while ((t = *link)) {
		if (t->pid != pid) {
			link = &t->next;
			continue;
		}
		*link = t->next;
		t->cancelled = 1;
		t->finished = 1;
		t->next = dropped;
		dropped = t;
	}
	pthread_mutex_unlock(&probe_lock);
	probe_drain_dropped(dropped);
}

void
mkd_status_probe_cancel_all(void)
{
	struct probe_task *t, *dropped = NULL, *cur;

	pthread_mutex_lock(&probe_lock);
	cur = probe_head;
	probe_head = NULL;
	while ((t = cur)) {
		cur = t->next;
		t->cancelled = 1;
		t->finished = 1;
		t->next = dropped;
		dropped = t;
	}
	pthread_mutex_unlock(&probe_lock);
	probe_drain_dropped(dropped);
}

int
mkd_status_probe_eligible(pid_t pid)
{
	return elig(pid, NULL, 0);
}

void
mkd_status_probe_launch(pid_t pid, int accessory, void (^done)(int))
{
	const unsigned *delays =
		__atomic_load_n(&test_delay_ms, __ATOMIC_ACQUIRE);
	struct probe_task *t;
	uint64_t birth;

	if (!done)
		return;
	if (!delays)
		delays = default_delay_ms;
	if (!elig(pid, NULL, 0) || !(birth = mkd_process_birth(pid, 1)) ||
	    !(t = calloc(1, sizeof(*t)))) {
		void (^cb)(int) = Block_copy(done);
		if (cb)
			dispatch_async(dispatch_get_main_queue(), ^{
			  cb(0);
			  Block_release(cb);
			});
		return;
	}
	t->pid = pid;
	t->birth = birth;
	t->delays = accessory ? delays : NULL;
	t->done = Block_copy(done);
	t->refs = 2;
	if (!t->done) {
		free(t);
		return;
	}
	pthread_mutex_lock(&probe_lock);
	t->next = probe_head;
	probe_head = t;
	pthread_mutex_unlock(&probe_lock);
	probe_schedule(t);
	probe_release(t);
}

CFSetRef
mkd_status_discover(CFSetRef hosted)
{
	CFMutableSetRef ow = CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	CFMutableSetRef win_ow =
		CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	dispatch_group_t grp = NULL;
	CFArrayRef apps;
	CFIndex i, n;
	const void **vs;
	if (!ow) {
		if (win_ow)
			CFRelease(win_ow);
		return NULL;
	}
	if (win_ow && (grp = dispatch_group_create())) {
		dispatch_group_async(
			grp,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^{
			  scan_wins(0, win_ow);
			});
	} else {
		scan_wins(0, ow);
	}
	mkd_status_image_owners(ow);
	if ((n = CFSetGetCount(ow)) > 0 &&
	    (vs = calloc((size_t)n, sizeof(*vs)))) {
		CFSetGetValues(ow, vs);
		for (i = 0; i < n; i++) {
			char path[PROC_PIDPATHINFO_MAXSIZE];
			int pid = 0;
			if (!cf_int(vs[i], &pid) ||
			    !elig(pid, path, sizeof(path)))
				CFSetRemoveValue(ow, vs[i]);
			else
				(void)scene_client(pid, path, grp);
		}
		free(vs);
	}
	if (AXIsProcessTrusted() && ls_init() && (apps = ls.apps(-2))) {
		CFIndex ac = CFArrayGetCount(apps);
		pid_t *hits =
			ac > 0 ? calloc((size_t)ac, sizeof(*hits)) : NULL;
		if (hits) {
			struct discover_ctx dctx = { apps, ow, hosted,
			                             getpid(), hits };
			dispatch_apply_f((size_t)ac,
			                 dispatch_get_global_queue(
						 QOS_CLASS_USER_INITIATED, 0),
			                 &dctx, discover_app_work);
			for (i = 0; i < ac; i++)
				if (hits[i] > 0)
					pid_set(ow, NULL, (int)hits[i], 1);
			free(hits);
		}
		CFRelease(apps);
	}
	if (grp) {
		dispatch_group_wait(grp, DISPATCH_TIME_FOREVER);
		dispatch_release(grp);
		if ((n = CFSetGetCount(win_ow)) > 0 &&
		    (vs = calloc((size_t)n, sizeof(*vs)))) {
			CFSetGetValues(win_ow, vs);
			for (i = 0; i < n; i++)
				CFSetAddValue(ow, vs[i]);
			free(vs);
		}
	}
	if (win_ow)
		CFRelease(win_ow);
	return ow;
}
