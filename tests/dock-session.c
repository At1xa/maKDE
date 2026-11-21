#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>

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

	(void)port;
	(void)id;
	(void)info;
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

static void
cleanup(const char *directory)
{
	DIR *dir;
	struct dirent *entry;
	char path[PATH_MAX];

	if (!(dir = opendir(directory)))
		return;
	while ((entry = readdir(dir))) {
		if (!strcmp(entry->d_name, ".") ||
		    !strcmp(entry->d_name, ".."))
			continue;
		snprintf(path, sizeof(path), "%s/%s", directory,
		    entry->d_name);
		unlink(path);
	}
	closedir(dir);
	rmdir(directory);
}

static int
sequence(const char *root, const char *expected)
{
	char path[PATH_MAX], steps[64] = {0};
	FILE *file;

	snprintf(path, sizeof(path), "%s/steps", root);
	if (!(file = fopen(path, "r")))
		return 0;
	fread(steps, 1, sizeof(steps) - 1, file);
	fclose(file);
	return !strcmp(steps, expected);
}

static int
trial(const char *root, const char *state, int expected)
{
	struct mak4_dock_session *session;
	CFRunLoopTimerRef deadline;
	__block int result = -1;

	session = mak4_dock_session_start(root, state, getpid(),
	    ^(int success) {
		result = success;
		CFRunLoopStop(CFRunLoopGetMain());
	});
	deadline = CFRunLoopTimerCreateWithHandler(NULL,
	    CFAbsoluteTimeGetCurrent() + 3, 0, 0, 0,
	    ^(CFRunLoopTimerRef timer) {
		(void)timer;
		CFRunLoopStop(CFRunLoopGetMain());
	});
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
	char root[] = "/private/tmp/mak4-dock-session.XXXXXX";
	char path[PATH_MAX], state[PATH_MAX], self[PATH_MAX];
	char sum[CC_MD5_DIGEST_LENGTH * 2 + 1];
	CFStringRef name;
	CFMessagePortRef local;
	CFRunLoopSourceRef source;
	FILE *file;
	int success = 0;

	if (strstr(argv[0], "/build/mak4-inject"))
		return helper(argv[0]);
	(void)argc;
	if (!realpath(argv[0], self) || !mkdtemp(root))
		return 2;
	snprintf(path, sizeof(path), "%s/build", root);
	if (mkdir(path, 0700))
		return 2;
	snprintf(path, sizeof(path), "%s/build/mak4-inject", root);
	if (symlink(self, path))
		return 2;
	snprintf(path, sizeof(path), "%s/build/dock-background.dylib", root);
	if (!(file = fopen(path, "w")))
		return 2;
	fputs("own process fixture", file);
	fclose(file);
	snprintf(fixture, sizeof(fixture), "%s", root);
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
	if (mkdir(state, 0700) || !trial(root, state, 1))
		goto done;
	if (!sequence(root, "IFR"))
		goto done;
	if (!trial(root, state, 1) || !sequence(root, "IFRPFR"))
		goto done;
	snprintf(path, sizeof(path), "%s/loaded", root);
	if (unlink(path) || !trial(root, state, 1) ||
	    !sequence(root, "IFRPFRPIFR"))
		goto done;
	snprintf(path, sizeof(path), "%s/dock-background.loaded", state);
	if (access(path, F_OK))
		goto done;
	unlink(path);
	snprintf(path, sizeof(path), "%s/fail", root);
	if (!(file = fopen(path, "w")))
		goto done;
	fclose(file);
	if (!trial(root, state, 0))
		goto done;
	snprintf(path, sizeof(path), "%s/dock-background.loaded", state);
	if (!access(path, F_OK))
		goto done;
	success = 1;
done:
	cleanup(state);
	snprintf(path, sizeof(path), "%s/build", root);
	cleanup(path);
	cleanup(root);
	printf("%s: direct port requests, event-driven load, reuse, stale-endpoint recovery, fade, "
	    "retirement, atomic record and failure\n",
	    success ? "PASS" : "FAIL");
	return !success;
}
