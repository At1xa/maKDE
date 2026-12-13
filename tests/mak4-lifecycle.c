#include "helpers.h"
int fixture_kill(pid_t pid, int signal);
struct mak4_report;
int fixture_report_row(struct mak4_report *r, const char *dir, int argc,
                       char *const argv[]);
int fixture_report_realtime(struct mak4_report *r, uint64_t start_ms);
int fixture_status_apply(const char *tool, const char *cached, const char *rec,
                         const char *log, int argc, char *const *argv);
int fixture_status_restore(const char *rec, const char *log, int argc,
                           char *const *argv);
int fixture_status_status(const char *rec, const char *log, int argc,
                          char *const *argv);
int fixture_rt_load(const char *rt_root, const char *state, int nnames,
                    char *const *names, const char *mode, const char *dylib,
                    pid_t pid);
int fixture_rt_run(const char *rt_root, const char *state, const char *name,
                   int do_load, int argc, char *const *argv);
void fixture_rt_tidy(const char *rt_root, const char *state);
#define kill fixture_kill
#define mak4_user_process_named fixture_process_named
#define mak4_panel_alive fixture_panel_alive
#define mak4_panel_stop fixture_panel_stop
#define mak4_panel_spawn fixture_panel_spawn
#define mak4_report_row fixture_report_row
#define mak4_report_realtime fixture_report_realtime
#define mak4_status_owners_apply fixture_status_apply
#define mak4_status_owners_restore fixture_status_restore
#define mak4_status_owners_status fixture_status_status
#define mak4_rt_load fixture_rt_load
#define mak4_rt_run fixture_rt_run
#define mak4_rt_tidy fixture_rt_tidy
#define main mak4_main
#include "../src/mak4.c"
#undef main
#undef kill
#undef mak4_user_process_named
#undef mak4_panel_alive
#undef mak4_panel_stop
#undef mak4_panel_spawn
#undef mak4_report_row
int mak4_report_row(struct mak4_report *r, const char *dir, int argc,
                    char *const argv[]);
#undef mak4_report_realtime
#undef mak4_status_owners_apply
#undef mak4_status_owners_restore
#undef mak4_status_owners_status
#undef mak4_rt_load
#undef mak4_rt_run
#undef mak4_rt_tidy

static int
fixture_menubar_poll(int want_present, int wait_ms, int step_ms)
{
	(void)want_present;
	(void)wait_ms;
	(void)step_ms;
	return 1;
}

static pid_t
fixture_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
{
	const char *tool = getenv("MAK4_FIXTURE_LAUNCHCTL");
	struct vec a = { 0 };
	pid_t pid;
	int i;

	if (argv[0] && !strcmp(argv[0], "/bin/launchctl") && tool) {
		vpush(&a, tool);
		for (i = 1; argv[i]; i++)
			vpush(&a, argv[i]);
		pid = mak4_spawn(vargv(&a), out_fd, err_fd, chdir_to);
		vfree(&a);
		return pid;
	}
	return mak4_spawn(argv, out_fd, err_fd, chdir_to);
}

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
fixture_panel_alive(const char *path)
{
	return file_exists(path);
}

int
fixture_panel_stop(const char *path, int drain_ms)
{
	const char *fail = getenv("MAK4_FIXTURE_FAIL");
	char *serving = pathf("%s.serving", path);
	CHECK(!drain_ms == !strstr(path, "/host.pid"));
	unlink(path);
	unlink(serving);
	free(serving);
	if (fail && !strcmp(fail, "menus-stop") && strstr(path, "/menus.pid"))
		return -1;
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
	const char *fail = getenv("MAK4_FIXTURE_FAIL"),
		   *barrier = getenv("MAK4_FIXTURE_MENU_BARRIER");
	CHECK(log && argv[0] && timeout_ms > 0);
	if (strstr(path, "/host.pid")) {
		char *file;
		if (fail && !strcmp(fail, "host-start"))
			return -1;
		file = pathf("%s.serving", path);
		CHECK(mak4_write_text(file, "ready\n") == 0);
		free(file);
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
	CHECK(mak4_write_text(path, "12345 fixture\n") == 0);
	return 12345;
}

static void
trace_argv(const char *tag, int argc, char *const argv[])
{
	FILE *trace = fopen(getenv("MAK4_FIXTURE_TRACE"), "a");
	int i;

	CHECK(trace);
	fprintf(trace, "%s", tag);
	for (i = 0; i < argc; i++)
		fprintf(trace, "\t%s", argv[i]);
	fputc('\n', trace);
	CHECK(fclose(trace) == 0);
}

int
fixture_report_row(struct mak4_report *r, const char *dir, int argc,
                   char *const argv[])
{
	const char *fail = getenv("MAK4_FIXTURE_FAIL");
	int status = 0;
	(void)r;
	{
		struct vec a = { 0 };
		mak4_vpushm(&a, "row", dir, NULL);
		vpushv(&a, argc, (char **)argv);
		trace_argv("mak4-report", (int)a.n, a.v);
		vfree(&a);
	}
	if (fail && !strcmp(fail, "icon-theme-row") && argc >= 1 &&
	    !strcmp(argv[0], "Icon theme")) {
		status = 1;
	} else if (argc >= 2) {
		char *p = pathf("%s/%s.rc", dir, argv[1]), *t = read_text(p);
		status = t ? atoi(t) : 0;
		free(t);
		free(p);
	}
	puts("PASS: fixture report");
	return status;
}

int
fixture_report_realtime(struct mak4_report *r, uint64_t start_ms)
{
	char s[32];
	(void)r;
	snprintf(s, sizeof(s), "%llu", (unsigned long long)start_ms);
	trace_argv("mak4-report", 2, (char *[]){ "realtime", s });
	puts("PASS: fixture report");
	return 0;
}

static int
fixture_status_common(const char *verb, const char *rec, const char *log)
{
	const char *fail = getenv("MAK4_FIXTURE_FAIL");

	trace_argv("mak4-status-owners", 3,
	           (char *[]){ (char *)verb, (char *)rec, (char *)log });
	if (!strcmp(verb, "apply")) {
		const char *sub = strstr(rec, "/menu-bar-host/") ?
		                          "menu-bar-host" :
		                          "panel";
		const char *barrier = getenv("MAK4_FIXTURE_MENU_BARRIER");
		char *host =
			pathf("%s/mak4/%s/host.pid", getenv("MAK4_ROOT"), sub);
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

int
fixture_status_apply(const char *tool, const char *cached, const char *rec,
                     const char *log, int argc, char *const *argv)
{
	(void)tool;
	(void)cached;
	(void)argc;
	(void)argv;
	return fixture_status_common("apply", rec, log);
}

int
fixture_status_restore(const char *rec, const char *log, int argc,
                       char *const *argv)
{
	(void)argc;
	(void)argv;
	return fixture_status_common("restore", rec, log);
}

int
fixture_status_status(const char *rec, const char *log, int argc,
                      char *const *argv)
{
	(void)argc;
	(void)argv;
	return fixture_status_common("status", rec, log);
}

int
fixture_rt_load(const char *rt_root, const char *state, int nnames,
                char *const *names, const char *mode, const char *dylib,
                pid_t pid)
{
	struct vec a = { 0 };
	(void)dylib;
	(void)pid;

	mak4_vpushm(&a, rt_root, state, "load", NULL);
	vpushv(&a, nnames, (char **)names);
	trace_argv("mak4-runtime", (int)a.n, a.v);
	vfree(&a);
	CHECK(mode != NULL);
	if (!strcmp(mode, "0"))
		CHECK(nnames == 1 && !strcmp(names[0], "finder-preview"));
	else if (getenv("MAK4_FIXTURE_AGGREGATE")) {
		char *p = pathf("%s/mak4/restart-Finder", getenv("MAK4_ROOT"));

		CHECK(!strcmp(mode, file_exists(p) ? "force" : "1"));
		free(p);
	}
	return 1;
}

int
fixture_rt_run(const char *rt_root, const char *state, const char *name,
               int do_load, int argc, char *const *argv)
{
	const char *fail = getenv("MAK4_FIXTURE_FAIL");
	struct vec a = { 0 };

	mak4_vpushm(&a, rt_root, state, "run", name, do_load ? "1" : "0",
	            NULL);
	vpushv(&a, argc, (char **)argv);
	trace_argv("mak4-runtime", (int)a.n, a.v);
	vfree(&a);
	if (fail && !strcmp(fail, "frames-restore") &&
	    !strcmp(name, "dock-background") && argc >= 1 &&
	    !strcmp(argv[0], "frames-restore")) {
		puts("ERROR: fixture frames-restore failed");
		return 1;
	}
	if (fail &&
	    (!strcmp(fail, "finder-preview") ||
	     !strcmp(fail, "finder-both")) &&
	    !strcmp(name, "finder-preview") && argc >= 1 &&
	    !strcmp(argv[0], "verify")) {
		puts("ERROR: fixture finder-preview verify failed");
		return 1;
	}
	puts("PASS: fixture runtime");
	return 0;
}

void
fixture_rt_tidy(const char *rt_root, const char *state)
{
	trace_argv("mak4-runtime", 3,
	           (char *[]){ (char *)rt_root, (char *)state, "tidy" });
}

static int
fixture(int argc, char **argv)
{
	const char *name = strrchr(argv[0], '/'),
		   *fail = getenv("MAK4_FIXTURE_FAIL");
	FILE *trace = fopen(getenv("MAK4_FIXTURE_TRACE"), "a");
	int i;
	name = name ? name + 1 : argv[0];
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
		int status = 0;
		if (fail && !strcmp(fail, "icon-theme-row") && argc >= 4 &&
		    !strcmp(argv[3], "Icon theme")) {
			status = 1;
		} else if (argc >= 5 && !strcmp(argv[1], "row")) {
			char *path = pathf("%s/%s.rc", argv[2], argv[4]),
			     *text = read_text(path);
			status = text ? atoi(text) : 0;
			free(text);
			free(path);
		}
		puts("PASS: fixture report");
		return status;
	}
	if (!strcmp(name, "mak4-windowserver")) {
		const char *ov = getenv("MAK4_ROOT"),
			   *msg = "PASS: fixture server\n";
		char *loaded =
			(ov && *ov) ?
				pathf("%s/mak4/fixture-overview-loaded", ov) :
				NULL;
		int rc = 0, batch = argc >= 6 && !strcmp(argv[1], "batch");
		int s0 = batch ? 5 : 1, s1 = batch ? argc : 2;
		CHECK(argc == 5 || batch);
		for (i = s0; i < s1 && !rc; i++) {
			const char *c = argv[i];
			if (batch && !strcmp(c, "no-overview"))
				continue;
			if (batch)
				trace_argv("mak4-windowserver", 4,
				           (char *[]){ (char *)c, argv[2],
				                       argv[3], argv[4] });
			if (fail && !strcmp(fail, c)) {
				msg = "ERROR: fixture server failure\n";
				rc = 1;
			} else if (!strcmp(c, "overview-load")) {
				if (loaded)
					test_write_text(loaded, "");
				msg = "PASS: wallpaper runtime loaded.\n";
			} else if (!strcmp(c, "overview-unload")) {
				if (loaded)
					unlink(loaded);
				msg = "HALT: wallpaper runtime unloaded.\n";
			} else if (!strcmp(c, "overview-status"))
				msg = (loaded && file_exists(loaded) &&
				       !getenv("MAK4_FIXTURE_OVERVIEW_HALT")) ?
				              "PASS: wallpaper runtime "
				              "loaded.\n" :
				              "HALT: wallpaper runtime is not "
				              "loaded.\n";
			else if (!strncmp(c, "overview-tiling ", 16))
				msg = "PASS: Overview tiling reserve "
				      "updated.\n";
			else
				msg = "PASS: fixture server\n";
		}
		free(loaded);
		CHECK(mak4_write_text(argv[4], msg) == 0);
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
		if (fail && !strcmp(fail, "defaults") &&
		    !strcmp(argv[1], "write"))
			return 1;
		puts("1");
		return 0;
	}
	if (!strcmp(name, "foldericon-core")) {
		CHECK(argc >= 3);
		if (!strcmp(argv[1], "prepare")) {
			char *body;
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
	if (!strcmp(name, "mak4-runtime")) {
		CHECK(argc >= 4);
		if (!strcmp(argv[3], "tidy"))
			return 0;
		if (!strcmp(argv[3], "app")) {
			puts("fixture-owner");
			return 0;
		}
		if (!strcmp(argv[3], "pid") || !strcmp(argv[3], "launched")) {
			puts("12345");
			return 0;
		}
		if (!strcmp(argv[3], "load")) {
			CHECK(getenv("MAK4_RELAUNCH"));
			if (!strcmp(getenv("MAK4_RELAUNCH"), "0"))
				CHECK(argc == 5 &&
				      !strcmp(argv[4], "finder-preview"));
			else if (getenv("MAK4_FIXTURE_AGGREGATE")) {
				char *p = pathf("%s/mak4/restart-Finder",
				                getenv("MAK4_ROOT"));
				CHECK(!strcmp(getenv("MAK4_RELAUNCH"),
				              file_exists(p) ? "force" : "1"));
				free(p);
			}
			return 0;
		}
		CHECK(!strcmp(argv[3], "run") && argc >= 7);
		if (!strcmp(argv[4], "dock-background") &&
		    !strcmp(argv[6], "fade-off")) {
			puts("ERROR: absent fade runtime");
			return 1;
		}
		puts("PASS: fixture runtime");
		return 0;
	}
	if (!strcmp(name, "mak4-status-owners")) {
		CHECK(argc >= 2);
		if (!strcmp(argv[1], "apply")) {
			const char *sub = strstr(argv[3], "/menu-bar-host/") ?
			                          "menu-bar-host" :
			                          "panel";
			const char *barrier =
				getenv("MAK4_FIXTURE_MENU_BARRIER");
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
			puts("outputs-retire 41 46 51 48\nkawase-off\n"
			     "overview-tiling 48 0");
		} else if (!strcmp(argv[1], "blur"))
			puts("0 100 1");
		else if (!strcmp(argv[1], "background"))
			puts("41 46 51");
		return 0;
	}
	if (!strcmp(name, "dock-call")) {
		if (argc >= 3 && !strcmp(argv[2], "frames-status")) {
			puts(getenv("MAK4_FIXTURE_DOCK_RETIRED") ?
			             "PASS: Dock production retired" :
			             "ERROR: Dock production active");
			return 0;
		}
		if (fail &&
		    (!strcmp(fail, "finder-buttons") ||
		     !strcmp(fail, "finder-both")) &&
		    argc >= 3 && !strcmp(argv[2], "status"))
			return 1;
		if (fail && !strcmp(fail, "dock-call-off") && argc >= 3 &&
		    !strcmp(argv[2], "off"))
			return 1;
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
	size_t count = 0;
	CHECK(dir);
	while ((entry = readdir(dir))) {
		size_t length = strlen(entry->d_name);
		char *path, *text;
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
	char *p = pathf("%s/%s", dir, name), *t = read_text(p);
	free(p);
	return t;
}

static void
expect_panel_on_fail(const char *tmp, const char *trace,
                     const char *barrier_sub, int delay, const char *fail_val,
                     int want_apply)
{
	char *barrier = barrier_sub ? pathf("%s/%s", tmp, barrier_sub) : NULL,
	     *text;
	pid_t child;
	if (barrier) {
		mkdir_p(barrier);
		CHECK(setenv("MAK4_FIXTURE_MENU_BARRIER", barrier, 1) == 0);
	}
	if (delay)
		CHECK(setenv("MAK4_FIXTURE_HOST_DELAY", "1", 1) == 0);
	CHECK(mak4_write_text(trace, "") == 0 &&
	      setenv("MAK4_FIXTURE_FAIL", fail_val, 1) == 0);
	if (!(child = fork_checked()))
		_exit(panel_cmd(1, (char *[]){ "on" }));
	CHECK(wait_status(child) != 0 && panel_alive("host") != 0 &&
	      panel_alive("menus") != 0);
	if (want_apply >= 0) {
		text = read_text(trace);
		CHECK(text &&
		      (strstr(text, "\tapply\t") != NULL) == want_apply);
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
	CHECK(!is_on(name) && module_run(name, "on", 1, args) == 0 &&
	      !is_on(name));
	set_mark(name, "on");
	CHECK(is_on(name) && module_run(name, "off", 1, args) == 0 &&
	      is_on(name));
	set_mark(name, "off");
	CHECK(!is_on(name));
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX], binary[PATH_MAX];
	const char *tools[] = {
		"bin/defaults",           "build/mak4-root",
		"build/menubar-bar",      "build/menubar-status",
		"build/panel-items",      "build/dock-call",
		"build/window-buttons",   "build/foldericon-core",
		"build/appicon-core",     "build/launchctl",
		"build/mak4-windowserver"
	};
	char *path, *trace, *text, *backup, *legacy_backup, *mb, *db, *pr;
	char *on[] = { "on" }, *off[] = { "off" };
	size_t i;
	pid_t child;

	spawn_proc = fixture_spawn;
	menubar_poll_fn = fixture_menubar_poll;
	if (getenv("MAK4_FIXTURE_TRACE"))
		return !strcmp(argv[0], getenv("MAK4_FIXTURE_BINARY")) ?
		               mak4_main(argc, argv) :
		               fixture(argc, argv);
	setvbuf(stdout, NULL, _IOLBF, 0);
	argv0 = "mak4-lifecycle-test";
	CHECK(realpath(argv[0], binary));
	test_mkdtemp(tmp, sizeof(tmp), "mak4-lifecycle");
	test_write_textf(tmp, "job",
	                 "5 apps checked, 0 unavailable.\nERROR: actual "
	                 "restoration failure\n");
	test_write_textf(tmp, "job.rc", "1\n");
	{
		int p[2];
		CHECK(pipe(p) == 0);
		if (!(child = fork_checked())) {
			struct mak4_report rep;
			int r;
			close(p[0]);
			dup2(p[1], STDOUT_FILENO);
			close(p[1]);
			mak4_report_init(&rep);
			rep.colour = 0;
			r = mak4_report_row(&rep, tmp, 2,
			                    (char *[]){ "Panel", "job" });
			fflush(NULL);
			_exit(r);
		}
		close(p[1]);
		text = read_descriptor(p[0], 1);
		close(p[0]);
		CHECK(wait_status(child) == 1 &&
		      strstr(text, "actual restoration failure") &&
		      !strstr(text, "0 unavailable"));
		free(text);
	}

	root = tmp;
	dock_state = pathf("%s/mak4", tmp);
	panel_state = pathf("%s/panel", dock_state);
	menu_bar_state = pathf("%s/menu-bar-host", dock_state);
	settings = pathf("%s/home/Library/Application Support/mak4", tmp);
	panel_config = pathf("%s/panel.json", settings);
	trace = pathf("%s/trace", tmp);
	path = pathf("%s/data", tmp);
	CHECK(setenv("MAK4_DATA_DIR", path, 1) == 0);
	free(path);
	unsetenv("XDG_DATA_HOME");
	CHECK(setenv("MAK4_FIXTURE_TRACE", trace, 1) == 0 &&
	      setenv("MAK4_FIXTURE_BINARY", binary, 1) == 0 &&
	      setenv("MAK4_ROOT", tmp, 1) == 0 &&
	      setenv("TMPDIR", tmp, 1) == 0);
	path = pathf("%s/home", tmp);
	CHECK(setenv("HOME", path, 1) == 0);
	free(path);
	path = pathf("%s/bin:/usr/bin:/bin:/usr/sbin:/sbin", tmp);
	CHECK(setenv("PATH", path, 1) == 0);
	free(path);
	test_symlink_tools(binary, tmp, tools, LEN(tools));
	path = pathf("%s/build/launchctl", tmp);
	CHECK(setenv("MAK4_FIXTURE_LAUNCHCTL", path, 1) == 0);
	free(path);

	path = pathf("%s/menu-barrier", tmp);
	mkdir_p(path);
	CHECK(setenv("MAK4_FIXTURE_MENU_BARRIER", path, 1) == 0 &&
	      setenv("MAK4_FIXTURE_HOST_DELAY", "1", 1) == 0 &&
	      panel_cmd(1, on) == 0);
	unsetenv("MAK4_FIXTURE_HOST_DELAY");
	unsetenv("MAK4_FIXTURE_MENU_BARRIER");
	remove_tree(path);
	free(path);
	CHECK(panel_alive("host") == 0 && panel_alive("menus") == 0 &&
	      mak4_write_text(trace, "") == 0 && panel_cmd(1, off) == 0);
	path = pathf("menubar-bar\t%s\toff\n", root);
	TEST_REJECT_TRACE(trace, "height");
	check_trace_order(
		trace,
		(const char *[]){ "mak4-windowserver\tkawase-off\t",
		                  "mak4-windowserver\toutputs-restore\t",
		                  path },
		3);
	check_trace_order(
		trace,
		(const char *[]){ "mak4-windowserver\toutputs-restore\t",
		                  "\trestore\t" },
		2);
	free(path);
	CHECK(panel_alive("host") != 0 && panel_alive("menus") != 0 &&
	      !is_on("panel") && panel_cmd(1, off) == 0);
	CHECK(finder_features_on() == (FF_PREVIEW | 2));
	CHECK(setenv("MAK4_FIXTURE_FAIL", "finder-preview", 1) == 0 &&
	      finder_features_on() == 2);
	CHECK(setenv("MAK4_FIXTURE_FAIL", "finder-buttons", 1) == 0 &&
	      finder_features_on() == FF_PREVIEW);
	CHECK(setenv("MAK4_FIXTURE_FAIL", "finder-both", 1) == 0 &&
	      finder_features_on() == 0);
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(dock_load("force", 1, (char *[]){ "finder-preview" }) == 0 &&
	      getenv("MAK4_RELAUNCH") == NULL);

	expect_panel_on_fail(tmp, trace, "menu-barrier", 0, "menus", -1);
	expect_panel_on_fail(tmp, trace, "menu-barrier", 0, "status", -1);
	expect_panel_on_fail(tmp, trace, "host-barrier", 0, "host-start", 0);
	expect_panel_on_fail(tmp, trace, "host-barrier", 1, "host-ready", 1);
	expect_panel_on_fail(tmp, trace, NULL, 0, "server-settings", -1);
	CHECK(panel_cmd(1, on) == 0 && panel_cmd(1, off) == 0);

	backup = pathf("%s/data/backups/finder-tweaks/previous", tmp);
	legacy_backup = pathf("%s/backups/finder-tweaks/previous", tmp);
	test_write_text(legacy_backup, "domain\tExisting\t-bool\t0\n");
	CHECK(is_on("finder/preferences") && mak4_write_text(trace, "") == 0 &&
	      finder_tweaks("off") == 0 && !file_exists(legacy_backup) &&
	      !is_on("finder/preferences"));
	TEST_EXPECT_TRACE(trace,
	                  "defaults\twrite\tdomain\tExisting\t-bool\tfalse\n");
	free(legacy_backup);
	CHECK(mak4_write_text(trace, "") == 0);
	test_write_text(
		backup,
		"domain\tAbsent\t-bool\t<unset>\ndomain\tEmpty\t-string\t\n"
		"domain\tEnabled\t-bool\t1\ndomain\tExisting\t-bool\t0\n");
	CHECK(is_on("finder/preferences") && finder_tweaks("off") == 0 &&
	      !file_exists(backup) && !is_on("finder/preferences"));
	TEST_REJECT_TRACE(trace, "defaults\tdelete\tdomain\tAbsent");
	TEST_EXPECT_TRACE(trace,
	                  "defaults\twrite\tdomain\tEmpty\t-string\t\n");
	TEST_EXPECT_TRACE(trace,
	                  "defaults\twrite\tdomain\tExisting\t-bool\tfalse\n");
	TEST_EXPECT_TRACE(trace,
	                  "defaults\twrite\tdomain\tEnabled\t-bool\ttrue\n");

	CHECK(mak4_write_text(backup, "domain\tExisting\t-bool\t0\n") == 0 &&
	      setenv("MAK4_FIXTURE_FAIL", "defaults", 1) == 0);
	if (!(child = fork_checked()))
		_exit(finder_tweaks("off"));
	CHECK(wait_status(child) != 0 && file_exists(backup) &&
	      setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0 &&
	      panel_cmd(1, off) != 0 && is_on("panel"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(panel_cmd(1, off) == 0 && !is_on("panel") &&
	      !is_on("menu-bar") && mak4_write_text(trace, "") == 0 &&
	      menu_bar_cmd("on") == 0 && is_on("menu-bar") &&
	      state_alive_in(menu_bar_state, "host") == 0 &&
	      state_alive_in(menu_bar_state, "menus") == 0);
	TEST_EXPECT_TRACE(trace, "panel-items\tserver-settings\t");
	TEST_EXPECT_TRACE(trace, "panel-items\tstatus\n");
	TEST_EXPECT_TRACE(trace, "\tapply\t");
	TEST_REJECT_TRACE(trace, "dock-call");
	TEST_REJECT_TRACE(trace, "dock-background");
	CHECK(mak4_write_text(trace, "") == 0 && menu_bar_cmd("status") == 0);
	TEST_EXPECT_TRACE(trace, "panel-items\tstatus\n");
	TEST_EXPECT_TRACE(trace, "mak4-windowserver\toutputs-status\t");
	TEST_EXPECT_TRACE(trace, "mak4-windowserver\tkawase-status\t");
	TEST_EXPECT_TRACE(trace, "\tstatus\t");
	CHECK(panel_cmd(1, on) == 0 && !is_on("menu-bar") && is_on("panel") &&
	      menu_bar_cmd("on") != 0 && !is_on("menu-bar") &&
	      panel_cmd(1, off) == 0 && !is_on("panel") &&
	      menu_bar_cmd("on") == 0 &&
	      setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0 &&
	      menu_bar_cmd("off") != 0 && is_on("menu-bar"));
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(mak4_write_text(trace, "") == 0 && menu_bar_cmd("off") == 0 &&
	      !is_on("menu-bar") &&
	      state_alive_in(menu_bar_state, "host") != 0 &&
	      state_alive_in(menu_bar_state, "menus") != 0);
	path = pathf("menubar-bar\t%s\toff\n", root);
	check_trace_order(
		trace,
		(const char *[]){ "mak4-windowserver\tkawase-off\t",
		                  "mak4-windowserver\toutputs-restore\t",
		                  path },
		3);
	check_trace_order(
		trace,
		(const char *[]){ "mak4-windowserver\toutputs-restore\t",
		                  "\trestore\t" },
		2);
	free(path);

	test_write_textf(tmp, "themes/icons.tsv",
	                 "place\tfolder\tplaces/folder\n");
	path = pathf("%s/assets/icons/places/folder", tmp);
	mkdir_p(path);
	free(path);
	unlink(backup);
	self = binary;
	CHECK(setenv("MAK4_FIXTURE_AGGREGATE", "1", 1) == 0);

	path = pathf("%s/reports-on", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0 &&
	      mak4_write_text(trace, "") == 0 && run_all("on", NULL) == 0);
	check_reports(path);
	pr = read_rel(path, "panel");
	mb = read_rel(path, "menu-bar");
	db = read_rel(path, "dock-background");
	CHECK(pr && strstr(pr, "PASS:") && mb &&
	      strstr(mb, "HALT: Menu bar disabled by panel") &&
	      !strstr(mb, "OFF:") && db &&
	      strstr(db, "HALT: Dock background disabled by panel") &&
	      !strstr(db, "OFF:"));
	free(pr);
	free(mb);
	free(db);
	free(path);
	CHECK(state_alive_in(dock_state, "window-buttons") == 0);
	TEST_EXPECT_TRACE(trace, "mak4-windowserver\toverview-load\t");
	TEST_EXPECT_TRACE(trace,
	                  "mak4-windowserver\toverview-tiling 48 0 1\t");
	TEST_EXPECT_TRACE(trace, "window-buttons.pid");
	TEST_REJECT_TRACE(trace, "foldericon-core\tapply\t");
	TEST_REJECT_TRACE(trace, "launchctl\tbootstrap\t");
	check_trace_order(
		trace,
		(const char *[]){ "\tload\tfinder-preview\n",
		                  "dock-call\torg.mak4.windowbuttons." },
		2);

	path = pathf("%s/reports-off", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0 &&
	      mak4_write_text(trace, "") == 0 && run_all("off", NULL) == 0);
	check_reports(path);
	CHECK(state_alive_in(dock_state, "window-buttons") != 0);
	pr = read_rel(path, "panel");
	mb = read_rel(path, "menu-bar");
	CHECK(pr && strstr(pr, "HALT:") && !strstr(pr, "OFF:") && mb &&
	      strstr(mb, "NATV:") && !strstr(mb, "OFF:"));
	free(pr);
	free(mb);
	free(path);
	TEST_EXPECT_TRACE(trace, "mak4-windowserver\toverview-unload\t");
	TEST_REJECT_TRACE(trace, "foldericon-core\trestore\t");

	path = pathf("%s/reports-panel-off", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0 &&
	      mak4_write_text(trace, "") == 0 && run_all("off", "panel") == 0);
	check_reports(path);
	for (i = 0; i < LEN(modules); i++) {
		char *file = job_file(modules[i].name),
		     *rc = pathf("%s.rc", file);
		text = read_rel(path, rc);
		CHECK(text && !strcmp(text, "0\n"));
		free(text);
		free(rc);
		free(file);
	}
	free(path);
	TEST_REJECT_TRACE(trace, "\tapply\t");
	TEST_REJECT_TRACE(trace, "\trestore\t");
	TEST_REJECT_TRACE(trace, "defaults\twrite\t");
	TEST_EXPECT_TRACE(trace, "mak4-report\trow\t");
	TEST_EXPECT_TRACE(trace, "\tMenu bar\t");
	TEST_EXPECT_TRACE(trace, "\tDock\t");
	TEST_EXPECT_TRACE(trace, "\tFinder\t");
	TEST_EXPECT_TRACE(trace, "\tIcon theme\t");

	CHECK(setenv("MAK4_FIXTURE_FAIL", "icon-theme-row", 1) == 0 &&
	      run_all("off", "panel") == 0 && run_all("status", NULL) != 0);
	unsetenv("MAK4_FIXTURE_FAIL");

	CHECK(run_all("on", NULL) == 0 &&
	      setenv("MAK4_FIXTURE_FAIL", "outputs-restore", 1) == 0 &&
	      mak4_write_text(trace, "") == 0 && run_all("off", NULL) != 0 &&
	      panel_alive("host") != 0 && panel_alive("menus") != 0);
	TEST_REJECT_TRACE(trace, "\tspawn\t");
	unsetenv("MAK4_FIXTURE_FAIL");
	CHECK(run_all("off", NULL) == 0);

	path = pathf("%s/reports-menu-bar-on", tmp);
	CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0 &&
	      mak4_write_text(trace, "") == 0 &&
	      run_all("on", "menu-bar") == 0);
	check_reports(path);
	CHECK(is_on("menu-bar"));
	text = read_text(trace);
	CHECK(text && strstr(text, "\tBar window\t"));
	{
		char *mbrow = strstr(text, "\tMenu bar\t"),
		     *nl = mbrow ? strchr(mbrow, '\n') : NULL;
		CHECK(mbrow && nl);
		*nl = '\0';
		CHECK(strstr(mbrow, "\tBar window\t") &&
		      !strstr(mbrow, "\tDock\t"));
	}
	free(text);
	pr = read_rel(path, "panel");
	mb = read_rel(path, "menu-bar");
	CHECK(pr && strstr(pr, "HALT: Panel is already off") && mb &&
	      strstr(mb, "PASS:"));
	free(pr);
	free(mb);
	free(path);
	CHECK(run_all("status", "menu-bar") == 0 && run_all("on", NULL) == 0 &&
	      is_on("panel") && !is_on("menu-bar") &&
	      run_all("off", NULL) == 0 && !is_on("panel"));

	{
		char *p_status[] = { "status" };
		CHECK(mak4_write_text(trace, "") == 0 &&
		      panel_cmd(1, on) == 0 && is_on("panel"));
		TEST_EXPECT_TRACE(trace, "mak4-windowserver\toverview-load\t");
		CHECK(mak4_write_text(trace, "") == 0 &&
		      panel_cmd(1, p_status) == 0);
		TEST_EXPECT_TRACE(trace,
		                  "mak4-windowserver\toverview-status\t");
		CHECK(setenv("MAK4_FIXTURE_OVERVIEW_HALT", "1", 1) == 0);
		if (!(child = fork_checked())) {
			silence_fd(STDERR_FILENO);
			_exit(panel_cmd(1, p_status));
		}
		CHECK(wait_status(child) != 0);
		unsetenv("MAK4_FIXTURE_OVERVIEW_HALT");
		CHECK(setenv("MAK4_FIXTURE_FAIL", "overview-unload", 1) == 0);
		if (!(child = fork_checked())) {
			silence_fd(STDERR_FILENO);
			_exit(panel_cmd(1, off));
		}
		CHECK(wait_status(child) != 0);
		unsetenv("MAK4_FIXTURE_FAIL");
		CHECK(setenv("MAK4_FIXTURE_FAIL", "frames-restore", 1) == 0);
		if (!(child = fork_checked())) {
			silence_fd(STDERR_FILENO);
			_exit(panel_cmd(1, off));
		}
		CHECK(wait_status(child) != 0);
		{
			char *pend = pathf("%s/restore.pending", panel_state);
			CHECK(file_exists(pend));
			free(pend);
		}
		unsetenv("MAK4_FIXTURE_FAIL");
		CHECK(mak4_write_text(trace, "") == 0 &&
		      panel_cmd(1, off) == 0 && !is_on("panel"));
		TEST_EXPECT_TRACE(trace,
		                  "mak4-windowserver\toverview-unload\t");
		CHECK(panel_cmd(1, on) == 0 &&
		      mak4_write_text(trace, "") == 0 &&
		      setenv("MAK4_FIXTURE_FAIL", "menus-stop", 1) == 0);
		if (!(child = fork_checked())) {
			silence_fd(STDERR_FILENO);
			_exit(panel_cmd(1, off));
		}
		CHECK(wait_status(child) != 0);
		unsetenv("MAK4_FIXTURE_FAIL");
		path = pathf("menubar-bar\t%s\toff\n", root);
		TEST_EXPECT_TRACE(trace, path);
		free(path);
		CHECK(panel_cmd(1, off) == 0 && !is_on("panel"));
	}
	{
		char *loaded = pathf("%s/dock-background.loaded", dock_state);
		CHECK(!dock_retired());
		test_write_text(loaded,
		                "12345 org.mak4.dock-background-test\n");
		CHECK(!dock_retired());
		CHECK(setenv("MAK4_FIXTURE_DOCK_RETIRED", "1", 1) == 0 &&
		      dock_retired());
		path = pathf("%s/reports-orphan-dock-off", tmp);
		CHECK(setenv("MAK4_REPORT_DIR", path, 1) == 0 &&
		      mak4_write_text(trace, "") == 0 && !is_on("panel") &&
		      run_all("off", "panel") == 0);
		check_reports(path);
		free(path);
		if (geteuid())
			TEST_EXPECT_TRACE(trace, "mak4-root\trun\t");
		TEST_EXPECT_TRACE(trace,
		                  "mak4-windowserver\toutputs-restore\t");
		TEST_EXPECT_TRACE(trace, "\tframes-restore\t");
		unsetenv("MAK4_FIXTURE_DOCK_RETIRED");
		unlink(loaded);
		free(loaded);
	}
	{
		char *finder_arg[] = { "Finder" },
		     *panel_arg[] = { "assets/panel" };
		char *legacy_plist = pathf("%s/home/Library/LaunchAgents/"
		                           "org.mak4.windowbuttons.plist",
		                           tmp);
		test_write_text(legacy_plist, "<plist/>\n");
		CHECK(mak4_write_text(trace, "") == 0 &&
		      window_buttons("on", 0, NULL) == 0);
		CHECK(state_alive_in(dock_state, "window-buttons") == 0 &&
		      !file_exists(legacy_plist));
		TEST_EXPECT_TRACE(trace, "launchctl\tbootout\t");
		TEST_REJECT_TRACE(trace, "launchctl\tbootstrap\t");
		CHECK(window_buttons("status", 0, NULL) == 0);
		CHECK(module_run("window-buttons", "off", 0, NULL) == 0 &&
		      state_alive_in(dock_state, "window-buttons") != 0 &&
		      window_buttons("status", 0, NULL) != 0);
		free(legacy_plist);
		CHECK(mak4_write_text(trace, "") == 0 &&
		      setenv("MAK4_FIXTURE_FAIL", "dock-call-off", 1) == 0 &&
		      window_buttons("off", 1, finder_arg) == 0);
		unsetenv("MAK4_FIXTURE_FAIL");
		path = pathf("window-buttons\t%s\toff\tFinder\n", root);
		TEST_EXPECT_TRACE(trace, path);
		free(path);
		check_marked_module("window-buttons", finder_arg);
		CHECK(module_run("dock/background", "on", 1, panel_arg) == 0 &&
		      is_on("dock/background") &&
		      module_run("dock/background", "off", 0, NULL) == 0 &&
		      !is_on("dock/background"));
		check_marked_module("icon-theme", finder_arg);
	}
	unsetenv("MAK4_FIXTURE_TRACE");
	remove_tree(tmp);
	free(backup);
	free(trace);
	puts("PASS: panel cycles, runtime arguments and Finder restoration");
	return 0;
}
