#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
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
	CGRect display;
	CGPoint *toolbar;
	CGPoint previous;
	unsigned stable;
};

static void
pump_for(double seconds)
{
	id app = MSG(id, CLS("NSApplication"), "sharedApplication");

	test_pump_app_for(seconds);
	MSG(void, app, "updateWindows");
}

static int
wait_for(double seconds, int (*done)(void *), void *ctx)
{
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + seconds;

	while (!done(ctx) && CFAbsoluteTimeGetCurrent() < deadline)
		pump_for(.01);
	return done(ctx);
}

static char *
request(int message)
{
	CFMessagePortRef host;
	CFDataRef reply = NULL;
	char *text = NULL;
	CFIndex len;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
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
check_ax_window(AXUIElementRef window, CGPoint *toolbar, pid_t owner)
{
	CFTypeRef value = NULL, button = NULL, position = NULL, size = NULL;
	CGPoint point;
	CGSize extent;
	int fs, located;

	AXUIElementCopyAttributeValue(window, CFSTR("AXFullScreen"), &value);
	fs = value && CFEqual(value, kCFBooleanTrue);
	if (value)
		CFRelease(value);
	if (!fs)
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
	located =
		position && size &&
		AXValueGetValue((AXValueRef)position, kAXValueCGPointType,
		                &point) &&
		AXValueGetValue((AXValueRef)size, kAXValueCGSizeType, &extent);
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
	n = mak4_count(apps);
	for (i = 0; i < n; i++) {
		id candidate = mak4_at(apps, i);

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
fixture_is_active(void *ctx)
{
	id app = MSG(id, CLS("NSApplication"), "sharedApplication");
	id fixture = (id)ctx;

	return MSG(BOOL, app, "isActive") &&
	       MSG(BOOL, fixture, "isKeyWindow") &&
	       MSG(BOOL, fixture, "isOnActiveSpace");
}

static int
panel_on_fullscreen_space(void *ctx)
{
	struct space_wait *w = ctx;
	char *text, *line, *save = NULL;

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

	if (!mak4_fade_channel_read(text, sizeof(text), NULL))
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

	if (!fullscreen_app(w->toolbar, w->pid))
		return 1;
	w->stable =
		CGRectContainsPoint(w->display, *w->toolbar) &&
				CGPointEqualToPoint(w->previous, *w->toolbar) ?
			w->stable + 1 :
			0;
	w->previous = *w->toolbar;
	return w->stable >= 10;
}

static int
flag_is_set(void *ctx)
{
	return *(int *)ctx;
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

int
main(int argc, char **argv)
{
	void *pool;
	id app, ws, original = nil, existing = nil, fixture = nil;
	id entering = nil, nc;
	char directory[PATH_MAX] = "";
	void *library = NULL;
	const char *(*call)(const char *, const char *) = NULL;
	CGPoint toolbar_point = CGPointZero, pointer, away, edge;
	unsigned window = 0, i;
	unsigned long long space = 0, wall = 0;
	unsigned long height, publications, after_height;
	double y = 0, hold = 1;
	__block int entered = 0;
	char *end, *status = NULL, *text = NULL;
	const char *root, *err_msg = NULL;
	int shown = 0, hidden = 0, held = 0, result = 1;
	int init_vis = -1, after_vis = -1, fs_invariants_ok = 0;
	double init_pose = -1.0, after_pose = -1.0;
	CGRect init_frame = CGRectZero, after_frame = CGRectZero;
	int new_space = argc > 2 && !strcmp(argv[argc - 1], "--new-space");
	CGEventRef event;
	CGRect display;
	pid_t orig_pid = 0, existing_pid = 0;

	if (new_space)
		argc--;
	if (argc == 3)
		hold = strtod(argv[2], &end);
	if ((argc != 2 && argc != 3) ||
	    (argc == 3 && (!*argv[2] || *end || !isfinite(hold) || hold < 1 ||
	                   hold > 30))) {
		fputs("usage: panel-reveal-live-test INSTALLED_ROOT "
		      "[HOLD_SECONDS] [--new-space]\n",
		      stderr);
		return 2;
	}
	pool = objc_autoreleasePoolPush();
	root = argv[1];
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
	MSG1(BOOL, app, "setActivationPolicy:", long, existing ? 2L : 0L);
	MSG(void, app, "finishLaunching");
	if (!existing) {
		id menu, app_item, submenu, toolbar;

		menu = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"),
		            "initWithTitle:", id, STR("Main"));
		app_item = MSG3(id, menu,
		                "addItemWithTitle:action:keyEquivalent:", id,
		                STR("Application"), SEL, (SEL)0, id, STR(""));
		submenu = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"),
		               "initWithTitle:", id, STR("Application"));
		MSG1(void, app_item, "setSubmenu:", id, submenu);
		MSG3(id, submenu, "addItemWithTitle:action:keyEquivalent:", id,
		     STR("Quit"), SEL, sel_registerName("terminate:"), id,
		     STR("q"));
		MSG1(void, app, "setMainMenu:", id, menu);
		MSG(void, submenu, "release");
		MSG(void, menu, "release");

		fixture = MSG4(
			id, MSG(id, CLS("NSWindow"), "alloc"),
			"initWithContentRect:styleMask:backing:defer:", CGRect,
			CGRectMake(100, 100, 600, 400), unsigned long,
			1UL | 2UL | 8UL, unsigned long, 2UL, BOOL, NO);
		MSG1(void, fixture, "setReleasedWhenClosed:", BOOL, NO);
		MSG1(void, fixture, "setTitle:", id,
		     STR("mak4 fullscreen reveal test"));
		toolbar = MSG1(id, MSG(id, CLS("NSToolbar"), "alloc"),
		               "initWithIdentifier:", id,
		               STR("mak4.reveal.test"));
		MSG1(void, fixture, "setToolbar:", id, toolbar);
		MSG(void, toolbar, "release");
		MSG1(void, fixture, "setCollectionBehavior:", unsigned long,
		     128UL);
	}
	event = CGEventCreate(NULL);
	pointer = CGEventGetLocation(event);
	CFRelease(event);
	display = CGDisplayBounds(CGMainDisplayID());
	away = CGPointMake(CGRectGetMidX(display), CGRectGetMidY(display));
	edge = CGPointMake(CGRectGetMidX(display), CGRectGetMinY(display));
	nc = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");

	move_ptr(away);
	if (existing) {
		printf("Reusing fullscreen app pid=%d\n", existing_pid);
		MSG1(BOOL, existing, "activateWithOptions:", unsigned long,
		     0UL);
		wait_for(2, front_is_pid, &existing_pid);
		entered = 1;
	} else {
		char cfg_src[PATH_MAX], cfg_dst[PATH_MAX], lib_path[PATH_MAX];
		char *cfg_buf;
		size_t cfg_len;
		void (^on_enter)(id);

		MSG1(void, fixture, "makeKeyAndOrderFront:", id, nil);
		MSG1(void, app, "activateIgnoringOtherApps:", BOOL, YES);
		if (!wait_for(2, fixture_is_active, fixture))
			FAIL_TEST("Fixture did not become active");
		test_mkdtemp(directory, sizeof(directory), "mak4-reveal");
		snprintf(cfg_src, sizeof(cfg_src), "%s/config/panel.json",
		         root);
		snprintf(cfg_dst, sizeof(cfg_dst), "%s/bar.json", directory);
		if (!test_is_file(cfg_src))
			FAIL_TEST("Cannot prepare installed configuration");
		cfg_buf = test_read_alloc(cfg_src, &cfg_len);
		test_write_bytes(cfg_dst, cfg_buf, cfg_len, 0644);
		free(cfg_buf);
		snprintf(lib_path, sizeof(lib_path),
		         "%s/build/menubar-bar.dylib", root);
		library = dlopen(lib_path, RTLD_NOW | RTLD_LOCAL);
		call = library ? (const char *(*)(const char *, const char *))
		                         dlsym(library,
		                               "mak4_menubar_bar_call") :
		                 NULL;
		if (!call || strncmp(call("set", directory), "PASS:", 5))
			FAIL_TEST("Cannot load installed menu runtime");
		on_enter = ^(id note) {
		  (void)note;
		  entered = 1;
		};
		entering =
			MSG4(id, nc,
			     "addObserverForName:object:queue:usingBlock:", id,
			     STR("NSWindowDidEnterFullScreenNotification"), id,
			     fixture, id, nil, void (^)(id), on_enter);
		if (entering)
			CFRetain(entering);
		MSG1(void, fixture, "toggleFullScreen:", id, nil);
	}

	{
		struct space_wait sw;

		sw.entered = &entered;
		sw.space = &space;
		if (!wait_for(8, panel_on_fullscreen_space, &sw))
			FAIL_TEST("No panel on the new fullscreen Space");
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
	printf("owner=%d window=%u reused=%d\n",
	       existing ? existing_pid : getpid(), window, existing != nil);
	if (!window)
		FAIL_TEST("Fixture runtime or panel window is unavailable");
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

		if (existing) {
			struct toolbar_wait tw;

			tw.pid = existing_pid;
			tw.display = display;
			tw.toolbar = &toolbar_point;
			tw.previous = CGPointMake(NAN, NAN);
			tw.stable = 0;
			if (!wait_for(2, toolbar_is_stable, &tw) ||
			    tw.stable < 10)
				FAIL_TEST("Cannot locate existing fullscreen "
				          "toolbar");
		} else {
			id close_btn = MSG1(
				id, fixture,
				"standardWindowButton:", unsigned long, 0UL);
			id buttons = MSG(id, close_btn, "superview");
			id bwin = MSG(id, buttons, "window");
			CGRect bbounds = MSG(CGRect, buttons, "bounds");
			CGRect in_win = MSG2(CGRect, buttons,
			                     "convertRect:toView:", CGRect,
			                     bbounds, id, nil);
			CGRect tb =
				MSG1(CGRect, bwin,
				     "convertRectToScreen:", CGRect, in_win);
			id first_screen =
				MSG(id, MSG(id, CLS("NSScreen"), "screens"),
				    "firstObject");
			CGRect sf = MSG(CGRect, first_screen, "frame");

			toolbar_point = CGPointMake(
				CGRectGetMidX(tb),
				CGRectGetMaxY(sf) - CGRectGetMinY(tb) - 1);
		}
		move_ptr(toolbar_point);
		printf("toolbarRevealStart=%.6f "
		       "wall=%llu\ntoolbarPoint={%.3f,%.3f}\n",
		       mak4_space_reveal_read(wall), wall, toolbar_point.x,
		       toolbar_point.y);
		held = 1;
		deadline = CFAbsoluteTimeGetCurrent() + hold;
		while (CFAbsoluteTimeGetCurrent() < deadline) {
			pump_for(.01);
			if (!sample(window, &y) || y != 0) {
				if (held)
					printf("toolbarHoldLost y=%.3f "
					       "remaining=%.3f "
					       "nativeReveal=%.6f\n",
					       y,
					       deadline -
					               CFAbsoluteTimeGetCurrent(),
					       mak4_space_reveal_read(wall));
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
	if (existing) {
		text = query_existing_runtime(root, existing_pid, &err_msg);
		if (!text)
			goto cleanup;
	} else {
		const char *report = call("verify", "");

		if (report)
			text = strdup(report);
	}
	publications = parse_number(text, "retiredTitlePublications=");
	printf("retiredTitlePublications=%lu\n", publications);
	if (parse_number(text, "nativeTitlesRetired=") != 1 ||
	    parse_number(text, "nativeTitleWindows=") != 0)
		publications = 0;
	result = shown && hidden && held && fs_invariants_ok && height > 0 &&
	                         height != ULONG_MAX &&
	                         height == after_height && publications > 0 ?
	                 0 :
	                 1;

cleanup:
	if (err_msg)
		fprintf(stderr, "%s\n", err_msg);
	free(status);
	free(text);
	if (entering) {
		MSG1(void, nc, "removeObserver:", id, entering);
		CFRelease(entering);
	}
	if (call)
		call("restore", "");
	if (fixture && (MSG(unsigned long, fixture, "styleMask") & 16384UL)) {
		__block int exited = 0;
		id observer;
		void (^on_exit)(id) = ^(id note) {
		  (void)note;
		  exited = 1;
		};

		observer =
			MSG4(id, nc,
			     "addObserverForName:object:queue:usingBlock:", id,
			     STR("NSWindowDidExitFullScreenNotification"), id,
			     fixture, id, nil, void (^)(id), on_exit);
		MSG1(void, fixture, "toggleFullScreen:", id, nil);
		wait_for(5, flag_is_set, &exited);
		MSG1(void, nc, "removeObserver:", id, observer);
		if (!exited) {
			fputs("Fixture did not exit fullscreen\n", stderr);
			result = 1;
		}
	}
	if (fixture) {
		MSG(void, fixture, "close");
		MSG(void, fixture, "release");
	}
	if (library)
		dlclose(library);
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
