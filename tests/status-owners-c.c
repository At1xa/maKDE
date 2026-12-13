/* Unit tests for src/status-owners.c. */
#include "../src/status-owners.c"

#include "helpers.h"

char *argv0 = "status-owners-test";

static int
mock_path_fn(pid_t pid, char *buf, size_t cap)
{
	if (pid == 101)
		snprintf(buf, cap, "/usr/libexec/ControlCenter");
	else if (pid == 102)
		snprintf(buf, cap,
		         "/System/Library/PrivateFrameworks/"
		         "SkyLight.framework/WindowServer");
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
capture_fn(int (*fn)(void *), void *arg, char **out, char **err)
{
	int p_out[2] = { -1, -1 }, p_err[2] = { -1, -1 };
	pid_t pid;

	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		int rc;

		close(p_out[0]), close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0);
		CHECK(dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]), close(p_err[1]);
		rc = fn(arg);
		fflush(NULL);
		_exit(rc);
	}
	close(p_out[1]), close(p_err[1]);
	*out = read_descriptor(p_out[0], 1);
	*err = read_descriptor(p_err[0], 1);
	close(p_out[0]), close(p_err[0]);
	return test_wait_pid(pid);
}

struct api_call {
	const char *verb, *tool, *cached, *rec, *log;
	char *cmd;
};

static int
run_api_call(void *arg)
{
	struct api_call *c = arg;
	char *argv[1] = { c->cmd };

	if (!strcmp(c->verb, "apply"))
		return mak4_status_owners_apply(c->tool, c->cached, c->rec,
		                                c->log, 1, argv);
	if (!strcmp(c->verb, "restore"))
		return mak4_status_owners_restore(c->rec, c->log, 1, argv);
	return mak4_status_owners_status(c->rec, c->log, 1, argv);
}

static void
test_parse_and_exclude(const char *tmp)
{
	static const char *text = "1024\n77\n24 Dock pid=55\n"
				  "30 Window Server\n9\n1024\n0\n-1\n  42  \n";
	pid_t *pids = NULL;
	size_t n;
	char *owners_file, *tool, *rec, *log, *echo_cmd, *body;
	char *av[1];

	n = owners_parse(text, 0, &pids);
	CHECK(n == 4 && pids[0] == 9 && pids[1] == 42 && pids[2] == 77 &&
	      pids[3] == 1024);
	free(pids);

	owners_file = pathf("%s/owners.txt", tmp);
	rec = pathf("%s/ex.pids", tmp);
	log = pathf("%s/ex.log", tmp);
	echo_cmd = pathf("%s/echo-cmd", tmp);
	test_write_exec(echo_cmd,
	                "#!/usr/bin/env luajit\nio.write(table.concat(arg, ' "
	                "') .. '\\n')\n");
	av[0] = echo_cmd;
	owners_path_fn = mock_path_fn;

	test_write_text(owners_file, "105\n104\n103\n102\n101\n106\n101\n");
	CHECK(mak4_status_owners_apply("/nonexistent/tool", owners_file, rec,
	                               log, 1, av) == 0);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, "on --pids 101 105\n"));
	free(body);
	body = test_read_alloc(rec, NULL);
	CHECK(!strcmp(body, "101\n105\n"));
	free(body);
	unlink(rec), unlink(log);

	CHECK(setenv("MAK4_STATUS_OWNERS_FILE", owners_file, 1) == 0);
	CHECK(mak4_status_owners_apply("/nonexistent/tool", NULL, rec, log, 1,
	                               av) == 0);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, "on --pids 101 105\n"));
	free(body);
	unsetenv("MAK4_STATUS_OWNERS_FILE");
	unlink(rec), unlink(log);

	tool = pathf("%s/mock-top-windows", tmp);
	test_write_exec(tool,
	                "#!/usr/bin/env luajit\n"
	                "if arg[1] ~= '--status-owners' then os.exit(2) end\n"
	                "io.write('105\\n102\\n101\\n103\\n104\\n')\n");
	CHECK(mak4_status_owners_apply(tool, NULL, rec, log, 1, av) == 0);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, "on --pids 101 105\n"));
	free(body);
	owners_path_fn = mak4_proc_path;
	free(owners_file), free(tool), free(rec), free(log), free(echo_cmd);
}

static void
test_api(const char *tmp)
{
	char *tool, *rec, *log, *cmd_sh, *body, *out, *err, *self_str, *want;
	struct api_call c;
	pid_t self = getpid();

	tool = pathf("%s/cli-tool", tmp);
	rec = pathf("%s/cli.pids", tmp);
	log = pathf("%s/cli.log", tmp);
	cmd_sh = pathf("%s/cli-runner", tmp);
	self_str = pathf("%d", (int)self);

	body = pathf("#!/usr/bin/env luajit\nio.write('%d\\n999999\\n')\n",
	             (int)self);
	test_write_exec(tool, body);
	free(body);
	test_write_exec(cmd_sh,
	                "#!/usr/bin/env luajit\nio.write(table.concat(arg, ' "
	                "') .. '\\n')\n");

	c = (struct api_call){ "status", tool, NULL, rec, log, cmd_sh };
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 1);
	CHECK(strstr(out, "ERROR: no active status owners.\n") != NULL);
	free(out), free(err);

	c.verb = "apply";
	want = pathf("on --pids %s\n", self_str);
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out && !*err);
	free(out), free(err);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, want));
	free(body);

	{
		char *empty_tool = pathf("%s/empty-tool", tmp);
		test_write_exec(empty_tool, "#!/usr/bin/env luajit\n");
		CHECK(mak4_write_text(log, "") == 0);
		c.tool = empty_tool;
		CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out &&
		      !*err);
		free(out), free(err);
		body = test_read_alloc(log, NULL);
		CHECK(!strcmp(body, want));
		free(body);
		body = test_read_alloc(rec, NULL);
		want = pathf("%s\n", self_str);
		CHECK(!strcmp(body, want));
		free(body), free(want);
		c.tool = tool;
		free(empty_tool);
	}

	c.verb = "status";
	want = pathf("status --pid %s\n", self_str);
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out && !*err);
	free(out), free(err);
	body = test_read_alloc(log, NULL);
	CHECK(strstr(body, want) != NULL);
	free(body), free(want);

	c.verb = "restore";
	want = pathf("off --pid %s\n", self_str);
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out && !*err);
	free(out), free(err);
	body = test_read_alloc(log, NULL);
	CHECK(strstr(body, want) != NULL);
	free(body), free(want);

	c.verb = "apply";
	c.cmd = "/bin/false";
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 1 && !*out &&
	      strstr(err, "ERROR: status owner batch failed") != NULL);
	free(out), free(err);

	free(tool), free(rec), free(log), free(cmd_sh), free(self_str);
}

int
main(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mak4-owners-test");
	test_parse_and_exclude(tmp);
	test_api(tmp);
	test_rmtree(tmp);
	puts("PASS: status-owners parsing, exclusion, batching, parallel "
	     "runs and API");
	return 0;
}
