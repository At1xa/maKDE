#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(e) do { if (!(e)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
    exit(1); \
} } while (0)

static char directory[] = "/private/tmp/mak4-replay.XXXXXX";
static char transcript[4096];
static size_t used;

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

static FILE *
fixture_fopen(const char *path, const char *mode)
{
	char buffer[PATH_MAX];
	return fopen(mapped(path, buffer), mode);
}

static int
fixture_access(const char *path, int mode)
{
	char buffer[PATH_MAX];
	return access(mapped(path, buffer), mode);
}

static int
fixture_unlink(const char *path)
{
	char buffer[PATH_MAX];
	return unlink(mapped(path, buffer));
}

static int
fixture_mkdir(const char *path, mode_t mode)
{
	char buffer[PATH_MAX];
	return mkdir(mapped(path, buffer), mode);
}

static int
fixture_chown(const char *path, uid_t user, gid_t group)
{
	char buffer[PATH_MAX];
	(void)user;
	(void)group;
	return access(mapped(path, buffer), F_OK);
}

static int
fixture_chmod(const char *path, mode_t mode)
{
	char buffer[PATH_MAX];
	return chmod(mapped(path, buffer), mode);
}

static DIR *
fixture_opendir(const char *path)
{
	char buffer[PATH_MAX];
	return opendir(mapped(path, buffer));
}

static int
fixture_stat(const char *path, struct stat *st)
{
	char buffer[PATH_MAX];
	return stat(mapped(path, buffer), st);
}

static int
fixture_lstat(const char *path, struct stat *st)
{
	char buffer[PATH_MAX];
	return lstat(mapped(path, buffer), st);
}

static int
fixture_open(const char *path, int flags, ...)
{
	char buffer[PATH_MAX];
	va_list arguments;
	int mode;

	if (flags & O_CREAT) {
		va_start(arguments, flags);
		mode = va_arg(arguments, int);
		va_end(arguments);
		return open(mapped(path, buffer), flags, mode);
	}
	return open(mapped(path, buffer), flags);
}

static int
fixture_fchown(int fd, uid_t uid, gid_t gid)
{
	CHECK(fd >= 0 && uid == 0 && gid == 0);
	return 0;
}

static int
fixture_sysctl(int *mib, u_int count, void *old, size_t *size,
    void *new, size_t newsize)
{
	struct kinfo_proc process = {0};

	CHECK(count == 3 && mib[2] == KERN_PROC_ALL);
	CHECK(!new && !newsize);
	if (old) {
		CHECK(*size >= sizeof(process));
		strcpy(process.kp_proc.p_comm, "WindowManager");
		process.kp_proc.p_pid = getpid();
		memcpy(old, &process, sizeof(process));
	}
	*size = sizeof(process);
	return 0;
}

static int
fixture_nftw(const char *path,
    int (*callback)(const char *, const struct stat *, int, struct FTW *),
    int descriptors, int flags)
{
	char buffer[PATH_MAX];
	return nftw(mapped(path, buffer), callback, descriptors, flags);
}

static int
fixture_rename(const char *from, const char *to)
{
	char a[PATH_MAX], b[PATH_MAX], token[128], command[256];
	char report[PATH_MAX];
	FILE *file;
	int count, result;

	result = rename(mapped(from, a), mapped(to, b));
	if (result || strlen(to) < 8 ||
	    strcmp(to + strlen(to) - 8, ".request"))
		return result;
	file = fixture_fopen(to, "r");
	CHECK(file && fgets(token, sizeof(token), file));
	CHECK(fgets(command, sizeof(command), file));
	CHECK(fgets(report, sizeof(report), file));
	CHECK(fclose(file) == 0);
	command[strcspn(command, "\n")] = 0;
	report[strcspn(report, "\n")] = 0;
	count = snprintf(transcript + used, sizeof(transcript) - used,
	    "%s\t%s\n", strrchr(to, '/') + 1, command);
	CHECK(count > 0 && (size_t)count < sizeof(transcript) - used);
	used += count;
	file = fixture_fopen(report, "w");
	CHECK(file && fputs("PASS: fixture runtime\n", file) >= 0);
	CHECK(fclose(file) == 0);
	return result;
}

static int
fixture_spawn(pid_t *pid, const char *program,
    const posix_spawn_file_actions_t *actions,
    const posix_spawnattr_t *attributes,
    char *const arguments[], char *const environment[])
{
	char *child[] = {"/usr/bin/true", NULL};

	CHECK(!strcmp(program, "/fixture-injector"));
	CHECK(atoi(arguments[1]) == getpid());
	CHECK(strstr(arguments[2], "/runtime-new.dylib") ||
	    strstr(arguments[2], "/Library/Apple/usr/lib/mak4/overview-"));
	CHECK(!arguments[3]);
	return posix_spawn(pid, child[0], actions, attributes, child,
	    environment);
}

#define fopen fixture_fopen
#define access fixture_access
#define unlink fixture_unlink
#define mkdir fixture_mkdir
#define chown fixture_chown
#define chmod fixture_chmod
#define opendir fixture_opendir
#define stat(path, st) fixture_stat(path, st)
#define lstat fixture_lstat
#define open fixture_open
#define fchown fixture_fchown
#define sysctl fixture_sysctl
#define nftw fixture_nftw
#define rename fixture_rename
#define posix_spawn fixture_spawn
#define main windowserver_main
#include "../src/windowserver.c"
#undef main
#undef posix_spawn
#undef rename
#undef nftw
#undef open
#undef lstat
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
	char assets[PATH_MAX], result[PATH_MAX], *saved, stale[128];

	CHECK(mkdtemp(directory));
	snprintf(assets, sizeof(assets), "%s/panel", directory);
	CHECK(mkdir(assets, 0700) == 0);
	snprintf(result, sizeof(result), "%s/report", directory);
	report = result;
	ws = getpid();
	strcpy(injector, "/fixture-injector");
	record(retirement);
	CHECK(replace("kawase-status", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	    "runtime-new.request\toutputs-retire 41 46 51 48\n"
	    "runtime-new.request\tkawase-status\n");
	saved = record_for(DEST "/outputs");
	CHECK(saved && !strcmp(saved, retirement));
	free(saved);
	saved = record_for(DEST "/loaded");
	CHECK(saved && !strcmp(saved, current));
	free(saved);

	CHECK(replace("kawase-status", assets, current, current) == 0);
	expect("runtime-new.request\tkawase-status\n");
	CHECK(replace("outputs-status", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	    "runtime-new.request\toutputs-retire 41 46 51 48\n"
	    "runtime-new.request\toutputs-status\n");
	CHECK(replace("outputs-trace", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	    "runtime-new.request\toutputs-retire 41 46 51 48\n"
	    "runtime-new.request\toutputs-trace\n");
	CHECK(replace("outputs-retire 10 20 30 48", assets, current,
	    old) == 0);
	expect("runtime-old.request\tretire\n"
	    "runtime-new.request\toutputs-retire 10 20 30 48\n");
	saved = record_for(DEST "/outputs");
	CHECK(saved && !strcmp(saved, "outputs-retire 10 20 30 48"));
	free(saved);

	CHECK(replace("outputs-restore", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	    "runtime-new.request\toutputs-restore\n");
	CHECK(!record_for(DEST "/outputs"));
	CHECK(load_wallpaper(DEST "/loaded") == 0);

	snprintf(stale, sizeof(stale), "%d %s\n", (int)ws + 1, retirement);
	write_text(DEST "/outputs", stale);
	CHECK(replace("kawase-status", assets, current, old) == 0);
	expect("runtime-old.request\tretire\n"
	    "runtime-new.request\tkawase-status\n");
	CHECK(nftw(directory, unlink_entry, 16, FTW_DEPTH | FTW_PHYS) == 0);
	puts("PASS: replacement replays exact retirement; restore and "
	    "a new server do not");
	return 0;
}
