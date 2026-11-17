#define _DARWIN_C_SOURCE

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <CommonCrypto/CommonDigest.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <libproc.h>
#include <mach-o/dyld.h>
#include <notify.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/proc.h>
#include <sys/event.h>
#include <sys/select.h>

#include "util.h"
#include "command.h"
#include "icons.h"
#include "theme.h"
#include "menubar/module-icons.h"
#include "process.h"
#include "panel/exit-wait.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

enum { RESTART_DOCK = 1, RESTART_FINDER = 2 };

struct jobs {
	pid_t *v;
	size_t n, cap;
};

char *argv0;
static char *root, *self, *dock_state, *panel_state, *overview_state, *panel_config, *settings;
static int verbose;
static char *run_tmp;

static int run_stdout_null(char *const argv[]);
static int run_into(char *const argv[], const char *path);
static char *capture_trim(char *const argv[]);
static int is_on(const char *name);
static int do_module(const char *name, const char *verb, int argc,
                     char **argv);
static void part_time(const char *part, uint64_t start);
static int panel_cmd(int argc, char **argv);
static int overview_cmd(int argc, char **argv);
static void silence_stdout(void);
static void silence_stderr(void);
static int menubar_icons(const char *verb, int argc, char **argv);
static int window_buttons(const char *verb, int argc, char **argv);
static int restart_requested(const char *app);
static int request_restart(const char *app);
static void restart_complete(const char *app);
static int restart_applications(unsigned mask, int wait);

static pid_t
fork_checked(void)
{
	pid_t pid;

	fflush(NULL);
	if ((pid = fork()) < 0)
		die("fork:");
	return pid;
}

char *
copy_string(const char *text)
{
	char *copy;

	copy = emalloc(strlen(text) + 1);
	return strcpy(copy, text);
}

void
vpush(struct vec *v, const char *s)
{
	if (v->n + 2 > v->cap) {
		v->cap = v->cap ? v->cap * 2 : 16;
		v->v = erealloc(v->v, v->cap * sizeof(*v->v));
	}
	v->v[v->n++] = s ? copy_string(s) : NULL;
	if (!s)
		v->n--;
}

void
vpush_owned(struct vec *v, char *s)
{
	vpush(v, NULL);
	v->v[v->n++] = s;
}

char **
vargv(struct vec *v)
{
	vpush(v, NULL);
	return v->v;
}

void
vfree(struct vec *v)
{
	size_t i;

	for (i = 0; i < v->n; i++)
		free(v->v[i]);
	free(v->v);
	v->v = NULL;
	v->n = v->cap = 0;
}

static void
jpush(struct jobs *j, pid_t pid)
{
	if (j->n == j->cap) {
		j->cap = j->cap ? j->cap * 2 : 8;
		j->v = erealloc(j->v, j->cap * sizeof(*j->v));
	}
	j->v[j->n++] = pid;
}

static void
jfree(struct jobs *j)
{
	free(j->v);
	j->v = NULL;
	j->n = j->cap = 0;
}

static void
jwait(struct jobs *j, int *failed)
{
	size_t i;
	int rc;

	for (i = 0; i < j->n; i++) {
		rc = wait_status(j->v[i]);
		if (rc && failed)
			*failed = 1;
	}
	j->n = 0;
}

char *
pathf(const char *fmt, ...)
{
	va_list ap;
	char *s;

	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) < 0)
		die("vasprintf:");
	va_end(ap);
	return s;
}

int
file_exists(const char *path)
{
	return access(path, F_OK) == 0;
}

static int
file_executable(const char *path)
{
	return access(path, X_OK) == 0;
}

char *
read_text(const char *path)
{
	FILE *fp;
	char *buf = NULL;
	size_t cap = 0, n = 0;
	ssize_t r;

	if (!(fp = fopen(path, "r")))
		return NULL;
	for (;;) {
		if (n + 4096 + 1 > cap) {
			cap = cap ? cap * 2 : 8192;
			buf = erealloc(buf, cap);
		}
		r = fread(buf + n, 1, cap - n - 1, fp);
		n += r;
		if (r == 0)
			break;
	}
	if (ferror(fp)) {
		free(buf);
		fclose(fp);
		return NULL;
	}
	fclose(fp);
	buf[n] = '\0';
	return buf;
}

static int
write_text(const char *path, const char *text)
{
	size_t len = strlen(text), off = 0;
	ssize_t w;
	int fd;

	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666)) <
	    0)
		return -1;
	while (off < len) {
		if ((w = write(fd, text + off, len - off)) < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			return -1;
		}
		off += w;
	}
	return close(fd);
}

static void
touch(const char *path)
{
	if (write_text(path, "") < 0)
		die("write %s:", path);
}

void
mkdir_p(const char *path)
{
	char tmp[PATH_MAX];
	size_t i, n;

	if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp))
		die("directory path is too long: %s", path);
	n = strlen(tmp);
	for (i = 1; i < n; i++) {
		if (tmp[i] != '/')
			continue;
		tmp[i] = '\0';
		if (mkdir(tmp, 0777) < 0 && errno != EEXIST)
			die("mkdir %s:", tmp);
		tmp[i] = '/';
	}
	if (mkdir(tmp, 0777) < 0 && errno != EEXIST)
		die("mkdir %s:", tmp);
}

static int
dir_nonempty(const char *path)
{
	DIR *d;
	struct dirent *e;
	int any = 0;

	if (!(d = opendir(path)))
		return 0;
	while ((e = readdir(d)))
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
			any = 1;
			break;
		}
	closedir(d);
	return any;
}

void
remove_tree(const char *path)
{
	struct stat st;
	DIR *d;
	struct dirent *e;
	char *child;

	if (lstat(path, &st) < 0)
		return;
	if (!S_ISDIR(st.st_mode)) {
		unlink(path);
		return;
	}
	if ((d = opendir(path))) {
		while ((e = readdir(d))) {
			if (!strcmp(e->d_name, ".") ||
			    !strcmp(e->d_name, ".."))
				continue;
			child = pathf("%s/%s", path, e->d_name);
			remove_tree(child);
			free(child);
		}
		closedir(d);
	}
	rmdir(path);
}

static int
copy_file(const char *src, const char *dst)
{
	char buf[1 << 16];
	ssize_t r, w;
	int in, out;
	struct stat st;

	if ((in = open(src, O_RDONLY)) < 0)
		return -1;
	if (fstat(in, &st) < 0) {
		close(in);
		return -1;
	}
	if ((out = open(dst, O_WRONLY | O_CREAT | O_TRUNC,
	                st.st_mode & 07777)) < 0) {
		close(in);
		return -1;
	}
	while ((r = read(in, buf, sizeof(buf))) != 0) {
		char *p = buf;

		if (r < 0) {
			if (errno == EINTR)
				continue;
			close(in);
			close(out);
			return -1;
		}
		while (r > 0) {
			if ((w = write(out, p, r)) < 0) {
				if (errno == EINTR)
					continue;
				close(in);
				close(out);
				return -1;
			}
			p += w;
			r -= w;
		}
	}
	close(in);
	return close(out);
}

void
chomp(char *s)
{
	size_t n = strlen(s);

	while (n && (s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = '\0';
}

static void
split_words(const char *s, struct vec *out)
{
	const char *p = s, *start;
	char *w;

	while (*p) {
		while (*p == ' ' || *p == '\t' || *p == '\n')
			p++;
		if (!*p)
			break;
		start = p;
		while (*p && *p != ' ' && *p != '\t' && *p != '\n')
			p++;
		w = emalloc(p - start + 1);
		memcpy(w, start, p - start);
		w[p - start] = '\0';
		vpush_owned(out, w);
	}
}

static int
has_word(const char *list, const char *word)
{
	size_t n = strlen(word);
	const char *p = list;

	while ((p = strstr(p, word))) {
		int left = p == list || p[-1] == ' ' || p[-1] == '\n' ||
		           p[-1] == '\t';
		int right = p[n] == '\0' || p[n] == ' ' || p[n] == '\n' ||
		            p[n] == '\t';

		if (left && right)
			return 1;
		p += n;
	}
	return 0;
}

static uint64_t
now_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts))
		return 0;
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static uint64_t phase_start, password_ms;

/* MAK4_TIMING=1: milliseconds since mak4 on/off started, at each phase. */
static void
phase(const char *name)
{
	if (getenv("MAK4_TIMING") && *getenv("MAK4_TIMING"))
		fprintf(stderr, "%6llu ms %s\n",
		    (unsigned long long)(now_ms() - phase_start), name);
}

static void
redirect(int target, int spec)
{
	int fd;

	if (spec == -1)
		return;
	if (spec == -2) {
		if ((fd = open("/dev/null", O_WRONLY)) < 0)
			_exit(127);
	} else {
		fd = spec;
	}
	if (dup2(fd, target) < 0)
		_exit(127);
	if (spec == -2)
		close(fd);
}

pid_t
spawn_exec(char *const argv[], int out, int err)
{
	pid_t pid;

	if ((pid = fork_checked()) < 0)
		die("fork:");
	if (pid == 0) {
		redirect(STDOUT_FILENO, out);
		redirect(STDERR_FILENO, err);
		execvp(argv[0], argv);
		fprintf(stderr, "mak4: %s: %s\n", argv[0], strerror(errno));
		_exit(127);
	}
	return pid;
}

int
wait_status(pid_t pid)
{
	int status;

	while (waitpid(pid, &status, 0) < 0) {
		if (errno == EINTR)
			continue;
		return 1;
	}
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return 128 + WTERMSIG(status);
}

int
run_inherit(char *const argv[])
{
	return wait_status(spawn_exec(argv, -1, -1));
}

int
run_null(char *const argv[])
{
	return wait_status(spawn_exec(argv, -2, -2));
}

static int
run_stdout_null(char *const argv[])
{
	return wait_status(spawn_exec(argv, -2, -1));
}

static int
run_into(char *const argv[], const char *path)
{
	int fd, rc;

	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666)) <
	    0)
		return 1;
	rc = wait_status(spawn_exec(argv, fd, fd));
	close(fd);
	return rc;
}

static char *
read_fd(int fd)
{
	char *buf = NULL;
	size_t cap = 0, n = 0;
	ssize_t r;

	for (;;) {
		if (n + 4096 + 1 > cap) {
			cap = cap ? cap * 2 : 8192;
			buf = erealloc(buf, cap);
		}
		r = read(fd, buf + n, cap - n - 1);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (r == 0)
			break;
		n += (size_t)r;
	}
	if (buf)
		buf[n] = '\0';
	else
		buf = copy_string("");
	return buf;
}

int
capture3(char *const argv[], int merge_err, int null_err, char **out)
{
	char *buf;
	pid_t pid;
	int fd[2], rc;

	*out = NULL;
	if (pipe(fd) < 0)
		return 1;
	if (fcntl(fd[0], F_SETFD, FD_CLOEXEC) < 0 ||
	    fcntl(fd[1], F_SETFD, FD_CLOEXEC) < 0)
		die("fcntl:");
	pid =
	    spawn_exec(argv, fd[1], merge_err ? fd[1] : (null_err ? -2 : -1));
	close(fd[1]);
	buf = read_fd(fd[0]);
	close(fd[0]);
	rc = wait_status(pid);
	*out = buf;
	return rc;
}

static char *
capture_trim(char *const argv[])
{
	char *out;
	int rc = capture3(argv, 0, 1, &out);

	if (rc) {
		free(out);
		return NULL;
	}
	chomp(out);
	return out;
}

static int
build_targets(const char *const *targets, size_t n)
{
	struct vec a = {0};
	size_t i;
	int rc;

	if (getenv("MAK4_BUILT") && *getenv("MAK4_BUILT"))
		return 0;
	vpush(&a, "make");
	vpush(&a, "-s");
	vpush(&a, "-C");
	vpush(&a, root);
	for (i = 0; i < n; i++)
		vpush(&a, targets[i]);
	rc = wait_status(spawn_exec(vargv(&a), 2, -1));
	vfree(&a);
	if (rc)
		die("runtime build failed");
	return rc;
}

static const char *
verb_cmd(const char *verb)
{
	if (!strcmp(verb, "on"))
		return "set";
	if (!strcmp(verb, "off"))
		return "restore";
	if (!strcmp(verb, "status"))
		return "verify";
	return verb;
}

static char *
tile_default_img(const char *kind)
{
	if (!strcmp(kind, "finder"))
		return pathf("%s/assets/icons/apps/kde/256.png", root);
	return pathf("%s/assets/icons/places", root);
}

static int
loads(const char *cmd)
{
	return !strcmp(cmd, "set") || !strcmp(cmd, "toggle");
}

static char *
panel_pid(const char *name)
{
	return pathf("%s/%s.pid", panel_state, name);
}

static int
runtime_run(int argc, char **argv)
{
	struct vec a = {0};
	int i, rc;

	vpush(&a, "luajit");
	vpush_owned(&a, pathf("%s/src/runtime", root));
	vpush(&a, root);
	vpush(&a, dock_state);
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int
runtime_capture(int argc, char **argv, char **out, int merge)
{
	struct vec a = {0};
	int i, rc;

	vpush(&a, "luajit");
	vpush_owned(&a, pathf("%s/src/runtime", root));
	vpush(&a, root);
	vpush(&a, dock_state);
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = capture3(vargv(&a), merge, !merge, out);
	vfree(&a);
	return rc;
}

static int
tidy_state(void)
{
	char *argv[] = {"tidy", NULL};

	return runtime_run(1, argv);
}

static int
dock_load(const char *mode, int argc, char **argv)
{
	struct vec a = {0};
	int i, rc;

	vpush(&a, "env");
	vpush_owned(&a, pathf("MAK4_RELAUNCH=%s", mode));
	vpush(&a, "luajit");
	vpush_owned(&a, pathf("%s/src/runtime", root));
	vpush(&a, root);
	vpush(&a, dock_state);
	vpush(&a, "load");
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int
dock_run(int argc, char **argv)
{
	struct vec a = {0};
	int i, rc;

	vpush(&a, "run");
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = runtime_run((int)a.n, a.v);
	vfree(&a);
	return rc;
}

/*
 * Runs one of the panel's commands in the Dock's background runtime.
 * A load of "1" loads the runtime first.
 */
static int
dock_panel(const char *load, const char *cmd)
{
	char *argv[] = {(char *)"dock-background", (char *)load, (char *)cmd,
	                pathf("%s/assets/panel", root)};
	int rc;

	rc = dock_run(4, argv);
	free(argv[3]);
	return rc;
}

static int
app_pid(const char *name)
{
	char *argv[] = {(char *)"pid", (char *)name, NULL};
	char *out;
	int rc;

	rc = runtime_capture(2, argv, &out, 0);
	free(out);
	return rc;
}

static int
launched_pid(const char *name)
{
	char *argv[] = {(char *)"launched", (char *)name, NULL};
	char *out;
	int rc;

	rc = runtime_capture(2, argv, &out, 0);
	free(out);
	return rc;
}

static char *
runtime_app(const char *name)
{
	char *argv[] = {(char *)"app", (char *)name, NULL};
	char *out;

	if (runtime_capture(2, argv, &out, 0)) {
		free(out);
		return NULL;
	}
	chomp(out);
	return out;
}

static int
dock_tile(const char *kind, const char *verb, const char *path)
{
	const char *cmd = verb_cmd(verb);
	char *def = NULL;
	const char *use = "";
	char load[2], *argv[5];
	int rc;

	if (!strcmp(cmd, "set")) {
		if (path && *path)
			use = path;
		else {
			def = tile_default_img(kind);
			use = def;
		}
	}
	snprintf(load, sizeof(load), "%d", loads(cmd));
	argv[0] = (char *)"dock-tile";
	argv[1] = load;
	argv[2] = (char *)kind;
	argv[3] = (char *)cmd;
	argv[4] = (char *)use;
	rc = dock_run(5, argv);
	free(def);
	return rc;
}

static int
dock_background(const char *verb, const char *dir)
{
	const char *cmd = verb_cmd(verb);
	char load[2], *def = NULL;
	const char *use;
	char *argv[4];
	int rc;

	if (!strcmp(cmd, "fade-on"))
		strcpy(load, "1");
	else
		snprintf(load, sizeof(load), "%d", loads(cmd));
	if (dir && *dir) {
		use = dir;
	} else {
		def = pathf("%s/assets/panel", root);
		use = def;
	}
	argv[0] = (char *)"dock-background";
	argv[1] = load;
	argv[2] = (char *)cmd;
	argv[3] = (char *)use;
	rc = dock_run(4, argv);
	free(def);
	return rc;
}

static void
usage(void)
{
	fputs(
	    "Usage: mak4 on|off|status\n"
	    "       mak4 MODULE [PART] on|off|status [ARGS]\n"
	    "\n"
	    "mak4 on switches to the KDE desktop: the panel, Finder, window "
	    "buttons and icon\n"
	    "theme on, the Oxygen look for Apple's menu bar and Dock off (the "
	    "panel replaces\n"
	    "both). mak4 off puts everything back. Modules already off are "
	    "not touched, and\n"
	    "the icon theme and Finder preferences are left alone when "
	    "already on.\n"
	    "\n"
	    "Modules:\n"
	    "  panel                      KDE panel replacing Apple's menu "
	    "bar and Dock\n"
	    "    size [POINTS]            read or save its thickness "
	    "(20..256)\n"
	    "    try [SECONDS]            run it for a while, then restore "
	    "(default 20)\n"
	    "  menu-bar                   Oxygen look for Apple's menu bar, "
	    "without the panel\n"
	    "    background               the bar's background\n"
	    "    extras [EXTRA...]        status icons: sound wifi bluetooth "
	    "battery\n"
	    "                             nowplaying controlcenter keyboard\n"
	    "                             audiovideo accessibility airdrop "
	    "display\n"
	    "                             hearing keyboardbrightness "
	    "musicrecognition\n"
	    "                             screenmirroring stagemanager "
	    "userswitcher\n"
	    "  dock                       Oxygen look for Apple's Dock, "
	    "without the panel\n"
	    "    background [DIR]         the Dock's background\n"
	    "    finder-icon [IMAGE]      KDE logo for Finder\n"
	    "    trash-icon [DIR]         empty and full Trash icons\n"
	    "  finder\n"
	    "    folder-previews          live previews of folder contents on "
	    "folder icons\n"
	    "    preferences              no animations, search the current "
	    "folder, no\n"
	    "                             .DS_Store on network and USB "
	    "volumes (relaunches\n"
	    "                             Finder)\n"
	    "  window-buttons [APP...]    Oxygen close, minimize and maximize "
	    "buttons\n"
	    "  icon-theme [NAME...]       Oxygen app and folder icons (kept "
	    "across restarts)\n"
	    "    list                     the apps and folders it changes\n"
	    "    update                   cover icons macOS rendered since, "
	    "then apply\n"
	    "\n"
	    "Single icons:\n"
	    "  app-icon --help            set or restore one app's icon\n"
	    "  folder-icon --help         set or restore folder, drive or "
	    "file type icons\n"
	    "\n"
	    "Other:\n"
	    "  build                      build and update the installation\n"
	    "  -v                         with on, off or status: the time of "
	    "each step\n"
	    "  -h, --help                 this help\n"
	    "  --version                  the installed build\n"
	    "\n"
	    "Examples: mak4 on\n"
	    "          mak4 dock trash-icon off\n"
	    "          mak4 menu-bar extras off wifi bluetooth\n"
	    "          mak4 window-buttons on Finder\n"
	    "          mak4 panel size 64\n"
	    "\n"
	    "See man mak4 for details.\n",
	    stdout);
}

/* One broker per user and checkout; the SHA-256 prefix also separates
 * brokers whose command allowlist predates build/mak4-windowserver. */
static char *
root_socket(void)
{
	unsigned char md[CC_SHA256_DIGEST_LENGTH];
	char hash[33];
	int i;

	CC_SHA256(root, (CC_LONG)strlen(root), md);
	for (i = 0; i < 16; i++)
		snprintf(hash + 2 * i, 3, "%02x", md[i]);
	return pathf("/var/run/mak4/%d-%s.sock", (int)getuid(), hash);
}

int
elevate_once(void)
{
	char *sock, *argv[8];
	int rc;

	if (geteuid() == 0)
		return 0;
	if (getenv("MAK4_ADMIN_REFUSED") && *getenv("MAK4_ADMIN_REFUSED"))
		return 1;
	if (!file_exists(pathf("%s/.installed", root))) {
		const char *t[] = {"build/mak4-root", "build/mak4-askpass"};

		build_targets(t, LEN(t));
	}
	sock = root_socket();
	argv[0] = pathf("%s/build/mak4-root", root);
	argv[1] = "run";
	argv[2] = sock;
	argv[3] = NULL;
	if (run_null(argv) == 0) {
		free(argv[0]);
		free(sock);
		return 0;
	}
	free(argv[0]);

	{
		char uid[32];
		struct vec a = {0};

		snprintf(uid, sizeof(uid), "%d", (int)getuid());
		vpush(&a, "/usr/bin/sudo");
		vpush(&a, "-n");
		vpush_owned(&a, pathf("%s/build/mak4-root", root));
		vpush(&a, "serve");
		vpush(&a, sock);
		vpush(&a, uid);
		vpush(&a, root);
		rc = run_null(vargv(&a));
		vfree(&a);
		if (rc == 0) {
			free(sock);
			return 0;
		}
	}
	{
		struct vec a = {0};
		uint64_t prompt_start = now_ms();

		vpush(&a, "/usr/bin/env");
		vpush_owned(&a,
		    pathf("SUDO_ASKPASS=%s/build/mak4-askpass", root));
		vpush(&a, "/usr/bin/sudo");
		vpush(&a, "-A");
		vpush_owned(&a, pathf("%s/build/mak4-root", root));
		vpush(&a, "serve");
		vpush(&a, sock);
		vpush_owned(&a, pathf("%d", (int)getuid()));
		vpush(&a, root);
		rc = run_null(vargv(&a));
		vfree(&a);
		password_ms += now_ms() - prompt_start;
		if (rc == 0) {
			free(sock);
			return 0;
		}
	}
	free(sock);
	setenv("MAK4_ADMIN_REFUSED", "1", 1);
	fputs("mak4: administrator password not given.\n", stderr);
	return 1;
}

int
elevate_run(char *const argv[], int quiet_stdout)
{
	struct vec a = {0};
	int i, rc;

	if (geteuid() == 0) {
		rc = quiet_stdout ? run_stdout_null(argv) : run_inherit(argv);
		return rc;
	}
	if (elevate_once())
		return 1;
	vpush_owned(&a, pathf("%s/build/mak4-root", root));
	vpush(&a, "run");
	vpush_owned(&a, root_socket());
	for (i = 0; argv[i]; i++)
		vpush(&a, argv[i]);
	rc =
	    quiet_stdout ? run_stdout_null(vargv(&a)) : run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int
windowserver(const char *verb)
{
	const char *cmd = verb_cmd(verb);
	char tmp[] = "/private/tmp/mak4-menubar.XXXXXX";
	char *report, *text, *argv[6], *p, *nl;
	struct stat st;
	int status;

	{
		const char *t[] = {"build/menubar.dylib",
		                   "build/overview-wallpaper.dylib", "build/mak4-inject",
		                   "build/mak4-windowserver"};

		build_targets(t, LEN(t));
	}
	if (!mkdtemp(tmp))
		die("mkdtemp:");
	chmod(tmp, 0777);
	report = pathf("%s/report", tmp);
	argv[0] = pathf("%s/build/mak4-windowserver", root);
	argv[1] = (char *)cmd;
	argv[2] = pathf("%s/build/menubar.dylib", root);
	argv[3] = pathf("%s/assets/panel", root);
	argv[4] = report;
	argv[5] = NULL;
	status = elevate_run(argv, 1);
	free(argv[0]);
	free(argv[2]);
	free(argv[3]);
	if (stat(report, &st) == 0) {
		if ((text = read_text(report))) {
			fputs(text, stdout);
			for (p = text; p && *p; p = nl + 1) {
				nl = strchr(p, '\n');
				if (!strncmp(p, "ERROR:", 6))
					status = 1;
				if (!nl)
					break;
			}
			free(text);
		} else {
			fprintf(
			    stderr,
			    "ERROR: cannot read WindowServer report for %s\n",
			    cmd);
			status = 1;
		}
	} else {
		fputs("No report from WindowServer.\n", stderr);
		status = 1;
	}
	if (status) {
		char *logpath = pathf("%s.log", report);
		char *logtext = read_text(logpath);
		if (logtext && *logtext)
			fputs(logtext, stderr);
		free(logtext);
		free(logpath);
	}
	free(report);
	remove_tree(tmp);
	if (status)
		fprintf(stderr, "ERROR: WindowServer %s failed\n", cmd);
	return status;
}

static const char *panel_targets[] = {
    "build/panel-session",
    "build/panel-items",
    "build/menubar-bar",
    "build/menubar-bar.dylib",
    "build/menubar-status",
    "build/menubar-status.dylib",
    "build/menubar-icons.dylib",
    "build/top-windows",
    "assets/tasks/pieces.tsv",
    "assets/panel/pieces.tsv",
    "assets/panel/solid/pieces.tsv",
};

static char *
panel_config_path(void)
{
	const char *env = getenv("MAK4_MENU_CONFIG");

	if (env && *env)
		return copy_string(env);
	if (file_exists(panel_config))
		return copy_string(panel_config);
	return pathf("%s/config/panel.json", root);
}

static int
panel_process(int argc, char **argv)
{
	struct vec a = {0};
	int i, rc;

	vpush(&a, "luajit");
	vpush_owned(&a, pathf("%s/src/panel-process", root));
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int
panel_alive(const char *name)
{
	char *argv[2];
	int rc;

	argv[0] = (char *)"alive";
	argv[1] = panel_pid(name);
	rc = panel_process(2, argv);

	free(argv[1]);
	return rc;
}

static pid_t
panel_stop_start(const char *name)
{
	struct vec a = {0};
	pid_t pid;

	vpush(&a, "luajit");
	vpush_owned(&a, pathf("%s/src/panel-process", root));
	vpush(&a, !strcmp(name, "host") ? "drain" : "stop");
	vpush_owned(&a, panel_pid(name));
	pid = spawn_exec(vargv(&a), -1, -1);
	vfree(&a);
	return pid;
}

static int
panel_stop(const char *name)
{
	return wait_status(panel_stop_start(name));
}

static pid_t
panel_spawn_start(const char *name, int argc, char **argv, int serving)
{
	struct vec a = {0};
	pid_t pid;
	int i;

	if (serving >= 0) {
		vpush(&a, "env");
		vpush_owned(&a, pathf("MAK4_PANEL_SERVING_FD=%d", serving));
	}
	vpush(&a, "luajit");
	vpush_owned(&a, pathf("%s/src/panel-process", root));
	vpush(&a, "spawn");
	vpush_owned(&a, panel_pid(name));
	vpush_owned(&a, pathf("%s/%s.log", panel_state, name));
	vpush_owned(&a, pathf("%s/build/panel-session", root));
	/* Only the host's death leaves the desktop without a bar or Dock. */
	if (!strcmp(name, "host"))
		vpush(&a, "--guard");
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	pid = spawn_exec(vargv(&a), -1, -1);
	vfree(&a);
	return pid;
}

static int
panel_spawn(const char *name, int argc, char **argv)
{
	return wait_status(panel_spawn_start(name, argc, argv, -1));
}

static int
panel_status(const char *verb, const char *log, int argc, char **argv)
{
	struct vec a = {0};
	int i, rc;

	vpush(&a, "luajit");
	vpush_owned(&a, pathf("%s/src/status-owners", root));
	vpush(&a, verb);
	if (!strcmp(verb, "apply")) {
		vpush_owned(&a, pathf("%s/build/top-windows", root));
		vpush_owned(&a, pathf("%s/status.pids", panel_state));
		vpush(&a, log);
	} else {
		vpush_owned(&a, pathf("%s/status.pids", panel_state));
		vpush(&a, log);
	}
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static void
part_time(const char *part, uint64_t start)
{
	const char *dir = getenv("MAK4_PARTS");
	char *file, *body;

	if (!dir || !*dir)
		return;
	file = pathf("%s/panel-%s.time", dir, part);
	body = pathf("%llu %llu\n", (unsigned long long)start,
	             (unsigned long long)now_ms());
	write_text(file, body);
	free(body);
	free(file);
}

static void
silence_stdout(void)
{
	int fd = open("/dev/null", O_WRONLY);

	if (fd >= 0) {
		dup2(fd, STDOUT_FILENO);
		close(fd);
	}
}

static int
panel_size(int argc, char **argv, const char *cfg)
{
	const char *t[] = {"build/panel-items"};
	struct vec a = {0};
	char *dir;
	int rc;

	if (argc > 2)
		die("panel size [20..256]");
	build_targets(t, LEN(t));
	if (argc == 1) {
		vpush(&a, "env");
		vpush_owned(&a, pathf("MAK4_MENU_CONFIG=%s", cfg));
		vpush_owned(&a, pathf("%s/build/panel-items", root));
		vpush(&a, "size");
		vpush(&a, root);
		rc = run_inherit(vargv(&a));
		vfree(&a);
		return rc;
	}
	dir = copy_string(panel_config);
	mkdir_p(dirname(dir));
	free(dir);
	vpush(&a, "env");
	vpush_owned(&a, pathf("MAK4_MENU_CONFIG=%s", cfg));
	vpush_owned(&a, pathf("%s/build/panel-items", root));
	vpush(&a, "configure");
	vpush(&a, root);
	vpush(&a, panel_config);
	vpush(&a, argv[1]);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	if (rc)
		die("panel size must be an integer from 20 to 256");
	if (panel_alive("host") == 0 || panel_alive("menus") == 0) {
		char *on[] = {(char *)"on"};

		setenv("MAK4_MENU_CONFIG", panel_config, 1);
		panel_cmd(1, on);
	}
	printf("PASS: panel size %s points (saved in %s).\n", argv[1],
	       panel_config);
	return 0;
}

static int
panel_on(const char *cfg, struct vec *menus, struct vec *status_items)
{
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	uint64_t ws_start, menu_start, host_start, tray_start, status_start;
	pid_t old_menus, old_host, menu_job, host_spawn;
	pid_t height_job, tray_job, top_job;
	int rc, icon_rc, host_rc, menu_rc, status_rc, top_rc, top_fd;
	int serving[2];
	ssize_t acknowledged;
	char byte, status_setup[64], status_notice[128], *top_path;

	{
		const char *t[] = {"build/panel-session",
		                   "build/panel-items",
		                   "build/menubar-bar",
		                   "build/menubar-bar.dylib",
		                   "build/menubar-status",
		                   "build/menubar-status.dylib",
		                   "build/menubar-icons.dylib",
		                   "build/top-windows",
		                   "assets/tasks/pieces.tsv",
		                   "assets/panel/pieces.tsv",
		                   "assets/panel/solid/pieces.tsv"};

		if (build_targets(t, LEN(t)))
			return 1;
	}
	touch(pathf("%s/restore.pending", panel_state));
	old_menus = panel_stop_start("menus");
	old_host = panel_stop_start("host");
	if (wait_status(old_menus))
		die("previous Global Menu watcher did not stop");
	if (wait_status(old_host))
		die("previous panel host did not stop");
	if (file_exists(pathf("%s/status.pids", panel_state))) {
		if (panel_status("restore",
		                 pathf("%s/status.log", panel_state),
		                 (int)status_items->n, status_items->v))
			die("status view restoration failed before reload");
		touch(pathf("%s/status.pids", panel_state));
	}
	ws_start = now_ms();
	fflush(stdout);
	/* WindowServer settings do not hold up the tray or the host. */
	height_job = fork_checked();
	if (height_job == 0) {
		char *settings, *command, *save = NULL;
		int failed = 0;

		{
			struct vec a = {0};

			vpush(&a, "env");
			vpush_owned(&a,
			            pathf("MAK4_MENU_CONFIG=%s", cfg));
			vpush_owned(&a,
			            pathf("%s/build/panel-items", root));
			vpush(&a, "server-settings");
			vpush(&a, root);
			settings = capture_trim(vargv(&a));
			vfree(&a);
		}
		if (!settings || !*settings)
			failed = 1;
		command = settings ? strtok_r(settings, "\n", &save) : NULL;
		for (; command; command = strtok_r(NULL, "\n", &save))
			if (windowserver(command)) {
				fprintf(stderr,
				        "WindowServer setup failed: %s\n",
				        command);
				failed = 1;
			}
		part_time("windowserver", ws_start);
		free(settings);
		_exit(failed);
	}
	fflush(stdout);
	tray_start = now_ms();
	tray_job = fork_checked();
	if (tray_job == 0) {
		if (!(getenv("MAK4_ICONS_APPLIED") &&
		      *getenv("MAK4_ICONS_APPLIED"))) {
			silence_stdout();
			if (menubar_icons("on", 0, NULL))
				_exit(2);
		}
		part_time("icons", tray_start);
		_exit(0);
	}
	/*
	 * The host does not wait for the Global Menu: starting, it asks every
	 * owner to publish (org.mak4.panel.menu-request).
	 */
	host_start = now_ms();
	snprintf(status_setup, sizeof(status_setup), "%d.%llu", getpid(),
	    (unsigned long long)mak4_process_birth(getpid(), 1));
	snprintf(status_notice, sizeof(status_notice),
	    "org.mak4.panel.status-setup.%s", status_setup);
	if (pipe(serving) ||
	    fcntl(serving[0], F_SETFD, FD_CLOEXEC) < 0)
		die("panel transport pipe:");
	{
		struct vec a = {0};

		vpush(&a, "env");
		vpush_owned(&a, pathf("MAK4_MENU_CONFIG=%s", cfg));
		vpush_owned(&a, pathf("MAK4_STATUS_SETUP=%s", status_setup));
		vpush_owned(&a, pathf("%s/build/panel-items", root));
		vpush(&a, "panel");
		vpush(&a, root);
		host_spawn = panel_spawn_start("host", (int)a.n, a.v,
		    serving[1]);
		vfree(&a);
	}
	close(serving[1]);
	menu_start = now_ms();
	fflush(stdout);
	menu_job = fork_checked();
	if (!menu_job) {
		struct vec a = {0};
		size_t i;
		int failed;

		for (i = 0; i < menus->n; i++)
			vpush(&a, menus->v[i]);
		vpush(&a, "on");
		failed = run_inherit(vargv(&a));
		vfree(&a);
		if (!failed) {
			for (i = 0; i < menus->n; i++)
				vpush(&a, menus->v[i]);
			vpush(&a, "watch");
			failed = panel_spawn("menus", (int)a.n, a.v);
			vfree(&a);
		}
		part_time("global-menu", menu_start);
		fflush(NULL);
		_exit(failed != 0);
	}
	top_path = pathf("%s/status-owners.%d", panel_state, (int)getpid());
	top_fd = open(top_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	top_job = -1;
	if (top_fd >= 0) {
		struct vec a = {0};

		vpush_owned(&a, pathf("%s/build/top-windows", root));
		vpush(&a, "--status-owners");
		top_job = spawn_exec(vargv(&a), top_fd, -2);
		vfree(&a);
		close(top_fd);
	}
	do {
		acknowledged = read(serving[0], &byte, 1);
	} while (acknowledged < 0 && errno == EINTR);
	close(serving[0]);
	part_time("transport", host_start);
	rc = wait_status(height_job);
	icon_rc = wait_status(tray_job);
	top_rc = top_job > 0 ? wait_status(top_job) : 1;
	status_rc = acknowledged == 1 && byte == 'S' ? 0 : 1;
	status_start = now_ms();
	if (!status_rc && !rc && !icon_rc) {
		if (!top_rc)
			setenv("MAK4_STATUS_OWNERS_FILE", top_path, 1);
		status_rc = panel_status("apply",
		    pathf("%s/status.log", panel_state),
		    (int)status_items->n, status_items->v);
		unsetenv("MAK4_STATUS_OWNERS_FILE");
	}
	unlink(top_path);
	free(top_path);
	if (acknowledged == 1 && byte == 'S' &&
	    notify_post(status_notice) != NOTIFY_STATUS_OK)
		status_rc = 1;
	part_time("status", status_start);
	part_time("system-tray", tray_start);
	/* Join every starter before rollback can stop its processes. */
	host_rc = wait_status(host_spawn);
	part_time("window", host_start);
	menu_rc = wait_status(menu_job);
	if (host_rc || rc || icon_rc || status_rc || menu_rc) {
		char *off[] = {(char *)"off"};

		fprintf(stderr, "Panel setup: host exit %d, "
		    "WindowServer exit %d, icons exit %d, "
		    "status exit %d, menus exit %d\n",
		    host_rc, rc, icon_rc, status_rc, menu_rc);
		panel_cmd(1, off);
		die("panel update incomplete; replacement retired");
	}
	if (exclude && *exclude)
		printf("PASS: KDE panel on (excluded from injection: %s).\n",
		       exclude);
	else
		fputs("PASS: KDE panel on.\n", stdout);
	return 0;
}

static int
panel_off(struct vec *menus, struct vec *status_items)
{
	struct jobs jobs = {0};
	pid_t pid, menu_stop, host_stop;
	int result = 0;

	touch(pathf("%s/restore.pending", panel_state));
	menu_stop = panel_stop_start("menus");
	host_stop = panel_stop_start("host");
	if (wait_status(menu_stop))
		result = 1;
	if (wait_status(host_stop))
		result = 1;
	if (result)
		return 1;

	fflush(stdout);
	pid = fork_checked();
	if (pid == 0) {
		_exit(panel_status("restore",
		                   pathf("%s/status.log", panel_state),
		                   (int)status_items->n, status_items->v)
		          ? 1
			  : 0);
	}
	jpush(&jobs, pid);
	fflush(stdout);
	pid = fork_checked();
	if (pid == 0) {
		struct vec a = {0};
		int restore = 0, rc;
		size_t i;

		silence_stdout();
		for (i = 0; i < menus->n; i++)
			vpush(&a, menus->v[i]);
		vpush(&a, "off");
		rc = run_inherit(vargv(&a));
		vfree(&a);
		if (rc) {
			fputs("ERROR: native app menu restoration failed\n",
			      stderr);
			restore = 1;
		}
		if (windowserver("kawase-off"))
			restore = 1;
		if (windowserver("outputs-restore"))
			restore = 1;
		_exit(restore);
	}
	jpush(&jobs, pid);
	fflush(stdout);
	pid = fork_checked();
	if (pid == 0) {
		silence_stdout();
		silence_stderr();
		dock_panel("0", "frames-restore");
		dock_panel("0", "fade-off");
		_exit(0);
	}
	jpush(&jobs, pid);
	jwait(&jobs, &result);

	if (!is_on("menu-bar/extras")) {
		fflush(stdout);
		pid = fork_checked();
		if (pid == 0) {
			silence_stdout();
			_exit(menubar_icons("off", 0, NULL) ? 1 : 0);
		}
		if (wait_status(pid))
			result = 1;
	}
	if (!result)
		unlink(pathf("%s/status.pids", panel_state));
	if (result) {
		fprintf(stderr, "ERROR: panel processes stopped, but native "
		        "runtime restoration failed (see %s/status.log).\n",
		        panel_state);
		return 1;
	}
	fputs(
	    "PASS: KDE panel off; Global Menu and status runtimes retired.\n",
	    stdout);
	unlink(pathf("%s/restore.pending", panel_state));
	jfree(&jobs);
	return 0;
}

static int
panel_status_command(void)
{
	char *argv[3];
	int status = 0;

	if (panel_alive("host") == 0) {
		argv[0] = pathf("%s/build/panel-items", root);
		argv[1] = "status";
		argv[2] = NULL;
		if (run_inherit(argv))
			status = 1;
		free(argv[0]);
	} else {
		fputs("ERROR: panel host not running.\n", stdout);
		status = 1;
	}
	if (windowserver("outputs-status"))
		status = 1;
	if (windowserver("kawase-status"))
		status = 1;
	if (panel_alive("menus") == 0)
		fputs("PASS: Global Menu watcher running.\n", stdout);
	else {
		fputs("ERROR: Global Menu watcher not running.\n", stdout);
		status = 1;
	}
	return status;
}

static int
panel_cmd(int argc, char **argv)
{
	char *cfg = panel_config_path();
	struct vec menus = {0}, status_items = {0};
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	int rc = 0;

	vpush(&menus, "env");
	vpush_owned(&menus, pathf("MAK4_MENU_CONFIG=%s", cfg));
	vpush_owned(&menus,
	            pathf("MAK4_MENU_EXCLUDE=%s", exclude ? exclude : ""));
	vpush(&menus, "MAK4_MENU_INITIALIZED=1");
	vpush_owned(&menus, pathf("%s/build/menubar-bar", root));
	vpush(&menus, root);
	vpush(&status_items, "env");
	vpush_owned(&status_items, pathf("MAK4_MENU_CONFIG=%s", cfg));
	vpush_owned(&status_items, pathf("%s/build/menubar-status", root));
	vpush(&status_items, root);
	mkdir_p(panel_state);

	if (!strcmp(argv[0], "size")) {
		rc = panel_size(argc, argv, cfg);
	} else if (!strcmp(argv[0], "on")) {
		rc = panel_on(cfg, &menus, &status_items);
	} else if (!strcmp(argv[0], "off")) {
		rc = panel_off(&menus, &status_items);
	} else if (!strcmp(argv[0], "status")) {
		rc = panel_status_command();
	} else {
		die("panel takes on, off, status or size [20..256]");
	}
	vfree(&menus);
	vfree(&status_items);
	free(cfg);
	return rc;
}

static int
overview_cmd(int argc, char **argv)
{
	const char *verb = argc ? argv[0] : "status";
	char *marker = pathf("%s/active", overview_state);
	int rc = 0;

	mkdir_p(overview_state);
	if (!strcmp(verb, "on")) {
		const char *targets[] = {"build/overview-wallpaper.dylib",
		                         "build/mak4-inject",
		                         "build/mak4-windowserver"};

		build_targets(targets, LEN(targets));
		rc = windowserver("overview-load");
		if (!rc)
			touch(marker);
	} else if (!strcmp(verb, "off")) {
		unlink(marker);
	} else if (!strcmp(verb, "status")) {
		if (file_exists(marker))
			puts("Overview: on");
		else
			puts("Overview: off");
	} else {
		free(marker);
		die("overview takes on, off or status");
	}
	free(marker);
	return rc;
}

static volatile sig_atomic_t preview_signal;

static void
preview_handler(int sig)
{
	preview_signal = sig;
}

/* Waits for the recorded host to exit or a handled signal. */
static void
preview_wait(void)
{
	static const int sigs[] = {SIGINT, SIGTERM, SIGHUP};
	struct kevent ev[LEN(sigs) + 1], out;
	char *path;
	FILE *f;
	long pid = 0;
	size_t i;
	int kq;

	if (panel_alive("host"))
		return;
	path = panel_pid("host");
	f = fopen(path, "r");
	free(path);
	if (f) {
		if (fscanf(f, "%ld", &pid) != 1 || pid <= 0 || pid > INT_MAX)
			pid = 0;
		fclose(f);
	}
	/* Without a pid or a kqueue, fall back to checking liveness. */
	if (!pid || (kq = kqueue()) < 0) {
		while (!preview_signal && panel_alive("host") == 0)
			usleep(100000);
		return;
	}
	EV_SET(&ev[0], pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0,
	       NULL);
	for (i = 0; i < LEN(sigs); i++)
		EV_SET(&ev[i + 1], sigs[i], EVFILT_SIGNAL, EV_ADD, 0, 0, NULL);
	/* Registration fails with ESRCH when the host already exited. */
	if (kevent(kq, ev, LEN(ev), NULL, 0, NULL) == 0)
		while (!preview_signal &&
		       kevent(kq, NULL, 0, &out, 1, NULL) < 0 &&
		       errno == EINTR)
			;
	close(kq);
}

static int
panel_preview(const char *height, const char *duration)
{
	char *dir, *cfg;

	struct sigaction sa;
	char *on[] = {(char *)"on"}, *off[] = {(char *)"off"};
	int rc, saved;

	{
		const char *t[] = {"build/panel-items"};

		build_targets(t, LEN(t));
	}
	{
		const char *tmp = getenv("TMPDIR");

		dir = pathf("%s/mak4-panel-preview.XXXXXXXX",
		            tmp && *tmp ? tmp : "/tmp");
	}
	if (!mkdtemp(dir))
		die("mkdtemp:");
	setenv("MAK4_PANEL_PREVIEW_DIRECTORY", dir, 1);
	mkdir_p(dir);
	{
		struct vec a = {0};

		vpush(&a, "env");
		vpush_owned(&a,
		            pathf("MAK4_MENU_CONFIG=%s", panel_config_path()));
		vpush_owned(&a, pathf("%s/build/panel-items", root));
		vpush(&a, "configure");
		vpush(&a, root);
		vpush_owned(&a, pathf("%s/panel.json", dir));
		vpush(&a, height);
		rc = run_inherit(vargv(&a));
		vfree(&a);
	}
	if (rc) {
		remove_tree(dir);
		free(dir);
		die("preview height must be 20..256");
		return 1;
	}
	cfg = pathf("%s/panel.json", dir);
	setenv("MAK4_MENU_CONFIG", cfg, 1);
	setenv("MAK4_PANEL_FOREGROUND", "1", 1);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = preview_handler;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);

	rc = panel_cmd(1, on);
	if (!rc && strcmp(duration, "0")) {
		panel_stop("host");
		{
			struct vec a = {0};

			vpush(&a, "env");
			vpush_owned(&a, pathf("MAK4_MENU_CONFIG=%s",
			                      getenv("MAK4_MENU_CONFIG")));
			vpush_owned(&a, pathf("%s/build/panel-items", root));
			vpush(&a, "panel");
			vpush(&a, root);
			vpush(&a, duration);
			rc = panel_spawn("host", (int)a.n, a.v);
			vfree(&a);
		}
	}
	fputs("Current integrated panel preview; Ctrl-C restores native "
	      "owners.\n",
	      stdout);
	fflush(stdout);
	if (!rc && !preview_signal)
		preview_wait();
	if (panel_cmd(1, off))
		rc = 1;
	saved = preview_signal ? 128 + preview_signal : rc;
	remove_tree(dir);
	free(cfg);
	free(dir);
	return saved;
}

static const char *menubar_icon_names[] = {
    "sound",      "wifi",          "bluetooth", "battery",
    "nowplaying", "controlcenter", "keyboard",
};
#define NICONS (LEN(menubar_icon_names) + NMODULEICONS)

static const char *
icon_name(size_t i)
{
	return i < LEN(menubar_icon_names)
	           ? menubar_icon_names[i]
	           : module_icons[i - LEN(menubar_icon_names)].name;
}

static const char *
icon_runtime(const char *icon)
{
	return !strcmp(icon, "keyboard") ? "menubar-icons-input"
	                                 : "menubar-icons-cc";
}

static int
icon_known(const char *icon)
{
	size_t i;

	for (i = 0; i < NICONS; i++)
		if (!strcmp(icon, icon_name(i)))
			return 1;
	return 0;
}

static void
write_words(const char *path, struct vec *words)
{
	struct vec unique = {0};
	size_t i, j;
	FILE *fp;

	for (i = 0; i < words->n; i++) {
		for (j = 0; j < unique.n; j++)
			if (!strcmp(unique.v[j], words->v[i]))
				break;
		if (j == unique.n)
			vpush(&unique, words->v[i]);
	}
	if (!(fp = fopen(path, "w")))
		die("open %s:", path);
	for (i = 0; i < unique.n; i++)
		if (fprintf(fp, "%s ", unique.v[i]) < 0)
			die("write %s:", path);
	if (fclose(fp) != 0)
		die("close %s:", path);
	vfree(&unique);
}

static int
menubar_icons(const char *verb, int argc, char **argv)
{
	const char *cmd = verb_cmd(verb);
	const char *state = pathf("%s/menubar-icons.on", dock_state);
	const char *assets = pathf("%s/menubar-icons", dock_state);
	struct vec on = {0};
	const char *runtimes[] = {"menubar-icons-cc", "menubar-icons-input"};
	pid_t jobs[LEN(runtimes)] = {0};
	char *text;
	int i, j, parallel, status = 0;

	if (strcmp(verb, "on") && strcmp(verb, "off") &&
	    strcmp(verb, "status") && strcmp(verb, "list"))
		die("menu-bar extras takes on, off, status or list");
	for (i = 0; i < argc; i++)
		if (!icon_known(argv[i]))
			die("unknown status icon '%s'", argv[i]);
	parallel = !strcmp(cmd, "set") || !strcmp(cmd, "restore");

	{
		const char *t[] = {"build/menubar-icons.dylib",
		                   "build/dock-call", "build/mak4-inject"};

		build_targets(t, LEN(t));
	}
	mkdir_p(dock_state);
	if ((text = read_text(state))) {
		split_words(text, &on);
		free(text);
	}
	if (!strcmp(cmd, "set")) {
		char *diffargv[] = {"diff", "-rq",
		                    pathf("%s/assets/tray", root),
		                    (char *)assets, NULL};
		int differs;

		differs = run_null(diffargv) != 0;
		free(diffargv[2]);
		if (differs) {
			remove_tree(assets);
			{
				char *ditto[] = {
				    "ditto",
				    pathf("%s/assets/tray", root),
				    (char *)assets, NULL};

				run_inherit(ditto);
				free(ditto[1]);
			}
		}
	}
	for (j = 0; j < (int)LEN(runtimes); j++) {
		struct vec icons = {0};
		char *app;

		for (i = 0; i < (argc ? argc : (int)NICONS); i++) {
			const char *icon = argc ? argv[i] : icon_name(i);

			if (strcmp(icon_runtime(icon), runtimes[j]))
				continue;
			if (!strcmp(cmd, "verify") && argc == 0) {
				int found = 0;
				size_t k;

				for (k = 0; k < on.n; k++)
					if (!strcmp(on.v[k], icon))
						found = 1;
				if (!found)
					continue;
			}
			vpush(&icons, icon);
		}
		if (icons.n == 0) {
			vfree(&icons);
			continue;
		}
		app = runtime_app(runtimes[j]);
		if (!app || app_pid(app)) {
			size_t k;

			printf("%s is not running: no ", app ? app : "app");
			for (k = 0; k < icons.n; k++)
				printf("%s%s", k ? " " : "", icons.v[k]);
			fputs(" in the menu bar.\n", stdout);
			free(app);
			vfree(&icons);
			continue;
		}
		{
			struct vec a = {0};
			char *out = NULL;
			int rc;

			vpush(&a, "run");
			vpush(&a, runtimes[j]);
			if (!strcmp(cmd, "set"))
				vpush(&a, "1");
			else
				vpush(&a, "0");
			if (!strcmp(cmd, "set")) {
				vpush(&a, "set");
				vpush(&a, assets);
			} else if (!strcmp(cmd, "list")) {
				vpush(&a, "list");
			} else {
				vpush(&a, cmd);
			}
			for (i = 0; i < (int)icons.n; i++)
				vpush(&a, icons.v[i]);
			if (parallel) {
				fflush(NULL);
				jobs[j] = fork_checked();
				if (jobs[j]) {
					vfree(&a);
					free(app);
					vfree(&icons);
					continue;
				}
			}
			rc = runtime_capture((int)a.n, a.v, &out, 1);
			vfree(&a);
			if (out)
				fputs(out, rc ? stderr : stdout);
			free(out);
			if (parallel) {
				fflush(NULL);
				_exit(rc != 0);
			}
			if (rc && strcmp(cmd, "list"))
				status = 1;
		}
		free(app);
		vfree(&icons);
	}
	for (j = 0; j < (int)LEN(jobs); j++)
		if (jobs[j] && wait_status(jobs[j]))
			status = 1;
	if (!strcmp(cmd, "set")) {
		if (argc) {
			for (i = 0; i < argc; i++)
				vpush(&on, argv[i]);
		} else {
			for (i = 0; i < (int)NICONS; i++)
				vpush(&on, icon_name(i));
		}
	} else if (!strcmp(cmd, "restore")) {
		struct vec kept = {0};

		for (i = 0; i < (int)on.n; i++) {
			int named = 0;

			for (j = 0; j < argc; j++)
				if (!strcmp(on.v[i], argv[j]))
					named = 1;
			if (argc && !named)
				vpush(&kept, on.v[i]);
		}
		vfree(&on);
		on = kept;
	} else if (!strcmp(cmd, "verify")) {
		if (on.n == 0 && argc == 0) {
			fputs("ERROR: no Oxygen status icons are on.\n",
			      stdout);
			status = 1;
		}
	}
	if (!strcmp(cmd, "set") || !strcmp(cmd, "restore"))
		write_words(state, &on);
	vfree(&on);
	free((char *)state);
	free((char *)assets);
	return status;
}

static int finder_relaunch(void);
static char *finder_features_on(void);
static int finder_relaunched(const char *features);

static void
silence_stderr(void)
{
	int fd = open("/dev/null", O_WRONLY);

	if (fd >= 0) {
		dup2(fd, STDERR_FILENO);
		close(fd);
	}
}

static int
finder_tweaks(const char *verb)
{
	static const char *tweaks[] = {
	    "com.apple.finder DisableAllAnimations -bool true",
	    "com.apple.finder FXDefaultSearchScope -string SCcf",
	    "com.apple.desktopservices DSDontWriteNetworkStores -bool true",
	    "com.apple.desktopservices DSDontWriteUSBStores -bool true",
	};
	char *dir = pathf("%s/backups/finder-tweaks", root);
	char *previous = pathf("%s/previous", dir);
	int i, ok = 1;
	int rc = 0;

	if (!strcmp(verb, "on")) {
		mkdir_p(dir);
		if (!file_exists(previous)) {
			FILE *fp = fopen(previous, "w");

			if (!fp)
				die("open %s:", previous);
			for (i = 0; i < (int)LEN(tweaks); i++) {
				char domain[256], key[256], type[64],
				    value[256];
				char *argv[] = {"defaults", "read", domain,
				                key, NULL};
				char *cur;

				if (sscanf(tweaks[i], "%255s %255s %63s %255s",
				           domain, key, type, value) != 4)
					continue;
				cur = capture_trim(argv);
				fprintf(fp, "%s\t%s\t%s\t%s\n", domain, key,
				        type, cur ? cur : "<unset>");
				free(cur);
			}
			if (ferror(fp))
				die("write Finder preferences backup:");
			if (fclose(fp) != 0)
				die("close Finder preferences backup:");
		}
		for (i = 0; i < (int)LEN(tweaks); i++) {
			char domain[256], key[256], type[64], value[256];
			char *argv[] = {"defaults", "write", domain, key,
			                type,       value,   NULL};

			if (sscanf(tweaks[i], "%255s %255s %63s %255s", domain,
			           key, type, value) != 4)
				continue;
			if (run_inherit(argv))
				rc = 1;
		}
		if (rc || finder_relaunch())
			die("Finder preferences could not be applied; backup "
			    "retained");
		fputs("PASS: Finder tweaks on: no "
		      "animations, searches the current folder, no .DS_Store "
		      "on network/USB volumes.\n",
		      stdout);
	} else if (!strcmp(verb, "off")) {
		char *text, *line, *save = NULL;

		if (!file_exists(previous)) {
			fputs("PASS: Finder tweaks were not on.\n", stdout);
			free(dir);
			free(previous);
			return 0;
		}
		text = read_text(previous);
		if (!text)
			die("read %s:", previous);
		for (line = strtok_r(text, "\n", &save); line;
		     line = strtok_r(NULL, "\n", &save)) {
			char *fields[4] = {line}, *p;
			int n;

			for (n = 1; n < 4; n++) {
				p = strchr(fields[n - 1], '\t');
				if (!p)
					die("malformed Finder preferences "
					    "backup");
				*p = '\0';
				fields[n] = p + 1;
			}
			if (n == 4) {
				char *argv[7];
				const char *value = fields[3];

				if (!strcmp(fields[3], "<unset>")) {
					char *read[] = {"defaults", "read",
					                fields[0], fields[1],
					                NULL};

					if (run_null(read))
						continue;
					argv[0] = "defaults";
					argv[1] = "delete";
					argv[2] = fields[0];
					argv[3] = fields[1];
					argv[4] = NULL;
				} else {
					if (!strcmp(fields[2], "-bool")) {
						if (!strcmp(value, "1"))
							value = "true";
						else if (!strcmp(value, "0"))
							value = "false";
					}
					argv[0] = "defaults";
					argv[1] = "write";
					argv[2] = fields[0];
					argv[3] = fields[1];
					argv[4] = fields[2];
					argv[5] = (char *)value;
					argv[6] = NULL;
				}
				if (run_inherit(argv)) {
					fprintf(stderr,
					        "ERROR: restoring Finder "
					        "preference %s %s failed\n",
					        fields[0], fields[1]);
					rc = 1;
				}
			}
		}
		free(text);
		if (rc)
			die("Finder settings restoration failed; backup "
			    "retained");
		if (finder_relaunch())
			die("Finder relaunch failed; preferences backup "
			    "retained");
		unlink(previous);
		fputs("PASS: Finder tweaks off; previous settings restored.\n",
		      stdout);
	} else if (!strcmp(verb, "status")) {
		for (i = 0; i < (int)LEN(tweaks); i++) {
			char domain[256], key[256], type[64], value[256];
			char *argv[] = {"defaults", "read", domain, key, NULL};
			char *cur;

			if (sscanf(tweaks[i], "%255s %255s %63s %255s", domain,
			           key, type, value) != 4)
				continue;
			cur = capture_trim(argv);
			if (!cur ||
			    (strcmp(cur, value) &&
			     !(!strcmp(type, "-bool") &&
			       !strcmp(value, "true") && !strcmp(cur, "1")))) {
				printf("ERROR: %s %s is '%s', not %s\n",
				       domain, key, cur ? cur : "unset",
				       value);
				ok = 0;
			}
			free(cur);
		}
		if (ok)
			fputs("PASS: Finder tweaks on.\n", stdout);
		else
			rc = 1;
	} else {
		die("finder preferences takes on, off or status");
	}
	free(dir);
	free(previous);
	return rc;
}

static int
finders_preview(const char *verb)
{
	const char *cmd = verb_cmd(verb);
	char *runtimes[] = {(char *)"finder-preview"};
	char *argv[] = {(char *)"finder-preview", (char *)"0", (char *)cmd};

	if (!strcmp(cmd, "set") && dock_load("0", 1, runtimes))
		return 1;
	return dock_run(3, argv);
}

static char *
finder_features_on(void)
{
	struct vec a = {0};
	struct vec outv = {0};
	char *out = NULL, *result;

	vpush(&a, "run");
	vpush(&a, "finder-preview");
	vpush(&a, "0");
	vpush(&a, "verify");
	if (runtime_capture((int)a.n, a.v, &out, 1) == 0)
		vpush(&outv, "folderpreview");
	vfree(&a);
	free(out);
	{
		pid_t pid = fork_checked();

		if (pid == 0) {
			char *args[] = {(char *)"Finder"};

			silence_stdout();
			silence_stderr();
			_exit(window_buttons("status", 1, args) ? 1 : 0);
		}
		if (wait_status(pid) == 0)
			vpush(&outv, "windowbuttons");
	}
	{
		size_t len = 0, i;

		for (i = 0; i < outv.n; i++)
			len += strlen(outv.v[i]) + 1;
		result = emalloc(len + 1);
		result[0] = '\0';
		for (i = 0; i < outv.n; i++) {
			strcat(result, outv.v[i]);
			strcat(result, " ");
		}
	}
	vfree(&outv);
	return result;
}

static int
finder_relaunch(void)
{
	char *was;
	char *pidargs[] = {"pid", "Finder"};
	char *pids;
	int old = 0, i, rc = 0;

	if (request_restart("Finder"))
		return 0;
	was = finder_features_on();
	if (has_word(was, "folderpreview")) {
		char *runtimes[] = {(char *)"finder-preview"};

		if (dock_load("force", 1, runtimes)) {
			free(was);
			return 1;
		}
	} else {
		if (runtime_capture(2, pidargs, &pids, 0) == 0)
			old = atoi(pids);

		if (old > 0 && kill(old, SIGTERM) < 0 && errno != ESRCH) {
			free(pids);
			free(was);
			return 1;
		}
		i = old > 0 ? mak4_exit_wait(old, 5000) : 1;
		free(pids);
		if (i != 1 || launched_pid("Finder")) {
			rc = 1;
			goto done;
		}
	}
	rc = finder_relaunched(was);
done:
	free(was);
	if (!rc)
		restart_complete("Finder");
	return rc;
}

static int
finder_relaunched(const char *features)
{
	char *copy = copy_string(features), *p, *save = NULL;
	int rc = 0;

	for (p = strtok_r(copy, " \n", &save); p;
	     p = strtok_r(NULL, " \n", &save)) {
		pid_t pid = fork_checked();

		if (pid == 0) {
			silence_stdout();
			if (!strcmp(p, "folderpreview")) {
				char *argv[] = {(char *)"finder-preview",
				                (char *)"0", (char *)"set"};

				_exit(dock_run(3, argv) ? 1 : 0);
			} else if (!strcmp(p, "windowbuttons")) {
				char *args[] = {(char *)"Finder"};

				_exit(window_buttons("on", 1, args) ? 1 : 0);
			}
			_exit(0);
		}
		if (wait_status(pid))
			rc = 1;
	}
	free(copy);
	return rc;
}

static char *
launch_plist(void)
{
	const char *home = getenv("HOME");

	return pathf("%s/Library/LaunchAgents/org.mak4.windowbuttons.plist",
	             home);
}

static char *
xml_text(const char *text)
{
	const char *p, *escape;
	char *out, *q;

	out = emalloc(strlen(text) * 5 + 1);
	q = out;
	for (p = text; *p; p++) {
		escape = *p == '&'   ? "&amp;"
		         : *p == '<' ? "&lt;"
		         : *p == '>' ? "&gt;"
		                     : NULL;
		if (escape) {
			memcpy(q, escape, strlen(escape));
			q += strlen(escape);
		} else {
			*q++ = *p;
		}
	}
	*q = '\0';
	return out;
}

/* Waits up to 5 s for the watcher's ready notification; the look-up after
 * registering catches a post that came first. */
static int
watcher_wait(const char *uid)
{
	char *name;
	struct timeval tv = {5, 0};
	fd_set set;
	uint64_t state = 0;
	int fd, token, rc;

	/*
	 * The watcher sets the name's state to its pid after its first pass,
	 * then posts. notifyd keeps state only while a token holds the name,
	 * so nonzero state means a live watcher, even if it posted before we
	 * registered. MAK4_BUTTONS_READY is the fixture's seam.
	 */
	if (getenv("MAK4_BUTTONS_READY") && *getenv("MAK4_BUTTONS_READY"))
		name = copy_string(getenv("MAK4_BUTTONS_READY"));
	else
		name = pathf("org.mak4.windowbuttons.%s.ready", uid);
	rc = notify_register_file_descriptor(name, &fd, 0, &token);
	free(name);
	if (rc != NOTIFY_STATUS_OK)
		return -1;
	rc = -1;
	if (notify_get_state(token, &state) == NOTIFY_STATUS_OK && state) {
		rc = 0;
	} else {
		FD_ZERO(&set);
		FD_SET(fd, &set);
		while ((rc = select(fd + 1, &set, NULL, NULL, &tv)) < 0 &&
		       errno == EINTR)
			;
		rc = rc > 0 ? 0 : -1;
	}
	notify_cancel(token);
	return rc;
}

static int
buttons_service(const char *verb)
{
	char *plist = launch_plist();
	const char *label = "org.mak4.windowbuttons";
	char uid[32];

	snprintf(uid, sizeof(uid), "%d", (int)getuid());
	if (!strcmp(verb, "start")) {
		char *md5a[] = {"/sbin/md5", "-q", NULL, NULL};
		char *md5b[] = {"/sbin/md5", "-q", NULL, NULL};
		char *a, *b, *build_id;
		char *printargv[] = {"/bin/launchctl", "print", NULL, NULL};
		char *printid = pathf("gui/%s/%s", uid, label);
		int needs_start = 1;

		md5a[2] = pathf("%s/build/window-buttons", root);
		md5b[2] = pathf("%s/build/window-buttons.dylib", root);
		a = capture_trim(md5a);
		b = capture_trim(md5b);
		free(md5a[2]);
		free(md5b[2]);
		build_id = pathf("%s-%s", a ? a : "0", b ? b : "0");
		free(a);
		free(b);
		printargv[2] = printid;
		if (run_null(printargv) == 0) {
			char *extract[] = {
			    "/usr/bin/plutil",
			    "-extract",
			    "EnvironmentVariables.MAK4_BUTTON_BUILD",
			    "raw",
			    plist,
			    NULL};
			char *previous = capture_trim(extract);

			if (previous && !strcmp(previous, build_id)) {
				free(previous);
				free(build_id);
				free(printid);
				free(plist);
				return 0;
			}
			free(previous);
			{
				char *boot[] = {"/bin/launchctl", "bootout",
				                printid, NULL};

				run_null(boot);
			}
			needs_start = 1;
		}
		free(printid);
		if (needs_start) {
			const char *home = getenv("HOME");
			char *agents = pathf("%s/Library/LaunchAgents", home);
			char *logs = pathf("%s/Library/Logs/mak4", home);
			char *logfile = pathf("%s/windowbuttons.log", logs);
			char *xml, *xml_root, *xml_log;
			char *bootout[] = {"/bin/launchctl", "bootout", NULL, NULL};
			char *bootstrap[5] = {"/bin/launchctl", "bootstrap",
			                      NULL};
			char *domain = pathf("gui/%s", uid);

			mkdir_p(agents);
			mkdir_p(logs);
			xml_root = xml_text(root);
			xml_log = xml_text(logfile);
			xml = pathf(
			    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
			    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST "
			    "1.0//EN\" "
			    "\"http://www.apple.com/DTDs/"
			    "PropertyList-1.0.dtd\">\n"
			    "<plist version=\"1.0\"><dict>\n"
			    "<key>Label</key><string>%s</string>\n"
			    "<key>EnvironmentVariables</key><dict>"
			    "<key>MAK4_BUTTON_BUILD</key><string>%s</string></"
			    "dict>\n"
			    "<key>ProgramArguments</key><array>"
			    "<string>%s/build/window-buttons</string>"
			    "<string>%s</string><string>watch</string></"
			    "array>\n"
			    "<key>RunAtLoad</key><true/>\n"
			    "<key>KeepAlive</key><true/>\n"
			    "<key>StandardOutPath</key><string>%s</string>\n"
			    "<key>StandardErrorPath</key><string>%s</string>\n"
			    "</dict></plist>\n",
			    label, build_id, xml_root, xml_root, xml_log,
			    xml_log);
			free(xml_root);
			free(xml_log);
			if (write_text(plist, xml) < 0)
				die("write %s:", plist);
			free(xml);
			bootout[2] = pathf("gui/%s/%s", uid, label);
			run_null(bootout);
			free(bootout[2]);
			bootstrap[2] = domain;
			bootstrap[3] = plist;
			bootstrap[4] = NULL;
			if (run_null(bootstrap))
				die("cannot start window button launch "
				    "watcher");
			free(domain);
			/* Commands race the watcher's first pass until it
			 * listens. */
			if (watcher_wait(uid))
				die("window button launch watcher did not "
				    "become ready");
			fputs("Window buttons will also apply to future GUI "
			      "app launches and at login.\n",
			      stdout);
			free(agents);
			free(logs);
			free(logfile);
		}
		free(build_id);
	} else if (!strcmp(verb, "stop")) {
		char *boot[] = {"/bin/launchctl", "bootout", NULL, NULL};

		boot[2] = pathf("gui/%s/%s", uid, label);
		run_null(boot);
		free(boot[2]);
		if (file_exists(plist))
			unlink(plist);
	} else if (!strcmp(verb, "status")) {
		char *printargv[] = {"/bin/launchctl", "print", NULL, NULL};

		printargv[2] = pathf("gui/%s/%s", uid, label);
		if (run_null(printargv) == 0) {
			fputs("Launch watcher: running.\n", stdout);
			free(printargv[2]);
			free(plist);
			return 0;
		}
		free(printargv[2]);
		fputs("ERROR: launch watcher stopped (new apps get no Oxygen "
		      "buttons).\n",
		      stdout);
		free(plist);
		return 1;
	}
	free(plist);
	return 0;
}

static int
window_buttons(const char *verb, int argc, char **argv)
{
	char *call, *uid;
	int status = 0;

	if (strcmp(verb, "on") && strcmp(verb, "off") &&
	    strcmp(verb, "status"))
		die("window-buttons takes on, off or status");
	{
		const char *t[] = {"build/window-buttons",
		                   "build/window-buttons.dylib",
		                   "build/dock-call"};

		build_targets(t, LEN(t));
	}
	if (argc == 0 && !strcmp(verb, "on")) {
		if (buttons_service("start"))
			return 1;
	}
	uid = pathf("%d", (int)getuid());
	call = pathf("org.mak4.windowbuttons.%s", uid);
	free(uid);
	{
		struct vec a = {0};
		int i;

		vpush_owned(&a, pathf("%s/build/dock-call", root));
		vpush(&a, call);
		vpush(&a, verb);
		for (i = 0; i < argc; i++)
			vpush(&a, argv[i]);
		status = run_inherit(vargv(&a));
		vfree(&a);
	}
	free(call);
	if (status == 3) {
		struct vec a = {0};
		int i;

		status = 0;
		vpush_owned(&a, pathf("%s/build/window-buttons", root));
		vpush(&a, root);
		vpush(&a, verb);
		for (i = 0; i < argc; i++)
			vpush(&a, argv[i]);
		if (run_inherit(vargv(&a)))
			status = 1;
		vfree(&a);
	}
	if (argc == 0 && !strcmp(verb, "off"))
		buttons_service("stop");
	if (argc == 0 && !strcmp(verb, "status"))
		if (buttons_service("status"))
			status = 1;
	return status;
}

static const char *modules[] = {
    "panel",
    "overview",
    "menu-bar/extras",
    "dock/background",
    "dock/finder-icon",
    "dock/trash-icon",
    "finder/preferences",
    "finder/folder-previews",
    "window-buttons",
    "icon-theme",
};

static int
starts_with(const char *s, const char *prefix)
{
	return !strncmp(s, prefix, strlen(prefix));
}

static int
wanted(const char *name)
{
	return !starts_with(name, "menu-bar/") && !starts_with(name, "dock/");
}

static const char *
label(const char *name)
{
	if (!strcmp(name, "panel"))
		return "Panel";
	if (!strcmp(name, "overview"))
		return "Overview";
	if (!strcmp(name, "menu-bar"))
		return "Menu bar";
	if (!strcmp(name, "dock"))
		return "Dock";
	if (!strcmp(name, "finder"))
		return "Finder";
	if (!strcmp(name, "dock/background"))
		return "Background";
	if (!strcmp(name, "menu-bar/extras"))
		return "Extras";
	if (!strcmp(name, "dock/finder-icon"))
		return "Finder icon";
	if (!strcmp(name, "dock/trash-icon"))
		return "Trash icon";
	if (!strcmp(name, "finder/preferences"))
		return "Preferences";
	if (!strcmp(name, "finder/folder-previews"))
		return "Folder previews";
	if (!strcmp(name, "window-buttons"))
		return "Window buttons";
	if (!strcmp(name, "icon-theme"))
		return "Icon theme";
	return name;
}

static char *
title(const char *name)
{
	const char *slash = strchr(name, '/');
	const char *second;
	char *first, *result;

	if (!slash)
		return copy_string(label(name));
	first = strndup(name, slash - name);
	second = label(name);
	if (!strcmp(second, "Background"))
		result = pathf("%s background", label(first));
	else if (!strcmp(second, "Extras"))
		result = pathf("%s extras", label(first));
	else if (starts_with(second, "Trash"))
		result = pathf("%s trash%s", label(first), second + 5);
	else if (!strcmp(second, "Preferences"))
		result = pathf("%s preferences", label(first));
	else if (starts_with(second, "Folder"))
		result = pathf("%s folder%s", label(first), second + 6);
	else
		result = pathf("%s %s", label(first), second);
	free(first);
	return result;
}

static int
persistent(const char *name)
{
	return !strcmp(name, "icon-theme") ||
	       !strcmp(name, "finder/preferences");
}

int
dir_exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static char *
mark(const char *name)
{
	char *dashed;
	size_t i;

	if (!strcmp(name, "icon-theme"))
		return pathf("%s/on/icon-theme", settings);
	dashed = copy_string(name);
	for (i = 0; dashed[i]; i++)
		if (dashed[i] == '/')
			dashed[i] = '-';
	{
		char *p = pathf("%s/on/%s", dock_state, dashed);

		free(dashed);
		return p;
	}
}

static int
is_on(const char *name)
{
	char *path;
	int rc;

	if (!strcmp(name, "panel"))
		return file_exists(pathf("%s/restore.pending", panel_state)) ||
		       panel_alive("host") == 0 || panel_alive("menus") == 0;
	if (!strcmp(name, "overview"))
		return file_exists(pathf("%s/active", overview_state));
	if (!strcmp(name, "finder/preferences"))
		return file_exists(
		    pathf("%s/backups/finder-tweaks/previous", root));
	path = mark(name);
	rc = file_exists(path);
	free(path);
	return rc;
}

static void
set_mark(const char *name, const char *state)
{
	char *path;

	if (!strcmp(name, "panel") || !strcmp(name, "overview") ||
	    !strcmp(name, "finder/preferences"))
		return;
	path = mark(name);
	if (!strcmp(state, "on"))
		touch(path);
	else
		unlink(path);
	free(path);
}

static int
do_module(const char *name, const char *verb, int argc, char **argv)
{
	if (!strcmp(name, "panel")) {
		char *args[1] = {(char *)verb};

		return panel_cmd(1, args);
	}
	if (!strcmp(name, "overview")) {
		char *args[1] = {(char *)verb};

		return overview_cmd(1, args);
	}
	if (!strcmp(name, "menu-bar/extras"))
		return menubar_icons(verb, argc, argv);
	if (!strcmp(name, "dock/background"))
		return dock_background(verb, argc ? argv[0] : NULL);
	if (!strcmp(name, "dock/finder-icon"))
		return dock_tile("finder", verb, argc ? argv[0] : NULL);
	if (!strcmp(name, "dock/trash-icon"))
		return dock_tile("trash", verb, argc ? argv[0] : NULL);
	if (!strcmp(name, "finder/preferences"))
		return finder_tweaks(verb);
	if (!strcmp(name, "finder/folder-previews"))
		return finders_preview(verb);
	if (!strcmp(name, "window-buttons"))
		return window_buttons(verb, argc, argv);
	if (!strcmp(name, "icon-theme")) {
		const char *mapped = verb;
		const char *targets[] = {"build/appicon-core",
		                         "build/foldericon-core"};
		int rc;

		if (!strcmp(verb, "on"))
			mapped = "apply";
		else if (!strcmp(verb, "off"))
			mapped = "restore";
		else if (!strcmp(verb, "status"))
			mapped = "verify";
		build_targets(targets, LEN(targets));
		rc = theme_run(root, mapped, argc, argv);
		if (rc)
			return rc;
		if (strcmp(mapped, "verify")) {
			set_mark("icon-theme",
			    !strcmp(mapped, "restore") ? "off" : "on");
			return restart_dock_finder();
		}
		return 0;
	}

	return 0;
}

static int
request_restart(const char *app)
{
	const char *dir = getenv("MAK4_RESTART_DIR");
	char *path;

	if (!dir || !*dir)
		return 0;
	path = pathf("%s/restart-%s", dir, app);
	touch(path);
	free(path);
	path = pathf("%s/restart-%s", dock_state, app);
	touch(path);
	free(path);
	return 1;
}

static int
restart_requested(const char *app)
{
	char *path = pathf("%s/restart-%s", dock_state, app);
	int requested = file_exists(path);

	free(path);
	return requested;
}

static void
restart_complete(const char *app)
{
	char *path = pathf("%s/restart-%s", dock_state, app);

	if (unlink(path) < 0 && errno != ENOENT)
		die("unlink %s:", path);
	free(path);
}

static int
restart_applications(unsigned mask, int wait)
{
	const char *apps[] = {"Dock", "Finder"};
	pid_t old[LEN(apps)] = {0};
	char *out;
	size_t i;
	int n, alive;

	for (i = 0; i < LEN(apps); i++) {
		char *args[] = {"pid", (char *)apps[i]};

		if (!(mask & (1U << i)))
			continue;
		if (runtime_capture(2, args, &out, 0) == 0)
			old[i] = (pid_t)strtol(out, NULL, 10);
		free(out);
		if (old[i] > 0 && kill(old[i], SIGTERM) < 0 && errno != ESRCH)
			return 1;
	}
	for (n = 0; n < 1000; n++) {
		alive = 0;
		for (i = 0; i < LEN(old); i++)
			if (old[i] > 0 && kill(old[i], 0) == 0)
				alive = 1;
		if (!alive)
			break;
		usleep(5000);
	}
	if (alive) {
		fputs("ERROR: Dock or Finder did not exit before runtime "
		      "reload\n",
		      stderr);
		return 1;
	}
	/*
	 * launchd starts each again (KeepAlive), but holds back a process
	 * that ran under a second (ThrottleInterval 1): a command ending in
	 * a restart need not wait for that.
	 */
	for (i = 0; wait && i < LEN(apps); i++)
		if ((mask & (1U << i)) && launched_pid(apps[i]))
			return 1;
	for (i = 0; i < LEN(apps); i++)
		if (mask & (1U << i))
			restart_complete(apps[i]);
	return 0;
}

int
restart_dock_finder(void)
{
	const char *reapply[] = {"dock/background", "dock/finder-icon",
	                         "dock/trash-icon", "finder/folder-previews"};
	size_t i;
	int result = 0;

	if (request_restart("Dock")) {
		request_restart("Finder");
		return 0;
	}
	if (restart_applications(RESTART_DOCK | RESTART_FINDER, 1))
		return 1;
	if (getenv("MAK4_RUN") && *getenv("MAK4_RUN"))
		return 0;
	if (panel_alive("host") == 0) {
		if (dock_panel("1", "fade-on"))
			result = 1;
		if (dock_panel("0", "frames-retire"))
			result = 1;
	}
	for (i = 0; i < LEN(reapply); i++)
		if (is_on(reapply[i]) && do_module(reapply[i], "on", 0, NULL))
			result = 1;
	return result;
}

static void
marks_ready(void)
{
	char *ondir = pathf("%s/on", dock_state);
	char *setdir = pathf("%s/on", settings);
	size_t i;

	if (!dir_exists(ondir)) {
		mkdir_p(ondir);
		if (file_exists(pathf("%s/applied", dock_state))) {
			for (i = 0; i < LEN(modules); i++) {
				const char *name = modules[i];

				if (!strcmp(name, "panel") ||
				    !strcmp(name, "finder/preferences") ||
				    !strcmp(name, "icon-theme"))
					continue;
				if (do_module(name, "status", 0, NULL) == 0) {
					char *path = mark(name);

					touch(path);
					free(path);
				}
			}
			unlink(pathf("%s/applied", dock_state));
		}
	}
	if (!dir_exists(setdir)) {
		mkdir_p(setdir);
		if (dir_nonempty(pathf("%s/backups/oxygen-theme", root))) {
			char *path = mark("icon-theme");

			touch(path);
			free(path);
		}
	}
	free(ondir);
	free(setdir);
}

static int
module_run(const char *name, const char *verb, int argc, char **argv)
{
	char *what = title(name);
	int rc = 0;

	marks_ready();
	if (!strcmp(verb, "on")) {
		if (argc == 0 && persistent(name) && is_on(name)) {
			printf("PASS: %s is already on (unchanged).\n", what);
			free(what);
			return 0;
		}
		rc = do_module(name, "on", argc, argv);
		if (!rc) {
			set_mark(name, "on");
			printf("PASS: %s on.\n", what);
		}
	} else if (!strcmp(verb, "off")) {
		if (argc == 0 && !is_on(name)) {
			printf("OFF: %s is already off (unchanged).\n", what);
			free(what);
			return 0;
		}
		rc = do_module(name, "off", argc, argv);
		if (!rc && argc == 0) {
			set_mark(name, "off");
			printf("OFF: %s off.\n", what);
		}
	} else if (!strcmp(verb, "status")) {
		if (argc == 0 && !is_on(name)) {
			printf("OFF: %s is off (unchanged).\n", what);
			free(what);
			return 0;
		}
		rc = do_module(name, "status", argc, argv);
		if (!rc)
			printf("PASS: %s on.\n", what);
	} else {
		rc = do_module(name, verb, argc, argv);
	}
	free(what);
	return rc;
}

static int
group_run(const char *group, const char *verb)
{
	size_t i;
	int rc = 0;

	for (i = 0; i < LEN(modules); i++) {
		if (starts_with(modules[i], group) &&
		    modules[i][strlen(group)] == '/')
			if (module_run(modules[i], verb, 0, NULL))
				rc = 1;
	}
	return rc;
}

static int have_measure;
static uint64_t step_at;

static int
included(const char *name, const char *only)
{
	if (!only || !*only)
		return 1;
	if (!strcmp(name, only))
		return 1;
	return starts_with(name, only) && name[strlen(only)] == '/';
}

static char *
job_file(const char *name)
{
	char *file = copy_string(name), *p;

	for (p = file; *p; p++)
		if (*p == '/')
			*p = '-';
	return file;
}

static void
begin(const char *what)
{
	printf("%s...", what);
	fflush(stdout);
	step_at = now_ms();
}

static void
end(void)
{
	if (verbose)
		printf(" %llu ms", (unsigned long long)(now_ms() - step_at));
	fputc('\n', stdout);
	fflush(stdout);
}

/* The job wrapper writes output, time and status; the caller only waits. */
static pid_t
job_start(const char *name, const char *verb)
{
	pid_t pid = fork_checked();

	if (pid < 0)
		die("fork:");
	if (pid != 0)
		return pid;
	{
		uint64_t start = now_ms();
		char *file = job_file(name);
		char *out = pathf("%s/%s", run_tmp, file);
		char *timing = pathf("%s/%s.time", run_tmp, file);
		char *rcfile = pathf("%s/%s.rc", run_tmp, file);
		char *peak = pathf("%s/%s.peak", run_tmp, file);
		pid_t inner = fork_checked();
		int rc;

		if (inner == 0) {
			int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0666);
			struct vec a = {0};
			char *slash;
			char *mod = NULL, *part = NULL;

			if (fd >= 0) {
				dup2(fd, STDOUT_FILENO);
				dup2(fd, STDERR_FILENO);
				close(fd);
			}
			setenv("MAK4_RUN", "1", 1);
			setenv("MAK4_PEAK", peak, 1);
			setenv("MAK4_PARTS", run_tmp, 1);
			if (have_measure)
				vpush_owned(&a,
				            pathf("%s/build/mak4-stat", root));
			if (have_measure)
				vpush(&a, "peak");
			vpush(&a, self);
			slash = strchr(name, '/');
			if (slash) {
				mod = strndup(name, slash - name);
				part = copy_string(slash + 1);
				vpush(&a, mod);
				vpush(&a, part);
				free(mod);
				free(part);
			} else {
				vpush(&a, name);
			}
			vpush(&a, verb);
			vargv(&a);
			execv(a.v[0], a.v);
			_exit(127);
		}
		rc = wait_status(inner);
		{
			char *body =
			    pathf("%llu %llu\n", (unsigned long long)start,
			          (unsigned long long)now_ms());
			char *rcbody = pathf("%d\n", rc);

			write_text(timing, body);
			write_text(rcfile, rcbody);
			free(body);
			free(rcbody);
		}
		free(file);
		free(out);
		free(timing);
		free(rcfile);
		free(peak);
		_exit(rc ? 1 : 0);
	}
	/* NOTREACHED */
}

static int
job_sync(const char *name, const char *verb)
{
	return wait_status(job_start(name, verb));
}

static void
restart_failure(const char *module, const char *message)
{
	char *name = job_file(module);
	char *path = pathf("%s/%s.rc", run_tmp, name);
	FILE *file;

	if (write_text(path, "1\n") < 0)
		die("write %s:", path);
	free(path);
	path = pathf("%s/%s", run_tmp, name);
	if (!(file = fopen(path, "a")))
		die("open %s:", path);
	if (fprintf(file, "ERROR: %s\n", message) < 0 || fclose(file) != 0)
		die("write %s:", path);
	free(path);
	free(name);
}

static void
spec_only(struct vec *a, const char *module)
{
	if (!strcmp(module, "menu-bar/extras")) {
		vpush(a, "app");
		vpush(a, "ControlCenter");
		vpush(a, "app");
		vpush(a, "TextInputMenuAgent");
	} else if (starts_with(module, "dock/")) {
		vpush(a, "app");
		vpush(a, "Dock");
	} else if (starts_with(module, "finder/")) {
		vpush(a, "app");
		vpush(a, "Finder");
	} else if (!strcmp(module, "window-buttons")) {
		vpush(a, "cmd");
		vpush_owned(
		    a, pathf("%s/build/window-buttons %s watch", root, root));
		vpush(a, "window-buttons");
		vpush(a, "output");
	}
}

static void
append_part(struct vec *a, const char *module)
{
	char *dashed = job_file(module);

	vpush(a, "--");
	vpush(a, label(module));
	vpush(a, dashed);
	spec_only(a, module);
	free(dashed);
}

static void
print_relaunches(const char *path)
{
	char *text = read_text(path), *line, *save = NULL;

	if (!text)
		return;
	for (line = strtok_r(text, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		char *name, *desc, *colon, *org;

		if (strncmp(line, "relaunch ", 9))
			continue;
		name = line + 9;
		colon = strstr(name, ": ");
		if (!colon)
			continue;
		*colon = '\0';
		desc = colon + 2;
		while ((org = strstr(desc, " (org.mak4"))) {
			char *close = strchr(org + 1, ')');

			if (!close)
				break;
			memmove(org, close + 1, strlen(close + 1) + 1);
		}
		printf("Relaunched %s (%s).\n", name, desc);
	}
	free(text);
}

static void
report_rows(const char *only, int *failed)
{
	static const char *groups[] = {"panel",          "menu-bar",
	                               "dock",           "finder",
	                               "window-buttons", "icon-theme"};
	size_t g, i;

	for (g = 0; g < LEN(groups); g++) {
		const char *name = groups[g];
		struct vec a = {0};
		int rc;

		if (only && *only) {
			const char *top = strchr(only, '/');

			if (top ? (size_t)(top - only) != strlen(name) ||
			              strncmp(only, name, strlen(name))
			        : strcmp(only, name))
				continue;
		}
		vpush_owned(&a, pathf("%s/build/mak4-report", root));
		vpush(&a, "row");
		vpush(&a, run_tmp);
		vpush(&a, label(name));
		if (!strcmp(name, "panel")) {
			vpush(&a, "panel");
			vpush(&a, "--");
			vpush(&a, "Global Menu");
			vpush(&a, "panel-global-menu");
			vpush(&a, "pidfile");
			vpush_owned(&a, pathf("%s/menus.pid", panel_state));
			vpush(&a, "menubar-bar");
			vpush(&a, "output");
			vpush(&a, "--");
			vpush(&a, "System Tray");
			vpush(&a, "panel-system-tray");
			vpush(&a, "pidlist");
			vpush_owned(&a, pathf("%s/status.pids", panel_state));
			vpush(&a, "--");
			vpush(&a, "Panel window");
			vpush(&a, "panel-window");
			vpush(&a, "pidfile");
			vpush_owned(&a, pathf("%s/host.pid", panel_state));
			vpush(&a, "panel-items");
			vpush(&a, "app");
			vpush(&a, "Dock");
			vpush(&a, "--");
			vpush(&a, "WindowServer");
			vpush(&a, "panel-windowserver");
			vpush(&a, "app");
			vpush(&a, "WindowServer");
		} else if (!strcmp(name, "menu-bar") ||
		           !strcmp(name, "dock") || !strcmp(name, "finder")) {
			vpush(&a, "-");
			for (i = 0; i < LEN(modules); i++)
				if (starts_with(modules[i], name) &&
				    modules[i][strlen(name)] == '/')
					append_part(&a, modules[i]);
		} else {
			vpush(&a, name);
			spec_only(&a, name);
		}
		rc = run_inherit(vargv(&a));
		vfree(&a);
		if (rc)
			(*failed)++;
	}
}

static int
run_all(const char *verb, const char *only)
{
	struct jobs jobs = {0}, early = {0};
	int panel_early = 0, buttons_early = 0, icons_early = 0, dock_late = 0;
	uint64_t run_start;
	int any = 0, failed = 0, rc = 0;
	size_t i;

	if (!strcmp(verb, "on"))
		printf("Starting mak4%s%s...\n", only && *only ? " " : "",
		       only && *only ? only : "");
	else if (!strcmp(verb, "off"))
		printf("Stopping mak4%s%s...\n", only && *only ? " " : "",
		       only && *only ? only : "");
	else
		printf("Checking mak4%s%s...\n", only && *only ? " " : "",
		       only && *only ? only : "");
	fflush(stdout);
	run_start = phase_start = now_ms();
	password_ms = 0;
	marks_ready();
	for (i = 0; i < LEN(modules); i++)
		if (included(modules[i], only) && is_on(modules[i]))
			any = 1;
	if (!strcmp(verb, "on") || any) {
		begin("Requesting administrator rights");
		if (elevate_once() && strcmp(verb, "off")) {
			fputc('\n', stdout);
			return 1;
		}
		end();
	}
	if (password_ms && getenv("MAK4_TIMING") && *getenv("MAK4_TIMING"))
		fprintf(stderr, "%6llu ms password\n",
		    (unsigned long long)password_ms);
	phase("administrator rights");
	{
		const char *tmp = getenv("TMPDIR");

		run_tmp =
		    pathf("%s/mak4-all.XXXXXXXX", tmp && *tmp ? tmp : "/tmp");
	}
	if (!mkdtemp(run_tmp)) {
		free(run_tmp);
		run_tmp = NULL;
		return 1;
	}
	have_measure = file_executable(pathf("%s/build/mak4-stat", root));
	/*
	 * Off: the icon cache restore needs neither the panel nor the other
	 * modules; it runs alongside them, its restarts deferred to the end.
	 */
	if (!strcmp(verb, "off") && (!only || !*only)) {
		setenv("MAK4_RESTART_DIR", run_tmp, 1);
		jpush(&early, job_start("icon-theme", "off"));
		icons_early = 1;
	}
	if (!strcmp(verb, "off") && included("panel", only)) {
		job_sync("panel", "off");
		phase("panel off");
	}
	if ((!only || !*only) &&
	    !(getenv("MAK4_BUILT") && *getenv("MAK4_BUILT")) &&
	    (!strcmp(verb, "on") || any)) {
		struct vec a = {0};
		int build_rc;

		begin("Building runtimes");
		vpush(&a, "make");
		vpush(&a, "-s");
		vpush(&a, "-C");
		vpush(&a, root);
		vpush(&a, "all");
		for (i = 0; i < LEN(panel_targets); i++)
			vpush(&a, panel_targets[i]);
		build_rc = wait_status(spawn_exec(vargv(&a), 2, -1));
		vfree(&a);
		if (build_rc) {
			fputc('\n', stdout);
			remove_tree(run_tmp);
			free(run_tmp);
			run_tmp = NULL;
			return 1;
		}
		end();
		have_measure = 1;
	}
	if (!only || !*only) {
		setenv("MAK4_BUILT", "1", 1);
		tidy_state();
	}
	phase("build and tidy");
	if ((!only || !*only) && strcmp(verb, "status"))
		setenv("MAK4_RESTART_DIR", run_tmp, 1);
	if (!strcmp(verb, "on") && (!only || !*only)) {
		char *finder_load = pathf("%s/finder-load", run_tmp);
		int force_finder;

		/*
		 * The panel and window buttons do not depend on the icon cache
		 * or on Finder: they start now. The Dock session re-retires
		 * the Dock and the watchers load into the relaunched Finder.
		 */
		jpush(&early, job_start("panel", "on"));
		jpush(&early, job_start("window-buttons", "on"));
		panel_early = buttons_early = 1;
		/*
		 * Finder preferences and the unused modules' off only record
		 * their Dock and Finder restarts here: they run beside the
		 * icon theme.
		 */
		jpush(&jobs, job_start("finder/preferences", "on"));
		for (i = 0; i < LEN(modules); i++) {
			if (wanted(modules[i]))
				continue;
			jpush(&jobs, job_start(modules[i], "off"));
		}
		job_sync("icon-theme", "on");
		phase("icon theme on");
		jwait(&jobs, NULL);
		phase("Finder preferences and unused modules off");
		unsetenv("MAK4_RESTART_DIR");
		force_finder = restart_requested("Finder");
		/*
		 * The Dock restarts last, once the panel is up: restarting it
		 * while the panel starts made the panel wait for the new Dock.
		 * The panel's Dock session retires the new one.
		 */
		dock_late = restart_requested("Dock");
		begin("Loading Finder runtime");
		{
			struct vec a = {0};
			int load_rc;

			vpush(&a, "env");
			vpush(&a, force_finder ? "MAK4_RELAUNCH=force"
			                       : "MAK4_RELAUNCH=1");
			vpush(&a, "luajit");
			vpush_owned(&a, pathf("%s/src/runtime", root));
			vpush(&a, root);
			vpush(&a, dock_state);
			vpush(&a, "load");
			vpush(&a, "finder-preview");
			load_rc = run_into(vargv(&a), finder_load);
			vfree(&a);
			if (!load_rc) {
				restart_complete("Finder");
				setenv("MAK4_NO_RELAUNCH", "1", 1);
			} else {
				char *error = read_text(finder_load);

				unsetenv("MAK4_NO_RELAUNCH");
				fputs("WARNING: Finder preload failed; "
				      "retrying with folder previews\n",
				      stderr);
				if (error)
					fputs(error, stderr);
				free(error);
			}
		}
		phase("Finder runtime loaded");
		end();
		print_relaunches(finder_load);
		free(finder_load);
	}
	for (i = 0; i < LEN(modules); i++) {
		const char *name = modules[i];

		if (!included(name, only))
			continue;
		if (!strcmp(verb, "on") && (!only || !*only) && !wanted(name))
			continue;
		if (!strcmp(name, "panel")) {
			if (!strcmp(verb, "off") || panel_early)
				continue;
		} else if (!strcmp(name, "window-buttons") && buttons_early) {
			continue;
		} else if (!strcmp(name, "icon-theme")) {
			if (strcmp(verb, "status"))
				continue;
		} else if (!strcmp(name, "finder/preferences")) {
			if (!strcmp(verb, "on"))
				continue;
			if (!strcmp(verb, "off")) {
				pid_t pid = fork_checked();

				if (pid == 0) {
					job_sync("finder/folder-previews",
					         "off");
					job_sync(name, "off");
					_exit(0);
				}
				jpush(&jobs, pid);
			} else {
				jpush(&jobs, job_start(name, "status"));
			}
			continue;
		} else if (!strcmp(name, "finder/folder-previews")) {
			if (!strcmp(verb, "off"))
				continue;
		}
		jpush(&jobs, job_start(name, verb));
	}
	jwait(&jobs, NULL);
	jwait(&early, NULL);
	phase("module jobs");
	if (dock_late) {
		if (restart_applications(RESTART_DOCK, 0))
			restart_failure(
			    "icon-theme",
			    "Dock restart after theme application failed");
		phase("Dock restarted");
	}
	if (!strcmp(verb, "off") && included("icon-theme", only) &&
	    !icons_early) {
		job_sync("icon-theme", "off");
		phase("icon theme off");
	}
	if ((!only || !*only) && !strcmp(verb, "off")) {
		unsigned mask =
		    (restart_requested("Dock") ? RESTART_DOCK : 0) |
		    (restart_requested("Finder") ? RESTART_FINDER : 0);

		unsetenv("MAK4_RESTART_DIR");
		if (mask && restart_applications(mask, 0))
			restart_failure(mask & RESTART_DOCK
			                    ? "icon-theme"
					    : "finder/preferences",
			                "restart after restoration failed");
		phase("Dock and Finder restarted");
	}

	/* Rows in boot-log order. */
	report_rows(only, &failed);
	if ((!only || !*only) && !strcmp(verb, "status") &&
	    (restart_requested("Dock") || restart_requested("Finder"))) {
		fputs("ERROR: application restart pending; run mak4 on or off "
		      "again\n",
		      stderr);
		failed++;
	}
	{
		struct vec a = {0};

		vpush_owned(&a, pathf("%s/build/mak4-report", root));
		vpush(&a, "row");
		vpush(&a, run_tmp);
		vpush(&a, "Admin helper");
		vpush(&a, "-");
		vpush(&a, "exe");
		vpush_owned(&a, pathf("%s/build/mak4-root", root));
		vpush(&a, "mak4-root");
		run_inherit(vargv(&a));
		vfree(&a);
	}
	{
		struct vec a = {0};
		char start[32];

		snprintf(start, sizeof(start), "%llu",
		         (unsigned long long)(run_start + password_ms));
		vpush_owned(&a, pathf("%s/build/mak4-report", root));
		vpush(&a, "realtime");
		vpush(&a, run_tmp);
		vpush(&a, start);
		run_inherit(vargv(&a));
		vfree(&a);
		if (password_ms)
			printf("%-8s %-24s %5llu ms\n", "", "password",
			    (unsigned long long)password_ms);
	}
	{
		const char *dir = getenv("MAK4_REPORT_DIR");

		if (dir && *dir) {
			DIR *d = opendir(run_tmp);
			struct dirent *e;

			mkdir_p(dir);
			if (d) {
				while ((e = readdir(d))) {
					char *src, *dst;

					if (!strcmp(e->d_name, ".") ||
					    !strcmp(e->d_name, ".."))
						continue;
					src =
					    pathf("%s/%s", run_tmp, e->d_name);
					dst = pathf("%s/%s", dir, e->d_name);
					copy_file(src, dst);
					free(src);
					free(dst);
				}
				closedir(d);
			}
		}
	}
	if (!strcmp(verb, "on"))
		fputs("Started", stdout);
	else if (!strcmp(verb, "off"))
		fputs("Stopped", stdout);
	else
		fputs("Checked", stdout);
	if (failed)
		printf("; %d failed.\n", failed);
	else
		fputs(".\n", stdout);
	rc = failed ? 1 : 0;
	jfree(&jobs);
	remove_tree(run_tmp);
	free(run_tmp);
	run_tmp = NULL;
	return rc;
}

static const char *
verb_arg(const char *arg, const char *what)
{
	if (!arg || !*arg)
		return "status";
	if (!strcmp(arg, "on") || !strcmp(arg, "off") ||
	    !strcmp(arg, "status"))
		return arg;
	die("%s takes on, off or status", what);
	return NULL;
}

static int
module_named(const char *name)
{
	size_t i;

	for (i = 0; i < LEN(modules); i++)
		if (!strcmp(modules[i], name))
			return 1;
	return 0;
}

static char *
self_path(void)
{
	const char *env = getenv("MAK4_SELF");
	char buf[PATH_MAX], real[PATH_MAX];
	uint32_t size = sizeof(buf);

	if (env && *env)
		return copy_string(env);
	if (_NSGetExecutablePath(buf, &size) != 0)
		die("cannot locate the mak4 executable");
	if (!realpath(buf, real))
		return copy_string(buf);
	return copy_string(real);
}

static void
init_paths(void)
{
	const char *env = getenv("MAK4_ROOT");
	const char *tmp, *home;
	char *copy, *dir;

	self = self_path();
	if (env && *env) {
		root = copy_string(env);
	} else {
		char *base, *parent, *real;

		copy = copy_string(self);
		dir = dirname(copy);
		root = copy_string(dir);
		free(copy);
		base = copy_string(root);
		if (!strcmp(basename(base), "build")) {
			parent = pathf("%s/..", root);
			real = realpath(parent, NULL);
			if (real && file_exists(pathf("%s/Makefile", real))) {
				free(root);
				root = copy_string(real);
			}
			free(real);
			free(parent);
		}
		free(base);
	}
	setenv("MAK4_ROOT", root, 1);
	tmp = getenv("TMPDIR");
	dock_state = pathf("%s/mak4", tmp && *tmp ? tmp : "/tmp");
	panel_state = pathf("%s/panel", dock_state);
	overview_state = pathf("%s/overview", dock_state);
	home = getenv("HOME");
	if (!home)
		home = "";
	settings = pathf("%s/Library/Application Support/mak4", home);
	panel_config = pathf("%s/panel.json", settings);
	if (file_exists(pathf("%s/.installed", root)))
		setenv("MAK4_BUILT", "1", 1);
}

static int
cmd_build(int argc, char **argv)
{
	char *source_root = root, *prefix = NULL;
	char *text;
	char line[PATH_MAX];
	FILE *fp;

	(void)argv;
	if (argc)
		die("build takes no arguments");
	if (file_exists(pathf("%s/.source-root", root))) {
		if ((fp = fopen(pathf("%s/.source-root", root), "r"))) {
			if (fgets(line, sizeof(line), fp)) {
				chomp(line);
				source_root = copy_string(line);
			}
			fclose(fp);
		}
	}
	if (file_exists(pathf("%s/.installed", root))) {
		if ((fp = fopen(pathf("%s/.installed", root), "r"))) {
			if (fgets(line, sizeof(line), fp)) {
				chomp(line);
				prefix = copy_string(line);
			}
			fclose(fp);
		}
	}
	if (!file_exists(pathf("%s/Makefile", source_root)))
		die("build checkout is unavailable: %s", source_root);
	text = prefix ? pathf("PREFIX=%s", prefix) : NULL;
	{
		char *args[] = {"make",    "-C", source_root,
		                "install", text, NULL};

		execvp(args[0], args);
	}
	die("exec make:");
	return 1;
}

static int
cmd_version(void)
{
	char *receipt = pathf("%s/.build-receipt", root);
	char *argv[] = {pathf("%s/build/mak4-hash", root), "-a", "256",
	                receipt, NULL};
	char *out, *id, *space;
	int rc;

	if (!file_exists(receipt)) {
		fputs("mak4 development checkout\n", stdout);
		free(receipt);
		return 0;
	}
	rc = capture3(argv, 0, 0, &out);
	if (rc) {
		fputs("mak4 development checkout\n", stdout);
	} else {
		id = out;
		space = strchr(id, ' ');

		if (space)
			*space = '\0';
		printf("mak4 %.12s\n", id);
	}
	free(out);
	free(argv[0]);
	free(receipt);
	return 0;
}

static int
cmd_panel(int argc, char **argv)
{
	const char *arg = argc ? argv[0] : "status";

	if (!strcmp(arg, "size"))
		return panel_cmd(argc, argv);
	if (!strcmp(arg, "try")) {
		const char *seconds = argc >= 2 ? argv[1] : "20";
		long n;
		char *end;
		char *height, *cfg;
		struct vec a = {0};

		if (argc > 2)
			die("panel try [SECONDS]");
		n = strtol(seconds, &end, 10);
		if (*seconds == '\0' || *end || n < 1 || n > 3600 ||
		    strlen(seconds) > 4)
			die("panel try takes 1..3600 seconds");
		build_targets(panel_targets, LEN(panel_targets));
		cfg = panel_config_path();
		vpush(&a, "env");
		vpush_owned(&a, pathf("MAK4_MENU_CONFIG=%s", cfg));
		vpush_owned(&a, pathf("%s/build/panel-items", root));
		vpush(&a, "size");
		vpush(&a, root);
		height = capture_trim(vargv(&a));
		vfree(&a);
		free(cfg);
		{
			int rc = panel_preview(height ? height : "", seconds);

			free(height);
			return rc;
		}
	}
	{
		const char *v = verb_arg(argc ? argv[0] : NULL, "panel");

		if (argc > 1)
			die("panel takes no arguments after on, off or "
			    "status");
		if (getenv("MAK4_RUN") && *getenv("MAK4_RUN"))
			return module_run("panel", v, 0, NULL);
		return run_all(v, "panel");
	}
}

static int
cmd_group(const char *command, int argc, char **argv)
{
	const char *part = argc ? argv[0] : "";
	const char *full = pathf("%s/%s", command, part);

	if (module_named(full)) {
		const char *v = verb_arg(argc >= 2 ? argv[1] : NULL, full);

		free((char *)full);
		return module_run(pathf("%s/%s", command, part), v,
		                  argc > 2 ? argc - 2 : 0,
		                  argc > 2 ? argv + 2 : NULL);
	}
	free((char *)full);
	if (!argc || !strcmp(argv[0], "on") || !strcmp(argv[0], "off") ||
	    !strcmp(argv[0], "status")) {
		const char *v = verb_arg(argc ? argv[0] : NULL, command);

		if (argc > 1)
			die("mak4 %s %s takes no arguments", command, argv[0]);
		return group_run(command, v);
	}
	die("unknown %s part '%s' (see mak4 --help)", command,
	    argc ? argv[0] : "");
	return 1;
}

int
main(int argc, char **argv)
{
	const char *command;
	char **rest;
	int nrest, i = 1;

	argv0 = "mak4";
	setvbuf(stdout, NULL, _IOLBF, 0);
	init_paths();
	if (i < argc && !strcmp(argv[i], "-v")) {
		verbose = 1;
		i++;
	}
	command = i < argc ? argv[i++] : "help";
	rest = argv + i;
	nrest = argc - i;
	if (nrest && (!strcmp(rest[0], "-h") || !strcmp(rest[0], "--help")) &&
	    strcmp(command, "app-icon") && strcmp(command, "folder-icon")) {
		usage();
		return 0;
	}
	if (!strcmp(command, "-h") || !strcmp(command, "--help") ||
	    !strcmp(command, "help")) {
		usage();
		return 0;
	}
	if (!strcmp(command, "--version"))
		return cmd_version();
	if (!strcmp(command, "build"))
		return cmd_build(nrest, rest);
	if (!strcmp(command, "on") || !strcmp(command, "off") ||
	    !strcmp(command, "status")) {
		if (nrest)
			die("'mak4 %s' takes no arguments (did you mean 'mak4 "
			    "%s %s'?)",
			    command, rest[0], command);
		return run_all(command, NULL);
	}
	if (!strcmp(command, "panel"))
		return cmd_panel(nrest, rest);
	if (!strcmp(command, "overview")) {
		if (nrest > 1)
			die("overview takes on, off or status");
		return module_run("overview",
		    verb_arg(nrest ? rest[0] : NULL, "overview"), 0, NULL);
	}
	if (!strcmp(command, "menu-bar") || !strcmp(command, "dock") ||
	    !strcmp(command, "finder"))
		return cmd_group(command, nrest, rest);
	if (!strcmp(command, "window-buttons")) {
		const char *v =
		    verb_arg(nrest ? rest[0] : NULL, "window-buttons");

		return module_run("window-buttons", v,
		                  nrest > 1 ? nrest - 1 : 0,
		                  nrest > 1 ? rest + 1 : NULL);
	}
	if (!strcmp(command, "icon-theme")) {
		const char *arg = nrest ? rest[0] : "status";

		if (!strcmp(arg, "list") || !strcmp(arg, "update")) {
			const char *targets[] = {"build/appicon-core",
			                         "build/foldericon-core"};

			build_targets(targets, LEN(targets));
			return theme_run(root, arg, nrest - 1, rest + 1);
		}
		{
			const char *v =
			    verb_arg(nrest ? rest[0] : NULL,
			             "icon-theme (or list, update)");

			return module_run("icon-theme", v,
			                  nrest > 1 ? nrest - 1 : 0,
			                  nrest > 1 ? rest + 1 : NULL);
		}
	}
	if (!strcmp(command, "app-icon")) {
		const char *targets[] = {"build/appicon-core"};

		build_targets(targets, LEN(targets));
		return app_icon(root, nrest, rest);
	}
	if (!strcmp(command, "folder-icon")) {
		const char *targets[] = {"build/foldericon-core"};

		build_targets(targets, LEN(targets));
		return folder_icon(root, nrest, rest);
	}
	die("unknown command '%s' (try: mak4 --help)", command);
	return 1;
}
