#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>

#include "../src/menubar/menubar-ipc.h"

extern char **environ;
static pid_t owner;
static unsigned calls;
static CFMessagePortRef srv_port;

static void
cleanup(void)
{
	if (owner <= 0) return;
	kill(owner, SIGTERM);
	test_wait_pid(owner);
	owner = 0;
}

static const char *
command(const char *verb, const char *argument)
{
	static char reply[1024];

	if (!strcmp(verb, "close")) {
		if (srv_port)
			CFMessagePortInvalidate(srv_port);
		return "PASS: closed.\n";
	}
	snprintf(reply, sizeof(reply), "%s %u %s %s",
	         pthread_main_np() ? "main" : "worker", ++calls, verb,
	         argument);
	return strcmp(verb, "null") ? reply : NULL;
}

static void
check_reply(CFDataRef reply, const char *expected)
{
	CHECK(reply && CFDataGetLength(reply) == (CFIndex)strlen(expected) &&
	    !memcmp(CFDataGetBytePtr(reply), expected, strlen(expected)));
	CFRelease(reply);
}

static void
malformed(const char *path, int pid, const char *bytes, size_t length)
{
	CFStringRef name = mak4_control_name(path, pid);
	CFMessagePortRef port = CFMessagePortCreateRemote(NULL, name);
	CFDataRef request, reply = NULL;

	CFRelease(name);
	CHECK(port);
	request = CFDataCreate(NULL, (const UInt8 *)bytes, (CFIndex)length);
	CHECK(request && CFMessagePortSendRequest(port, 0, request, 5, 5,
	    kCFRunLoopDefaultMode, &reply) == kCFMessagePortSuccess);
	check_reply(reply, "ERROR: malformed menu command.\n");
	CFRelease(request); CFRelease(port);
}

static void
checkname(const char *path, const char *expected)
{
	CFStringRef name = mak4_control_name(path, 123);
	char text[256];

	CHECK(name && CFStringGetCString(name, text, sizeof(text), kCFStringEncodingUTF8) &&
	    !strcmp(text, expected));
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
	CFDataRef reply;
	char byte, expected[1024];
	int pipes[2], i;

	if (argc == 2 && !strcmp(argv[1], "serve")) {
		srv_port =
			mak4_menu_control_listen((const void *)&main, command);
		CHECK(srv_port && write(STDOUT_FILENO, "R", 1) == 1);
		CFRunLoopRun();
		CFMessagePortInvalidate(srv_port);
		CFRelease(srv_port);
		srv_port = NULL;
		return 0;
	}
	CHECK(argc == 1);
	checkname("/tmp/runtime.dylib", "org.mak4.menu.runtime.123");
	checkname("runtime", "org.mak4.menu.runtime.123");
	checkname("/tmp/ş runtime.dylib", "org.mak4.menu.ş runtime.123");
	checkname("/tmp/runtime.dylib.extra", "org.mak4.menu.runtime.dylib.extra.123");
	CHECK(!mak4_control_name("/tmp/", 123) && !mak4_control_name("runtime", 0) &&
	    !mak4_control_name(NULL, 123) && !mak4_control_name("\xff", 123));
	CHECK(pipe(pipes) == 0 && posix_spawn_file_actions_init(&actions) == 0 &&
	    posix_spawn_file_actions_adddup2(&actions, pipes[1], STDOUT_FILENO) == 0 &&
	    posix_spawn_file_actions_addclose(&actions, pipes[0]) == 0 &&
	    posix_spawn_file_actions_addclose(&actions, pipes[1]) == 0 &&
	    posix_spawn(&owner, argv[0], &actions, NULL, child, environ) == 0);
	posix_spawn_file_actions_destroy(&actions);
	atexit(cleanup);
	close(pipes[1]);
	ready = (struct pollfd){pipes[0], POLLIN, 0};
	CHECK(poll(&ready, 1, 5000) > 0 && read(pipes[0], &byte, 1) == 1 && byte == 'R');
	close(pipes[0]);
	malformed(argv[0], owner, "", 0);
	malformed(argv[0], owner, "set", 3);
	malformed(argv[0], owner, "set\0arg\0extra", 13);
	for (i = 0; i < 3; i++) {
		CHECK(mak4_control_send_image(argv[0], owner, verbs[i], arguments[i], &reply) == 1);
		snprintf(expected, sizeof(expected), "main %d %s %s", i + 1, verbs[i], arguments[i]);
		check_reply(reply, expected);
	}
	CHECK(mak4_control_send_image(argv[0], owner, "null", "", &reply) ==
	      1);
	check_reply(reply, "ERROR: menu runtime returned no reply.\n");
	CHECK(mak4_control_send_image(argv[0], owner, "close", "", &reply) ==
	      1);
	check_reply(reply, "PASS: closed.\n");
	i = owner;
	cleanup();
	CHECK(!mak4_control_send_image(argv[0], i, "verify", "", &reply) && !reply);
	puts("PASS: UTF-8 names, framing rejection, null replies, main-thread delivery and endpoint removal with owner exit");
	return 0;
}
