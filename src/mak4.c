#define _DARWIN_C_SOURCE

#include <sys/stat.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <ApplicationServices/ApplicationServices.h>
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
#include "asset-path.h"
#include "command.h"
#include "icons.h"
#include "theme.h"
#include "process.h"
#include "digest.h"
#include "panel/exit-wait.h"
#include "panel/process.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

enum { RESTART_DOCK = 1, RESTART_FINDER = 2 };

struct jobs {
	pid_t *v;
	size_t n, cap;
};

char *argv0;
static char *root, *self, *dock_state, *panel_state, *menu_bar_state,
    *overview_state, *panel_config, *settings;
static int verbose;
static char *run_tmp;

static int run_stdout_null(char *const argv[]);
static int run_into(char *const argv[], const char *path);
static char *capture_trim(char *const argv[]);
static int is_on(const char *name);
static int starts_with(const char *s, const char *prefix);
static int do_module(const char *name, const char *verb, int argc,
                     char **argv);
static int panel_cmd(int argc, char **argv);
static int overview_cmd(int argc, char **argv);
static void silence_stdout(void);
static void silence_stderr(void);
static int menu_bar_cmd(const char *verb);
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

int
file_exists(const char *path)
{
	return access(path, F_OK) == 0;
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
 mak4_remove_tree(path, 0);
}
static int
copy_file(const char *src, const char *dst)
{
	return mak4_copy_file(src, dst, 0);
}

void
chomp(char *s)
{
	size_t n = strlen(s);

	while (n && (s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = '\0';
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

static int
wait_usage(pid_t pid, struct rusage *usage)
{
	int status;

	while (wait4(pid, &status, 0, usage) < 0) {
		if (errno == EINTR)
			continue;
		return 1;
	}
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return 128 + WTERMSIG(status);
}

int
wait_status(pid_t pid)
{
	return wait_usage(pid, NULL);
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
	buf = read_descriptor(fd[0], 1);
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
ensure_menu_bar_state(void)
{
	return menu_bar_state ? menu_bar_state
	                      : (menu_bar_state = pathf("%s/menu-bar-host",
	                             dock_state));
}

static char *
state_pid_in(const char *dir, const char *name)
{
	return pathf("%s/%s.pid", dir, name);
}

static char *
panel_pid(const char *name)
{
	return state_pid_in(panel_state, name);
}

static void
script_command(struct vec *a, const char *script, int argc, char **argv)
{
	int i;

	vpush(a, "luajit");
	vpush_owned(a, pathf("%s/src/%s", root, script));
	for (i = 0; i < argc; i++)
		vpush(a, argv[i]);
}

static void
runtime_command(struct vec *a, int argc, char **argv)
{
	char *prefix[] = {root, dock_state};
	int i;

	script_command(a, "runtime", LEN(prefix), prefix);
	for (i = 0; i < argc; i++)
		vpush(a, argv[i]);
}

static int
runtime_run(int argc, char **argv)
{
	struct vec a = {0};
	int rc;

	runtime_command(&a, argc, argv);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int
runtime_capture(int argc, char **argv, char **out, int merge)
{
	struct vec a = {0};
	int rc;

	runtime_command(&a, argc, argv);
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
	runtime_command(&a, 0, NULL);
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
launched_pid(const char *name)
{
	int i;

	for (i = 0; i < 1000; i++) {
		if (mak4_user_process_named(name))
			return 0;
		usleep(10000);
	}
	fprintf(stderr, "%s is not running.\n", name);
	return 1;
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
	    "theme on, standalone Apple menu bar and Dock overrides off (the "
	    "panel replaces\n"
	    "both). mak4 off puts everything back. Modules already off are "
	    "not touched, and\n"
	    "the icon theme and Finder preferences are left alone when "
	    "already on.\n"
	    "\n"
	    "Modules:\n"
	    "  panel                      KDE panel replacing Apple's menu "
	    "bar and Dock\n"
	    "    verify                   verify live panel and native "
	    "retirement\n"
	    "    size [POINTS]            read or save its thickness "
	    "(20..256)\n"
	    "    try [SECONDS]            run it for a while, then restore "
	    "(default 20)\n"
	    "  overview                   Mission Control wallpaper fade "
	    "runtime\n"
	    "  menu-bar                   standalone KDE top bar replacing Apple's "
	    "menu bar\n"
	    "  dock                       KDE look for Apple's Dock, without "
	    "the panel\n"
	    "    verify                   verify active Dock modules\n"
	    "    test-layout              verify live Dock resize hooks\n"
	    "    frames-retire            retire native Dock frame production\n"
	    "    frames-restore           restore native Dock frame "
	    "production\n"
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
	    "  window-buttons [APP...]    KDE close, minimize and maximize "
	    "buttons\n"
	    "  icon-theme [NAME...]       KDE app and folder icons (kept "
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
	    "States: OK (active), NATV (native macOS), HALT (stopped or "
	    "disabled by panel),\n"
	    "        FAIL (error).\n"
	    "\n"
	    "Examples: mak4 on\n"
	    "          mak4 dock trash-icon off\n"
	    "          mak4 menu-bar status\n"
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
		const char *t[] = {"build/mak4-root"};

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

		vpush(&a, "/usr/bin/osascript");
		vpush(&a, "-e");
		vpush(&a, "on run a\n"
		    "set c to \"\"\n"
		    "repeat with w in a\n"
		    "set c to c & quoted form of w & \" \"\n"
		    "end repeat\n"
		    "do shell script c with prompt \"mak4 needs your "
		    "administrator password to change Apple’s menu bar and "
		    "Dock.\" with administrator privileges\n"
		    "end run");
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
windowserver_run(const char *verb, char **out)
{
	const char *cmd = verb_cmd(verb);
	char tmp[] = "/private/tmp/mak4-menubar.XXXXXX";
	char *report, *text, *argv[6], *p, *nl;
	struct stat st;
	int status;

	if (out)
		*out = NULL;
	if (!starts_with(cmd, "overview-")) {
		const char *t[] = {"build/menubar.dylib",
		                   "build/overview-wallpaper.dylib",
		                   "build/mak4-inject",
		                   "build/mak4-windowserver"};

		build_targets(t, LEN(t));
	} else {
		const char *t[] = {"build/overview-wallpaper.dylib",
		                   "build/mak4-inject",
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
			if (!out)
				fputs(text, stdout);
			for (p = text; p && *p; p = nl + 1) {
				nl = strchr(p, '\n');
				if (!strncmp(p, "ERROR:", 6))
					status = 1;
				if (!nl)
					break;
			}
			if (out)
				*out = text;
			else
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
	if (status && !out)
		fprintf(stderr, "ERROR: WindowServer %s failed\n", cmd);
	return status;
}

static int
windowserver(const char *verb)
{
	return windowserver_run(verb, NULL);
}

static const char *panel_targets[] = {
    "build/panel-session",
    "build/panel-items",
    "build/menubar-bar",
    "build/menubar-bar.dylib",
    "build/menubar-status",
    "build/menubar-status.dylib",
    "build/top-windows",
    "assets/tasks/pieces.tsv",
    "assets/panel/pieces.tsv",
    "assets/panel/solid/pieces.tsv",
};

static char *
menu_bar_config_path(void)
{
	const char *env = getenv("MAK4_MENU_CONFIG");

	if (env && *env)
		return copy_string(env);
	return pathf("%s/config/menubar.json", root);
}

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
state_alive_in(const char *dir, const char *name)
{
	char *path = state_pid_in(dir, name);
	int alive = mak4_panel_alive(path);

	free(path);
	return alive != 1;
}

static int
panel_alive(const char *name)
{
	return state_alive_in(panel_state, name);
}

static pid_t
state_stop_start_in(const char *dir, const char *name)
{
	char *path = state_pid_in(dir, name);
	pid_t pid;

	fflush(NULL);
	if ((pid = fork_checked()) < 0)
		die("fork:");
	/* Only the host drains: it hands the bar and Dock back first. */
	if (pid == 0)
		_exit(mak4_panel_stop(path,
		    !strcmp(name, "host") ? 30000 : 0) != 0);
	free(path);
	return pid;
}

static pid_t
state_spawn_start_in(const char *dir, const char *guard_module,
    const char *name, int argc, char **argv, int serving)
{
	struct vec a = {0};
	char *path, *log;
	pid_t pid;
	int i;

	fflush(NULL);
	if ((pid = fork_checked()) < 0)
		die("fork:");
	if (pid)
		return pid;
	path = state_pid_in(dir, name);
	log = pathf("%s/%s.log", dir, name);
	vpush_owned(&a, pathf("%s/build/panel-session", root));
	/* Only the host's death leaves the desktop without a bar or Dock. */
	if (!strcmp(name, "host"))
		vpush_owned(&a, pathf("--guard=%s", guard_module));
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	_exit(mak4_panel_spawn(path, log, vargv(&a), 10000, serving) < 0);
}

static int
state_spawn_in(const char *dir, const char *guard_module, const char *name,
    int argc, char **argv)
{
	return wait_status(state_spawn_start_in(dir, guard_module, name, argc,
	    argv, -1));
}

static int
state_status_in(const char *dir, const char *verb, const char *log,
    int argc, char **argv)
{
	struct vec a = {0};
	int i, rc;

	script_command(&a, "status-owners", 0, NULL);
	vpush(&a, verb);
	if (!strcmp(verb, "apply"))
		vpush_owned(&a, pathf("%s/build/top-windows", root));
	vpush_owned(&a, pathf("%s/status.pids", dir));
	vpush(&a, log);
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int __attribute__((unused))
panel_status(const char *verb, const char *log, int argc, char **argv)
{
	return state_status_in(panel_state, verb, log, argc, argv);
}

static void
part_time_for(const char *prefix, const char *part, uint64_t start)
{
	const char *dir = getenv("MAK4_PARTS");
	char *file, *body;

	if (!dir || !*dir)
		return;
	file = pathf("%s/%s-%s.time", dir, prefix, part);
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
cg_window_int(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef number = CFDictionaryGetValue(window, key);
	int value = 0;

	if (number)
		CFNumberGetValue(number, kCFNumberIntType, &value);
	return value;
}

static int
cg_window_named(CFDictionaryRef window, CFStringRef key, const char *name)
{
	CFStringRef value = CFDictionaryGetValue(window, key);
	char text[128];

	return value && CFStringGetCString(value, text, sizeof(text),
	    kCFStringEncodingUTF8) && !strcmp(text, name);
}

#if !defined(mak4_native_menubar_present) || \
    !defined(mak4_native_menubar_retired)
static int
native_menubar_counts(int *ws_onscreen, int *agent_bars,
    pid_t *agent_pid_out)
{
	CFArrayRef windows;
	CFIndex i, count;
	pid_t ws_pid, agent_pid;
	int ws = 0, agent = 0;

	ws_pid = mak4_process_named("WindowServer");
	agent_pid = mak4_user_process_named("MenuBarAgent");
	if (agent_pid_out)
		*agent_pid_out = agent_pid;
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	if (!windows)
		return 0;
	count = CFArrayGetCount(windows);
	for (i = 0; i < count; i++) {
		CFDictionaryRef window = CFArrayGetValueAtIndex(windows, i);
		int layer = cg_window_int(window, kCGWindowLayer);
		int owner = cg_window_int(window, kCGWindowOwnerPID);
		CFBooleanRef onscreen = CFDictionaryGetValue(window,
		    kCGWindowIsOnscreen);

		if (layer != 24)
			continue;
		if (agent_pid > 0 && owner == (int)agent_pid)
			agent++;
		if ((ws_pid > 0 ? owner == (int)ws_pid :
		    (cg_window_named(window, kCGWindowOwnerName,
		    "Window Server") || cg_window_named(window,
		    kCGWindowOwnerName, "WindowServer"))) &&
		    cg_window_named(window, kCGWindowName, "Menubar") &&
		    onscreen && CFBooleanGetValue(onscreen))
			ws++;
	}
	CFRelease(windows);
	if (ws_onscreen)
		*ws_onscreen = ws;
	if (agent_bars)
		*agent_bars = agent;
	return 1;
}

static int
poll_native_menubar(int want_present, int wait_ms, int step_ms)
{
	uint64_t deadline = now_ms() + (wait_ms > 0 ? (uint64_t)wait_ms : 0);

	for (;;) {
		int ws = 0, agent = 0;
		pid_t agent_pid = 0;

		if (native_menubar_counts(&ws, &agent, &agent_pid)) {
			if (want_present ?
			    (ws > 0 && (agent_pid <= 0 || agent > 0)) :
			    (ws == 0 && agent == 0))
				return 1;
		}
		if (wait_ms <= 0 || now_ms() >= deadline)
			return 0;
		usleep((useconds_t)step_ms * 1000);
	}
}
#endif

#ifndef mak4_native_menubar_present
static int
native_menubar_present_live(int wait_ms)
{
	return poll_native_menubar(1, wait_ms, 50);
}
#define mak4_native_menubar_present(ms) native_menubar_present_live(ms)
#endif

#ifndef mak4_native_menubar_retired
static int
native_menubar_retired_live(int wait_ms)
{
	return poll_native_menubar(0, wait_ms, 25);
}
#define mak4_native_menubar_retired(ms) native_menubar_retired_live(ms)
#endif

static void
bar_commands(const char *cfg, const char *exclude, struct vec *menus,
    struct vec *status_items)
{
	vpush(menus, "env");
	vpush_owned(menus, pathf("MAK4_MENU_CONFIG=%s", cfg));
	vpush_owned(menus,
	    pathf("MAK4_MENU_EXCLUDE=%s", exclude ? exclude : ""));
	vpush(menus, "MAK4_MENU_INITIALIZED=1");
	vpush_owned(menus, pathf("%s/build/menubar-bar", root));
	vpush(menus, root);
	vpush(status_items, "env");
	vpush_owned(status_items, pathf("MAK4_MENU_CONFIG=%s", cfg));
	vpush_owned(status_items, pathf("%s/build/menubar-status", root));
	vpush(status_items, root);
}

static int
bar_on_in(const char *dir, const char *guard_module, const char *host_mode,
    const char *cfg, struct vec *menus, struct vec *status_items)
{
	uint64_t ws_start, menu_start, host_start, status_start;
	pid_t old_menus, old_host, menu_job, host_spawn;
	pid_t height_job, top_job;
	int rc, host_rc, menu_rc, status_rc, top_rc, top_fd, verify_rc = 0;
	int serving[2];
	ssize_t acknowledged;
	char byte, status_setup[64], status_notice[128];
	char *pending, *pids, *log, *top_path;

	pending = pathf("%s/restore.pending", dir);
	pids = pathf("%s/status.pids", dir);
	log = pathf("%s/status.log", dir);
	touch(pending);
	old_menus = state_stop_start_in(dir, "menus");
	old_host = state_stop_start_in(dir, "host");
	if (wait_status(old_menus))
		die("previous Global Menu watcher did not stop");
	if (wait_status(old_host))
		die("previous %s host did not stop", guard_module);
	if (file_exists(pids)) {
		if (state_status_in(dir, "restore", log,
		    (int)status_items->n, status_items->v))
			die("status view restoration failed before reload");
		touch(pids);
	}
	ws_start = now_ms();
	fflush(stdout);
	/* WindowServer settings do not hold up the tray or the host. */
	height_job = fork_checked();
	if (height_job == 0) {
		char *ws_settings, *command, *save = NULL;
		int failed = 0;

		{
			struct vec a = {0};

			vpush(&a, "env");
			vpush_owned(&a, pathf("MAK4_MENU_CONFIG=%s", cfg));
			vpush_owned(&a,
			    pathf("%s/build/panel-items", root));
			vpush(&a, "server-settings");
			vpush(&a, root);
			ws_settings = capture_trim(vargv(&a));
			vfree(&a);
		}
		if (!ws_settings || !*ws_settings)
			failed = 1;
		command = ws_settings ? strtok_r(ws_settings, "\n", &save)
		                      : NULL;
		for (; command; command = strtok_r(NULL, "\n", &save))
			if (windowserver(command)) {
				fprintf(stderr,
				    "WindowServer setup failed: %s\n",
				    command);
				failed = 1;
			}
		part_time_for(guard_module, "windowserver", ws_start);
		free(ws_settings);
		_exit(failed);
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
	if (pipe(serving) || fcntl(serving[0], F_SETFD, FD_CLOEXEC) < 0)
		die("panel transport pipe:");
	{
		struct vec a = {0};

		vpush(&a, "env");
		vpush_owned(&a, pathf("MAK4_MENU_CONFIG=%s", cfg));
		vpush_owned(&a, pathf("MAK4_STATUS_SETUP=%s", status_setup));
		vpush_owned(&a, pathf("%s/build/panel-items", root));
		vpush(&a, host_mode);
		vpush(&a, root);
		host_spawn = state_spawn_start_in(dir, guard_module, "host",
		    (int)a.n, a.v, serving[1]);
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
			failed = state_spawn_in(dir, guard_module, "menus",
			    (int)a.n, a.v);
			vfree(&a);
		}
		part_time_for(guard_module, "global-menu", menu_start);
		fflush(NULL);
		_exit(failed != 0);
	}
	top_path = pathf("%s/status-owners.%d", dir, (int)getpid());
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
	part_time_for(guard_module, "transport", host_start);
	rc = wait_status(height_job);
	top_rc = top_job > 0 ? wait_status(top_job) : 1;
	status_rc = acknowledged == 1 && byte == 'S' ? 0 : 1;
	status_start = now_ms();
	if (!status_rc && !rc) {
		if (!top_rc)
			setenv("MAK4_STATUS_OWNERS_FILE", top_path, 1);
		status_rc = state_status_in(dir, "apply", log,
		    (int)status_items->n, status_items->v);
		unsetenv("MAK4_STATUS_OWNERS_FILE");
	}
	unlink(top_path);
	free(top_path);
	if (acknowledged == 1 && byte == 'S' &&
	    notify_post(status_notice) != NOTIFY_STATUS_OK)
		status_rc = 1;
	part_time_for(guard_module, "status", status_start);
	/* Join every starter before rollback can stop its processes. */
	host_rc = wait_status(host_spawn);
	part_time_for(guard_module, "window", host_start);
	menu_rc = wait_status(menu_job);
	if (!host_rc && !rc && !status_rc && !menu_rc) {
		char *status_argv[3];

		status_argv[0] = pathf("%s/build/panel-items", root);
		status_argv[1] = "status";
		status_argv[2] = NULL;
		if (run_stdout_null(status_argv))
			verify_rc = 1;
		free(status_argv[0]);
		if (!mak4_native_menubar_retired(1000)) {
			fputs("ERROR: native menu bar did not retire\n",
			    stderr);
			verify_rc = 1;
		}
	}
	free(pending);
	free(pids);
	free(log);
	if (host_rc || rc || status_rc || menu_rc || verify_rc) {
		fprintf(stderr, "%s setup: host exit %d, "
		    "WindowServer exit %d, status exit %d, menus exit %d, "
		    "verify exit %d\n", guard_module, host_rc, rc, status_rc,
		    menu_rc, verify_rc);
		return 1;
	}
	return 0;
}

static int
menubar_restore_seq(const char *dir, struct vec *menus,
    struct vec *status_items)
{
	struct vec a = {0};
	char *log = pathf("%s/status.log", dir);
	int failed = 0;
	size_t i;

	if (state_status_in(dir, "restore", log, (int)status_items->n,
	    status_items->v))
		failed = 1;
	free(log);
	if (windowserver("kawase-off"))
		failed = 1;
	if (windowserver("outputs-restore"))
		failed = 1;
	for (i = 0; i < menus->n; i++)
		vpush(&a, menus->v[i]);
	vpush(&a, "off");
	if (run_inherit(vargv(&a))) {
		fputs("ERROR: native app menu restoration failed\n", stderr);
		failed = 1;
	}
	vfree(&a);
	return failed;
}

static int
bar_off_in(const char *dir, const char *label_name, struct vec *menus,
    struct vec *status_items, int with_dock)
{
	struct jobs jobs = {0};
	pid_t pid, menu_stop, host_stop;
	char *pending, *pids;
	int result = 0;

	pending = pathf("%s/restore.pending", dir);
	touch(pending);
	menu_stop = state_stop_start_in(dir, "menus");
	host_stop = state_stop_start_in(dir, "host");
	if (wait_status(menu_stop))
		result = 1;
	if (wait_status(host_stop))
		result = 1;
	if (result) {
		free(pending);
		return 1;
	}
	fflush(stdout);
	pid = fork_checked();
	if (pid == 0) {
		silence_stdout();
		_exit(menubar_restore_seq(dir, menus, status_items));
	}
	jpush(&jobs, pid);
	if (with_dock) {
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
	}
	jwait(&jobs, &result);
	jfree(&jobs);
	if (!result && !mak4_native_menubar_present(2000)) {
		fputs("ERROR: native menu bar did not return\n", stderr);
		result = 1;
	}
	if (result) {
		fprintf(stderr, "ERROR: %s processes stopped, but native "
		    "runtime restoration failed (see %s/status.log).\n",
		    label_name, dir);
		free(pending);
		return 1;
	}
	pids = pathf("%s/status.pids", dir);
	unlink(pids);
	unlink(pending);
	free(pids);
	free(pending);
	return 0;
}

static int
bar_status_live(const char *dir, const char *label_name)
{
	char *argv[3];
	int status = 0;

	if (state_alive_in(dir, "host") == 0) {
		argv[0] = pathf("%s/build/panel-items", root);
		argv[1] = "status";
		argv[2] = NULL;
		if (run_inherit(argv))
			status = 1;
		free(argv[0]);
	} else {
		printf("ERROR: %s host not running.\n", label_name);
		status = 1;
	}
	if (windowserver("outputs-status"))
		status = 1;
	if (windowserver("kawase-status"))
		status = 1;
	if (state_alive_in(dir, "menus") == 0) {
		fputs("PASS: Global Menu watcher running.\n", stdout);
	} else {
		fputs("ERROR: Global Menu watcher not running.\n", stdout);
		status = 1;
	}
	return status;
}

static int
menu_bar_off(const char *ms, struct vec *menus, struct vec *status_items,
    int announce)
{
	if (!is_on("menu-bar") && is_on("panel")) {
		if (announce)
			fputs("HALT: Menu bar disabled by panel.\n", stdout);
		return 0;
	}
	if (bar_off_in(ms, "menu-bar", menus, status_items, 0))
		return 1;
	if (announce) {
		if (is_on("panel"))
			fputs("HALT: Menu bar disabled by panel.\n", stdout);
		else
			fputs("NATV: Menu bar off.\n", stdout);
	}
	return 0;
}

static int
menu_bar_stop(int announce)
{
	const char *ms = ensure_menu_bar_state();
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	char *cfg = menu_bar_config_path();
	struct vec menus = {0}, status_items = {0};
	int rc;

	mkdir_p(ms);
	bar_commands(cfg, exclude, &menus, &status_items);
	rc = menu_bar_off(ms, &menus, &status_items, announce);
	vfree(&menus);
	vfree(&status_items);
	free(cfg);
	return rc;
}

static int
panel_on(const char *cfg, struct vec *menus, struct vec *status_items)
{
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");

	if (build_targets(panel_targets, LEN(panel_targets)))
		return 1;
	if (is_on("menu-bar") && menu_bar_stop(0))
		return 1;
	if (bar_on_in(panel_state, "panel", "panel", cfg, menus,
	    status_items)) {
		bar_off_in(panel_state, "panel", menus, status_items, 1);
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
	if (bar_off_in(panel_state, "panel", menus, status_items, 1))
		return 1;
	fputs("HALT: KDE panel off; Global Menu and status runtimes "
	    "retired.\n", stdout);
	return 0;
}

static int
panel_verify_retirement(void)
{
	CFArrayRef windows;
	CFIndex i, count;
	pid_t controlcentre, menubaragent;
	int outputs = 0, agentbars = 0, shown = 0, kept = 0, retired = -1;
	char pidbuf[32], *status_bin, *out = NULL;
	const char *field;

	controlcentre = mak4_user_process_named("ControlCenter");
	menubaragent = mak4_user_process_named("MenuBarAgent");
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	if (!windows) {
		fputs("ERROR: cannot inspect WindowServer window list.\n",
		    stdout);
		return 1;
	}
	count = CFArrayGetCount(windows);
	for (i = 0; i < count; i++) {
		CFDictionaryRef window = CFArrayGetValueAtIndex(windows, i);
		int layer = cg_window_int(window, kCGWindowLayer);
		int owner = cg_window_int(window, kCGWindowOwnerPID);
		CFBooleanRef onscreen = CFDictionaryGetValue(window,
		    kCGWindowIsOnscreen);

		if (layer == 24 && cg_window_named(window, kCGWindowName,
		    "Menubar"))
			outputs++;
		if (menubaragent && layer == 24 && owner == (int)menubaragent)
			agentbars++;
		if (layer == 25 && onscreen && CFBooleanGetValue(onscreen))
			shown++;
		if (layer == 25 && controlcentre && owner == (int)controlcentre)
			kept++;
	}
	CFRelease(windows);
	if (controlcentre > 0) {
		snprintf(pidbuf, sizeof(pidbuf), "%d", (int)controlcentre);
		status_bin = pathf("%s/build/menubar-status", root);
		if (capture3((char *[]){status_bin, root, "status", "--pid",
		    pidbuf, NULL}, 1, 0, &out) == 0 && out) {
			if ((field = strstr(out, "retiredClocks=")))
				retired = atoi(field + strlen("retiredClocks="));
		}
		free(out);
		free(status_bin);
	}
	printf("menubarOutputs=%d menuBarAgentWindows=%d "
	    "shownStatusWindows=%d controlCentreStatusWindows=%d "
	    "retiredClocks=%d\n", outputs, agentbars, shown, kept, retired);
	if (!controlcentre || outputs != 0 || agentbars != 0 || shown != 0 ||
	    kept != 0 || retired != 1) {
		fputs("ERROR: native menu bar retirement verification failed.\n",
		    stdout);
		return 1;
	}
	fputs("PASS: native menu outputs, MenuBarAgent bars, status windows "
	    "and clocks retired.\n", stdout);
	return 0;
}

static int
panel_status_command(void)
{
	return bar_status_live(panel_state, "panel");
}

static int
panel_verify_command(void)
{
	int status = panel_status_command();

	if (panel_verify_retirement())
		status = 1;
	return status;
}

static int
panel_cmd(int argc, char **argv)
{
	char *cfg = panel_config_path();
	struct vec menus = {0}, status_items = {0};
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	int rc = 0;

	bar_commands(cfg, exclude, &menus, &status_items);
	mkdir_p(panel_state);

	if (!strcmp(argv[0], "size")) {
		rc = panel_size(argc, argv, cfg);
	} else if (!strcmp(argv[0], "on")) {
		rc = panel_on(cfg, &menus, &status_items);
	} else if (!strcmp(argv[0], "off")) {
		rc = panel_off(&menus, &status_items);
	} else if (!strcmp(argv[0], "status")) {
		rc = panel_status_command();
	} else if (!strcmp(argv[0], "verify")) {
		if (argc > 1)
			die("panel verify takes no arguments");
		rc = panel_verify_command();
	} else {
		die("panel takes on, off, status, verify or size [20..256]");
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
	char *out = NULL;
	int active, rc = 0;

	mkdir_p(overview_state);
	if (!strcmp(verb, "on")) {
		rc = windowserver("overview-load");
		if (!rc)
			touch(marker);
	} else if (!strcmp(verb, "off")) {
		rc = windowserver("overview-unload");
		if (!rc) {
			unlink(marker);
			fputs("HALT: Overview off.\n", stdout);
		}
	} else if (!strcmp(verb, "status")) {
		active = file_exists(marker);
		rc = windowserver_run("overview-status", &out);
		if (!active && out && strstr(out, "HALT:")) {
			fputs("HALT: Overview is halted.\n", stdout);
			rc = 0;
		} else if (!rc && out && strstr(out, "PASS:")) {
			fputs("PASS: Overview on.\n", stdout);
			rc = 0;
		} else if (active) {
			if (out && strstr(out, "ERROR:"))
				fputs(out, stderr);
			else
				fputs("ERROR: Overview wallpaper runtime is "
				      "not loaded.\n", stderr);
			rc = 1;
		} else {
			if (out && *out)
				fputs(out, stderr);
			else
				fputs("ERROR: Overview status check failed.\n",
				      stderr);
			rc = 1;
		}
		free(out);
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

/* Waits for the recorded host to exit, timeout seconds, or a handled signal. */
static void
preview_wait(long seconds)
{
	static const int sigs[] = {SIGINT, SIGTERM, SIGHUP};
	struct kevent ev[LEN(sigs) + 1], out;
	struct timespec ts, *tp = NULL;
	uint64_t deadline = 0, now, left;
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
	if (!f || fscanf(f, "%ld", &pid) != 1)
		die("panel host record:");
	fclose(f);
	if ((kq = kqueue()) < 0)
		die("kqueue:");
	EV_SET(&ev[0], pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0,
	       NULL);
	for (i = 0; i < LEN(sigs); i++)
		EV_SET(&ev[i + 1], sigs[i], EVFILT_SIGNAL, EV_ADD, 0, 0, NULL);
	if (seconds > 0)
		deadline = now_ms() + (uint64_t)seconds * 1000;
	/* Registration fails with ESRCH when the host already exited. */
	if (kevent(kq, ev, LEN(ev), NULL, 0, NULL) == 0) {
		while (!preview_signal) {
			int n;

			if (seconds > 0) {
				now = now_ms();
				if (now >= deadline)
					break;
				left = deadline - now;
				ts.tv_sec = (time_t)(left / 1000);
				ts.tv_nsec = (long)((left % 1000) * 1000000);
				tp = &ts;
			}
			n = kevent(kq, NULL, 0, &out, 1, tp);
			if (n >= 0 || errno != EINTR)
				break;
		}
	}
	close(kq);
}

static int
panel_preview(const char *height, const char *duration)
{
	char *dir, *cfg;
	struct sigaction sa;
	char *on[] = {(char *)"on"}, *off[] = {(char *)"off"};
	long wait_sec = strtol(duration, NULL, 10);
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
	fputs("Current integrated panel preview; Ctrl-C restores native "
	      "owners.\n",
	      stdout);
	fflush(stdout);
	if (!rc && !preview_signal)
		preview_wait(wait_sec);
	if (panel_cmd(1, off))
		rc = 1;
	saved = preview_signal ? 128 + preview_signal : rc;
	remove_tree(dir);
	free(cfg);
	free(dir);
	return saved;
}

static int
menu_bar_cmd(const char *verb)
{
	static const char *const targets[] = {
		"build/panel-session",
		"build/panel-items",
		"build/menubar-bar",
		"build/menubar-bar.dylib",
		"build/menubar-status",
		"build/menubar-status.dylib",
		"build/top-windows",
		"assets/panel/pieces.tsv",
		"assets/panel/solid/pieces.tsv",
	};
	const char *ms = ensure_menu_bar_state();
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	char *cfg, *log;
	struct vec menus = {0}, status_items = {0};
	int rc = 0;

	if (strcmp(verb, "on") && strcmp(verb, "off") &&
	    strcmp(verb, "status"))
		die("menu-bar takes on, off or status");
	if (build_targets(targets, LEN(targets)))
		return 1;
	cfg = menu_bar_config_path();
	bar_commands(cfg, exclude, &menus, &status_items);
	mkdir_p(ms);

	if (!strcmp(verb, "on")) {
		if (is_on("panel")) {
			fputs("ERROR: panel is active; run mak4 panel off "
			    "before mak4 menu-bar on\n", stderr);
			rc = 1;
		} else {
			if (bar_on_in(ms, "menu-bar", "menubar", cfg, &menus,
			    &status_items)) {
				bar_off_in(ms, "menu-bar", &menus,
				    &status_items, 0);
				die("menu-bar update incomplete; standalone "
				    "bar retired");
			}
			fputs("PASS: Menu bar on.\n", stdout);
		}
	} else if (!strcmp(verb, "off")) {
		rc = menu_bar_off(ms, &menus, &status_items, 1);
	} else if (!is_on("menu-bar")) {
		if (is_on("panel")) {
			fputs("HALT: Menu bar disabled by panel.\n", stdout);
		} else if (mak4_native_menubar_present(0)) {
			fputs("NATV: Menu bar is native.\n", stdout);
		} else {
			fputs("ERROR: native menu bar is missing.\n", stdout);
			rc = 1;
		}
	} else {
		log = pathf("%s/status.log", ms);
		rc = bar_status_live(ms, "menu-bar");
		if (state_status_in(ms, "status", log, (int)status_items.n,
		    status_items.v))
			rc = 1;
		free(log);
	}
	vfree(&menus);
	vfree(&status_items);
	free(cfg);
	return rc;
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
	static const struct {
		char *domain, *key, *type, *value;
	} tweaks[] = {
	    {"com.apple.finder", "DisableAllAnimations", "-bool", "true"},
	    {"com.apple.finder", "FXDefaultSearchScope", "-string", "SCcf"},
	    {"com.apple.desktopservices", "DSDontWriteNetworkStores",
	        "-bool", "true"},
	    {"com.apple.desktopservices", "DSDontWriteUSBStores",
	        "-bool", "true"},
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
				char *argv[] = {"defaults", "read", tweaks[i].domain,
				    tweaks[i].key, NULL};
				char *cur;

				cur = capture_trim(argv);
				fprintf(fp, "%s\t%s\t%s\t%s\n", tweaks[i].domain,
				    tweaks[i].key, tweaks[i].type, cur ? cur : "<unset>");
				free(cur);
			}
			if (ferror(fp))
				die("write Finder preferences backup:");
			if (fclose(fp) != 0)
				die("close Finder preferences backup:");
		}
		for (i = 0; i < (int)LEN(tweaks); i++) {
			char *argv[] = {"defaults", "write", tweaks[i].domain,
			    tweaks[i].key, tweaks[i].type, tweaks[i].value, NULL};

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
			char *argv[] = {"defaults", "write", NULL, NULL,
			    NULL, NULL, NULL};
			int n;

			for (n = 1; n < 4; n++) {
				p = strchr(fields[n - 1], '\t');
				if (!p)
					die("malformed Finder preferences "
					    "backup");
				*p = '\0';
				fields[n] = p + 1;
			}
			argv[2] = fields[0];
			argv[3] = fields[1];
			if (!strcmp(fields[3], "<unset>")) {
				argv[1] = "read";
				if (run_null(argv))
					continue;
				argv[1] = "delete";
			} else {
				argv[4] = fields[2];
				argv[5] = fields[3];
				if (!strcmp(fields[2], "-bool")) {
					if (!strcmp(fields[3], "1"))
						argv[5] = "true";
					else if (!strcmp(fields[3], "0"))
						argv[5] = "false";
				}
			}
			if (run_inherit(argv)) {
				fprintf(stderr, "ERROR: restoring Finder "
				    "preference %s %s failed\n", fields[0], fields[1]);
				rc = 1;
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
			char *argv[] = {"defaults", "read", tweaks[i].domain,
			    tweaks[i].key, NULL};
			char *cur;

			cur = capture_trim(argv);
			if (!cur ||
			    (strcmp(cur, tweaks[i].value) &&
			     !(!strcmp(tweaks[i].type, "-bool") &&
			       !strcmp(cur, "1")))) {
				printf("ERROR: %s %s is '%s', not %s\n",
				    tweaks[i].domain, tweaks[i].key,
				    cur ? cur : "unset", tweaks[i].value);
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
	char *args[] = {"run", "finder-preview", "0", "verify"};
	char *out, *result;
	int previews, buttons;
	pid_t pid;

	previews = runtime_capture(LEN(args), args, &out, 1) == 0;
	free(out);
	pid = fork_checked();
	if (pid == 0) {
		char *app[] = {"Finder"};

		silence_stdout();
		silence_stderr();
		_exit(window_buttons("status", 1, app) ? 1 : 0);
	}
	buttons = wait_status(pid) == 0;
	result = pathf("%s%s", previews ? "folderpreview " : "",
	    buttons ? "windowbuttons " : "");
	return result;
}

static int
finder_relaunch(void)
{
	char *was;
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
		old = mak4_user_process_named("Finder");
		if (old > 0 && kill(old, SIGTERM) < 0 && errno != ESRCH) {
			free(was);
			return 1;
		}
		i = old > 0 ? mak4_exit_wait(old, 5000) : 1;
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
		char a[33] = "0", b[33] = "0", *path, *build_id;
		char *printargv[] = {"/bin/launchctl", "print", NULL, NULL};
		char *printid = pathf("gui/%s/%s", uid, label);

		path = pathf("%s/build/window-buttons", root);
		mak4_file_digest(path, MAK4_MD5, a);
		free(path);
		path = pathf("%s/build/window-buttons.dylib", root);
		mak4_file_digest(path, MAK4_MD5, b);
		free(path);
		build_id = pathf("%s-%s", a, b);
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
		}
		free(printid);
		{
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
		fputs("ERROR: launch watcher stopped (new apps get no KDE "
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
	char *call;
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
	call = pathf("org.mak4.windowbuttons.%d", (int)getuid());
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

static const struct module {
	const char *name, *label, *title;
} modules[] = {
    {"panel", "Panel", "Panel"},
    {"overview", "Overview", "Overview"},
    {"menu-bar", "Menu bar", "Menu bar"},
    {"dock/background", "Background", "Dock background"},
    {"dock/finder-icon", "Finder icon", "Dock Finder icon"},
    {"dock/trash-icon", "Trash icon", "Dock trash icon"},
    {"finder/preferences", "Preferences", "Finder preferences"},
    {"finder/folder-previews", "Folder previews", "Finder folder previews"},
    {"window-buttons", "Window buttons", "Window buttons"},
    {"icon-theme", "Icon theme", "Icon theme"},
};

static const struct module *
find_module(const char *name)
{
	size_t i;

	for (i = 0; i < LEN(modules); i++)
		if (!strcmp(modules[i].name, name))
			return &modules[i];
	return NULL;
}

static int
starts_with(const char *s, const char *prefix)
{
	return !strncmp(s, prefix, strlen(prefix));
}

static int
wanted(const char *name)
{
	return strcmp(name, "menu-bar") && !starts_with(name, "menu-bar/") &&
	       !starts_with(name, "dock/");
}

static const char *
label(const char *name)
{
	const struct module *module = find_module(name);

	if (module)
		return module->label;
	if (!strcmp(name, "menu-bar"))
		return "Menu bar";
	if (!strcmp(name, "dock"))
		return "Dock";
	if (!strcmp(name, "finder"))
		return "Finder";
	return name;
}

static char *
title(const char *name)
{
	const struct module *module = find_module(name);

	return copy_string(module ? module->title : label(name));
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
	if (!strcmp(name, "menu-bar")) {
		const char *ms = ensure_menu_bar_state();
		char *pending = pathf("%s/restore.pending", ms);

		rc = file_exists(pending) || state_alive_in(ms, "host") == 0 ||
		    state_alive_in(ms, "menus") == 0;
		free(pending);
		return rc;
	}
	if (!strcmp(name, "overview")) {
		path = pathf("%s/active", overview_state);
		rc = file_exists(path);
		free(path);
		return rc;
	}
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

	if (!strcmp(name, "panel") || !strcmp(name, "menu-bar") ||
	    !strcmp(name, "overview") || !strcmp(name, "finder/preferences"))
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
	if (!strcmp(name, "menu-bar"))
		return menu_bar_cmd(verb);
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
		build_targets(targets, LEN(targets));
		rc = theme_run(root, mapped, argc, argv);
		if (rc)
			return rc;
		if (strcmp(mapped, "status")) {
			if (argc == 0)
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
	size_t i;
	int n, alive;

	for (i = 0; i < LEN(apps); i++) {
		if (!(mask & (1U << i)))
			continue;
		old[i] = mak4_user_process_named(apps[i]);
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
				const char *name = modules[i].name;

				if (!strcmp(name, "panel") ||
				    !strcmp(name, "menu-bar") ||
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
		char theme_name[256];
		char *themedir;
		int found = 0;

		mkdir_p(setdir);
		if (!mak4_kde_resolve_setting("MAK4_ICON_THEME",
		        "kdeglobals][Icons", "Theme", "", theme_name,
		        sizeof(theme_name)) ||
		    !*theme_name)
			mak4_kde_resolve_setting("MAK4_THEME",
			    "plasmarc][Theme", "name", "oxygen", theme_name,
			    sizeof(theme_name));
		themedir = pathf("%s/backups/%s-theme", root, theme_name);
		if (dir_nonempty(themedir)) {
			found = 1;
		} else {
			char *backups_dir = pathf("%s/backups", root);
			DIR *bd = opendir(backups_dir);
			struct dirent *de;

			if (bd) {
				while ((de = readdir(bd))) {
					size_t n = strlen(de->d_name);
					if (n > 6 &&
					    !strcmp(de->d_name + n - 6, "-theme")) {
						char *cand = pathf("%s/%s",
						    backups_dir, de->d_name);
						if (dir_nonempty(cand))
							found = 1;
						free(cand);
						if (found)
							break;
					}
				}
				closedir(bd);
			}
			free(backups_dir);
		}
		free(themedir);
		if (found) {
			char *path = mark("icon-theme");

			touch(path);
			free(path);
		}
	}
	free(ondir);
	free(setdir);
}

static int
halted_by_panel(const char *name)
{
	return (!strcmp(name, "menu-bar") || starts_with(name, "dock/")) &&
	       is_on("panel");
}

static int
is_service_module(const char *name)
{
	return !strcmp(name, "panel") || !strcmp(name, "overview");
}

static void
emit_inactive(const char *name, const char *what, const char *suffix)
{
	if (halted_by_panel(name))
		printf("HALT: %s disabled by panel%s.\n", what, suffix);
	else if (is_service_module(name))
		printf("HALT: %s is already off%s.\n", what, suffix);
	else
		printf("NATV: %s is already native%s.\n", what, suffix);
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
			if (argc == 0 || starts_with(name, "dock/"))
				set_mark(name, "on");
			printf("PASS: %s on.\n", what);
		}
	} else if (!strcmp(verb, "off")) {
		int needs_recovery = argc == 0 && !strcmp(name, "menu-bar") &&
		    !is_on(name) && !is_on("panel") &&
		    !mak4_native_menubar_present(0);

		if (argc == 0 && !is_on(name) && !needs_recovery) {
			emit_inactive(name, what, " (unchanged)");
			free(what);
			return 0;
		}
		rc = do_module(name, "off", argc, argv);
		if (!rc && argc == 0) {
			set_mark(name, "off");
			printf("%s: %s off.\n",
			    (is_service_module(name) ||
			     halted_by_panel(name)) ? "HALT" : "NATV", what);
		}
	} else if (!strcmp(verb, "status")) {
		if (argc == 0 && !is_on(name)) {
			if (!strcmp(name, "menu-bar") && !is_on("panel")) {
				rc = menu_bar_cmd("status");
				free(what);
				return rc;
			}
			emit_inactive(name, what, " (unchanged)");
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
		if (starts_with(modules[i].name, group) &&
		    modules[i].name[strlen(group)] == '/')
			if (module_run(modules[i].name, verb, 0, NULL))
				rc = 1;
	}
	return rc;
}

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
		struct rusage usage = {0};
		FILE *peakfile;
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
		rc = wait_usage(inner, &usage);
		if ((peakfile = fopen(peak, "a"))) {
			fprintf(peakfile, "%ld\n", usage.ru_maxrss);
			fclose(peakfile);
		}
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
	if (starts_with(module, "dock/")) {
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
push_bar_report_rows(struct vec *a, const char *prefix, const char *dir,
    const char *window_label, int with_dock)
{
	vpush(a, prefix);
	vpush(a, "--");
	vpush(a, "Global Menu");
	vpush_owned(a, pathf("%s-global-menu", prefix));
	vpush(a, "pidfile");
	vpush_owned(a, pathf("%s/menus.pid", dir));
	vpush(a, "menubar-bar");
	vpush(a, "output");
	vpush(a, "--");
	vpush(a, "System Tray");
	vpush_owned(a, pathf("%s-system-tray", prefix));
	vpush(a, "pidlist");
	vpush_owned(a, pathf("%s/status.pids", dir));
	vpush(a, "--");
	vpush(a, window_label);
	vpush_owned(a, pathf("%s-window", prefix));
	vpush(a, "pidfile");
	vpush_owned(a, pathf("%s/host.pid", dir));
	vpush(a, "panel-items");
	if (with_dock) {
		vpush(a, "app");
		vpush(a, "Dock");
	}
	vpush(a, "--");
	vpush(a, "WindowServer");
	vpush_owned(a, pathf("%s-windowserver", prefix));
	vpush(a, "app");
	vpush(a, "WindowServer");
}

static int
bar_report_expanded(const char *prefix)
{
	char *window_time = pathf("%s/%s-window.time", run_tmp, prefix);
	char *ws_time = pathf("%s/%s-windowserver.time", run_tmp, prefix);
	int expanded = is_on(prefix) || file_exists(window_time) ||
	    file_exists(ws_time);

	free(window_time);
	free(ws_time);
	return expanded;
}

static void
report_rows(int *failed)
{
	static const char *groups[] = {"panel",          "overview",
	                               "menu-bar",       "dock",
	                               "finder",         "window-buttons",
	                               "icon-theme"};
	size_t g, i;

	for (g = 0; g < LEN(groups); g++) {
		const char *name = groups[g];
		struct vec a = {0};
		int rc;

		vpush_owned(&a, pathf("%s/build/mak4-report", root));
		vpush(&a, "row");
		vpush(&a, run_tmp);
		vpush(&a, label(name));
		if (!strcmp(name, "panel")) {
			push_bar_report_rows(&a, "panel", panel_state,
			    "Panel window", 1);
		} else if (!strcmp(name, "menu-bar") &&
		    bar_report_expanded("menu-bar")) {
			push_bar_report_rows(&a, "menu-bar",
			    ensure_menu_bar_state(), "Bar window", 0);
		} else if (!strcmp(name, "dock") || !strcmp(name, "finder")) {
			vpush(&a, "-");
			for (i = 0; i < LEN(modules); i++)
				if (starts_with(modules[i].name, name) &&
				    modules[i].name[strlen(name)] == '/')
					append_part(&a, modules[i].name);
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
		if (included(modules[i].name, only) && is_on(modules[i].name))
			any = 1;
	if (!strcmp(verb, "on") || (!strcmp(verb, "off") && any)) {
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
	/*
	 * Off: the icon cache restore needs neither the panel nor the other
	 * modules; it runs alongside them, its restarts deferred to the end.
	 */
	if (!strcmp(verb, "off") && (!only || !*only)) {
		setenv("MAK4_RESTART_DIR", run_tmp, 1);
		jpush(&early, job_start("icon-theme", "off"));
		icons_early = 1;
	}
	if (!strcmp(verb, "off") && included("panel", only) &&
	    is_on("panel")) {
		job_sync("panel", "off");
		panel_early = 1;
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
	}
	if (!only || !*only) {
		setenv("MAK4_BUILT", "1", 1);
		if (strcmp(verb, "status"))
			tidy_state();
	}
	phase("build and tidy");
	if ((!only || !*only) && strcmp(verb, "status"))
		setenv("MAK4_RESTART_DIR", run_tmp, 1);
	if (!strcmp(verb, "on") && (!only || !*only)) {
		char *finder_load = pathf("%s/finder-load", run_tmp);
		int force_finder, menu_bar_stopped = 0;

		/*
		 * Stop any standalone menu-bar before starting panel so its
		 * outputs-restore/kawase-off cannot race panel startup.
		 */
		if (is_on("menu-bar")) {
			job_sync("menu-bar", "off");
			menu_bar_stopped = 1;
			phase("menu-bar off");
		}
		/*
		 * The panel and window buttons do not depend on the icon cache
		 * or on Finder: they start now. The Dock session re-retires
		 * the Dock and the watchers load into the relaunched Finder.
		 */
		jpush(&early, job_start("panel", "on"));
		jpush(&early, job_start("window-buttons", "on"));
		panel_early = buttons_early = 1;
		/*
		 * Finder preferences only records its Finder restart here:
		 * it runs beside the icon theme. Unused modules wait until
		 * early panel startup settles so is_on("panel") is accurate.
		 */
		jpush(&jobs, job_start("finder/preferences", "on"));
		job_sync("icon-theme", "on");
		phase("icon theme on");
		jwait(&jobs, NULL);
		phase("Finder preferences");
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
			runtime_command(&a, 0, NULL);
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
		jwait(&early, &rc);
		phase("early panel and window buttons");
		for (i = 0; i < LEN(modules); i++) {
			if (wanted(modules[i].name))
				continue;
			if (!strcmp(modules[i].name, "menu-bar") &&
			    menu_bar_stopped)
				continue;
			jpush(&jobs, job_start(modules[i].name, "off"));
		}
	}
	for (i = 0; i < LEN(modules); i++) {
		const char *name = modules[i].name;

		if (!included(name, only))
			continue;
		if (!strcmp(verb, "on") && (!only || !*only) && !wanted(name))
			continue;
		if (!strcmp(name, "panel")) {
			if (panel_early)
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

	if (only && *only) {
		for (i = 0; i < LEN(modules); i++)
			if (!included(modules[i].name, only))
				jpush(&jobs, job_start(modules[i].name, "status"));
		jwait(&jobs, NULL);
	}
	report_rows(&failed);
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
	return find_module(name) != NULL;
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
	menu_bar_state = pathf("%s/menu-bar-host", dock_state);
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
	char id[65];

	if (mak4_file_digest(receipt, MAK4_SHA256, id) < 0)
		fputs("mak4 development checkout\n", stdout);
	else
		printf("mak4 %.12s\n", id);
	free(receipt);
	return 0;
}

static int
cmd_panel(int argc, char **argv)
{
	const char *arg = argc ? argv[0] : "status";

	if (!strcmp(arg, "size") || !strcmp(arg, "verify"))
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
	if (!strcmp(command, "menu-bar")) {
		if (!nrest || !strcmp(rest[0], "on") ||
		    !strcmp(rest[0], "off") || !strcmp(rest[0], "status")) {
			const char *v =
			    verb_arg(nrest ? rest[0] : NULL, "menu-bar");

			if (nrest > 1)
				die("mak4 menu-bar %s takes no arguments",
				    rest[0]);
			if (getenv("MAK4_RUN") && *getenv("MAK4_RUN"))
				return module_run("menu-bar", v, 0, NULL);
			return run_all(v, "menu-bar");
		}
		return cmd_group(command, nrest, rest);
	}
	if (!strcmp(command, "dock")) {
		if (nrest && !strcmp(rest[0], "verify")) {
			if (nrest > 1)
				die("mak4 dock verify takes no arguments");
			return group_run("dock", "status");
		}
		if (nrest && (!strcmp(rest[0], "test-layout") ||
		    !strcmp(rest[0], "frames-retire") ||
		    !strcmp(rest[0], "frames-restore"))) {
			static const char *const targets[] = {
				"build/dock-background.dylib",
				"build/dock-call",
				"build/mak4-inject",
				"assets/panel/pieces.tsv",
			};

			if (nrest > 1)
				die("mak4 dock %s takes no arguments",
				    rest[0]);
			if (build_targets(targets, LEN(targets)))
				return 1;
			return dock_panel(
			    !strcmp(rest[0], "frames-retire") ? "1" : "0",
			    rest[0]);
		}
		return cmd_group(command, nrest, rest);
	}
	if (!strcmp(command, "finder"))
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

		if (!strcmp(arg, "list") || !strcmp(arg, "update") ||
		    !strcmp(arg, "verify")) {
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
