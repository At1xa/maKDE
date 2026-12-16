#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <libproc.h>
#include <limits.h>
#include <math.h>
#include <spawn.h>

#include "../src/objc.h"

#include "../src/dock/fade-channel.h"
#include "../src/panel/space-reveal.h"

extern char **environ;

#define FAIL_TEST(msg)           \
        do {                     \
                err_msg = (msg); \
                goto cleanup;    \
        } while (0)

struct space_wait {
	int *entered;
	AXUIElementRef ax_window;
	unsigned long long *space;
};

struct window_wait {
	unsigned long long space;
	unsigned *window;
};

struct hidden_wait {
	unsigned window;
	double *y;
};

struct toolbar_wait {
	pid_t pid;
	AXUIElementRef ax_window;
	CGRect display;
	CGPoint *toolbar;
	CGPoint previous;
	unsigned stable;
};

struct textedit_app_wait {
	id *app;
};

struct probe_window_wait {
	const char *probe_path;
	const char *probe_real;
	id *app;
	pid_t *pid;
	AXUIElementRef *window;
};

struct runtime_wait {
	const char *root;
	pid_t pid;
	char *text;
	const char *err_msg;
	unsigned long publications;
	int ok;
};

struct exit_fs_wait {
	AXUIElementRef window;
	CFAbsoluteTime last_try;
};

struct close_wait {
	AXUIElementRef window;
	int pressed;
};

static void
pump_for(double seconds)
{
	test_pump_app_for(seconds);
}

static int
wait_for(double seconds, int (*done)(void *), void *ctx)
{
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + seconds;

	for (;;) {
		void *pool = objc_autoreleasePoolPush();
		int ok = done(ctx);

		if (ok || CFAbsoluteTimeGetCurrent() >= deadline) {
			objc_autoreleasePoolPop(pool);
			return ok;
		}
		pump_for(.01);
		objc_autoreleasePoolPop(pool);
	}
}

static char *
request(int message)
{
	CFMessagePortRef host;
	CFDataRef reply = NULL;
	char *text = NULL;
	CFIndex len;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.makde.panel.host"));
	if (!host)
		return NULL;
	if (CFMessagePortSendRequest(host, message, NULL, .2, .2,
	                             kCFRunLoopDefaultMode,
	                             &reply) == kCFMessagePortSuccess &&
	    reply) {
		len = CFDataGetLength(reply);
		text = malloc((size_t)len + 1);
		if (text) {
			memcpy(text, CFDataGetBytePtr(reply), (size_t)len);
			text[len] = '\0';
		}
	}
	if (reply)
		CFRelease(reply);
	CFRelease(host);
	return text;
}

static void
move_ptr(CGPoint point)
{
	CGEventRef previous = CGEventCreate(NULL), event;
	CGPoint old = CGEventGetLocation(previous);

	CFRelease(previous);
	event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, point,
	                                kCGMouseButtonLeft);
	CGEventSetIntegerValueField(event, kCGMouseEventDeltaX,
	                            (int64_t)(point.x - old.x));
	CGEventSetIntegerValueField(event, kCGMouseEventDeltaY,
	                            point.y == 0 ? -1 :
	                                           (int64_t)(point.y - old.y));
	CGEventPost(kCGHIDEventTap, event);
	CFRelease(event);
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
ax_window_is_fullscreen(AXUIElementRef window)
{
	return ax_bool_attr(window, CFSTR("AXFullScreen"));
}

static int
ax_window_is_gone(AXUIElementRef window)
{
	CFTypeRef role = NULL;
	AXError err =
		AXUIElementCopyAttributeValue(window, kAXRoleAttribute, &role);

	if (role)
		CFRelease(role);
	return err != kAXErrorSuccess;
}

static int
ax_enter_fullscreen(void *ctx)
{
	AXUIElementRef window = *(AXUIElementRef *)ctx;

	if (ax_window_is_fullscreen(window))
		return 1;
	return AXUIElementSetAttributeValue(window, CFSTR("AXFullScreen"),
	                                    kCFBooleanTrue) == kAXErrorSuccess;
}

static int
ax_exit_fullscreen_step(void *ctx)
{
	struct exit_fs_wait *w = ctx;
	CFAbsoluteTime now;

	if (!ax_window_is_fullscreen(w->window))
		return 1;
	now = CFAbsoluteTimeGetCurrent();
	if (now - w->last_try >= 0.5) {
		AXUIElementSetAttributeValue(w->window, CFSTR("AXFullScreen"),
		                             kCFBooleanFalse);
		w->last_try = now;
	}
	return !ax_window_is_fullscreen(w->window);
}

static int
ax_close_step(void *ctx)
{
	struct close_wait *w = ctx;
	CFTypeRef close_btn = NULL;

	if (ax_window_is_gone(w->window))
		return 1;
	if (!w->pressed &&
	    AXUIElementCopyAttributeValue(w->window, kAXCloseButtonAttribute,
	                                  &close_btn) == kAXErrorSuccess &&
	    close_btn) {
		if (AXUIElementPerformAction((AXUIElementRef)close_btn,
		                             kAXPressAction) ==
		    kAXErrorSuccess)
			w->pressed = 1;
		CFRelease(close_btn);
	}
	return ax_window_is_gone(w->window);
}

static int
app_is_terminated(void *ctx)
{
	return MSG(BOOL, (id)ctx, "isTerminated") != NO;
}

static int
check_ax_window(AXUIElementRef window, CGPoint *toolbar, pid_t owner)
{
	CFTypeRef button = NULL, position = NULL, size = NULL;
	CGPoint point;
	CGSize extent;
	int located;

	if (!ax_window_is_fullscreen(window))
		return 0;
	AXUIElementCopyAttributeValue(window, kAXCloseButtonAttribute,
	                              &button);
	if (button) {
		AXUIElementCopyAttributeValue((AXUIElementRef)button,
		                              kAXPositionAttribute, &position);
		AXUIElementCopyAttributeValue((AXUIElementRef)button,
		                              kAXSizeAttribute, &size);
		CFRelease(button);
	}
	located = position && size &&
	          AXValueGetValue((AXValueRef)position, kAXValueCGPointType,
	                          &point) &&
	          AXValueGetValue((AXValueRef)size, kAXValueCGSizeType,
	                          &extent) &&
	          extent.width > 0 && extent.height > 0;
	if (position)
		CFRelease(position);
	if (size)
		CFRelease(size);
	if (located || !owner) {
		if (located)
			*toolbar = CGPointMake(point.x + extent.width / 2,
			                       point.y + extent.height / 2);
		return 1;
	}
	return 0;
}

static int
candidate_is_fullscreen(id candidate, CGPoint *toolbar, pid_t owner)
{
	pid_t pid = MSG(int, candidate, "processIdentifier");
	AXUIElementRef app;
	CFTypeRef windows = NULL, focused = NULL;
	CFIndex i, n;
	int found = 0;

	if (owner && pid != owner)
		return 0;
	app = AXUIElementCreateApplication(pid);
	AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, &windows);
	AXUIElementCopyAttributeValue(app, kAXFocusedWindowAttribute,
	                              &focused);
	CFRelease(app);
	if (focused) {
		if (check_ax_window((AXUIElementRef)focused, toolbar, owner))
			found = 1;
	}
	if (!found && windows && CFGetTypeID(windows) == CFArrayGetTypeID()) {
		n = CFArrayGetCount((CFArrayRef)windows);
		for (i = 0; i < n; i++) {
			CFTypeRef entry =
				CFArrayGetValueAtIndex((CFArrayRef)windows, i);

			if (focused && CFEqual(entry, focused))
				continue;
			if (check_ax_window((AXUIElementRef)entry, toolbar,
			                    owner)) {
				found = 1;
				break;
			}
		}
	}
	if (focused)
		CFRelease(focused);
	if (windows)
		CFRelease(windows);
	return found;
}

static id
fullscreen_app(CGPoint *toolbar, pid_t owner)
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id front = MSG(id, ws, "frontmostApplication");
	id apps = MSG(id, ws, "runningApplications");
	unsigned long i, n;

	if (front && candidate_is_fullscreen(front, toolbar, owner))
		return front;
	n = mkd_count(apps);
	for (i = 0; i < n; i++) {
		id candidate = mkd_at(apps, i);

		if (candidate == front)
			continue;
		if (candidate_is_fullscreen(candidate, toolbar, owner))
			return candidate;
	}
	return nil;
}

static int
sample(unsigned window, double *y)
{
	CFArrayRef windows;
	CFIndex i, n;
	int onscreen = 0;

	windows = CGWindowListCopyWindowInfo(
		kCGWindowListOptionIncludingWindow, window);
	if (!windows)
		return 0;
	n = CFArrayGetCount(windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef entry = CFArrayGetValueAtIndex(windows, i);
		CFNumberRef num = CFDictionaryGetValue(entry, kCGWindowNumber);
		CFDictionaryRef bdict;
		CFBooleanRef on;
		CGRect bounds;
		unsigned wid = 0;

		if (!num || !CFNumberGetValue(num, kCFNumberIntType, &wid) ||
		    wid != window)
			continue;
		bdict = CFDictionaryGetValue(entry, kCGWindowBounds);
		if (!bdict ||
		    !CGRectMakeWithDictionaryRepresentation(bdict, &bounds))
			break;
		*y = bounds.origin.y;
		on = CFDictionaryGetValue(entry, kCGWindowIsOnscreen);
		onscreen = on && CFBooleanGetValue(on);
		break;
	}
	CFRelease(windows);
	return onscreen;
}

static unsigned long
parse_number(const char *status, const char *name)
{
	const char *p;

	if (!status)
		return 0;
	p = strstr(status, name);
	return p ? strtoul(p + strlen(name), NULL, 10) : 0;
}

static int
parse_fullscreen_status(const char *status, int *visible_out, double *pose_out,
                        CGRect *frame_out, unsigned long long *wall_out)
{
	char *copy, *line, *save = NULL;
	int found = 0;

	if (!status || !(copy = strdup(status)))
		return 0;
	for (line = strtok_r(copy, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		const char *p;
		double fx = 0, fy = 0, fw = 0, fh = 0, pose = -1.0;
		int vis = -1;
		unsigned long long wall = 0;

		if (!strstr(line, "onSpace=1 fullscreen=1"))
			continue;
		if ((p = strstr(line, "visible=")))
			vis = atoi(p + 8);
		if ((p = strstr(line, "wall=")))
			wall = strtoull(p + 5, NULL, 10);
		if ((p = strstr(line, "frame=")) &&
		    sscanf(p + 6, "{{%lf, %lf}, {%lf, %lf}}", &fx, &fy, &fw,
		           &fh) == 4 &&
		    frame_out)
			*frame_out = CGRectMake(fx, fy, fw, fh);
		if ((p = strstr(line, "pose=")))
			pose = strtod(p + 5, NULL);
		if (visible_out)
			*visible_out = vis;
		if (pose_out)
			*pose_out = pose;
		if (wall_out)
			*wall_out = wall;
		found = 1;
		break;
	}
	free(copy);
	return found;
}

static int
front_is_pid(void *ctx)
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id front = MSG(id, ws, "frontmostApplication");

	return front && MSG(int, front, "processIdentifier") == *(pid_t *)ctx;
}

static int
panel_on_fullscreen_space(void *ctx)
{
	struct space_wait *w = ctx;
	char *text, *line, *save = NULL;

	if (w->ax_window && !*w->entered &&
	    ax_window_is_fullscreen(w->ax_window))
		*w->entered = 1;
	if (!*w->entered)
		return 0;
	text = request(1);
	if (!text)
		return 0;
	for (line = strtok_r(text, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		if (strstr(line, "onSpace=1 fullscreen=1"))
			sscanf(line, " display=%*u space=%llu", w->space);
	}
	free(text);
	return *w->space != 0;
}

static int
window_found_on_space(void *ctx)
{
	struct window_wait *w = ctx;
	char text[65536], *line, *save = NULL;

	if (!mkd_fade_channel_read(text, sizeof(text), NULL))
		return 0;
	for (line = strtok_r(text, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		unsigned candidate;
		unsigned long long parent;

		if (sscanf(line, "%u %llu", &candidate, &parent) == 2 &&
		    parent == w->space && !*w->window)
			*w->window = candidate;
	}
	return *w->window != 0;
}

static int
window_is_hidden(void *ctx)
{
	struct hidden_wait *w = ctx;

	return !sample(w->window, w->y);
}

static int
toolbar_is_stable(void *ctx)
{
	struct toolbar_wait *w = ctx;
	int ok = (w->ax_window &&
	          check_ax_window(w->ax_window, w->toolbar, w->pid)) ||
	         fullscreen_app(w->toolbar, w->pid) != nil;

	if (!ok) {
		w->stable = 0;
		w->previous = CGPointMake(NAN, NAN);
		return 0;
	}
	w->stable =
		CGRectContainsPoint(w->display, *w->toolbar) &&
				CGPointEqualToPoint(w->previous, *w->toolbar) ?
			w->stable + 1 :
			0;
	w->previous = *w->toolbar;
	return w->stable >= 10;
}

static int
spawn_open_textedit(const char *probe_path)
{
	char *args[5];
	pid_t child;

	args[0] = "open";
	args[1] = "-a";
	args[2] = "/System/Applications/TextEdit.app";
	args[3] = (char *)probe_path;
	args[4] = NULL;
	if (posix_spawn(&child, "/usr/bin/open", NULL, NULL, args, environ) !=
	    0)
		return 0;
	return test_wait_pid(child) == 0;
}

static int
textedit_app_found(void *ctx)
{
	struct textedit_app_wait *w = ctx;
	id running = MSG1(id, CLS("NSRunningApplication"),
	                  "runningApplicationsWithBundleIdentifier:", id,
	                  STR("com.apple.TextEdit"));
	id first;

	if (!running || mkd_count(running) == 0)
		return 0;
	first = mkd_at(running, 0);
	CFRetain(first);
	*w->app = first;
	return 1;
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
probe_window_found(void *ctx)
{
	struct probe_window_wait *w = ctx;
	id running = MSG1(id, CLS("NSRunningApplication"),
	                  "runningApplicationsWithBundleIdentifier:", id,
	                  STR("com.apple.TextEdit"));
	unsigned long i, n = mkd_count(running);
	AXUIElementRef best = NULL;
	id best_app = nil;
	int best_score = 0;

	for (i = 0; i < n; i++) {
		id candidate = mkd_at(running, i);
		pid_t pid = MSG(int, candidate, "processIdentifier");
		AXUIElementRef app_el = AXUIElementCreateApplication(pid);
		CFTypeRef windows = NULL;
		CFIndex j, count;

		if (AXUIElementCopyAttributeValue(app_el, kAXWindowsAttribute,
		                                  &windows) ==
		            kAXErrorSuccess &&
		    windows && CFGetTypeID(windows) == CFArrayGetTypeID()) {
			count = CFArrayGetCount((CFArrayRef)windows);
			for (j = 0; j < count; j++) {
				AXUIElementRef win =
					(AXUIElementRef)CFArrayGetValueAtIndex(
						(CFArrayRef)windows, j);
				int score = probe_window_score(
					win, w->probe_path, w->probe_real);

				if (score > best_score) {
					if (best)
						CFRelease(best);
					best = (AXUIElementRef)CFRetain(win);
					best_app = candidate;
					best_score = score;
				}
			}
		}
		if (windows)
			CFRelease(windows);
		CFRelease(app_el);
	}
	if (!best)
		return 0;
	if (best_app && best_app != *w->app) {
		CFRetain(best_app);
		if (*w->app)
			CFRelease(*w->app);
		*w->app = best_app;
	}
	*w->pid = MSG(int, *w->app, "processIdentifier");
	*w->window = best;
	return 1;
}

static char *
query_existing_runtime(const char *root, pid_t pid, const char **err_out)
{
	char exe[PATH_MAX], pid_str[32];
	char *args[6];
	int pipefd[2];
	posix_spawn_file_actions_t actions;
	pid_t child;
	size_t cap = 4096, len = 0;
	char *buf;
	ssize_t n;

	snprintf(exe, sizeof(exe), "%s/build/menubar-bar", root);
	snprintf(pid_str, sizeof(pid_str), "%d", pid);
	if (pipe(pipefd) != 0) {
		*err_out = "Cannot query existing fullscreen runtime";
		return NULL;
	}
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, pipefd[1], STDOUT_FILENO);
	posix_spawn_file_actions_addclose(&actions, pipefd[0]);
	posix_spawn_file_actions_addclose(&actions, pipefd[1]);
	args[0] = exe;
	args[1] = (char *)root;
	args[2] = "status";
	args[3] = "--pid";
	args[4] = pid_str;
	args[5] = NULL;
	if (posix_spawn(&child, exe, &actions, NULL, args, environ) != 0) {
		posix_spawn_file_actions_destroy(&actions);
		close(pipefd[0]);
		close(pipefd[1]);
		*err_out = "Cannot query existing fullscreen runtime";
		return NULL;
	}
	posix_spawn_file_actions_destroy(&actions);
	close(pipefd[1]);
	buf = malloc(cap);
	CHECK(buf != NULL);
	while ((n = read(pipefd[0], buf + len, cap - len - 1)) > 0) {
		len += (size_t)n;
		if (cap - len - 1 == 0) {
			cap *= 2;
			buf = realloc(buf, cap);
			CHECK(buf != NULL);
		}
	}
	close(pipefd[0]);
	buf[len] = '\0';
	if (test_wait_pid(child) != 0) {
		free(buf);
		*err_out = "Existing fullscreen runtime query failed";
		return NULL;
	}
	return buf;
}

static int
runtime_titles_retired(void *ctx)
{
	struct runtime_wait *w = ctx;
	const char *qerr = NULL;
	char *text;
	unsigned long pub;

	text = query_existing_runtime(w->root, w->pid, &qerr);
	if (!text) {
		w->err_msg = qerr;
		return 0;
	}
	free(w->text);
	w->text = text;
	w->err_msg = NULL;
	pub = parse_number(text, "retiredTitlePublications=");
	if (parse_number(text, "nativeTitlesRetired=") == 1 &&
	    parse_number(text, "nativeTitleWindows=") == 0 && pub > 0) {
		w->publications = pub;
		w->ok = 1;
		return 1;
	}
	w->publications = 0;
	return 0;
}

static int
resolve_installed_root(char out[PATH_MAX])
{
	const char *td = getenv("TMPDIR");
	char rec[PATH_MAX], path[PROC_PIDPATHINFO_MAXSIZE], want[PATH_MAX];
	char *text, *end, *sfx;
	struct proc_bsdinfo info;
	pid_t watcher;
	uid_t uid = getuid();

	snprintf(rec, sizeof(rec), "%s%smkd/panel/menus.pid",
	         td && *td ? td : "/tmp/",
	         td && *td && td[strlen(td) - 1] == '/' ? "" : "/");
	text = test_read_alloc(rec, NULL);
	if (!text) {
		fputs("Installed Global Menu watcher is not running\n",
		      stderr);
		return 0;
	}
	watcher = (pid_t)strtol(text, &end, 10);
	free(text);
	if (watcher <= 0 || *end != ' ' || kill(watcher, 0) != 0) {
		fputs("Installed Global Menu watcher is not running\n",
		      stderr);
		return 0;
	}
	if (proc_pidpath(watcher, path, sizeof(path)) <= 0) {
		fputs("Menu owner executable unavailable\n", stderr);
		return 0;
	}
	if ((sfx = strstr(path, "/panel-session")) &&
	    !strcmp(sfx, "/panel-session")) {
		pid_t kids[64], found = 0;
		int n, i;

		if (proc_pidinfo(watcher, PROC_PIDTBSDINFO, 0, &info,
		                 sizeof(info)) != (int)sizeof(info) ||
		    info.pbi_uid != uid) {
			fputs("Menu supervisor ownership changed\n", stderr);
			return 0;
		}
		snprintf(want, sizeof(want), "%.*s/menubar-bar",
		         (int)(sfx - path), path);
		n = proc_listchildpids(watcher, kids, (int)sizeof(kids));
		for (i = 0; i < n; i++) {
			char kp[PROC_PIDPATHINFO_MAXSIZE];
			if (proc_pidinfo(kids[i], PROC_PIDTBSDINFO, 0, &info,
			                 sizeof(info)) == (int)sizeof(info) &&
			    info.pbi_ppid == (uint32_t)watcher &&
			    info.pbi_uid == uid &&
			    proc_pidpath(kids[i], kp, sizeof(kp)) > 0 &&
			    !strcmp(kp, want)) {
				if (found) {
					fputs("Multiple Global Menu watcher "
					      "children\n",
					      stderr);
					return 0;
				}
				found = kids[i];
			}
		}
		if (!found) {
			fputs("Global Menu watcher child is unavailable\n",
			      stderr);
			return 0;
		}
		watcher = found;
	}
	if (proc_pidinfo(watcher, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) !=
	            (int)sizeof(info) ||
	    info.pbi_uid != uid ||
	    proc_pidpath(watcher, path, sizeof(path)) <= 0 ||
	    !(sfx = strstr(path, "/build/menubar-bar")) ||
	    strcmp(sfx, "/build/menubar-bar") != 0) {
		fputs("Global Menu watcher identity changed\n", stderr);
		return 0;
	}
	if ((size_t)(sfx - path) >= PATH_MAX)
		return 0;
	memcpy(out, path, (size_t)(sfx - path));
	out[sfx - path] = '\0';
	return 1;
}

int
main(int argc, char **argv)
{
	void *pool;
	id app, ws, original = nil, existing = nil, te_app = nil;
	AXUIElementRef opened_ax_window = NULL;
	char directory[PATH_MAX] = "";
	char probe_path[PATH_MAX] = "";
	char probe_real[PATH_MAX] = "";
	char resolved_root[PATH_MAX] = "";
	CGPoint toolbar_point = CGPointZero, pointer, away, edge;
	unsigned window = 0, i;
	unsigned long long space = 0, wall = 0;
	unsigned long height, publications, after_height;
	double y = 0, hold = 1;
	int entered = 0, launched_textedit = 0;
	char *end, *status = NULL;
	const char *root = NULL, *err_msg = NULL;
	int shown = 0, hidden = 0, held = 0, result = 1;
	int init_vis = -1, after_vis = -1, fs_invariants_ok = 0;
	double init_pose = -1.0, after_pose = -1.0;
	CGRect init_frame = CGRectZero, after_frame = CGRectZero;
	int new_space = argc > 1 && !strcmp(argv[argc - 1], "--new-space");
	CGEventRef event;
	CGRect display;
	pid_t orig_pid = 0, existing_pid = 0, target_pid = 0;
	struct runtime_wait rw = { 0 };

	if (new_space)
		argc--;
	if (argc == 2) {
		double v = strtod(argv[1], &end);
		if (*argv[1] && !*end && isfinite(v))
			hold = v;
		else
			root = argv[1];
	} else if (argc == 3) {
		root = argv[1];
		hold = strtod(argv[2], &end);
		if (!*argv[2] || *end || !isfinite(hold))
			hold = -1;
	} else if (argc != 1) {
		hold = -1;
	}
	if (hold < 1 || hold > 30) {
		fputs("usage: panel-reveal-live-test [INSTALLED_ROOT] "
		      "[HOLD_SECONDS] [--new-space]\n",
		      stderr);
		return 2;
	}
	if (!root) {
		if (!resolve_installed_root(resolved_root))
			return 1;
		root = resolved_root;
	}
	pool = objc_autoreleasePoolPush();
	status = request(1);
	if (!CGPreflightPostEventAccess() || !status) {
		fputs("Installed panel and event-posting access required\n",
		      stderr);
		free(status);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	if (parse_number(status, "pid=") == (unsigned long)getpid()) {
		fputs("Reveal host must be a separate process\n", stderr);
		free(status);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	printf("panelHost=%lu fixture=%d\n", parse_number(status, "pid="),
	       getpid());
	height = parse_number(status, "nativeMenuHeight=");
	free(status);
	status = NULL;

	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	original = MSG(id, ws, "frontmostApplication");
	if (original) {
		CFRetain(original);
		orig_pid = MSG(int, original, "processIdentifier");
	}
	existing = new_space ? nil : fullscreen_app(&toolbar_point, 0);
	if (existing) {
		CFRetain(existing);
		existing_pid = MSG(int, existing, "processIdentifier");
	}
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, 2L);
	MSG(void, app, "finishLaunching");

	event = CGEventCreate(NULL);
	pointer = CGEventGetLocation(event);
	CFRelease(event);
	display = CGDisplayBounds(CGMainDisplayID());
	away = CGPointMake(CGRectGetMidX(display), CGRectGetMidY(display));
	edge = CGPointMake(CGRectGetMidX(display), CGRectGetMinY(display));

	move_ptr(away);
	if (existing) {
		target_pid = existing_pid;
		printf("Reusing fullscreen app pid=%d\n", existing_pid);
		MSG1(BOOL, existing, "activateWithOptions:", unsigned long,
		     0UL);
		wait_for(2, front_is_pid, &existing_pid);
		entered = 1;
	} else {
		id running =
			MSG1(id, CLS("NSRunningApplication"),
			     "runningApplicationsWithBundleIdentifier:", id,
			     STR("com.apple.TextEdit"));
		struct textedit_app_wait taw;
		struct probe_window_wait pww;

		if (running && mkd_count(running) > 0) {
			te_app = mkd_at(running, 0);
			CFRetain(te_app);
			launched_textedit = 0;
		} else {
			launched_textedit = 1;
		}
		test_mkdtemp(directory, sizeof(directory), "mkd-reveal");
		snprintf(probe_path, sizeof(probe_path), "%s/probe.txt",
		         directory);
		test_write_text(probe_path, "");
		if (!realpath(probe_path, probe_real))
			probe_real[0] = '\0';
		if (!spawn_open_textedit(probe_path))
			FAIL_TEST("Cannot open TextEdit document");
		if (launched_textedit) {
			taw.app = &te_app;
			if (!wait_for(5, textedit_app_found, &taw) || !te_app)
				FAIL_TEST("TextEdit did not launch");
		}
		target_pid = MSG(int, te_app, "processIdentifier");
		pww.probe_path = probe_path;
		pww.probe_real = probe_real;
		pww.app = &te_app;
		pww.pid = &target_pid;
		pww.window = &opened_ax_window;
		if (!wait_for(5, probe_window_found, &pww) ||
		    !opened_ax_window)
			FAIL_TEST("Cannot locate TextEdit probe window");
		MSG1(BOOL, te_app, "activateWithOptions:", unsigned long, 0UL);
		if (!wait_for(3, front_is_pid, &target_pid))
			FAIL_TEST("TextEdit did not become active");
		AXUIElementPerformAction(opened_ax_window, kAXRaiseAction);
		move_ptr(away);
		if (!wait_for(1, ax_enter_fullscreen, &opened_ax_window))
			FAIL_TEST("Cannot enter TextEdit fullscreen");
	}

	{
		struct space_wait sw;

		sw.entered = &entered;
		sw.ax_window = opened_ax_window;
		sw.space = &space;
		if (!wait_for(8, panel_on_fullscreen_space, &sw))
			FAIL_TEST("No panel on the fullscreen Space");
	}
	status = request(1);
	if (status) {
		char *line, *save = NULL;

		for (line = strtok_r(status, "\n", &save); line;
		     line = strtok_r(NULL, "\n", &save)) {
			if (strstr(line, "onSpace=1 fullscreen=1")) {
				char *field = strstr(line, "wall=");

				if (field)
					wall = strtoull(field + 5, NULL, 10);
			}
		}
		free(status);
		status = NULL;
	}
	{
		struct window_wait ww;

		ww.space = space;
		ww.window = &window;
		wait_for(2, window_found_on_space, &ww);
	}
	printf("owner=%d window=%u reused=%d\n", target_pid, window,
	       existing != nil);
	if (!window)
		FAIL_TEST("Panel window is unavailable");
	move_ptr(away);
	{
		struct hidden_wait hw;

		hw.window = window;
		hw.y = &y;
		if (!wait_for(2, window_is_hidden, &hw))
			FAIL_TEST("Panel did not initially hide away from the "
			          "edge");
	}
	status = request(1);
	if (!parse_fullscreen_status(status, &init_vis, &init_pose,
	                             &init_frame, NULL))
		FAIL_TEST("Missing fullscreen status line after initial hide");
	free(status);
	status = NULL;
	printf("initialFullscreen visible=%d pose=%g "
	       "frame={%.1f,%.1f,%.1f,%.1f} "
	       "display={%.1f,%.1f,%.1f,%.1f}\n",
	       init_vis, init_pose, init_frame.origin.x, init_frame.origin.y,
	       init_frame.size.width, init_frame.size.height, display.origin.x,
	       display.origin.y, display.size.width, display.size.height);
	if (init_vis != 0)
		FAIL_TEST("Fullscreen panel status reported visible!=0 away "
		          "from the edge");
	if (fabs(init_pose) > 1e-6)
		FAIL_TEST("Fullscreen panel pose must be 0");
	if (fabs(init_frame.origin.x - display.origin.x) > 1.0 ||
	    fabs(init_frame.size.width - display.size.width) > 1.0)
		FAIL_TEST("Fullscreen panel frame must span full display "
		          "width");
	move_ptr(edge);
	for (i = 0; i < 200 && !shown; ++i) {
		pump_for(.01);
		if (sample(window, &y) && y == 0)
			shown = 1;
	}
	if (shown) {
		CFAbsoluteTime deadline;
		struct toolbar_wait tw;

		tw.pid = target_pid;
		tw.ax_window = opened_ax_window;
		tw.display = display;
		tw.toolbar = &toolbar_point;
		tw.previous = CGPointMake(NAN, NAN);
		tw.stable = 0;
		if (!wait_for(3, toolbar_is_stable, &tw) || tw.stable < 10)
			FAIL_TEST("Cannot locate fullscreen toolbar");
		move_ptr(toolbar_point);
		printf("toolbarRevealStart=%.6f "
		       "wall=%llu\ntoolbarPoint={%.3f,%.3f}\n",
		       mkd_space_reveal_read(wall), wall, toolbar_point.x,
		       toolbar_point.y);
		held = 1;
		deadline = CFAbsoluteTimeGetCurrent() + hold;
		while (CFAbsoluteTimeGetCurrent() < deadline) {
			pump_for(.01);
			if (!sample(window, &y) || y != 0) {
				if (held) {
					double rem =
						deadline -
						CFAbsoluteTimeGetCurrent();

					printf("toolbarHoldLost y=%.3f "
					       "remaining=%.3f "
					       "nativeReveal=%.6f\n",
					       y, rem,
					       mkd_space_reveal_read(wall));
				}
				held = 0;
			}
		}
		printf("toolbarHoldSeconds=%.3f held=%d\n", hold, held);
	}
	move_ptr(away);
	for (i = 0; i < 250 && !hidden; ++i) {
		pump_for(.01);
		if (!sample(window, &y))
			hidden = 1;
	}
	status = request(1);
	after_height = parse_number(status, "nativeMenuHeight=");
	if (parse_fullscreen_status(status, &after_vis, &after_pose,
	                            &after_frame, NULL)) {
		fs_invariants_ok =
			after_vis == 0 && fabs(after_pose) <= 1e-6 &&
			fabs(after_frame.origin.x - display.origin.x) <= 1.0 &&
			fabs(after_frame.size.width - display.size.width) <=
				1.0;
	}
	printf("window=%u space=%llu shown=%d hidden=%d "
	       "toolbarHeld=%d\nnativeMenuHeight=%lu unchanged=%d\n"
	       "afterFullscreen visible=%d pose=%g width=%.1f "
	       "invariantsOk=%d\n",
	       window, space, shown, hidden, held, height,
	       height > 0 && height != ULONG_MAX && height == after_height,
	       after_vis, after_pose, after_frame.size.width,
	       fs_invariants_ok);
	rw.root = root;
	rw.pid = target_pid;
	wait_for(3, runtime_titles_retired, &rw);
	if (!rw.text && rw.err_msg) {
		err_msg = rw.err_msg;
		goto cleanup;
	}
	publications = rw.ok ? rw.publications : 0;
	printf("retiredTitlePublications=%lu\n", publications);
	result = shown && hidden && held && fs_invariants_ok && height > 0 &&
	                         height != ULONG_MAX &&
	                         height == after_height && publications > 0 ?
	                 0 :
	                 1;

cleanup:
	if (err_msg)
		fprintf(stderr, "%s\n", err_msg);
	free(status);
	free(rw.text);
	if (opened_ax_window) {
		struct close_wait cw;

		if (ax_window_is_fullscreen(opened_ax_window)) {
			struct exit_fs_wait efw;

			efw.window = opened_ax_window;
			efw.last_try = 0;
			if (!wait_for(5, ax_exit_fullscreen_step, &efw)) {
				fputs("TextEdit did not exit fullscreen\n",
				      stderr);
				result = 1;
			}
		}
		cw.window = opened_ax_window;
		cw.pressed = 0;
		wait_for(2, ax_close_step, &cw);
		CFRelease(opened_ax_window);
	}
	if (launched_textedit && te_app) {
		MSG(BOOL, te_app, "terminate");
		wait_for(2, app_is_terminated, te_app);
	}
	if (te_app)
		CFRelease(te_app);
	if (directory[0])
		test_rmtree(directory);
	move_ptr(pointer);
	if (original) {
		MSG1(BOOL, original, "activateWithOptions:", unsigned long,
		     0UL);
		wait_for(2, front_is_pid, &orig_pid);
		CFRelease(original);
	}
	if (existing)
		CFRelease(existing);
	objc_autoreleasePoolPop(pool);
	return result;
}
