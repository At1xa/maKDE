#define _DARWIN_C_SOURCE

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

int mkd_capture(char *const argv[], int merge_err, int null_err, char **out);

char *argv0 = "report-test";
static unsigned launches;

static int
counted_capture(char *const argv[], int merge_err, int null_err, char **out)
{
	launches++;
	return mkd_capture(argv, merge_err, null_err, out);
}

#define mkd_capture counted_capture
#include "../src/report.c"
#undef mkd_capture

#include "helpers.h"

static int
capture_row(const char *dir, int argc, char *const argv[], char **out)
{
	int p[2];
	pid_t pid;

	CHECK(pipe(p) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		struct mkd_report rep;
		int rc;

		close(p[0]);
		CHECK(dup2(p[1], STDOUT_FILENO) >= 0);
		close(p[1]);
		mkd_report_init(&rep);
		rep.colour = 0;
		rc = mkd_report_row(&rep, dir, argc, argv);
		fflush(NULL);
		_exit(rc);
	}
	close(p[1]);
	*out = read_descriptor(p[0], 1);
	close(p[0]);
	return test_wait_pid(pid);
}

static int
run_single(const char *tmp, const char *body, int rc_val, char **out)
{
	char *dir = pathf("%s/rows", tmp), *rc_s = pathf("%d\n", rc_val);
	int rc;

	mkd_remove_tree(dir, 0);
	mkdir_p(dir);
	test_write_textf(dir, "job", body);
	test_write_textf(dir, "job.rc", rc_s);
	rc = capture_row(dir, 2, (char *[]){ "job", "job" }, out);
	free(rc_s);
	free(dir);
	return rc;
}

static int
run_dock(const char *tmp, const char *b1, int r1, const char *b2, int r2,
         const char *b3, int r3, char **out)
{
	char *dir = pathf("%s/rows", tmp);
	char s1[16], s2[16], s3[16];
	int rc;

	mkd_remove_tree(dir, 0);
	mkdir_p(dir);
	snprintf(s1, sizeof(s1), "%d\n", r1);
	snprintf(s2, sizeof(s2), "%d\n", r2);
	snprintf(s3, sizeof(s3), "%d\n", r3);
	test_write_textf(dir, "dock-background", b1);
	test_write_textf(dir, "dock-background.rc", s1);
	test_write_textf(dir, "dock-finder-icon", b2);
	test_write_textf(dir, "dock-finder-icon.rc", s2);
	test_write_textf(dir, "dock-trash-icon", b3);
	test_write_textf(dir, "dock-trash-icon.rc", s3);
	rc = capture_row(dir, 11,
	                 (char *[]){ "Dock", "-", "--", "Background",
	                             "dock-background", "--", "Finder icon",
	                             "dock-finder-icon", "--", "Trash icon",
	                             "dock-trash-icon" },
	                 out);
	free(dir);
	return rc;
}

static void
test_classification(void)
{
	char tmp[PATH_MAX], *dir, *out, *missing;

	test_mkdtemp(tmp, sizeof(tmp), "mkd-report");
	CHECK(run_single(tmp, "PASS: ready\n", 0, &out) == 0 &&
	      strstr(out, "\n[  OK  ] job "));
	free(out);
	CHECK(run_single(tmp, "HALT: stopped\n", 0, &out) == 0 &&
	      strstr(out, "\n[ HALT ] job "));
	free(out);
	CHECK(run_single(tmp, "OFF: legacy stopped\n", 0, &out) == 0 &&
	      strstr(out, "\n[ HALT ] job "));
	free(out);
	CHECK(run_single(tmp, "NATV: untouched native\n", 0, &out) == 0 &&
	      strstr(out, "\n[ NATV ] job "));
	free(out);
	CHECK(run_single(tmp, "PASS: subtool ready\nNATV: untouched native\n",
	                 0, &out) == 0 &&
	      strstr(out, "\n[ NATV ] job "));
	free(out);
	CHECK(run_single(tmp,
	                 "PASS: subtool ready\nHALT: halted after subtool\n",
	                 0, &out) == 0 &&
	      strstr(out, "\n[ HALT ] job "));
	free(out);
	CHECK(run_single(tmp, "PASS: subtool ready\nOFF: legacy halted\n", 0,
	                 &out) == 0 &&
	      strstr(out, "\n[ HALT ] job "));
	free(out);
	CHECK(run_single(tmp, "PASS: partial\nERROR: it broke\n", 1, &out) ==
	              1 &&
	      strstr(out, "\n         it broke\n"));
	free(out);
	CHECK(run_single(tmp, "PASS: ready\nERROR: harmless\n", 0, &out) ==
	              0 &&
	      strstr(out, "\n[  OK  ] job ") &&
	      !strstr(out, "\n[ FAIL ] job "));
	free(out);
	CHECK(run_single(tmp, "", 0, &out) == 1);
	free(out);
	CHECK(run_single(tmp, "PASS: ready\n", 1, &out) == 1);
	free(out);
	CHECK(run_single(tmp, "PASS: ready\n", 2, &out) == 1 &&
	      strstr(out, "\n[ FAIL ] job "));
	free(out);
	CHECK(run_single(tmp, "NATV: native\n", 1, &out) == 1);
	free(out);
	CHECK(run_single(tmp, "HALT: halted\n", 1, &out) == 1);
	free(out);
	CHECK(run_single(tmp, "NATV: native\nERROR: broke\n", 1, &out) == 1);
	free(out);

	dir = pathf("%s/rows", tmp);
	mkd_remove_tree(dir, 0);
	mkdir_p(dir);
	test_write_textf(dir, "menu-bar", "PASS: native menu bar retired\n");
	test_write_textf(dir, "menu-bar.rc", "0\n");
	CHECK(capture_row(dir, 2, (char *[]){ "Menu bar", "menu-bar" },
	                  &out) == 0 &&
	      strstr(out, "\n[  OK  ] Menu bar "));
	free(out);
	test_write_textf(dir, "menu-bar", "HALT: menu bar halted\n");
	CHECK(capture_row(dir, 2, (char *[]){ "Menu bar", "menu-bar" },
	                  &out) == 0 &&
	      strstr(out, "\n[ HALT ] Menu bar "));
	free(out);
	test_write_textf(dir, "menu-bar", "NATV: menu bar native\n");
	CHECK(capture_row(dir, 2, (char *[]){ "Menu bar", "menu-bar" },
	                  &out) == 0 &&
	      strstr(out, "\n[ NATV ] Menu bar "));
	free(out);
	test_write_textf(dir, "menu-bar", "ERROR: menu bar failed\n");
	test_write_textf(dir, "menu-bar.rc", "1\n");
	CHECK(capture_row(dir, 2, (char *[]){ "Menu bar", "menu-bar" },
	                  &out) == 1 &&
	      strstr(out, "\n[ FAIL ] Menu bar "));
	free(out);

	missing = pathf("%s/no-such-mkd-root", tmp);
	CHECK(capture_row(dir, 5,
	                  (char *[]){ "Admin helper", "-", "exe", missing,
	                              "mkd-root" },
	                  &out) == 0 &&
	      strstr(out, "\n[ HALT ] Admin helper "));
	free(out);
	free(missing);
	CHECK(capture_row(dir, 2, (char *[]){ "Admin helper", "-" }, &out) ==
	              0 &&
	      strstr(out, "\n[ HALT ] Admin helper "));
	free(out);

	CHECK(run_dock(tmp, "NATV: native\n", 0, "NATV: native\n", 0,
	               "NATV: native\n", 0, &out) == 0 &&
	      strstr(out, "\n[ NATV ] Dock ") &&
	      strstr(out, "\n[ NATV ] ├ Background ") &&
	      strstr(out, "\n[ NATV ] └ Trash icon "));
	free(out);
	CHECK(run_dock(tmp, "NATV: native\n", 0, "HALT: halted\n", 0,
	               "NATV: native\n", 0, &out) == 0 &&
	      strstr(out, "\n[ HALT ] Dock "));
	free(out);
	CHECK(run_dock(tmp, "HALT: halted\n", 0, "HALT: halted\n", 0,
	               "HALT: halted\n", 0, &out) == 0 &&
	      strstr(out, "\n[ HALT ] Dock "));
	free(out);
	CHECK(run_dock(tmp, "NATV: native\n", 0, "HALT: halted\n", 0,
	               "PASS: active\n", 0, &out) == 0 &&
	      strstr(out, "\n[  OK  ] Dock "));
	free(out);
	CHECK(run_dock(tmp, "PASS: active\n", 0, "HALT: halted\n", 0,
	               "NATV: native\n", 0, &out) == 0 &&
	      strstr(out, "\n[  OK  ] Dock "));
	free(out);
	CHECK(run_dock(tmp, "NATV: native\n", 0, "ERROR: dock broke\n", 1,
	               "PASS: active\n", 0, &out) == 1 &&
	      strstr(out, "\n[ FAIL ] Dock "));
	free(out);
	CHECK(run_dock(tmp, "PASS: active\n", 0, "HALT: halted\n", 0,
	               "NATV: native\n", 1, &out) == 1 &&
	      strstr(out, "\n[ FAIL ] Dock "));
	free(out);

	mkd_remove_tree(dir, 0);
	mkdir_p(dir);
	test_write_textf(dir, "panel", "NATV: panel native\n");
	test_write_textf(dir, "panel.rc", "0\n");
	test_write_textf(dir, "panel-global-menu", "PASS: menu active\n");
	test_write_textf(dir, "panel-global-menu.rc", "0\n");
	test_write_textf(dir, "panel-system-tray", "HALT: tray halted\n");
	test_write_textf(dir, "panel-system-tray.rc", "0\n");
	CHECK(capture_row(dir, 8,
	                  (char *[]){ "Panel", "panel", "--", "Global Menu",
	                              "panel-global-menu", "--", "System Tray",
	                              "panel-system-tray" },
	                  &out) == 0 &&
	      strstr(out, "\n[ NATV ] Panel "));
	free(out);
	test_write_textf(dir, "panel", "PASS: panel active\n");
	test_write_textf(dir, "panel-global-menu", "ERROR: menu failed\n");
	test_write_textf(dir, "panel-global-menu.rc", "1\n");
	CHECK(capture_row(dir, 8,
	                  (char *[]){ "Panel", "panel", "--", "Global Menu",
	                              "panel-global-menu", "--", "System Tray",
	                              "panel-system-tray" },
	                  &out) == 1 &&
	      strstr(out, "\n[ FAIL ] Panel "));
	free(out);
	free(dir);
	mkd_remove_tree(tmp, 1);
}

int
main(void)
{
	uint64_t bytes;
	struct proc_taskinfo info;
	pid_t child;
	int i, status, readable;
	char text[32];
	struct kinfo_proc *snapshot;
	size_t count, index;
	int found = 0;
	char name[2 * MAXCOMLEN + 1];

	snapshot = mkd_processes(&count);
	for (index = 0; index < count; index++)
		found |= snapshot[index].kp_proc.p_pid == getpid();
	free(snapshot);
	CHECK(found);
	CHECK(proc_name(getpid(), name, sizeof(name)) > 0);
	CHECK(mkd_process_named(name) > 0);
	CHECK(mkd_process_named(name) <= getpid());
	CHECK(mkd_user_process_named(name) > 0);
	CHECK(mkd_user_process_named(name) <= getpid());
	CHECK(!mkd_user_process_named("mkd-no-such-process"));

	CHECK(rss(getpid()) > 0);
	CHECK(launches == 0);
	readable = proc_pidinfo(1, PROC_PIDTASKINFO, 0, &info, sizeof(info)) ==
	           sizeof(info);
	CHECK(rss(1) > 0);
	CHECK(launches == (readable ? 0U : 1U));
	launches = 0;
	CHECK(rss(2147483647) == 0);
	CHECK(launches == 0);
	CHECK(setenv("PATH", "/nonexistent", 1) == 0);
	for (i = 0; i < 2; i++) {
		bytes = psrss(getpid());
		CHECK(bytes > 0 && bytes % 1024 == 0);
	}
	CHECK(psrss(2147483647) == 0);
	CHECK(waitpid(-1, &status, WNOHANG) < 0 && errno == ECHILD);
	megabytes(0, text, sizeof(text));
	CHECK(!strcmp(text, "-"));
	child = fork();
	CHECK(child >= 0);
	if (!child) {
		close(STDOUT_FILENO);
		_exit(psrss(getpid()) ? 0 : 1);
	}
	CHECK(waitpid(child, &status, 0) == child);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	launches = 0;
	CHECK(rss(child) == 0);
	CHECK(launches == 0);

	test_classification();
	{
		char rtmp[PATH_MAX], *out;
		int p[2];

		test_mkdtemp(rtmp, sizeof(rtmp), "mkd-report-err");
		test_write_textf(rtmp, "job",
		                 "5 apps checked, 0 unavailable.\nERROR: "
		                 "actual restoration failure\n");
		test_write_textf(rtmp, "job.rc", "1\n");
		CHECK(pipe(p) == 0);
		CHECK((child = fork()) >= 0);
		if (!child) {
			struct mkd_report rep;
			int r;
			close(p[0]);
			dup2(p[1], STDOUT_FILENO);
			close(p[1]);
			mkd_report_init(&rep);
			rep.colour = 0;
			r = mkd_report_row(&rep, rtmp, 2,
			                   (char *[]){ "Panel", "job" });
			fflush(NULL);
			_exit(r);
		}
		close(p[1]);
		out = read_descriptor(p[0], 1);
		close(p[0]);
		CHECK(test_wait_pid(child) == 1 &&
		      strstr(out, "actual restoration failure") &&
		      !strstr(out, "0 unavailable"));
		free(out);
		test_rmtree(rtmp);
	}
	puts("PASS: RSS fallback, KiB conversion, HALT/NATV/PASS/FAIL "
	     "classification and multi-part rollups");
	return 0;
}
