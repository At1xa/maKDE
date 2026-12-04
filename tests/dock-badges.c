/*
 * Badge path into the panel: a real AppKit client's NSDockTile label reaches
 * mak4-dockd (redirected to an isolated name), MAK4DockBadges and the task
 * model.
 */
#define TEST_APPKIT
#include "helpers.h"
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <spawn.h>
#include <stddef.h>
#include <stdint.h>

#include "../src/objc-class.h"
#include "../src/panel/dock-badges.h"
#include "../src/panel/dock-items.h"

extern char **environ;

struct fixture_data {
	id source_apps;
};

struct stop_cb_ctx {
	id parser;
};

struct badge_wait_ctx {
	id model;
	id url;
	const char *want;
};

static unsigned failures;
static Class fixture_class;
static ptrdiff_t fixture_offset;

static void
check(int pass, const char *name)
{
	printf("%s: %s\n", pass ? "PASS" : "FAIL", name);
	if (!pass)
		++failures;
}

static int
service_found(const char *service)
{
	mach_port_t port = MACH_PORT_NULL;
	int found = bootstrap_look_up(bootstrap_port, service, &port) ==
	            KERN_SUCCESS;

	if (found)
		mach_port_deallocate(mach_task_self(), port);
	return found;
}

static int
wait_service_present(void *ctx)
{
	return service_found((const char *)ctx);
}

static int
wait_service_absent(void *ctx)
{
	return !service_found((const char *)ctx);
}

static struct fixture_data *
fixture_state(id self)
{
	return (struct fixture_data *)((char *)self + fixture_offset);
}

static void
fixture_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_dock_items_class() };

	mak4_assign(&fixture_state(self)->source_apps, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
fixture_read_prefs(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MSG(id, CLS("NSDictionary"), "dictionary");
}

static id
fixture_running_apps(id self, SEL cmd)
{
	id apps = fixture_state(self)->source_apps;

	(void)cmd;
	return apps ? apps : MSG(id, CLS("NSArray"), "array");
}

static id
fixture_create(void)
{
	Class type;
	id obj;

	if (!fixture_class) {
		type = mak4_class_allocate(mak4_dock_items_class(),
		                           "BadgeFixtureItems_",
		                           &fixture_class);
		REQUIRE(type != Nil, "allocate BadgeFixtureItems");
		REQUIRE(mak4_class_ivar(type, "fdata",
		                        sizeof(struct fixture_data),
		                        "{BadgeFixtureData=}"),
		        "add fixture ivar");
		REQUIRE(mak4_class_method(type, "dealloc",
		                          (IMP)fixture_dealloc, NULL),
		        "add dealloc");
		REQUIRE(mak4_class_method(type, "readPreferences",
		                          (IMP)fixture_read_prefs, NULL),
		        "add readPreferences");
		REQUIRE(mak4_class_method(type, "runningApplications",
		                          (IMP)fixture_running_apps, NULL),
		        "add runningApplications");
		objc_registerClassPair(type);
		fixture_offset = ivar_getOffset(
			class_getInstanceVariable(type, "fdata"));
		fixture_class = type;
	}
	obj = MSG(id, MSG(id, (id)fixture_class, "alloc"), "init");
	return MSG(id, obj, "autorelease");
}

static id
badge_of(id model, id url)
{
	id items = MSG(id, model, "items");
	unsigned long i, n = mak4_count(items);
	id item, u;

	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		u = mak4_get(item, "url");
		if (u && MSG1(BOOL, u, "isEqual:", id, url))
			return mak4_get(item, "badge");
	}
	return nil;
}

static int
wait_badge_eq(void *ctx)
{
	struct badge_wait_ctx *w = ctx;
	id b = badge_of(w->model, w->url);

	if (!w->want)
		return b == nil;
	return b != nil && MSG1(BOOL, b, "isEqual:", id, STR(w->want));
}

static void
on_count_changed(id labels, void *ctx)
{
	unsigned long *changes = ctx;

	(void)labels;
	++(*changes);
}

static void
on_count_ready(void *ctx)
{
	unsigned long *readies = ctx;

	++(*readies);
}

static void
on_stop_on_4(id labels, void *ctx)
{
	struct stop_cb_ctx *sc = ctx;
	id v = labels ? MSG1(id, labels, "objectForKey:", id,
	                     mak4_integer(40)) :
	                nil;

	if (v && MSG1(BOOL, v, "isEqual:", id, STR("4")))
		mak4_dock_badges_stop(sc->parser);
}

static void
on_forward_badges(id labels, void *ctx)
{
	id model = (id)ctx;

	MSG1(void, model, "setBadges:", id, labels);
}

static int
dict_eq_one(id dict, int pid, const char *label)
{
	id v;

	if (mak4_count(dict) != 1)
		return 0;
	v = MSG1(id, dict, "objectForKey:", id,
	         MSG1(id, CLS("NSNumber"), "numberWithInt:", int, pid));
	return v && MSG1(BOOL, v, "isEqual:", id, STR(label));
}

static int
spawn_client(const char *probe, const char *dylib, const char *service,
             int exit_with_badge, pid_t *out_pid, int *out_wfd)
{
	int pfd[2], devnull, err;
	char dyld_env[PATH_MAX + 32], svc_env[256];
	char *argv[6];
	char **envp;
	size_t n = 0, i, out = 0;
	posix_spawn_file_actions_t actions;
	pid_t child = 0;

	if (pipe(pfd) < 0)
		return 0;
	devnull = open("/dev/null", O_WRONLY);
	snprintf(dyld_env, sizeof(dyld_env), "DYLD_INSERT_LIBRARIES=%s",
	         dylib);
	snprintf(svc_env, sizeof(svc_env), "MAK4_DOCK_TEST_SERVICE=%s",
	         service);
	if (environ) {
		while (environ[n])
			n++;
	}
	envp = malloc((n + 3) * sizeof(char *));
	REQUIRE(envp != NULL, "alloc envp");
	for (i = 0; i < n; i++) {
		if (!strncmp(environ[i], "DYLD_INSERT_LIBRARIES=", 22) ||
		    !strncmp(environ[i], "MAK4_DOCK_TEST_SERVICE=", 23))
			continue;
		envp[out++] = environ[i];
	}
	envp[out++] = dyld_env;
	envp[out++] = svc_env;
	envp[out] = NULL;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, pfd[0], STDIN_FILENO);
	if (devnull >= 0)
		posix_spawn_file_actions_adddup2(&actions, devnull,
		                                 STDOUT_FILENO);
	posix_spawn_file_actions_addclose(&actions, pfd[0]);
	posix_spawn_file_actions_addclose(&actions, pfd[1]);
	if (devnull >= 0)
		posix_spawn_file_actions_addclose(&actions, devnull);
	argv[0] = (char *)probe;
	argv[1] = "--label";
	argv[2] = "12";
	argv[3] = "--hold";
	argv[4] = exit_with_badge ? "--exit-with-badge" : NULL;
	argv[5] = NULL;
	err = posix_spawn(&child, probe, &actions, NULL, argv, envp);
	posix_spawn_file_actions_destroy(&actions);
	free(envp);
	close(pfd[0]);
	if (devnull >= 0)
		close(devnull);
	if (err) {
		close(pfd[1]);
		return 0;
	}
	*out_pid = child;
	*out_wfd = pfd[1];
	return 1;
}

static void
recv_str(id parser, const char *s)
{
	mak4_dock_badges_receive(parser, s, strlen(s));
}

static void
consume_str(id parser, const char *s)
{
	mak4_dock_badges_consume(parser, s, strlen(s));
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	id parser, badges, model, error = nil, app_dict, arr, url;
	unsigned long changes = 0, readies = 0;
	struct stop_cb_ctx stop_ctx;
	struct badge_wait_ctx wait_ctx;
	char service[128], urlbuf[128];
	int exit_with_badge, wfd;
	pid_t client_pid;

	if (argc != 4) {
		fputs("usage: dock-badges-test MAK4_DOCKD CLIENT_PROBE "
		      "REDIRECT_DYLIB\n",
		      stderr);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	test_app_init(0);
	parser = mak4_dock_badges_create("/nonexistent",
	                                 "org.mak4.dockd.unused");
	mak4_dock_badges_set_changed(parser, on_count_changed, &changes);
	recv_str(parser, "{\"pid\":40,\"pidVersion\":1,\"label\":\"3\","
	                 "\"event\":\"set\"}");
	recv_str(parser, "{\"pid\":40,\"pidVersion\":2,\"label\":null,"
	                 "\"event\":\"exit\"}");
	check(dict_eq_one(mak4_dock_badges_copy(parser), 40, "3"),
	      "An exit for another incarnation of a reused pid keeps the "
	      "badge");
	recv_str(parser, "not json");
	recv_str(parser, "{\"pid\":-1,\"pidVersion\":1,\"label\":\"x\","
	                 "\"event\":\"set\"}");
	recv_str(parser, "{\"pid\":40,\"pidVersion\":1,\"label\":\"3\","
	                 "\"event\":\"set\"}");
	check(changes == 1, "Malformed and repeated events publish nothing");
	recv_str(parser, "{\"pid\":40,\"pidVersion\":1,\"label\":null,"
	                 "\"event\":\"clear\"}");
	check(!mak4_count(mak4_dock_badges_copy(parser)) && changes == 2,
	      "A clear from the owning incarnation removes the badge");
	mak4_dock_badges_set_ready(parser, on_count_ready, &readies);
	recv_str(parser, "{\"event\":\"listening\"}");
	recv_str(parser, "{\"event\":\"serving\"}");
	check(readies == 1 && changes == 2,
	      "The listening line reports readiness and changes no badge");

	consume_str(parser, "{\"pid\":40,\"pidVersion\":1,\"label\":\"1\","
	                    "\"event\":\"set\"}\ninvalid\n"
	                    "{\"pid\":40,\"pidVersion\":1,\"label\":\"2\","
	                    "\"event\":\"set\"}\n{\"pid\":40,");
	check(changes == 4 &&
	              dict_eq_one(mak4_dock_badges_copy(parser), 40, "2"),
	      "A batch publishes valid events in order and retains its "
	      "partial "
	      "final line");
	consume_str(parser,
	            "\"pidVersion\":1,\"label\":\"3\",\"event\":\"set\"}\n");
	check(changes == 5 &&
	              dict_eq_one(mak4_dock_badges_copy(parser), 40, "3"),
	      "The next read completes a split badge event exactly once");
	stop_ctx.parser = parser;
	mak4_dock_badges_set_changed(parser, on_stop_on_4, &stop_ctx);
	consume_str(parser, "{\"pid\":40,\"pidVersion\":1,\"label\":\"4\","
	                    "\"event\":\"set\"}\n"
	                    "{\"pid\":40,\"pidVersion\":1,\"label\":\"5\","
	                    "\"event\":\"set\"}\n");
	check(!mak4_count(mak4_dock_badges_copy(parser)),
	      "Stopping from a callback discards the remaining batch");

	snprintf(service, sizeof(service), "org.mak4.dockd.test.badges.%d",
	         (int)getpid());
	badges = mak4_dock_badges_create(argv[1], service);
	model = fixture_create();
	MSG(void, model, "start");
	mak4_dock_badges_set_changed(badges, on_forward_badges, model);
	check(mak4_dock_badges_start(badges, &error) &&
	              mak4_dock_badges_running(badges),
	      "Panel starts its badge daemon as a child");
	check(test_pump_runloop_until(wait_service_present, service, 5.0),
	      "Badge daemon publishes its service");
	for (exit_with_badge = 0; exit_with_badge <= 1; exit_with_badge++) {
		if (!spawn_client(argv[2], argv[3], service, exit_with_badge,
		                  &client_pid, &wfd)) {
			check(0, "launch native badge client");
			break;
		}
		snprintf(urlbuf, sizeof(urlbuf),
		         "file:///Applications/Badge%d.app", (int)client_pid);
		url = STR(urlbuf);
		app_dict = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(app_dict, "url", url);
		mak4_put(app_dict, "bundleIdentifier", STR("test.badge"));
		mak4_put(app_dict, "pid",
		         MSG1(id, CLS("NSNumber"), "numberWithInt:", int,
		              (int)client_pid));
		mak4_put(app_dict, "active", mak4_boolean(0));
		mak4_put(app_dict, "hidden", mak4_boolean(0));
		arr = MSG1(id, CLS("NSArray"), "arrayWithObject:", id,
		           app_dict);
		CFRelease(app_dict);
		mak4_assign(&fixture_state(model)->source_apps, arr);
		MSG(void, model, "refresh");
		wait_ctx.model = model;
		wait_ctx.url = url;
		wait_ctx.want = "12";
		check(test_pump_runloop_until(wait_badge_eq, &wait_ctx, 5.0),
		      exit_with_badge ?
		              "Second client's badge reaches its task" :
		              "Native client's badge reaches its task in the "
		              "panel model");
		if (exit_with_badge) {
			close(wfd);
			wfd = -1;
		} else {
			if (write(wfd, "c", 1) != 1)
				check(0, "write clear byte");
		}
		wait_ctx.want = NULL;
		check(test_pump_runloop_until(wait_badge_eq, &wait_ctx, 5.0),
		      exit_with_badge ? "Owner exit removes the task badge" :
		                        "Native clear removes the task badge");
		if (wfd >= 0)
			close(wfd);
		test_wait_pid(client_pid);
	}
	mak4_dock_badges_stop(badges);
	check(!mak4_dock_badges_running(badges),
	      "Stopping the panel stops its badge daemon");
	check(mak4_dock_badges_start(badges, &error) &&
	              mak4_dock_badges_running(badges),
	      "Immediate restart starts a new child after the old service is "
	      "released");
	check(test_pump_runloop_until(wait_service_present, service, 5.0) &&
	              mak4_dock_badges_running(badges),
	      "Restarted child owns the service and survives stale "
	      "termination "
	      "callbacks");
	mak4_dock_badges_stop(badges);
	check(test_pump_runloop_until(wait_service_absent, service, 5.0),
	      "Badge daemon releases its service");
	MSG(void, model, "stop");
	puts(failures ? "Dock badges: FAILED" : "Dock badges: passed");
	objc_autoreleasePoolPop(pool);
	return failures ? 1 : 0;
}
