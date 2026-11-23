#include "helpers.h"
int fixture_kill(pid_t pid, int signal);
int fixture_execvp(const char *file, char *const argv[]);
#define kill fixture_kill
#define execvp fixture_execvp
#define mak4_user_process_named fixture_process_named
#define mak4_panel_alive fixture_panel_alive
#define mak4_panel_stop fixture_panel_stop
#define mak4_panel_spawn fixture_panel_spawn
#define mak4_native_menubar_present(ms) 1
#define mak4_native_menubar_retired(ms) 1
#define main mak4_main
#include "../src/mak4.c"
#undef main
#undef kill
#undef execvp
#undef mak4_user_process_named
#undef mak4_panel_alive
#undef mak4_panel_stop
#undef mak4_panel_spawn
#undef mak4_native_menubar_present
#undef mak4_native_menubar_retired

int
fixture_process_named(const char *name)
{
	CHECK(name && *name);
	return 12345;
}

int
fixture_kill(pid_t pid, int signal)
{
	FILE *trace = fopen(getenv("MAK4_FIXTURE_TRACE"), "a");

	CHECK(trace && pid == 12345);
	fprintf(trace, "signal\t%d\t%d\n", pid, signal);
	CHECK(fclose(trace) == 0);
	if (signal && getenv("MAK4_FIXTURE_FAIL") &&
	    !strcmp(getenv("MAK4_FIXTURE_FAIL"), "restart")) {
		errno = EPERM;
		return -1;
	}
	if (!signal) {
		errno = ESRCH;
		return -1;
	}
	return 0;
}

int
fixture_execvp(const char *file, char *const argv[])
{
	const char *tool = getenv("MAK4_FIXTURE_LAUNCHCTL");
	char *paths, *part, *save = NULL, *path;
	int error = ENOENT;

	if (!strcmp(file, "/bin/launchctl") && tool)
		return execv(tool, argv);
	if (strchr(file, '/'))
		return execv(file, argv);
	paths = copy_string(getenv("PATH"));
	for (part = strtok_r(paths, ":", &save); part;
	    part = strtok_r(NULL, ":", &save)) {
		path = pathf("%s/%s", part, file);
		execv(path, argv);
		error = errno;
		free(path);
		if (error != ENOENT && error != ENOTDIR)
			break;
	}
	free(paths);
	errno = error;
	return -1;
}

int
fixture_panel_alive(const char *path)
{
	return file_exists(path);
}

int
fixture_panel_stop(const char *path, int drain_ms)
{
	char *serving = pathf("%s.serving", path);

	CHECK(!drain_ms == !strstr(path, "/host.pid"));
	unlink(path);
	unlink(serving);
	free(serving);
	return 0;
}

static void
wait_for_file(const char *dir, const char *name)
{
	char *file = pathf("%s/%s", dir, name);
	int i;

	for (i = 0; i < 200 && !file_exists(file); i++)
		usleep(10000);
	CHECK(file_exists(file));
	free(file);
}

pid_t
fixture_panel_spawn(const char *path, const char *log, char *const argv[],
    int timeout_ms, int serving)
{
	const char *fail = getenv("MAK4_FIXTURE_FAIL");
	const char *barrier = getenv("MAK4_FIXTURE_MENU_BARRIER");

	CHECK(log && argv[0] && timeout_ms > 0);
	if (strstr(path, "/host.pid")) {
		if (fail && !strcmp(fail, "host-start"))
			return -1;
		{
			char *file = pathf("%s.serving", path);
			CHECK(write_text(file, "ready\n") == 0);
			free(file);
		}
		if (serving >= 0) {
			CHECK(write(serving, "S", 1) == 1);
			close(serving);
		}
		if (getenv("MAK4_FIXTURE_HOST_DELAY") && barrier)
			wait_for_file(barrier, "status");
		if (fail && !strcmp(fail, "host-ready"))
			return -1;
	}
	if (barrier && strstr(path, "/menus.pid"))
		usleep(200000);
	CHECK(write_text(path, "12345 fixture\n") == 0);
	return 12345;
}

static int
fixture(int argc, char **argv)
{
	const char *name = strrchr(argv[0], '/');
	const char *fail = getenv("MAK4_FIXTURE_FAIL");
	FILE *trace;
	int i;

	name = name ? name + 1 : argv[0];
	trace = fopen(getenv("MAK4_FIXTURE_TRACE"), "a");
	CHECK(trace);
	fprintf(trace, "%s", name);
	for (i = 1; i < argc; i++)
		fprintf(trace, "\t%s", argv[i]);
	fputc('\n', trace);
	CHECK(fclose(trace) == 0);
	if (!strcmp(name, "mak4-root")) {
		if (argc == 3)
			return 0;
		CHECK(argc > 3);
		execv(argv[3], argv + 3);
		return 127;
	}
	if (!strcmp(name, "mak4-report")) {
		char *text;
		int status = 0;

		if (argc >= 5 && !strcmp(argv[1], "row")) {
			char *path = pathf("%s/%s.rc", argv[2], argv[4]);
			text = read_text(path);
			status = text ? atoi(text) : 0;
			free(text);
			free(path);
		}
		puts("PASS: fixture report");
		return status;
	}
	if (!strcmp(name, "mak4-windowserver")) {
		const char *ov = getenv("MAK4_ROOT");
		char *loaded = (ov && *ov)
		    ? pathf("%s/mak4/fixture-overview-loaded", ov) : NULL;
		const char *msg = "PASS: fixture server\n";
		int rc = 0;

		CHECK(argc == 5);
		if (fail && !strcmp(fail, argv[1])) {
			msg = "ERROR: fixture server failure\n";
			rc = 1;
		} else if (!strcmp(argv[1], "overview-load")) {
			if (loaded)
				test_write_text(loaded, "");
			msg = "PASS: wallpaper runtime loaded.\n";
		} else if (!strcmp(argv[1], "overview-unload")) {
			if (loaded)
				unlink(loaded);
			msg = "HALT: wallpaper runtime unloaded.\n";
		} else if (!strcmp(argv[1], "overview-status")) {
			int on = loaded && file_exists(loaded) &&
			    !getenv("MAK4_FIXTURE_OVERVIEW_HALT");
			msg = on ? "PASS: wallpaper runtime loaded.\n"
			         : "HALT: wallpaper runtime is not loaded.\n";
		}
		free(loaded);
		CHECK(write_text(argv[4], msg) == 0);
		return rc;
	}
	if (!strcmp(name, "defaults")) {
		CHECK(argc >= 4);
		if (!strcmp(argv[3], "Absent"))
			return 1;
		if (!strcmp(argv[1], "write") && argc == 6 &&
		    !strcmp(argv[4], "-bool") && strcmp(argv[5], "true") &&
		    strcmp(argv[5], "false"))
			return 2;
		if (fail && !strcmp(fail, "defaults") && !strcmp(argv[1], "write"))
			return 1;
		puts("1");
		return 0;
	}
	if (!strcmp(name, "foldericon-core")) {
		char *body;

		CHECK(argc >= 3);
		if (!strcmp(argv[1], "prepare")) {
			CHECK(argc == 6);
			test_write_textf(argv[3], "manifest.tsv",
			    "bitmap\tbefore\tafter\n");
			body = pathf("match\n%s\n%s\n", argv[2], argv[5]);
			test_write_textf(argv[3], "fit.txt", body);
			free(body);
		} else if (!strcmp(argv[1], "status")) {
			for (i = 2; i < argc; i++)
				printf("none\t%s\n", argv[i]);
			return 0;
		}
		puts("PASS: fixture icon cache");
		return 0;
	}
	if (!strcmp(name, "luajit")) {
		CHECK(argc >= 3);
		name = strrchr(argv[1], '/');
		CHECK(name);
		name++;
		if (!strcmp(name, "runtime")) {
			CHECK(argc >= 5);
			if (!strcmp(argv[4], "tidy"))
				return 0;
			if (!strcmp(argv[4], "app")) {
				puts("fixture-owner");
				return 0;
			}
			if (!strcmp(argv[4], "pid") ||
			    !strcmp(argv[4], "launched")) {
				puts("12345");
				return 0;
			}
			if (!strcmp(argv[4], "load")) {
				CHECK(getenv("MAK4_RELAUNCH"));
				if (!strcmp(getenv("MAK4_RELAUNCH"), "0")) {
					CHECK(argc == 6 &&
					    !strcmp(argv[5], "finder-preview"));
				} else if (getenv("MAK4_FIXTURE_AGGREGATE")) {
					char *p = pathf("%s/mak4/restart-Finder",
					    getenv("MAK4_ROOT"));
					CHECK(!strcmp(getenv("MAK4_RELAUNCH"),
					    file_exists(p) ? "force" : "1"));
					free(p);
				}
				return 0;
			}
			CHECK(!strcmp(argv[4], "run"));
			CHECK(argc >= 8);
			if (!strcmp(argv[5], "dock-background") &&
			    !strcmp(argv[7], "fade-off")) {
				puts("ERROR: absent fade runtime");
				return 1;
			}
			puts("PASS: fixture runtime");
			return 0;
		}
		CHECK(!strcmp(name, "status-owners"));
		if (!strcmp(argv[2], "apply")) {
			const char *sub = strstr(argv[4], "/menu-bar-host/")
			    ? "menu-bar-host" : "panel";
			const char *barrier = getenv("MAK4_FIXTURE_MENU_BARRIER");
			char *host = pathf("%s/mak4/%s/host.pid",
			    getenv("MAK4_ROOT"), sub);
			char *serving = pathf("%s/mak4/%s/host.pid.serving",
			    getenv("MAK4_ROOT"), sub);

			if (getenv("MAK4_FIXTURE_HOST_DELAY"))
				CHECK(!file_exists(host));
			CHECK(file_exists(serving));
			free(host);
			free(serving);
			if (barrier)
				test_write_textf(barrier, "status", "ready\n");
		}
		if (fail && !strcmp(fail, "status"))
			return 1;
		puts("PASS: fixture status owners");
		return 0;
	}
	if (!strcmp(name, "panel-items")) {
		CHECK(argc >= 2);
		if (!strcmp(argv[1], "server-settings")) {
			if (fail && !strcmp(fail, "server-settings"))
				return 1;
			puts("outputs-retire 41 46 51 48\nkawase-off");
		} else if (!strcmp(argv[1], "blur")) {
			puts("0 100 1");
		} else if (!strcmp(argv[1], "background")) {
			puts("41 46 51");
		}
		return 0;
	}
	if (!strcmp(name, "menubar-bar") && argc >= 3 &&
	    !strcmp(argv[2], "on")) {
		const char *barrier = getenv("MAK4_FIXTURE_MENU_BARRIER");

		if (barrier)
			wait_for_file(barrier, "status");
		if (fail && !strcmp(fail, "menus"))
			return 1;
	}
	puts("PASS: fixture native tool");
	return 0;
}

static void
check_reports(const char *directory)
{
	DIR *dir = opendir(directory);
	struct dirent *entry;
	char *path, *text;
	size_t length, count = 0;

	CHECK(dir);
	while ((entry = readdir(dir))) {
		length = strlen(entry->d_name);
		if (length < 3 || strcmp(entry->d_name + length - 3, ".rc"))
			continue;
		path = pathf("%s/%s", directory, entry->d_name);
		text = read_text(path);
		CHECK(text && !strcmp(text, "0\n"));
		free(path);
		free(text);
		count++;
	}
	closedir(dir);
	CHECK(count > 0);
}

static void
check_trace_order(const char *trace, const char *const *needles, size_t count)
{
	char *text = read_text(trace);
	const char *prev = text, *cur;
	size_t i;

	CHECK(text != NULL);
	for (i = 0; i < count; i++) {
		cur = strstr(text, needles[i]);
		CHECK(cur != NULL && cur >= prev);
		prev = cur;
	}
	free(text);
}

static char *
read_rel(const char *dir, const char *name)
{
	char *p = pathf("%s/%s", dir, name);
	char *t = read_text(p);

	free(p);
	return t;
}

static void
expect_panel_on_fail(const char *tmp, const char *trace, const char *barrier_sub,
    int delay, const char *fail_val, int want_apply)
{
	char *barrier = barrier_sub ? pathf("%s/%s", tmp, barrier_sub) : NULL;
	char *text;
	pid_t child;

	if (barrier) {
		mkdir_p(barrier);
		CHECK(setenv("MAK4_FIXTURE_MENU_BARRIER", barrier, 1) == 0);
	}
	if (delay)
		CHECK(setenv("MAK4_FIXTURE_HOST_DELAY", "1", 1) == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(setenv("MAK4_FIXTURE_FAIL", fail_val, 1) == 0);
	child = fork_checked();
	if (!child)
		_exit(panel_cmd(1, (char *[]){"on"}));
	CHECK(wait_status(child) != 0);
	CHECK(panel_alive("host") != 0 && panel_alive("menus") != 0);
	if (want_apply >= 0) {
		text = read_text(trace);
		CHECK(text && (strstr(text, "\tapply\t") != NULL) == want_apply);
		free(text);
	}
	unsetenv("MAK4_FIXTURE_FAIL");
	unsetenv("MAK4_FIXTURE_HOST_DELAY");
	unsetenv("MAK4_FIXTURE_MENU_BARRIER");
	if (barrier) {
		remove_tree(barrier);
		free(barrier);
	}
}

static void
check_marked_module(const char *name, char **args)
{
	CHECK(!is_on(name));
	CHECK(module_run(name, "on", 1, args) == 0);
	CHECK(!is_on(name));
	set_mark(name, "on");
	CHECK(is_on(name));
	CHECK(module_run(name, "off", 1, args) == 0);
	CHECK(is_on(name));
	set_mark(name, "off");
	CHECK(!is_on(name));
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX], binary[PATH_MAX];
	const char *tools[] = {
		"bin/luajit", "bin/defaults", "build/mak4-root",
		"build/menubar-bar", "build/menubar-status", "build/panel-items",
		"build/dock-call", "build/window-buttons", "build/foldericon-core",
		"build/appicon-core", "build/launchctl", "build/mak4-report",
		"build/mak4-windowserver"
	};
	char *path, *trace, *text, *backup, *features, *ov, *mb, *db, *pr;
	char *on[] = {"on"}, *off[] = {"off"};
	size_t i;
	pid_t child;

	if (getenv("MAK4_FIXTURE_TRACE")) {
		if (!strcmp(argv[0], getenv("MAK4_FIXTURE_BINARY")))
			return mak4_main(argc, argv);
		return fixture(argc, argv);
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	argv0 = "mak4-lifecycle-test";
	CHECK(realpath(argv[0], binary));
	test_mkdtemp(tmp, sizeof(tmp), "mak4-lifecycle");
	path = copy_string(binary);
	features = pathf("%s/mak4-report", dirname(path));
	free(path);
	test_write_textf(tmp, "job",
	    "5 apps checked, 0 unavailable.\nERROR: actual restoration failure\n");
	test_write_textf(tmp, "job.rc", "1\n");
	CHECK(capture3((char *[]){features, "row", tmp, "Panel", "job", NULL},
	    0, 0, &text) == 1);
	CHECK(strstr(text, "actual restoration failure") &&
	    !strstr(text, "0 unavailable"));
	free(text);
	free(features);

	root = tmp;
	dock_state = pathf("%s/mak4", tmp);
	panel_state = pathf("%s/panel", dock_state);
	menu_bar_state = pathf("%s/menu-bar-host", dock_state);
	overview_state = pathf("%s/overview", dock_state);
	settings = pathf("%s/home/Library/Application Support/mak4", tmp);
	panel_config = pathf("%s/panel.json", settings);
	trace = pathf("%s/trace", tmp);
	CHECK(setenv("MAK4_FIXTURE_TRACE", trace, 1) == 0);
	CHECK(setenv("MAK4_FIXTURE_BINARY", binary, 1) == 0);
	CHECK(setenv("MAK4_ROOT", tmp, 1) == 0);
	CHECK(setenv("TMPDIR", tmp, 1) == 0);
	path = pathf("%s/home", tmp);
	CHECK(setenv("HOME", path, 1) == 0);
	free(path);
	CHECK(setenv("MAK4_BUILT", "1", 1) == 0);
	path = pathf("%s/bin:/usr/bin:/bin:/usr/sbin:/sbin", tmp);
	CHECK(setenv("PATH", path, 1) == 0);
	free(path);
	test_symlink_tools(binary, tmp, tools, LEN(tools));
	path = pathf("%s/build/launchctl", tmp);
	CHECK(setenv("MAK4_FIXTURE_LAUNCHCTL", path, 1) == 0);
	free(path);
	{
		char *ready = pathf("org.mak4.test.%d.ready", (int)getpid());
		int token;

		CHECK(setenv("MAK4_BUTTONS_READY", ready, 1) == 0);
		CHECK(notify_register_check(ready, &token) == NOTIFY_STATUS_OK);
		CHECK(notify_set_state(token, (uint64_t)getpid()) ==
		    NOTIFY_STATUS_OK);
		free(ready);
	}

	path = pathf("%s/menu-barrier", tmp);
	mkdir_p(path);
	CHECK(setenv("MAK4_FIXTURE_MENU_BARRIER", path, 1) == 0);
	CHECK(setenv("MAK4_FIXTURE_HOST_DELAY", "1", 1) == 0);
	CHECK(panel_cmd(1, on) == 0);
	unsetenv("MAK4_FIXTURE_HOST_DELAY");
	unsetenv("MAK4_FIXTURE_MENU_BARRIER");
	remove_tree(path);
	free(path);
	CHECK(panel_alive("host") == 0 && panel_alive("menus") == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(panel_cmd(1, off) == 0);
	path = pathf("menubar-bar\t%s\toff\n", root);
	TEST_REJECT_TRACE(trace, "height");
	check_trace_order(trace, (const char *[]){"\trestore\t",
	    "mak4-windowserver\tkawase-off\t",
	    "mak4-windowserver\toutputs-restore\t", path}, 4);
	free(path);
	CHECK(panel_alive("host") != 0 && panel_alive("menus") != 0);
	CHECK(!is_on("panel") && panel_cmd(1, off) == 0);
	features = finder_features_on();
	CHECK(has_word(features, "folderpreview"));
	free(features);
	CHECK(dock_load("force", 1, (char *[]){"finder-preview"}) == 0);
	CHECK(getenv("MAK4_RELAUNCH") == NULL);

	expect_panel_on_fail(tmp, trace, "menu-barrier", 0, "menus", -1);
	expect_panel_on_fail(tmp, trace, "menu-barrier", 0, "status", -1);
	expect_panel_on_fail(tmp, trace, "host-barrier", 0, "host-start", 0);
	expect_panel_on_fail(tmp, trace, "host-barrier", 1, "host-ready", 1);
	expect_panel_on_fail(tmp, trace, NULL, 0, "server-settings", -1);
	CHECK(panel_cmd(1, on) == 0 && panel_cmd(1, off) == 0);

	backup = pathf("%s/backups/finder-tweaks/previous", tmp);
	test_write_text(backup,
	    "domain\tAbsent\t-bool\t<unset>\n"
	    "domain\tEmpty\t-string\t\n"
	    "domain\tEnabled\t-bool\t1\n"
	    "domain\tExisting\t-bool\t0\n");
	CHECK(finder_tweaks("off") == 0 && !file_exists(backup));
	TEST_REJECT_TRACE(trace, "defaults\tdelete\tdomain\tAbsent");
	TEST_EXPECT_TRACE(trace, "defaults\twrite\tdomain\tEmpty\t-string\t\n");
	TEST_EXPECT_TRACE(trace, "defaults\twrite\tdomain\tExisting\t-bool\tfalse\n");
	TEST_EXPECT_TRACE(trace, "defaults\twrite\tdomain\tEnabled\t-bool\ttrue\n");

	CHECK(write_text(backup, "domain\tExisting\t-bool\t0\n") == 0);
	CHECK(setenv("MAK4_FIXTURE_FAIL", "defaults", 1) == 0);
	child = fork_checked();
	if (!child)
		_exit(finder_tweaks("off"));
	CHECK(wait_status(child) != 0 && file_exists(backup));
	CHECK(setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0);
	CHECK(panel_cmd(1, off) != 0 && is_on("panel"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(panel_cmd(1, off) == 0 && !is_on("panel"));

	CHECK(!is_on("menu-bar") && write_text(trace, "") == 0);
	CHECK(menu_bar_cmd("on") == 0 && is_on("menu-bar"));
	CHECK(state_alive_in(menu_bar_state, "host") == 0 &&
	    state_alive_in(menu_bar_state, "menus") == 0);
	TEST_EXPECT_TRACE(trace, "panel-items\tserver-settings\t");
	TEST_EXPECT_TRACE(trace, "panel-items\tstatus\n");
	TEST_EXPECT_TRACE(trace, "\tapply\t");
	TEST_REJECT_TRACE(trace, "dock-call");
	TEST_REJECT_TRACE(trace, "dock-background");
	CHECK(write_text(trace, "") == 0 && menu_bar_cmd("status") == 0);
	TEST_EXPECT_TRACE(trace, "panel-items\tstatus\n");
	TEST_EXPECT_TRACE(trace, "mak4-windowserver\toutputs-status\t");
	TEST_EXPECT_TRACE(trace, "mak4-windowserver\tkawase-status\t");
	TEST_EXPECT_TRACE(trace, "\tstatus\t");
	CHECK(panel_cmd(1, on) == 0 && !is_on("menu-bar") && is_on("panel"));
	CHECK(menu_bar_cmd("on") != 0 && !is_on("menu-bar"));
	CHECK(panel_cmd(1, off) == 0 && !is_on("panel") && menu_bar_cmd("on") == 0);
	CHECK(setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0);
	CHECK(menu_bar_cmd("off") != 0 && is_on("menu-bar"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(write_text(trace, "") == 0 && menu_bar_cmd("off") == 0);
	CHECK(!is_on("menu-bar") && state_alive_in(menu_bar_state, "host") != 0 &&
	    state_alive_in(menu_bar_state, "menus") != 0);
	path = pathf("menubar-bar\t%s\toff\n", root);
	check_trace_order(trace, (const char *[]){"\trestore\t",
	    "mak4-windowserver\tkawase-off\t",
	    "mak4-windowserver\toutputs-restore\t", path}, 4);
	free(path);

	test_write_textf(tmp, "themes/oxygen.tsv", "place\tfolder\tplaces/folder\n");
	path = pathf("%s/assets/icons/places/folder", tmp);
	mkdir_p(path);
	free(path);
	unlink(backup);
	self = binary;
	CHECK(setenv("MAK4_FIXTURE_AGGREGATE", "1", 1) == 0);

	path = pathf("%s/reports-on", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0 && run_all("on", NULL) == 0);
	check_reports(path);
	ov = read_rel(path, "overview");
	mb = read_rel(path, "menu-bar");
	db = read_rel(path, "dock-background");
	CHECK(ov && strstr(ov, "PASS:"));
	CHECK(mb && strstr(mb, "HALT: Menu bar disabled by panel") && !strstr(mb, "OFF:"));
	CHECK(db && strstr(db, "HALT: Dock background disabled by panel") && !strstr(db, "OFF:"));
	free(ov); free(mb); free(db);
	free(path);
	text = read_text(trace);
	CHECK(text && strstr(text, "signal\t12345\t15\n") &&
	    !strstr(strstr(text, "signal\t12345\t15\n") + 1, "signal\t12345\t15\n"));
	free(text);
	check_trace_order(trace, (const char *[]){"foldericon-core\tapply\t",
	    "signal\t12345\t15\n"}, 2);
	check_trace_order(trace, (const char *[]){"defaults\twrite\t",
	    "signal\t12345\t15\n"}, 2);

	path = pathf("%s/reports-off", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0 && run_all("off", NULL) == 0);
	check_reports(path);
	pr = read_rel(path, "panel");
	ov = read_rel(path, "overview");
	mb = read_rel(path, "menu-bar");
	CHECK(pr && strstr(pr, "HALT:") && !strstr(pr, "OFF:"));
	CHECK(ov && strstr(ov, "HALT: Overview off."));
	CHECK(mb && strstr(mb, "NATV:") && !strstr(mb, "OFF:"));
	free(pr); free(ov); free(mb);
	free(path);
	check_trace_order(trace, (const char *[]){"foldericon-core\trestore\t",
	    "signal\t12345\t15\n"}, 2);

	path = pathf("%s/reports-panel-off", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0 && run_all("off", "panel") == 0);
	check_reports(path);
	for (i = 0; i < LEN(modules); i++) {
		char *file = job_file(modules[i].name);
		char *rc = pathf("%s.rc", file);
		text = read_rel(path, rc);
		CHECK(text && !strcmp(text, "0\n"));
		free(text); free(rc); free(file);
	}
	free(path);
	TEST_REJECT_TRACE(trace, "\tapply\t");
	TEST_REJECT_TRACE(trace, "\trestore\t");
	TEST_REJECT_TRACE(trace, "defaults\twrite\t");
	TEST_EXPECT_TRACE(trace, "mak4-report\trow\t");
	TEST_EXPECT_TRACE(trace, "\tOverview\t");
	TEST_EXPECT_TRACE(trace, "\tMenu bar\t");
	TEST_EXPECT_TRACE(trace, "\tDock\t");
	TEST_EXPECT_TRACE(trace, "\tFinder\t");
	TEST_EXPECT_TRACE(trace, "\tIcon theme\t");

	CHECK(setenv("MAK4_FIXTURE_FAIL", "restart", 1) == 0);
	CHECK(run_all("on", NULL) != 0 && restart_requested("Dock"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(run_all("status", NULL) != 0 && run_all("on", NULL) == 0 &&
	    !restart_requested("Dock"));
	CHECK(setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0);
	CHECK(write_text(trace, "") == 0 && run_all("off", NULL) != 0);
	CHECK(panel_alive("host") != 0 && panel_alive("menus") != 0);
	TEST_REJECT_TRACE(trace, "\tspawn\t");
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(run_all("off", NULL) == 0);

	path = pathf("%s/reports-menu-bar-on", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0 && run_all("on", "menu-bar") == 0);
	check_reports(path);
	CHECK(is_on("menu-bar"));
	text = read_text(trace);
	CHECK(text && strstr(text, "\tBar window\t"));
	{
		char *mbrow = strstr(text, "\tMenu bar\t");
		char *nl = mbrow ? strchr(mbrow, '\n') : NULL;
		CHECK(mbrow && nl);
		*nl = '\0';
		CHECK(strstr(mbrow, "\tBar window\t") && !strstr(mbrow, "\tDock\t"));
	}
	free(text);
	pr = read_rel(path, "panel");
	mb = read_rel(path, "menu-bar");
	CHECK(pr && strstr(pr, "HALT: Panel is already off"));
	CHECK(mb && strstr(mb, "PASS:"));
	free(pr); free(mb);
	free(path);

	CHECK(run_all("status", "menu-bar") == 0);
	CHECK(run_all("on", NULL) == 0 && is_on("panel") && !is_on("menu-bar"));
	CHECK(run_all("off", NULL) == 0 && !is_on("panel") && !is_on("overview"));

	{
		char *ov_status[] = {"status"};

		CHECK(write_text(trace, "") == 0 && overview_cmd(1, ov_status) == 0);
		TEST_EXPECT_TRACE(trace, "mak4-windowserver\toverview-status\t");
		CHECK(write_text(trace, "") == 0 && overview_cmd(1, on) == 0 &&
		    is_on("overview"));
		TEST_EXPECT_TRACE(trace, "mak4-windowserver\toverview-load\t");
		CHECK(overview_cmd(1, ov_status) == 0);
		CHECK(setenv("MAK4_FIXTURE_OVERVIEW_HALT", "1", 1) == 0);
		child = fork_checked();
		if (!child) { silence_stderr(); _exit(overview_cmd(1, ov_status)); }
		CHECK(wait_status(child) != 0);
		unsetenv("MAK4_FIXTURE_OVERVIEW_HALT");
		CHECK(setenv("MAK4_FIXTURE_FAIL", "overview-unload", 1) == 0);
		child = fork_checked();
		if (!child) { silence_stderr(); _exit(overview_cmd(1, off)); }
		CHECK(wait_status(child) != 0 && is_on("overview"));
		unsetenv("MAK4_FIXTURE_FAIL");
		CHECK(write_text(trace, "") == 0 && overview_cmd(1, off) == 0 &&
		    !is_on("overview"));
		TEST_EXPECT_TRACE(trace, "mak4-windowserver\toverview-unload\t");
		CHECK(overview_cmd(1, ov_status) == 0);
	}
	{
		char *finder_arg[] = {"Finder"}, *panel_arg[] = {"assets/panel"};

		check_marked_module("window-buttons", finder_arg);
		CHECK(module_run("dock/background", "on", 1, panel_arg) == 0);
		CHECK(is_on("dock/background"));
		CHECK(module_run("dock/background", "off", 0, NULL) == 0);
		CHECK(!is_on("dock/background"));
		check_marked_module("icon-theme", finder_arg);
	}
	unsetenv("MAK4_FIXTURE_TRACE");
	remove_tree(tmp);
	free(backup);
	free(trace);
	puts("PASS: panel cycles, runtime arguments and Finder restoration");
	return 0;
}
