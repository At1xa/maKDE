/* Unit tests for src/runtime-ctl.c. */
#define main runtime_ctl_main
#include "../src/runtime-ctl.c"
#undef main

#include "helpers.h"

static pid_t g_mock_dock_pid = 0;

static pid_t
mock_find_proc(const char *name)
{
	if (!strcmp(name, "Dock"))
		return g_mock_dock_pid;
	return 0;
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
	return proc_path_of(pid, buf, cap);
}

static int
run_rt_fn_captured(const char *root, const char *state, int argc, char **argv,
                   char **out, char **err)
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
		if (root)
			CHECK(setenv("MAK4_ROOT", root, 1) == 0);
		else
			unsetenv("MAK4_ROOT");
		if (state)
			CHECK(setenv("MAK4_STATE_DIR", state, 1) == 0);
		else
			unsetenv("MAK4_STATE_DIR");
		rc = runtime_ctl_main(argc, argv);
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
test_mapping_and_digest(const char *tmp)
{
	struct rt_ctx ctx;
	char *dy, *sample, md5[33], pid_buf[32], port[256];

	ctx_init(&ctx, "/nonexistent/mak4", tmp);
	CHECK(!strcmp(runtime_app("finder-preview"), "Finder"));
	CHECK(!strcmp(runtime_app("dock-tile"), "Dock"));
	CHECK(!strcmp(runtime_app("dock-background"), "Dock"));
	CHECK(!strcmp(runtime_app("dock-services"), "Dock"));

	dy = runtime_dylib(&ctx, "finder-preview");
	CHECK(!strcmp(dy, "/nonexistent/mak4/build/finder-preview.dylib"));
	free(dy);
	dy = runtime_dylib(&ctx, "dock-tile");
	CHECK(!strcmp(dy, "/nonexistent/mak4/build/dock-tile.dylib"));
	free(dy);

	sample = pathf("%s/sample.bin", tmp);
	test_write_text(sample, "abc");
	CHECK(mak4_file_digest(sample, MAK4_MD5, md5) == 0);
	CHECK(!strcmp(md5, "900150983cd24fb0d6963f7d28e17f72"));
	free(sample);

	CHECK(runtime_mark(tmp, "dock-tile", 4242, "org.mak4.dock-tile-abc") ==
	      0);
	CHECK(runtime_loaded(&ctx, "dock-tile", "4242", port, sizeof(port)));
	CHECK(!strcmp(port, "org.mak4.dock-tile-abc"));
	CHECK(!runtime_loaded(&ctx, "dock-tile", "4243", port, sizeof(port)));
	snprintf(pid_buf, sizeof(pid_buf), "%d", 4242);
	CHECK(runtime_loaded(&ctx, "dock-tile", pid_buf, port, sizeof(port)));
	ctx_free(&ctx);
}

static void
test_proc_helpers(void)
{
	pid_t *pids = NULL, child = -1;
	size_t n = 0, i;
	int found = 0;
	struct proc_bsdinfo info = { 0 };
	char pbuf[PATH_MAX];
	char *sleep_argv[3] = { "/bin/sleep", "0.2", NULL };
	struct rt_io quiet = { "/dev/null", "/dev/null", "/dev/null", 0, 0 };

	CHECK(proc_list_pids(&pids, &n) == 0 && n > 0);
	for (i = 0; i < n; i++) {
		if (i > 0)
			CHECK(pids[i] > pids[i - 1]);
		if (pids[i] == getpid())
			found = 1;
	}
	free(pids);
	CHECK(found);
	CHECK(proc_info(getpid(), &info));
	CHECK(info.pbi_uid == getuid());
	CHECK(proc_path_of(getpid(), pbuf, sizeof(pbuf)));
	CHECK(strstr(pbuf, "runtime-ctl") != NULL);

	CHECK(proc_spawn_io(sleep_argv, &quiet, &child) == 0 && child > 0);
	CHECK(proc_exited(child, 10) == 0);
	CHECK(proc_exited(child, 5000) == 1);
	CHECK(proc_exited(child, 10) == 1);
	CHECK(proc_wait(child) == 0);
	CHECK(proc_exited(child, 10) == 1);
}

static void
test_tidy_and_unloaded_run(const char *tmp)
{
	char *root, *state, *tool, *calls, *body, *log, *p;
	struct rt_ctx ctx;
	pid_t dock = -1;
	char *sleep_argv[3] = { "/bin/sleep", "30", NULL };
	struct rt_io quiet = { "/dev/null", "/dev/null", "/dev/null", 0, 0 };
	int p_out[2];
	pid_t sub;

	root = pathf("%s/tidy-root", tmp);
	state = pathf("%s/tidy-state", tmp);
	mkdir_p(root);
	mkdir_p(state);
	tool = pathf("%s/call", state);
	calls = pathf("%s/calls", state);
	body = pathf("#!/bin/sh\necho \"$1 $2\" >> '%s'\n"
	             "[ \"$1\" = org.mak4.dock-tile-live ]\n",
	             calls);
	test_write_exec(tool, body);
	free(body);

	CHECK(proc_spawn_io(sleep_argv, &quiet, &dock) == 0 && dock > 0);
	g_mock_dock_pid = dock;

	ctx_init(&ctx, root, state);
	free(ctx.call_tool);
	ctx.call_tool = copy_string(tool);
	ctx.find_proc = mock_find_proc;
	ctx.proc_path = mock_proc_path;

	p = pathf("%s/dock-tile.loaded", state);
	body = pathf("%d org.mak4.dock-tile-live\n", (int)dock);
	test_write_text(p, body);
	free(p);
	free(body);
	p = pathf("%s/dock-background.loaded", state);
	body = pathf("%d org.mak4.dock-background-gone\n", (int)dock);
	test_write_text(p, body);
	free(p);
	free(body);
	p = pathf("%s/finder-preview.loaded", state);
	test_write_text(p, "bad org.mak4.finder-preview-old\n");
	free(p);
	p = pathf("%s/dock-services.loaded", state);
	body = pathf("%d org.mak4.dock-services-old\n", (int)getpid());
	test_write_text(p, body);
	free(p);
	free(body);
	p = pathf("%s/menubar-icons-cc.loaded", state);
	body = pathf("%d org.mak4.other-name\n", (int)dock);
	test_write_text(p, body);
	free(p);
	free(body);
	p = pathf("%s/removed.loaded", state);
	body = pathf("%d org.mak4.removed-old\n", (int)dock);
	test_write_text(p, body);
	free(p);
	free(body);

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
	CHECK(test_absentf(state, "dock-tile-old.dylib"));
	CHECK(test_absentf(state, "dock-background-gone.dylib"));

	log = test_read_alloc(calls, NULL);
	CHECK(strstr(log, "org.mak4.removed-old release") != NULL);
	CHECK(strstr(log, "dock-services") == NULL);
	CHECK(strstr(log, "finder-preview") == NULL);
	free(log);

	{
		char port[256], pid_s[32];

		snprintf(pid_s, sizeof(pid_s), "%d", (int)dock);
		CHECK(runtime_loaded(&ctx, "dock-tile", pid_s, port,
		                     sizeof(port)) &&
		      !strcmp(port, "org.mak4.dock-tile-live"));
		snprintf(pid_s, sizeof(pid_s), "%d", (int)dock + 1);
		CHECK(!runtime_loaded(&ctx, "dock-tile", pid_s, port,
		                      sizeof(port)));
	}

	CHECK(pipe(p_out) == 0);
	fflush(NULL);
	sub = fork();
	CHECK(sub >= 0);
	if (!sub) {
		char *a_res[1] = { "restore" };
		char *a_ver[1] = { "verify" };
		int r1, r2;

		close(p_out[0]);
		dup2(p_out[1], STDOUT_FILENO);
		close(p_out[1]);
		r1 = runtime_run(&ctx, "dock-background", 0, 1, a_res);
		r2 = runtime_run(&ctx, "dock-background", 0, 1, a_ver);
		fflush(NULL);
		_exit((r1 == 0 && r2 == 1) ? 0 : 1);
	}
	close(p_out[1]);
	body = read_descriptor(p_out[0], 1);
	close(p_out[0]);
	CHECK(test_wait_pid(sub) == 0);
	CHECK(strstr(body, "PASS: not applied in this Dock process.") != NULL);
	CHECK(strstr(body, "ERROR: not applied in this Dock process") != NULL);
	free(body);

	kill(dock, SIGTERM);
	proc_wait(dock);
	g_mock_dock_pid = 0;
	ctx_free(&ctx);
	free(tool);
	free(calls);
	free(root);
	free(state);
}

static void
test_load_without_make_and_cli(const char *tmp)
{
	char *root, *state, *poison, *flag, *old_path, *new_path;
	char *call_bin, *inj_bin, *dy_path, *body, *out, *err;
	char md5[33], port[256], pid_s[32];
	struct rt_ctx ctx;
	pid_t dock = -1;
	char *sleep_argv[3] = { "/bin/sleep", "30", NULL };
	struct rt_io quiet = { "/dev/null", "/dev/null", "/dev/null", 0, 0 };
	char *load_names[1] = { "dock-tile" };

	root = pathf("%s/load-root", tmp);
	state = pathf("%s/load-state", tmp);
	poison = pathf("%s/poison", tmp);
	flag = pathf("%s/injected.flag", tmp);
	mkdir_p(root);
	mkdir_p(state);
	mkdir_p(poison);

	old_path = copy_string(getenv("PATH") ? getenv("PATH") : "/bin");
	new_path = pathf("%s:%s", poison, old_path);
	body = pathf("%s/make", poison);
	test_write_exec(body, "#!/bin/sh\necho POISON_MAKE >&2\nexit 99\n");
	free(body);
	CHECK(setenv("PATH", new_path, 1) == 0);

	CHECK(proc_spawn_io(sleep_argv, &quiet, &dock) == 0 && dock > 0);
	g_mock_dock_pid = dock;

	call_bin = pathf("%s/build/dock-call", root);
	inj_bin = pathf("%s/build/mak4-inject", root);
	dy_path = pathf("%s/build/dock-tile.dylib", root);

	body = pathf("#!/bin/sh\n"
	             "[ -f '%s' ] || exit 1\n"
	             "[ \"$2\" = ping ] && exit 0\n"
	             "echo \"$1:$2\"\n",
	             flag);
	test_write_exec(call_bin, body);
	free(body);

	body = pathf("#!/bin/sh\n"
	             "touch '%s'\n"
	             "exit 0\n",
	             flag);
	test_write_exec(inj_bin, body);
	free(body);

	ctx_init(&ctx, root, state);
	ctx.find_proc = mock_find_proc;
	ctx.proc_path = mock_proc_path;

	/* Missing dylib must fail cleanly without calling make */
	CHECK(runtime_load(&ctx, 1, load_names, "0", NULL, 0) == 0);

	/* Add dylib + old staged dylib; load should stage, inject, mark, prune
	 */
	test_write_text(dy_path, "fake-dock-tile-dylib-v2");
	CHECK(mak4_file_digest(dy_path, MAK4_MD5, md5) == 0);
	test_write_textf(state, "dock-tile-olddeadbeef.dylib", "old");
	CHECK(runtime_load(&ctx, 1, load_names, "0", NULL, 0) == 1);

	snprintf(pid_s, sizeof(pid_s), "%d", (int)dock);
	CHECK(runtime_loaded(&ctx, "dock-tile", pid_s, port, sizeof(port)));
	body = pathf("org.mak4.dock-tile-%s", md5);
	CHECK(!strcmp(port, body));
	free(body);
	body = pathf("dock-tile-%s.dylib", md5);
	CHECK(test_is_filef(state, body));
	free(body);
	CHECK(test_absentf(state, "dock-tile-olddeadbeef.dylib"));

	/* CLI positional & env-based forms */
	{
		char *a1[5] = { "mak4-runtime", root, state, "app",
		                "finder-preview" };
		char *a2[3] = { "mak4-runtime", "app", "dock-tile" };
		char *a3[6] = { "mak4-runtime", root,        state,
		                "loaded",       "dock-tile", pid_s };
		char *a4[9] = { "mak4-runtime", root,    state,
		                "load",         "--pid", pid_s,
		                "--dylib",      dy_path, "native-test" };

		CHECK(run_rt_fn_captured(NULL, NULL, 5, a1, &out, &err) == 0);
		CHECK(!strcmp(out, "Finder\n") && !*err);
		free(out);
		free(err);

		CHECK(run_rt_fn_captured(root, state, 3, a2, &out, &err) == 0);
		CHECK(!strcmp(out, "Dock\n") && !*err);
		free(out);
		free(err);

		CHECK(run_rt_fn_captured(NULL, NULL, 6, a3, &out, &err) == 0);
		CHECK(!strcmp(out, port) && !*err);
		free(out);
		free(err);

		CHECK(run_rt_fn_captured(NULL, NULL, 9, a4, &out, &err) == 0);
		free(out);
		free(err);
	}

	kill(dock, SIGTERM);
	proc_wait(dock);
	g_mock_dock_pid = 0;
	CHECK(setenv("PATH", old_path, 1) == 0);
	ctx_free(&ctx);
	free(old_path);
	free(new_path);
	free(call_bin);
	free(inj_bin);
	free(dy_path);
	free(root);
	free(state);
	free(poison);
	free(flag);
}

int
main(void)
{
	char tmp[PATH_MAX];

	test_mkdtemp(tmp, sizeof(tmp), "mak4-rt-test");
	test_mapping_and_digest(tmp);
	test_proc_helpers();
	test_tidy_and_unloaded_run(tmp);
	test_load_without_make_and_cli(tmp);
	test_rmtree(tmp);
	puts("PASS: runtime-ctl MD5, libproc, kqueue, tidy, load and CLI");
	return 0;
}
