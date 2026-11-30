/* Runtime loader, command runner and stale-state tidier for Dock/Finder. */
#define _DARWIN_C_SOURCE

#include <CommonCrypto/CommonDigest.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "digest.h"
#include "util.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

char *argv0 = "runtime";
extern char **environ;

struct rt_io {
	const char *in_path;
	const char *out_path;
	const char *err_path;
	int out_trunc;
	int err_to_out;
};

struct rt_missing {
	char *name;
	char *port;
	char *dylib;
};

struct rt_record {
	char *name;
	char *path;
	char *port;
	pid_t call_pid;
	int release;
	int stale;
};

struct rt_ctx {
	const char *root;
	const char *state;
	char *call_tool;
	char *inject_tool;
	pid_t (*find_proc)(const char *name);
	int (*proc_path)(pid_t pid, char *buf, size_t cap);
};

static const char *const known_runtimes[] = {
	"dock-background",
	"dock-tile",
	"dock-services",
	"finder-preview",
};

static const char *const lldb_fast[] = {
	"settings set symbols.enable-lldb-index-cache true",
	"settings set symbols.enable-external-lookup false",
	"settings set target.preload-symbols false",
	"settings set target.memory-module-load-level minimal",
};

static void
warnf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

static int
file_readable(const char *path)
{
	return path && *path && access(path, R_OK) == 0;
}

static int
file_executable(const char *path)
{
	return path && *path && access(path, X_OK) == 0;
}

static int
has_suffix(const char *s, const char *suffix)
{
	size_t slen = strlen(s);
	size_t flen = strlen(suffix);

	return slen > flen && !strcmp(s + slen - flen, suffix);
}

static int
pid_cmp(const void *a, const void *b)
{
	pid_t x = *(const pid_t *)a;
	pid_t y = *(const pid_t *)b;

	return (x > y) - (x < y);
}

static int
proc_info(pid_t pid, struct proc_bsdinfo *out)
{
	return pid > 0 && proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, out,
	                               (int)sizeof(*out)) == (int)sizeof(*out);
}

static int
proc_path_of(pid_t pid, char *buf, size_t cap)
{
	int len;

	if (pid <= 0 || !buf || cap == 0)
		return 0;
	len = proc_pidpath(pid, buf, (uint32_t)cap);
	if (len <= 0 || (size_t)len >= cap)
		return 0;
	buf[len] = '\0';
	return 1;
}

static int
proc_alive(pid_t pid)
{
	return pid > 0 && kill(pid, 0) == 0;
}

static int
proc_list_pids(pid_t **out, size_t *count)
{
	int est, n, bytes, i;
	int *buf;
	pid_t *pids;
	size_t keep = 0;

	*out = NULL;
	*count = 0;
	if ((est = proc_listallpids(NULL, 0)) <= 0)
		return -1;
	bytes = (est + 64) * (int)sizeof(*buf);
	buf = emalloc((size_t)bytes);
	if ((n = proc_listallpids(buf, bytes)) <= 0) {
		free(buf);
		return -1;
	}
	pids = ecalloc((size_t)n, sizeof(*pids));
	for (i = 0; i < n; i++)
		if (buf[i] > 0)
			pids[keep++] = (pid_t)buf[i];
	free(buf);
	if (keep > 1)
		qsort(pids, keep, sizeof(*pids), pid_cmp);
	*out = pids;
	*count = keep;
	return 0;
}

static int
proc_list_children(pid_t pid, pid_t **out, size_t *count)
{
	int buf[256];
	int n, i;
	pid_t *pids;
	size_t keep = 0;

	*out = NULL;
	*count = 0;
	n = proc_listchildpids(pid, buf, (int)sizeof(buf));
	if (n <= 0)
		return 0;
	pids = ecalloc((size_t)n, sizeof(*pids));
	for (i = 0; i < n; i++)
		if (buf[i] > 0)
			pids[keep++] = (pid_t)buf[i];
	*out = pids;
	*count = keep;
	return 0;
}

static pid_t
proc_find(const char *name)
{
	pid_t *pids = NULL;
	size_t i, n = 0;
	uid_t uid = getuid();
	pid_t found = 0;

	if (proc_list_pids(&pids, &n) < 0)
		return 0;
	for (i = 0; i < n; i++) {
		struct proc_bsdinfo info;
		const char *full;

		if (!proc_info(pids[i], &info))
			continue;
		if (info.pbi_uid != uid || info.pbi_status == SZOMB)
			continue;
		full = info.pbi_name[0] ? info.pbi_name : info.pbi_comm;
		if (!strcmp(full, name)) {
			found = pids[i];
			break;
		}
	}
	free(pids);
	return found;
}

static void
sleep_ms(int ms)
{
	struct timespec req, rem;

	if (ms <= 0)
		return;
	req.tv_sec = ms / 1000;
	req.tv_nsec = (long)(ms % 1000) * 1000000L;
	while (nanosleep(&req, &rem) < 0 && errno == EINTR)
		req = rem;
}

static long long
mono_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
		return 0;
	return (long long)ts.tv_sec * 1000LL +
	       (long long)ts.tv_nsec / 1000000LL;
}

static int
proc_exited(pid_t pid, int timeout_ms)
{
	struct kevent change, event;
	struct timespec limit, *tp = NULL;
	long long deadline = 0, left;
	int q, n;

	if (pid <= 0)
		return 1;
	if ((q = kqueue()) < 0)
		return -1;
	EV_SET(&change, (uintptr_t)pid, EVFILT_PROC, EV_ADD | EV_ONESHOT,
	       NOTE_EXIT, 0, NULL);
	if (kevent(q, &change, 1, NULL, 0, NULL) < 0) {
		n = errno == ESRCH ? 1 : -1;
		close(q);
		return n;
	}
	if (timeout_ms >= 0)
		deadline = mono_ms() + timeout_ms;
	for (;;) {
		if (timeout_ms >= 0) {
			left = deadline - mono_ms();
			if (left < 0)
				left = 0;
			limit.tv_sec = (time_t)(left / 1000);
			limit.tv_nsec = (long)((left % 1000) * 1000000L);
			tp = &limit;
		}
		n = kevent(q, NULL, 0, &event, 1, tp);
		if (n >= 0)
			break;
		if (errno != EINTR) {
			close(q);
			return -1;
		}
	}
	close(q);
	return n > 0 ? 1 : 0;
}

static int
setup_fd_action(posix_spawn_file_actions_t *act, int fd, const char *path,
                int trunc, int inherit)
{
	int flags;

	if (!path)
		return inherit ? posix_spawn_file_actions_addinherit_np(act,
		                                                        fd) :
		                 0;
	flags = fd == STDIN_FILENO ?
	                O_RDONLY :
	                (O_WRONLY | O_CREAT | (trunc ? O_TRUNC : O_APPEND));
	return posix_spawn_file_actions_addopen(act, fd, path, flags, 0644);
}

static int
proc_spawn_io(char *const argv[], const struct rt_io *io, pid_t *pid_out)
{
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	int act_ok = 0, attr_ok = 0, err = 0;
	pid_t pid = -1;
	const char *in_p = io && io->in_path ? io->in_path : "/dev/null";
	const char *out_p = io ? io->out_path : NULL;
	const char *err_p = io ? io->err_path : NULL;
	int trunc = io ? io->out_trunc : 0;
	int err_to_out = io ? io->err_to_out : 0;

	if ((err = posix_spawn_file_actions_init(&act)))
		goto fail;
	act_ok = 1;
	if ((err = setup_fd_action(&act, STDIN_FILENO, in_p, 0, 0)))
		goto fail;
	if ((err = setup_fd_action(&act, STDOUT_FILENO, out_p, trunc, 1)))
		goto fail;
	if (err_to_out) {
		if ((err = posix_spawn_file_actions_adddup2(
			     &act, STDOUT_FILENO, STDERR_FILENO)))
			goto fail;
	} else {
		if ((err = setup_fd_action(&act, STDERR_FILENO, err_p, trunc,
		                           1)))
			goto fail;
	}
	if ((err = posix_spawnattr_init(&attr)))
		goto fail;
	attr_ok = 1;
	if ((err = posix_spawnattr_setflags(&attr,
	                                    POSIX_SPAWN_CLOEXEC_DEFAULT)))
		goto fail;
	err = posix_spawnp(&pid, argv[0], &act, &attr, argv, environ);
fail:
	if (act_ok)
		posix_spawn_file_actions_destroy(&act);
	if (attr_ok)
		posix_spawnattr_destroy(&attr);
	if (err) {
		errno = err;
		return -1;
	}
	*pid_out = pid;
	return 0;
}

static int
proc_wait(pid_t pid)
{
	int status;

	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return 127;
	return WIFEXITED(status) ? WEXITSTATUS(status) :
	                           128 + WTERMSIG(status);
}

static int
proc_run_io(char *const argv[], const struct rt_io *io)
{
	pid_t pid = -1;

	if (proc_spawn_io(argv, io, &pid) < 0)
		return 127;
	return proc_wait(pid);
}

static const char *
runtime_app(const char *name)
{
	return mak4_starts(name, "finder-") ? "Finder" : "Dock";
}

static char *
runtime_dylib(const struct rt_ctx *ctx, const char *name)
{
	return pathf("%s/build/%s.dylib", ctx->root, name);
}

static int
is_known_runtime(const char *name)
{
	size_t i;

	for (i = 0; i < LEN(known_runtimes); i++)
		if (!strcmp(known_runtimes[i], name))
			return 1;
	return 0;
}

static int
list_suffix(const char *dir_path, const char *suffix, struct vec *out)
{
	DIR *d;
	struct dirent *ent;

	memset(out, 0, sizeof(*out));
	if (!(d = opendir(dir_path)))
		return -1;
	while ((ent = readdir(d))) {
		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
			continue;
		if (has_suffix(ent->d_name, suffix))
			vpush(out, ent->d_name);
	}
	closedir(d);
	if (out->n > 1)
		qsort(out->v, out->n, sizeof(*out->v), mak4_name_cmp);
	return 0;
}

static char *
cquote(const char *v)
{
	size_t i, len = strlen(v), cap = len * 2 + 3;
	char *out = emalloc(cap), *w = out;

	*w++ = '"';
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)v[i];

		if (c == '\\' || c == '"') {
			*w++ = '\\';
			*w++ = (char)c;
		} else if (c == '\n') {
			*w++ = '\\';
			*w++ = 'n';
		} else if (c == '\r') {
			*w++ = '\\';
			*w++ = 'r';
		} else if (c == '\t') {
			*w++ = '\\';
			*w++ = 't';
		} else {
			*w++ = (char)c;
		}
	}
	*w++ = '"';
	*w = '\0';
	return out;
}

static char *
make_temp_file(const char *tag)
{
	const char *tmp = getenv("TMPDIR");
	char *tmpl;
	size_t len;
	int fd;

	if (!tmp || !*tmp)
		tmp = "/tmp";
	tmpl = pathf("%s/mak4-%s.XXXXXX", tmp, tag);
	len = strlen(tmpl);
	while (len > 1 && tmpl[len - 1] == '/')
		tmpl[--len] = '\0';
	if ((fd = mkstemp(tmpl)) < 0) {
		free(tmpl);
		return NULL;
	}
	close(fd);
	return tmpl;
}

static void
dump_file_stderr(const char *path)
{
	char *text = read_text(path);

	if (text) {
		fputs(text, stderr);
		free(text);
	}
}

static int
runtime_call(const struct rt_ctx *ctx, const char *port, int argc, char **argv,
             const struct rt_io *io)
{
	struct vec a = { 0 };
	int rc;

	vpush(&a, ctx->call_tool);
	vpush(&a, port);
	vpushv(&a, argc, argv);
	rc = proc_run_io(vargv(&a), io);
	vfree(&a);
	return rc;
}

static int
runtime_ping(const struct rt_ctx *ctx, const char *port)
{
	static const struct rt_io quiet = { "/dev/null", "/dev/null",
	                                    "/dev/null", 0, 0 };
	char *args[1] = { "ping" };

	return runtime_call(ctx, port, 1, args, &quiet) == 0;
}

static void
runtime_release_port(const struct rt_ctx *ctx, const char *port)
{
	static const struct rt_io quiet = { "/dev/null", "/dev/null",
	                                    "/dev/null", 0, 0 };
	char *args[1] = { "release" };

	runtime_call(ctx, port, 1, args, &quiet);
}

static pid_t
runtime_pid(const struct rt_ctx *ctx, const char *app)
{
	pid_t p = ctx->find_proc(app);

	if (p <= 0)
		warnf("%s is not running.", app);
	return p;
}

static pid_t
runtime_launched(const struct rt_ctx *ctx, const char *app)
{
	int i;

	for (i = 0; i < 1000; i++) {
		pid_t p = ctx->find_proc(app);

		if (p > 0)
			return p;
		sleep_ms(10);
	}
	warnf("%s is not running.", app);
	return 0;
}

static int
parse_loaded_text(const char *text, char *pid_out, size_t pid_cap,
                  char *port_out, size_t port_cap)
{
	const char *p = text;
	size_t n;

	pid_out[0] = '\0';
	port_out[0] = '\0';
	if (!p)
		return 0;
	n = strcspn(p, " \t\r\n");
	if (n >= pid_cap)
		n = pid_cap - 1;
	memcpy(pid_out, p, n);
	pid_out[n] = '\0';
	p += strcspn(p, " \t\r\n");
	p += strspn(p, " \t\r\n");
	n = strcspn(p, " \t\r\n");
	if (n >= port_cap)
		n = port_cap - 1;
	memcpy(port_out, p, n);
	port_out[n] = '\0';
	return 1;
}

static int
runtime_record(const char *state, const char *name, char *pid_out,
               size_t pid_cap, char *port_out, size_t port_cap)
{
	char *path = pathf("%s/%s.loaded", state, name);
	char *text = read_text(path);
	int ok = 0;

	free(path);
	if (text) {
		ok = parse_loaded_text(text, pid_out, pid_cap, port_out,
		                       port_cap);
		free(text);
	} else {
		pid_out[0] = '\0';
		port_out[0] = '\0';
	}
	return ok;
}

static int
runtime_loaded(const struct rt_ctx *ctx, const char *name, const char *pid_str,
               char *port_out, size_t port_cap)
{
	char rec_pid[64];

	if (!pid_str || !*pid_str)
		return 0;
	if (!runtime_record(ctx->state, name, rec_pid, sizeof(rec_pid),
	                    port_out, port_cap))
		return 0;
	return !strcmp(rec_pid, pid_str) && port_out[0] != '\0';
}

static int
runtime_mark(const char *state, const char *name, pid_t pid, const char *port)
{
	char *path = pathf("%s/%s.loaded", state, name);
	char *tmp = pathf("%s.%d", path, (int)getpid());
	char *body = pid > 0 ? pathf("%d %s\n", (int)pid, port) :
	                       pathf(" %s\n", port);
	int rc = 0;

	if (mak4_write_text(tmp, body) < 0 || rename(tmp, path) < 0) {
		unlink(tmp);
		rc = -1;
	}
	free(body);
	free(tmp);
	free(path);
	return rc;
}

static int
stage_dylib_copy(const char *src, const char *dst)
{
	char *tmp;
	int rc = 0;

	if (access(dst, F_OK) == 0)
		return 0;
	tmp = pathf("%s.tmp.%d", dst, (int)getpid());
	if (mak4_copy_file(src, tmp, 0) < 0 || rename(tmp, dst) < 0) {
		unlink(tmp);
		rc = -1;
	}
	free(tmp);
	return rc;
}

static int
spawn_inject(const struct rt_ctx *ctx, int nprefix, char *const *prefix,
             int ndylibs, char *const *dylibs, const struct rt_io *io,
             int async, pid_t *pid_out)
{
	struct vec a = { 0 };
	int i, rc = 0;
	pid_t child = -1;

	vpush(&a, ctx->inject_tool);
	for (i = 0; i < nprefix; i++)
		vpush(&a, prefix[i]);
	for (i = 0; i < ndylibs; i++)
		vpush(&a, dylibs[i]);
	if (async) {
		rc = proc_spawn_io(vargv(&a), io, &child);
		if (pid_out)
			*pid_out = child;
	} else {
		rc = proc_run_io(vargv(&a), io);
	}
	vfree(&a);
	return rc;
}

static int
lldb_spawn(const struct vec *lines, const char *log, char **cmd_path_out,
           pid_t *pid_out)
{
	char *cmd_path = make_temp_file("lldb");
	struct vec buf = { 0 };
	size_t i, total = 0, off = 0;
	char *text;
	struct rt_io io;
	int rc;

	(void)buf;
	if (!cmd_path)
		return -1;
	for (i = 0; i < lines->n; i++)
		total += strlen(lines->v[i]) + 1;
	text = emalloc(total + 1);
	for (i = 0; i < lines->n; i++) {
		size_t n = strlen(lines->v[i]);

		memcpy(text + off, lines->v[i], n);
		off += n;
		text[off++] = '\n';
	}
	text[off] = '\0';
	if (mak4_write_text(cmd_path, text) < 0) {
		free(text);
		unlink(cmd_path);
		free(cmd_path);
		return -1;
	}
	free(text);
	io.in_path = "/dev/null";
	io.out_path = log;
	io.err_path = NULL;
	io.out_trunc = 0;
	io.err_to_out = 1;
	{
		char *argv[7] = { "/usr/bin/xcrun", "lldb", "-x", "-b", "-s",
		                  cmd_path,         NULL };

		rc = proc_spawn_io(argv, &io, pid_out);
	}
	if (rc < 0) {
		unlink(cmd_path);
		free(cmd_path);
		return -1;
	}
	*cmd_path_out = cmd_path;
	return 0;
}

static void
push_lldb_load(struct vec *lines, int ndylibs, char *const *dylibs)
{
	size_t i;
	int j;

	for (i = 0; i < LEN(lldb_fast); i++)
		vpush(lines, lldb_fast[i]);
	for (j = 0; j < ndylibs; j++) {
		char *q = cquote(dylibs[j]);

		vpushf(lines, "expr -- (void*)dlopen(%s, 2)", q);
		free(q);
	}
	vpush(lines, "process detach");
	vpush(lines, "quit");
}

static int
wait_for_debugserver(pid_t lldb_pid)
{
	int i;

	for (i = 0; i < 100; i++) {
		pid_t *children = NULL;
		size_t j, n = 0;
		int found = 0;

		proc_list_children(lldb_pid, &children, &n);
		for (j = 0; j < n; j++) {
			struct proc_bsdinfo info;

			if (proc_info(children[j], &info) &&
			    !strcmp(info.pbi_comm, "debugserver")) {
				found = 1;
				break;
			}
		}
		free(children);
		if (found)
			return 1;
		sleep_ms(50);
	}
	return 0;
}

static int
relaunch(const struct rt_ctx *ctx, const char *app, pid_t old_pid, int ndylibs,
         char *const *dylibs, const char *log)
{
	const char *injector = getenv("MAK4_INJECTOR");
	static const struct rt_io quiet = { "/dev/null", "/dev/null",
	                                    "/dev/null", 0, 0 };
	struct rt_io log_io;
	struct vec lines = { 0 };
	char *cmd_path = NULL;
	pid_t lldb_pid = -1;
	size_t i;
	int ok = 1;

	log_io.in_path = "/dev/null";
	log_io.out_path = log;
	log_io.err_path = NULL;
	log_io.out_trunc = 0;
	log_io.err_to_out = 1;
	if (!injector || !*injector)
		injector = "native";
	if (!strcmp(injector, "native")) {
		char old_buf[32];
		char *pfx[3];
		pid_t child = -1;

		snprintf(old_buf, sizeof(old_buf), "%d",
		         old_pid > 0 ? (int)old_pid : 0);
		pfx[0] = "--launch";
		pfx[1] = (char *)app;
		pfx[2] = old_buf;
		if (spawn_inject(ctx, 3, pfx, ndylibs, dylibs, &log_io, 1,
		                 &child) == 0) {
			if (old_pid > 0) {
				int k;

				kill(old_pid, SIGTERM);
				for (k = 0; k < 20 && proc_alive(old_pid); k++)
					sleep_ms(100);
				if (proc_alive(old_pid))
					kill(old_pid, SIGKILL);
			} else if (!strcmp(app, "Finder")) {
				char *open_argv[4] = { "/usr/bin/open", "-b",
				                       "com.apple.finder",
				                       NULL };

				proc_run_io(open_argv, &quiet);
			}
			return proc_wait(child) == 0;
		}
	}
	for (i = 0; i < LEN(lldb_fast); i++)
		vpush(&lines, lldb_fast[i]);
	vpushf(&lines, "process attach --name %s --waitfor", app);
	vpush(&lines, "breakpoint set -n NSApplicationMain");
	vpush(&lines, "process continue");
	vpush(&lines, "breakpoint delete --force");
	push_lldb_load(&lines, ndylibs, dylibs);
	if (lldb_spawn(&lines, log, &cmd_path, &lldb_pid) < 0) {
		vfree(&lines);
		return 0;
	}
	vfree(&lines);
	if (old_pid <= 0) {
		proc_wait(lldb_pid);
	} else {
		wait_for_debugserver(lldb_pid);
		sleep_ms(300);
		kill(old_pid, SIGTERM);
		if (proc_exited(lldb_pid, 30000) > 0) {
			proc_wait(lldb_pid);
		} else {
			char *open_argv[4] = { "/usr/bin/open", "-b",
			                       "com.apple.finder", NULL };
			pid_t new_pid;

			kill(lldb_pid, SIGTERM);
			proc_wait(lldb_pid);
			proc_run_io(open_argv, &quiet);
			new_pid = runtime_launched(ctx, app);
			if (new_pid > 0) {
				char new_buf[32];
				char *pfx[1];

				sleep_ms(1000);
				snprintf(new_buf, sizeof(new_buf), "%d",
				         (int)new_pid);
				pfx[0] = new_buf;
				spawn_inject(ctx, 1, pfx, ndylibs, dylibs,
				             &log_io, 0, NULL);
			} else {
				ok = 0;
			}
		}
	}
	unlink(cmd_path);
	free(cmd_path);
	return ok;
}

static void
free_missing(struct rt_missing *m, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		free(m[i].name);
		free(m[i].port);
		free(m[i].dylib);
	}
	free(m);
}

static void
prune_old_dylibs(const char *state, const char *name, const char *keep_path)
{
	struct vec files;
	char *prefix = pathf("%s-", name);
	size_t i, plen = strlen(prefix);

	if (list_suffix(state, ".dylib", &files) == 0) {
		for (i = 0; i < files.n; i++) {
			char *full;

			if (strncmp(files.v[i], prefix, plen))
				continue;
			full = pathf("%s/%s", state, files.v[i]);
			if (strcmp(full, keep_path) != 0)
				unlink(full);
			free(full);
		}
		vfree(&files);
	}
	free(prefix);
}

static int
runtime_load(const struct rt_ctx *ctx, int nnames, char **names,
             const char *mode_in, const char *dylib_override,
             pid_t pid_override)
{
	const char *mode = (mode_in && *mode_in) ? mode_in : "0";
	const char *app = runtime_app(names[0]);
	const char *injector = getenv("MAK4_INJECTOR");
	struct rt_missing *missing = NULL;
	char **sums = NULL, **dylibs = NULL;
	char *log = NULL;
	size_t nmissing = 0, j;
	pid_t pid = 0;
	int all, i, ok = 0;

	if (nnames <= 0)
		return 0;
	if (!injector || !*injector)
		injector = "native";
	if (strcmp(injector, "native") != 0 && strcmp(injector, "lldb") != 0) {
		warnf("MAK4_INJECTOR must be native or lldb.");
		return 0;
	}
	if (strcmp(mode, "wait") != 0) {
		pid = pid_override > 0 ? pid_override : ctx->find_proc(app);
		if (pid <= 0 &&
		    (!strcmp(mode, "1") || !strcmp(mode, "force"))) {
			mode = "wait";
		} else if (pid <= 0) {
			warnf("%s is not running.", app);
			return 0;
		}
	}
	if (!file_executable(ctx->call_tool)) {
		warnf("missing %s", ctx->call_tool);
		return 0;
	}
	if (!strcmp(injector, "native") &&
	    !file_executable(ctx->inject_tool)) {
		warnf("missing %s", ctx->inject_tool);
		return 0;
	}
	mkdir_p(ctx->state);
	sums = ecalloc((size_t)nnames, sizeof(*sums));
	missing = ecalloc((size_t)nnames, sizeof(*missing));
	all = !strcmp(mode, "wait") || !strcmp(mode, "force");
	for (i = 0; i < nnames; i++) {
		char *src = dylib_override ? copy_string(dylib_override) :
		                             runtime_dylib(ctx, names[i]);
		char md5[33];
		char *port;

		if (!file_readable(src) ||
		    mak4_file_digest(src, MAK4_MD5, md5) < 0) {
			warnf("Cannot read %s", src);
			free(src);
			goto out;
		}
		free(src);
		sums[i] = copy_string(md5);
		port = pathf("org.mak4.%s-%s", names[i], md5);
		if (!strcmp(mode, "1") && !runtime_ping(ctx, port)) {
			all = 1;
			warnf("relaunch %s: %s runtime not answering (%s)",
			      app, names[i], port);
		}
		free(port);
	}
	for (i = 0; i < nnames; i++) {
		char *port = pathf("org.mak4.%s-%s", names[i], sums[i]);

		if (!all && runtime_ping(ctx, port)) {
			runtime_mark(ctx->state, names[i], pid, port);
			free(port);
		} else {
			char *src, *dst;

			if (strcmp(mode, "wait") != 0) {
				char pid_buf[32], old_port[256];

				snprintf(pid_buf, sizeof(pid_buf), "%d",
				         (int)pid);
				if (runtime_loaded(ctx, names[i], pid_buf,
				                   old_port, sizeof(old_port)))
					runtime_release_port(ctx, old_port);
			}
			src = dylib_override ? copy_string(dylib_override) :
			                       runtime_dylib(ctx, names[i]);
			dst = pathf("%s/%s-%s.dylib", ctx->state, names[i],
			            sums[i]);
			if (stage_dylib_copy(src, dst) < 0) {
				warnf("Cannot stage %s", dst);
				free(src);
				free(dst);
				free(port);
				goto out;
			}
			free(src);
			missing[nmissing].name = copy_string(names[i]);
			missing[nmissing].port = port;
			missing[nmissing].dylib = dst;
			nmissing++;
		}
	}
	if (nmissing == 0) {
		ok = 1;
		goto out;
	}
	dylibs = ecalloc(nmissing, sizeof(*dylibs));
	for (j = 0; j < nmissing; j++)
		dylibs[j] = missing[j].dylib;
	if (!(log = make_temp_file("runtime-log"))) {
		warnf("Cannot create runtime log");
		goto out;
	}
	if (!strcmp(mode, "1") || !strcmp(mode, "wait") ||
	    !strcmp(mode, "force")) {
		if (!relaunch(ctx, app, strcmp(mode, "wait") ? pid : 0,
		              (int)nmissing, dylibs, log)) {
			dump_file_stderr(log);
			warnf("Could not relaunch %s with the %s runtime.",
			      app, missing[0].name);
			goto out;
		}
		if ((pid = runtime_launched(ctx, app)) <= 0)
			goto out;
	} else {
		struct rt_io log_io;

		log_io.in_path = "/dev/null";
		log_io.out_path = log;
		log_io.err_path = NULL;
		log_io.out_trunc = 0;
		log_io.err_to_out = 1;
		if (!strcmp(injector, "native")) {
			char pid_buf[32];
			char *pfx[1];

			snprintf(pid_buf, sizeof(pid_buf), "%d", (int)pid);
			pfx[0] = pid_buf;
			spawn_inject(ctx, 1, pfx, (int)nmissing, dylibs,
			             &log_io, 0, NULL);
		} else {
			struct vec lines = { 0 };
			char *cmd_path = NULL;
			pid_t lldb_pid = -1;

			vpushf(&lines, "process attach --pid %d", (int)pid);
			vpush(&lines, "thread select 1");
			push_lldb_load(&lines, (int)nmissing, dylibs);
			if (lldb_spawn(&lines, log, &cmd_path, &lldb_pid) ==
			    0) {
				proc_wait(lldb_pid);
				unlink(cmd_path);
				free(cmd_path);
			}
			vfree(&lines);
		}
	}
	for (j = 0; j < nmissing; j++) {
		if (!runtime_ping(ctx, missing[j].port)) {
			dump_file_stderr(log);
			warnf("Could not load the %s runtime into %s; no "
			      "security settings were changed.",
			      missing[j].name, app);
			goto out;
		}
		runtime_mark(ctx->state, missing[j].name, pid,
		             missing[j].port);
		prune_old_dylibs(ctx->state, missing[j].name,
		                 missing[j].dylib);
	}
	ok = 1;
out:
	if (log) {
		unlink(log);
		free(log);
	}
	free(dylibs);
	free_missing(missing, nmissing);
	for (i = 0; i < nnames; i++)
		free(sums[i]);
	free(sums);
	return ok;
}

static int
runtime_run(const struct rt_ctx *ctx, const char *name, int do_load, int argc,
            char **argv)
{
	const char *app = runtime_app(name);
	char *fp_args[2];
	char pid_buf[32], port[256];
	pid_t pid;
	int rc = 3, i;

	if (!strcmp(name, "finder-preview") && argc == 1 &&
	    !strcmp(argv[0], "set")) {
		fp_args[0] = "set";
		fp_args[1] = (char *)ctx->root;
		argc = 2;
		argv = fp_args;
	}
	if (do_load && !runtime_load(ctx, 1, (char **)&name,
	                             getenv("MAK4_RELAUNCH"), NULL, 0))
		return 1;
	if ((pid = runtime_pid(ctx, app)) <= 0)
		return 1;
	if (!file_executable(ctx->call_tool)) {
		warnf("runtime: missing %s", ctx->call_tool);
		return 1;
	}
	snprintf(pid_buf, sizeof(pid_buf), "%d", (int)pid);
	if (runtime_loaded(ctx, name, pid_buf, port, sizeof(port))) {
		fflush(stdout);
		rc = runtime_call(ctx, port, argc, argv, NULL);
	}
	if (rc == 3) {
		for (i = 0; i < argc; i++)
			if (!strcmp(argv[i], "restore")) {
				printf("PASS: not applied in this %s "
				       "process.\n",
				       app);
				return 0;
			}
		printf("ERROR: not applied in this %s process (it may have "
		       "restarted; run on again).\n",
		       app);
		return 1;
	}
	return rc;
}

static int
is_digits(const char *s)
{
	const char *p;

	if (!s || !*s)
		return 0;
	for (p = s; *p; p++)
		if (!isdigit((unsigned char)*p))
			return 0;
	return 1;
}

static void
runtime_tidy(const struct rt_ctx *ctx)
{
	static const struct rt_io quiet = { "/dev/null", "/dev/null",
	                                    "/dev/null", 0, 0 };
	struct vec loaded = { 0 }, dylibs = { 0 }, kept = { 0 };
	struct rt_record *recs = NULL;
	uid_t uid = getuid();
	size_t i, j;

	mkdir_p(ctx->state);
	if (list_suffix(ctx->state, ".loaded", &loaded) < 0)
		return;
	recs = ecalloc(loaded.n ? loaded.n : 1, sizeof(*recs));
	for (i = 0; i < loaded.n; i++) {
		size_t flen = strlen(loaded.v[i]);
		char pid_buf[64], port_buf[256];
		char *pfx;

		recs[i].name = emalloc(flen - 7 + 1);
		memcpy(recs[i].name, loaded.v[i], flen - 7);
		recs[i].name[flen - 7] = '\0';
		recs[i].path = pathf("%s/%s", ctx->state, loaded.v[i]);
		runtime_record(ctx->state, recs[i].name, pid_buf,
		               sizeof(pid_buf), port_buf, sizeof(port_buf));
		recs[i].port = copy_string(port_buf);
		recs[i].call_pid = -1;
		pfx = pathf("org.mak4.%s-", recs[i].name);
		if (!is_known_runtime(recs[i].name)) {
			recs[i].release = 1;
		} else if (!is_digits(pid_buf) ||
		           !mak4_starts(port_buf, pfx)) {
			recs[i].stale = 1;
		} else {
			long num = strtol(pid_buf, NULL, 10);
			pid_t pid = num > 0 && num <= INT_MAX ? (pid_t)num : 0;
			struct proc_bsdinfo info;
			char pbuf[PATH_MAX], *app_sfx;

			app_sfx = pathf("/%s", runtime_app(recs[i].name));
			if (pid <= 0 ||
			    !ctx->proc_path(pid, pbuf, sizeof(pbuf)) ||
			    !proc_info(pid, &info) || info.pbi_ruid != uid ||
			    !has_suffix(pbuf, app_sfx))
				recs[i].stale = 1;
			free(app_sfx);
		}
		free(pfx);
		if ((recs[i].release || !recs[i].stale) &&
		    recs[i].port[0] != '\0' &&
		    file_executable(ctx->call_tool)) {
			char *argv[4] = {
				ctx->call_tool,
				recs[i].port,
				recs[i].release ? "release" : "ping",
				NULL,
			};
			pid_t child = -1;

			if (proc_spawn_io(argv, &quiet, &child) == 0)
				recs[i].call_pid = child;
			else
				recs[i].stale = 1;
		} else if (recs[i].release || !recs[i].stale) {
			recs[i].stale = 1;
		}
	}
	for (i = 0; i < loaded.n; i++) {
		if (recs[i].call_pid > 0) {
			int rc = proc_wait(recs[i].call_pid);

			if (rc != 0 || recs[i].release)
				recs[i].stale = 1;
		}
		if (recs[i].stale)
			unlink(recs[i].path);
		else
			vpush(&kept, recs[i].port);
		free(recs[i].name);
		free(recs[i].path);
		free(recs[i].port);
	}
	free(recs);
	vfree(&loaded);
	if (list_suffix(ctx->state, ".dylib", &dylibs) == 0) {
		for (i = 0; i < dylibs.n; i++) {
			size_t n = strlen(dylibs.v[i]);
			char *port = pathf("org.mak4.%.*s", (int)(n - 6),
			                   dylibs.v[i]);
			int keep = 0;

			for (j = 0; j < kept.n; j++)
				if (!strcmp(kept.v[j], port)) {
					keep = 1;
					break;
				}
			if (!keep) {
				char *full = pathf("%s/%s", ctx->state,
				                   dylibs.v[i]);

				unlink(full);
				free(full);
			}
			free(port);
		}
		vfree(&dylibs);
	}
	vfree(&kept);
}

static void
ctx_init(struct rt_ctx *ctx, const char *root, const char *state)
{
	ctx->root = root;
	ctx->state = state;
	ctx->call_tool = pathf("%s/build/dock-call", root);
	ctx->inject_tool = pathf("%s/build/mak4-inject", root);
	ctx->find_proc = proc_find;
	ctx->proc_path = proc_path_of;
}

static void
ctx_free(struct rt_ctx *ctx)
{
	free(ctx->call_tool);
	free(ctx->inject_tool);
}

static int
is_cmd(const char *s)
{
	return !strcmp(s, "tidy") || !strcmp(s, "load") || !strcmp(s, "run") ||
	       !strcmp(s, "loaded") || !strcmp(s, "pid") ||
	       !strcmp(s, "launched") || !strcmp(s, "app");
}

static int
is_load_mode(const char *s)
{
	return !strcmp(s, "0") || !strcmp(s, "1") || !strcmp(s, "wait") ||
	       !strcmp(s, "force");
}

static int
usage_err(void)
{
	warnf("runtime: usage: runtime [ROOT STATE] tidy | load NAME... "
	      "[MODE] | run NAME [0|1] ARG... | loaded NAME PID | pid APP | "
	      "launched APP | app NAME");
	return 2;
}

int
main(int argc, char **argv)
{
	const char *root, *state, *cmd;
	char *alloc_state = NULL;
	char **rest;
	int nrest, rc = 0;
	struct rt_ctx ctx;

	if (argc >= 2 && is_cmd(argv[1]) && !(argc >= 4 && is_cmd(argv[3]))) {
		const char *env_root = getenv("MAK4_ROOT");
		const char *env_state = getenv("MAK4_STATE_DIR");

		root = (env_root && *env_root) ? env_root : ".";
		if (env_state && *env_state) {
			state = env_state;
		} else {
			const char *tmp = getenv("TMPDIR");

			alloc_state =
				pathf("%s/mak4", (tmp && *tmp) ? tmp : "/tmp");
			state = alloc_state;
		}
		cmd = argv[1];
		rest = argv + 2;
		nrest = argc - 2;
	} else if (argc >= 4 && is_cmd(argv[3])) {
		root = argv[1];
		state = argv[2];
		cmd = argv[3];
		rest = argv + 4;
		nrest = argc - 4;
	} else {
		return usage_err();
	}
	ctx_init(&ctx, root, state);
	if (!strcmp(cmd, "tidy") && nrest == 0) {
		runtime_tidy(&ctx);
		rc = 0;
	} else if (!strcmp(cmd, "load") && nrest >= 1) {
		const char *mode = getenv("MAK4_RELAUNCH");
		const char *dylib_override = NULL;
		pid_t pid_override = 0;
		int count;

		while (nrest >= 2) {
			if (!strcmp(rest[0], "--pid") && is_digits(rest[1])) {
				pid_override =
					(pid_t)strtol(rest[1], NULL, 10);
				rest += 2;
				nrest -= 2;
			} else if (!strcmp(rest[0], "--dylib")) {
				dylib_override = rest[1];
				rest += 2;
				nrest -= 2;
			} else {
				break;
			}
		}
		if (nrest < 1) {
			ctx_free(&ctx);
			free(alloc_state);
			return usage_err();
		}
		count = nrest;
		if (nrest >= 2 && is_load_mode(rest[nrest - 1])) {
			mode = rest[nrest - 1];
			count = nrest - 1;
		}
		rc = runtime_load(&ctx, count, rest, mode, dylib_override,
		                  pid_override) ?
		             0 :
		             1;
	} else if (!strcmp(cmd, "run") && nrest >= 2) {
		int do_load = 0, shift = 1;

		if (!strcmp(rest[1], "0") || !strcmp(rest[1], "1")) {
			if (nrest < 3) {
				ctx_free(&ctx);
				free(alloc_state);
				return usage_err();
			}
			do_load = rest[1][0] == '1';
			shift = 2;
		}
		rc = runtime_run(&ctx, rest[0], do_load, nrest - shift,
		                 rest + shift);
	} else if (!strcmp(cmd, "loaded") && nrest == 2) {
		char port[256];

		if (runtime_loaded(&ctx, rest[0], rest[1], port,
		                   sizeof(port))) {
			fputs(port, stdout);
			rc = 0;
		} else {
			rc = 1;
		}
	} else if (!strcmp(cmd, "pid") && nrest == 1) {
		pid_t p = runtime_pid(&ctx, rest[0]);

		if (p > 0) {
			printf("%d\n", (int)p);
			rc = 0;
		} else {
			rc = 1;
		}
	} else if (!strcmp(cmd, "launched") && nrest == 1) {
		pid_t p = runtime_launched(&ctx, rest[0]);

		if (p > 0) {
			printf("%d\n", (int)p);
			rc = 0;
		} else {
			rc = 1;
		}
	} else if (!strcmp(cmd, "app") && nrest == 1) {
		printf("%s\n", runtime_app(rest[0]));
		rc = 0;
	} else {
		ctx_free(&ctx);
		free(alloc_state);
		return usage_err();
	}
	ctx_free(&ctx);
	free(alloc_state);
	fflush(stdout);
	return rc;
}
