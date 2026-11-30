/* Unit tests for src/status-owners.c. */
#define main status_owners_main
#include "../src/status-owners.c"
#undef main

#include "helpers.h"

static int
mock_path_fn(pid_t pid, char *buf, size_t cap)
{
	if (pid == 101)
		snprintf(buf, cap, "/usr/libexec/ControlCenter");
	else if (pid == 102)
		snprintf(
			buf, cap,
			"/System/Library/PrivateFrameworks/SkyLight.framework/"
			"WindowServer");
	else if (pid == 103)
		snprintf(buf, cap,
		         "/opt/homebrew/libexec/mak4/build/panel-items");
	else if (pid == 104)
		snprintf(buf, cap,
		         "/Applications/Foo.app/Contents/PlugIns/Ext.appex/"
		         "Contents/MacOS/Ext");
	else if (pid == 105)
		snprintf(buf, cap,
		         "/Applications/Mail.app/Contents/MacOS/Mail");
	else
		return 0;
	return 1;
}

static int
run_cli_captured(int argc, char **argv, char **out, char **err)
{
	int p_out[2] = { -1, -1 }, p_err[2] = { -1, -1 };
	pid_t pid;

	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		int rc;

		close(p_out[0]);
		close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0);
		CHECK(dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]);
		close(p_err[1]);
		rc = status_owners_main(argc, argv);
		fflush(NULL);
		_exit(rc);
	}
	close(p_out[1]);
	close(p_err[1]);
	*out = read_descriptor(p_out[0], 1);
	*err = read_descriptor(p_err[0], 1);
	close(p_out[0]);
	close(p_err[0]);
	return test_wait_pid(pid);
}

static void
test_parse_and_exclude(const char *tmp)
{
	static const char *text = "1024\n"
				  "77\n"
				  "24 Dock pid=55\n"
				  "30 Window Server\n"
				  "9\n"
				  "1024\n"
				  "0\n"
				  "-1\n"
				  "  42  \n";
	pid_t *pids = NULL;
	size_t n = 0;
	char *owners_file, *tool;

	owners_parse(text, 0, &pids, &n);
	CHECK(n == 4 && pids[0] == 9 && pids[1] == 42 && pids[2] == 77 &&
	      pids[3] == 1024);
	free(pids);

	CHECK(owners_excluded(NULL));
	CHECK(owners_excluded(""));
	CHECK(owners_excluded("/System/Library/PrivateFrameworks/"
	                      "SkyLight.framework/WindowServer"));
	CHECK(owners_excluded("/opt/homebrew/libexec/mak4/build/panel-items"));
	CHECK(owners_excluded("/Applications/Foo.app/Contents/PlugIns/"
	                      "Bar.appex/Contents/MacOS/Bar"));
	CHECK(!owners_excluded("/usr/libexec/ControlCenter"));
	CHECK(!owners_excluded("/Applications/Mail.app/Contents/MacOS/Mail"));

	owners_file = pathf("%s/owners.txt", tmp);
	test_write_text(owners_file, "105\n104\n103\n102\n101\n106\n101\n");
	CHECK(setenv("MAK4_STATUS_OWNERS_FILE", owners_file, 1) == 0);
	CHECK(owners_list_with("/nonexistent/tool", mock_path_fn, &pids, &n) ==
	      0);
	CHECK(n == 2 && pids[0] == 101 && pids[1] == 105);
	free(pids);
	unsetenv("MAK4_STATUS_OWNERS_FILE");
	free(owners_file);

	tool = pathf("%s/mock-top-windows", tmp);
	test_write_exec(tool, "#!/bin/sh\n"
	                      "[ \"$1\" = '--status-owners' ] || exit 2\n"
	                      "printf '105\\n102\\n101\\n103\\n104\\n'\n");
	CHECK(owners_list_with(tool, mock_path_fn, &pids, &n) == 0);
	CHECK(n == 2 && pids[0] == 101 && pids[1] == 105);
	free(pids);
	free(tool);
}

static void
test_recorded_run_and_batch(const char *tmp)
{
	char *rec, *log, *body, *text;
	pid_t self = getpid();
	pid_t *live = NULL, *passed = NULL, *failed = NULL;
	size_t n = 0, np = 0, nf = 0;

	rec = pathf("%s/rec.pids", tmp);
	log = pathf("%s/rec.log", tmp);
	body = pathf("%d\n999999\nnot a pid\n%d\n  %d  \n", (int)self,
	             (int)self, (int)self);
	test_write_text(rec, body);
	free(body);

	owners_recorded(rec, &live, &n);
	CHECK(n == 1 && live[0] == self);
	free(live);
	unlink(rec);

	owners_recorded(rec, &live, &n);
	CHECK(n == 0);
	free(live);

	{
		char *cmd[4] = { "/bin/sh", "-c",
		                 "[ \"$3\" != 2 ] && echo \"$1 $2 $3\"",
		                 "owner" };
		pid_t input[3] = { 1, 2, 3 };

		CHECK(owners_run(4, cmd, "on", input, 3, log, &passed, &np,
		                 &failed, &nf) == 1);
		CHECK(np == 2 && passed[0] == 1 && passed[1] == 3);
		CHECK(nf == 1 && failed[0] == 2);
		CHECK(owners_append(rec, passed, np) == 0);
		free(passed);
		free(failed);
	}
	{
		char *bad_cmd[1] = { "/nonexistent/mak4-status" };
		pid_t input[1] = { 4 };

		CHECK(owners_run(1, bad_cmd, "off", input, 1, log, &passed,
		                 &np, &failed, &nf) == 1);
		CHECK(np == 0 && nf == 1 && failed[0] == 4);
		free(passed);
		free(failed);
	}

	text = test_read_alloc(log, NULL);
	CHECK(strstr(text, "on --pid 1\n") != NULL);
	CHECK(strstr(text, "on --pid 3\n") != NULL);
	CHECK(strstr(text, "--pid 2") == NULL);
	free(text);

	text = test_read_alloc(rec, NULL);
	CHECK(!strcmp(text, "1\n3\n"));
	free(text);
	unlink(rec);
	unlink(log);

	{
		char *fcmd[1] = { "/bin/false" };
		char *ecmd[4] = { "/bin/sh", "-c", "echo \"$@\"", "owner" };
		pid_t b1[3] = { 1, 2, 3 };
		pid_t b2[2] = { 4, 5 };

		CHECK(owners_batch(1, fcmd, "on", NULL, 0, rec, log) == 1);
		CHECK(owners_batch(4, ecmd, "on", b1, 3, rec, log) == 1);
		text = test_read_alloc(log, NULL);
		CHECK(!strcmp(text, "on --pids 1 2 3\n"));
		free(text);

		CHECK(owners_batch(1, fcmd, "on", b2, 2, rec, log) == 0);
		text = test_read_alloc(rec, NULL);
		CHECK(!strcmp(text, "1\n2\n3\n4\n5\n"));
		free(text);
	}
	free(rec);
	free(log);
}

static void
test_cli(const char *tmp)
{
	char *tool, *rec, *log, *cmd_sh, *body, *out, *err, *self_str;
	pid_t self = getpid();

	tool = pathf("%s/cli-tool", tmp);
	rec = pathf("%s/cli.pids", tmp);
	log = pathf("%s/cli.log", tmp);
	cmd_sh = pathf("%s/cli-runner", tmp);
	self_str = pathf("%d", (int)self);

	body = pathf("#!/bin/sh\necho '%d'\necho 999999\n", (int)self);
	test_write_exec(tool, body);
	free(body);

	test_write_exec(cmd_sh, "#!/bin/sh\necho \"$*\"\nexit 0\n");

	/* Empty status reports error */
	{
		char *a[5] = { "mak4-status-owners", "status", rec, log,
		               cmd_sh };

		CHECK(run_cli_captured(5, a, &out, &err) == 1);
		CHECK(strstr(out, "ERROR: no active status owners.\n") !=
		      NULL);
		free(out);
		free(err);
	}

	/* List TOOL */
	{
		char *a[2] = { "mak4-status-owners", tool };
		char *want = pathf("%d\n", (int)self);

		CHECK(run_cli_captured(2, a, &out, &err) == 0);
		CHECK(!strcmp(out, want) && !*err);
		free(want);
		free(out);
		free(err);
	}

	/* Apply */
	{
		char *a[6] = {
			"mak4-status-owners", "apply", tool, rec, log, cmd_sh
		};
		char *want = pathf("on --pids %s\n", self_str);

		CHECK(run_cli_captured(6, a, &out, &err) == 0);
		CHECK(!*out && !*err);
		free(out);
		free(err);

		body = test_read_alloc(log, NULL);
		CHECK(!strcmp(body, want));
		free(body);
		free(want);
	}

	/* Status */
	{
		char *a[5] = { "mak4-status-owners", "status", rec, log,
		               cmd_sh };
		char *want = pathf("status --pid %s\n", self_str);

		CHECK(run_cli_captured(5, a, &out, &err) == 0);
		CHECK(!*out && !*err);
		free(out);
		free(err);

		body = test_read_alloc(log, NULL);
		CHECK(strstr(body, want) != NULL);
		free(body);
		free(want);
	}

	/* Restore */
	{
		char *a[5] = { "mak4-status-owners", "restore", rec, log,
		               cmd_sh };
		char *want = pathf("off --pid %s\n", self_str);

		CHECK(run_cli_captured(5, a, &out, &err) == 0);
		CHECK(!*out && !*err);
		free(out);
		free(err);

		body = test_read_alloc(log, NULL);
		CHECK(strstr(body, want) != NULL);
		free(body);
		free(want);
	}

	/* Failing apply emits batch error on stderr */
	{
		char *a[6] = { "mak4-status-owners", "apply", tool, rec, log,
		               "/bin/false" };

		CHECK(run_cli_captured(6, a, &out, &err) == 1);
		CHECK(!*out);
		CHECK(strstr(err, "ERROR: status owner batch failed") != NULL);
		free(out);
		free(err);
	}

	free(tool);
	free(rec);
	free(log);
	free(cmd_sh);
	free(self_str);
}

int
main(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mak4-owners-test");
	test_parse_and_exclude(tmp);
	test_recorded_run_and_batch(tmp);
	test_cli(tmp);
	test_rmtree(tmp);
	puts("PASS: status-owners parsing, exclusion, batching, parallel "
	     "runs and CLI");
	return 0;
}
