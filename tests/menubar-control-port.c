#include <CoreFoundation/CoreFoundation.h>
#include <sys/wait.h>

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/control-client.h"
#include "../src/menubar/control-name.h"
#include "../src/menubar/menu-control.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", \
                    __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

extern char **environ;
static pid_t owner;
static unsigned calls;

static void
cleanup(void)
{
	if (owner <= 0)
		return;
	kill(owner, SIGTERM);
	while (waitpid(owner, NULL, 0) < 0 && errno == EINTR)
		;
	owner = 0;
}

static const char *
command(const char *verb, const char *argument)
{
	static char reply[1024];

	snprintf(reply, sizeof(reply), "%s %u %s %s",
	    pthread_main_np() ? "main" : "worker", ++calls, verb, argument);
	return strcmp(verb, "null") ? reply : NULL;
}

static void
malformed(const char *path, int pid, const char *bytes, size_t length)
{
	CFStringRef name = mak4_control_name(path, pid);
	CFMessagePortRef port = CFMessagePortCreateRemote(NULL, name);
	CFDataRef request, reply = NULL;
	const char *expected = "ERROR: malformed menu command.\n";

	CFRelease(name);
	CHECK(port);
	request = CFDataCreate(NULL, (const UInt8 *)bytes, (CFIndex)length);
	CHECK(request);
	CHECK(CFMessagePortSendRequest(port, 0, request, 5, 5,
	    kCFRunLoopDefaultMode, &reply) == kCFMessagePortSuccess);
	CHECK(reply && CFDataGetLength(reply) == (CFIndex)strlen(expected));
	CHECK(!memcmp(CFDataGetBytePtr(reply), expected, strlen(expected)));
	CFRelease(reply);
	CFRelease(request);
	CFRelease(port);
}

static void
checkname(const char *path, const char *expected)
{
	CFStringRef name = mak4_control_name(path, 123);
	char text[256];

	CHECK(name);
	CHECK(CFStringGetCString(name, text, sizeof(text),
	    kCFStringEncodingUTF8));
	CHECK(!strcmp(text, expected));
	CFRelease(name);
}

int
main(int argc, char **argv)
{
	const char *verbs[] = {"verify", "set", "restore"};
	const char *arguments[] = {"", "a path with spaces/ş", ""};
	char *child[] = {argv[0], "serve", NULL};
	posix_spawn_file_actions_t actions;
	struct pollfd ready;
	CFMessagePortRef port;
	CFDataRef reply;
	char byte, expected[1024];
	int pipes[2], i;

	if (argc == 2 && !strcmp(argv[1], "serve")) {
		port = mak4_menu_control_listen((const void *)&main, command);
		CHECK(port);
		CHECK(write(STDOUT_FILENO, "R", 1) == 1);
		CFRunLoopRun();
		CFMessagePortInvalidate(port);
		CFRelease(port);
		return 0;
	}
	CHECK(argc == 1);
	checkname("/tmp/runtime.dylib", "org.mak4.menu.runtime.123");
	checkname("runtime", "org.mak4.menu.runtime.123");
	checkname("/tmp/ş runtime.dylib", "org.mak4.menu.ş runtime.123");
	checkname("/tmp/runtime.dylib.extra",
	    "org.mak4.menu.runtime.dylib.extra.123");
	CHECK(!mak4_control_name("/tmp/", 123));
	CHECK(!mak4_control_name("runtime", 0));
	CHECK(!mak4_control_name(NULL, 123));
	CHECK(!mak4_control_name("\xff", 123));
	CHECK(pipe(pipes) == 0);
	CHECK(posix_spawn_file_actions_init(&actions) == 0);
	CHECK(posix_spawn_file_actions_adddup2(&actions, pipes[1],
	    STDOUT_FILENO) == 0);
	CHECK(posix_spawn_file_actions_addclose(&actions, pipes[0]) == 0);
	CHECK(posix_spawn_file_actions_addclose(&actions, pipes[1]) == 0);
	CHECK(posix_spawn(&owner, argv[0], &actions, NULL, child,
	    environ) == 0);
	posix_spawn_file_actions_destroy(&actions);
	atexit(cleanup);
	close(pipes[1]);
	ready = (struct pollfd){pipes[0], POLLIN, 0};
	CHECK(poll(&ready, 1, 5000) > 0);
	CHECK(read(pipes[0], &byte, 1) == 1 && byte == 'R');
	close(pipes[0]);
	malformed(argv[0], owner, "", 0);
	malformed(argv[0], owner, "set", 3);
	malformed(argv[0], owner, "set\0arg\0extra", 13);
	for (i = 0; i < 3; i++) {
		CHECK(mak4_control_send_image(argv[0], owner, verbs[i],
		    arguments[i], &reply) == 1);
		snprintf(expected, sizeof(expected), "main %d %s %s", i + 1,
		    verbs[i], arguments[i]);
		CHECK(CFDataGetLength(reply) == (CFIndex)strlen(expected));
		CHECK(!memcmp(CFDataGetBytePtr(reply), expected,
		    strlen(expected)));
		CFRelease(reply);
	}
	CHECK(mak4_control_send_image(argv[0], owner, "null", "",
	    &reply) == 1);
	snprintf(expected, sizeof(expected),
	    "ERROR: menu runtime returned no reply.\n");
	CHECK(CFDataGetLength(reply) == (CFIndex)strlen(expected));
	CHECK(!memcmp(CFDataGetBytePtr(reply), expected, strlen(expected)));
	CFRelease(reply);
	i = owner;
	cleanup();
	CHECK(!mak4_control_send_image(argv[0], i, "verify", "", &reply));
	CHECK(!reply);
	puts("PASS: UTF-8 names, framing rejection, null replies, main-thread "
	    "delivery and endpoint removal with owner exit");
	return 0;
}
