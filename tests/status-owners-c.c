/* Unit tests for src/status-owners.c (zero LuaJIT mock scripts, 0 execs). */
#include <sys/types.h>

static pid_t so_test_spawn(char *const argv[], int out_fd, int err_fd,
                           const char *chdir_to);
static int so_test_wait(pid_t pid, long *maxrss);
static int so_test_capture(char *const argv[], int merge_err, int null_err,
                           char **out);

#define mkd_spawn so_test_spawn
#define mkd_wait so_test_wait
#define mkd_capture so_test_capture
#define mkd_status_owners_apply so_test_apply
#define mkd_status_owners_restore_mode so_test_restore_mode
#define mkd_status_owners_restore so_test_restore
#define mkd_status_owners_status so_test_status
#include "../src/status-owners.c"
#undef mkd_capture
#undef mkd_wait
#undef mkd_spawn

int mkd_wait(pid_t pid, long *maxrss);

#include "helpers.h"

char *argv0 __attribute__((weak)) = "status-owners-test";
static pid_t g_mock_agent_pid, g_mock_other_pid;
static int so_hook_rcs[64];
static int so_hook_next;

static int
run_self_mock(int argc, char **argv)
{
	const char *base = strrchr(argv[0], '/');
	int i;

	base = base ? base + 1 : argv[0];
	if (!strcmp(base, "mock-top-windows")) {
		if (argc < 2 || strcmp(argv[1], "--status-owners") != 0)
			return 2;
		fputs("105\n102\n101\n103\n104\n", stdout);
		return 0;
	}
	if (!strcmp(base, "mock-cli-tool")) {
		const char *out = getenv("MKD_MOCK_OWNERS_OUT");

		if (out)
			fputs(out, stdout);
		return 0;
	}
	if (!strcmp(base, "mock-empty-tool"))
		return 0;
	if (!strcmp(base, "mock-fail-tool"))
		return 7;
	if (argc >= 2 && !strcmp(argv[1], "--mock-echo")) {
		for (i = 2; i < argc; i++) {
			if (i > 2)
				putchar(' ');
			fputs(argv[i], stdout);
		}
		putchar('\n');
		return 0;
	}
	if (argc >= 2 && !strcmp(argv[1], "--mock-fail"))
		return 1;
	return 127;
}

static int
run_mock_fds(char *const argv[], int out_fd, int err_fd)
{
	int so = -1, se = -1, dn = -1, ac = 0, rc;

	while (argv[ac])
		ac++;
	fflush(stdout);
	fflush(stderr);
	if (out_fd == MKD_FD_NULL || err_fd == MKD_FD_NULL) {
		dn = open("/dev/null", O_WRONLY);
		CHECK(dn >= 0);
	}
	if (out_fd != MKD_FD_INHERIT) {
		so = dup(STDOUT_FILENO);
		CHECK(so >= 0);
		CHECK(dup2(out_fd == MKD_FD_NULL ? dn : out_fd,
		           STDOUT_FILENO) >= 0);
	}
	if (err_fd != MKD_FD_INHERIT) {
		se = dup(STDERR_FILENO);
		CHECK(se >= 0);
		CHECK(dup2(err_fd == MKD_FD_NULL ? dn : err_fd,
		           STDERR_FILENO) >= 0);
	}
	if (dn >= 0)
		close(dn);
	rc = run_self_mock(ac, (char **)argv);
	fflush(stdout);
	fflush(stderr);
	if (so >= 0) {
		CHECK(dup2(so, STDOUT_FILENO) >= 0);
		close(so);
	}
	if (se >= 0) {
		CHECK(dup2(se, STDERR_FILENO) >= 0);
		close(se);
	}
	return rc;
}

static pid_t
so_test_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
{
	int rc, slot;

	(void)chdir_to;
	rc = run_mock_fds(argv, out_fd, err_fd);
	slot = so_hook_next++ & 63;
	so_hook_rcs[slot] = rc;
	return (pid_t)(210000 + slot);
}

static int
so_test_wait(pid_t pid, long *maxrss)
{
	if (pid >= 210000 && pid < 210064) {
		if (maxrss)
			*maxrss = 0;
		return so_hook_rcs[pid - 210000];
	}
	return mkd_wait(pid, maxrss);
}

static int
so_test_capture(char *const argv[], int merge_err, int null_err, char **out)
{
	int p[2], rc, ef;

	CHECK(pipe(p) == 0);
	ef = merge_err ? p[1] : null_err ? MKD_FD_NULL : MKD_FD_INHERIT;
	rc = run_mock_fds(argv, p[1], ef);
	close(p[1]);
	*out = read_descriptor(p[0], 1);
	close(p[0]);
	return rc;
}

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
		         "/opt/homebrew/libexec/makde/build/panel-items");
	else if (pid == 104)
		snprintf(buf, cap,
		         "/Applications/Foo.app/Contents/PlugIns/Ext.appex/"
		         "Contents/MacOS/Ext");
	else if (pid == 105)
		snprintf(buf, cap,
		         "/Applications/Mail.app/Contents/MacOS/Mail");
	else if (pid == 107)
		snprintf(buf, cap, "/usr/local/bin/panel-items-extra");
	else if (pid == 108)
		snprintf(buf, cap,
		         "/System/Library/CoreServices/MenuBarAgent");
	else if (pid == g_mock_agent_pid && g_mock_agent_pid > 0)
		snprintf(buf, cap,
		         "/System/Library/CoreServices/MenuBarAgent");
	else if (pid == g_mock_other_pid && g_mock_other_pid > 0)
		snprintf(buf, cap, "/usr/libexec/ControlCenter");
	else
		return 0;
	return 1;
}

static int
capture_fn(int (*fn)(void *), void *arg, char **out, char **err)
{
	int p_out[2], p_err[2], so, se, rc;

	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	fflush(stdout);
	fflush(stderr);
	so = dup(STDOUT_FILENO);
	se = dup(STDERR_FILENO);
	CHECK(so >= 0 && se >= 0);
	CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0 &&
	      dup2(p_err[1], STDERR_FILENO) >= 0);
	close(p_out[1]);
	close(p_err[1]);
	rc = fn(arg);
	fflush(stdout);
	fflush(stderr);
	CHECK(dup2(so, STDOUT_FILENO) >= 0 && dup2(se, STDERR_FILENO) >= 0);
	close(so);
	close(se);
	*out = read_descriptor(p_out[0], 1);
	*err = read_descriptor(p_err[0], 1);
	close(p_out[0]);
	close(p_err[0]);
	return rc;
}

struct api_call {
	const char *verb, *tool, *cached, *rec, *log;
	int ac;
	char *av[2];
	int mode;
};

static int
run_api_call(void *arg)
{
	struct api_call *c = arg;

	if (!strcmp(c->verb, "apply"))
		return mkd_status_owners_apply(c->tool, c->cached, c->rec,
		                               c->log, c->ac, c->av);
	if (!strcmp(c->verb, "restore"))
		return mkd_status_owners_restore(c->rec, c->log, c->ac, c->av);
	if (!strcmp(c->verb, "restore-mode"))
		return mkd_status_owners_restore_mode(c->rec, c->log, c->mode,
		                                      c->ac, c->av);
	return mkd_status_owners_status(c->rec, c->log, c->ac, c->av);
}

static void
test_parse_boundaries(void)
{
	static const char *const rejected[] = { "",
	                                        "   \t\r\n\n  ",
	                                        "0\n",
	                                        "000\n",
	                                        "-1\n",
	                                        "-2147483648\n",
	                                        "+42\n",
	                                        "abc\n",
	                                        "42x\n",
	                                        "42 43\n",
	                                        "2147483648\n",
	                                        "99999999999999999999\n",
	                                        "24 Dock pid=55\n" };
	static const char *text = "1024\n77\n24 Dock pid=55\n"
				  "30 Window Server\n9\n1024\n0\n-1\n  42  \n"
				  "\t1\r\n2147483647\n";
	pid_t *pids = NULL;
	size_t i, n;
	char many[512];
	size_t off = 0;
	pid_t dead;

	CHECK(owners_parse(NULL, 0, &pids) == 0 && pids == NULL);
	for (i = 0; i < TEST_LEN(rejected); i++) {
		pids = NULL;
		CHECK(owners_parse(rejected[i], 0, &pids) == 0 &&
		      pids == NULL);
	}

	n = owners_parse(text, 0, &pids);
	CHECK(n == 6 && pids[0] == 1 && pids[1] == 9 && pids[2] == 42 &&
	      pids[3] == 77 && pids[4] == 1024 && pids[5] == INT_MAX);
	free(pids);

	/* Grow beyond initial capacity (16) in reverse order with dupes. */
	for (i = 25; i >= 1; i--)
		off += (size_t)snprintf(many + off, sizeof(many) - off,
		                        "%zu\n%zu\n", i, i);
	n = owners_parse(many, 0, &pids);
	CHECK(n == 25);
	for (i = 0; i < 25; i++)
		CHECK(pids[i] == (pid_t)(i + 1));
	free(pids);

	/* alive_only keeps live self and drops reaped dead child. */
	dead = fork();
	CHECK(dead >= 0);
	if (!dead)
		_exit(0);
	CHECK(test_wait_pid(dead) == 0);
	snprintf(many, sizeof(many), "%d\n%d\n", (int)dead, (int)getpid());
	n = owners_parse(many, 1, &pids);
	CHECK(n == 1 && pids[0] == getpid());
	free(pids);
}

static void
test_parse_and_exclude(const char *tmp)
{
	char *owners_file, *tool, *fail_tool, *rec, *log, *body;
	char *av[2];

	owners_file = pathf("%s/owners.txt", tmp);
	rec = pathf("%s/ex.pids", tmp);
	log = pathf("%s/ex.log", tmp);
	av[0] = "mock-ctl";
	av[1] = "--mock-echo";
	owners_path_fn = mock_path_fn;

	/* 101=CC(keep), 102=WS(drop), 103=panel-items(drop), 104=.appex(drop),
	 * 105=Mail(keep), 106=missing(drop), 107=panel-items-extra(keep),
	 * 108=MenuBarAgent(keep). */
	test_write_text(owners_file,
	                "108\n107\n105\n104\n103\n102\n101\n106\n101\n");
	CHECK(mkd_status_owners_apply("/nonexistent/tool", owners_file, rec,
	                              log, 2, av) == 0);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, "on --pids 101 105 107 108\n"));
	free(body);
	body = test_read_alloc(rec, NULL);
	CHECK(!strcmp(body, "101\n105\n107\n108\n"));
	free(body);
	unlink(rec), unlink(log);

	CHECK(setenv("MKD_STATUS_OWNERS_FILE", owners_file, 1) == 0);
	CHECK(mkd_status_owners_apply("/nonexistent/tool", NULL, rec, log, 2,
	                              av) == 0);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, "on --pids 101 105 107 108\n"));
	free(body);
	unsetenv("MKD_STATUS_OWNERS_FILE");
	unlink(rec), unlink(log);

	tool = pathf("%s/mock-top-windows", tmp);
	CHECK(mkd_status_owners_apply(tool, NULL, rec, log, 2, av) == 0);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, "on --pids 101 105\n"));
	free(body);
	unlink(rec), unlink(log);

	/* Failing discovery tool returns 1 cleanly. */
	fail_tool = pathf("%s/mock-fail-tool", tmp);
	{
		struct api_call fc = { "apply",
		                       fail_tool,
		                       NULL,
		                       rec,
		                       log,
		                       2,
		                       { "mock-ctl", "--mock-echo" },
		                       0 };
		char *out, *err;

		CHECK(capture_fn(run_api_call, &fc, &out, &err) == 1);
		CHECK(!*out && strstr(err, "could not list status owners"));
		free(out), free(err);
	}

	owners_path_fn = mkd_proc_path;
	free(owners_file), free(tool), free(fail_tool), free(rec), free(log);
}

static void
test_api(const char *tmp)
{
	char *tool, *empty_tool, *rec, *log, *body, *out, *err;
	char *self_str, *ppid_str, *want;
	struct api_call c;
	pid_t self = getpid(), parent = getppid();

	tool = pathf("%s/mock-cli-tool", tmp);
	empty_tool = pathf("%s/mock-empty-tool", tmp);
	rec = pathf("%s/cli.pids", tmp);
	log = pathf("%s/cli.log", tmp);
	self_str = pathf("%d", (int)self);
	ppid_str = pathf("%d", (int)parent);

	body = pathf("%d\n999999\n", (int)self);
	CHECK(setenv("MKD_MOCK_OWNERS_OUT", body, 1) == 0);
	free(body);

	c = (struct api_call){ "status",
	                       tool,
	                       NULL,
	                       rec,
	                       log,
	                       2,
	                       { "mock-ctl", "--mock-echo" },
	                       0 };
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

	CHECK(mkd_write_text(log, "") == 0);
	c.tool = empty_tool;
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out && !*err);
	free(out), free(err);
	body = test_read_alloc(log, NULL);
	CHECK(!strcmp(body, want));
	free(body), free(want);
	body = test_read_alloc(rec, NULL);
	want = pathf("%s\n", self_str);
	CHECK(!strcmp(body, want));
	free(body), free(want);
	c.tool = tool;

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

	/* Restore mode matrix: self=MenuBarAgent, parent=ControlCenter. */
	g_mock_agent_pid = self;
	g_mock_other_pid = parent;
	owners_path_fn = mock_path_fn;
	body = pathf("%d\n%d\n", (int)self, (int)parent);
	test_write_text(rec, body);
	free(body);

	/* mode=1: agent only (self). */
	CHECK(mkd_write_text(log, "") == 0);
	c.verb = "restore-mode";
	c.mode = 1;
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out && !*err);
	free(out), free(err);
	body = test_read_alloc(log, NULL);
	want = pathf("off --pid %s\n", self_str);
	CHECK(!strcmp(body, want));
	free(body), free(want);

	/* mode=2: non-agent only (parent). */
	CHECK(mkd_write_text(log, "") == 0);
	c.mode = 2;
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out && !*err);
	free(out), free(err);
	body = test_read_alloc(log, NULL);
	want = pathf("off --pid %s\n", ppid_str);
	CHECK(!strcmp(body, want));
	free(body), free(want);

	/* mode=0: both sorted (--pids). */
	CHECK(mkd_write_text(log, "") == 0);
	c.mode = 0;
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 0 && !*out && !*err);
	free(out), free(err);
	body = test_read_alloc(log, NULL);
	want = self < parent ?
	               pathf("off --pids %s %s\n", self_str, ppid_str) :
	               pathf("off --pids %s %s\n", ppid_str, self_str);
	CHECK(!strcmp(body, want));
	free(body), free(want);
	owners_path_fn = mkd_proc_path;

	/* Failing runner returns 1 with batch error. */
	c.verb = "apply";
	c.av[1] = "--mock-fail";
	CHECK(capture_fn(run_api_call, &c, &out, &err) == 1 && !*out &&
	      strstr(err, "ERROR: status owner batch failed") != NULL);
	free(out), free(err);

	unsetenv("MKD_MOCK_OWNERS_OUT");
	free(tool), free(empty_tool), free(rec), free(log);
	free(self_str), free(ppid_str);
}

int
test_status_owners(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mkd-owners-test");
	test_parse_boundaries();
	test_parse_and_exclude(tmp);
	test_api(tmp);
	test_rmtree(tmp);
	puts("PASS: status-owners boundary parsing, exclusion, restore modes "
	     "and in-process API");
	return 0;
}

int __attribute__((weak))
main(void)
{
	return test_status_owners();
}
