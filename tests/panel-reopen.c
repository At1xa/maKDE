#define TEST_APPKIT
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>

#define REQUIRE_ERR(cond, msg)           \
        do {                             \
                if (!(cond)) {           \
                        err_msg = (msg); \
                        goto cleanup;    \
                }                        \
        } while (0)

static void
pump(void)
{
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
}

static id
read_json(const char *path)
{
	id data;

	data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	            STR(path));
	return data ? MSG3(id, CLS("NSJSONSerialization"),
	                   "JSONObjectWithData:options:error:", id, data,
	                   unsigned long, 0UL, id *, NULL) :
	              nil;
}

static CFTypeRef
attribute(AXUIElementRef element, CFStringRef key)
{
	CFTypeRef value = NULL;

	AXUIElementCopyAttributeValue(element, key, &value);
	return value;
}

static AXUIElementRef
task_button(AXUIElementRef element, CFStringRef label, unsigned depth)
{
	CFTypeRef role, title, desc, children;
	int match;
	CFIndex i, n;
	AXUIElementRef found = NULL;

	role = attribute(element, kAXRoleAttribute);
	title = attribute(element, kAXTitleAttribute);
	desc = attribute(element, kAXDescriptionAttribute);
	match = role && CFEqual(role, kAXButtonRole) &&
	        ((title && CFEqual(title, label)) ||
	         (desc && CFEqual(desc, label)));
	if (role)
		CFRelease(role);
	if (title)
		CFRelease(title);
	if (desc)
		CFRelease(desc);
	if (match)
		return (AXUIElementRef)CFRetain(element);
	if (depth >= 10)
		return NULL;
	children = attribute(element, kAXChildrenAttribute);
	if (children && CFGetTypeID(children) == CFArrayGetTypeID()) {
		n = CFArrayGetCount((CFArrayRef)children);
		for (i = 0; i < n; i++) {
			found = task_button(
				(AXUIElementRef)CFArrayGetValueAtIndex(
					(CFArrayRef)children, i),
				label, depth + 1);
			if (found)
				break;
		}
	}
	if (children)
		CFRelease(children);
	return found;
}

static pid_t
panel_pid(const char **err_out)
{
	CFMessagePortRef host;
	CFDataRef reply = NULL;
	SInt32 result;
	CFIndex len;
	char buf[256];
	int pid = 0;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	if (!host) {
		*err_out = "Installed panel is required";
		return 0;
	}
	result = CFMessagePortSendRequest(host, 1, NULL, 0.5, 0.5,
	                                  kCFRunLoopDefaultMode, &reply);
	CFRelease(host);
	if (result != kCFMessagePortSuccess || !reply) {
		if (reply)
			CFRelease(reply);
		*err_out = "Installed panel did not respond";
		return 0;
	}
	len = CFDataGetLength(reply);
	if (len >= (CFIndex)sizeof(buf))
		len = (CFIndex)sizeof(buf) - 1;
	memcpy(buf, CFDataGetBytePtr(reply), (size_t)len);
	buf[len] = '\0';
	CFRelease(reply);
	if (sscanf(buf, "PASS: panel host replies; pid=%d", &pid) != 1 ||
	    pid <= 0) {
		*err_out = "Invalid installed panel identity";
		return 0;
	}
	return pid;
}

static int
fullscreen_state(pid_t pid)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFTypeRef window = NULL, value = NULL;
	AXError error;
	int result = -1;

	error = AXUIElementCopyAttributeValue(app, kAXFocusedWindowAttribute,
	                                      &window);
	if (error == kAXErrorSuccess && window)
		error = AXUIElementCopyAttributeValue(
			(AXUIElementRef)window, CFSTR("AXFullScreen"), &value);
	if (error == kAXErrorSuccess && value &&
	    CFGetTypeID(value) == CFBooleanGetTypeID())
		result = CFBooleanGetValue((CFBooleanRef)value) ? 1 : 0;
	if (window)
		CFRelease(window);
	CFRelease(app);
	if (value)
		CFRelease(value);
	return result;
}

static unsigned long
reopen_count(id dict)
{
	id val = mak4_get(dict, "reopens");

	return val ? MSG(unsigned long, val, "unsignedIntegerValue") : 0;
}

int
main(int argc, char **argv)
{
	void *pool;
	char report[PATH_MAX];
	const char *err_msg = NULL;
	id ws, front, front_bid, original = nil, url, bundle, bid, cfg;
	id arg_arr, arg_one[1], initial, after;
	__block id fixture = nil;
	__block id launch_error = nil;
	__block int launched = 0;
	int before, restored, rc = 1;
	pid_t host, orig_pid;
	CFAbsoluteTime deadline, settle;
	AXUIElementRef application, button = NULL;
	AXError pressed;
	void (^handler)(id, id);

	if (argc != 3)
		return 2;
	pool = objc_autoreleasePoolPush();
	test_app_init(0);
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	front = MSG(id, ws, "frontmostApplication");
	front_bid = front ? MSG(id, front, "bundleIdentifier") : nil;
	if (front_bid && MSG1(BOOL, front_bid, "isEqual:", id,
	                      STR("com.apple.loginwindow"))) {
		fputs("Unlock the macOS desktop before running menu checks.\n",
		      stderr);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	if (snprintf(report, sizeof(report), "%s/fixture.json", argv[2]) >=
	    (int)sizeof(report)) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	unlink(report);
	original = front;
	if (original)
		CFRetain(original);
	url = MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id,
	           STR(argv[1]), BOOL, YES);
	bundle = MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, url);
	bid = bundle ? MSG(id, bundle, "bundleIdentifier") : nil;
	if (!bid || !MSG1(BOOL, bid, "isEqual:", id,
	                  STR("org.mak4.test.panel-reopen"))) {
		fputs("Expected the dedicated mak4 fixture bundle\n", stderr);
		if (original) {
			MSG1(BOOL, original,
			     "activateWithOptions:", unsigned long, 0UL);
			CFRelease(original);
		}
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	orig_pid = original ? MSG(int, original, "processIdentifier") : 0;
	before = fullscreen_state(orig_pid);

	host = panel_pid(&err_msg);
	if (!host)
		goto cleanup;
	cfg = MSG(id, CLS("NSWorkspaceOpenConfiguration"), "configuration");
	/* Normal windowless app, never a fullscreen fixture; restore existing
	 * foreground app/Space. */
	MSG1(void, cfg, "setActivates:", BOOL, NO);
	MSG1(void, cfg, "setHides:", BOOL, YES);
	arg_one[0] = STR(report);
	arg_arr =
		MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
		     arg_one, unsigned long, 1UL);
	MSG1(void, cfg, "setArguments:", id, arg_arr);
	MSG1(void, cfg, "setAllowsRunningApplicationSubstitution:", BOOL, NO);
	handler = ^(id launched_app, id error) {
	  if (launched_app)
		  CFRetain(launched_app);
	  fixture = launched_app;
	  if (error)
		  CFRetain(error);
	  launch_error = error;
	  launched = 1;
	};
	MSG3(void, ws,
	     "openApplicationAtURL:configuration:completionHandler:", id, url,
	     id, cfg, void (^)(id, id), handler);

	deadline = CFAbsoluteTimeGetCurrent() + 10.0;
	while (!launched && CFAbsoluteTimeGetCurrent() < deadline)
		pump();
	REQUIRE_ERR(launched && !launch_error && fixture,
	            "Cannot launch dedicated fixture");
	while (!read_json(report) && CFAbsoluteTimeGetCurrent() < deadline)
		pump();
	initial = read_json(report);
	REQUIRE_ERR(initial && !mak4_flag(mak4_get(initial, "visibleWindow")),
	            "Fixture did not start windowless");

	application = AXUIElementCreateApplication(host);
	while (!button && CFAbsoluteTimeGetCurrent() < deadline) {
		id loc = MSG(id, fixture, "localizedName");

		if (loc)
			button = task_button(application, (CFStringRef)loc, 0);
		if (!button)
			pump();
	}
	CFRelease(application);
	REQUIRE_ERR(button != NULL,
	            "Fixture task missing from installed panel accessibility");
	pressed = AXUIElementPerformAction(button, kAXPressAction);
	CFRelease(button);
	REQUIRE_ERR(pressed == kAXErrorSuccess,
	            "Installed panel task press failed");

	while (reopen_count(read_json(report)) < reopen_count(initial) + 1 &&
	       CFAbsoluteTimeGetCurrent() < deadline)
		pump();
	after = read_json(report);
	REQUIRE_ERR(after && MSG1(BOOL, mak4_get(after, "pid"), "isEqual:", id,
	                          mak4_get(initial, "pid")),
	            "Panel launched another instance");
	REQUIRE_ERR(
		reopen_count(after) > reopen_count(initial) &&
			mak4_flag(mak4_get(after, "visibleWindow")),
		"Panel did not deliver reopen to the windowless application");

	if (original)
		MSG1(BOOL, original, "activateWithOptions:", unsigned long,
		     0UL);
	settle = CFAbsoluteTimeGetCurrent() + 2.0;
	while (MSG(int, MSG(id, ws, "frontmostApplication"),
	           "processIdentifier") != orig_pid &&
	       CFAbsoluteTimeGetCurrent() < settle)
		pump();
	restored = fullscreen_state(orig_pid);
	REQUIRE_ERR(MSG(int, MSG(id, ws, "frontmostApplication"),
	                "processIdentifier") == orig_pid,
	            "Original foreground application was not restored");
	REQUIRE_ERR(before < 0 || before == restored,
	            "Original fullscreen state changed");
	puts("PASS: installed panel task reopened the windowless app with the "
	     "same PID; original foreground/fullscreen restored");
	rc = 0;

cleanup:
	if (err_msg)
		fprintf(stderr, "%s\n", err_msg);
	if (fixture) {
		id fbid = MSG(id, fixture, "bundleIdentifier");
		id furl = MSG(id, fixture, "bundleURL");
		id fstd = furl ? MSG(id, furl, "URLByStandardizingPath") : nil;
		id ustd = MSG(id, url, "URLByStandardizingPath");

		if (fbid &&
		    MSG1(BOOL, fbid, "isEqual:", id,
		         STR("org.mak4.test.panel-reopen")) &&
		    fstd && MSG1(BOOL, fstd, "isEqual:", id, ustd))
			MSG(BOOL, fixture, "terminate");
		CFRelease(fixture);
	}
	if (launch_error)
		CFRelease(launch_error);
	if (original) {
		MSG1(BOOL, original, "activateWithOptions:", unsigned long,
		     0UL);
		CFRelease(original);
	}
	objc_autoreleasePoolPop(pool);
	return rc;
}
