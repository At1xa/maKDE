/* Unit tests for src/runtime-ctl.c (0 self-execs, 0 LuaJIT or /bin/sleep). */
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <sys/types.h>

static CFMessagePortRef rt_test_dock_port(const char *name);
static int rt_test_dock_send(CFMessagePortRef port, int argc,
                             char *const *argv, FILE *out);
static pid_t rt_test_spawn(char *const argv[], int out_fd, int err_fd,
                           const char *chdir_to);
static int rt_test_wait(pid_t pid, long *maxrss);

#define mkd_dock_port rt_test_dock_port
#define mkd_dock_send rt_test_dock_send
#define mkd_spawn rt_test_spawn
#define mkd_wait rt_test_wait
#define mkd_rt_load rt_test_load
#define mkd_rt_run rt_test_run
#define mkd_rt_tidy rt_test_tidy
#include "../src/runtime-ctl.c"
#undef mkd_rt_tidy
#undef mkd_rt_run
#undef mkd_rt_load
#undef mkd_wait
#undef mkd_spawn
#undef mkd_dock_send
#undef mkd_dock_port

int mkd_wait(pid_t pid, long *maxrss);

#include "helpers.h"

char *argv0 __attribute__((weak)) = "runtime-ctl-test";

static pid_t g_mock_dock_pid = 0;
static const char *g_mock_flag = NULL;
static const char *g_mock_calls = NULL;
static int g_mock_tidy_mode = 0;
static int rt_hook_rcs[64];
static int rt_hook_next;

static CFMessagePortRef
rt_test_dock_port(const char *name)
{
	return (CFMessagePortRef)CFStringCreateWithCString(
		NULL, name, kCFStringEncodingUTF8);
}

static int
rt_test_dock_send(CFMessagePortRef port, int argc, char *const *argv,
                  FILE *out)
{
	char name[256];
	FILE *fp;

	if (!CFStringGetCString((CFStringRef)port, name, sizeof(name),
	                        kCFStringEncodingUTF8))
		return 3;
	if (g_mock_tidy_mode) {
		if (g_mock_calls && (fp = fopen(g_mock_calls, "a"))) {
			fprintf(fp, "%s %s\n", name, argc > 0 ? argv[0] : "");
			fclose(fp);
		}
		return !strcmp(name, "org.makde.dock-tile-live") ? 0 : 1;
	}
	if (!g_mock_flag || access(g_mock_flag, F_OK) != 0)
		return 3;
	if (argc > 0 && !strcmp(argv[0], "ping"))
		return 0;
	if (out) {
		int i;

		fprintf(out, "%s", name);
		for (i = 0; i < argc; i++)
			fprintf(out, ":%s", argv[i]);
		fputc('\n', out);
	}
	return 0;
}

static int
run_self_mock(char *const argv[])
{
	const char *base = strrchr(argv[0], '/');

	base = base ? base + 1 : argv[0];
	if (!strcmp(base, "make")) {
		fputs("POISON_MAKE\n", stderr);
		return 99;
	}
	if (!strcmp(base, "mkd-inject")) {
		const char *flag = getenv("MKD_MOCK_INJ_FLAG");
		const char *out = getenv("MKD_MOCK_INJ_OUT");
		const char *rc = getenv("MKD_MOCK_INJ_RC");

		if (flag && *flag)
			test_write_text(flag, "1");
		if (out && *out)
			fputs(out, stdout);
		return rc ? atoi(rc) : 0;
	}
	return 127;
}

static pid_t
rt_test_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
{
	int so = -1, se = -1, dn = -1, rc, slot;

	(void)chdir_to;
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
	rc = run_self_mock(argv);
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
	slot = rt_hook_next++ & 63;
	rt_hook_rcs[slot] = rc;
	return (pid_t)(200000 + slot);
}

static int
rt_test_wait(pid_t pid, long *maxrss)
{
	if (pid >= 200000 && pid < 200064) {
		if (maxrss)
			*maxrss = 0;
		return rt_hook_rcs[pid - 200000];
	}
	return mkd_wait(pid, maxrss);
}

static int
capture_stdout(int (*fn)(void *), void *arg, char **out)
{
	int p[2], so, rc;

	CHECK(pipe(p) == 0);
	fflush(stdout);
	so = dup(STDOUT_FILENO);
	CHECK(so >= 0);
	CHECK(dup2(p[1], STDOUT_FILENO) >= 0);
	close(p[1]);
	rc = fn(arg);
	fflush(stdout);
	CHECK(dup2(so, STDOUT_FILENO) >= 0);
	close(so);
	*out = read_descriptor(p[0], 1);
	close(p[0]);
	return rc;
}

static pid_t
mock_find_proc(const char *name)
{
	return (!strcmp(name, "Dock") || !strcmp(name, "Finder")) ?
	               g_mock_dock_pid :
	               0;
}

static int
mock_proc_path(pid_t pid, char *buf, size_t cap)
{
	if (pid == g_mock_dock_pid && g_mock_dock_pid > 0) {
		snprintf(buf, cap,
		         "/System/Library/CoreServices/Dock.app/Contents/"
		         "MacOS/Dock");
		return 1;
	}
	return mkd_proc_path(pid, buf, cap);
}

static pid_t
spawn_pause_child(void)
{
	pid_t pid;

	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (pid == 0) {
		pause();
		_exit(0);
	}
	return pid;
}

static void
stop_pause_child(pid_t pid)
{
	kill(pid, SIGTERM);
	mkd_wait(pid, NULL);
}

static void
test_mapping_and_digest(const char *tmp)
{
	struct rt_ctx ctx;
	char *dy, *sample, md5[33], pid_buf[32], port[256];

	ctx_init(&ctx, "/nonexistent/makde", tmp);
	CHECK(!strcmp(runtime_app("finder-preview"), "Finder"));
	CHECK(!strcmp(runtime_app("finder-other"), "Finder"));
	CHECK(!strcmp(runtime_app("dock-tile"), "Dock"));
	CHECK(!strcmp(runtime_app("dock-background"), "Dock"));
	CHECK(!strcmp(runtime_app("dock-services"), "Dock"));
	CHECK(!strcmp(runtime_app(""), "Dock"));

	/* Boundary helpers: all_digits, has_suffix_strict, has_word. */
	CHECK(all_digits("0") && all_digits("123456"));
	CHECK(!all_digits(NULL) && !all_digits("") && !all_digits("-1") &&
	      !all_digits("12a") && !all_digits(" 12"));
	CHECK(has_suffix_strict("a.loaded", ".loaded"));
	CHECK(!has_suffix_strict(".loaded", ".loaded"));
	CHECK(!has_suffix_strict("loaded", ".loaded"));
	CHECK(has_word(" dock-tile finder-preview ", "dock-tile"));
	CHECK(!has_word(" dock-tile finder-preview ", "dock"));
	CHECK(!has_word(" dock-tile ", NULL));
	CHECK(!has_word(" dock-tile ", "dock tile"));
	CHECK(!has_word(" dock-tile ", "dock-tile-x"));

	dy = runtime_dylib(&ctx, "finder-preview");
	CHECK(!strcmp(dy, "/nonexistent/makde/build/finder-preview.dylib"));
	free(dy);
	dy = runtime_dylib(&ctx, "dock-tile");
	CHECK(!strcmp(dy, "/nonexistent/makde/build/dock-tile.dylib"));
	free(dy);

	sample = pathf("%s/sample.bin", tmp);
	test_write_text(sample, "abc");
	CHECK(mkd_file_digest(sample, MKD_MD5, md5) == 0);
	CHECK(!strcmp(md5, "900150983cd24fb0d6963f7d28e17f72"));
	free(sample);

	CHECK(runtime_mark(tmp, "dock-tile", 4242,
	                   "org.makde.dock-tile-abc") == 0);
	/* Idempotent re-mark succeeds cleanly. */
	CHECK(runtime_mark(tmp, "dock-tile", 4242,
	                   "org.makde.dock-tile-abc") == 0);
	CHECK(runtime_loaded(&ctx, "dock-tile", "4242", port, sizeof(port)));
	CHECK(!strcmp(port, "org.makde.dock-tile-abc"));
	CHECK(!runtime_loaded(&ctx, "dock-tile", "4243", port, sizeof(port)));
	CHECK(!runtime_loaded(&ctx, "dock-tile", "", port, sizeof(port)));
	CHECK(!runtime_loaded(&ctx, "dock-tile", NULL, port, sizeof(port)));
	snprintf(pid_buf, sizeof(pid_buf), "%d", 4242);
	CHECK(runtime_loaded(&ctx, "dock-tile", pid_buf, port, sizeof(port)));
	free(ctx.inject_tool);
}

static void
test_proc_helpers(void)
{
	pid_t child;
	struct proc_bsdinfo info = { 0 };
	char pbuf[PATH_MAX];

	CHECK(proc_info(getpid(), &info));
	CHECK(info.pbi_uid == getuid());
	CHECK(!proc_info(0, &info) && !proc_info(-1, &info));
	CHECK(proc_find(info.pbi_name[0] ? info.pbi_name : info.pbi_comm) > 0);
	CHECK(proc_find("__mkd_nonexistent_proc__") == 0);
	CHECK(mkd_proc_path(getpid(), pbuf, sizeof(pbuf)));
	CHECK(strstr(pbuf, "runtime-ctl") != NULL ||
	      strstr(pbuf, "host-unit") != NULL);

	child = spawn_pause_child();
	CHECK(mkd_exit_wait(child, 2) == 0);
	CHECK(kill(child, SIGTERM) == 0);
	CHECK(mkd_exit_wait(child, -1) == 1);
	CHECK(mkd_exit_wait(child, 1000) == 1);
	CHECK(waitpid(child, NULL, 0) == child);
	CHECK(mkd_exit_wait(child, 1000) == 1);
}

static int
run_unloaded_cases(void *arg)
{
	struct rt_ctx *ctx = arg;
	char *a_res[1] = { "restore" };
	char *a_fr[1] = { "frames-restore" };
	char *a_fo[1] = { "fade-off" };
	char *a_ver[1] = { "verify" };
	char *a_set[1] = { "set" };
	int r1, r2, r3, r4, r5;

	r1 = runtime_run(ctx, "dock-background", 0, 1, a_res);
	r2 = runtime_run(ctx, "dock-background", 0, 1, a_fr);
	r3 = runtime_run(ctx, "dock-background", 0, 1, a_fo);
	r4 = runtime_run(ctx, "dock-background", 0, 1, a_ver);
	r5 = runtime_run(ctx, "dock-background", 0, 1, a_set);
	return (r1 == 0 && r2 == 0 && r3 == 0 && r4 == 1 && r5 == 1) ? 0 : 1;
}

static int
run_fallback_cases(void *arg)
{
	struct rt_ctx *ctx = arg;
	char *a_fr[1] = { "frames-restore" };
	char *a_set[1] = { "set" };
	int r1, r2;

	r1 = runtime_run(ctx, "dock-tile", 0, 1, a_fr);
	r2 = runtime_run(ctx, "finder-preview", 0, 1, a_set);
	return (r1 == 0 && r2 == 0) ? 0 : 1;
}

static void
test_tidy_and_unloaded_run(const char *tmp)
{
	char *root, *state, *calls, *body, *log, *p;
	struct rt_ctx ctx;
	pid_t dock;

	root = pathf("%s/tidy-root", tmp);
	state = pathf("%s/tidy-state", tmp);
	mkdir_p(root);
	mkdir_p(state);
	calls = pathf("%s/calls", state);
	g_mock_calls = calls;
	g_mock_tidy_mode = 1;

	dock = spawn_pause_child();
	g_mock_dock_pid = dock;

	ctx_init(&ctx, root, state);
	ctx.find_proc = mock_find_proc;
	ctx.proc_path = mock_proc_path;

	/* Matrix of .loaded records for runtime_tidy:
	 * 1. live Dock + valid prefix + ping=0 -> KEEP
	 * 2. live Dock + valid prefix + ping=1 -> REMOVE
	 * 3. bad non-digit PID -> REMOVE without ping
	 * 4. wrong process path (self) -> REMOVE without ping
	 * 5. unknown legacy runtime -> call release + REMOVE
	 * 6. unknown removed runtime -> call release + REMOVE
	 * 7. empty port -> REMOVE without ping */
	p = pathf("%s/dock-tile.loaded", state);
	body = pathf("%d org.makde.dock-tile-live\n", (int)dock);
	test_write_text(p, body);
	free(p), free(body);

	p = pathf("%s/dock-background.loaded", state);
	body = pathf("%d org.makde.dock-background-gone\n", (int)dock);
	test_write_text(p, body);
	free(p), free(body);

	p = pathf("%s/finder-preview.loaded", state);
	test_write_text(p, "bad org.makde.finder-preview-old\n");
	free(p);

	p = pathf("%s/dock-services.loaded", state);
	body = pathf("%d org.makde.dock-services-old\n", (int)getpid());
	test_write_text(p, body);
	free(p), free(body);

	p = pathf("%s/menubar-icons-cc.loaded", state);
	body = pathf("%d org.makde.other-name\n", (int)dock);
	test_write_text(p, body);
	free(p), free(body);

	p = pathf("%s/removed.loaded", state);
	body = pathf("%d org.makde.removed-old\n", (int)dock);
	test_write_text(p, body);
	free(p), free(body);

	p = pathf("%s/empty-port.loaded", state);
	body = pathf("%d \n", (int)dock);
	test_write_text(p, body);
	free(p), free(body);

	test_write_textf(state, "dock-tile-live.dylib", "");
	test_write_textf(state, "dock-tile-old.dylib", "");
	test_write_textf(state, "dock-background-gone.dylib", "");

	runtime_tidy(&ctx);

	CHECK(test_is_filef(state, "dock-tile.loaded"));
	CHECK(test_is_filef(state, "dock-tile-live.dylib"));
	CHECK(test_absentf(state, "dock-background.loaded"));
	CHECK(test_absentf(state, "finder-preview.loaded"));
	CHECK(test_absentf(state, "dock-services.loaded"));
	CHECK(test_absentf(state, "menubar-icons-cc.loaded"));
	CHECK(test_absentf(state, "removed.loaded"));
	CHECK(test_absentf(state, "empty-port.loaded"));
	CHECK(test_absentf(state, "dock-tile-old.dylib"));
	CHECK(test_absentf(state, "dock-background-gone.dylib"));

	log = test_read_alloc(calls, NULL);
	CHECK(strstr(log, "org.makde.removed-old release") != NULL);
	CHECK(strstr(log, "org.makde.other-name release") != NULL);
	CHECK(strstr(log, "org.makde.dock-tile-live ping") != NULL);
	CHECK(strstr(log, "org.makde.dock-background-gone ping") != NULL);
	CHECK(strstr(log, "org.makde.dock-services-old release") != NULL);
	CHECK(strstr(log, "finder-preview") == NULL);
	free(log);

	/* Wrong process path (self) for a known runtime -> remove without
	 * ping. */
	{
		char *wp = pathf("%s/dock-background.loaded", state);
		char *wb = pathf("%d org.makde.dock-background-wrongproc\n",
		                 (int)getpid());

		test_write_text(wp, wb);
		free(wp), free(wb);
		test_write_text(calls, "");
		runtime_tidy(&ctx);
		CHECK(test_absentf(state, "dock-background.loaded"));
		log = test_read_alloc(calls, NULL);
		CHECK(strstr(log, "wrongproc") == NULL);
		free(log);
	}

	{
		char port[256], pid_s[32];

		snprintf(pid_s, sizeof(pid_s), "%d", (int)dock);
		CHECK(runtime_loaded(&ctx, "dock-tile", pid_s, port,
		                     sizeof(port)) &&
		      !strcmp(port, "org.makde.dock-tile-live"));
		snprintf(pid_s, sizeof(pid_s), "%d", (int)dock + 1);
		CHECK(!runtime_loaded(&ctx, "dock-tile", pid_s, port,
		                      sizeof(port)));
	}

	CHECK(capture_stdout(run_unloaded_cases, &ctx, &body) == 0);
	CHECK(strstr(body, "PASS: not applied in this Dock process.") != NULL);
	CHECK(strstr(body, "ERROR: not applied in this Dock process") != NULL);
	free(body);

	stop_pause_child(dock);
	g_mock_dock_pid = 0;
	g_mock_tidy_mode = 0;
	g_mock_calls = NULL;
	free(ctx.inject_tool);
	free(calls), free(root), free(state);
}

static void
test_load_matrix(const char *tmp)
{
	char *root, *state, *poison, *flag, *old_path, *new_path;
	char *inj_bin, *dy_path, *fp_path, *pid_file, *body;
	char md5[33], port[256], pid_s[32];
	struct rt_ctx ctx;
	pid_t dock, dock2;
	char *load_names[1] = { "dock-tile" };

	root = pathf("%s/load-root", tmp);
	state = pathf("%s/load-state", tmp);
	poison = pathf("%s/poison", tmp);
	flag = pathf("%s/injected.flag", tmp);
	pid_file = pathf("%s/launched.pid", tmp);
	mkdir_p(root);
	mkdir_p(state);
	mkdir_p(poison);
	g_mock_flag = flag;

	old_path = copy_string(getenv("PATH") ? getenv("PATH") : "/bin");
	new_path = pathf("%s:%s", poison, old_path);
	body = pathf("%s/make", poison);
	test_write_exec(body, "");
	free(body);
	CHECK(setenv("PATH", new_path, 1) == 0);
	CHECK(setenv("MKD_MOCK_INJ_FLAG", flag, 1) == 0);
	unsetenv("MKD_MOCK_INJ_RC");
	unsetenv("MKD_MOCK_INJ_OUT");

	dock = spawn_pause_child();
	g_mock_dock_pid = dock;

	inj_bin = pathf("%s/build/mkd-inject", root);
	dy_path = pathf("%s/build/dock-tile.dylib", root);
	fp_path = pathf("%s/build/finder-preview.dylib", root);

	ctx_init(&ctx, root, state);
	ctx.find_proc = mock_find_proc;
	ctx.proc_path = mock_proc_path;

	/* Matrix negative cases: nn==0, missing inject_tool, app not running,
	 * missing dylib. */
	CHECK(runtime_load(&ctx, 0, load_names, "0", NULL, 0) == 0);
	CHECK(runtime_load(&ctx, 1, load_names, "0", NULL, 0) == 0);

	test_write_exec(inj_bin, "");
	g_mock_dock_pid = 0;
	CHECK(runtime_load(&ctx, 1, load_names, "0", NULL, 0) == 0);
	g_mock_dock_pid = dock;
	CHECK(runtime_load(&ctx, 1, load_names, "0", NULL, 0) == 0);

	/* Cold load stages dylib, invokes mock mkd-inject, marks .loaded,
	 * cleans stale .dylib. */
	test_write_text(dy_path, "fake-dock-tile-dylib-v2");
	CHECK(mkd_file_digest(dy_path, MKD_MD5, md5) == 0);
	test_write_textf(state, "dock-tile-olddeadbeef.dylib", "old");
	CHECK(runtime_load(&ctx, 1, load_names, "0", NULL, 0) == 1);

	snprintf(pid_s, sizeof(pid_s), "%d", (int)dock);
	CHECK(runtime_loaded(&ctx, "dock-tile", pid_s, port, sizeof(port)));
	body = pathf("org.makde.dock-tile-%s", md5);
	CHECK(!strcmp(port, body));
	free(body);
	body = pathf("dock-tile-%s.dylib", md5);
	CHECK(test_is_filef(state, body));
	free(body);
	CHECK(test_absentf(state, "dock-tile-olddeadbeef.dylib"));

	/* Already-loaded load skips injector even if injector would fail. */
	CHECK(setenv("MKD_MOCK_INJ_RC", "1", 1) == 0);
	CHECK(runtime_load(&ctx, 1, load_names, "0", NULL, 0) == 1);
	unsetenv("MKD_MOCK_INJ_RC");

	/* Override dylib + pid succeeds. */
	{
		char *ov_names[1] = { "native-test" };

		CHECK(runtime_load(&ctx, 1, ov_names, "0", dy_path, dock) ==
		      1);
		CHECK(runtime_loaded(&ctx, "native-test", pid_s, port,
		                     sizeof(port)));
	}

	/* Missing .loaded falls back to digest-derived Mach port, and
	 * finder-preview "set" appends c->root automatically. */
	test_write_text(fp_path, "fake-finder-preview");
	{
		char *lf = pathf("%s/dock-tile.loaded", state);

		unlink(lf);
		free(lf);
		CHECK(capture_stdout(run_fallback_cases, &ctx, &body) == 0);
		CHECK(strstr(body, md5) != NULL);
		CHECK(strstr(body, ":frames-restore") != NULL);
		CHECK(strstr(body, ":set:") != NULL &&
		      strstr(body, root) != NULL);
		free(body);
	}

	/* Force-relaunch mode: failure returns 0, success captures new PID
	 * from injector stdout and writes MKD_LAUNCHED_PID_FILE. */
	dock2 = spawn_pause_child();
	CHECK(setenv("MKD_MOCK_INJ_RC", "1", 1) == 0);
	CHECK(runtime_load(&ctx, 1, load_names, "force", NULL, dock) == 0);
	if (waitpid(dock, NULL, WNOHANG) == 0)
		stop_pause_child(dock);
	dock = spawn_pause_child();
	g_mock_dock_pid = dock;

	unsetenv("MKD_MOCK_INJ_RC");
	snprintf(pid_s, sizeof(pid_s), "%d\n", (int)dock2);
	CHECK(setenv("MKD_MOCK_INJ_OUT", pid_s, 1) == 0);
	CHECK(setenv("MKD_LAUNCHED_PID_FILE", pid_file, 1) == 0);
	CHECK(runtime_load(&ctx, 1, load_names, "force", NULL, dock) == 1);
	body = test_read_alloc(pid_file, NULL);
	CHECK(!strcmp(body, pid_s));
	free(body);
	snprintf(pid_s, sizeof(pid_s), "%d", (int)dock2);
	CHECK(runtime_loaded(&ctx, "dock-tile", pid_s, port, sizeof(port)));
	unsetenv("MKD_MOCK_INJ_OUT");
	unsetenv("MKD_LAUNCHED_PID_FILE");

	if (waitpid(dock, NULL, WNOHANG) == 0)
		stop_pause_child(dock);
	stop_pause_child(dock2);
	g_mock_dock_pid = 0;
	g_mock_flag = NULL;
	unsetenv("MKD_MOCK_INJ_FLAG");
	CHECK(setenv("PATH", old_path, 1) == 0);
	free(ctx.inject_tool);
	free(old_path), free(new_path), free(inj_bin), free(dy_path);
	free(fp_path), free(pid_file), free(root), free(state);
	free(poison), free(flag);
}

int
test_runtime_ctl(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mkd-rt-test");
	test_mapping_and_digest(tmp);
	test_proc_helpers();
	test_tidy_and_unloaded_run(tmp);
	test_load_matrix(tmp);
	test_rmtree(tmp);
	puts("PASS: runtime-ctl MD5, libproc, kqueue, tidy, load matrix and "
	     "in-process mocks");
	return 0;
}
