#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <CommonCrypto/CommonDigest.h>

#include "../src/digest.h"
#include "../src/panel/dock-session.h"

static char fixture[PATH_MAX];

static void
step(const char *letter)
{
	char path[PATH_MAX];
	FILE *file;

	snprintf(path, sizeof(path), "%s/steps", fixture);
	if ((file = fopen(path, "a"))) {
		fputs(letter, file);
		fclose(file);
	}
}

/* The fake mak4-inject marks the runtime loaded. */
static int
helper(const char *self)
{
	char path[PATH_MAX], *end;
	FILE *file;

	snprintf(path, sizeof(path), "%s", self);
	if (!(end = strstr(path, "/build/")))
		return 2;
	*end = '\0';
	snprintf(fixture, sizeof(fixture), "%s", path);
	step("I");
	strcat(path, "/loaded");
	if (!(file = fopen(path, "w")))
		return 2;
	fclose(file);
	return 0;
}

/* Stands in for the runtime port: answers only once loaded. */
static CFDataRef
serve(CFMessagePortRef port, SInt32 id, CFDataRef data, void *info)
{
	char path[PATH_MAX];
	const char *verb = (const char *)CFDataGetBytePtr(data);
	UInt8 status;

	(void)port; (void)id; (void)info;
	snprintf(path, sizeof(path), "%s/loaded", fixture);
	if (access(path, F_OK))
		status = 1;
	else if (!strcmp(verb, "ping"))
		status = 0;
	else {
		snprintf(path, sizeof(path), "%s/fail", fixture);
		status = !strcmp(verb, "frames-retire") && !access(path, F_OK);
	}
	step(!strcmp(verb, "ping") ? "P" : !strcmp(verb, "fade-on") ? "F" :
	    !strcmp(verb, "frames-retire") ? "R" : "?");
	return CFDataCreate(NULL, &status, 1);
}

static int
sequence(const char *root, const char *expected)
{
	char path[PATH_MAX], steps[64] = {0};

	snprintf(path, sizeof(path), "%s/steps", root);
	if (!test_is_file(path))
		return 0;
	test_read_buf(path, steps, sizeof(steps));
	return !strcmp(steps, expected);
}

static int
invalid_session_start(const char *root, const char *state)
{
	__block int got = -1;
	CFRunLoopTimerRef deadline;
	struct mak4_dock_session *s;

	s = mak4_dock_session_start(root, state, getpid(), ^(int ok) {
		got = ok;
		CFRunLoopStop(CFRunLoopGetMain());
	});
	if (s)
		return 0;
	deadline = CFRunLoopTimerCreateWithHandler(NULL,
	    CFAbsoluteTimeGetCurrent() + 2, 0, 0, 0,
	    ^(CFRunLoopTimerRef timer) {
		    (void)timer;
		    CFRunLoopStop(CFRunLoopGetMain());
	    });
	CFRunLoopAddTimer(CFRunLoopGetMain(), deadline, kCFRunLoopCommonModes);
	CFRunLoopRun();
	CFRunLoopTimerInvalidate(deadline);
	CFRelease(deadline);
	return got == 0;
}

static int
trial(const char *root, const char *state, int expected)
{
	struct mak4_dock_session *session;
	CFRunLoopTimerRef deadline;
	__block int result = -1;

	session = mak4_dock_session_start(root, state, getpid(), ^(int success) {
		result = success;
		CFRunLoopStop(CFRunLoopGetMain());
	});
	deadline = CFRunLoopTimerCreateWithHandler(NULL, CFAbsoluteTimeGetCurrent() + 3, 0, 0, 0,
	    ^(CFRunLoopTimerRef timer) { (void)timer; CFRunLoopStop(CFRunLoopGetMain()); });
	CFRunLoopAddTimer(CFRunLoopGetMain(), deadline, kCFRunLoopCommonModes);
	CFRunLoopRun();
	CFRunLoopTimerInvalidate(deadline);
	CFRelease(deadline);
	mak4_dock_session_stop(session);
	return result == expected;
}

int
main(int argc, char **argv)
{
	char root[PATH_MAX], path[PATH_MAX], state[PATH_MAX], self[PATH_MAX];
	char sum[CC_MD5_DIGEST_LENGTH * 2 + 1];
	CFStringRef name;
	CFMessagePortRef local;
	CFRunLoopSourceRef source;
	int success = 0;

	if (strstr(argv[0], "/build/mak4-inject"))
		return helper(argv[0]);
	(void)argc;
	if (!realpath(argv[0], self))
		return 2;
	test_mkdtemp(root, sizeof(root), "mak4-dock-session");
	snprintf(path, sizeof(path), "%s/build/mak4-inject", root);
	test_symlink_tool(self, path);
	test_write_textf(root, "build/dock-background.dylib", "own process fixture");
	snprintf(fixture, sizeof(fixture), "%s", root);
	snprintf(path, sizeof(path), "%s/build/dock-background.dylib", root);
	if (mak4_file_digest(path, MAK4_MD5, sum) < 0)
		return 2;
	snprintf(path, sizeof(path), "org.mak4.dock-background-%s", sum);
	name = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
	if (!(local = CFMessagePortCreateLocal(NULL, name, serve, NULL, NULL)))
		return 2;
	CFRelease(name);
	source = CFMessagePortCreateRunLoopSource(NULL, local, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	snprintf(state, sizeof(state), "%s/state", root);
	test_mkdir_p(state);
	if (!trial(root, state, 1) || !sequence(root, "IFR") ||
	    !trial(root, state, 1) || !sequence(root, "IFRPFR"))
		goto done;
	snprintf(path, sizeof(path), "%s/loaded", root);
	if (unlink(path) || !trial(root, state, 1) || !sequence(root, "IFRPFRPIFR"))
		goto done;
	snprintf(path, sizeof(path), "%s/dock-background.loaded", state);
	if (access(path, F_OK))
		goto done;
	unlink(path);
	test_write_textf(root, "fail", "");
	if (!trial(root, state, 0) || !access(path, F_OK))
		goto done;
	mak4_dock_session_handoff(NULL, NULL);
	mak4_dock_session_stop(NULL);
	if (!invalid_session_start(NULL, state) || !invalid_session_start(root, NULL))
		goto done;
	success = 1;
done:
	test_rmtree(root);
	printf("%s: direct port requests, event-driven load, reuse, stale-endpoint recovery, fade, "
	    "retirement, atomic record and failure\n", success ? "PASS" : "FAIL");
	return !success;
}
