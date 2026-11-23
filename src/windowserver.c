/*
 * mak4-windowserver: run one command in mak4's WindowServer runtime.
 *
 *   mak4-windowserver COMMAND RUNTIME.dylib ASSET_DIR REPORT
 *
 * Runs as root (through mak4-root). The runtime and its panel pieces are
 * staged where WindowServer's sandbox may map and read them, loaded by
 * mak4-inject without pausing WindowServer, and driven through the runtime's
 * request file (src/menubar/runtime.c). REPORT receives PASS/ERROR lines.
 */
#include <sys/event.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>

#include <CommonCrypto/CommonDigest.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <regex.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "util.h"
#include "digest.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
/* com.apple.WindowServer.sb allows file-map-executable under GPUBundles. */
#define DEST   "/Library/GPUBundles/poc-menubar"
#define WALLPAPER_DEST "/Library/Apple/usr/lib/mak4"
#define LLDB   "/Library/Developer/CommandLineTools/usr/bin/lldb"

extern char **environ;

char *argv0 = "mak4-windowserver";

static const char *verbs[] = {
	"overview-load", "overview-unload", "overview-status",
	"retire",
	"outputs-restore", "outputs-status", "outputs-trace", "track-status",
	"kawase-on", "kawase-passive", "kawase-off", "kawase-status",
	"kawase-trace",
};

static const char *patterns[] = {
	"^kawase-(on|passive) [0-9]{1,2} [0-9]{3} [0-9]{1,2}$",
	"^outputs-retire [0-9]{1,3} [0-9]{1,3} [0-9]{1,3} [0-9]{1,3}$",
};

static pid_t ws;
static const char *report;
static char injector[PATH_MAX];

static int
valid_command(const char *cmd)
{
	regex_t re;
	size_t i;
	int match;

	for (i = 0; i < LEN(verbs); i++)
		if (!strcmp(cmd, verbs[i]))
			return 1;
	for (i = 0; i < LEN(patterns); i++) {
		if (regcomp(&re, patterns[i], REG_EXTENDED | REG_NOSUB))
			die("regcomp: %s", patterns[i]);
		match = !regexec(&re, cmd, 0, NULL, 0);
		regfree(&re);
		if (match)
			return 1;
	}
	return 0;
}

static int
safe_path(const char *p)
{
	const char *c;

	if (p[0] != '/' || !p[1] || strstr(p, ".."))
		return 0;
	for (c = p; *c; c++)
		if (!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZ"
		            "abcdefghijklmnopqrstuvwxyz0123456789._/ -", *c))
			return 0;
	return 1;
}

static int
starts(const char *s, const char *prefix)
{
	return !strncmp(s, prefix, strlen(prefix));
}

static pid_t
windowserver_pid(void)
{
	return mak4_process_named("WindowServer");
}

static void
write_text(const char *path, const char *text)
{
	FILE *fp;

	if (!(fp = fopen(path, "w")) || fputs(text, fp) < 0 || fclose(fp))
		die("write %s:", path);
}

static void
fail(const char *msg)
{
	FILE *fp;

	if ((fp = fopen(report, "w"))) {
		fprintf(fp, "ERROR: %s\n", msg);
		fclose(fp);
	}
}

/* The first line of PATH without its newline, or NULL. */
static char *
first_line(const char *path)
{
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	FILE *fp;

	if (!(fp = fopen(path, "r")))
		return NULL;
	n = getline(&line, &cap, fp);
	fclose(fp);
	if (n <= 0) {
		free(line);
		return NULL;
	}
	if (line[n - 1] == '\n')
		line[n - 1] = '\0';
	return line;
}

static int
has_error(const char *path)
{
	char *line = NULL;
	size_t cap = 0;
	int found = 0;
	FILE *fp;

	if (!(fp = fopen(path, "r")))
		return 1;
	while (!found && getline(&line, &cap, fp) > 0)
		found = starts(line, "ERROR:");
	free(line);
	fclose(fp);
	return found;
}

/* The first 16 hex digits of PATH's SHA-256 name each runtime build. */
static void
fingerprint(const char *path, char out[17])
{
	char hex[65];

	if (mak4_file_digest(path, MAK4_SHA256, hex) < 0)
		die("hash %s:", path);
	memcpy(out, hex, 16);
	out[16] = '\0';
}

/* Written to a temporary beside DST, then renamed: owned by root:wheel. */
static void
copy_file(const char *src, const char *dst, mode_t mode)
{
	char buf[65536], tmp[PATH_MAX];
	ssize_t n;
	int in, out;

	snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
	if ((in = open(src, O_RDONLY)) < 0)
		die("open %s:", src);
	unlink(tmp);
	if ((out = open(tmp, O_WRONLY | O_CREAT | O_EXCL, mode)) < 0)
		die("create %s:", tmp);
	while ((n = read(in, buf, sizeof(buf))) != 0) {
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 || write(out, buf, n) != n)
			die("copy %s:", src);
	}
	if (fchown(out, 0, 0) < 0 || fchmod(out, mode) < 0 || close(out) < 0)
		die("install %s:", dst);
	close(in);
	if (rename(tmp, dst) < 0)
		die("rename %s:", dst);
}

static void
make_dir(const char *path)
{
	if (mkdir(path, 0755) < 0 && errno != EEXIST)
		die("mkdir %s:", path);
	if (chown(path, 0, 0) < 0 || chmod(path, 0755) < 0)
		die("install %s:", path);
}

static int
same_file(const char *a, const char *b)
{
	char x[65536], y[65536];
	ssize_t n, m;
	int fa, fb, same = 0;

	if ((fa = open(a, O_RDONLY)) < 0)
		return 0;
	if ((fb = open(b, O_RDONLY)) < 0) {
		close(fa);
		return 0;
	}
	for (;;) {
		n = read(fa, x, sizeof(x));
		m = read(fb, y, sizeof(y));
		if (n < 0 || n != m || memcmp(x, y, n))
			break;
		if (n == 0) {
			same = 1;
			break;
		}
	}
	close(fa);
	close(fb);
	return same;
}

static int
entries(const char *dir)
{
	struct dirent *e;
	DIR *d;
	int n = 0;

	if (!(d = opendir(dir)))
		return -1;
	while ((e = readdir(d)))
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
			n++;
	closedir(d);
	return n;
}

static int
same_tree(const char *a, const char *b)
{
	char pa[PATH_MAX], pb[PATH_MAX];
	struct stat sa, sb;
	struct dirent *e;
	DIR *d;
	int n = 0, same = 1;

	if (!(d = opendir(a)))
		return 0;
	while (same && (e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		n++;
		snprintf(pa, sizeof(pa), "%s/%s", a, e->d_name);
		snprintf(pb, sizeof(pb), "%s/%s", b, e->d_name);
		if (stat(pa, &sa) < 0 || lstat(pb, &sb) < 0)
			same = 0;
		else if (S_ISDIR(sa.st_mode))
			same = S_ISDIR(sb.st_mode) && same_tree(pa, pb);
		else
			same = S_ISREG(sb.st_mode) &&
			       sa.st_size == sb.st_size && same_file(pa, pb);
	}
	closedir(d);
	return same && entries(b) == n;
}

static void
copy_tree(const char *src, const char *dst)
{
	char ps[PATH_MAX], pd[PATH_MAX];
	struct stat st;
	struct dirent *e;
	DIR *d;

	make_dir(dst);
	if (!(d = opendir(src)))
		die("open %s:", src);
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		snprintf(ps, sizeof(ps), "%s/%s", src, e->d_name);
		snprintf(pd, sizeof(pd), "%s/%s", dst, e->d_name);
		if (stat(ps, &st) < 0)
			die("stat %s:", ps);
		if (S_ISDIR(st.st_mode))
			copy_tree(ps, pd);
		else
			copy_file(ps, pd, 0644);
	}
	closedir(d);
}

static int
unlink_entry(const char *path, const struct stat *st, int type,
             struct FTW *ftw)
{
	(void)st;
	(void)ftw;
	return type == FTW_DP ? rmdir(path) : unlink(path);
}

static void
sync_assets(const char *assets)
{
	/* Earlier installs named the copy after its theme. */
	if (nftw(DEST "/oxygen", unlink_entry, 16, FTW_DEPTH | FTW_PHYS) < 0 &&
	    errno != ENOENT)
		die("remove " DEST "/oxygen:");
	if (same_tree(assets, DEST "/panel"))
		return;
	if (nftw(DEST "/panel", unlink_entry, 16, FTW_DEPTH | FTW_PHYS) < 0 &&
	    errno != ENOENT)
		die("remove " DEST "/panel:");
	copy_tree(assets, DEST "/panel");
}

/* Runs ARGV with stdout in OUT (or inherited when NULL), and stderr in
 * ERR (or OUT when NULL). */
static int
spawn_io(char *const argv[], const char *out, const char *err)
{
	posix_spawn_file_actions_t fa;
	pid_t pid;
	int status, rc;

	posix_spawn_file_actions_init(&fa);
	if (out) {
		posix_spawn_file_actions_addopen(&fa, 1, out,
		                                 O_WRONLY | O_CREAT | O_TRUNC,
		                                 0644);
		if (err)
			posix_spawn_file_actions_addopen(&fa, 2, err,
			    O_WRONLY | O_CREAT | O_TRUNC, 0644);
		else
			posix_spawn_file_actions_adddup2(&fa, 1, 2);
	}
	rc = posix_spawn(&pid, argv[0], &fa, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	if (rc)
		return 127;
	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return 127;
	return WIFEXITED(status) ? WEXITSTATUS(status)
	                          : 128 + WTERMSIG(status);
}

/* Runs ARGV with stdout and stderr in LOG (or inherited when NULL). */
static int
spawn_wait(char *const argv[], const char *log)
{
	return spawn_io(argv, log, NULL);
}

static void
lldb_path(char *out, size_t size)
{
	char *argv[] = {"/usr/bin/xcrun", "-f", "lldb", NULL};
	char tmp[] = "/tmp/poc-menubar-xcrun.XXXXXX";
	char *line;
	int fd;

	snprintf(out, size, "%s", LLDB);
	if (access(LLDB, X_OK) == 0)
		return;
	if ((fd = mkstemp(tmp)) < 0)
		die("mkstemp:");
	close(fd);
	if (spawn_wait(argv, tmp) == 0 && (line = first_line(tmp))) {
		snprintf(out, size, "%s", line);
		free(line);
	}
	unlink(tmp);
}

static long
elapsed_ms(const struct timespec *t0)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (t.tv_sec - t0->tv_sec) * 1000 +
	       (t.tv_nsec - t0->tv_nsec) / 1000000;
}

/* Through the loaded runtime's request file; no ack within 1 s means an
 * image without the channel. */
static int
send(const char *dylib, const char *cmd)
{
	struct timespec t0, ts;
	struct kevent ev;
	char request[PATH_MAX], tmp[PATH_MAX], ack[PATH_MAX], dir[PATH_MAX];
	char text[PATH_MAX + 256], *p;
	size_t n = strlen(dylib) - strlen(".dylib");
	long left;
	int ok, kq, dfd;

	snprintf(request, sizeof(request), "%.*s.request", (int)n, dylib);
	snprintf(tmp, sizeof(tmp), "%s.tmp", request);
	snprintf(ack, sizeof(ack), "%s.ack", report);
	unlink(report);
	unlink(ack);
	snprintf(dir, sizeof(dir), "%s", report);
	if (!(p = strrchr(dir, '/')))
		snprintf(dir, sizeof(dir), ".");
	else if (p == dir)
		p[1] = '\0';
	else
		*p = '\0';
	if ((kq = kqueue()) < 0)
		die("kqueue:");
	if ((dfd = open(dir, O_EVTONLY)) >= 0) {
		EV_SET(&ev, dfd, EVFILT_VNODE, EV_ADD | EV_CLEAR, NOTE_WRITE,
		       0, NULL);
		if (kevent(kq, &ev, 1, NULL, 0, NULL) < 0)
			die("kevent %s:", dir);
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	snprintf(text, sizeof(text), "%d.%ld.%ld\n%s\n%s\n", (int)getpid(),
	         (long)t0.tv_sec, t0.tv_nsec, cmd, report);
	write_text(tmp, text);
	if (rename(tmp, request) < 0)
		die("rename %s:", request);
	/* Report and ack land in DIR; its writes wake the wait.  An
	 * unwatchable DIR falls back to 2 ms ticks. */
	while (!(ok = access(report, F_OK) == 0) &&
	       (left = 60000 - elapsed_ms(&t0)) > 0) {
		if (elapsed_ms(&t0) >= 1000) {
			if (access(ack, F_OK) < 0)
				break;
		} else if (1000 - elapsed_ms(&t0) < left)
			left = 1000 - elapsed_ms(&t0);
		if (dfd < 0 && left > 2)
			left = 2;
		ts.tv_sec = left / 1000;
		ts.tv_nsec = left % 1000 * 1000000;
		if (kevent(kq, NULL, 0, &ev, 1, &ts) < 0 && errno != EINTR)
			die("kevent:");
	}
	if (dfd >= 0)
		close(dfd);
	close(kq);
	unlink(request);
	unlink(ack);
	return ok ? 0 : -1;
}

/* One LLDB attach, one call, detach; loads DYLIB if needed. */
static void
lldb_call(const char *dylib, const char *cmd)
{
	char tmp[] = "/tmp/poc-menubar-lldb.XXXXXX";
	char lldb[PATH_MAX], log[PATH_MAX];
	char *argv[] = {lldb, "-x", "-b", "-s", tmp, NULL};
	FILE *fp;
	int fd;

	lldb_path(lldb, sizeof(lldb));
	snprintf(log, sizeof(log), "%s.log", report);
	unlink(report);
	if ((fd = mkstemp(tmp)) < 0 || !(fp = fdopen(fd, "w")))
		die("mkstemp:");
	fputs("settings set symbols.enable-lldb-index-cache true\n"
	      "settings set symbols.enable-external-lookup false\n"
	      "settings set target.preload-symbols false\n"
	      "settings set target.memory-module-load-level minimal\n", fp);
	fprintf(fp, "process attach --pid %d\nthread select 1\n", (int)ws);
	fprintf(fp,
	        "script options=lldb.SBExpressionOptions(); "
	        "options.SetTrapExceptions(False); "
	        "options.SetTryAllThreads(False); "
	        "options.SetTimeoutInMicroSeconds(10000000); "
	        "print(lldb.frame.EvaluateExpression('((int(*)(const char*,"
	        "const char*,const char*))(void*)dlsym((void*)"
	        "dlopen(\"%s\",2),\"menubar_run\"))(\"%s\",\"%s\",\"%s\")',"
	        " options))\n",
	        dylib, cmd, DEST "/panel", report);
	fputs("process detach\nquit\n", fp);
	if (fclose(fp))
		die("write %s:", tmp);
	spawn_wait(argv, log);
	unlink(tmp);
	chmod(log, 0644);
}

/* 0 when the runtime reports PASS; its report is in REPORT either way. */
static int
run(const char *dylib, const char *cmd, const char *loaded)
{
	const char *mode = getenv("MAK4_INJECTOR");
	char pid[16], log[PATH_MAX];
	char *argv[] = {injector, pid, (char *)dylib, NULL};

	if (loaded && !strcmp(dylib, loaded) && send(dylib, cmd) == 0)
		return has_error(report);
	if (!mode || !strcmp(mode, "native")) {
		/* Constructors open the request channel; layer work stays on
		 * WindowServer's main queue. */
		snprintf(pid, sizeof(pid), "%d", (int)ws);
		snprintf(log, sizeof(log), "%s.log", report);
		if (spawn_wait(argv, log)) {
			FILE *lf = fopen(log, "r");
			char lbuf[256] = "";
			if (lf) {
				size_t n = fread(lbuf, 1, sizeof(lbuf) - 1, lf);
				lbuf[n] = '\0';
				fclose(lf);
			}
			if (lbuf[0]) {
				char msg[320];
				snprintf(msg, sizeof(msg),
				    "native WindowServer loading failed: %s",
				    lbuf);
				fail(msg);
			} else {
				fail("native WindowServer loading failed; "
				     "see the loader log.");
			}
			return 1;
		}
		if (send(dylib, cmd) < 0) {
			fail("WindowServer did not answer its request "
			     "channel.");
			return 1;
		}
	} else if (!strcmp(mode, "lldb")) {
		lldb_call(dylib, cmd);
	} else {
		fail("MAK4_INJECTOR must be native or lldb.");
		return 2;
	}
	if (access(report, F_OK) < 0) {
		fail("the runtime did not report; see the LLDB log.");
		return 1;
	}
	return has_error(report);
}

/* "PID REST" records belong to TARGET only. */
static char *
record_for_pid(const char *path, pid_t target)
{
	char *line, *rest, *end;
	long pid;

	if (!target || !(line = first_line(path)))
		return NULL;
	pid = strtol(line, &end, 10);
	if (end == line || *end != ' ' || pid != target) {
		free(line);
		return NULL;
	}
	if (!(rest = strdup(end + 1)))
		die("strdup:");
	free(line);
	return rest;
}

/* "PID REST" records belong to this WindowServer only. */
static char *
record_for(const char *path)
{
	return record_for_pid(path, ws);
}

static void
write_loaded_record(const char *dir, pid_t pid, const char *dylib)
{
	char loaded[PATH_MAX], tmp[PATH_MAX], text[PATH_MAX + 32];

	snprintf(loaded, sizeof(loaded), "%s/loaded", dir);
	snprintf(tmp, sizeof(tmp), "%s/loaded.tmp", dir);
	snprintf(text, sizeof(text), "%d %s\n", (int)pid, dylib);
	write_text(tmp, text);
	if (rename(tmp, loaded) < 0)
		die("rename %s:", loaded);
}

/* The blur and the menu-bar retirement belong to the image that applied
 * them, so their last requests are applied again by a replacement image. */
static void
record(const char *cmd)
{
	char text[256];

	snprintf(text, sizeof(text), "%d %s\n", (int)ws, cmd);
	if (starts(cmd, "kawase-on") || starts(cmd, "kawase-passive"))
		write_text(DEST "/kawase", text);
	else if (!strcmp(cmd, "kawase-off"))
		unlink(DEST "/kawase");
	if (starts(cmd, "outputs-retire"))
		write_text(DEST "/outputs", text);
	else if (!strcmp(cmd, "outputs-restore") || !strcmp(cmd, "restore"))
		unlink(DEST "/outputs");
}

static int
needs_current(const char *cmd)
{
	return starts(cmd, "outputs-") ||
	       starts(cmd, "track-") ||
	       (starts(cmd, "kawase-") && strcmp(cmd, "kawase-off"));
}

static int
is_restore(const char *cmd)
{
	return !strcmp(cmd, "restore") || !strcmp(cmd, "outputs-restore") ||
	       !strcmp(cmd, "kawase-off");
}

/* Older builds are inert once restored; their files are not needed. */
static void
remove_old(const char *current)
{
	char path[PATH_MAX], *dot;
	struct dirent *e;
	size_t stem;
	DIR *d;

	stem = strlen(strrchr(current, '/') + 1) - strlen(".dylib");
	if (!(d = opendir(DEST)))
		return;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.' || !(dot = strrchr(e->d_name, '.')) ||
		    (strcmp(dot, ".dylib") && strcmp(dot, ".request")))
			continue;
		if ((size_t)(dot - e->d_name) == stem &&
		    !strncmp(e->d_name, strrchr(current, '/') + 1, stem))
			continue;
		snprintf(path, sizeof(path), "%s/%s", DEST, e->d_name);
		unlink(path);
	}
	closedir(d);
}

static int
replace(const char *cmd, const char *assets, const char *current,
        const char *loaded)
{
	char *blur, *outputs;
	int status;

	sync_assets(assets);
	blur = record_for(DEST "/kawase");
	outputs = record_for(DEST "/outputs");
	/* A rebuilt runtime is a new image; the old one gives the menu bar
	 * back first (it may already be off). */
	if (loaded && strcmp(loaded, current)) {
		if (run(loaded, "retire", loaded)) {
			/* Images predating retirement have only the restore commands. */
			run(loaded, "restore", loaded);
			run(loaded, "kawase-off", loaded);
			run(loaded, "outputs-restore", loaded);
		}
		if (blur && !starts(cmd, "kawase-on") &&
		    !starts(cmd, "kawase-passive") &&
		    run(current, blur, loaded) == 0)
			loaded = current;
		if (outputs && !starts(cmd, "outputs-retire ") &&
		    !is_restore(cmd) &&
		    run(current, outputs, loaded) == 0)
			loaded = current;
	}
	free(blur);
	free(outputs);
	if ((status = run(current, cmd, loaded)) == 0) {
		record(cmd);
		write_loaded_record(DEST, ws, current);
	}
	remove_old(current);
	return status;
}

static void
remove_old_overview(const char *keep)
{
	char path[PATH_MAX];
	const char *keep_name = keep ? strrchr(keep, '/') : NULL;
	struct dirent *e;
	size_t n;
	DIR *d;

	keep_name = keep_name ? keep_name + 1 : keep;
	if (!(d = opendir(WALLPAPER_DEST)))
		return;
	while ((e = readdir(d))) {
		if (!starts(e->d_name, "overview-"))
			continue;
		n = strlen(e->d_name);
		if (n < strlen("overview-.dylib") ||
		    strcmp(e->d_name + n - strlen(".dylib"), ".dylib"))
			continue;
		if (keep_name && !strcmp(e->d_name, keep_name))
			continue;
		snprintf(path, sizeof(path), "%s/%s", WALLPAPER_DEST,
		    e->d_name);
		unlink(path);
	}
	closedir(d);
}

static char *
overview_loaded_path(pid_t *out_pid)
{
	pid_t target = mak4_process_named("WindowManager");
	char *loaded;

	if (out_pid)
		*out_pid = target;
	if (!target)
		return NULL;
	loaded = record_for_pid(WALLPAPER_DEST "/loaded", target);
	if (loaded && (!*loaded || access(loaded, F_OK) < 0)) {
		free(loaded);
		loaded = NULL;
	}
	return loaded;
}

static int
overview_call(pid_t target, const char *dylib, const char *verb,
    const char *arg, char *reply, size_t reply_cap, int *unavailable,
    int *missing_entry)
{
	char pid[32], out[PATH_MAX], log[PATH_MAX], *err;
	char *argv[9];
	FILE *fp;
	size_t n = 0;
	int argc = 0, rc;

	if (unavailable)
		*unavailable = 0;
	if (missing_entry)
		*missing_entry = 0;
	if (reply && reply_cap)
		reply[0] = '\0';
	snprintf(pid, sizeof(pid), "%d", (int)target);
	snprintf(out, sizeof(out), "%s.overview.out", report);
	snprintf(log, sizeof(log), "%s.overview.log", report);
	unlink(out);
	argv[argc++] = injector;
	argv[argc++] = "--call";
	argv[argc++] = "--existing";
	argv[argc++] = pid;
	argv[argc++] = (char *)dylib;
	argv[argc++] = "mak4_overview_call";
	argv[argc++] = (char *)verb;
	if (arg && *arg)
		argv[argc++] = (char *)arg;
	argv[argc] = NULL;
	rc = spawn_io(argv, out, log);
	if (rc == 0) {
		fp = fopen(out, "r");
		if (fp) {
			n = fread(reply, 1, reply_cap - 1, fp);
			fclose(fp);
		}
		unlink(out);
		reply[n] = '\0';
		if (n > 0) {
			if (reply[n - 1] != '\n' && n + 1 < reply_cap) {
				reply[n] = '\n';
				reply[n + 1] = '\0';
			}
			return 0;
		}
		fail("overview runtime returned no output");
		return 1;
	}
	unlink(out);
	err = first_line(log);
	if (unavailable && err && strstr(err, "runtime unavailable:")) {
		*unavailable = 1;
		free(err);
		return 1;
	}
	if (missing_entry && err &&
	    strstr(err, "native worker failed at stage 2")) {
		*missing_entry = 1;
		free(err);
		return 1;
	}
	if (err && *err) {
		char msg[512];
		snprintf(msg, sizeof(msg), "overview runtime call failed: %s",
		    err);
		fail(msg);
	} else {
		fail("overview runtime call failed; see the overview log");
	}
	free(err);
	return 1;
}

static int
inject_wallpaper(pid_t target, const char *current)
{
	char pid[32], log[PATH_MAX];
	char *argv[] = {injector, pid, (char *)current, NULL};

	snprintf(pid, sizeof(pid), "%d", (int)target);
	snprintf(log, sizeof(log), "%s.overview.log", report);
	if (spawn_wait(argv, log)) {
		fail("wallpaper runtime loading failed; see the overview log");
		return 1;
	}
	write_loaded_record(WALLPAPER_DEST, target, current);
	remove_old_overview(current);
	return 0;
}

/* Returns 0 on PASS, -1 when runtime replied non-PASS (written to reply),
 * 1 when overview_call itself failed (check *unavailable / *missing_entry). */
static int
overview_ensure_active(pid_t target, const char *dylib, char *reply,
    size_t reply_cap, int *unavailable, int *missing_entry)
{
	if (overview_call(target, dylib, "status", "", reply, reply_cap,
	    unavailable, missing_entry) != 0)
		return 1;
	if (starts(reply, "PASS:"))
		return 0;
	if (overview_call(target, dylib, "activate", "", reply, reply_cap,
	    unavailable, missing_entry) != 0)
		return 1;
	return starts(reply, "PASS:") ? 0 : -1;
}

/* system.sb admits executable mappings here; WindowManager's TMPDIR grant
 * admits data only. Keep this image separate from the WindowServer runtime. */
static int
load_wallpaper_into(const char *source, char *reply_out, size_t reply_cap)
{
	char current[PATH_MAX], hash[17], reply[4096], *loaded;
	struct timespec nap = {0, 20000000};
	pid_t target;
	int unavailable = 0, missing_entry = 0, rc;

	target = mak4_process_named("WindowManager");
	if (!target) {
		fail("the wallpaper owner is not running");
		return 1;
	}
	if (access(source, R_OK)) {
		fail("the wallpaper runtime is missing");
		return 1;
	}
	make_dir(WALLPAPER_DEST);
	fingerprint(source, hash);
	snprintf(current, sizeof(current),
	    WALLPAPER_DEST "/overview-%s.dylib", hash);
	if (access(current, F_OK))
		copy_file(source, current, 0755);
	loaded = overview_loaded_path(NULL);
	if (loaded && !strcmp(loaded, current)) {
		rc = overview_ensure_active(target, loaded, reply,
		    sizeof(reply), &unavailable, &missing_entry);
		if (rc == 0) {
			write_loaded_record(WALLPAPER_DEST, target, current);
			remove_old_overview(current);
			if (reply_out && reply_cap)
				snprintf(reply_out, reply_cap, "%s", reply);
			free(loaded);
			return 0;
		}
		if (rc < 0) {
			if (!strstr(reply, "Overview runtime unloading")) {
				write_text(report, reply);
				free(loaded);
				return 1;
			}
			nanosleep(&nap, NULL);
		} else if (!unavailable && !missing_entry) {
			free(loaded);
			return 1;
		}
	} else if (loaded) {
		if (overview_call(target, loaded, "restore", "", reply,
		    sizeof(reply), &unavailable, &missing_entry) == 0) {
			if (starts(reply, "ERROR:") &&
			    !strstr(reply, "Overview runtime unloading")) {
				write_text(report, reply);
				free(loaded);
				return 1;
			}
		} else if (!unavailable && !missing_entry) {
			free(loaded);
			return 1;
		}
	}
	free(loaded);
	if (inject_wallpaper(target, current))
		return 1;
	if (reply_out && reply_cap) {
		rc = overview_ensure_active(target, current, reply_out,
		    reply_cap, &unavailable, &missing_entry);
		if ((rc > 0 && unavailable) ||
		    (rc < 0 && strstr(reply_out, "Overview runtime unloading"))) {
			nanosleep(&nap, NULL);
			if (inject_wallpaper(target, current))
				return 1;
			rc = overview_ensure_active(target, current, reply_out,
			    reply_cap, &unavailable, &missing_entry);
		}
		if (rc > 0) {
			if (unavailable)
				fail("wallpaper runtime did not remain loaded");
			return 1;
		}
		if (rc < 0) {
			write_text(report, reply_out);
			return 1;
		}
	}
	return 0;
}

static int
load_wallpaper(const char *source)
{
	return load_wallpaper_into(source, NULL, 0);
}

static int
overview_load(const char *source)
{
	char reply[4096];

	reply[0] = '\0';
	if (load_wallpaper_into(source, reply, sizeof(reply)))
		return 1;
	write_text(report, reply[0] ? reply :
	    "PASS: wallpaper runtime loaded.\n");
	return has_error(report);
}

static int
overview_not_loaded(int cleanup)
{
	if (cleanup) {
		unlink(WALLPAPER_DEST "/loaded");
		remove_old_overview(NULL);
	}
	write_text(report,
	    "HALT: Overview native fade (runtime not loaded).\n");
	return 0;
}

static int
overview_unload(void)
{
	char reply[4096], *loaded;
	pid_t target;
	int unavailable = 0, missing_entry = 0, status;

	loaded = overview_loaded_path(&target);
	if (!loaded)
		return overview_not_loaded(1);
	if (overview_call(target, loaded, "restore", "", reply, sizeof(reply),
	    &unavailable, &missing_entry) != 0) {
		free(loaded);
		return unavailable ? overview_not_loaded(1) : 1;
	}
	free(loaded);
	write_text(report, reply);
	status = has_error(report);
	if (!status) {
		unlink(WALLPAPER_DEST "/loaded");
		remove_old_overview(NULL);
	}
	return status;
}

static int
overview_status(void)
{
	char reply[4096], *loaded;
	pid_t target;
	int unavailable = 0, missing_entry = 0;

	loaded = overview_loaded_path(&target);
	if (!loaded)
		return overview_not_loaded(0);
	if (overview_call(target, loaded, "status", "", reply, sizeof(reply),
	    &unavailable, &missing_entry) != 0) {
		free(loaded);
		if (unavailable) {
			unlink(WALLPAPER_DEST "/loaded");
			return overview_not_loaded(0);
		}
		return 1;
	}
	free(loaded);
	write_text(report, reply);
	return has_error(report);
}

static int
load_overview(const char *cmd, const char *runtime)
{
	char source[PATH_MAX];

	if (!starts(cmd, "outputs-retire "))
		return 0;
	snprintf(source, sizeof(source), "%.*s/overview-wallpaper.dylib",
	    (int)(strrchr(runtime, '/') - runtime), runtime);
	return load_wallpaper(source);
}

int
main(int argc, char *argv[])
{
	const char *cmd, *runtime, *assets;
	char current[PATH_MAX], hash[17], pieces[PATH_MAX], *loaded;
	int i, status;

	if (geteuid() != 0) {
		fputs("mak4-windowserver must run as root.\n", stderr);
		return 1;
	}
	if (argc != 5) {
		fputs("usage: mak4-windowserver COMMAND RUNTIME.dylib "
		      "ASSET_DIR REPORT\n", stderr);
		return 2;
	}
	cmd = argv[1];
	runtime = argv[2];
	assets = argv[3];
	report = argv[4];
	if (!valid_command(cmd)) {
		fprintf(stderr, "Unknown command: %s\n", cmd);
		return 2;
	}
	for (i = 2; i < 5; i++) {
		if (!safe_path(argv[i])) {
			fprintf(stderr, "Unsafe path: %s\n", argv[i]);
			return 2;
		}
	}
	snprintf(injector, sizeof(injector), "%.*s/mak4-inject",
	    (int)(strrchr(runtime, '/') - runtime), runtime);
	if (!strcmp(cmd, "overview-load")) {
		snprintf(current, sizeof(current), "%.*s/overview-wallpaper.dylib",
		    (int)(strrchr(runtime, '/') - runtime), runtime);
		return overview_load(current);
	}
	if (!strcmp(cmd, "overview-unload"))
		return overview_unload();
	if (!strcmp(cmd, "overview-status"))
		return overview_status();
	snprintf(pieces, sizeof(pieces), "%s/pieces.tsv", assets);
	if (access(runtime, F_OK) < 0 || access(pieces, F_OK) < 0) {
		fputs("Runtime or panel pieces missing.\n", stderr);
		return 1;
	}
	if (!(ws = windowserver_pid())) {
		fputs("WindowServer is not running.\n", stderr);
		return 1;
	}
	make_dir(DEST);
	make_dir(DEST "/panel");
	fingerprint(runtime, hash);
	snprintf(current, sizeof(current), DEST "/runtime-%s.dylib", hash);
	if (access(current, F_OK) < 0)
		copy_file(runtime, current, 0755);
	loaded = record_for(DEST "/loaded");
	if (loaded && access(loaded, F_OK) < 0) {
		free(loaded);
		loaded = NULL;
	}
	if (needs_current(cmd) && (!loaded || strcmp(loaded, current))) {
		status = replace(cmd, assets, current, loaded);
		free(loaded);
		return status ? status : load_overview(cmd, runtime);
	}
	if (!loaded && is_restore(cmd)) {
		write_text(report, "PASS: Apple's menu bar (the standalone bar "
		                   "runtime is not loaded).\n");
		return 0;
	}
	if (!loaded) {
		fail("the standalone bar runtime is not loaded in this "
		     "WindowServer.");
		return 1;
	}
	if ((status = run(loaded, cmd, loaded)) == 0)
		record(cmd);
	free(loaded);
	return status ? status : load_overview(cmd, runtime);
}
