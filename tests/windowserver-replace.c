#include "helpers.h"
#include <sys/sysctl.h>

static char directory[PATH_MAX];
static char transcript[8192];
static size_t used;
static int spawn_calls, wait_calls;
static pid_t last_spawn_pid;
static int next_spawn_fail, next_wait_rc, fail_retire_req;
static const char *next_spawn_out, *next_spawn_err;

static const char *
mapped(const char *path, char buffer[PATH_MAX])
{
	const char *prefix = "/Library/GPUBundles/poc-menubar";
	const char *wallpaper = "/Library/Apple/usr/lib/makde";
	size_t length = strlen(prefix);

	if (!strncmp(path, wallpaper, strlen(wallpaper))) {
		CHECK(snprintf(buffer, PATH_MAX, "%s/wallpaper%s", directory,
		               path + strlen(wallpaper)) < PATH_MAX);
		return buffer;
	}
	if (!strncmp(path, prefix, length)) {
		CHECK(path[length] == '/' || !path[length]);
		CHECK(snprintf(buffer, PATH_MAX, "%s%s", directory,
		               path + length) < PATH_MAX);
		return buffer;
	}
	CHECK(!strncmp(path, directory, strlen(directory)));
	return path;
}

#define MAP1(rt, fn, t1)                            \
        static rt fixture_##fn(const char *p, t1 a) \
        {                                           \
                char b[PATH_MAX];                   \
                return fn(mapped(p, b), a);         \
        }
MAP1(FILE *, fopen, const char *)
MAP1(int, access, int)
MAP1(int, mkdir, mode_t)
MAP1(int, chmod, mode_t)
MAP1(int, stat, struct stat *)

static int
fixture_unlink(const char *p)
{
	char b[PATH_MAX];

	return unlink(mapped(p, b));
}

static DIR *
fixture_opendir(const char *p)
{
	char b[PATH_MAX];

	return opendir(mapped(p, b));
}

static int
fixture_chown(const char *path, uid_t user, gid_t group)
{
	char b[PATH_MAX];

	(void)user;
	(void)group;
	return access(mapped(path, b), F_OK);
}

static int
fixture_open(const char *path, int flags, ...)
{
	char b[PATH_MAX];
	va_list arguments;
	int mode;

	if (flags & O_CREAT) {
		va_start(arguments, flags);
		mode = va_arg(arguments, int);
		va_end(arguments);
		return open(mapped(path, b), flags, mode);
	}
	return open(mapped(path, b), flags);
}

static int
fixture_fchown(int fd, uid_t uid, gid_t gid)
{
	CHECK(fd >= 0 && uid == 0 && gid == 0);
	return 0;
}

static int
fixture_process_named(const char *name)
{
	CHECK(!strcmp(name, "WindowManager"));
	return getpid();
}

static int
fixture_rename(const char *from, const char *to)
{
	char a[PATH_MAX], b[PATH_MAX], token[128], command[256], rep[PATH_MAX];
	const char *reply_text;
	FILE *file;
	int count, result;

	result = rename(mapped(from, a), mapped(to, b));
	if (result || strlen(to) < 8 ||
	    strcmp(to + strlen(to) - 8, ".request"))
		return result;
	file = fixture_fopen(to, "r");
	CHECK(file && fgets(token, sizeof(token), file));
	CHECK(fgets(command, sizeof(command), file));
	CHECK(fgets(rep, sizeof(rep), file));
	CHECK(fclose(file) == 0);
	command[strcspn(command, "\n")] = 0;
	rep[strcspn(rep, "\n")] = 0;
	count = snprintf(transcript + used, sizeof(transcript) - used,
	                 "%s\t%s\n", strrchr(to, '/') + 1, command);
	CHECK(count > 0 && (size_t)count < sizeof(transcript) - used);
	used += (size_t)count;
	reply_text = (fail_retire_req && !strcmp(command, "retire")) ?
	                     "ERROR: busy\n" :
	                     "PASS: fixture runtime\n";
	file = fixture_fopen(rep, "w");
	CHECK(file && fputs(reply_text, file) >= 0);
	CHECK(fclose(file) == 0);
	return result;
}

int mkd_write_text(const char *path, const char *text);
char *mkd_read_line(const char *path, int lineno);
void mkd_remove_tree(const char *path, int strict);
pid_t mkd_spawn(char *const argv[], int out_fd, int err_fd,
                const char *chdir_to);
int mkd_wait(pid_t pid, long *maxrss);

static int
fixture_write_text(const char *path, const char *text)
{
	char b[PATH_MAX];

	return mkd_write_text(mapped(path, b), text);
}

static char *
fixture_read_line(const char *path, int lineno)
{
	char b[PATH_MAX];

	return mkd_read_line(mapped(path, b), lineno);
}

static pid_t
fixture_spawn(char *const arguments[], int out_fd, int err_fd,
              const char *chdir_to)
{
	(void)chdir_to;
	spawn_calls++;
	CHECK(!strcmp(arguments[0], "/fixture-injector"));
	if (!strcmp(arguments[1], "--call")) {
		CHECK(!strcmp(arguments[2], "--existing"));
		CHECK(atoi(arguments[3]) == getpid());
		CHECK(strstr(arguments[4],
		             "/Library/GPUBundles/poc-menubar/runtime-") ||
		      strstr(arguments[4],
		             "/Library/Apple/usr/lib/makde/overview-"));
	} else {
		CHECK(atoi(arguments[1]) == getpid());
		CHECK(strstr(arguments[2],
		             "/Library/GPUBundles/poc-menubar/runtime-") ||
		      strstr(arguments[2],
		             "/Library/Apple/usr/lib/makde/overview-"));
		CHECK(!arguments[3]);
	}
	if (next_spawn_out && out_fd >= 0)
		CHECK(write(out_fd, next_spawn_out, strlen(next_spawn_out)) ==
		      (ssize_t)strlen(next_spawn_out));
	if (next_spawn_err && err_fd >= 0)
		CHECK(write(err_fd, next_spawn_err, strlen(next_spawn_err)) ==
		      (ssize_t)strlen(next_spawn_err));
	if (next_spawn_fail)
		return -1;
	last_spawn_pid = (pid_t)(400000 + spawn_calls);
	return last_spawn_pid;
}

static int
fixture_wait(pid_t pid, long *maxrss)
{
	wait_calls++;
	CHECK(pid == last_spawn_pid);
	if (maxrss)
		*maxrss = 0;
	return next_wait_rc;
}

static int
fixture_write_atomic(const char *path, const void *buf, size_t len,
                     unsigned mode)
{
	char tmp[PATH_MAX];
	int fd, rc;
	(void)mode;
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	if ((fd = fixture_open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
		return -1;
	rc = write(fd, buf, len) == (ssize_t)len ? 0 : -1;
	close(fd);
	return rc ? rc : fixture_rename(tmp, path);
}

#define fopen fixture_fopen
#define access fixture_access
#define unlink fixture_unlink
#define mkdir fixture_mkdir
#define chown fixture_chown
#define chmod fixture_chmod
#define opendir fixture_opendir
#define stat(path, st) fixture_stat(path, st)
#define open fixture_open
#define fchown fixture_fchown
#define mkd_process_named fixture_process_named
#define rename fixture_rename
#define mkd_write_text fixture_write_text
#define mkd_write_atomic fixture_write_atomic
#define mkd_read_line fixture_read_line
#define mkd_spawn fixture_spawn
#define mkd_wait fixture_wait
#define argv0 ws_test_argv0
#define main windowserver_main
#include "../src/windowserver.c"
#undef main
#undef argv0
#undef mkd_wait
#undef mkd_spawn
#undef mkd_read_line
#undef mkd_write_atomic
#undef mkd_write_text
#undef rename
#undef fchown
#undef open
#undef stat
#undef opendir
#undef unlink
#undef mkdir
#undef chown
#undef chmod
#undef access
#undef fopen

static void
expect(const char *commands)
{
	CHECKF(!strcmp(transcript, commands),
	       "transcript mismatch:\nexpected:\n%s\nactual:\n%s", commands,
	       transcript);
	used = 0;
	transcript[0] = 0;
}

static void
test_valid_cmd_matrix(void)
{
	static const char *const good[] = {
		"overview-load",
		"overview-unload",
		"overview-status",
		"overview-tiling-status",
		"retire",
		"outputs-restore",
		"outputs-status",
		"outputs-trace",
		"track-status",
		"kawase-on",
		"kawase-passive",
		"kawase-off",
		"kawase-status",
		"kawase-trace",
		"style-restore",
		"style-status",
		"kawase-on 7 1700 3 450 600",
		"kawase-passive 15 200 5",
		"outputs-retire 41 46 51 48",
		"outputs-retire 41 46 51 48 0 1440 900",
		"outputs-retire 41 46 51 48 0 1440 900 1",
		"overview-tiling 48 0",
		"overview-tiling 0 48 1",
		"style-set {\"bg\":\"#292e33\",\"blur\":12,\"dark\":true}",
		"style-set \t{\"a\":[1,{\"b\":\"x\\\"\"}]}\t ",
	};
	static const char *const bad[] = {
		"",
		"unknown",
		"kawase-on ",
		"kawase-on 1 2",
		"kawase-on 100 1 1 1 1",
		"outputs-retire 1 2 3",
		"outputs-retire 1 2 3 4 5",
		"overview-tiling 48",
		"overview-tiling 48 0 12",
		"style-set",
		"style-set notjson",
		"style-set []",
		"style-set {\"bg\":\"#000\"}\nextra",
		"style-set {\"bg\":\"#000\"} trailing",
		"style-set {\"bg\":\"#000\"",
		"style-set {\"a\":[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]}",
	};
	char huge[960];
	size_t i;

	for (i = 0; i < TEST_LEN(good); i++)
		CHECKF(valid_cmd(good[i]), "rejected valid cmd: %s", good[i]);
	for (i = 0; i < TEST_LEN(bad); i++)
		CHECKF(!valid_cmd(bad[i]), "accepted bad cmd: %s", bad[i]);

	/* Length >= 900 rejected by valid_json_obj. */
	memset(huge, 'a', sizeof(huge));
	memcpy(huge, "style-set {\"k\":\"", 16);
	memcpy(huge + 920, "\"}", 3);
	CHECK(!valid_cmd(huge));
}

static void
test_replace_and_run_matrix(const char *assets, const char *missing,
                            const char *runtime, const char *result)
{
	const char *old = DEST "/runtime-old.dylib";
	const char *current = DEST "/runtime-new.dylib";
	const char *ret_cmd = "outputs-retire 41 46 51 48";
	const char *kaw_cmd = "kawase-on 7 1700 3 450 600";
	const char *sty_cmd = "style-set {\"bg\":\"#292e33\",\"dark\":true}";
	char stale[128], ov_src[PATH_MAX], *saved, *rep;
	int before, rc;

	/* Combined kawase + outputs replay, then retire-failure fallback. */
	(void)fixture_unlink(DEST "/kawase");
	(void)fixture_unlink(DEST "/outputs");
	(void)fixture_unlink(DEST "/style");
	record(kaw_cmd);
	record(ret_cmd);
	CHECK(replace("outputs-status", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tkawase-on 7 1700 3 450 600\n"
	       "runtime-new.request\toutputs-retire 41 46 51 48\n"
	       "runtime-new.request\toutputs-status\n");

	/* When retire returns ERROR, replace falls back to full restore on
	 * old runtime before replaying recorded state on new runtime. */
	fail_retire_req = 1;
	CHECK(replace("kawase-status", current, old) == 0);
	fail_retire_req = 0;
	expect("runtime-old.request\tretire\n"
	       "runtime-old.request\trestore\n"
	       "runtime-old.request\tkawase-off\n"
	       "runtime-old.request\toutputs-restore\n"
	       "runtime-old.request\tstyle-restore\n"
	       "runtime-new.request\tkawase-on 7 1700 3 450 600\n"
	       "runtime-new.request\toutputs-retire 41 46 51 48\n"
	       "runtime-new.request\tkawase-status\n");

	/* outputs-retire suppresses replaying old outputs & style, keeps
	 * kawase. */
	record(sty_cmd);
	CHECK(replace("outputs-retire 10 20 30 48", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tkawase-on 7 1700 3 450 600\n"
	       "runtime-new.request\toutputs-retire 10 20 30 48\n");
	CHECK(!record_for_pid(DEST "/style", ws));
	saved = record_for_pid(DEST "/outputs", ws);
	CHECK(saved && !strcmp(saved, "outputs-retire 10 20 30 48"));
	free(saved);

	/* Clean state for run_one() matrix across missing/present assets &
	 * loaded/stale PID. */
	(void)fixture_unlink(DEST "/kawase");
	(void)fixture_unlink(DEST "/outputs");
	(void)fixture_unlink(DEST "/style");
	(void)fixture_unlink(DEST "/loaded");

	/* Missing assets + no loaded: restore cmds succeed without spawn. */
	before = spawn_calls;
	CHECK(run_one("outputs-restore", runtime, missing, 0) == 0);
	CHECK(run_one("kawase-off", runtime, missing, 0) == 0);
	CHECK(run_one("style-restore", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before);
	expect("");
	rep = read_text(result);
	CHECK(rep && strstr(rep, "PASS: Apple's menu bar"));
	free(rep);

	/* Missing assets + no loaded + retire: fails cleanly (not loaded). */
	CHECK(run_one("retire", runtime, missing, 0) == 1);
	CHECK(spawn_calls == before);
	rep = read_text(result);
	CHECK(rep && strstr(rep, "not loaded in this WindowServer"));
	free(rep);

	/* Stale PID in DEST/loaded ignored -> loads runtime fresh. */
	snprintf(stale, sizeof(stale), "%d %s\n", (int)ws + 1, old);
	write_text(DEST "/loaded", stale);
	CHECK(run_one("outputs-status", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before + 1);
	CHECK(strstr(transcript, ".request\toutputs-status\n") != NULL);
	used = 0;
	transcript[0] = 0;

	/* Already loaded -> reuses without spawning. */
	before = spawn_calls;
	CHECK(run_one("outputs-restore", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before);
	CHECK(strstr(transcript, ".request\toutputs-restore\n") != NULL);
	used = 0;
	transcript[0] = 0;

	/* Present assets (pieces.tsv): kawase-on succeeds. */
	test_write_textf(assets, "pieces.tsv", "top 1 1\n");
	CHECK(run_one("kawase-on", runtime, assets, 0) == 0);
	CHECK(strstr(transcript, ".request\tkawase-on\n") != NULL);
	used = 0;
	transcript[0] = 0;

	/* Spawn failure (injector exits non-zero) produces clean ERROR. */
	(void)fixture_unlink(DEST "/loaded");
	next_wait_rc = 1;
	next_spawn_err = "mock inject denied";
	CHECK(run_one("outputs-status", runtime, missing, 0) == 1);
	next_wait_rc = 0;
	next_spawn_err = NULL;
	rep = read_text(result);
	CHECK(rep && strstr(rep, "ERROR: native WindowServer loading failed"));
	free(rep);

	/* Missing runtime fails with rc == 1; assets dir is not required for
	 * kawase-on (style-set stages its own assets directory). */
	{
		int saved_err = dup(STDERR_FILENO);
		int devnull = open("/dev/null", O_WRONLY);

		CHECK(saved_err >= 0 && devnull >= 0);
		CHECK(dup2(devnull, STDERR_FILENO) >= 0);
		close(devnull);
		rc = run_one("kawase-on", missing, assets, 0);
		CHECK(dup2(saved_err, STDERR_FILENO) >= 0);
		close(saved_err);
		CHECK(rc == 1);
	}

	/* Overview commands via stubbed mkd_spawn/mkd_wait (zero execs). */
	(void)fixture_unlink(WD "/loaded");
	CHECK(run_one("overview-status", runtime, assets, 0) == 0);
	rep = read_text(result);
	CHECK(rep && strstr(rep, "HALT: Overview native fade"));
	free(rep);

	overview_dylib_path(runtime, ov_src);
	write_text(ov_src, "fixture-overview\n");
	next_spawn_out = "PASS: overview active\n";
	CHECK(run_one("overview-load", runtime, assets, 0) == 0);
	rep = read_text(result);
	CHECK(rep && strstr(rep, "PASS: overview active"));
	free(rep);
	CHECK(run_one("overview-status", runtime, assets, 0) == 0);
	CHECK(run_one("overview-unload", runtime, assets, 0) == 0);
	next_spawn_out = NULL;
}

int
test_windowserver_replace(void)
{
	const char *retirement = "outputs-retire 41 46 51 48";
	const char *old = DEST "/runtime-old.dylib";
	const char *current = DEST "/runtime-new.dylib";
	char assets[PATH_MAX], missing[PATH_MAX], srcdir[PATH_MAX],
		runtime[PATH_MAX], result[PATH_MAX], *saved, stale[128];
	static const struct {
		const char *cmd, *from, *want;
	} cases[] = {
		{ "kawase-status", NULL,
		  "runtime-old.request\tretire\n"
		  "runtime-new.request\toutputs-retire 41 46 51 48\n"
		  "runtime-new.request\tkawase-status\n" },
		{ "kawase-status", NULL,
		  "runtime-new.request\tkawase-status\n" },
		{ "outputs-status", NULL,
		  "runtime-old.request\tretire\n"
		  "runtime-new.request\toutputs-retire 41 46 51 48\n"
		  "runtime-new.request\toutputs-status\n" },
		{ "outputs-trace", NULL,
		  "runtime-old.request\tretire\n"
		  "runtime-new.request\toutputs-retire 41 46 51 48\n"
		  "runtime-new.request\toutputs-trace\n" },
		{ "outputs-retire 10 20 30 48", NULL,
		  "runtime-old.request\tretire\n"
		  "runtime-new.request\toutputs-retire 10 20 30 48\n" },
	};
	size_t i;

	test_valid_cmd_matrix();
	test_mkdtemp(directory, sizeof(directory), "mkd-replay");
	snprintf(assets, sizeof(assets), "%s/panel", directory);
	CHECK(mkdir(assets, 0700) == 0);
	snprintf(result, sizeof(result), "%s/report", directory);
	report = result;
	ws = getpid();
	strcpy(injector, "/fixture-injector");
	record(retirement);
	for (i = 0; i < LEN(cases); i++) {
		const char *prev = (i == 1) ? current : old;

		CHECK(replace(cases[i].cmd, current, prev) == 0);
		expect(cases[i].want);
		if (i == 0) {
			saved = record_for_pid(DEST "/outputs", ws);
			CHECK(saved && !strcmp(saved, retirement));
			free(saved);
			saved = record_for_pid(DEST "/loaded", ws);
			CHECK(saved && !strcmp(saved, current));
			free(saved);
		}
	}
	saved = record_for_pid(DEST "/outputs", ws);
	CHECK(saved && !strcmp(saved, "outputs-retire 10 20 30 48"));
	free(saved);

	CHECK(replace("outputs-restore", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\toutputs-restore\n");
	CHECK(!record_for_pid(DEST "/outputs", ws));
	CHECK(load_wallpaper_into(DEST "/loaded", NULL, 0) == 0);

	snprintf(stale, sizeof(stale), "%d %s\n", (int)ws + 1, retirement);
	write_text(DEST "/outputs", stale);
	CHECK(replace("kawase-status", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tkawase-status\n");

	record("style-set {\"bg\":\"#292e33\",\"dark\":true}");
	CHECK(replace("style-status", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-set "
	       "{\"bg\":\"#292e33\",\"dark\":true}\n"
	       "runtime-new.request\tstyle-status\n");
	saved = record_for_pid(DEST "/style", ws);
	CHECK(saved &&
	      !strcmp(saved, "style-set {\"bg\":\"#292e33\",\"dark\":true}"));
	free(saved);

	CHECK(replace("style-set {\"bg\":\"#ffffff\"}", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-set {\"bg\":\"#ffffff\"}\n");
	saved = record_for_pid(DEST "/style", ws);
	CHECK(saved && !strcmp(saved, "style-set {\"bg\":\"#ffffff\"}"));
	free(saved);

	CHECK(replace("style-restore", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-restore\n");
	CHECK(!record_for_pid(DEST "/style", ws));

	snprintf(stale, sizeof(stale), "%d style-set {\"bg\":\"#000\"}\n",
	         (int)ws + 1);
	write_text(DEST "/style", stale);
	CHECK(replace("style-status", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-status\n");

	snprintf(missing, sizeof(missing), "%s/no-such-panel", directory);
	CHECK(replace("outputs-status", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\toutputs-status\n");
	CHECK(replace("kawase-status", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tkawase-status\n");
	CHECK(replace("outputs-restore", current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\toutputs-restore\n");

	snprintf(srcdir, sizeof(srcdir), "%s/src", directory);
	CHECK(mkdir(srcdir, 0700) == 0);
	snprintf(runtime, sizeof(runtime), "%s/menubar.dylib", srcdir);
	write_text(runtime, "fixture-runtime\n");
	test_replace_and_run_matrix(assets, missing, runtime, result);
	CHECK(spawn_calls == wait_calls && spawn_calls > 0);

	mkd_remove_tree(directory, 0);
	puts("PASS: stubbed windowserver replacement, state matrix, "
	     "valid_cmd bounds and overview handoff");
	return 0;
}
