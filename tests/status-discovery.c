/* Unit tests for src/panel/status-discovery.c (probe_launch & discover). */
#define TEST_FOUNDATION
#include <ApplicationServices/ApplicationServices.h>
#include <libproc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/proc.h>

#include "helpers.h"

/* Mock controls for probe_launch() and mkd_status_discover(). */
static _Atomic int g_trusted = 1;
static _Atomic int g_probes = 0;
static _Atomic int g_timeouts = 0;
static _Atomic int g_empty_probes = 0;
static _Atomic int g_client = 0;
static _Atomic int g_notif = 0;
static _Atomic pid_t g_reported_owner = 0;
static _Atomic int g_birth_mode = 0; /* 0: real, 1: dead, 2: flip on 2nd,
                                        3: flip after probe */
static _Atomic int g_birth_calls = 0;
static _Atomic int g_mock_discover = 0;
static _Atomic int g_ax_queried_mask = 0;
static _Atomic int g_pidpath_calls = 0;

static int completed, found;

/* Synthetic PIDs for mkd_status_discover() tests. */
enum {
	PID_WIN_ELIG = 91001,
	PID_WIN_WS = 91002,
	PID_WIN_PANEL = 91003,
	PID_WIN_APPEX = 91004,
	PID_WIN_OTHER_LAYER = 91005,
	PID_IMG_SCENE = 91006,
	PID_IMG_INELIG = 91007,
	PID_LS_FG_HIT = 91008,
	PID_LS_UI_HIT = 91009,
	PID_LS_BG_SKIP = 91010,
	PID_LS_DOCK_SKIP = 91011,
	PID_LS_HOSTED_SKIP = 91012,
	PID_LS_FG_MISS = 91013,
	PID_LS_APPEX_SKIP = 91014,
	PID_LS_FALLBACK_HIT = 91015,
	PID_WIN_XPC = 91016
};

static int
mock_trusted(void)
{
	return atomic_load(&g_trusted);
}

static int
mock_proc_pidpath(int pid, void *buffer, uint32_t buffersize)
{
	const char *p = NULL;
	int n;

	atomic_fetch_add(&g_pidpath_calls, 1);
	if (!atomic_load(&g_mock_discover)) {
		if (pid == PID_WIN_WS)
			p = "/System/Library/Frameworks/WindowServer";
		else if (pid == PID_WIN_PANEL)
			p = "/opt/makde/panel-items";
		else if (pid == PID_WIN_APPEX)
			p = "/Apps/X.app/Contents/PlugIns/Y.appex/MacOS/Y";
		else if (pid == PID_WIN_XPC)
			p = "/Apps/X.app/Contents/XPCServices/Y.xpc/"
			    "Contents/MacOS/Y";
		else if (pid == PID_WIN_ELIG)
			p = "/Applications/MockApp.app/Contents/MacOS/MockApp";
		else
			return proc_pidpath(pid, buffer, buffersize);
	} else {
		switch (pid) {
		case PID_WIN_WS:
			p = "/System/Library/PrivateFrameworks/WindowServer";
			break;
		case PID_WIN_PANEL:
			p = "/usr/local/libexec/makde/panel-items";
			break;
		case PID_WIN_APPEX:
		case PID_IMG_INELIG:
		case PID_LS_APPEX_SKIP:
			p = "/Apps/A.app/Contents/PlugIns/B.appex/MacOS/B";
			break;
		case PID_WIN_ELIG:
		case PID_WIN_OTHER_LAYER:
		case PID_IMG_SCENE:
		case PID_LS_FG_HIT:
		case PID_LS_UI_HIT:
		case PID_LS_BG_SKIP:
		case PID_LS_DOCK_SKIP:
		case PID_LS_HOSTED_SKIP:
		case PID_LS_FG_MISS:
		case PID_LS_FALLBACK_HIT:
			p = "/Applications/MockApp.app/Contents/MacOS/MockApp";
			break;
		default:
			return 0;
		}
	}
	n = snprintf((char *)buffer, buffersize, "%s", p);
	return n > 0 && (uint32_t)n < buffersize ? n : 0;
}

static int
mock_proc_pidinfo(int pid, int flavor, uint64_t arg, void *buffer,
                  int buffersize)
{
	struct proc_bsdinfo *info = buffer;
	int mode = atomic_load(&g_birth_mode);
	int c;

	if (flavor != PROC_PIDTBSDINFO || buffersize < (int)sizeof(*info))
		return proc_pidinfo(pid, flavor, arg, buffer, buffersize);
	if (mode == 1)
		return 0;
	if (pid == PID_WIN_WS || pid == PID_WIN_PANEL ||
	    pid == PID_WIN_APPEX || pid == PID_WIN_XPC ||
	    pid == PID_WIN_ELIG) {
		memset(info, 0, sizeof(*info));
		info->pbi_start_tvsec = 777;
		return (int)sizeof(*info);
	}
	if (mode == 2 || mode == 3) {
		/* mode 2: call 1 (init) & 2 (attempt 1) -> 100s;
		 *         call 3 (attempt 2) -> 200s (PID reused mid-retry).
		 * mode 3: call 1 (init) & 2 (attempt 1) -> 100s;
		 *         call 3 (main-queue final check) -> 200s. */
		c = atomic_fetch_add(&g_birth_calls, 1) + 1;
		memset(info, 0, sizeof(*info));
		info->pbi_start_tvsec = c <= 2 ? 100 : 200;
		return (int)sizeof(*info);
	}
	return proc_pidinfo(pid, flavor, arg, buffer, buffersize);
}

static AXError
set_timeout(AXUIElementRef element, float seconds)
{
	CHECK(element && seconds >= 0.1f && seconds <= 0.5f);
	atomic_fetch_add(&g_timeouts, 1);
	return kAXErrorSuccess;
}

static AXError
copy_extras(AXUIElementRef app, CFStringRef attr, CFTypeRef *bar)
{
	pid_t app_pid = 0;

	CHECK((atomic_load(&g_mock_discover) || !pthread_main_np()) && app &&
	      CFEqual(attr, CFSTR("AXExtrasMenuBar")));
	atomic_fetch_add(&g_probes, 1);
	if (atomic_load(&g_mock_discover)) {
		CHECK(AXUIElementGetPid(app, &app_pid) == kAXErrorSuccess);
		if (app_pid == PID_LS_HOSTED_SKIP)
			atomic_fetch_or(&g_ax_queried_mask, 1 << 0);
		if (app_pid == PID_IMG_SCENE)
			atomic_fetch_or(&g_ax_queried_mask, 1 << 1);
		if (app_pid == PID_LS_FG_HIT || app_pid == PID_LS_UI_HIT ||
		    app_pid == PID_LS_FALLBACK_HIT ||
		    app_pid == PID_LS_FG_MISS) {
			*bar = AXUIElementCreateApplication(app_pid);
			return kAXErrorSuccess;
		}
		return kAXErrorAttributeUnsupported;
	}
	*bar = AXUIElementCreateApplication(atomic_load(&g_reported_owner));
	return kAXErrorSuccess;
}

static AXError
count_children(AXUIElementRef bar, CFStringRef attr, CFIndex *count)
{
	pid_t bar_pid = 0;

	CHECK(bar && CFEqual(attr, kAXChildrenAttribute));
	if (atomic_load(&g_mock_discover)) {
		CHECK(AXUIElementGetPid(bar, &bar_pid) == kAXErrorSuccess);
		*count = (bar_pid == PID_LS_FG_HIT ||
		          bar_pid == PID_LS_UI_HIT ||
		          bar_pid == PID_LS_FALLBACK_HIT) ?
		                 1 :
		                 0;
		return kAXErrorSuccess;
	}
	*count = atomic_load(&g_probes) > atomic_load(&g_empty_probes);
	return kAXErrorSuccess;
}

static int
test_client(const char *path)
{
	CHECK(path && *path);
	if (atomic_load(&g_mock_discover))
		return 1;
	return atomic_load(&g_client);
}

static int
test_notif(const char *path)
{
	CHECK(path && *path);
	return atomic_load(&g_notif);
}

static void
mock_image_owners(CFMutableSetRef out)
{
	int p1 = PID_IMG_SCENE, p2 = PID_IMG_INELIG;
	CFNumberRef n1, n2;

	if (!atomic_load(&g_mock_discover))
		return;
	n1 = CFNumberCreate(NULL, kCFNumberIntType, &p1);
	n2 = CFNumberCreate(NULL, kCFNumberIntType, &p2);
	CFSetAddValue(out, n1);
	CFSetAddValue(out, n2);
	CFRelease(n1);
	CFRelease(n2);
}

static CFMutableDictionaryRef
make_win_dict(int pid, int layer)
{
	CFMutableDictionaryRef d = CFDictionaryCreateMutable(
		NULL, 2, &kCFTypeDictionaryKeyCallBacks,
		&kCFTypeDictionaryValueCallBacks);
	CFNumberRef pn = CFNumberCreate(NULL, kCFNumberIntType, &pid);
	CFNumberRef ln = CFNumberCreate(NULL, kCFNumberIntType, &layer);

	CFDictionarySetValue(d, kCGWindowOwnerPID, pn);
	CFDictionarySetValue(d, kCGWindowLayer, ln);
	CFRelease(pn);
	CFRelease(ln);
	return d;
}

static CFArrayRef
mock_window_list(CGWindowListOption options, CGWindowID window)
{
	static const struct {
		int pid;
		int layer;
	} wins[] = {
		{ PID_WIN_ELIG, 25 },        { PID_WIN_WS, 25 },
		{ PID_WIN_PANEL, 25 },       { PID_WIN_APPEX, 25 },
		{ PID_WIN_OTHER_LAYER, 24 },
	};
	CFMutableArrayRef arr;
	size_t i;

	(void)options;
	(void)window;
	if (!atomic_load(&g_mock_discover)) {
		if (atomic_load(&g_notif) == 2) {
			/* Simulate layer-25 window match for self. */
			CFMutableDictionaryRef w = make_win_dict(getpid(), 25);

			arr = CFArrayCreateMutable(NULL, 1,
			                           &kCFTypeArrayCallBacks);
			CFArrayAppendValue(arr, w);
			CFRelease(w);
			return arr;
		}
		return NULL;
	}
	arr = CFArrayCreateMutable(NULL, (CFIndex)TEST_LEN(wins),
	                           &kCFTypeArrayCallBacks);
	for (i = 0; i < TEST_LEN(wins); i++) {
		CFMutableDictionaryRef w =
			make_win_dict(wins[i].pid, wins[i].layer);

		CFArrayAppendValue(arr, w);
		CFRelease(w);
	}
	return arr;
}

#define mkd_status_client_image test_client
#define mkd_notification_owner_image test_notif
#define mkd_status_image_owners mock_image_owners
#define proc_pidinfo mock_proc_pidinfo
#define proc_pidpath mock_proc_pidpath
#define AXIsProcessTrusted mock_trusted
#define AXUIElementSetMessagingTimeout set_timeout
#define AXUIElementCopyAttributeValue copy_extras
#define AXUIElementGetAttributeValueCount count_children
#define CGWindowListCopyWindowInfo mock_window_list
#include "../src/panel/status-discovery.c"
#undef proc_pidinfo
#undef proc_pidpath

static int
finished(void *unused)
{
	(void)unused;
	return completed;
}

static int
probe_for(pid_t pid, int accessory)
{
	completed = 0;
	found = -1;
	atomic_store(&g_probes, 0);
	atomic_store(&g_timeouts, 0);
	mkd_status_probe_launch(pid, accessory, ^(int result) {
	  CHECK(pthread_main_np() && !completed);
	  completed = 1;
	  found = result;
	  test_runloop_signal();
	});
	CHECK(!completed && test_drain_runloop_until(finished, NULL, 3));
	CHECK(atomic_load(&g_timeouts) == 2 * atomic_load(&g_probes));
	return found;
}

/* Mock LaunchServices table for mkd_status_discover(). */
static CFArrayRef
mock_ls_apps(int sess)
{
	static const int pids[] = {
		PID_LS_FG_HIT,     PID_LS_UI_HIT,       PID_LS_BG_SKIP,
		PID_LS_DOCK_SKIP,  PID_LS_HOSTED_SKIP,  PID_LS_FG_MISS,
		PID_LS_APPEX_SKIP, PID_LS_FALLBACK_HIT, 0
	};
	CFMutableArrayRef arr =
		CFArrayCreateMutable(NULL, 16, &kCFTypeArrayCallBacks);
	size_t i;
	int self = getpid();
	CFNumberRef sn = CFNumberCreate(NULL, kCFNumberIntType, &self);

	(void)sess;
	CFArrayAppendValue(arr, sn);
	CFRelease(sn);
	for (i = 0; pids[i]; i++) {
		CFNumberRef n =
			CFNumberCreate(NULL, kCFNumberIntType, &pids[i]);

		CFArrayAppendValue(arr, n);
		CFRelease(n);
	}
	return arr;
}

static CFDictionaryRef
mock_ls_info(int sess, CFTypeRef asn, CFArrayRef keys)
{
	int pid = 0;
	CFMutableDictionaryRef d;
	CFNumberRef pn;

	(void)sess;
	CHECK(cf_int(asn, &pid));
	/* Force fallback path (ls.info(-2, asn, NULL)) for
	 * PID_LS_FALLBACK_HIT. */
	if (pid == PID_LS_FALLBACK_HIT && keys != NULL)
		return NULL;
	d = CFDictionaryCreateMutable(NULL, 4, &kCFTypeDictionaryKeyCallBacks,
	                              &kCFTypeDictionaryValueCallBacks);
	pn = CFNumberCreate(NULL, kCFNumberIntType, &pid);
	CFDictionarySetValue(d, ls.k_pid, pn);
	CFRelease(pn);
	if (pid == PID_LS_UI_HIT)
		CFDictionarySetValue(d, ls.k_type, ls.k_ui);
	else if (pid == PID_LS_BG_SKIP)
		CFDictionarySetValue(d, ls.k_type, CFSTR("BackgroundOnly"));
	else
		CFDictionarySetValue(d, ls.k_type, ls.k_fg);
	if (pid == PID_LS_DOCK_SKIP)
		CFDictionarySetValue(d, kCFBundleIdentifierKey,
		                     CFSTR("com.apple.dock"));
	else
		CFDictionarySetValue(d, kCFBundleIdentifierKey,
		                     CFSTR("org.example.mock"));
	return d;
}

static int
set_has_pid(CFSetRef s, int pid)
{
	CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &pid);
	int ok = CFSetContainsValue(s, n);

	CFRelease(n);
	return ok;
}

static void
test_discover(void)
{
	CFArrayRef (*orig_apps)(int);
	CFDictionaryRef (*orig_info)(int, CFTypeRef, CFArrayRef);
	CFStringRef orig_pid, orig_type, orig_fg, orig_ui;
	CFArrayRef orig_fk;
	int orig_ok, hosted_pid = PID_LS_HOSTED_SKIP;
	CFMutableSetRef hosted;
	CFNumberRef hn;
	CFSetRef res;

	(void)ls_init();
	orig_apps = ls.apps;
	orig_info = ls.info;
	orig_pid = ls.k_pid;
	orig_type = ls.k_type;
	orig_fg = ls.k_fg;
	orig_ui = ls.k_ui;
	orig_fk = ls.fk;
	orig_ok = ls.ok;

	ls.apps = mock_ls_apps;
	ls.info = mock_ls_info;
	if (!ls.k_pid)
		ls.k_pid = CFSTR("pid");
	if (!ls.k_type)
		ls.k_type = CFSTR("type");
	if (!ls.k_fg)
		ls.k_fg = CFSTR("Foreground");
	if (!ls.k_ui)
		ls.k_ui = CFSTR("UIElement");
	if (!ls.fk)
		ls.fk = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	ls.ok = 1;

	atomic_store(&g_mock_discover, 1);
	atomic_store(&g_trusted, 1);
	atomic_store(&g_ax_queried_mask, 0);

	hosted = CFSetCreateMutable(NULL, 1, &kCFTypeSetCallBacks);
	hn = CFNumberCreate(NULL, kCFNumberIntType, &hosted_pid);
	CFSetAddValue(hosted, hn);
	CFRelease(hn);

	res = mkd_status_discover(hosted);
	CHECK(res != NULL);
	/* Included: layer-25 eligible, image scene client, LS fg/ui/fallback.
	 */
	CHECK(set_has_pid(res, PID_WIN_ELIG));
	CHECK(set_has_pid(res, PID_IMG_SCENE));
	CHECK(set_has_pid(res, PID_LS_FG_HIT));
	CHECK(set_has_pid(res, PID_LS_UI_HIT));
	CHECK(set_has_pid(res, PID_LS_FALLBACK_HIT));
	/* Excluded: ineligible procs, non-25 layer, bg/dock/hosted/miss/self.
	 */
	CHECK(!set_has_pid(res, PID_WIN_WS));
	CHECK(!set_has_pid(res, PID_WIN_PANEL));
	CHECK(!set_has_pid(res, PID_WIN_APPEX));
	CHECK(!set_has_pid(res, PID_WIN_OTHER_LAYER));
	CHECK(!set_has_pid(res, PID_IMG_INELIG));
	CHECK(!set_has_pid(res, PID_LS_BG_SKIP));
	CHECK(!set_has_pid(res, PID_LS_DOCK_SKIP));
	CHECK(!set_has_pid(res, PID_LS_HOSTED_SKIP));
	CHECK(!set_has_pid(res, PID_LS_FG_MISS));
	CHECK(!set_has_pid(res, PID_LS_APPEX_SKIP));
	CHECK(!set_has_pid(res, getpid()));
	CHECK(CFSetGetCount(res) == 5);
	/* Hosted PID was skipped before AX query; scene client was poked. */
	CHECK((atomic_load(&g_ax_queried_mask) & (1 << 0)) == 0);
	CHECK((atomic_load(&g_ax_queried_mask) & (1 << 1)) != 0);
	CFRelease(res);

	/* Untrusted AX skips LaunchServices AX probing but keeps win + image.
	 */
	atomic_store(&g_trusted, 0);
	res = mkd_status_discover(hosted);
	CHECK(res != NULL && CFSetGetCount(res) == 2);
	CHECK(set_has_pid(res, PID_WIN_ELIG) &&
	      set_has_pid(res, PID_IMG_SCENE));
	CFRelease(res);

	CFRelease(hosted);
	atomic_store(&g_mock_discover, 0);
	atomic_store(&g_trusted, 1);

	ls.apps = orig_apps;
	ls.info = orig_info;
	ls.k_pid = orig_pid;
	ls.k_type = orig_type;
	ls.k_fg = orig_fg;
	ls.k_ui = orig_ui;
	ls.fk = orig_fk;
	ls.ok = orig_ok;
}

int
test_status_discovery(void)
{
	static const unsigned zero_delays[4] = { 0, 0, 0, 0 };
	static const unsigned fast_delays[4] = { 0, 1, 1, 0 };

	/* 1. Zero-delay table {0,0,0,0}: single-shot 0ms path. */
	mkd_status_discovery_set_delays_for_test(zero_delays);
	atomic_store(&g_reported_owner, getpid());
	atomic_store(&g_empty_probes, 0);
	CHECK(probe_for(getpid(), 1) == 1 && atomic_load(&g_probes) == 1);
	atomic_store(&g_empty_probes, 1);
	CHECK(probe_for(getpid(), 1) == 0 && atomic_load(&g_probes) == 1);

	/* 2. Fast retry table {0,1,1,0}: all 5 probe_launch branches in <=2ms.
	 */
	mkd_status_discovery_set_delays_for_test(fast_delays);

	/* Branch A: immediate hit on attempt 1 (accessory=0 and accessory=1).
	 */
	atomic_store(&g_empty_probes, 0);
	CHECK(probe_for(getpid(), 0) == 1 && atomic_load(&g_probes) == 1);
	CHECK(probe_for(getpid(), 1) == 1 && atomic_load(&g_probes) == 1);

	/* Branch B: hit on 2nd attempt (retry #1). */
	atomic_store(&g_empty_probes, 1);
	CHECK(probe_for(getpid(), 1) == 1 && atomic_load(&g_probes) == 2);
	CHECK(probe_for(getpid(), 0) == 0 && atomic_load(&g_probes) == 1);

	/* Branch C: hit on 3rd attempt (retry #2). */
	atomic_store(&g_empty_probes, 2);
	CHECK(probe_for(getpid(), 1) == 1 && atomic_load(&g_probes) == 3);

	/* Branch D: exhaustion (all 3 attempts miss). */
	atomic_store(&g_empty_probes, 10);
	CHECK(probe_for(getpid(), 1) == 0 && atomic_load(&g_probes) == 3);

	/* Branch E: PID dead / birth mismatch mid-flight / birth mismatch on
	 * final main-queue completion check. */
	atomic_store(&g_empty_probes, 0);
	atomic_store(&g_birth_mode, 1);
	CHECK(probe_for(getpid(), 1) == 0 && atomic_load(&g_probes) == 0);

	atomic_store(&g_empty_probes, 1);
	atomic_store(&g_birth_mode, 2);
	atomic_store(&g_birth_calls, 0);
	CHECK(probe_for(getpid(), 1) == 0 && atomic_load(&g_probes) == 1);

	atomic_store(&g_empty_probes, 0);
	atomic_store(&g_birth_mode, 3);
	atomic_store(&g_birth_calls, 0);
	CHECK(probe_for(getpid(), 1) == 0 && atomic_load(&g_probes) == 1);

	atomic_store(&g_birth_mode, 0);

	/* Owner identity mismatch, scene client, notification owner, layer-25
	 * window, and ineligible executable filtering. */
	atomic_store(&g_reported_owner, getppid());
	CHECK(probe_for(getpid(), 0) == 0 && atomic_load(&g_probes) == 1);

	atomic_store(&g_client, 1);
	CHECK(probe_for(getpid(), 0) == 1 && atomic_load(&g_probes) == 1);
	atomic_store(&g_client, 0);

	atomic_store(&g_notif, 1);
	CHECK(probe_for(getpid(), 0) == 1 && atomic_load(&g_probes) == 0);
	atomic_store(&g_notif, 2);
	CHECK(probe_for(getpid(), 0) == 1 && atomic_load(&g_probes) == 0);
	atomic_store(&g_notif, 0);

	CHECK(probe_for(PID_WIN_WS, 0) == 0 && atomic_load(&g_probes) == 0);
	CHECK(probe_for(PID_WIN_PANEL, 0) == 0 && atomic_load(&g_probes) == 0);
	CHECK(probe_for(PID_WIN_APPEX, 0) == 0 && atomic_load(&g_probes) == 0);

	/* Ineligible accessory processes reject synchronously without timers
	 * or retries. */
	CHECK(!mkd_status_probe_eligible(PID_WIN_WS));
	CHECK(!mkd_status_probe_eligible(PID_WIN_PANEL));
	CHECK(!mkd_status_probe_eligible(PID_WIN_APPEX));
	CHECK(!mkd_status_probe_eligible(PID_WIN_XPC));
	CHECK(mkd_status_probe_eligible(PID_WIN_ELIG));
	atomic_store(&g_pidpath_calls, 0);
	CHECK(probe_for(PID_WIN_APPEX, 1) == 0 &&
	      atomic_load(&g_pidpath_calls) == 1 &&
	      atomic_load(&g_probes) == 0);
	atomic_store(&g_pidpath_calls, 0);
	CHECK(probe_for(PID_WIN_XPC, 1) == 0 &&
	      atomic_load(&g_pidpath_calls) == 1 &&
	      atomic_load(&g_probes) == 0);

	/* Cancelling a delayed probe drops the timer before any probe runs. */
	{
		static const unsigned slow_delays[3] = { 500, 500, 0 };
		__block int c1 = 0, r1 = -1, c2 = 0, r2 = -1;

		mkd_status_discovery_set_delays_for_test(slow_delays);
		atomic_store(&g_pidpath_calls, 0);
		CHECK(probe_for(PID_WIN_XPC, 1) == 0 &&
		      atomic_load(&g_pidpath_calls) == 1 &&
		      atomic_load(&g_probes) == 0);
		atomic_store(&g_probes, 0);
		mkd_status_probe_launch(getpid(), 1, ^(int res) {
		  CHECK(pthread_main_np());
		  c1++;
		  r1 = res;
		});
		mkd_status_probe_cancel(getpid());
		CHECK(c1 == 1 && r1 == 0 && atomic_load(&g_probes) == 0);

		c1 = 0;
		r1 = -1;
		mkd_status_probe_launch(getpid(), 1, ^(int res) {
		  c1++;
		  r1 = res;
		});
		mkd_status_probe_launch(PID_WIN_ELIG, 1, ^(int res) {
		  c2++;
		  r2 = res;
		});
		mkd_status_probe_cancel_all();
		CHECK(c1 == 1 && r1 == 0 && c2 == 1 && r2 == 0 &&
		      atomic_load(&g_probes) == 0);
		mkd_status_discovery_set_delays_for_test(fast_delays);
	}

	/* 3. Unit tests for mkd_status_discover(). */
	test_discover();

	mkd_status_discovery_set_delays_for_test(NULL);
	puts("PASS: fast zero/retry probe_launch FSM, owner identity and "
	     "mkd_status_discover");
	return 0;
}
