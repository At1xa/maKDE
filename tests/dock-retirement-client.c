#define TEST_APPKIT
#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include "helpers.h"

#include "../src/objc.h"

extern char **environ;
extern AXError _AXUIElementGetWindow(AXUIElementRef, CGWindowID *);

static volatile sig_atomic_t stop_requested;

struct launch_wait {
	const pid_t *prior;
	size_t prior_count;
	const char *probe_path;
	const char *probe_real;
	id *app;
	pid_t *pid;
	AXUIElementRef *window;
	CGWindowID *wid;
};

struct state_wait {
	AXUIElementRef window;
	CGWindowID wid;
};

struct exit_fs_wait {
	AXUIElementRef window;
	CFAbsoluteTime last_try;
};

static void
on_stop_signal(int sig)
{
	(void)sig;
	stop_requested = 1;
}

static void
install_signals(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_stop_signal;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
}

static int
wait_for(double seconds, int (*done)(void *), void *ctx, int check_stop)
{
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + seconds;

	for (;;) {
		void *pool = objc_autoreleasePoolPush();
		int ok = done(ctx);

		if (ok || (check_stop && stop_requested) ||
		    CFAbsoluteTimeGetCurrent() >= deadline) {
			objc_autoreleasePoolPop(pool);
			return ok;
		}
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
		objc_autoreleasePoolPop(pool);
	}
}

static int
onscreen(CGWindowID wid)
{
	CFArrayRef list;
	CFBooleanRef v;
	int result = 0;

	if (!wid)
		return 0;
	list = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,
	                                  wid);
	if (list && CFArrayGetCount(list)) {
		v = CFDictionaryGetValue(CFArrayGetValueAtIndex(list, 0),
		                         kCGWindowIsOnscreen);
		result = v && CFBooleanGetValue(v);
	}
	if (list)
		CFRelease(list);
	return result;
}

static int
str_ends_with(const char *s, const char *suffix)
{
	size_t slen, tlen;

	if (!s || !suffix)
		return 0;
	slen = strlen(s);
	tlen = strlen(suffix);
	return slen >= tlen && strcmp(s + slen - tlen, suffix) == 0;
}

static int
ax_bool_attr(AXUIElementRef element, CFStringRef attr)
{
	CFTypeRef value = NULL;
	int yes;

	if (AXUIElementCopyAttributeValue(element, attr, &value) !=
	            kAXErrorSuccess ||
	    !value)
		return 0;
	yes = CFGetTypeID(value) == CFBooleanGetTypeID() &&
	      CFBooleanGetValue((CFBooleanRef)value);
	CFRelease(value);
	return yes;
}

static int
ax_string_attr(AXUIElementRef element, CFStringRef attr, char *buf, size_t cap)
{
	CFTypeRef value = NULL;
	int ok = 0;

	if (AXUIElementCopyAttributeValue(element, attr, &value) !=
	            kAXErrorSuccess ||
	    !value)
		return 0;
	if (CFGetTypeID(value) == CFStringGetTypeID())
		ok = CFStringGetCString((CFStringRef)value, buf, (CFIndex)cap,
		                        kCFStringEncodingUTF8);
	CFRelease(value);
	return ok;
}

static int
ax_button_has_size(AXUIElementRef win, CFStringRef attr)
{
	CFTypeRef btn = NULL, sz = NULL;
	CGSize extent = CGSizeZero;
	int ok = 0;

	if (AXUIElementCopyAttributeValue(win, attr, &btn) ==
	            kAXErrorSuccess &&
	    btn) {
		if (AXUIElementCopyAttributeValue((AXUIElementRef)btn,
		                                  kAXSizeAttribute,
		                                  &sz) == kAXErrorSuccess &&
		    sz) {
			ok = AXValueGetValue((AXValueRef)sz,
			                     kAXValueCGSizeType, &extent) &&
			     extent.width > 0 && extent.height > 0;
			CFRelease(sz);
		}
		CFRelease(btn);
	}
	return ok;
}

static int
pid_in_list(pid_t pid, const pid_t *list, size_t count)
{
	size_t i;

	for (i = 0; i < count; i++) {
		if (list[i] == pid)
			return 1;
	}
	return 0;
}

static int
probe_window_score(AXUIElementRef win, const char *probe_path,
                   const char *probe_real)
{
	char doc[PATH_MAX * 2], title[256];

	if (ax_string_attr(win, kAXDocumentAttribute, doc, sizeof(doc)) &&
	    doc[0]) {
		if (str_ends_with(doc, probe_path) ||
		    (probe_real[0] && str_ends_with(doc, probe_real)))
			return 2;
		if (str_ends_with(doc, "/probe.txt"))
			return 1;
		return 0;
	}
	if (ax_string_attr(win, kAXTitleAttribute, title, sizeof(title)) &&
	    title[0]) {
		if (!strcmp(title, "probe.txt") || !strcmp(title, "probe"))
			return 1;
	}
	return 0;
}

static int
find_launched_textedit(void *ctx)
{
	struct launch_wait *w = ctx;
	id running = MSG1(id, CLS("NSRunningApplication"),
	                  "runningApplicationsWithBundleIdentifier:", id,
	                  STR("com.apple.TextEdit"));
	unsigned long i, n = mak4_count(running);

	if (*w->pid <= 0) {
		for (i = 0; i < n; i++) {
			id candidate = mak4_at(running, i);
			pid_t pid = MSG(int, candidate, "processIdentifier");

			if (pid > 0 &&
			    !pid_in_list(pid, w->prior, w->prior_count)) {
				CFRetain(candidate);
				*w->app = candidate;
				*w->pid = pid;
				break;
			}
		}
	}
	if (*w->pid <= 0)
		return 0;
	{
		AXUIElementRef app_el = AXUIElementCreateApplication(*w->pid);
		CFTypeRef windows = NULL;
		AXUIElementRef best = NULL;
		CGWindowID best_wid = 0;
		int best_score = 0;

		if (AXUIElementCopyAttributeValue(app_el, kAXWindowsAttribute,
		                                  &windows) ==
		            kAXErrorSuccess &&
		    windows && CFGetTypeID(windows) == CFArrayGetTypeID()) {
			CFIndex j,
				count = CFArrayGetCount((CFArrayRef)windows);

			for (j = 0; j < count; j++) {
				AXUIElementRef win =
					(AXUIElementRef)CFArrayGetValueAtIndex(
						(CFArrayRef)windows, j);
				CGWindowID wid = 0;
				int score = probe_window_score(
					win, w->probe_path, w->probe_real);

				if (score > best_score &&
				    _AXUIElementGetWindow(win, &wid) ==
				            kAXErrorSuccess &&
				    wid != 0) {
					if (best)
						CFRelease(best);
					best = (AXUIElementRef)CFRetain(win);
					best_wid = wid;
					best_score = score;
				}
			}
		}
		if (windows)
			CFRelease(windows);
		CFRelease(app_el);
		if (best) {
			*w->window = best;
			*w->wid = best_wid;
			return 1;
		}
	}
	return 0;
}

static int
wait_onscreen(void *ctx)
{
	return onscreen(*(CGWindowID *)ctx);
}

static int
wait_minimized(void *ctx)
{
	struct state_wait *w = ctx;

	return !onscreen(w->wid) &&
	       ax_bool_attr(w->window, kAXMinimizedAttribute);
}

static int
wait_restored(void *ctx)
{
	struct state_wait *w = ctx;

	return onscreen(w->wid) &&
	       !ax_bool_attr(w->window, kAXMinimizedAttribute) &&
	       ax_button_has_size(w->window, kAXMinimizeButtonAttribute);
}

static int
front_is_pid(void *ctx)
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id front = MSG(id, ws, "frontmostApplication");

	return front && MSG(int, front, "processIdentifier") == *(pid_t *)ctx;
}

static int
ax_enter_fullscreen(void *ctx)
{
	AXUIElementRef win = *(AXUIElementRef *)ctx;

	if (ax_bool_attr(win, CFSTR("AXFullScreen")))
		return 1;
	return AXUIElementSetAttributeValue(win, CFSTR("AXFullScreen"),
	                                    kCFBooleanTrue) == kAXErrorSuccess;
}

static int
wait_fullscreen_on(void *ctx)
{
	return ax_bool_attr(*(AXUIElementRef *)ctx, CFSTR("AXFullScreen"));
}

static int
wait_fullscreen_off(void *ctx)
{
	struct exit_fs_wait *w = ctx;
	CFAbsoluteTime now;

	if (!ax_bool_attr(w->window, CFSTR("AXFullScreen")))
		return 1;
	now = CFAbsoluteTimeGetCurrent();
	if (now - w->last_try >= 0.5) {
		AXUIElementSetAttributeValue(w->window, CFSTR("AXFullScreen"),
		                             kCFBooleanFalse);
		w->last_try = now;
	}
	return !ax_bool_attr(w->window, CFSTR("AXFullScreen"));
}

static int
spawn_open_textedit(const char *probe_path)
{
	char *args[7];
	pid_t child;

	args[0] = "open";
	args[1] = "-g";
	args[2] = "-n";
	args[3] = "-a";
	args[4] = "/System/Applications/TextEdit.app";
	args[5] = (char *)probe_path;
	args[6] = NULL;
	if (posix_spawn(&child, "/usr/bin/open", NULL, NULL, args, environ) !=
	    0)
		return 0;
	return test_wait_pid(child) == 0;
}

static void
terminate_pid(pid_t pid)
{
	CFAbsoluteTime deadline;

	if (pid <= 0)
		return;
	if (kill(pid, SIGTERM) != 0 && errno == ESRCH)
		return;
	deadline = CFAbsoluteTimeGetCurrent() + 2.0;
	while (CFAbsoluteTimeGetCurrent() < deadline) {
		if (kill(pid, 0) != 0 && errno == ESRCH)
			return;
		poll(NULL, 0, 20);
	}
	if (kill(pid, SIGKILL) == 0) {
		deadline = CFAbsoluteTimeGetCurrent() + 0.5;
		while (CFAbsoluteTimeGetCurrent() < deadline) {
			if (kill(pid, 0) != 0 && errno == ESRCH)
				return;
			poll(NULL, 0, 20);
		}
	}
}

int
main(int argc, char **argv)
{
	void *pool;
	id ws, app, foreground = nil, te_app = nil, running;
	AXUIElementRef ax_win = NULL;
	CGWindowID cg_wid = 0;
	pid_t te_pid = 0;
	pid_t *prior = NULL;
	size_t prior_count = 0;
	unsigned long i, n;
	char dir[PATH_MAX] = "", probe_path[PATH_MAX] = "";
	char probe_real[PATH_MAX] = "";
	FILE *report = NULL;
	int minimizeonly, rc = 1;
	struct launch_wait lw;
	struct state_wait sw;

	pool = objc_autoreleasePoolPush();
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	if (argc == 2 && !strcmp(argv[1], "--foreground")) {
		printf("%d\n", MSG(int, MSG(id, ws, "frontmostApplication"),
		                   "processIdentifier"));
		objc_autoreleasePoolPop(pool);
		return 0;
	}
	minimizeonly = (argc == 3 || argc == 4) &&
	               !strcmp(argv[2], "--minimize-only");
	if ((argc != 2 && !minimizeonly) || !(report = fopen(argv[1], "w"))) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	install_signals();
	foreground =
		argc == 4 ?
			MSG1(id, CLS("NSRunningApplication"),
			     "runningApplicationWithProcessIdentifier:", int,
			     atoi(argv[3])) :
			MSG(id, ws, "frontmostApplication");
	if (foreground)
		CFRetain(foreground);

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, 2L);
	MSG(void, app, "finishLaunching");

	running = MSG1(id, CLS("NSRunningApplication"),
	               "runningApplicationsWithBundleIdentifier:", id,
	               STR("com.apple.TextEdit"));
	n = mak4_count(running);
	if (n > 0) {
		prior = malloc(n * sizeof(*prior));
		if (!prior)
			goto cleanup;
		for (i = 0; i < n; i++) {
			prior[prior_count++] = MSG(int, mak4_at(running, i),
			                           "processIdentifier");
		}
	}

	test_mkdtemp(dir, sizeof(dir), "mak4-dock-client");
	snprintf(probe_path, sizeof(probe_path), "%s/probe.txt", dir);
	test_write_text(probe_path, "");
	if (!realpath(probe_path, probe_real))
		probe_real[0] = '\0';
	if (!spawn_open_textedit(probe_path)) {
		fputs("Cannot launch TextEdit instance\n", stderr);
		goto cleanup;
	}

	lw.prior = prior;
	lw.prior_count = prior_count;
	lw.probe_path = probe_path;
	lw.probe_real = probe_real;
	lw.app = &te_app;
	lw.pid = &te_pid;
	lw.window = &ax_win;
	lw.wid = &cg_wid;
	if (!wait_for(5.0, find_launched_textedit, &lw, 1) || !ax_win ||
	    !cg_wid) {
		fputs("Cannot locate launched TextEdit window\n", stderr);
		goto cleanup;
	}
	wait_for(2.0, wait_onscreen, &cg_wid, 1);
	fprintf(report, "pid=%d\nstarted_onscreen=%d\n", (int)te_pid,
	        onscreen(cg_wid));
	fflush(report);

	sw.window = ax_win;
	sw.wid = cg_wid;
	AXUIElementSetAttributeValue(ax_win, kAXMinimizedAttribute,
	                             kCFBooleanTrue);
	wait_for(3.0, wait_minimized, &sw, 1);
	fprintf(report, "minimized=%d\nminimized_onscreen=%d\n",
	        ax_bool_attr(ax_win, kAXMinimizedAttribute), onscreen(cg_wid));
	fflush(report);

	AXUIElementSetAttributeValue(ax_win, kAXMinimizedAttribute,
	                             kCFBooleanFalse);
	wait_for(3.0, wait_restored, &sw, 1);
	fprintf(report,
	        "restored=%d\nrestored_onscreen=%d\nrestored_buttons=%d\n",
	        !ax_bool_attr(ax_win, kAXMinimizedAttribute), onscreen(cg_wid),
	        ax_button_has_size(ax_win, kAXMinimizeButtonAttribute));
	fflush(report);

	if (!minimizeonly && !stop_requested) {
		int fs_on = 0, win_ok = 0;

		MSG1(BOOL, te_app, "activateWithOptions:", unsigned long, 0UL);
		wait_for(2.0, front_is_pid, &te_pid, 1);
		AXUIElementPerformAction(ax_win, kAXRaiseAction);
		if (wait_for(1.0, ax_enter_fullscreen, &ax_win, 1))
			fs_on = wait_for(5.0, wait_fullscreen_on, &ax_win, 1);
		fprintf(report, "fullscreen=%d\n", fs_on);
		fflush(report);

		if (fs_on && !stop_requested) {
			CFAbsoluteTime settle =
				CFAbsoluteTimeGetCurrent() + 0.4;
			struct exit_fs_wait efw;

			while (!stop_requested &&
			       CFAbsoluteTimeGetCurrent() < settle)
				poll(NULL, 0, 20);
			efw.window = ax_win;
			efw.last_try = 0;
			win_ok = wait_for(5.0, wait_fullscreen_off, &efw, 1);
		}
		fprintf(report, "windowed=%d\n", win_ok);
		fflush(report);

		{
			CFAbsoluteTime deadline =
				CFAbsoluteTimeGetCurrent() + 30.0;

			while (!stop_requested &&
			       CFAbsoluteTimeGetCurrent() < deadline) {
				if (kill(te_pid, 0) != 0 && errno == ESRCH)
					break;
				poll(NULL, 0, 50);
			}
		}
	}
	rc = 0;

cleanup:
	if (ax_win) {
		if (ax_bool_attr(ax_win, CFSTR("AXFullScreen"))) {
			struct exit_fs_wait efw;

			efw.window = ax_win;
			efw.last_try = 0;
			wait_for(3.0, wait_fullscreen_off, &efw, 0);
		}
		CFRelease(ax_win);
	}
	terminate_pid(te_pid);
	if (te_app)
		CFRelease(te_app);
	if (foreground) {
		pid_t fg_pid = MSG(int, foreground, "processIdentifier");

		MSG1(BOOL, foreground, "activateWithOptions:", unsigned long,
		     0UL);
		wait_for(2.0, front_is_pid, &fg_pid, 0);
		CFRelease(foreground);
	}
	free(prior);
	if (dir[0])
		test_rmtree(dir);
	if (report)
		fclose(report);
	objc_autoreleasePoolPop(pool);
	return rc;
}
