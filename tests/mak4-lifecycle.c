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

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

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

	CHECK(trace);
	CHECK(pid == 12345);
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

pid_t
fixture_panel_spawn(const char *path, const char *log, char *const argv[],
    int timeout_ms, int serving)
{
	const char *fail = getenv("MAK4_FIXTURE_FAIL");
	const char *barrier = getenv("MAK4_FIXTURE_MENU_BARRIER");
	char *file;
	int i;

	CHECK(log && argv[0] && timeout_ms > 0);
	if (strstr(path, "/host.pid")) {
		if (fail && !strcmp(fail, "host-start"))
			return -1;
		file = pathf("%s.serving", path);
		CHECK(write_text(file, "ready\n") == 0);
		free(file);
		if (serving >= 0) {
			CHECK(write(serving, "S", 1) == 1);
			close(serving);
		}
		if (getenv("MAK4_FIXTURE_HOST_DELAY") && barrier) {
			file = pathf("%s/status", barrier);
			for (i = 0; i < 200 && !file_exists(file); i++)
				usleep(10000);
			CHECK(file_exists(file));
			free(file);
		}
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
		char *path, *text;
		int status = 0;

		if (argc >= 5 && !strcmp(argv[1], "row")) {
			path = pathf("%s/%s.rc", argv[2], argv[4]);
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
		char *loaded = NULL;

		CHECK(argc == 5);
		if (ov && *ov)
			loaded = pathf("%s/mak4/fixture-overview-loaded", ov);
		if (fail && !strcmp(fail, argv[1])) {
			CHECK(write_text(argv[4],
			    "ERROR: fixture server failure\n") == 0);
			free(loaded);
			return 1;
		}
		if (!strcmp(argv[1], "overview-load")) {
			if (loaded) {
				char *dir = pathf("%s/mak4", ov);

				mkdir_p(dir);
				free(dir);
				touch(loaded);
			}
			CHECK(write_text(argv[4],
			    "PASS: wallpaper runtime loaded.\n") == 0);
			free(loaded);
			return 0;
		}
		if (!strcmp(argv[1], "overview-unload")) {
			if (loaded)
				unlink(loaded);
			CHECK(write_text(argv[4],
			    "HALT: wallpaper runtime unloaded.\n") == 0);
			free(loaded);
			return 0;
		}
		if (!strcmp(argv[1], "overview-status")) {
			int on = loaded && file_exists(loaded) &&
			    !getenv("MAK4_FIXTURE_OVERVIEW_HALT");

			CHECK(write_text(argv[4], on
			    ? "PASS: wallpaper runtime loaded.\n"
			    : "HALT: wallpaper runtime is not loaded.\n") == 0);
			free(loaded);
			return 0;
		}
		free(loaded);
		CHECK(write_text(argv[4], "PASS: fixture server\n") == 0);
		return 0;
	}
	if (!strcmp(name, "defaults")) {
		CHECK(argc >= 4);
		if (!strcmp(argv[3], "Absent"))
			return 1;
		if (!strcmp(argv[1], "write") && argc == 6 &&
		    !strcmp(argv[4], "-bool") && strcmp(argv[5], "true") &&
		    strcmp(argv[5], "false"))
			return 2;
		if (fail && !strcmp(fail, "defaults") &&
		    !strcmp(argv[1], "write"))
			return 1;
		puts("1");
		return 0;
	}
	if (!strcmp(name, "foldericon-core")) {
		char *path, *body;

		CHECK(argc >= 3);
		if (!strcmp(argv[1], "prepare")) {
			CHECK(argc == 6);
			mkdir_p(argv[3]);
			path = pathf("%s/manifest.tsv", argv[3]);
			CHECK(write_text(path, "bitmap\tbefore\tafter\n") ==
			      0);
			free(path);
			path = pathf("%s/fit.txt", argv[3]);
			body = pathf("match\n%s\n%s\n", argv[2], argv[5]);
			CHECK(write_text(path, body) == 0);
			free(path);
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
					CHECK(argc == 6 && !strcmp(argv[5], "finder-preview"));
				} else if (getenv("MAK4_FIXTURE_AGGREGATE")) {
					char *path =
					    pathf("%s/mak4/restart-Finder",
					          getenv("MAK4_ROOT"));

					CHECK(!strcmp(getenv("MAK4_RELAUNCH"),
					              file_exists(path)
					                  ? "force"
							  : "1"));
					free(path);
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
			const char *state_sub = strstr(argv[4],
			    "/menu-bar-host/") ? "menu-bar-host" : "panel";
			char *host = pathf("%s/mak4/%s/host.pid",
			    getenv("MAK4_ROOT"), state_sub);
			const char *barrier =
			    getenv("MAK4_FIXTURE_MENU_BARRIER");

			if (getenv("MAK4_FIXTURE_HOST_DELAY"))
				CHECK(!file_exists(host));
			free(host);
			host = pathf("%s/mak4/%s/host.pid.serving",
			    getenv("MAK4_ROOT"), state_sub);
			CHECK(file_exists(host));
			free(host);
			if (barrier) {
				host = pathf("%s/status", barrier);
				CHECK(write_text(host, "ready\n") == 0);
				free(host);
			}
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
		}
		else if (!strcmp(argv[1], "blur"))
			puts("0 100 1");
		else if (!strcmp(argv[1], "background"))
			puts("41 46 51");
		return 0;
	}
	if (!strcmp(name, "menubar-bar") && argc >= 3 &&
	    !strcmp(argv[2], "on")) {
		const char *barrier = getenv("MAK4_FIXTURE_MENU_BARRIER");
		char *path;

		if (barrier) {
			path = pathf("%s/status", barrier);
			for (i = 0; i < 200 && !file_exists(path); i++)
				usleep(10000);
			CHECK(file_exists(path));
			free(path);
		}
		if (fail && !strcmp(fail, "menus"))
			return 1;
	}
	puts("PASS: fixture native tool");
	return 0;
}

static void
link_fixture(const char *binary, const char *path)
{
	char *copy = copy_string(path);

	mkdir_p(dirname(copy));
	free(copy);
	CHECK(symlink(binary, path) == 0);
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

int
main(int argc, char **argv)
{
	char tmp[] = "/private/tmp/mak4-lifecycle.XXXXXX";
	char binary[PATH_MAX];
	const char *tools[] = {"bin/luajit",
	                       "bin/defaults",
	                       "build/mak4-root",
	                       "build/menubar-bar",
	                       "build/menubar-status",
	                       "build/panel-items",
	                       "build/dock-call",
	                       "build/window-buttons",
	                       "build/foldericon-core",
	                       "build/appicon-core",
	                       "build/launchctl",
	                       "build/mak4-report",
	                       "build/mak4-windowserver"};
	char *path, *trace, *text, *backup, *features;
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
	CHECK(mkdtemp(tmp));
	path = copy_string(binary);
	features = pathf("%s/mak4-report", dirname(path));
	free(path);
	path = pathf("%s/job", tmp);
	CHECK(write_text(path, "5 apps checked, 0 unavailable.\n"
	                       "ERROR: actual restoration failure\n") == 0);
	free(path);
	path = pathf("%s/job.rc", tmp);
	CHECK(write_text(path, "1\n") == 0);
	free(path);
	CHECK(capture3((char *[]){features, "row", tmp, "Panel", "job", NULL},
	               0, 0, &text) == 1);
	CHECK(strstr(text, "actual restoration failure"));
	CHECK(!strstr(text, "0 unavailable"));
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
	for (i = 0; i < LEN(tools); i++) {
		path = pathf("%s/%s", tmp, tools[i]);
		link_fixture(binary, path);
		free(path);
	}
	path = pathf("%s/build/launchctl", tmp);
	CHECK(setenv("MAK4_FIXTURE_LAUNCHCTL", path, 1) == 0);
	free(path);
	{
		/* A ready watcher: this process holds the readiness state. */
		char *ready = pathf("org.mak4.test.%d.ready", (int)getpid());
		int token;

		CHECK(setenv("MAK4_BUTTONS_READY", ready, 1) == 0);
		CHECK(notify_register_check(ready, &token) ==
		      NOTIFY_STATUS_OK);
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
	CHECK(panel_alive("host") == 0);
	CHECK(panel_alive("menus") == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(panel_cmd(1, off) == 0);
	text = read_text(trace);
	/* The panel never changes WindowServer's menu-bar height. */
	CHECK(text && !strstr(text, "height"));
	path = pathf("menubar-bar\t%s\toff\n", root);
	CHECK(strstr(text, path));
	CHECK(strstr(text, "\trestore\t") &&
	    strstr(text, "mak4-windowserver\tkawase-off\t") &&
	    strstr(text, "mak4-windowserver\toutputs-restore\t"));
	CHECK(strstr(text, "\trestore\t") <
	    strstr(text, "mak4-windowserver\tkawase-off\t"));
	CHECK(strstr(text, "mak4-windowserver\tkawase-off\t") <
	    strstr(text, "mak4-windowserver\toutputs-restore\t"));
	CHECK(strstr(text, "mak4-windowserver\toutputs-restore\t") <
	    strstr(text, path));
	free(path);
	free(text);
	CHECK(panel_alive("host") != 0);
	CHECK(panel_alive("menus") != 0);
	CHECK(!is_on("panel"));
	CHECK(panel_cmd(1, off) == 0);
	features = finder_features_on();
	CHECK(has_word(features, "folderpreview"));
	free(features);
	CHECK(dock_load("force", 1, (char *[]){"finder-preview"}) == 0);
	CHECK(getenv("MAK4_RELAUNCH") == NULL);
	for (i = 0; i < 2; i++) {
		path = pathf("%s/menu-barrier", tmp);
		mkdir_p(path);
		CHECK(setenv("MAK4_FIXTURE_MENU_BARRIER", path, 1) == 0);
		CHECK(setenv("MAK4_FIXTURE_FAIL", i ? "status" : "menus",
		    1) == 0);
		child = fork_checked();
		if (!child)
			_exit(panel_cmd(1, on));
		CHECK(wait_status(child) != 0);
		CHECK(panel_alive("host") != 0);
		CHECK(panel_alive("menus") != 0);
		unsetenv("MAK4_FIXTURE_FAIL");
		unsetenv("MAK4_FIXTURE_MENU_BARRIER");
		remove_tree(path);
		free(path);
	}
	for (i = 0; i < 2; i++) {
		path = pathf("%s/host-barrier", tmp);
		mkdir_p(path);
		CHECK(write_text(trace, "") == 0);
		if (i) {
			CHECK(setenv("MAK4_FIXTURE_HOST_DELAY", "1", 1) == 0);
			CHECK(setenv("MAK4_FIXTURE_MENU_BARRIER", path, 1) == 0);
		}
		CHECK(setenv("MAK4_FIXTURE_FAIL", i ? "host-ready" :
		    "host-start", 1) == 0);
		child = fork_checked();
		if (!child)
			_exit(panel_cmd(1, on));
		CHECK(wait_status(child) != 0);
		CHECK(panel_alive("host") != 0);
		CHECK(panel_alive("menus") != 0);
		text = read_text(trace);
		CHECK(text && (strstr(text, "\tapply\t") != NULL) == (i != 0));
		free(text);
		unsetenv("MAK4_FIXTURE_FAIL");
		unsetenv("MAK4_FIXTURE_HOST_DELAY");
		unsetenv("MAK4_FIXTURE_MENU_BARRIER");
		remove_tree(path);
		free(path);
	}
	CHECK(setenv("MAK4_FIXTURE_FAIL", "server-settings", 1) == 0);
	child = fork_checked();
	if (!child)
		_exit(panel_cmd(1, on));
	CHECK(wait_status(child) != 0);
	CHECK(panel_alive("host") != 0);
	CHECK(panel_alive("menus") != 0);
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(panel_cmd(1, on) == 0);
	CHECK(panel_cmd(1, off) == 0);

	path = pathf("%s/backups/finder-tweaks", tmp);
	mkdir_p(path);
	free(path);
	backup = pathf("%s/backups/finder-tweaks/previous", tmp);
	CHECK(write_text(backup, "domain\tAbsent\t-bool\t<unset>\n"
	                         "domain\tEmpty\t-string\t\n"
	                         "domain\tEnabled\t-bool\t1\n"
	                         "domain\tExisting\t-bool\t0\n") == 0);
	CHECK(finder_tweaks("off") == 0);
	CHECK(!file_exists(backup));
	text = read_text(trace);
	CHECK(text);
	CHECK(!strstr(text, "defaults\tdelete\tdomain\tAbsent"));
	CHECK(strstr(text, "defaults\twrite\tdomain\tEmpty\t-string\t\n"));
	CHECK(
	    strstr(text, "defaults\twrite\tdomain\tExisting\t-bool\tfalse\n"));
	CHECK(strstr(text, "defaults\twrite\tdomain\tEnabled\t-bool\ttrue\n"));
	free(text);

	CHECK(write_text(backup, "domain\tExisting\t-bool\t0\n") == 0);
	CHECK(setenv("MAK4_FIXTURE_FAIL", "defaults", 1) == 0);
	child = fork_checked();
	if (!child)
		_exit(finder_tweaks("off"));
	CHECK(wait_status(child) != 0);
	CHECK(file_exists(backup));
	CHECK(setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0);
	CHECK(panel_cmd(1, off) != 0);
	CHECK(is_on("panel"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(panel_cmd(1, off) == 0);
	CHECK(!is_on("panel"));

	CHECK(!is_on("menu-bar"));
	CHECK(write_text(trace, "") == 0);
	CHECK(menu_bar_cmd("on") == 0);
	CHECK(is_on("menu-bar"));
	CHECK(state_alive_in(menu_bar_state, "host") == 0);
	CHECK(state_alive_in(menu_bar_state, "menus") == 0);
	text = read_text(trace);
	CHECK(text && strstr(text, "panel-items\tserver-settings\t"));
	CHECK(strstr(text, "panel-items\tstatus\n"));
	CHECK(strstr(text, "\tapply\t"));
	CHECK(!strstr(text, "dock-call"));
	CHECK(!strstr(text, "dock-background"));
	free(text);
	CHECK(write_text(trace, "") == 0);
	CHECK(menu_bar_cmd("status") == 0);
	text = read_text(trace);
	CHECK(text && strstr(text, "panel-items\tstatus\n"));
	CHECK(strstr(text, "mak4-windowserver\toutputs-status\t"));
	CHECK(strstr(text, "mak4-windowserver\tkawase-status\t"));
	CHECK(strstr(text, "\tstatus\t"));
	free(text);
	CHECK(panel_cmd(1, on) == 0);
	CHECK(!is_on("menu-bar"));
	CHECK(is_on("panel"));
	CHECK(menu_bar_cmd("on") != 0);
	CHECK(!is_on("menu-bar"));
	CHECK(panel_cmd(1, off) == 0);
	CHECK(!is_on("panel"));
	CHECK(menu_bar_cmd("on") == 0);
	CHECK(setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0);
	CHECK(menu_bar_cmd("off") != 0);
	CHECK(is_on("menu-bar"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(write_text(trace, "") == 0);
	CHECK(menu_bar_cmd("off") == 0);
	CHECK(!is_on("menu-bar"));
	CHECK(state_alive_in(menu_bar_state, "host") != 0);
	CHECK(state_alive_in(menu_bar_state, "menus") != 0);
	text = read_text(trace);
	path = pathf("menubar-bar\t%s\toff\n", root);
	CHECK(text && strstr(text, "\trestore\t") &&
	    strstr(text, "mak4-windowserver\tkawase-off\t") &&
	    strstr(text, "mak4-windowserver\toutputs-restore\t") &&
	    strstr(text, path));
	CHECK(strstr(text, "\trestore\t") <
	    strstr(text, "mak4-windowserver\tkawase-off\t"));
	CHECK(strstr(text, "mak4-windowserver\tkawase-off\t") <
	    strstr(text, "mak4-windowserver\toutputs-restore\t"));
	CHECK(strstr(text, "mak4-windowserver\toutputs-restore\t") <
	    strstr(text, path));
	free(path);
	free(text);
	path = pathf("%s/themes", tmp);
	mkdir_p(path);
	free(path);
	path = pathf("%s/themes/oxygen.tsv", tmp);
	CHECK(write_text(path, "place\tfolder\tplaces/folder\n") == 0);
	free(path);
	path = pathf("%s/assets/icons/places/folder", tmp);
	mkdir_p(path);
	free(path);
	unlink(backup);
	self = binary;
	CHECK(setenv("MAK4_FIXTURE_AGGREGATE", "1", 1) == 0);
	path = pathf("%s/reports-on", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(run_all("on", NULL) == 0);
	check_reports(path);
	{
		char *ov = read_text(pathf("%s/overview", path));
		char *mb = read_text(pathf("%s/menu-bar", path));
		char *db = read_text(pathf("%s/dock-background", path));

		CHECK(ov && strstr(ov, "PASS:"));
		CHECK(mb && strstr(mb, "HALT: Menu bar disabled by panel") &&
		    !strstr(mb, "OFF:"));
		CHECK(db && strstr(db, "HALT: Dock background disabled by panel") &&
		    !strstr(db, "OFF:"));
		free(ov);
		free(mb);
		free(db);
	}
	free(path);
	text = read_text(trace);
	CHECK(text && strstr(text, "foldericon-core\tapply\t"));
	CHECK(strstr(text, "defaults\twrite\t"));
	CHECK(strstr(text, "signal\t12345\t15\n"));
	CHECK(!strstr(strstr(text, "signal\t12345\t15\n") + 1,
	              "signal\t12345\t15\n"));
	CHECK(strstr(text, "foldericon-core\tapply\t") <
	      strstr(text, "signal\t12345\t15\n"));
	CHECK(strstr(text, "defaults\twrite\t") <
	      strstr(text, "signal\t12345\t15\n"));
	free(text);
	path = pathf("%s/reports-off", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(run_all("off", NULL) == 0);
	check_reports(path);
	{
		char *pr = read_text(pathf("%s/panel", path));
		char *ov = read_text(pathf("%s/overview", path));
		char *mb = read_text(pathf("%s/menu-bar", path));

		CHECK(pr && strstr(pr, "HALT:") && !strstr(pr, "OFF:"));
		CHECK(ov && strstr(ov, "HALT: Overview off."));
		CHECK(mb && strstr(mb, "NATV:") && !strstr(mb, "OFF:"));
		free(pr);
		free(ov);
		free(mb);
	}
	free(path);
	text = read_text(trace);
	CHECK(text && strstr(text, "foldericon-core\trestore\t"));
	CHECK(strstr(text, "signal\t12345\t15\n"));
	CHECK(strstr(text, "foldericon-core\trestore\t") <
	      strstr(text, "signal\t12345\t15\n"));
	free(text);
	path = pathf("%s/reports-panel-off", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(run_all("off", "panel") == 0);
	check_reports(path);
	{
		size_t i;
		char *file;

		for (i = 0; i < LEN(modules); i++) {
			file = job_file(modules[i].name);
			text = read_text(pathf("%s/%s.rc", path, file));
			CHECK(text && !strcmp(text, "0\n"));
			free(text);
			free(file);
		}
	}
	free(path);
	text = read_text(trace);
	CHECK(text && !strstr(text, "\tapply\t") &&
	    !strstr(text, "\trestore\t") && !strstr(text, "defaults\twrite\t"));
	CHECK(strstr(text, "mak4-report\trow\t") &&
	    strstr(text, "\tOverview\t") &&
	    strstr(text, "\tMenu bar\t") && strstr(text, "\tDock\t") &&
	    strstr(text, "\tFinder\t") && strstr(text, "\tIcon theme\t"));
	free(text);
	CHECK(setenv("MAK4_FIXTURE_FAIL", "restart", 1) == 0);
	CHECK(run_all("on", NULL) != 0);
	CHECK(restart_requested("Dock"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(run_all("status", NULL) != 0);
	CHECK(run_all("on", NULL) == 0);
	CHECK(!restart_requested("Dock"));
	CHECK(setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(run_all("off", NULL) != 0);
	CHECK(panel_alive("host") != 0);
	CHECK(panel_alive("menus") != 0);
	text = read_text(trace);
	CHECK(text && !strstr(text, "\tspawn\t"));
	free(text);
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(run_all("off", NULL) == 0);
	path = pathf("%s/reports-menu-bar-on", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0);
	CHECK(write_text(trace, "") == 0);
	CHECK(run_all("on", "menu-bar") == 0);
	check_reports(path);
	CHECK(is_on("menu-bar"));
	text = read_text(trace);
	CHECK(text && strstr(text, "\tBar window\t"));
	{
		char *mbrow = strstr(text, "\tMenu bar\t");
		char *nl = mbrow ? strchr(mbrow, '\n') : NULL;

		CHECK(mbrow && nl);
		*nl = '\0';
		CHECK(strstr(mbrow, "\tBar window\t"));
		CHECK(!strstr(mbrow, "\tDock\t"));
	}
	free(text);
	{
		char *pr = read_text(pathf("%s/panel", path));
		char *mb = read_text(pathf("%s/menu-bar", path));

		CHECK(pr && strstr(pr, "HALT: Panel is already off"));
		CHECK(mb && strstr(mb, "PASS:"));
		free(pr);
		free(mb);
	}
	free(path);
	CHECK(run_all("status", "menu-bar") == 0);
	CHECK(run_all("on", NULL) == 0);
	CHECK(is_on("panel"));
	CHECK(!is_on("menu-bar"));
	CHECK(run_all("off", NULL) == 0);
	CHECK(!is_on("panel"));
	CHECK(!is_on("overview"));
	{
		char *ov_status[] = {"status"};

		CHECK(write_text(trace, "") == 0);
		CHECK(overview_cmd(1, ov_status) == 0);
		text = read_text(trace);
		CHECK(text && strstr(text,
		    "mak4-windowserver\toverview-status\t"));
		free(text);
		CHECK(write_text(trace, "") == 0);
		CHECK(overview_cmd(1, on) == 0);
		CHECK(is_on("overview"));
		text = read_text(trace);
		CHECK(text && strstr(text,
		    "mak4-windowserver\toverview-load\t"));
		free(text);
		CHECK(overview_cmd(1, ov_status) == 0);
		CHECK(setenv("MAK4_FIXTURE_OVERVIEW_HALT", "1", 1) == 0);
		child = fork_checked();
		if (!child) {
			silence_stderr();
			_exit(overview_cmd(1, ov_status));
		}
		CHECK(wait_status(child) != 0);
		unsetenv("MAK4_FIXTURE_OVERVIEW_HALT");
		CHECK(setenv("MAK4_FIXTURE_FAIL", "overview-unload", 1) == 0);
		child = fork_checked();
		if (!child) {
			silence_stderr();
			_exit(overview_cmd(1, off));
		}
		CHECK(wait_status(child) != 0);
		CHECK(is_on("overview"));
		unsetenv("MAK4_FIXTURE_FAIL");
		CHECK(write_text(trace, "") == 0);
		CHECK(overview_cmd(1, off) == 0);
		CHECK(!is_on("overview"));
		text = read_text(trace);
		CHECK(text && strstr(text,
		    "mak4-windowserver\toverview-unload\t"));
		free(text);
		CHECK(overview_cmd(1, ov_status) == 0);
	}
	{
		char *finder_arg[] = {"Finder"};
		char *panel_arg[] = {"assets/panel"};

		CHECK(!is_on("window-buttons"));
		CHECK(module_run("window-buttons", "on", 1, finder_arg) == 0);
		CHECK(!is_on("window-buttons"));
		set_mark("window-buttons", "on");
		CHECK(is_on("window-buttons"));
		CHECK(module_run("window-buttons", "off", 1, finder_arg) == 0);
		CHECK(is_on("window-buttons"));
		set_mark("window-buttons", "off");
		CHECK(!is_on("window-buttons"));
		CHECK(module_run("dock/background", "on", 1, panel_arg) == 0);
		CHECK(is_on("dock/background"));
		CHECK(module_run("dock/background", "off", 0, NULL) == 0);
		CHECK(!is_on("dock/background"));
		CHECK(!is_on("icon-theme"));
		CHECK(module_run("icon-theme", "on", 1, finder_arg) == 0);
		CHECK(!is_on("icon-theme"));
		set_mark("icon-theme", "on");
		CHECK(is_on("icon-theme"));
		CHECK(module_run("icon-theme", "off", 1, finder_arg) == 0);
		CHECK(is_on("icon-theme"));
		set_mark("icon-theme", "off");
		CHECK(!is_on("icon-theme"));
	}
	unsetenv("MAK4_FIXTURE_TRACE");
	remove_tree(tmp);
	free(backup);
	free(trace);
	puts("PASS: panel cycles, runtime arguments and Finder restoration");
	return 0;
}
