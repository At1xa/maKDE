#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <mach-o/dyld.h>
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
	if (owner <= 0)
		return;
	kill(owner, SIGTERM);
	test_wait_pid(owner);
	owner = 0;
}

static const char *
command(const char *verb, const char *argument)
{
	static char reply[2048];

	if (!strcmp(verb, "close")) {
		if (srv_port)
			CFMessagePortInvalidate(srv_port);
		return "PASS: closed.\n";
	}
	snprintf(reply, sizeof(reply), "%s %u [%s] [%s]",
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

static CFDataRef
send_raw(const char *path, int pid, const void *bytes, size_t length)
{
	CFStringRef name = mkd_control_name(path, pid);
	CFMessagePortRef port = CFMessagePortCreateRemote(NULL, name);
	CFDataRef request, reply = NULL;

	CFRelease(name);
	CHECK(port);
	request = CFDataCreate(NULL, (const UInt8 *)bytes, (CFIndex)length);
	CHECK(request && CFMessagePortSendRequest(
				 port, 0, request, 5, 5, kCFRunLoopDefaultMode,
				 &reply) == kCFMessagePortSuccess);
	CFRelease(request);
	CFRelease(port);
	return reply;
}

static void
checkname(const char *path, const char *expected)
{
	CFStringRef name = mkd_control_name(path, 123);
	char text[512];

	CHECK(name &&
	      CFStringGetCString(name, text, sizeof(text),
	                         kCFStringEncodingUTF8) &&
	      !strcmp(text, expected));
	CFRelease(name);
}

static void
test_name_and_reply_boundaries(void)
{
	static const struct {
		const char *in, *want;
	} good_names[] = {
		{ "/tmp/runtime.dylib", "org.makde.menu.runtime.123" },
		{ "runtime", "org.makde.menu.runtime.123" },
		{ "/tmp/\xc5\x9f runtime.dylib",
		  "org.makde.menu.\xc5\x9f runtime.123" },
		{ "/tmp/runtime.dylib.extra",
		  "org.makde.menu.runtime.dylib.extra.123" },
		/* Exact ".dylib" (len == 6, not > 6) is NOT stripped. */
		{ "/tmp/.dylib", "org.makde.menu..dylib.123" },
		{ "a.dylib", "org.makde.menu.a.123" },
		{ "/a/b/\xe6\x97\xa5\xe6\x9c\xac.dylib",
		  "org.makde.menu.\xe6\x97\xa5\xe6\x9c\xac.123" },
	};
	static const char *const bad_paths[] = {
		NULL, "", "/", "/tmp/", "\xff", "\xc0\xaf", "\xe0\x80",
	};
	static const int bad_pids[] = { 0, -1, INT_MIN };
	char long_path[300], long_want[360];
	const char *r1, *r2;
	size_t i;

	for (i = 0; i < TEST_LEN(good_names); i++)
		checkname(good_names[i].in, good_names[i].want);
	for (i = 0; i < TEST_LEN(bad_paths); i++)
		CHECK(!mkd_control_name(bad_paths[i], 123));
	for (i = 0; i < TEST_LEN(bad_pids); i++)
		CHECK(!mkd_control_name("runtime", bad_pids[i]));

	/* Long UTF-8 path stem (~240 bytes). */
	strcpy(long_path, "/tmp/");
	strcpy(long_want, "org.makde.menu.");
	for (i = 0; i < 60; i++) {
		strcat(long_path, "\xc5\x9f"
		                  "ab");
		strcat(long_want, "\xc5\x9f"
		                  "ab");
	}
	strcat(long_path, ".dylib");
	strcat(long_want, ".123");
	checkname(long_path, long_want);

	/* mkd_command_reply contract. */
	CHECK(!strcmp(mkd_command_reply(NULL, "ok"),
	              "ERROR: reply allocation failed.\n"));
	CHECK(!strcmp(mkd_command_reply("k", NULL),
	              "ERROR: reply allocation failed.\n"));
	r1 = mkd_command_reply("test", "PASS: first\n");
	CHECK(r1 && !strcmp(r1, "PASS: first\n"));
	r2 = mkd_command_reply("test", "PASS: second\n");
	CHECK(r2 && !strcmp(r2, "PASS: second\n"));
}

static void
test_framing_table(const char *self_path, pid_t srv_pid)
{
	static const struct {
		const char *bytes;
		size_t len;
	} bad_frames[] = {
		{ "", 0 },
		{ "\0", 1 },
		{ "a", 1 },
		{ "ab", 2 },
		{ "a\0", 2 },
		{ "\0a", 2 },
		{ "set", 3 },
		{ "set\0arg", 7 },
		{ "set\0arg\0extra", 13 },
		{ "set\0a\0b\0", 8 },
		{ "set\0arg\0\0", 9 },
	};
	static const struct {
		const char *bytes;
		size_t len;
		const char *want_verb;
		const char *want_arg;
	} edge_valid[] = {
		{ "\0\0", 2, "", "" },
		{ "\0arg\0", 5, "", "arg" },
		{ "v\0\0", 3, "v", "" },
		{ "raw\0\xff\xfe\0", 7, "raw", "\xff\xfe" },
	};
	char long_utf8[1024], expected[2048];
	CFDataRef reply;
	unsigned seq = 0;
	size_t i;

	for (i = 0; i < TEST_LEN(bad_frames); i++) {
		reply = send_raw(self_path, srv_pid, bad_frames[i].bytes,
		                 bad_frames[i].len);
		check_reply(reply, "ERROR: malformed menu command.\n");
	}

	/* Valid edge frames: empty verb, empty arg, non-UTF-8 raw bytes. */
	for (i = 0; i < TEST_LEN(edge_valid); i++) {
		reply = send_raw(self_path, srv_pid, edge_valid[i].bytes,
		                 edge_valid[i].len);
		snprintf(expected, sizeof(expected), "main %u [%s] [%s]",
		         ++seq, edge_valid[i].want_verb,
		         edge_valid[i].want_arg);
		check_reply(reply, expected);
	}

	/* Standard verbs + long UTF-8 path argument. */
	{
		static const char *const verbs[] = { "verify", "set",
		                                     "restore" };
		static const char *const args[] = {
			"", "a path with spaces/\xc5\x9f", ""
		};

		for (i = 0; i < TEST_LEN(verbs); i++) {
			CHECK(mkd_control_send_image(self_path, srv_pid,
			                             verbs[i], args[i],
			                             &reply) == 1);
			snprintf(expected, sizeof(expected),
			         "main %u [%s] [%s]", ++seq, verbs[i],
			         args[i]);
			check_reply(reply, expected);
		}
	}

	long_utf8[0] = '\0';
	for (i = 0; i < 120; i++)
		strcat(long_utf8, "/\xc5\x9f"
		                  "dir");
	CHECK(mkd_control_send_image(self_path, srv_pid, "set", long_utf8,
	                             &reply) == 1);
	snprintf(expected, sizeof(expected), "main %u [set] [%s]", ++seq,
	         long_utf8);
	check_reply(reply, expected);

	CHECK(mkd_control_send_image(self_path, srv_pid, "null", "", &reply) ==
	      1);
	check_reply(reply, "ERROR: menu runtime returned no reply.\n");
	CHECK(mkd_control_send_image(self_path, srv_pid, "close", "",
	                             &reply) == 1);
	check_reply(reply, "PASS: closed.\n");
}

int
test_menubar_control_port_serve(void)
{
	srv_port = mkd_menu_control_listen(
		(const void *)&test_menubar_control_port_serve, command);
	CHECK(srv_port && write(STDOUT_FILENO, "R", 1) == 1);
	CFRunLoopRun();
	CFMessagePortInvalidate(srv_port);
	CFRelease(srv_port);
	srv_port = NULL;
	return 0;
}

static int
run_control_port_client(void)
{
	char self_path[PATH_MAX];
	uint32_t psz = (uint32_t)sizeof(self_path);
	char *child[3];
	posix_spawn_file_actions_t actions;
	struct pollfd ready;
	CFDataRef reply = NULL;
	char byte;
	int pipes[2];
	pid_t dead_pid;

	CHECK(_NSGetExecutablePath(self_path, &psz) == 0);
	child[0] = self_path;
	child[1] = "serve";
	child[2] = NULL;
	test_name_and_reply_boundaries();
	CHECK(pipe(pipes) == 0 &&
	      posix_spawn_file_actions_init(&actions) == 0 &&
	      posix_spawn_file_actions_adddup2(&actions, pipes[1],
	                                       STDOUT_FILENO) == 0 &&
	      posix_spawn_file_actions_addclose(&actions, pipes[0]) == 0 &&
	      posix_spawn_file_actions_addclose(&actions, pipes[1]) == 0 &&
	      posix_spawn(&owner, self_path, &actions, NULL, child, environ) ==
	              0);
	posix_spawn_file_actions_destroy(&actions);
	atexit(cleanup);
	close(pipes[1]);
	ready = (struct pollfd){ pipes[0], POLLIN, 0 };
	CHECK(poll(&ready, 1, 5000) > 0 && read(pipes[0], &byte, 1) == 1 &&
	      byte == 'R');
	close(pipes[0]);

	test_framing_table(self_path, owner);

	dead_pid = owner;
	cleanup();
	CHECK(!mkd_control_send_image(self_path, dead_pid, "verify", "",
	                              &reply) &&
	      !reply);
	puts("PASS: UTF-8 names, framing boundary table, null replies, "
	     "main-thread delivery and endpoint removal with owner exit");
	return 0;
}

MKD_CONTROL_PORT_MAIN(run_control_port_client, test_menubar_control_port_serve)
