#include <sys/xattr.h>
#include "helpers.h"
int fixture_kill(pid_t pid, int signal);
struct mkd_report;
int fixture_report_row(struct mkd_report *r, const char *dir, int argc,
                       char *const argv[]);
int fixture_report_realtime(struct mkd_report *r, uint64_t start_ms);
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
int fixture_bundle_extract(char *out, size_t cap);
#define kill fixture_kill
#define mkd_user_process_named fixture_process_named
#define mkd_panel_alive fixture_panel_alive
#define mkd_panel_stop fixture_panel_stop
#define mkd_panel_spawn fixture_panel_spawn
#define mkd_report_row fixture_report_row
#define mkd_report_realtime fixture_report_realtime
#define mkd_status_owners_apply fixture_status_apply
#define mkd_status_owners_restore fixture_status_restore
#define mkd_status_owners_status fixture_status_status
#define mkd_rt_load fixture_rt_load
#define mkd_rt_run fixture_rt_run
#define mkd_rt_tidy fixture_rt_tidy
#define mkd_bundle_extract fixture_bundle_extract
#define main mkd_main
#include "../src/mkd.c"
#undef main
#undef kill
#undef mkd_user_process_named
#undef mkd_panel_alive
#undef mkd_panel_stop
#undef mkd_panel_spawn
#undef mkd_report_row
int mkd_report_row(struct mkd_report *r, const char *dir, int argc,
                    char *const argv[]);
#undef mkd_report_realtime
#undef mkd_status_owners_apply
#undef mkd_status_owners_restore
#undef mkd_status_owners_status
#undef mkd_rt_load
#undef mkd_rt_run
#undef mkd_rt_tidy
#undef mkd_bundle_extract
int mkd_bundle_extract(char *out, size_t cap);

static int last_poll_wait = -1;

int
fixture_bundle_extract(char *out, size_t cap)
{
	const char *b = getenv("MKD_FIXTURE_BUNDLE_ROOT");
	if (b && *b) {
		CHECK((size_t)snprintf(out, cap, "%s", b) < cap);
		return 1;
	}
	return mkd_bundle_extract(out, cap);
}

static int
fixture_menubar_poll(int want_present, int wait_ms, int step_ms)
{
	(void)want_present;
	(void)step_ms;
	last_poll_wait = wait_ms;
	return 1;
}

static int fixture(int argc, char **argv);

static int
is_fixture_cmd(const char *cmd)
{
	const char *rt = getenv("MKD_ROOT"),
		   *bin = getenv("MKD_FIXTURE_BINARY");
	if (!cmd || !*cmd)
		return 0;
	if (bin && !strcmp(cmd, bin))
		return 0;
	if (!strcmp(cmd, "/bin/launchctl") || !strcmp(cmd, "defaults"))
		return 1;
	return rt && *rt && !strncmp(cmd, rt, strlen(rt));
}

static pid_t
fixture_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
{
	const char *tool = getenv("MKD_FIXTURE_LAUNCHCTL");
	pid_t pid;
	int ac = 0, rc;

	if (!is_fixture_cmd(argv[0]))
		return mkd_spawn(argv, out_fd, err_fd, chdir_to);
	while (argv[ac])
		ac++;
	fflush(NULL);
	pid = fork_checked();
	if (pid)
		return pid;
	if (chdir_to && chdir(chdir_to) != 0)
		_exit(127);
	if (out_fd == MKD_FD_NULL)
		silence_fd(STDOUT_FILENO);
	else if (out_fd >= 0 && out_fd != STDOUT_FILENO)
		dup2(out_fd, STDOUT_FILENO);
	if (err_fd == MKD_FD_NULL)
		silence_fd(STDERR_FILENO);
	else if (err_fd >= 0 && err_fd != STDERR_FILENO)
		dup2(err_fd, STDERR_FILENO);
	if (!strcmp(argv[0], "/bin/launchctl") && tool) {
		char **av = calloc((size_t)ac + 1, sizeof(*av));
		int i;
		CHECK(av);
		av[0] = (char *)tool;
		for (i = 1; i < ac; i++)
			av[i] = argv[i];
		rc = fixture(ac, av);
		free(av);
	} else {
		rc = fixture(ac, (char **)argv);
	}
	fflush(NULL);
	_exit(rc);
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
	FILE *trace = fopen(getenv("MKD_FIXTURE_TRACE"), "a");
	CHECK(trace && pid == 12345);
	fprintf(trace, "signal\t%d\t%d\n", pid, signal);
	CHECK(fclose(trace) == 0);
	if (signal && getenv("MKD_FIXTURE_FAIL") &&
	    !strcmp(getenv("MKD_FIXTURE_FAIL"), "restart")) {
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
	return mkd_file_exists(path);
}

int
fixture_panel_stop(const char *path, int drain_ms)
{
	const char *fail = getenv("MKD_FIXTURE_FAIL");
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
	for (i = 0; i < 1000 && !mkd_file_exists(file); i++)
		usleep(2000);
	CHECK(mkd_file_exists(file));
	free(file);
}

pid_t
fixture_panel_spawn(const char *path, const char *log, char *const argv[],
                    int timeout_ms, int serving)
{
	const char *fail = getenv("MKD_FIXTURE_FAIL"),
		   *barrier = getenv("MKD_FIXTURE_MENU_BARRIER"),
		   *cfg_log = getenv("MKD_FIXTURE_CFG_LOG");
	int i;
	CHECK(log && argv[0] && timeout_ms > 0);
	CHECK(!getenv("MKD_NO_PROFILE") && !getenv("MKD_PEAK") &&
	      !getenv("MKD_PARTS"));
	if (cfg_log && *cfg_log) {
		for (i = 0; argv[i]; i++)
			if (!strncmp(argv[i], "MKD_MENU_CONFIG=",
			             sizeof("MKD_MENU_CONFIG=") - 1)) {
				FILE *cf = fopen(cfg_log, "a");
				CHECK(cf);
				fprintf(cf, "%s\t%s\n",
				        strstr(path, "/host.pid") ? "host" :
				                                    "menus",
				        argv[i] + (sizeof("MKD_MENU_CONFIG=") -
				                   1));
				CHECK(fclose(cf) == 0);
				break;
			}
	}
	if (strstr(path, "/host.pid")) {
		char *file;
		for (i = 0; argv[i]; i++)
			;
		CHECK(i == 8 && strstr(argv[0], "/panel-session") &&
		      !strcmp(argv[1], "--guard=panel") &&
		      !strcmp(argv[2], "env") &&
		      !strncmp(argv[3], "MKD_MENU_CONFIG=",
		               sizeof("MKD_MENU_CONFIG=") - 1) &&
		      !strncmp(argv[4], "MKD_STATUS_SETUP=",
		               sizeof("MKD_STATUS_SETUP=") - 1) &&
		      strstr(argv[5], "/panel-items") &&
		      !strcmp(argv[6], "panel"));
		if (fail && !strcmp(fail, "host-start")) {
			if (getenv("MKD_FIXTURE_HOST_LOG"))
				CHECK(mkd_write_text(
					      log, getenv("MKD_FIXTURE_HOST_"
					                  "LOG")) == 0);
			return -1;
		}
		file = pathf("%s.serving", path);
		CHECK(mkd_write_text(file, "ready\n") == 0);
		free(file);
		if (serving >= 0) {
			CHECK(write(serving, "S", 1) == 1);
			close(serving);
		}
		if (getenv("MKD_FIXTURE_HOST_DELAY") && barrier)
			wait_for_file(barrier, "status");
		if (fail && !strcmp(fail, "host-ready"))
			return -1;
	}
	if (barrier && strstr(path, "/menus.pid"))
		usleep(20000);
	CHECK(mkd_write_text(path, "12345 fixture\n") == 0);
	return 12345;
}

static void
trace_argv(const char *tag, int argc, char *const argv[])
{
	FILE *trace = fopen(getenv("MKD_FIXTURE_TRACE"), "a");
	int i;

	CHECK(trace);
	fprintf(trace, "%s", tag);
	for (i = 0; i < argc; i++)
		fprintf(trace, "\t%s", argv[i]);
	fputc('\n', trace);
	CHECK(fclose(trace) == 0);
}

int
fixture_report_row(struct mkd_report *r, const char *dir, int argc,
                   char *const argv[])
{
	const char *fail = getenv("MKD_FIXTURE_FAIL");
	int status = 0;
	(void)r;
	{
		struct vec a = { 0 };
		mkd_vpushm(&a, "row", dir, NULL);
		vpushv(&a, argc, (char **)argv);
		trace_argv("mkd-report", (int)a.n, a.v);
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
fixture_report_realtime(struct mkd_report *r, uint64_t start_ms)
{
	char s[32];
	(void)r;
	snprintf(s, sizeof(s), "%llu", (unsigned long long)start_ms);
	trace_argv("mkd-report", 2, (char *[]){ "realtime", s });
	puts("PASS: fixture report");
	return 0;
}

static int
fixture_status_common(const char *verb, const char *rec, const char *log)
{
	const char *fail = getenv("MKD_FIXTURE_FAIL");

	trace_argv("mkd-status-owners", 3,
	           (char *[]){ (char *)verb, (char *)rec, (char *)log });
	if (!strcmp(verb, "apply")) {
		const char *barrier = getenv("MKD_FIXTURE_MENU_BARRIER");
		char *host =
			pathf("%s/makde/panel/host.pid", getenv("MKD_ROOT"));
		char *serving = pathf("%s/makde/panel/host.pid.serving",
		                      getenv("MKD_ROOT"));
		if (getenv("MKD_FIXTURE_HOST_DELAY"))
			CHECK(!mkd_file_exists(host));
		CHECK(mkd_file_exists(serving));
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

	mkd_vpushm(&a, rt_root, state, "load", NULL);
	vpushv(&a, nnames, (char **)names);
	trace_argv("mkd-runtime", (int)a.n, a.v);
	vfree(&a);
	CHECK(mode != NULL);
	if (!strcmp(mode, "0"))
		CHECK(nnames == 1 && !strcmp(names[0], "finder-preview"));
	else if (getenv("MKD_FIXTURE_AGGREGATE")) {
		char *p = pathf("%s/makde/restart-Finder", getenv("MKD_ROOT"));

		CHECK(!strcmp(mode, mkd_file_exists(p) ? "force" : "1"));
		free(p);
	}
	return 1;
}

int
fixture_rt_run(const char *rt_root, const char *state, const char *name,
               int do_load, int argc, char *const *argv)
{
	const char *fail = getenv("MKD_FIXTURE_FAIL");
	struct vec a = { 0 };

	mkd_vpushm(&a, rt_root, state, "run", name, do_load ? "1" : "0",
	            NULL);
	vpushv(&a, argc, (char **)argv);
	trace_argv("mkd-runtime", (int)a.n, a.v);
	vfree(&a);
	if (fail && !strcmp(fail, "frames-restore") &&
	    !strcmp(name, "dock-background") && argc >= 1 &&
	    !strcmp(argv[0], "frames-restore")) {
		puts("ERROR: fixture frames-restore failed");
		return 1;
	}
	if (fail && !strcmp(fail, "dock-restore") &&
	    !strcmp(name, "dock-background") && argc >= 1 &&
	    !strcmp(argv[0], "restore")) {
		puts("ERROR: fixture dock-background restore failed");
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
	trace_argv("mkd-runtime", 3,
	           (char *[]){ (char *)rt_root, (char *)state, "tidy" });
}

static int
fixture(int argc, char **argv)
{
	const char *name = strrchr(argv[0], '/'),
		   *fail = getenv("MKD_FIXTURE_FAIL");
	FILE *trace = fopen(getenv("MKD_FIXTURE_TRACE"), "a");
	int i;
	name = name ? name + 1 : argv[0];
	CHECK(trace);
	fprintf(trace, "%s", name);
	for (i = 1; i < argc; i++)
		fprintf(trace, "\t%s", argv[i]);
	fputc('\n', trace);
	CHECK(fclose(trace) == 0);
	if (!strcmp(name, "mkd-root")) {
		if (argc == 3)
			return 0;
		CHECK(argc > 3);
		if (is_fixture_cmd(argv[3]))
			return fixture(argc - 3, argv + 3);
		execv(argv[3], argv + 3);
		return 127;
	}
	if (!strcmp(name, "mkd-windowserver")) {
		const char *ov = getenv("MKD_ROOT"),
			   *msg = "PASS: fixture server\n";
		char *loaded =
			(ov && *ov) ?
				pathf("%s/makde/fixture-overview-loaded", ov) :
				NULL;
		char *styled =
			(ov && *ov) ?
				pathf("%s/makde/fixture-style-loaded", ov) :
				NULL;
		int rc = 0, batch = argc >= 6 && !strcmp(argv[1], "batch");
		int s0 = batch ? 5 : 1, s1 = batch ? argc : 2;
		CHECK(argc == 5 || batch);
		for (i = s0; i < s1 && !rc; i++) {
			const char *c = argv[i];
			int hit_fail;
			if (batch && !strcmp(c, "no-overview"))
				continue;
			if (batch)
				trace_argv("mkd-windowserver", 4,
				           (char *[]){ (char *)c, argv[2],
				                       argv[3], argv[4] });
			hit_fail = fail && (!strcmp(fail, c) ||
			                    (!strcmp(fail, "style-set") &&
			                     !strncmp(c, "style-set ", 10)) ||
			                    (!strcmp(fail, "kawase-on") &&
			                     !strncmp(c, "kawase-on ", 10)));
			if (hit_fail) {
				msg = "ERROR: fixture server failure\n";
				rc = 1;
			} else if (!strncmp(c, "style-set ", 10)) {
				const char *js = c + 10;
				size_t jl = strlen(js);
				CHECK(jl >= 2 && js[0] == '{' &&
				      js[jl - 1] == '}');
				if (styled)
					test_write_text(styled, js);
				msg = "PASS: native menu-bar style active "
				      "(5/5 hooks, 1 context(s)).\n";
			} else if (!strcmp(c, "style-restore")) {
				if (styled)
					unlink(styled);
				msg = "PASS: native menu-bar style native "
				      "(0/5 hooks).\n";
			} else if (!strcmp(c, "style-status")) {
				msg = (styled && mkd_file_exists(styled) &&
				       !getenv("MKD_FIXTURE_STYLE_NATIVE")) ?
				              "PASS: native menu-bar style "
				              "active (5/5 hooks, 1 "
				              "context(s)).\n" :
				              "PASS: native menu-bar style "
				              "native (0/5 hooks).\n";
			} else if (!strcmp(c, "overview-load")) {
				if (loaded)
					test_write_text(loaded, "");
				msg = "PASS: wallpaper runtime loaded.\n";
			} else if (!strcmp(c, "overview-unload")) {
				if (loaded)
					unlink(loaded);
				msg = "HALT: wallpaper runtime unloaded.\n";
			} else if (!strcmp(c, "overview-status"))
				msg = (loaded && mkd_file_exists(loaded) &&
				       !getenv("MKD_FIXTURE_OVERVIEW_HALT")) ?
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
		free(styled);
		CHECK(mkd_write_text(argv[4], msg) == 0);
		return rc;
	}
	if (!strcmp(name, "defaults")) {
		const char *td = getenv("TMPDIR");
		char *dp = NULL;
		CHECK(argc >= 4);
		if (td && *td)
			dp = pathf("%s/fixture-defaults/%s.%s", td, argv[2],
			           argv[3]);
		if (!strcmp(argv[3], "Absent")) {
			free(dp);
			return 1;
		}
		if (!strcmp(argv[1], "write") && argc == 6 &&
		    !strcmp(argv[4], "-bool") && strcmp(argv[5], "true") &&
		    strcmp(argv[5], "false")) {
			free(dp);
			return 2;
		}
		if (fail && !strcmp(fail, "defaults") &&
		    (!strcmp(argv[1], "write") ||
		     !strcmp(argv[1], "delete"))) {
			free(dp);
			return 1;
		}
		if (!strcmp(argv[1], "write") && argc >= 6) {
			if (dp) {
				char *dir = pathf("%s/fixture-defaults", td);
				mkdir_p(dir);
				free(dir);
				test_write_text(dp, !strcmp(argv[5], "true") ?
				                            "1\n" :
				                    !strcmp(argv[5], "false") ?
				                            "0\n" :
				                            argv[5]);
			}
			free(dp);
			return 0;
		}
		if (!strcmp(argv[1], "delete")) {
			if (dp)
				unlink(dp);
			free(dp);
			return 0;
		}
		if (!strcmp(argv[1], "read")) {
			char *val = dp ? read_text(dp) : NULL;
			free(dp);
			if (!val)
				return 1;
			mkd_chomp(val);
			puts(val);
			free(val);
			return 0;
		}
		free(dp);
		puts("1");
		return 0;
	}
	if (!strcmp(name, "foldericon-core")) {
		static const char is_uuid[] =
			"01234567-89AB-CDEF-0123-456789ABCDEF.isdata";
		static const char is_tag[65] =
			"0123456789abcdef0123456789abcdef"
			"0123456789abcdef0123456789abcdef";
		const char *istore = getenv("MKD_ICON_STORE");
		CHECK(argc >= 2);
		if (!strcmp(argv[1], "prepare")) {
			char *body;
			CHECK(argc == 6);
			body = pathf("%s\t%s\t%s\n", is_uuid, is_tag, is_tag);
			test_write_textf(argv[3], "manifest.tsv", body);
			free(body);
			body = pathf("match\n%s\n%s\n", argv[2], argv[5]);
			test_write_textf(argv[3], "fit.txt", body);
			free(body);
		} else if (!strcmp(argv[1], "apply")) {
			if (istore && *istore) {
				char *p = pathf("%s/%s", istore, is_uuid);
				test_write_text(p, "icon");
				CHECK(setxattr(p, "org.makde.icon-theme",
				               is_tag, 64, 0,
				               XATTR_NOFOLLOW) == 0);
				free(p);
			}
		} else if (!strcmp(argv[1], "reset-themed")) {
			if (istore && *istore) {
				mkd_remove_tree(istore, 0);
				mkdir_p(istore);
			}
		} else if (!strcmp(argv[1], "reset-list")) {
			if (istore && *istore) {
				char *p = pathf("%s/%s", istore, is_uuid);
				if (mkd_file_exists(p))
					printf("%s\n", is_uuid);
				free(p);
			}
			return 0;
		} else if (!strcmp(argv[1], "reset-delete")) {
			if (istore && *istore)
				for (i = 2; i < argc; i++) {
					char *p = pathf("%s/%s", istore,
					                argv[i]);
					unlink(p);
					free(p);
				}
		} else if (!strcmp(argv[1], "status")) {
			for (i = 2; i < argc; i++)
				printf("none\t%s\n", argv[i]);
			return 0;
		}
		puts("PASS: fixture icon cache");
		return 0;
	}
	if (!strcmp(name, "panel-export")) {
		CHECK(argc >= 3);
		test_write_textf(argv[argc - 1], "pieces.tsv",
		                 "frame\tsouth\t0\n");
		return 0;
	}
	if (!strcmp(name, "tasks-export")) {
		CHECK(argc >= 3);
		test_write_textf(argv[argc - 1], "pieces.tsv",
		                 "frame\tnormal\t0\n");
		return 0;
	}
	if (!strcmp(name, "buttons-export")) {
		CHECK(argc >= 2);
		test_write_textf(argv[1], "close_active@2x.png", "PNG");
		return 0;
	}
	if (!strcmp(name, "icon-export")) {
		CHECK(argc >= 4);
		if (!strcmp(argv[1], "tray"))
			test_write_textf(argv[argc - 1], "colors",
			                 "text=17,34,51\n");
		else
			test_write_textf(argv[argc - 1],
			                 "places/folder/256.png", "PNG");
		return 0;
	}
	if (!strcmp(name, "panel-items")) {
		const char *cfg_log = getenv("MKD_FIXTURE_CFG_LOG");
		CHECK(argc >= 2);
		if (cfg_log && *cfg_log) {
			const char *mc = getenv("MKD_MENU_CONFIG");
			FILE *cf = fopen(cfg_log, "a");
			CHECK(cf);
			fprintf(cf, "panel-items:%s\t%s\n", argv[1],
			        mc ? mc : "");
			CHECK(fclose(cf) == 0);
		}
		if (!strcmp(argv[1], "server-settings")) {
			CHECK(argc == 3);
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
			int retired =
				getenv("MKD_FIXTURE_DOCK_RETIRED") != NULL;
			puts(retired ? "PASS: Dock production retired" :
			               "ERROR: Dock production active");
			return retired ? 0 : 1;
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
		const char *barrier = getenv("MKD_FIXTURE_MENU_BARRIER");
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
		CHECK(setenv("MKD_FIXTURE_MENU_BARRIER", barrier, 1) == 0);
	}
	if (delay)
		CHECK(setenv("MKD_FIXTURE_HOST_DELAY", "1", 1) == 0);
	CHECK(mkd_write_text(trace, "") == 0 &&
	      setenv("MKD_FIXTURE_FAIL", fail_val, 1) == 0);
	if (!(child = fork_checked()))
		_exit(panel_bc("on"));
	CHECK(wait_status(child) != 0 && panel_alive("host") != 0 &&
	      panel_alive("menus") != 0);
	if (want_apply >= 0) {
		text = read_text(trace);
		CHECK(text &&
		      (strstr(text, "\tapply\t") != NULL) == want_apply);
		free(text);
	}
	unsetenv("MKD_FIXTURE_FAIL");
	unsetenv("MKD_FIXTURE_HOST_DELAY");
	unsetenv("MKD_FIXTURE_MENU_BARRIER");
	if (barrier) {
		mkd_remove_tree(barrier, 0);
		free(barrier);
	}
}

static int
run_cli(int quiet, ...)
{
	char *av[8], *a;
	int ac = 0;
	pid_t pid;
	va_list ap;

	av[ac++] = "mkd";
	va_start(ap, quiet);
	while (ac < 7 && (a = va_arg(ap, char *)))
		av[ac++] = a;
	va_end(ap);
	av[ac] = NULL;
	if (!(pid = fork_checked())) {
		if (quiet)
			silence_fd(STDOUT_FILENO), silence_fd(STDERR_FILENO);
		_exit(mkd_main(ac, av));
	}
	return wait_status(pid);
}

static int
run_cli_out(char **out, ...)
{
	char *av[8], *a;
	int ac = 0, p[2];
	pid_t pid;
	va_list ap;

	av[ac++] = "mkd";
	va_start(ap, out);
	while (ac < 7 && (a = va_arg(ap, char *)))
		av[ac++] = a;
	va_end(ap);
	av[ac] = NULL;
	CHECK(pipe(p) == 0);
	if (!(pid = fork_checked())) {
		close(p[0]);
		dup2(p[1], STDOUT_FILENO);
		close(p[1]);
		silence_fd(STDERR_FILENO);
		_exit(mkd_main(ac, av));
	}
	close(p[1]);
	*out = read_descriptor(p[0], 1);
	close(p[0]);
	return wait_status(pid);
}

static int
run_panel_quiet(const char *vb)
{
	pid_t pid;

	if (!(pid = fork_checked())) {
		silence_fd(STDERR_FILENO);
		_exit(panel_bc(vb));
	}
	return wait_status(pid);
}

static void
check_file_eq(const char *path, const char *want)
{
	char *t = read_text(path);

	CHECK(t && !strcmp(t, want));
	free(t);
}

static void
check_panel_start_aborted(const char *trace, const char *fail_val,
                          const char *only, const char *prof,
                          const char *saved_prof)
{
	CHECK(mkd_write_text(trace, "") == 0 &&
	      setenv("MKD_FIXTURE_FAIL", fail_val, 1) == 0 &&
	      run_all("on", only) != 0);
	unsetenv("MKD_FIXTURE_FAIL");
	CHECK(!is_on("panel"));
	TEST_REJECT_TRACE(trace, "panel-items\tserver-settings");
	TEST_REJECT_TRACE(trace, "mkd-status-owners\tapply");
	TEST_REJECT_TRACE(trace, "outputs-retire ");
	TEST_REJECT_TRACE(trace, "overview-load");
	if (prof && saved_prof)
		check_file_eq(prof, saved_prof);
}

static void
check_icon_step(const char *trace, const char *cfg_dir, const char *verb,
                char *arg, int want_act, int want_on, int want_mark,
                const char *want_trace, const char *reject_trace)
{
	char *av[1] = { arg };

	CHECK(mkd_write_text(trace, "") == 0 &&
	      module_run("icon-theme", verb, arg ? 1 : 0, arg ? av : NULL) ==
	              0 &&
	      theme_active() == want_act && is_on("icon-theme") == want_on &&
	      mkd_config_icons_enabled(cfg_dir) == want_mark);
	if (want_trace)
		TEST_EXPECT_TRACE(trace, want_trace);
	if (reject_trace)
		TEST_REJECT_TRACE(trace, reject_trace);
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
		"bin/defaults",           "build/mkd-root",
		"build/menubar-bar",      "build/menubar-status",
		"build/panel-items",      "build/dock-call",
		"build/window-buttons",   "build/foldericon-core",
		"build/appicon-core",     "build/launchctl",
		"build/mkd-windowserver"
	};
	char *path, *trace, *text, *backup, *mb, *db, *pr, *istore;
	pid_t child;

	spawn_proc = fixture_spawn;
	menubar_poll_fn = fixture_menubar_poll;
	if (getenv("MKD_FIXTURE_TRACE"))
		return !strcmp(argv[0], getenv("MKD_FIXTURE_BINARY")) ?
		               mkd_main(argc, argv) :
		               fixture(argc, argv);
	setvbuf(stdout, NULL, _IOLBF, 0);
	argv0 = "mkd-lifecycle-test";
	CHECK(realpath(argv[0], binary));
	test_mkdtemp(tmp, sizeof(tmp), "mkd-lifecycle");
	root = tmp;
	dock_state = pathf("%s/makde", tmp);
	panel_state = pathf("%s/panel", dock_state);
	settings = pathf("%s/home/.config/makde", tmp);
	panel_config = pathf("%s/config.json", settings);
	trace = pathf("%s/trace", tmp);
	istore = pathf("%s/icon-store", tmp);
	mkdir_p(istore);
	path = pathf("%s/data", tmp);
	CHECK(setenv("MKD_DATA_DIR", path, 1) == 0);
	test_write_textf(path, "assets/panel/pieces.tsv", "frame\tsouth\t0\n");
	test_write_textf(path, "assets/tasks/pieces.tsv",
	                 "frame\tnormal\t0\n");
	test_write_textf(path, "assets/buttons/close_active@2x.png", "PNG");
	test_write_textf(path, "assets/tray/colors", "text=17,34,51\n");
	test_write_textf(path, "assets/icons/places/folder/256.png", "PNG");
	free(path);
	unsetenv("XDG_DATA_HOME");
	unsetenv("XDG_CONFIG_HOME");
	unsetenv("MKD_VENDOR_DIR");
	CHECK(setenv("MKD_ICON_STORE", istore, 1) == 0 &&
	      setenv("MKD_FIXTURE_TRACE", trace, 1) == 0 &&
	      setenv("MKD_FIXTURE_BINARY", binary, 1) == 0 &&
	      setenv("MKD_ROOT", tmp, 1) == 0 &&
	      setenv("MKD_CONFIG_DIR", settings, 1) == 0 &&
	      setenv("TMPDIR", tmp, 1) == 0);
	path = pathf("%s/home", tmp);
	CHECK(setenv("HOME", path, 1) == 0);
	free(path);
	path = pathf("%s/bin:/usr/bin:/bin:/usr/sbin:/sbin", tmp);
	CHECK(setenv("PATH", path, 1) == 0);
	free(path);
	test_symlink_tools(binary, tmp, tools, LEN(tools));
	path = pathf("%s/build/launchctl", tmp);
	CHECK(setenv("MKD_FIXTURE_LAUNCHCTL", path, 1) == 0);
	free(path);

	path = pathf("%s/menu-barrier", tmp);
	mkdir_p(path);
	CHECK(setenv("MKD_FIXTURE_MENU_BARRIER", path, 1) == 0 &&
	      setenv("MKD_FIXTURE_HOST_DELAY", "1", 1) == 0 &&
	      panel_bc("on") == 0);
	unsetenv("MKD_FIXTURE_HOST_DELAY");
	unsetenv("MKD_FIXTURE_MENU_BARRIER");
	mkd_remove_tree(path, 0);
	free(path);
	CHECK(panel_alive("host") == 0 && panel_alive("menus") == 0 &&
	      mkd_write_text(trace, "") == 0 && panel_bc("off") == 0);
	path = pathf("menubar-bar\t%s\toff\n", root);
	TEST_REJECT_TRACE(trace, "height");
	check_trace_order(
		trace,
		(const char *[]){ "mkd-windowserver\tkawase-off\t",
		                  "mkd-windowserver\toutputs-restore\t",
		                  path },
		3);
	check_trace_order(
		trace,
		(const char *[]){ "mkd-windowserver\toutputs-restore\t",
		                  "\trestore\t" },
		2);
	free(path);
	CHECK(panel_alive("host") != 0 && panel_alive("menus") != 0 &&
	      !is_on("panel") && panel_bc("off") == 0);
	CHECK(finder_features_on() == (FF_PREVIEW | 2));
	CHECK(setenv("MKD_FIXTURE_FAIL", "finder-preview", 1) == 0 &&
	      finder_features_on() == 2);
	CHECK(setenv("MKD_FIXTURE_FAIL", "finder-buttons", 1) == 0 &&
	      finder_features_on() == FF_PREVIEW);
	CHECK(setenv("MKD_FIXTURE_FAIL", "finder-both", 1) == 0 &&
	      finder_features_on() == 0);
	unsetenv("MKD_FIXTURE_FAIL");
	CHECK(dock_load("force", 1, (char *[]){ "finder-preview" }) == 0 &&
	      getenv("MKD_RELAUNCH") == NULL);

	expect_panel_on_fail(tmp, trace, "menu-barrier", 0, "menus", -1);
	expect_panel_on_fail(tmp, trace, "menu-barrier", 0, "status", -1);
	/* Before serving, status setup never starts and cannot release a barrier. */
	expect_panel_on_fail(tmp, trace, NULL, 0, "host-start", 0);
	expect_panel_on_fail(tmp, trace, "host-barrier", 1, "host-ready", 1);
	expect_panel_on_fail(tmp, trace, NULL, 0, "server-settings", -1);
	CHECK(panel_bc("on") == 0 && panel_bc("off") == 0);

	backup = pathf("%s/finder-preferences", settings);
	CHECK(mkd_write_text(trace, "") == 0 && !is_on("finder/preferences") &&
	      finder_tweaks("on") == 0 && is_on("finder/preferences") &&
	      !mkd_file_exists(backup));
	CHECK(mkd_write_text(trace, "") == 0 && finder_tweaks("off") == 0 &&
	      !is_on("finder/preferences") && !mkd_file_exists(backup));
	TEST_EXPECT_TRACE(
		trace,
		"defaults\tdelete\tcom.apple.finder\tDisableAllAnimations\n");
	TEST_EXPECT_TRACE(
		trace,
		"defaults\tdelete\tcom.apple.finder\tFXDefaultSearchScope\n");

	CHECK(finder_tweaks("on") == 0 && is_on("finder/preferences") &&
	      setenv("MKD_FIXTURE_FAIL", "defaults", 1) == 0);
	if (!(child = fork_checked()))
		_exit(finder_tweaks("off"));
	CHECK(wait_status(child) != 0 && is_on("finder/preferences") &&
	      setenv("MKD_FIXTURE_FAIL", "outputs-restore", 1) == 0 &&
	      panel_bc("off") != 0 && is_on("panel"));
	unsetenv("MKD_FIXTURE_FAIL");
	CHECK(finder_tweaks("off") == 0 && !is_on("finder/preferences"));
	CHECK(panel_bc("off") == 0 && !is_on("panel") && !is_on("menu-bar") &&
	      mkd_write_text(trace, "") == 0 && menu_bar_cmd("on") == 0 &&
	      is_on("menu-bar"));
	TEST_EXPECT_TRACE(trace, "mkd-windowserver\tkawase-on ");
	TEST_EXPECT_TRACE(trace, "mkd-windowserver\tstyle-set {");
	{
		char *st_json = pathf("%s/fixture-style-loaded", dock_state),
		     *js = read_text(st_json),
		     *mcfg = pathf("%s/custom-mb.json", tmp), kw[96], st[512];
		CHECK(js && strstr(js, "\"bg\":\"#") &&
		      strstr(js, "\"fg\":\"#") &&
		      strstr(js, "\"accent\":\"#") &&
		      strstr(js, "\"border\":\"#") &&
		      strstr(js, "\"height\":") && strstr(js, "\"radius\":") &&
		      strstr(js, "\"blur\":") && strstr(js, "\"opacity\":"));
		test_write_text(
			mcfg,
			"{\"nested\":{\"bg\":\"#ffffff\",\"height\":50},"
			"\"bg\":\"#112233\",\"background\":[1,1,1],"
			"\"text\":[0.8,0.8,0.8],\"accent\":\"#336699\","
			"\"blurStrength\":9,\"blur\":2,\"noiseStrength\":7,"
			"\"opacity\":0.65,\"opacityMode\":\"opaque\","
			"\"backgroundContrast\":false,\"saturation\":150,"
			"\"height\":28,\"thickness\":40,\"radius\":6}\n");
		CHECK(setenv("MKD_MENU_CONFIG", mcfg, 1) == 0);
		menu_bar_style_build(kw, sizeof(kw), st, sizeof(st));
		unsetenv("MKD_MENU_CONFIG");
		CHECK(!strcmp(kw, "kawase-on 9 1500 7 1000 1000") &&
		      strstr(st, "\"bg\":\"#112233\"") &&
		      strstr(st, "\"fg\":\"#cccccc\"") &&
		      strstr(st, "\"accent\":\"#336699\"") &&
		      strstr(st, "\"height\":28,\"radius\":6,\"blur\":9,"
		                 "\"opacity\":0.65"));
		unlink(mcfg), free(mcfg), free(js), free(st_json);
	}
	TEST_REJECT_TRACE(trace, "panel-items");
	TEST_REJECT_TRACE(trace, "menubar-bar");
	TEST_REJECT_TRACE(trace, "menubar-status");
	TEST_REJECT_TRACE(trace, "dock-call");
	TEST_REJECT_TRACE(trace, "dock-background");
	CHECK(mkd_write_text(trace, "") == 0 && menu_bar_cmd("status") == 0);
	TEST_EXPECT_TRACE(trace, "mkd-windowserver\tstyle-status\t");
	TEST_EXPECT_TRACE(trace, "mkd-windowserver\tkawase-status\t");
	CHECK(setenv("MKD_FIXTURE_STYLE_NATIVE", "1", 1) == 0 &&
	      menu_bar_cmd("status") != 0);
	unsetenv("MKD_FIXTURE_STYLE_NATIVE");
	CHECK(mkd_write_text(trace, "") == 0 && panel_bc("on") == 0 &&
	      !is_on("menu-bar") && is_on("panel"));
	TEST_EXPECT_TRACE(trace, "mkd-windowserver\tstyle-restore\t");
	CHECK(menu_bar_cmd("on") != 0 && !is_on("menu-bar") &&
	      module_run("dock/background", "on", 0, NULL) != 0 &&
	      panel_bc("off") == 0 && !is_on("panel") &&
	      menu_bar_cmd("on") == 0 &&
	      setenv("MKD_FIXTURE_FAIL", "style-restore", 1) == 0 &&
	      menu_bar_cmd("off") != 0 && is_on("menu-bar"));
	unsetenv("MKD_FIXTURE_FAIL");
	CHECK(mkd_write_text(trace, "") == 0 && menu_bar_cmd("off") == 0 &&
	      !is_on("menu-bar"));
	check_trace_order(
		trace,
		(const char *[]){ "mkd-windowserver\tstyle-restore\t",
		                  "mkd-windowserver\tkawase-off\t" },
		2);

	test_write_textf(tmp, "config/icons.tsv",
	                 "place\tfolder\tplaces/folder\n");
	unlink(backup);
	self = binary;
	CHECK(setenv("MKD_FIXTURE_AGGREGATE", "1", 1) == 0);

	path = pathf("%s/reports-on", tmp);
	CHECK(setenv("MKD_REPORT_DIR", path, 1) == 0 &&
	      mkd_write_text(trace, "") == 0 && run_all("on", NULL) == 0);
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
	TEST_EXPECT_TRACE(trace, "mkd-windowserver\toverview-load\t");
	TEST_EXPECT_TRACE(trace,
	                  "mkd-windowserver\toverview-tiling 48 0 1\t");
	TEST_EXPECT_TRACE(trace, "window-buttons.pid");
	TEST_REJECT_TRACE(trace, "foldericon-core\tapply\t");
	TEST_REJECT_TRACE(trace, "launchctl\tbootstrap\t");
	check_trace_order(
		trace,
		(const char *[]){ "\tload\tfinder-preview\n",
		                  "dock-call\torg.makde.windowbuttons." },
		2);

	path = pathf("%s/reports-off", tmp);
	CHECK(setenv("MKD_REPORT_DIR", path, 1) == 0 &&
	      mkd_write_text(trace, "") == 0 && run_all("off", NULL) == 0);
	check_reports(path);
	CHECK(state_alive_in(dock_state, "window-buttons") != 0);
	pr = read_rel(path, "panel");
	mb = read_rel(path, "menu-bar");
	CHECK(pr && strstr(pr, "HALT:") && !strstr(pr, "OFF:") && mb &&
	      strstr(mb, "NATV:") && !strstr(mb, "OFF:"));
	free(pr);
	free(mb);
	free(path);
	TEST_EXPECT_TRACE(trace, "mkd-windowserver\toverview-unload\t");
	TEST_REJECT_TRACE(trace, "foldericon-core\trestore\t");
	check_trace_order(
		trace,
		(const char *[]){ "mkd-windowserver\toverview-unload\t",
		                  "\tPanel\t", "\tMenu bar\t", "\tFinder\t" },
		4);
	check_trace_order(
		trace, (const char *[]){ "\tWindow buttons\t", "\tFinder\t" },
		2);

	path = pathf("%s/reports-panel-off", tmp);
	CHECK(setenv("MKD_NO_PROFILE", "1", 1) == 0 &&
	      setenv("MKD_REPORT_DIR", path, 1) == 0 &&
	      mkd_write_text(trace, "") == 0 && run_all("off", "panel") == 0);
	unsetenv("MKD_NO_PROFILE");
	text = read_rel(path, "panel.rc");
	CHECK(text && !strcmp(text, "0\n"));
	free(text);
	CHECK(!test_is_filef(path, "menu-bar.rc") &&
	      !test_is_filef(path, "dock-background.rc") &&
	      !test_is_filef(path, "icon-theme.rc"));
	free(path);
	TEST_REJECT_TRACE(trace, "\tapply\t");
	TEST_REJECT_TRACE(trace, "\trestore\t");
	TEST_REJECT_TRACE(trace, "defaults\twrite\t");
	TEST_EXPECT_TRACE(trace, "mkd-report\trow\t");
	TEST_EXPECT_TRACE(trace, "\tPanel\t");
	TEST_REJECT_TRACE(trace, "\tMenu bar\t");
	TEST_REJECT_TRACE(trace, "\tDock\t-\t");
	TEST_REJECT_TRACE(trace, "\tFinder\t-\t");
	TEST_REJECT_TRACE(trace, "\tIcon theme\t");

	CHECK(setenv("MKD_NO_PROFILE", "1", 1) == 0 &&
	      setenv("MKD_FIXTURE_FAIL", "icon-theme-row", 1) == 0 &&
	      run_all("off", "panel") == 0 && run_all("status", NULL) != 0);
	unsetenv("MKD_FIXTURE_FAIL");
	unsetenv("MKD_NO_PROFILE");

	/* Deleting ~/.config/makde and running mkd 1 regenerates config.json
	 * (with theme, modules, panel, menubar) and themes/oxygen.json. */
	{
		char *prof = pathf("%s/config.json", settings);
		char *tdef = pathf("%s/themes/oxygen.json", settings);
		char *ptxt;

		mkd_remove_tree(settings, 0);
		CHECK(!mkd_dir_exists(settings));
		CHECK(run_all("on", NULL) == 0);
		CHECK(mkd_file_exists(prof) && mkd_file_exists(tdef));
		ptxt = read_text(prof);
		CHECK(ptxt && strstr(ptxt, "\"theme\"") &&
		      strstr(ptxt, "\"panel\"") &&
		      strstr(ptxt, "\"menubar\"") &&
		      strstr(ptxt, "\"dock\"") && strstr(ptxt, "\"finder\"") &&
		      strstr(ptxt, "\"windowButtons\"") &&
		      strstr(ptxt, "\"icons\"") &&
		      !strstr(ptxt, "\"modules\"") && !strstr(ptxt, "//"));
		free(ptxt);
		free(prof);
		free(tdef);
	}
	CHECK(setenv("MKD_FIXTURE_FAIL", "outputs-restore", 1) == 0 &&
	      mkd_write_text(trace, "") == 0 && run_all("off", NULL) != 0 &&
	      panel_alive("host") != 0 && panel_alive("menus") != 0);
	TEST_REJECT_TRACE(trace, "\tspawn\t");
	unsetenv("MKD_FIXTURE_FAIL");
	CHECK(run_all("off", NULL) == 0);

	path = pathf("%s/reports-menu-bar-on", tmp);
	CHECK(setenv("MKD_REPORT_DIR", path, 1) == 0 &&
	      mkd_write_text(trace, "") == 0 &&
	      run_all("on", "menu-bar") == 0);
	check_reports(path);
	CHECK(is_on("menu-bar") && !is_on("panel"));
	text = read_text(trace);
	CHECK(text != NULL);
	{
		char *mbrow = strstr(text, "\tMenu bar\t"),
		     *nl = mbrow ? strchr(mbrow, '\n') : NULL;
		CHECK(mbrow && nl);
		*nl = '\0';
		CHECK(!strstr(mbrow, "\tBar window\t") &&
		      !strstr(mbrow, "\tDock\t") &&
		      strstr(mbrow, "\tWindowServer"));
	}
	free(text);
	CHECK(!test_is_filef(path, "panel"));
	mb = read_rel(path, "menu-bar");
	CHECK(mb && strstr(mb, "PASS:"));
	free(mb);
	free(path);
	CHECK(run_all("status", "menu-bar") == 0);
	/* Saved module profile: -m -d -f -b persists across mkd 0 -> mkd 1
	 * inside ~/.config/makde/config.json, NEVER inside source repo root.
	 */
	{
		char *prof = pathf("%s/config.json", settings),
		     *repo_prof = pathf("%s/modules", root), *saved_prof,
		     *ptxt;
		CHECK(!run_cli(0, "-d", "1", NULL) &&
		      !run_cli(0, "-f", "1", NULL) &&
		      !run_cli(0, "-b", "1", NULL));
		CHECK(mkd_file_exists(prof) && !mkd_file_exists(repo_prof));
		saved_prof = read_text(prof);
		{
			unsigned mk = 0;
			CHECK(profile_load(&mk) == 1 && !(mk & mod_mask(PN)) &&
			      (mk & mod_mask(MB)) &&
			      (mk & mod_mask("dock/background")) &&
			      (mk & mod_mask(FP)) && (mk & mod_mask(FV)) &&
			      (mk & mod_mask(WB)));
		}
		CHECK(saved_prof &&
		      !strstr(saved_prof, "\"backgroundOwner\"") &&
		      !strstr(saved_prof, "\"integrated\"") &&
		      strstr(saved_prof, "\"menubar\"") &&
		      strstr(saved_prof, "\"dock\"") &&
		      strstr(saved_prof, "\"finder\"") &&
		      strstr(saved_prof, "\"windowButtons\""));
		CHECK(run_all("off", NULL) == 0 && !is_on("menu-bar") &&
		      !is_on("dock/background") && !is_on("window-buttons") &&
		      !is_on("panel"));
		/* mkd 0 must NOT clear or overwrite saved profile. */
		check_file_eq(prof, saved_prof);
		/* mkd 1 starts saved profile (-m -d -f -b), NOT panel! */
		CHECK(run_all("on", NULL) == 0 && !is_on("panel") &&
		      is_on("menu-bar") && is_on("dock/background") &&
		      is_on("dock/finder-icon") && is_on("dock/trash-icon") &&
		      is_on("window-buttons"));
		/* P1-2: failed restoration of a conflicting Dock or menu-bar
		 * module must abort panel startup before starting panel and
		 * leave the saved profile untouched. */
		check_panel_start_aborted(trace, "dock-restore", "panel", prof,
		                          saved_prof);
		CHECK(is_on("dock/background") && menu_bar_cmd("on") == 0 &&
		      is_on("menu-bar"));
		check_panel_start_aborted(trace, "style-restore", "panel",
		                          prof, saved_prof);
		CHECK(is_on("menu-bar") && is_on("dock/background"));
		/* P1-4: theme reload passes MKD_NO_PROFILE=1 so even a failed
		 * second-phase reload leaves saved modules intact. */
		test_write_textf(tmp,
		                 "data/cache/oxygen-default-v6.8.4-16b/panel/"
		                 "pieces.tsv",
		                 "frame\tsouth\t0\n");
		test_write_textf(tmp,
		                 "data/cache/oxygen-default-v6.8.4-16b/tasks/"
		                 "pieces.tsv",
		                 "frame\tnormal\t0\n");
		test_write_textf(tmp,
		                 "data/cache/oxygen-default-v6.8.4-16b/"
		                 "buttons/close_active@2x.png",
		                 "PNG");
		test_write_textf(tmp,
		                 "data/cache/oxygen-default-v6.8.4-16b/"
		                 "tray/colors",
		                 "text=17,34,51\n");
		test_write_textf(tmp,
		                 "data/cache/oxygen-default-v6.8.4-16b/"
		                 "icons/places/folder/256.png",
		                 "PNG");
		test_write_textf(tmp,
		                 "data/cache/oxygen-default-v6.8.4-16b/"
		                 "theme.meta",
		                 "name=oxygen\nversion=v6.8.4-16b\n");
		test_write_textf(tmp, "config/panel.json", "{}\n");
		test_write_textf(tmp, "config/menubar.json", "{}\n");
		CHECK(setenv("MKD_FIXTURE_FAIL", "style-set", 1) == 0);
		if (!(child = fork_checked())) {
			silence_fd(STDOUT_FILENO), silence_fd(STDERR_FILENO);
			_exit(mkd_theme_switch(root, self, settings, 1,
			                       (char *[]){ "oxygen" }));
		}
		CHECK(wait_status(child) != 0);
		unsetenv("MKD_FIXTURE_FAIL");
		CHECK(!is_on("menu-bar") && !is_on("dock/background") &&
		      !is_on("finder/folder-previews") &&
		      !is_on("window-buttons"));
		{
			unsigned mk = 0;
			CHECK(profile_load(&mk) == 1 && !(mk & mod_mask(PN)) &&
			      (mk & mod_mask(MB)) &&
			      (mk & mod_mask("dock/background")) &&
			      (mk & mod_mask(WB)));
		}
		/* mkd 1 recovers all saved modules cleanly. */
		CHECK(run_all("on", NULL) == 0 && !is_on("panel") &&
		      is_on("menu-bar") && is_on("dock/background") &&
		      is_on("dock/finder-icon") && is_on("dock/trash-icon") &&
		      is_on("window-buttons"));
		/* Direct MKD_NO_PROFILE=1 suppresses profile writes. */
		free(saved_prof);
		saved_prof = read_text(prof);
		CHECK(setenv("MKD_NO_PROFILE", "1", 1) == 0 &&
		      !run_cli(0, "-b", "0", NULL) &&
		      !is_on("window-buttons") &&
		      !run_cli(0, "-p", "1", NULL) && is_on("panel") &&
		      !is_on("menu-bar") && !is_on("dock/background"));
		unsetenv("MKD_NO_PROFILE");
		check_file_eq(prof, saved_prof);
		free(saved_prof);
		CHECK(run_all("off", NULL) == 0 && !is_on("panel") &&
		      run_all("on", NULL) == 0 && !is_on("panel") &&
		      is_on("menu-bar") && is_on("dock/background"));
		/* Switching back to panel updates profile with mutual
		 * exclusion. */
		CHECK(run_all("on", "panel") == 0 && is_on("panel") &&
		      !is_on("menu-bar") && !is_on("dock/background"));
		{
			unsigned mk = 0;
			CHECK(profile_load(&mk) == 1 && (mk & mod_mask(PN)) &&
			      !(mk & mod_mask(MB)) &&
			      !(mk & mod_mask("dock/background")));
		}
		/* Chained actions: -p 0 -m 1 -d 1 and bundled -md 0. */
		CHECK(!run_cli(1, "-p", "0", "-m", "1", "-d", "1", NULL) &&
		      !is_on("panel") && is_on("menu-bar") &&
		      is_on("dock/background"));
		CHECK(!run_cli(1, "-md", "0", NULL) && !is_on("menu-bar") &&
		      !is_on("dock/background"));
		CHECK(!run_cli(1, "-p", "1", NULL) && is_on("panel"));
		/* P1-2 via mkd 1 when saved profile wants panel but an
		 * active Dock module fails to stop. */
		CHECK(run_all("off", NULL) == 0 && !is_on("panel"));
		set_mark("dock/background", "on");
		check_panel_start_aborted(trace, "dock-restore", NULL, NULL,
		                          NULL);
		CHECK(is_on("dock/background"));
		set_mark("dock/background", "off");
		CHECK(run_all("on", NULL) == 0 && is_on("panel") &&
		      !is_on("menu-bar") && run_all("off", NULL) == 0 &&
		      !is_on("panel"));
		/* P1: malformed, unreadable, or unwritable config must fail
		 * instead of silently behaving as empty or dropping saves. */
		test_write_text(prof, "{\"panel\":{\"enabled\":\"yes\"}}\n");
		CHECK(run_cli(1, "1", NULL) != 0 && !is_on("panel") &&
		      run_cli(1, "-b", "1", NULL) != 0);
		check_file_eq(prof, "{\"panel\":{\"enabled\":\"yes\"}}\n");
		CHECK(module_run("window-buttons", "off", 0, NULL) == 0);
		test_write_text(
			prof,
			"{\"panel\":{\"enabled\":false},"
			"\"menubar\":{\"enabled\":false},"
			"\"dock\":{\"background\":{\"enabled\":false},"
			"\"finderIcon\":{\"enabled\":false},"
			"\"trashIcon\":{\"enabled\":false}},"
			"\"finder\":{\"preferences\":{\"enabled\":false},"
			"\"folderPreviews\":{\"enabled\":false}},"
			"\"windowButtons\":{\"enabled\":false}}\n");
		CHECK(run_cli(1, "1", NULL) == 0 && !is_on("panel") &&
		      !is_on("menu-bar") && !is_on("window-buttons"));
		test_write_text(
			prof,
			"{\"panel\":{\"enabled\":false},"
			"\"menubar\":{\"enabled\":true},"
			"\"dock\":{\"background\":{\"enabled\":true}},"
			"\"finder\":{\"preferences\":{\"enabled\":false},"
			"\"folderPreviews\":{\"enabled\":false}},"
			"\"windowButtons\":{\"enabled\":true}}\n");
		CHECK(run_cli(1, "1", NULL) == 0 && !is_on("panel") &&
		      is_on("menu-bar") && is_on("dock/background") &&
		      is_on("window-buttons") && run_all("off", NULL) == 0);
		CHECK(unlink(prof) == 0);
		mkdir_p(prof);
		CHECK(run_cli(1, "1", NULL) != 0 &&
		      run_cli(1, "-m", "1", NULL) != 0 &&
		      profile_save(mod_mask(PN)) < 0 &&
		      module_run("menu-bar", "off", 0, NULL) == 0);
		mkd_remove_tree(prof, 0);
		if (geteuid()) {
			test_write_text(prof,
			                "{\"panel\":{\"enabled\":true}}\n");
			CHECK(chmod(prof, 0000) == 0 &&
			      run_cli(1, "1", NULL) != 0 && !is_on("panel") &&
			      run_cli(1, "-b", "1", NULL) != 0 &&
			      chmod(prof, 0644) == 0);
			check_file_eq(prof,
			              "{\"panel\":{\"enabled\":true}}\n");
			CHECK(module_run("window-buttons", "off", 0, NULL) ==
			      0);
			CHECK(chmod(settings, 0555) == 0 &&
			      run_cli(1, "-m", "1", NULL) != 0 &&
			      run_cli(1, "-d", "background", "1", NULL) != 0 &&
			      run_cli(1, "-b", "1", NULL) != 0 &&
			      chmod(settings, 0755) == 0);
			check_file_eq(prof,
			              "{\"panel\":{\"enabled\":true}}\n");
			CHECK(run_all("off", NULL) == 0);
		}
		unlink(prof);
		/* Bundled extract returning 1 must reset r0 so -d/-f exit 0
		 * and persist dock modules cleanly. */
		unsetenv("MKD_ROOT");
		CHECK(setenv("MKD_FIXTURE_BUNDLE_ROOT", tmp, 1) == 0 &&
		      !run_cli(1, "-d", "1", NULL));
		{
			unsigned mk = 0;
			CHECK(profile_load(&mk) == 1 &&
			      (mk & mod_mask("dock/background")) &&
			      (mk & mod_mask("dock/finder-icon")) &&
			      (mk & mod_mask("dock/trash-icon")));
		}
		CHECK(!run_cli(1, "-d", "-s", NULL) &&
		      !run_cli(1, "-f", "-s", NULL) &&
		      !run_cli(1, "-d", "0", NULL) &&
		      !run_cli(1, "-f", "0", NULL));
		{
			unsigned mk = 0;
			CHECK(profile_load(&mk) == 1 &&
			      !(mk & mod_mask("dock/background")) &&
			      !(mk & mod_mask("dock/finder-icon")) &&
			      !(mk & mod_mask("dock/trash-icon")));
		}
		(void)ptxt;
		unsetenv("MKD_FIXTURE_BUNDLE_ROOT");
		CHECK(setenv("MKD_ROOT", tmp, 1) == 0);
		/* Native menu bar status waits up to 1500 ms for MenuBarAgent,
		 * and -v -m -s / -m -v -s prints raw style-status when on. */
		last_poll_wait = -1;
		CHECK(!is_on("menu-bar") && !is_on("panel") &&
		      menu_bar_cmd("status") == 0 && last_poll_wait == 1500);
		{
			char *out = NULL;
			CHECK(menu_bar_cmd("on") == 0 &&
			      run_cli_out(&out, "-v", "-m", "-s", NULL) == 0 &&
			      out &&
			      strstr(out, "5/5 hooks, 1 context(s)") != NULL);
			free(out);
			CHECK(run_cli_out(&out, "-m", "-v", "-s", NULL) == 0 &&
			      out &&
			      strstr(out, "5/5 hooks, 1 context(s)") != NULL);
			free(out);
			CHECK(run_cli_out(&out, "-m", "-s", NULL) == 0 &&
			      out && !strstr(out, "5/5 hooks"));
			free(out);
			CHECK(menu_bar_cmd("off") == 0 &&
			      run_cli_out(&out, "-v", "-m", "-s", NULL) == 0 &&
			      out && !strstr(out, "0/5 hooks"));
			free(out);
		}
		unlink(prof);
		free(prof);
		free(repo_prof);
	}

	{
		CHECK(mkd_write_text(trace, "") == 0 && panel_bc("on") == 0 &&
		      is_on("panel"));
		TEST_EXPECT_TRACE(trace, "mkd-windowserver\toverview-load\t");
		CHECK(mkd_write_text(trace, "") == 0 &&
		      panel_bc("status") == 0);
		TEST_EXPECT_TRACE(trace,
		                  "mkd-windowserver\toverview-status\t");
		CHECK(setenv("MKD_FIXTURE_OVERVIEW_HALT", "1", 1) == 0 &&
		      run_panel_quiet("status") != 0);
		unsetenv("MKD_FIXTURE_OVERVIEW_HALT");
		CHECK(setenv("MKD_FIXTURE_FAIL", "overview-unload", 1) == 0 &&
		      run_panel_quiet("off") != 0 &&
		      setenv("MKD_FIXTURE_FAIL", "frames-restore", 1) == 0 &&
		      run_panel_quiet("off") != 0);
		path = pathf("%s/restore.pending", panel_state);
		CHECK(mkd_file_exists(path));
		free(path);
		unsetenv("MKD_FIXTURE_FAIL");
		CHECK(mkd_write_text(trace, "") == 0 &&
		      panel_bc("off") == 0 && !is_on("panel"));
		TEST_EXPECT_TRACE(trace,
		                  "mkd-windowserver\toverview-unload\t");
		CHECK(panel_bc("on") == 0 && mkd_write_text(trace, "") == 0 &&
		      setenv("MKD_FIXTURE_FAIL", "menus-stop", 1) == 0 &&
		      run_panel_quiet("off") != 0);
		unsetenv("MKD_FIXTURE_FAIL");
		path = pathf("menubar-bar\t%s\toff\n", root);
		TEST_EXPECT_TRACE(trace, path);
		free(path);
		CHECK(panel_bc("off") == 0 && !is_on("panel"));
	}
	{
		char *loaded = pathf("%s/dock-background.loaded", dock_state);
		CHECK(!dock_retired());
		test_write_text(loaded,
		                "12345 org.makde.dock-background-test\n");
		CHECK(!dock_retired());
		CHECK(setenv("MKD_FIXTURE_DOCK_RETIRED", "1", 1) == 0 &&
		      dock_retired());
		path = pathf("%s/reports-orphan-dock-off", tmp);
		CHECK(setenv("MKD_REPORT_DIR", path, 1) == 0 &&
		      mkd_write_text(trace, "") == 0 && !is_on("panel") &&
		      run_all("off", "panel") == 0);
		check_reports(path);
		free(path);
		if (geteuid())
			TEST_EXPECT_TRACE(trace, "mkd-root\trun\t");
		TEST_EXPECT_TRACE(trace,
		                  "mkd-windowserver\toutputs-restore\t");
		TEST_EXPECT_TRACE(trace, "\tframes-restore\t");
		unsetenv("MKD_FIXTURE_DOCK_RETIRED");
		unlink(loaded);
		free(loaded);
	}
	{
		char *finder_arg[] = { "Finder" },
		     *panel_arg[] = { "build/assets/panel" };
		char *legacy_plist = pathf("%s/home/Library/LaunchAgents/"
		                           "org.makde.windowbuttons.plist",
		                           tmp);
		test_write_text(legacy_plist, "<plist/>\n");
		CHECK(mkd_write_text(trace, "") == 0 &&
		      window_buttons("on", 0, NULL) == 0);
		CHECK(state_alive_in(dock_state, "window-buttons") == 0 &&
		      !mkd_file_exists(legacy_plist));
		TEST_EXPECT_TRACE(trace, "launchctl\tbootout\t");
		TEST_REJECT_TRACE(trace, "launchctl\tbootstrap\t");
		CHECK(window_buttons("status", 0, NULL) == 0);
		CHECK(module_run("window-buttons", "off", 0, NULL) == 0 &&
		      state_alive_in(dock_state, "window-buttons") != 0 &&
		      window_buttons("status", 0, NULL) != 0);
		free(legacy_plist);
		CHECK(mkd_write_text(trace, "") == 0 &&
		      setenv("MKD_FIXTURE_FAIL", "dock-call-off", 1) == 0 &&
		      window_buttons("off", 1, finder_arg) == 0);
		unsetenv("MKD_FIXTURE_FAIL");
		path = pathf("window-buttons\t%s\toff\tFinder\n", root);
		TEST_EXPECT_TRACE(trace, path);
		free(path);
		check_marked_module("window-buttons", finder_arg);
		CHECK(module_run("dock/background", "on", 1, panel_arg) == 0 &&
		      is_on("dock/background") &&
		      module_run("dock/background", "off", 0, NULL) == 0 &&
		      !is_on("dock/background"));
		/* Stale MKD_RESTART_DIR must never fail restart_dock_finder
		 * or finder_tweaks with ENOENT. */
		CHECK(setenv("MKD_RESTART_DIR", "/nonexistent/mkd-all.dead",
		             1) == 0);
		CHECK(restart_dock_finder() == 0);
		if (!(child = fork_checked())) {
			silence_fd(STDOUT_FILENO);
			CHECK(mkd_main(2, (char *[]){ "mkd", "-h", NULL }) ==
			      0);
			_exit(getenv("MKD_RESTART_DIR") != NULL);
		}
		CHECK(wait_status(child) == 0);
		unsetenv("MKD_RESTART_DIR");
		/* is_on("icon-theme") must verify themed IconServices xattrs
		 * instead of trusting a stale marker alone. */
		set_mark("icon-theme", "on");
		CHECK(!is_on("icon-theme"));
		set_mark("icon-theme", "off");
		/* P1-3: filtered apply sets marker when themed icons exist,
		 * filtered restore recomputes from IconServices xattrs, and
		 * unfiltered restore recovers cleanly when marker is missing.
		 */
		{
			static const char is_tag[65] =
				"0123456789abcdef0123456789abcdef"
				"0123456789abcdef0123456789abcdef";
			char *extra = pathf("%s/11111111-2222-3333-4444-"
			                    "555555555555.isdata",
			                    istore);

			CHECK(!theme_active() && !is_on("icon-theme"));
			check_icon_step(trace, settings, "on", "Finder", 0, 0,
			                0, NULL, "foldericon-core\tapply\t");
			check_icon_step(trace, settings, "off", NULL, 0, 0, 0,
			                NULL, "foldericon-core\treset-themed");
			check_icon_step(trace, settings, "on", "folder", 1, 1,
			                1, "foldericon-core\tapply\t", NULL);
			check_icon_step(trace, settings, "off", "folder", 0, 0,
			                0, "foldericon-core\treset-delete\t",
			                NULL);
			/* Filtered restore keeps enabled flag when another
			 * themed entry remains in the IconServices store. */
			check_icon_step(trace, settings, "on", "folder", 1, 1,
			                1, "foldericon-core\tapply\t", NULL);
			test_write_text(extra, "icon");
			CHECK(setxattr(extra, "org.makde.icon-theme", is_tag,
			               64, 0, XATTR_NOFOLLOW) == 0);
			check_icon_step(trace, settings, "off", "folder", 1, 1,
			                1, "foldericon-core\treset-delete\t",
			                NULL);
			/* Recovery via unfiltered restore when config flag is
			 * off. */
			CHECK(mkd_config_set_icons_enabled(settings, 0) == 0 &&
			      theme_active() && !is_on("icon-theme") &&
			      mkd_write_text(trace, "") == 0 &&
			      !run_cli(0, "-ti", "0", NULL) &&
			      !theme_active() && !is_on("icon-theme"));
			TEST_EXPECT_TRACE(trace,
			                  "foldericon-core\treset-themed");
			free(extra);
		}
		/* Default config dir resolves to $HOME/.config/makde when
		 * MKD_CONFIG_DIR and XDG_CONFIG_HOME are unset. */
		{
			char *def_cfg = pathf("%s/home/.config/makde/"
			                      "config.json",
			                      tmp);
			unsetenv("MKD_FIXTURE_AGGREGATE");
			unsetenv("MKD_CONFIG_DIR");
			unsetenv("XDG_CONFIG_HOME");
			unlink(def_cfg);
			CHECK(run_cli(1, "-f", "preferences", "1", NULL) ==
			              0 &&
			      mkd_file_exists(def_cfg) &&
			      run_cli(1, "-f", "preferences", "0", NULL) == 0);
			CHECK(setenv("MKD_CONFIG_DIR", settings, 1) == 0);
			free(def_cfg);
		}
		/* First-run ensure_default_theme(): read-only / stop commands
		 * do not auto-install; starting a module installs default
		 * oxygen into MKD_DATA_DIR/assets via local vendor. */
		{
			const char *exp_tools[] = { "build/panel-export",
			                            "build/tasks-export",
			                            "build/buttons-export",
			                            "build/icon-export" };
			char *auto_data = pathf("%s/auto-data", tmp);
			char *auto_vendor = pathf("%s/auto-vendor", tmp);
			char *old_path = copy_string(getenv("PATH"));
			char *no_curl_path = pathf("%s/bin", tmp);

			CHECK(setenv("MKD_DATA_DIR", auto_data, 1) == 0);
			CHECK(setenv("PATH", no_curl_path, 1) == 0);
			CHECK(setenv("https_proxy", "http://127.0.0.1:1", 1) ==
			              0 &&
			      setenv("all_proxy", "http://127.0.0.1:1", 1) ==
			              0);
			/* Read-only and stop commands must NOT auto-install.
			 */
			CHECK(run_cli(1, "-h", NULL) == 0 &&
			      run_cli(1, "-t", "-l", NULL) == 0 &&
			      run_cli(1, "-t", "-s", NULL) == 0 &&
			      run_cli(1, "-b", "0", NULL) == 0 &&
			      !test_exists(auto_data));
			/* Starting without vendor/curl aborts cleanly. */
			CHECK(run_cli(1, "-b", "1", NULL) != 0 &&
			      !is_on("window-buttons") &&
			      !test_is_filef(auto_data,
			                     "assets/panel/pieces.tsv"));
			/* Partial asset dirs (only panel/pieces.tsv without
			 * the other 4 required entries) must not satisfy
			 * has_theme_assets() and must still trigger
			 * ensure_default_theme(). */
			test_write_textf(tmp, "build/assets/panel/pieces.tsv",
			                 "frame\tsouth\t0\n");
			test_write_textf(auto_data, "assets/panel/pieces.tsv",
			                 "frame\tsouth\t0\n");
			CHECK(!has_theme_assets() &&
			      run_cli(1, "-b", "1", NULL) != 0 &&
			      !is_on("window-buttons"));
			/* With local vendor + exporters, starting
			 * auto-installs default oxygen and activates the
			 * module even when partial assets existed. */
			test_symlink_tools(binary, tmp, exp_tools,
			                   LEN(exp_tools));
			test_write_textf(
				auto_vendor,
				"oxygen/lookandfeel/org.kde.oxygen/contents/"
				"defaults",
				"[plasmarc][Theme]\nname=oxygen\n"
				"[kdeglobals][General]\n"
				"ColorScheme=OxygenDark\n"
				"[kdeglobals][Icons]\nTheme=oxygen\n");
			test_write_textf(auto_vendor,
			                 "oxygen/desktoptheme/oxygen/widgets/"
			                 "panel-background.svg",
			                 "<svg/>");
			test_write_textf(
				auto_vendor,
				"oxygen/desktoptheme/oxygen/colors",
				"[Colors:Window]\nBackgroundNormal=41,46,51\n"
				"ForegroundNormal=230,231,232\n");
			test_write_textf(auto_vendor,
			                 "oxygen/color-schemes/Oxygen.colors",
			                 "[Colors:Window]\n"
			                 "BackgroundNormal=214,210,208\n");
			test_write_textf(
				auto_vendor,
				"oxygen/color-schemes/OxygenDark.colors",
				"[Colors:Window]\nBackgroundNormal=41,46,51\n"
				"ForegroundNormal=230,231,232\n");
			test_write_textf(auto_vendor,
			                 "oxygen-icons/index.theme",
			                 "[Icon Theme]\nName=Oxygen\n");
			test_write_textf(
				auto_vendor,
				"libplasma/src/desktoptheme/breeze/widgets/"
				"panel-background.svg",
				"<svg/>");
			test_write_textf(
				auto_vendor,
				"libplasma/src/desktoptheme/breeze/plasmarc",
				"[BlurBehindEffect]\nenabled=true\n");
			CHECK(setenv("MKD_VENDOR_DIR", auto_vendor, 1) == 0);
			CHECK(run_cli(1, "-b", "1", NULL) == 0 &&
			      is_on("window-buttons") && has_theme_assets() &&
			      test_is_filef(auto_data,
			                    "assets/panel/pieces.tsv") &&
			      test_is_filef(auto_data,
			                    "assets/tasks/pieces.tsv") &&
			      test_is_filef(auto_data,
			                    "assets/buttons/"
			                    "close_active@2x.png") &&
			      test_is_filef(auto_data, "assets/tray/colors") &&
			      test_is_filef(auto_data,
			                    "assets/icons/places/folder/"
			                    "256.png") &&
			      test_is_filef(settings, "themes/oxygen.json"));
			CHECK(run_cli(1, "-b", "0", NULL) == 0 &&
			      !is_on("window-buttons"));
			path = pathf("%s/build/assets", tmp);
			mkd_remove_tree(path, 0);
			free(path);
			CHECK(setenv("PATH", old_path, 1) == 0);
			unsetenv("https_proxy");
			unsetenv("all_proxy");
			unsetenv("MKD_VENDOR_DIR");
			path = pathf("%s/data", tmp);
			CHECK(setenv("MKD_DATA_DIR", path, 1) == 0);
			free(path);
			free(old_path);
			free(no_curl_path);
			free(auto_data);
			free(auto_vendor);
		}
		/* Empty settings / PC must reject panel writes instead of
		 * touching /panel.json. */
		{
			char *old_home = copy_string(getenv("HOME")), *err_out;
			int ep[2];

			unsetenv("MKD_CONFIG_DIR");
			unsetenv("XDG_CONFIG_HOME");
			unsetenv("HOME");
			CHECK(pipe(ep) == 0);
			if (!(child = fork_checked())) {
				close(ep[0]);
				silence_fd(STDOUT_FILENO);
				dup2(ep[1], STDERR_FILENO);
				close(ep[1]);
				_exit(mkd_main(4, (char *[]){ "mkd", "-p",
				                               "size", "48",
				                               NULL }));
			}
			close(ep[1]);
			err_out = read_descriptor(ep[0], 1);
			close(ep[0]);
			CHECK(wait_status(child) != 0 && err_out &&
			      strstr(err_out, "cannot locate configuration "
			                      "directory") != NULL);
			free(err_out);
			CHECK(setenv("HOME", old_home, 1) == 0 &&
			      setenv("MKD_CONFIG_DIR", settings, 1) == 0);
			free(old_home);
		}
		/* Regression: mkd 0 -> mkd 1 lifecycle with saved panel
		 * profile, stale/empty/relative/custom MKD_MENU_CONFIG, and
		 * host.log error surfacing. */
		{
			char *prof = pathf("%s/config.json", settings);
			char *cfg_log = pathf("%s/cfg.log", tmp);
			char *custom = pathf("%s/custom-panel.json", tmp);
			char *rel_dir = pathf("%s/rel-cwd", tmp);
			char *rel_file = pathf("%s/local-panel.json", rel_dir);
			char *want_host = pathf("host\t%s\n", panel_config);
			char *want_ss =
				pathf("panel-items:server-settings\t%s\n",
				      panel_config);
			char *want_root = pathf("%s/config/panel.json", root);
			char *resolved, *log_txt, *err_out, cwd[PATH_MAX],
				rel_real[PATH_MAX], real_items[PATH_MAX], *sl;
			int ep[2];

			test_write_text(
				prof,
				"{\"panel\":{\"enabled\":true,\"thickness\":"
				"48},"
				"\"finder\":{\"preferences\":{\"enabled\":"
				"true},"
				"\"folderPreviews\":{\"enabled\":true}},"
				"\"windowButtons\":{\"enabled\":true}}\n");
			test_write_textf(tmp, "config/panel.json",
			                 "{\"thickness\":36}\n");
			test_write_text(custom, "{\"thickness\":52}\n");
			mkdir_p(rel_dir);
			test_write_text(rel_file, "{\"thickness\":44}\n");
			CHECK(realpath(rel_file, rel_real) != NULL);

			/* Direct bar_config_path resolution checks. */
			unsetenv("MKD_MENU_CONFIG");
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, panel_config));
			free(resolved);

			CHECK(setenv("MKD_MENU_CONFIG", "", 1) == 0);
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, panel_config));
			free(resolved);

			CHECK(setenv("MKD_MENU_CONFIG",
			             "/Users/stale/Library/Application "
			             "Support/makde/panel.json",
			             1) == 0);
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, panel_config));
			free(resolved);

			CHECK(setenv("MKD_MENU_CONFIG",
			             "/Users/stale/Library/Caches/makde/"
			             "runtime-deadbeef01234567/config/"
			             "panel.json",
			             1) == 0);
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, panel_config));
			free(resolved);

			CHECK(setenv("MKD_MENU_CONFIG", custom, 1) == 0);
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, custom));
			free(resolved);

			CHECK(getcwd(cwd, sizeof(cwd)) != NULL &&
			      chdir(rel_dir) == 0 &&
			      setenv("MKD_MENU_CONFIG", "local-panel.json",
			             1) == 0);
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, rel_real));
			free(resolved);
			CHECK(setenv("MKD_MENU_CONFIG", "config/panel.json",
			             1) == 0);
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, "config/panel.json"));
			free(resolved);
			CHECK(chdir(cwd) == 0);

			/* Directory at PC falls back to
			 * root/config/panel.json.
			 */
			unsetenv("MKD_MENU_CONFIG");
			CHECK(unlink(panel_config) == 0);
			mkdir_p(panel_config);
			resolved = bar_config_path(1, "panel.json");
			CHECK(!strcmp(resolved, want_root));
			free(resolved);
			mkd_remove_tree(panel_config, 0);
			test_write_text(
				panel_config,
				"{\"modules\":[\"panel\",\"finder/"
				"preferences\",\"finder/folder-previews\","
				"\"window-buttons\"],"
				"\"panel\":{\"thickness\":48}}\n");

			/* Full mkd 1 -> mkd 0 cycles under stale and custom
			 * MKD_MENU_CONFIG (direct bar_config_path cases above
			 * cover empty, legacy, runtime-bundle, relative, dir).
			 */
			CHECK(setenv("MKD_FIXTURE_CFG_LOG", cfg_log, 1) == 0);
			CHECK(setenv("MKD_MENU_CONFIG",
			             "/Users/stale/Library/Caches/makde/"
			             "runtime-c61f255c8ace2ed6/config/"
			             "panel.json",
			             1) == 0 &&
			      mkd_write_text(cfg_log, "") == 0 &&
			      run_cli(1, "1", NULL) == 0 && is_on("panel") &&
			      is_on("finder/preferences") &&
			      is_on("finder/folder-previews") &&
			      is_on("window-buttons"));
			log_txt = read_text(cfg_log);
			CHECK(log_txt && strstr(log_txt, want_host) &&
			      strstr(log_txt, want_ss));
			free(log_txt);
			CHECK(run_cli(1, "0", NULL) == 0 && !is_on("panel") &&
			      is_on("finder/preferences") &&
			      !is_on("finder/folder-previews") &&
			      !is_on("window-buttons"));
			/* Disabling finder.preferences in config.json reverts
			 * them on mkd 1 or mkd 0; re-enabling restores them.
			 */
			test_write_text(
				panel_config,
				"{\"panel\":{\"enabled\":true,\"thickness\":"
				"48},"
				"\"finder\":{\"preferences\":{\"enabled\":"
				"false},"
				"\"folderPreviews\":{\"enabled\":true}},"
				"\"windowButtons\":{\"enabled\":true}}\n");
			CHECK(run_cli(1, "0", NULL) == 0 &&
			      !is_on("finder/preferences"));
			test_write_text(
				panel_config,
				"{\"panel\":{\"enabled\":true,\"thickness\":"
				"48},"
				"\"finder\":{\"preferences\":{\"enabled\":"
				"true},"
				"\"folderPreviews\":{\"enabled\":true}},"
				"\"windowButtons\":{\"enabled\":true}}\n");
			CHECK(run_cli(1, "1", NULL) == 0 &&
			      is_on("finder/preferences"));
			test_write_text(
				panel_config,
				"{\"panel\":{\"enabled\":true,\"thickness\":"
				"48},"
				"\"finder\":{\"preferences\":{\"enabled\":"
				"false},"
				"\"folderPreviews\":{\"enabled\":true}},"
				"\"windowButtons\":{\"enabled\":true}}\n");
			CHECK(run_cli(1, "1", NULL) == 0 &&
			      !is_on("finder/preferences") && is_on("panel") &&
			      is_on("finder/folder-previews"));
			CHECK(run_cli(1, "0", NULL) == 0 && !is_on("panel") &&
			      !is_on("finder/preferences") &&
			      !is_on("finder/folder-previews") &&
			      !is_on("window-buttons"));
			test_write_text(
				panel_config,
				"{\"modules\":[\"panel\",\"finder/"
				"preferences\",\"finder/folder-previews\","
				"\"window-buttons\"],"
				"\"panel\":{\"thickness\":48}}\n");

			{
				char *want_custom_host =
					pathf("host\t%s\n", custom);
				char *want_custom_ss = pathf(
					"panel-items:server-settings\t%s\n",
					custom);
				CHECK(setenv("MKD_MENU_CONFIG", custom, 1) ==
				              0 &&
				      mkd_write_text(cfg_log, "") == 0 &&
				      run_cli(1, "1", NULL) == 0 &&
				      is_on("panel"));
				log_txt = read_text(cfg_log);
				CHECK(log_txt &&
				      strstr(log_txt, want_custom_host) &&
				      strstr(log_txt, want_custom_ss));
				free(log_txt);
				free(want_custom_host);
				free(want_custom_ss);
				CHECK(run_cli(1, "0", NULL) == 0 &&
				      !is_on("panel"));
			}
			unsetenv("MKD_MENU_CONFIG");
			unsetenv("MKD_FIXTURE_CFG_LOG");

			/* Surface host.log first line on panel host startup
			 * failure. */
			CHECK(pipe(ep) == 0);
			CHECK(setenv("MKD_FIXTURE_FAIL", "host-start", 1) ==
			              0 &&
			      setenv("MKD_FIXTURE_HOST_LOG",
			             "/bad/cfg.json is missing or invalid\n",
			             1) == 0);
			if (!(child = fork_checked())) {
				close(ep[0]);
				silence_fd(STDOUT_FILENO);
				dup2(ep[1], STDERR_FILENO);
				close(ep[1]);
				_exit(panel_bc("on"));
			}
			close(ep[1]);
			err_out = read_descriptor(ep[0], 1);
			close(ep[0]);
			CHECK(wait_status(child) != 0 && err_out &&
			      strstr(err_out,
			             "ERROR: panel host: /bad/cfg.json is "
			             "missing or invalid") != NULL);
			free(err_out);
			unsetenv("MKD_FIXTURE_HOST_LOG");
			unsetenv("MKD_FIXTURE_FAIL");
			(void)real_items;
			(void)sl;

			unlink(prof);
			unlink(panel_config);
			unlink(cfg_log);
			unlink(custom);
			mkd_remove_tree(rel_dir, 0);
			free(prof);
			free(cfg_log);
			free(custom);
			free(rel_dir);
			free(rel_file);
			free(want_host);
			free(want_ss);
			free(want_root);
		}
	}
	unsetenv("MKD_FIXTURE_TRACE");
	unsetenv("MKD_ICON_STORE");
	mkd_remove_tree(tmp, 0);
	free(istore);
	free(backup);
	free(trace);
	puts("PASS: panel cycles, runtime arguments and Finder restoration");
	return 0;
}
