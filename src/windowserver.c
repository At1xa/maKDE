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
#include <sys/types.h>
#include <sys/wait.h>

#include <CommonCrypto/CommonDigest.h>
#include <copyfile.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <spawn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "util.h"
#include "digest.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
/* com.apple.WindowServer.sb allows file-map-executable under GPUBundles. */
#define DEST "/Library/GPUBundles/poc-menubar"
#define WALLPAPER_DEST "/Library/Apple/usr/lib/mak4"
#define LLDB "/Library/Developer/CommandLineTools/usr/bin/lldb"

extern char **environ;

char *argv0 = "mak4-windowserver";

static const char *verbs[] = {
	"overview-load",  "overview-unload", "overview-status",
	"retire",         "outputs-restore", "outputs-status",
	"outputs-trace",  "track-status",    "kawase-on",
	"kawase-passive", "kawase-off",      "kawase-status",
	"kawase-trace",
};

static pid_t ws;
static const char *report;
static char injector[PATH_MAX];

static int
scan_uints(const char *s, int n, const int *min_d, const int *max_d)
{
	int i, d;

	for (i = 0; i < n; i++) {
		if (i && *s++ != ' ')
			return 0;
		for (d = 0; *s >= '0' && *s <= '9'; d++)
			s++;
		if (d < min_d[i] || d > max_d[i])
			return 0;
	}
	return *s == '\0';
}

static int
valid_command(const char *cmd)
{
	static const struct {
		const char *pfx;
		int n, min[5], max[5];
	} specs[] = {
		{ "kawase-on ", 5, { 1, 1, 1, 1, 1 }, { 2, 5, 2, 5, 5 } },
		{ "kawase-on ", 3, { 1, 3, 1 }, { 2, 3, 2 } },
		{ "kawase-passive ", 5, { 1, 1, 1, 1, 1 }, { 2, 5, 2, 5, 5 } },
		{ "kawase-passive ", 3, { 1, 3, 1 }, { 2, 3, 2 } },
		{ "outputs-retire ", 4, { 1, 1, 1, 1 }, { 3, 3, 3, 3 } },
	};
	size_t i;

	for (i = 0; i < LEN(verbs); i++)
		if (!strcmp(cmd, verbs[i]))
			return 1;
	for (i = 0; i < LEN(specs); i++)
		if (mak4_starts(cmd, specs[i].pfx) &&
		    scan_uints(cmd + strlen(specs[i].pfx), specs[i].n,
		               specs[i].min, specs[i].max))
			return 1;
	return 0;
}

static int
safe_path(const char *p)
{
	const char *c;

	if (p[0] != '/' || !p[1] || strstr(p, ".."))
		return 0;
	for (c = p; *c; c++)
		if (!isalnum((unsigned char)*c) && !strchr("._/ -", *c))
			return 0;
	return 1;
}

static void
sibling_path(const char *base, const char *name, char *out, size_t size)
{
	snprintf(out, size, "%.*s/%s", (int)(strrchr(base, '/') - base), base,
	         name);
}

static void
write_text(const char *path, const char *text)
{
	if (mak4_write_text(path, text) < 0)
		die("write %s:", path);
}

static int
fail1(const char *msg)
{
	FILE *fp = fopen(report, "w");

	if (fp) {
		fprintf(fp, "ERROR: %s\n", msg);
		fclose(fp);
	}
	return 1;
}

static size_t
read_head(const char *path, char *buf, size_t cap)
{
	FILE *fp = fopen(path, "r");
	size_t n = 0;

	if (fp) {
		n = fread(buf, 1, cap - 1, fp);
		fclose(fp);
	}
	buf[n] = '\0';
	return n;
}

static int
has_error(const char *path)
{
	char *line = NULL;
	size_t cap = 0;
	int found = 0;
	FILE *fp = fopen(path, "r");

	if (!fp)
		return 1;
	while (!found && getline(&line, &cap, fp) > 0)
		found = mak4_starts(line, "ERROR:");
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
	char tmp[PATH_MAX];
	int in, out;

	snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
	if ((in = open(src, O_RDONLY)) < 0)
		die("open %s:", src);
	unlink(tmp);
	if ((out = open(tmp, O_WRONLY | O_CREAT | O_EXCL, mode)) < 0)
		die("create %s:", tmp);
	if (fcopyfile(in, out, NULL, COPYFILE_DATA) < 0)
		die("copy %s:", src);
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
	int fa = open(a, O_RDONLY), fb = fa < 0 ? -1 : open(b, O_RDONLY),
	    same = 0;

	while (fa >= 0 && fb >= 0) {
		n = read(fa, x, sizeof(x));
		m = read(fb, y, sizeof(y));
		if (n < 0 || n != m || memcmp(x, y, n))
			break;
		if (n == 0) {
			same = 1;
			break;
		}
	}
	if (fa >= 0)
		close(fa);
	if (fb >= 0)
		close(fb);
	return same;
}

static int
entries(const char *dir)
{
	struct dirent *e;
	DIR *d = opendir(dir);
	int n = 0;

	if (!d)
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
	DIR *d = opendir(a);
	int n = 0, same = 1;

	if (!d)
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

static void
sync_assets(const char *assets)
{
	/* Earlier installs named the copy after its theme. */
	mak4_remove_tree(DEST "/oxygen", 1);
	if (same_tree(assets, DEST "/panel"))
		return;
	mak4_remove_tree(DEST "/panel", 1);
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
		posix_spawn_file_actions_addopen(
			&fa, 1, out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (err)
			posix_spawn_file_actions_addopen(
				&fa, 2, err, O_WRONLY | O_CREAT | O_TRUNC,
				0644);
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
	return WIFEXITED(status) ? WEXITSTATUS(status) :
	                           128 + WTERMSIG(status);
}

static void
lldb_path(char *out, size_t size)
{
	char tmp[] = "/tmp/poc-menubar-xcrun.XXXXXX";
	char *line;
	int fd;

	snprintf(out, size, "%s", LLDB);
	if (access(LLDB, X_OK) == 0)
		return;
	if ((fd = mkstemp(tmp)) < 0)
		die("mkstemp:");
	close(fd);
	if (spawn_io((char *[]){ "/usr/bin/xcrun", "-f", "lldb", NULL }, tmp,
	             NULL) == 0 &&
	    (line = mak4_read_line(tmp, 1))) {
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
	long left, passed;
	int ok, kq, dfd;

	snprintf(request, sizeof(request), "%.*s.request", (int)n, dylib);
	snprintf(tmp, sizeof(tmp), "%s.tmp", request);
	snprintf(ack, sizeof(ack), "%s.ack", report);
	unlink(report);
	unlink(ack);
	snprintf(dir, sizeof(dir), "%s", report);
	if (!(p = strrchr(dir, '/')))
		strcpy(dir, ".");
	else
		p[p == dir ? 1 : 0] = '\0';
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
	/* Report and ack land in DIR; its writes wake the wait. An
	 * unwatchable DIR falls back to 2 ms ticks. */
	while (!(ok = access(report, F_OK) == 0) &&
	       (left = 60000 - (passed = elapsed_ms(&t0))) > 0) {
		if (passed >= 1000 && access(ack, F_OK) < 0)
			break;
		if (passed < 1000 && 1000 - passed < left)
			left = 1000 - passed;
		if (dfd < 0 && left > 2)
			left = 2;
		ts.tv_sec = left / 1000;
		ts.tv_nsec = (left % 1000) * 1000000;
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
	FILE *fp;
	int fd;

	lldb_path(lldb, sizeof(lldb));
	snprintf(log, sizeof(log), "%s.log", report);
	unlink(report);
	if ((fd = mkstemp(tmp)) < 0 || !(fp = fdopen(fd, "w")))
		die("mkstemp:");
	fprintf(fp,
	        "settings set symbols.enable-lldb-index-cache true\n"
	        "settings set symbols.enable-external-lookup false\n"
	        "settings set target.preload-symbols false\n"
	        "settings set target.memory-module-load-level minimal\n"
	        "process attach --pid %d\nthread select 1\n"
	        "script options=lldb.SBExpressionOptions(); "
	        "options.SetTrapExceptions(False); "
	        "options.SetTryAllThreads(False); "
	        "options.SetTimeoutInMicroSeconds(10000000); "
	        "print(lldb.frame.EvaluateExpression('((int(*)(const char*,"
	        "const char*,const char*))(void*)dlsym((void*)"
	        "dlopen(\"%s\",2),\"menubar_run\"))(\"%s\",\"%s\",\"%s\")',"
	        " options))\nprocess detach\nquit\n",
	        (int)ws, dylib, cmd, DEST "/panel", report);
	if (fclose(fp))
		die("write %s:", tmp);
	spawn_io((char *[]){ lldb, "-x", "-b", "-s", tmp, NULL }, log, NULL);
	unlink(tmp);
	chmod(log, 0644);
}

/* 0 when the runtime reports PASS; its report is in REPORT either way. */
static int
run(const char *dylib, const char *cmd, const char *loaded)
{
	const char *mode = getenv("MAK4_INJECTOR");
	char pid[16], log[PATH_MAX], lbuf[256], msg[320];

	if (loaded && !strcmp(dylib, loaded) && send(dylib, cmd) == 0)
		return has_error(report);
	if (!mode || !strcmp(mode, "native")) {
		/* Constructors open the request channel; layer work stays on
		 * WindowServer's main queue. */
		snprintf(pid, sizeof(pid), "%d", (int)ws);
		snprintf(log, sizeof(log), "%s.log", report);
		if (spawn_io((char *[]){ injector, pid, (char *)dylib, NULL },
		             log, NULL)) {
			read_head(log, lbuf, sizeof(lbuf));
			snprintf(msg, sizeof(msg),
			         "native WindowServer loading failed%s%s",
			         *lbuf ? ": " : "; see the loader log.", lbuf);
			return fail1(msg);
		}
		if (send(dylib, cmd) < 0 &&
		    (spawn_io((char *[]){ injector, "--call", "--existing",
		                          pid, (char *)dylib,
		                          "mak4_menubar_rearm", "rearm",
		                          NULL },
		              log, NULL) ||
		     send(dylib, cmd) < 0))
			return fail1("WindowServer did not answer its request "
			             "channel.");
	} else if (!strcmp(mode, "lldb")) {
		lldb_call(dylib, cmd);
	} else {
		fail1("MAK4_INJECTOR must be native or lldb.");
		return 2;
	}
	if (access(report, F_OK) < 0)
		return fail1("the runtime did not report; see the LLDB log.");
	return has_error(report);
}

/* "PID REST" records belong to TARGET only. */
static char *
record_for_pid(const char *path, pid_t target)
{
	char *line, *rest, *end;
	long pid;

	if (!target || !(line = mak4_read_line(path, 1)))
		return NULL;
	pid = strtol(line, &end, 10);
	if (end == line || *end != ' ' || pid != target) {
		free(line);
		return NULL;
	}
	rest = copy_string(end + 1);
	free(line);
	return rest;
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
	if (mak4_starts(cmd, "kawase-on") ||
	    mak4_starts(cmd, "kawase-passive"))
		write_text(DEST "/kawase", text);
	else if (!strcmp(cmd, "kawase-off"))
		unlink(DEST "/kawase");
	if (mak4_starts(cmd, "outputs-retire"))
		write_text(DEST "/outputs", text);
	else if (!strcmp(cmd, "outputs-restore") || !strcmp(cmd, "restore"))
		unlink(DEST "/outputs");
}

static int
needs_current(const char *cmd)
{
	return mak4_starts(cmd, "outputs-") || mak4_starts(cmd, "track-") ||
	       (mak4_starts(cmd, "kawase-") && strcmp(cmd, "kawase-off"));
}

static int
is_restore(const char *cmd)
{
	return !strcmp(cmd, "restore") || !strcmp(cmd, "outputs-restore") ||
	       !strcmp(cmd, "kawase-off");
}

/* Older builds are inert once restored; their files are not needed. */
static void
prune_old(const char *dir, const char *prefix, const char *keep, int keep_req)
{
	char path[PATH_MAX];
	const char *base = keep ? strrchr(keep, '/') : NULL, *dot;
	size_t stem = 0;
	struct dirent *e;
	DIR *d = opendir(dir);

	if (!d)
		return;
	base = base ? base + 1 : keep;
	if (base)
		stem = (dot = strrchr(base, '.')) ? (size_t)(dot - base) :
		                                    strlen(base);
	while ((e = readdir(d))) {
		dot = strrchr(e->d_name, '.');
		if (e->d_name[0] == '.' || !dot ||
		    (prefix && !mak4_starts(e->d_name, prefix)))
			continue;
		if (strcmp(dot, ".dylib") &&
		    (!keep_req || strcmp(dot, ".request")))
			continue;
		if (base && (size_t)(dot - e->d_name) == stem &&
		    !strncmp(e->d_name, base, stem))
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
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
	blur = record_for_pid(DEST "/kawase", ws);
	outputs = record_for_pid(DEST "/outputs", ws);
	/* A rebuilt runtime is a new image; the old one gives the menu bar
	 * back first (it may already be off). */
	if (loaded && strcmp(loaded, current)) {
		if (run(loaded, "retire", loaded)) {
			/* Images predating retirement have only the restore
			 * commands. */
			run(loaded, "restore", loaded);
			run(loaded, "kawase-off", loaded);
			run(loaded, "outputs-restore", loaded);
		}
		if (blur && !mak4_starts(cmd, "kawase-on") &&
		    !mak4_starts(cmd, "kawase-passive") &&
		    run(current, blur, loaded) == 0)
			loaded = current;
		if (outputs && !mak4_starts(cmd, "outputs-retire ") &&
		    !is_restore(cmd) && run(current, outputs, loaded) == 0)
			loaded = current;
	}
	free(blur);
	free(outputs);
	if ((status = run(current, cmd, loaded)) == 0) {
		record(cmd);
		write_loaded_record(DEST, ws, current);
	}
	prune_old(DEST, NULL, current, 1);
	return status;
}

static char *
overview_loaded_for_pid(pid_t target)
{
	char *loaded;

	if (!target)
		return NULL;
	loaded = record_for_pid(WALLPAPER_DEST "/loaded", target);
	if (loaded && (!*loaded || access(loaded, F_OK) < 0)) {
		free(loaded);
		loaded = NULL;
	}
	return loaded;
}

static char *
overview_loaded_path(pid_t *out_pid)
{
	pid_t target = mak4_process_named("WindowManager");

	if (out_pid)
		*out_pid = target;
	return overview_loaded_for_pid(target);
}

static int
overview_call(pid_t target, const char *dylib, const char *verb,
              const char *arg, char *reply, size_t reply_cap, int *unavailable,
              int *missing_entry)
{
	char pid[32], out[PATH_MAX], log[PATH_MAX], msg[512], *err;
	char *argv[9] = { injector,     "--call",      "--existing",
	                  pid,          (char *)dylib, "mak4_overview_call",
	                  (char *)verb, NULL,          NULL };
	size_t n;
	int rc;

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
	if (arg && *arg)
		argv[7] = (char *)arg;
	rc = spawn_io(argv, out, log);
	if (rc == 0) {
		n = read_head(out, reply, reply_cap);
		unlink(out);
		if (!n)
			return fail1("overview runtime returned no output");
		if (reply[n - 1] != '\n' && n + 1 < reply_cap) {
			reply[n] = '\n';
			reply[n + 1] = '\0';
		}
		return 0;
	}
	unlink(out);
	err = mak4_read_line(log, 1);
	if (err && unavailable && strstr(err, "runtime unavailable:")) {
		*unavailable = 1;
	} else if (err && missing_entry &&
	           strstr(err, "native worker failed at stage 2")) {
		*missing_entry = 1;
	} else {
		snprintf(msg, sizeof(msg), "overview runtime call failed%s%s",
		         err && *err ? ": " : "; see the overview log",
		         err && *err ? err : "");
		fail1(msg);
	}
	free(err);
	return 1;
}

static int
inject_wallpaper(pid_t target, const char *current)
{
	char pid[32], log[PATH_MAX];

	snprintf(pid, sizeof(pid), "%d", (int)target);
	snprintf(log, sizeof(log), "%s.overview.log", report);
	if (spawn_io((char *[]){ injector, pid, (char *)current, NULL }, log,
	             NULL))
		return fail1("wallpaper runtime loading failed; see the "
		             "overview log");
	write_loaded_record(WALLPAPER_DEST, target, current);
	prune_old(WALLPAPER_DEST, "overview-", current, 0);
	return 0;
}

/* Returns 0 on PASS, -1 when runtime replied non-PASS (written to reply),
 * 1 when overview_call itself failed (check *unavailable / *missing_entry). */
static int
overview_ensure_active(pid_t target, const char *dylib, char *reply,
                       size_t reply_cap, int *unavailable, int *missing_entry)
{
	if (overview_call(target, dylib, "status", "", reply, reply_cap,
	                  unavailable, missing_entry))
		return 1;
	if (mak4_starts(reply, "PASS:"))
		return 0;
	if (overview_call(target, dylib, "activate", "", reply, reply_cap,
	                  unavailable, missing_entry))
		return 1;
	return mak4_starts(reply, "PASS:") ? 0 : -1;
}

/* system.sb admits executable mappings here; WindowManager's TMPDIR grant
 * admits data only. Keep this image separate from the WindowServer runtime. */
static int
load_wallpaper_into(const char *source, char *reply_out, size_t reply_cap)
{
	char current[PATH_MAX], hash[17], reply[4096], *loaded;
	struct timespec nap = { 0, 20000000 };
	pid_t target = mak4_process_named("WindowManager");
	int unavailable = 0, missing_entry = 0, rc, tries, same;

	if (!target)
		return fail1("the wallpaper owner is not running");
	if (access(source, R_OK))
		return fail1("the wallpaper runtime is missing");
	make_dir(WALLPAPER_DEST);
	fingerprint(source, hash);
	snprintf(current, sizeof(current), WALLPAPER_DEST "/overview-%s.dylib",
	         hash);
	if (access(current, F_OK))
		copy_file(source, current, 0755);
	if ((loaded = overview_loaded_for_pid(target))) {
		same = !strcmp(loaded, current);
		rc = same ? overview_ensure_active(target, loaded, reply,
		                                   sizeof(reply), &unavailable,
		                                   &missing_entry) :
		            overview_call(target, loaded, "restore", "", reply,
		                          sizeof(reply), &unavailable,
		                          &missing_entry);
		free(loaded);
		if (same && rc == 0) {
			write_loaded_record(WALLPAPER_DEST, target, current);
			prune_old(WALLPAPER_DEST, "overview-", current, 0);
			if (reply_out && reply_cap)
				snprintf(reply_out, reply_cap, "%s", reply);
			return 0;
		}
		if ((rc < 0 || mak4_starts(reply, "ERROR:")) &&
		    !strstr(reply, "Overview runtime unloading")) {
			write_text(report, reply);
			return 1;
		}
		if (rc > 0 && !unavailable && !missing_entry)
			return 1;
		if (rc < 0)
			nanosleep(&nap, NULL);
	}
	if (inject_wallpaper(target, current))
		return 1;
	for (tries = 0; reply_out && reply_cap; tries++) {
		rc = overview_ensure_active(target, current, reply_out,
		                            reply_cap, &unavailable,
		                            &missing_entry);
		if (rc == 0)
			return 0;
		if (tries == 0 &&
		    ((rc > 0 && unavailable) ||
		     (rc < 0 &&
		      strstr(reply_out, "Overview runtime unloading")))) {
			nanosleep(&nap, NULL);
			if (inject_wallpaper(target, current))
				return 1;
			continue;
		}
		if (rc <= 0)
			write_text(report, reply_out);
		else if (unavailable)
			fail1("wallpaper runtime did not remain loaded");
		return 1;
	}
	return 0;
}

static int
overview_query(const char *verb, int cleanup)
{
	char reply[4096], *loaded;
	pid_t target;
	int unavailable = 0, status;

	if ((loaded = overview_loaded_path(&target))) {
		status = overview_call(target, loaded, verb, "", reply,
		                       sizeof(reply), &unavailable, NULL);
		free(loaded);
		if (status == 0) {
			write_text(report, reply);
			if ((status = has_error(report)) || !cleanup)
				return status;
		} else if (!unavailable) {
			return 1;
		} else if (!cleanup) {
			unlink(WALLPAPER_DEST "/loaded");
		}
	}
	if (cleanup) {
		unlink(WALLPAPER_DEST "/loaded");
		prune_old(WALLPAPER_DEST, "overview-", NULL, 0);
		if (loaded && status == 0)
			return 0;
	}
	write_text(report,
	           "HALT: Overview native fade (runtime not loaded).\n");
	return 0;
}

static int
load_overview(const char *cmd, const char *runtime)
{
	char source[PATH_MAX];

	if (!mak4_starts(cmd, "outputs-retire "))
		return 0;
	sibling_path(runtime, "overview-wallpaper.dylib", source,
	             sizeof(source));
	return load_wallpaper_into(source, NULL, 0);
}

int
main(int argc, char *argv[])
{
	const char *cmd, *runtime, *assets;
	char current[PATH_MAX], hash[17], pieces[PATH_MAX], *loaded;
	char reply[4096];
	int i, status;

	if (geteuid() != 0) {
		fputs("mak4-windowserver must run as root.\n", stderr);
		return 1;
	}
	if (argc != 5) {
		fputs("usage: mak4-windowserver COMMAND RUNTIME.dylib "
		      "ASSET_DIR REPORT\n",
		      stderr);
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
	sibling_path(runtime, "mak4-inject", injector, sizeof(injector));
	if (!strcmp(cmd, "overview-load")) {
		sibling_path(runtime, "overview-wallpaper.dylib", current,
		             sizeof(current));
		reply[0] = '\0';
		if (load_wallpaper_into(current, reply, sizeof(reply)))
			return 1;
		write_text(report,
		           reply[0] ? reply :
		                      "PASS: wallpaper runtime loaded.\n");
		return has_error(report);
	}
	if (!strcmp(cmd, "overview-unload"))
		return overview_query("restore", 1);
	if (!strcmp(cmd, "overview-status"))
		return overview_query("status", 0);
	snprintf(pieces, sizeof(pieces), "%s/pieces.tsv", assets);
	if (access(runtime, F_OK) < 0 || access(pieces, F_OK) < 0) {
		fputs("Runtime or panel pieces missing.\n", stderr);
		return 1;
	}
	if (!(ws = mak4_process_named("WindowServer"))) {
		fputs("WindowServer is not running.\n", stderr);
		return 1;
	}
	make_dir(DEST);
	make_dir(DEST "/panel");
	fingerprint(runtime, hash);
	snprintf(current, sizeof(current), DEST "/runtime-%s.dylib", hash);
	if (access(current, F_OK) < 0)
		copy_file(runtime, current, 0755);
	loaded = record_for_pid(DEST "/loaded", ws);
	if (loaded && access(loaded, F_OK) < 0) {
		free(loaded);
		loaded = NULL;
	}
	if (needs_current(cmd) && (!loaded || strcmp(loaded, current))) {
		status = replace(cmd, assets, current, loaded);
		free(loaded);
		return status ? status : load_overview(cmd, runtime);
	}
	if (!loaded) {
		if (is_restore(cmd)) {
			write_text(report,
			           "PASS: Apple's menu bar (the "
			           "standalone bar runtime is not loaded).\n");
			return 0;
		}
		return fail1("the standalone bar runtime is not loaded in "
		             "this WindowServer.");
	}
	if ((status = run(loaded, cmd, loaded)) == 0)
		record(cmd);
	free(loaded);
	return status ? status : load_overview(cmd, runtime);
}
