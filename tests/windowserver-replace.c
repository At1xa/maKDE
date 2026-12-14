#include "helpers.h"
#include <sys/sysctl.h>

static char directory[PATH_MAX];
static char transcript[4096];
static size_t used;
static int spawn_calls;

static const char *
mapped(const char *path, char buffer[PATH_MAX])
{
	const char *prefix = "/Library/GPUBundles/poc-menubar";
	const char *wallpaper = "/Library/Apple/usr/lib/mak4";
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
	used += count;
	file = fixture_fopen(rep, "w");
	CHECK(file && fputs("PASS: fixture runtime\n", file) >= 0);
	CHECK(fclose(file) == 0);
	return result;
}

int mak4_write_text(const char *path, const char *text);
char *mak4_read_line(const char *path, int lineno);
void mak4_remove_tree(const char *path, int strict);
pid_t mak4_spawn(char *const argv[], int out_fd, int err_fd,
                 const char *chdir_to);

static int
fixture_write_text(const char *path, const char *text)
{
	char b[PATH_MAX];

	return mak4_write_text(mapped(path, b), text);
}

static char *
fixture_read_line(const char *path, int lineno)
{
	char b[PATH_MAX];

	return mak4_read_line(mapped(path, b), lineno);
}

static void
fixture_remove_tree(const char *path, int strict)
{
	char b[PATH_MAX];

	mak4_remove_tree(mapped(path, b), strict);
}

static pid_t
fixture_spawn(char *const arguments[], int out_fd, int err_fd,
              const char *chdir_to)
{
	char *child[] = { "/usr/bin/true", NULL };

	spawn_calls++;
	CHECK(!strcmp(arguments[0], "/fixture-injector"));
	CHECK(atoi(arguments[1]) == getpid());
	CHECK(strstr(arguments[2],
	             "/Library/GPUBundles/poc-menubar/runtime-") ||
	      strstr(arguments[2], "/Library/Apple/usr/lib/mak4/overview-"));
	CHECK(!arguments[3]);
	return mak4_spawn(child, out_fd, err_fd, chdir_to);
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
#define mak4_process_named fixture_process_named
#define rename fixture_rename
#define mak4_write_text fixture_write_text
#define mak4_read_line fixture_read_line
#define mak4_remove_tree fixture_remove_tree
#define mak4_spawn fixture_spawn
#define main windowserver_main
#include "../src/windowserver.c"
#undef main
#undef mak4_spawn
#undef mak4_remove_tree
#undef mak4_read_line
#undef mak4_write_text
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
	CHECK(!strcmp(transcript, commands));
	used = 0;
	transcript[0] = 0;
}

int
main(void)
{
	const char *retirement = "outputs-retire 41 46 51 48";
	const char *old = DEST "/runtime-old.dylib";
	const char *current = DEST "/runtime-new.dylib";
	char assets[PATH_MAX], missing[PATH_MAX], srcdir[PATH_MAX],
		runtime[PATH_MAX], result[PATH_MAX], *saved, *rep, stale[128];
	int before;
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

	test_mkdtemp(directory, sizeof(directory), "mak4-replay");
	snprintf(assets, sizeof(assets), "%s/panel", directory);
	CHECK(mkdir(assets, 0700) == 0);
	snprintf(result, sizeof(result), "%s/report", directory);
	report = result;
	ws = getpid();
	strcpy(injector, "/fixture-injector");
	record(retirement);
	for (i = 0; i < LEN(cases); i++) {
		const char *prev = (i == 1) ? current : old;

		CHECK(replace(cases[i].cmd, assets, current, prev) == 0);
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

	CHECK(replace("outputs-restore", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\toutputs-restore\n");
	CHECK(!record_for_pid(DEST "/outputs", ws));
	CHECK(load_wallpaper_into(DEST "/loaded", NULL, 0) == 0);

	snprintf(stale, sizeof(stale), "%d %s\n", (int)ws + 1, retirement);
	write_text(DEST "/outputs", stale);
	CHECK(replace("kawase-status", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tkawase-status\n");

	/* style-set / style-status / style-restore validation and replay */
	CHECK(valid_cmd("style-status"));
	CHECK(valid_cmd("style-restore"));
	CHECK(valid_cmd(
		"style-set {\"bg\":\"#292e33\",\"blur\":12,\"dark\":true}"));
	CHECK(!valid_cmd("style-set"));
	CHECK(!valid_cmd("style-set notjson"));
	CHECK(!valid_cmd("style-set {\"bg\":\"#000\"}\nextra"));
	CHECK(!valid_cmd("style-set {\"bg\":\"#000\"} trailing"));

	record("style-set {\"bg\":\"#292e33\",\"dark\":true}");
	CHECK(replace("style-status", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-set "
	       "{\"bg\":\"#292e33\",\"dark\":true}\n"
	       "runtime-new.request\tstyle-status\n");
	saved = record_for_pid(DEST "/style", ws);
	CHECK(saved &&
	      !strcmp(saved, "style-set {\"bg\":\"#292e33\",\"dark\":true}"));
	free(saved);

	CHECK(replace("style-set {\"bg\":\"#ffffff\"}", assets, current,
	              old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-set {\"bg\":\"#ffffff\"}\n");
	saved = record_for_pid(DEST "/style", ws);
	CHECK(saved && !strcmp(saved, "style-set {\"bg\":\"#ffffff\"}"));
	free(saved);

	CHECK(replace("style-restore", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-restore\n");
	CHECK(!record_for_pid(DEST "/style", ws));

	snprintf(stale, sizeof(stale), "%d style-set {\"bg\":\"#000\"}\n",
	         (int)ws + 1);
	write_text(DEST "/style", stale);
	CHECK(replace("style-status", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tstyle-status\n");

	/* Missing assets directory: replace() and run_one() for status/restore
	 */
	snprintf(missing, sizeof(missing), "%s/no-such-panel", directory);
	CHECK(replace("outputs-status", missing, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\toutputs-status\n");
	CHECK(replace("kawase-status", missing, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\tkawase-status\n");
	CHECK(replace("outputs-restore", missing, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	       "runtime-new.request\toutputs-restore\n");

	snprintf(srcdir, sizeof(srcdir), "%s/src", directory);
	CHECK(mkdir(srcdir, 0700) == 0);
	snprintf(runtime, sizeof(runtime), "%s/menubar.dylib", srcdir);
	write_text(runtime, "fixture-runtime\n");
	(void)fixture_unlink(DEST "/loaded");
	before = spawn_calls;
	CHECK(run_one("outputs-restore", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before);
	expect("");
	rep = read_text(result);
	CHECK(rep && strstr(rep, "PASS: Apple's menu bar"));
	free(rep);

	CHECK(run_one("kawase-off", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before);
	expect("");
	rep = read_text(result);
	CHECK(rep && strstr(rep, "PASS: Apple's menu bar"));
	free(rep);

	CHECK(run_one("style-restore", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before);
	expect("");
	rep = read_text(result);
	CHECK(rep && strstr(rep, "PASS: Apple's menu bar"));
	free(rep);

	CHECK(run_one("outputs-status", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before + 1);
	CHECK(strstr(transcript, ".request\toutputs-status\n") != NULL);
	used = 0;
	transcript[0] = 0;

	before = spawn_calls;
	CHECK(run_one("outputs-restore", runtime, missing, 0) == 0);
	CHECK(spawn_calls == before);
	CHECK(strstr(transcript, ".request\toutputs-restore\n") != NULL);
	used = 0;
	transcript[0] = 0;

	{
		int saved_err = dup(STDERR_FILENO);
		int devnull = open("/dev/null", O_WRONLY);
		int rc;

		CHECK(saved_err >= 0 && devnull >= 0);
		CHECK(dup2(devnull, STDERR_FILENO) >= 0);
		close(devnull);
		rc = run_one("kawase-on", runtime, missing, 0);
		CHECK(dup2(saved_err, STDERR_FILENO) >= 0);
		close(saved_err);
		CHECK(rc == 1);
	}

	mak4_remove_tree(directory, 0);
	puts("PASS: replacement replays exact retirement and style; restore "
	     "and "
	     "a new server do not");
	return 0;
}
