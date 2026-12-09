#define _DARWIN_C_SOURCE

#include <sys/stat.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/proc.h>

#include <ApplicationServices/ApplicationServices.h>
#include <CommonCrypto/CommonDigest.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <libproc.h>
#include <mach-o/dyld.h>
#include <math.h>
#include <notify.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "util.h"
#include "asset-path.h"
#include "command.h"
#include "icons.h"
#include "theme.h"
#include "theme-switch.h"
#include "process.h"
#include "bundle.h"
#include "panel/exit-wait.h"
#include "panel/process.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define starts_with mak4_starts
#define write_text mak4_write_text
#define silence_stdout() redirect(STDOUT_FILENO, -2)
#define silence_stderr() redirect(STDERR_FILENO, -2)
#define windowserver(v) windowserver_run((v), NULL)

enum {
	RESTART_DOCK = 1,
	RESTART_FINDER = 2
};
enum {
	MOD_SKIP_ON = 1U << 0,
	MOD_PERSIST = 1U << 1,
	MOD_SERVICE = 1U << 2,
	MOD_HALT_PANEL = 1U << 3,
	MOD_CUSTOM_MARK = 1U << 4,
};

struct jobs {
	pid_t *v;
	size_t n, cap;
};

char *argv0;
static char *root, *self, *dock_state, *panel_state, *menu_bar_state,
	*panel_config, *settings, *run_tmp;
static int verbose;
static uint64_t phase_start, password_ms, step_at;

static int is_on(const char *name);
static int panel_cmd(int argc, char **argv);
static int window_buttons(const char *verb, int argc, char **argv);
static int finder_relaunch(void);

static const struct module {
	const char *name, *label, *title;
	unsigned flags;
} modules[] = {
	{ "panel", "Panel", "Panel", MOD_SERVICE | MOD_CUSTOM_MARK },
	{ "menu-bar", "Menu bar", "Menu bar",
	  MOD_SKIP_ON | MOD_HALT_PANEL | MOD_CUSTOM_MARK },
	{ "dock/background", "Background", "Dock background",
	  MOD_SKIP_ON | MOD_HALT_PANEL },
	{ "dock/finder-icon", "Finder icon", "Dock Finder icon",
	  MOD_SKIP_ON | MOD_HALT_PANEL },
	{ "dock/trash-icon", "Trash icon", "Dock trash icon",
	  MOD_SKIP_ON | MOD_HALT_PANEL },
	{ "finder/preferences", "Preferences", "Finder preferences",
	  MOD_PERSIST | MOD_CUSTOM_MARK },
	{ "finder/folder-previews", "Folder previews",
	  "Finder folder previews", 0 },
	{ "window-buttons", "Window buttons", "Window buttons", 0 },
	{ "icon-theme", "Icon theme", "Icon theme", MOD_PERSIST },
};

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
jwait(struct jobs *j, int *failed)
{
	size_t i;

	for (i = 0; i < j->n; i++)
		if (wait_status(j->v[i]) && failed)
			*failed = 1;
	j->n = 0;
}

static void
vpushm(struct vec *v, ...)
{
	va_list ap;
	const char *s;

	va_start(ap, v);
	while ((s = va_arg(ap, const char *)))
		vpush(v, s);
	va_end(ap);
}

static int
vrun(struct vec *v, int (*fn)(char *const *))
{
	int rc = fn(vargv(v));

	vfree(v);
	return rc;
}

int
file_exists(const char *path)
{
	return access(path, F_OK) == 0;
}

static int
path_exists(const char *fmt, ...)
{
	va_list ap;
	char *p;
	int ok;

	va_start(ap, fmt);
	if (vasprintf(&p, fmt, ap) < 0)
		die("vasprintf:");
	va_end(ap);
	ok = file_exists(p);
	free(p);
	return ok;
}

int
dir_exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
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
	DIR *d = opendir(path);
	struct dirent *e;
	int any = 0;

	if (!d)
		return 0;
	while ((e = readdir(d)) && !any)
		any = strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
	closedir(d);
	return any;
}

void
remove_tree(const char *path)
{
	mak4_remove_tree(path, 0);
}

static void
copy_dir_files(const char *src_dir, const char *dst_dir)
{
	DIR *d = opendir(src_dir);
	struct dirent *e;
	char src[PATH_MAX], dst[PATH_MAX];

	mkdir_p(dst_dir);
	while (d && (e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		snprintf(src, sizeof(src), "%s/%s", src_dir, e->d_name);
		snprintf(dst, sizeof(dst), "%s/%s", dst_dir, e->d_name);
		mak4_copy_file(src, dst, 0);
	}
	if (d)
		closedir(d);
}

void
chomp(char *s)
{
	size_t n = strlen(s);

	while (n && strchr("\n \t", s[n - 1]))
		s[--n] = '\0';
}

static int
has_word(const char *list, const char *word)
{
	size_t n = strlen(word);
	const char *p = list;

	while ((p = strstr(p, word))) {
		if ((p == list || strchr(" \n\t", p[-1])) &&
		    (p[n] == '\0' || strchr(" \n\t", p[n])))
			return 1;
		p += n;
	}
	return 0;
}

static uint64_t
now_ms(void)
{
	struct timespec ts;

	return clock_gettime(CLOCK_MONOTONIC, &ts) ?
	               0 :
	               (uint64_t)ts.tv_sec * 1000 +
	                       (uint64_t)ts.tv_nsec / 1000000;
}

/* MAK4_TIMING=1: milliseconds since mak4 1/0 started, at each phase. */
static void
phase(const char *name)
{
	if (mak4_env_on("MAK4_TIMING"))
		fprintf(stderr, "%6llu ms %s\n",
		        (unsigned long long)(now_ms() - phase_start), name);
}

static void
redirect(int target, int spec)
{
	int fd;

	if (spec == -1)
		return;
	fd = spec == -2 ? open("/dev/null", O_WRONLY) : spec;
	if (fd < 0 || dup2(fd, target) < 0)
		_exit(127);
	if (spec == -2)
		close(fd);
}

pid_t
spawn_exec(char *const argv[], int out, int err)
{
	pid_t pid = fork_checked();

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

	while (wait4(pid, &status, 0, usage) < 0)
		if (errno != EINTR)
			return 1;
	return WIFEXITED(status) ? WEXITSTATUS(status) :
	                           128 + WTERMSIG(status);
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
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666),
	    rc;

	if (fd < 0)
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
	pid = spawn_exec(argv, fd[1],
	                 merge_err ? fd[1] : (null_err ? -2 : -1));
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

	if (capture3(argv, 0, 1, &out)) {
		free(out);
		return NULL;
	}
	chomp(out);
	return out;
}

static const char *
verb_cmd(const char *verb)
{
	return !strcmp(verb, "on")     ? "set" :
	       !strcmp(verb, "off")    ? "restore" :
	       !strcmp(verb, "status") ? "verify" :
	                                 verb;
}

static const char *
ensure_menu_bar_state(void)
{
	return menu_bar_state ? menu_bar_state :
	                        (menu_bar_state = pathf("%s/menu-bar-host",
	                                                dock_state));
}

static char *
config_path(const char *def, int use_panel_config)
{
	const char *env = getenv("MAK4_MENU_CONFIG");

	if (env && *env)
		return copy_string(env);
	if (use_panel_config && file_exists(panel_config))
		return copy_string(panel_config);
	return pathf("%s/config/%s", root, def);
}

static void
runtime_vec(struct vec *a, const char *action, int argc, char **argv)
{
	vpushf(a, "%s/build/mak4-runtime", root);
	vpushm(a, root, dock_state, action, NULL);
	vpushv(a, argc, argv);
}

static int
dock_load(const char *mode, int argc, char **argv)
{
	struct vec a = { 0 };

	vpush(&a, "env");
	vpushf(&a, "MAK4_RELAUNCH=%s", mode);
	runtime_vec(&a, "load", argc, argv);
	return vrun(&a, run_inherit);
}

static int
dock_run(int argc, char **argv)
{
	struct vec a = { 0 };

	runtime_vec(&a, "run", argc, argv);
	return vrun(&a, run_inherit);
}

/* Runs one of the panel's commands in the Dock's background runtime. */
static void
resolve_panel_or_dock_dir(const char *role, char *out, size_t size)
{
	if (!strcmp(role, "dock") && mak4_asset_dir(root, "dock", out, size) &&
	    dir_exists(out))
		return;
	if (mak4_asset_dir(root, "panel", out, size))
		return;
	snprintf(out, size, "%s/assets/panel", root);
}

static int
dock_panel(const char *load, const char *cmd)
{
	char panel[PATH_MAX];

	resolve_panel_or_dock_dir("dock", panel, sizeof(panel));
	return dock_run(4, (char *[]){ "dock-background", (char *)load,
	                               (char *)cmd, panel });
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
dock_cmd(const char *sub, const char *kind, const char *verb, const char *arg)
{
	const char *cmd = verb_cmd(verb), *use = "";
	char def[PATH_MAX];
	int load = !strcmp(cmd, "set") || !strcmp(cmd, "toggle") ||
	           !strcmp(cmd, "fade-on");

	if (!kind || !strcmp(cmd, "set")) {
		if (arg && *arg) {
			use = arg;
		} else if (!kind) {
			resolve_panel_or_dock_dir("dock", def, sizeof(def));
			use = def;
		} else if (!strcmp(kind, "finder")) {
			char icondir[PATH_MAX];

			if (!mak4_asset_dir(root,
			                    "icons/places/start-here-kde",
			                    icondir, sizeof(icondir)) ||
			    snprintf(def, sizeof(def), "%s/256.png",
			             icondir) >= (int)sizeof(def) ||
			    !file_exists(def))
				snprintf(def, sizeof(def),
				         "%s/assets/icons/places/"
				         "start-here-kde/256.png",
				         root);
			use = def;
		} else {
			if (!mak4_asset_dir(root, "icons/places", def,
			                    sizeof(def)) ||
			    !dir_exists(def))
				snprintf(def, sizeof(def),
				         "%s/assets/icons/places", root);
			use = def;
		}
	}
	if (kind)
		return dock_run(5, (char *[]){ (char *)sub, load ? "1" : "0",
		                               (char *)kind, (char *)cmd,
		                               (char *)use });
	return dock_run(4, (char *[]){ (char *)sub, load ? "1" : "0",
	                               (char *)cmd, (char *)use });
}

static void
panel_items_vec(struct vec *a, const char *cfg, const char *extra,
                const char *cmd, const char *arg1, const char *arg2)
{
	vpush(a, "env");
	vpushf(a, "MAK4_MENU_CONFIG=%s", cfg);
	if (extra)
		vpush(a, extra);
	vpushf(a, "%s/build/panel-items", root);
	vpushm(a, cmd, root, arg1, NULL);
	if (arg1 && arg2)
		vpush(a, arg2);
}

static void
usage(FILE *out)
{
	fputs("usage: mak4 [-v] [-h [<opt>]] <command> [<args>]\n"
	      "\n"
	      "Desktop lifecycle:\n"
	      "   1                Start panel, Finder, and window buttons\n"
	      "   0                Restore modified modules to native macOS\n"
	      "   -s               Show module and native surface state\n"
	      "   -t               Switch, list or inspect the active KDE "
	      "theme and icons\n"
	      "\n"
	      "Modules (default verb is -s):\n"
	      "   -p               KDE panel replacing Apple's menu bar and "
	      "Dock\n"
	      "   -m               Standalone KDE top bar replacing Apple's "
	      "menu bar\n"
	      "   -d               Theme look for Apple's Dock (without "
	      "panel)\n"
	      "   -f               Finder preferences and live folder "
	      "previews\n"
	      "   -b               KDE close, minimize and maximize buttons\n"
	      "\n"
	      "Options:\n"
	      "   -v               Verbose output\n"
	      "   -h [<opt>]       Show help for mak4 or an option\n"
	      "\n"
	      "States: OK active, NATV native, HALT stopped/disabled by "
	      "panel, "
	      "FAIL error.\n"
	      "See 'mak4 <opt> -h' or 'man mak4' for details.\n",
	      out);
}

static void
icons_usage(FILE *out)
{
	fputs("usage: mak4 -t --icons [1 | 0 | -s] [NAME...]\n\n"
	      "Themes application and folder icons in IconServices "
	      "(default: -s).\n"
	      "Optional NAME filters targets by substring (e.g. Finder).\n"
	      "   1        Apply theme icons, save backups, restart Dock "
	      "and Finder\n"
	      "   0        Restore original icons, restart Dock and "
	      "Finder\n"
	      "   -s       Compare live cache bytes against saved theme "
	      "backups\n",
	      out);
}

static int
cmd_usage(const char *cmd, FILE *out)
{
	static const struct {
		const char *name, *text;
	} cmds[] = {
		{ "1", "usage: mak4 [-v] 1\n\n"
		       "Starts KDE panel, Finder, and window buttons.\n"
		       "Stops any standalone menu-bar or Dock overrides; "
		       "leaves icon theme unchanged.\n" },
		{ "0", "usage: mak4 [-v] 0\n\n"
		       "Stops active modules and restores modified native "
		       "macOS state.\n"
		       "Modules already off are skipped; icon theme is "
		       "restored separately.\n" },
		{ "-s", "usage: mak4 [-v] -s\n\n"
		        "Reports OK, NATV, HALT or FAIL for each module "
		        "and native surface.\n" },
		{ "-p", "usage: mak4 [-v] -p [1 | 0 | -s]\n"
		        "   or: mak4 -p size [POINTS]\n"
		        "   or: mak4 -p opacity [adaptive | translucent | "
		        "opaque]\n"
		        "   or: mak4 -p blur [0..15 | off]\n"
		        "   or: mak4 -p noise [0..14]\n"
		        "   or: mak4 -p contrast [1 | 0 | reset | "
		        "<contrast> <intensity> <saturation>]\n\n"
		        "Controls the KDE panel replacing Apple's menu bar "
		        "and Dock (default: -s).\n"
		        "   1         Start panel, Global Menu, System Tray "
		        "and native retirement\n"
		        "   0         Stop panel and restore native menu "
		        "bar and Dock\n"
		        "   -s        Check live panel host, outputs, blur "
		        "and watcher;\n"
		        "             with -v, also check native retirement "
		        "invariants\n"
		        "             (menubarOutputs, menuBarAgentWindows, "
		        "etc.)\n"
		        "   size      Read or save body thickness in points "
		        "(20..256; default 48)\n"
		        "   opacity   Read or save opacity mode "
		        "(adaptive, translucent or opaque)\n"
		        "   blur      Read or save KWin blur strength "
		        "(0..15 or off; default 15)\n"
		        "   noise     Read or save KWin blur noise strength "
		        "(0..14; default 5)\n"
		        "   contrast  Read, toggle, reset or set Background "
		        "Contrast (0..10)\n" },
		{ "-m",
		  "usage: mak4 -m [1 | 0 | -s]\n\n"
		  "Controls the standalone 24 pt KDE top bar (default: "
		  "-s),\n"
		  "replacing Apple's menu bar while keeping Apple's Dock.\n"
		  "Refuses 1 while panel runs.\n" },
		{ "-d",
		  "usage: mak4 -d [1 | 0 | -s]\n"
		  "   or: mak4 -d <part> [1 | 0 | -s] [<arg>]\n\n"
		  "Themes Apple's Dock when panel is off (default: -s).\n"
		  "Parts:\n"
		  "   background [DIR]      Dock panel artwork (default: "
		  "assets/panel)\n"
		  "   finder-icon [IMAGE]   KDE logo on Finder's Dock tile\n"
		  "   trash-icon [DIR]      Empty and full Trash Dock "
		  "icons\n" },
		{ "-f",
		  "usage: mak4 -f [1 | 0 | -s]\n"
		  "   or: mak4 -f <part> [1 | 0 | -s]\n\n"
		  "Controls Finder customizations (default: -s).\n"
		  "Parts:\n"
		  "   preferences       No animations, current-folder search, "
		  "no .DS_Store\n"
		  "                     on network/USB volumes (relaunches "
		  "Finder)\n"
		  "   folder-previews   Draw live picture previews on folder "
		  "icons\n" },
		{ "-b", "usage: mak4 -b [1 | 0 | -s] [--pid PID | APP...]\n\n"
		        "Themes close, minimize and maximize "
		        "buttons (default: -s).\n"
		        "Without APP or --pid, targets all "
		        "eligible apps and starts a session\n"
		        "watcher for future launches; otherwise "
		        "targets named apps or PID.\n" },
	};
	size_t i;

	for (i = 0; i < LEN(cmds); i++)
		if (!strcmp(cmds[i].name, cmd))
			return fputs(cmds[i].text, out), 1;
	return 0;
}

static void
root_socket(char *out, size_t size)
{
	unsigned char md[CC_SHA256_DIGEST_LENGTH];
	char hash[33];
	int i;

	CC_SHA256(root, (CC_LONG)strlen(root), md);
	for (i = 0; i < 16; i++)
		snprintf(hash + 2 * i, 3, "%02x", md[i]);
	snprintf(out, size, "/var/run/mak4/%d-%s.sock", (int)getuid(), hash);
}

int
elevate_once(void)
{
	static const char *osascript =
		"on run a\n"
		"set c to \"\"\n"
		"repeat with w in a\n"
		"set c to c & quoted form of w & \" \"\n"
		"end repeat\n"
		"do shell script c with prompt \"mak4 needs your "
		"administrator password to change Apple’s menu bar and "
		"Dock.\" with administrator privileges\n"
		"end run";
	char sock[PATH_MAX], bin[PATH_MAX], uid[32];
	uint64_t prompt_start;
	int rc;

	if (geteuid() == 0)
		return 0;
	if (mak4_env_on("MAK4_ADMIN_REFUSED"))
		return 1;
	root_socket(sock, sizeof(sock));
	snprintf(bin, sizeof(bin), "%s/build/mak4-root", root);
	rc = run_null((char *[]){ bin, "run", sock, NULL });
	if (rc != 0) {
		snprintf(uid, sizeof(uid), "%d", (int)getuid());
		rc = run_null((char *[]){ "/usr/bin/sudo", "-n", bin, "serve",
		                          sock, uid, root, NULL });
	}
	if (rc != 0) {
		prompt_start = now_ms();
		rc = run_null((char *[]){ "/usr/bin/osascript", "-e",
		                          (char *)osascript, bin, "serve",
		                          sock, uid, root, NULL });
		password_ms += now_ms() - prompt_start;
	}
	if (rc == 0)
		return 0;
	setenv("MAK4_ADMIN_REFUSED", "1", 1);
	fputs("mak4: administrator password not given.\n", stderr);
	return 1;
}

int
elevate_run(char *const argv[], int quiet_stdout)
{
	struct vec a = { 0 };
	char sock[PATH_MAX];
	int i;

	if (geteuid() == 0)
		return quiet_stdout ? run_stdout_null(argv) :
		                      run_inherit(argv);
	if (elevate_once())
		return 1;
	root_socket(sock, sizeof(sock));
	vpushf(&a, "%s/build/mak4-root", root);
	vpushm(&a, "run", sock, NULL);
	for (i = 0; argv[i]; i++)
		vpush(&a, argv[i]);
	return vrun(&a, quiet_stdout ? run_stdout_null : run_inherit);
}

static int
windowserver_run(const char *verb, char **out)
{
	const char *cmd = verb_cmd(verb);
	char tmp[] = "/private/tmp/mak4-menubar.XXXXXX";
	char report[PATH_MAX], wsbin[PATH_MAX], dylib[PATH_MAX];
	char assets[PATH_MAX], logpath[PATH_MAX], *text, *p, *nl;
	int status;

	if (out)
		*out = NULL;
	if (!mkdtemp(tmp))
		die("mkdtemp:");
	chmod(tmp, 0777);
	snprintf(report, sizeof(report), "%s/report", tmp);
	snprintf(wsbin, sizeof(wsbin), "%s/build/mak4-windowserver", root);
	snprintf(dylib, sizeof(dylib), "%s/build/menubar.dylib", root);
	resolve_panel_or_dock_dir("panel", assets, sizeof(assets));
	status = elevate_run(
		(char *[]){ wsbin, (char *)cmd, dylib, assets, report, NULL },
		1);
	if ((text = read_text(report))) {
		if (!out)
			fputs(text, stdout);
		for (p = text; p && *p; p = nl ? nl + 1 : NULL) {
			nl = strchr(p, '\n');
			if (!strncmp(p, "ERROR:", 6))
				status = 1;
		}
		if (out)
			*out = text;
		else
			free(text);
	} else {
		if (file_exists(report))
			fprintf(stderr,
			        "ERROR: cannot read WindowServer "
			        "report for %s\n",
			        cmd);
		else
			fputs("No report from WindowServer.\n", stderr);
		status = 1;
	}
	if (status) {
		snprintf(logpath, sizeof(logpath), "%s.log", report);
		if ((text = read_text(logpath)) && *text)
			fputs(text, stderr);
		free(text);
	}
	remove_tree(tmp);
	if (status && !out)
		fprintf(stderr, "ERROR: WindowServer %s failed\n", cmd);
	return status;
}

static int
state_alive_in(const char *dir, const char *name)
{
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "%s/%s.pid", dir, name);
	return mak4_panel_alive(path) != 1;
}

static int
panel_alive(const char *name)
{
	return state_alive_in(panel_state, name);
}

static int
live_session_mode(void)
{
	return dock_state && strncmp(dock_state, "/tmp/", 5) != 0 &&
	       strncmp(dock_state, "/private/tmp/", 13) != 0 &&
	       !strstr(dock_state, "/mak4-cli-") &&
	       !strstr(dock_state, "/mak4-lifecycle-");
}

static int
panel_endpoint_alive(void)
{
	return live_session_mode() &&
	       mak4_mach_service_alive("org.mak4.panel.host");
}

static int
buttons_endpoint_alive(void)
{
	char name[64];

	if (!live_session_mode())
		return 0;
	snprintf(name, sizeof(name), "org.mak4.windowbuttons.%u",
	         (unsigned)getuid());
	return mak4_mach_service_alive(name);
}

static pid_t
state_stop_start_in(const char *dir, const char *name)
{
	char path[PATH_MAX];
	pid_t pid = fork_checked();

	/* Only the host drains: it hands the bar and Dock back first. */
	if (pid == 0) {
		int rc;

		snprintf(path, sizeof(path), "%s/%s.pid", dir, name);
		rc = mak4_panel_stop(path, !strcmp(name, "host") ? 30000 : 0);
		if (rc == 0 && live_session_mode()) {
			if (!strcmp(name, "host") &&
			    mak4_mach_service_alive("org.mak4.panel.host"))
				rc = mak4_panel_stop_matching("panel-items",
				                              NULL, 30000);
			else if (!strcmp(name, "menus"))
				rc = mak4_panel_stop_matching("menubar-bar",
				                              "watch", 0);
			else if (!strcmp(name, "window-buttons") &&
			         buttons_endpoint_alive())
				rc = mak4_panel_stop_matching("window-buttons",
				                              "watch", 0);
		}
		_exit(rc != 0);
	}
	return pid;
}

static pid_t
state_spawn_start_in(const char *dir, const char *guard_module,
                     const char *name, int argc, char **argv, int serving)
{
	struct vec a = { 0 };
	char path[PATH_MAX], log[PATH_MAX];
	pid_t pid = fork_checked();

	if (pid)
		return pid;
	snprintf(path, sizeof(path), "%s/%s.pid", dir, name);
	snprintf(log, sizeof(log), "%s/%s.log", dir, name);
	vpushf(&a, "%s/build/panel-session", root);
	/* Only the host's death leaves the desktop without a bar or Dock. */
	if (!strcmp(name, "host"))
		vpushf(&a, "--guard=%s", guard_module);
	vpushv(&a, argc, argv);
	_exit(mak4_panel_spawn(path, log, vargv(&a), 10000, serving) < 0);
}

static int
bar_status_run(const char *dir, const char *verb, const char *cfg)
{
	struct vec a = { 0 };

	vpushf(&a, "%s/build/mak4-status-owners", root);
	vpush(&a, verb);
	if (!strcmp(verb, "apply"))
		vpushf(&a, "%s/build/top-windows", root);
	vpushf(&a, "%s/status.pids", dir);
	vpushf(&a, "%s/status.log", dir);
	vpush(&a, "env");
	vpushf(&a, "MAK4_MENU_CONFIG=%s", cfg);
	vpushf(&a, "%s/build/menubar-status", root);
	vpush(&a, root);
	return vrun(&a, run_inherit);
}

static void
part_time_for(const char *prefix, const char *part, uint64_t start)
{
	const char *dir = getenv("MAK4_PARTS");
	char file[PATH_MAX], body[128];

	if (!dir || !*dir)
		return;
	snprintf(file, sizeof(file), "%s/%s-%s.time", dir, prefix, part);
	snprintf(body, sizeof(body), "%llu %llu\n", (unsigned long long)start,
	         (unsigned long long)now_ms());
	write_text(file, body);
}

static int
parse_int_range(const char *s, long lo, long hi)
{
	char *end;
	long v;

	if (!s || !*s || isspace((unsigned char)*s))
		return 0;
	errno = 0;
	v = strtol(s, &end, 10);
	return !errno && end != s && !*end && v >= lo && v <= hi;
}

static int
parse_double_range(const char *s, double lo, double hi)
{
	char *end;
	double v;

	if (!s || !*s || isspace((unsigned char)*s))
		return 0;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		return 0;
	errno = 0;
	v = strtod(s, &end);
	return !errno && end != s && !*end && isfinite(v) && v >= lo &&
	       v <= hi;
}

static int
is_panel_setting(const char *arg)
{
	return !strcmp(arg, "size") || !strcmp(arg, "opacity") ||
	       !strcmp(arg, "blur") || !strcmp(arg, "noise") ||
	       !strcmp(arg, "contrast");
}

static int
panel_setting(int argc, char **argv, const char *cfg)
{
	struct vec a = { 0 };
	const char *key = argv[0];
	char dir[PATH_MAX];

	if (argc == 1) {
		panel_items_vec(&a, cfg, NULL, "get", key, NULL);
		return vrun(&a, run_inherit);
	}
	if (!strcmp(key, "size")) {
		if (argc > 2)
			die("-p size [20..256] (see 'mak4 -p -h')");
		if (!parse_int_range(argv[1], 20, 256))
			die("panel size must be an integer from 20 to 256");
	} else if (!strcmp(key, "opacity")) {
		if (argc != 2 || (strcmp(argv[1], "adaptive") &&
		                  strcmp(argv[1], "translucent") &&
		                  strcmp(argv[1], "opaque")))
			die("panel opacity must be adaptive, translucent or "
			    "opaque");
	} else if (!strcmp(key, "blur")) {
		if (argc != 2 || (strcmp(argv[1], "off") &&
		                  !parse_int_range(argv[1], 0, 15)))
			die("panel blur must be 0 to 15 or off");
	} else if (!strcmp(key, "noise")) {
		if (argc != 2 || !parse_int_range(argv[1], 0, 14))
			die("panel noise must be an integer from 0 to 14");
	} else if (!strcmp(key, "contrast")) {
		if (argc == 2) {
			if (strcmp(argv[1], "1") && strcmp(argv[1], "0") &&
			    strcmp(argv[1], "reset"))
				die("panel contrast takes 1, 0, reset or "
				    "CONTRAST INTENSITY SATURATION");
		} else if (argc == 4) {
			if (!parse_double_range(argv[1], 0.0, 10.0) ||
			    !parse_double_range(argv[2], 0.0, 10.0) ||
			    !parse_double_range(argv[3], 0.0, 10.0))
				die("panel contrast values must be numbers "
				    "from 0 to 10");
		} else {
			die("panel contrast takes 1, 0, reset or "
			    "CONTRAST INTENSITY SATURATION");
		}
	}
	snprintf(dir, sizeof(dir), "%s", panel_config);
	mkdir_p(dirname(dir));
	panel_items_vec(&a, cfg, NULL, "set", panel_config, key);
	if (!strcmp(key, "blur") && !strcmp(argv[1], "off"))
		vpush(&a, "0");
	else
		vpushv(&a, argc - 1, argv + 1);
	if (vrun(&a, run_inherit))
		die("cannot save panel %s", key);
	if (panel_alive("host") == 0 || panel_alive("menus") == 0) {
		setenv("MAK4_MENU_CONFIG", panel_config, 1);
		panel_cmd(1, (char *[]){ (char *)"on" });
	}
	if (!strcmp(key, "size"))
		printf("PASS: panel size %s points (saved in %s).\n", argv[1],
		       panel_config);
	else if (argc == 4)
		printf("PASS: panel %s %s %s %s (saved in %s).\n", key,
		       argv[1], argv[2], argv[3], panel_config);
	else
		printf("PASS: panel %s %s (saved in %s).\n", key, argv[1],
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

	return value &&
	       CFStringGetCString(value, text, sizeof(text),
	                          kCFStringEncodingUTF8) &&
	       !strcmp(text, name);
}

static int
scan_menubar_windows(int *ws_outputs, int *underbelly_out, int *agent_bars,
                     int *menubar_outputs, int *shown_status, int *cc_status,
                     pid_t *agent_out, pid_t *cc_out)
{
	CFArrayRef windows;
	CFIndex i, count;
	pid_t ws_pid = (ws_outputs || underbelly_out) ?
	                       mak4_process_named("WindowServer") :
	                       0;
	pid_t agent_pid = mak4_user_process_named("MenuBarAgent");
	pid_t cc_pid = cc_out ? mak4_user_process_named("ControlCenter") : 0;
	int ws = 0, underbelly = 0, agent = 0, outputs = 0;
	int shown = 0, kept = 0;

	if (agent_out)
		*agent_out = agent_pid;
	if (cc_out)
		*cc_out = cc_pid;
	if (!(windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	                                           kCGNullWindowID)))
		return 0;
	for (i = 0, count = CFArrayGetCount(windows); i < count; i++) {
		CFDictionaryRef window = CFArrayGetValueAtIndex(windows, i);
		int layer = cg_window_int(window, kCGWindowLayer);
		int owner = cg_window_int(window, kCGWindowOwnerPID);
		CFBooleanRef on =
			CFDictionaryGetValue(window, kCGWindowIsOnscreen);
		int shown_now = on && CFBooleanGetValue(on);
		int from_ws =
			(ws_pid > 0 ?
			         owner == (int)ws_pid :
			         (cg_window_named(window, kCGWindowOwnerName,
			                          "Window Server") ||
			          cg_window_named(window, kCGWindowOwnerName,
			                          "WindowServer")));

		if (underbelly_out && from_ws &&
		    cg_window_named(window, kCGWindowName, "underbelly"))
			underbelly++;
		if (layer == 24) {
			if (agent_pid > 0 && owner == (int)agent_pid)
				agent++;
			if (cg_window_named(window, kCGWindowName,
			                    "Menubar")) {
				outputs++;
				if (ws_outputs && from_ws)
					ws++;
			}
		} else if (layer == 25) {
			shown += shown_now;
			if (cc_pid > 0 && owner == (int)cc_pid)
				kept++;
		}
	}
	CFRelease(windows);
	if (ws_outputs)
		*ws_outputs = ws;
	if (underbelly_out)
		*underbelly_out = underbelly;
	if (agent_bars)
		*agent_bars = agent;
	if (menubar_outputs)
		*menubar_outputs = outputs;
	if (shown_status)
		*shown_status = shown;
	if (cc_status)
		*cc_status = kept;
	return 1;
}

#if !defined(mak4_native_menubar_present) || \
	!defined(mak4_native_menubar_retired)
static int
poll_native_menubar(int want_present, int wait_ms, int step_ms)
{
	uint64_t deadline = now_ms() + (wait_ms > 0 ? (uint64_t)wait_ms : 0);

	for (;;) {
		int ws = 0, underbelly = 0, agent = 0;
		pid_t agent_pid = 0;

		if (scan_menubar_windows(&ws, &underbelly, &agent, NULL, NULL,
		                         NULL, &agent_pid, NULL) &&
		    (want_present ? (ws > 0 && (agent_pid <= 0 || agent > 0)) :
		                    (!ws && !underbelly && !agent)))
			return 1;
		if (wait_ms <= 0 || now_ms() >= deadline)
			return 0;
		usleep((useconds_t)step_ms * 1000);
	}
}
#endif

#ifndef mak4_native_menubar_present
#define mak4_native_menubar_present(ms) poll_native_menubar(1, (ms), 50)
#endif

#ifndef mak4_native_menubar_retired
#define mak4_native_menubar_retired(ms) poll_native_menubar(0, (ms), 25)
#endif

static int
bar_menus_run(const char *cfg, const char *cmd, const char *spawn_dir,
              const char *guard_module)
{
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	struct vec a = { 0 };
	int rc;

	vpush(&a, "env");
	vpushf(&a, "MAK4_MENU_CONFIG=%s", cfg);
	vpushf(&a, "MAK4_MENU_EXCLUDE=%s", exclude ? exclude : "");
	vpush(&a, "MAK4_MENU_INITIALIZED=1");
	vpushf(&a, "%s/build/menubar-bar", root);
	vpush(&a, root);
	vpush(&a, cmd);
	if (spawn_dir) {
		rc = wait_status(state_spawn_start_in(
			spawn_dir, guard_module, "menus", (int)a.n, a.v, -1));
		vfree(&a);
		return rc;
	}
	return vrun(&a, run_inherit);
}

static int
bar_on_in(const char *dir, const char *guard_module, const char *host_mode,
          const char *cfg, int with_dock)
{
	uint64_t ws_start, menu_start, host_start, status_start;
	pid_t old_menus, old_host, menu_job, host_spawn, height_job, top_job;
	int rc, host_rc, menu_rc, status_rc, top_rc, top_fd, verify_rc = 0;
	int serving[2];
	ssize_t acknowledged;
	char byte, status_setup[64], status_notice[128], setup_env[96];
	char pending[PATH_MAX], pids[PATH_MAX], top_path[PATH_MAX];
	char status_bin[PATH_MAX];
	struct vec a = { 0 };

	mkdir_p(dir);
	snprintf(pending, sizeof(pending), "%s/restore.pending", dir);
	snprintf(pids, sizeof(pids), "%s/status.pids", dir);
	touch(pending);
	old_menus = state_stop_start_in(dir, "menus");
	old_host = state_stop_start_in(dir, "host");
	if (wait_status(old_menus))
		die("previous Global Menu watcher did not stop");
	if (wait_status(old_host))
		die("previous %s host did not stop", guard_module);
	if (file_exists(pids)) {
		if (bar_status_run(dir, "restore", cfg))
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

		panel_items_vec(&a, cfg, NULL, "server-settings", NULL, NULL);
		ws_settings = capture_trim(vargv(&a));
		vfree(&a);
		if (!ws_settings || !*ws_settings)
			failed = 1;
		for (command = ws_settings ?
		                       strtok_r(ws_settings, "\n", &save) :
		                       NULL;
		     command; command = strtok_r(NULL, "\n", &save))
			if (windowserver(command)) {
				fprintf(stderr,
				        "WindowServer setup failed: %s\n",
				        command);
				failed = 1;
			}
		if (with_dock && windowserver("overview-load")) {
			fprintf(stderr,
			        "WindowServer setup failed: overview-load\n");
			failed = 1;
		}
		part_time_for(guard_module, "windowserver", ws_start);
		free(ws_settings);
		_exit(failed);
	}
	host_start = now_ms();
	snprintf(status_setup, sizeof(status_setup), "%d.%llu", getpid(),
	         (unsigned long long)mak4_process_birth(getpid(), 1));
	snprintf(status_notice, sizeof(status_notice),
	         "org.mak4.panel.status-setup.%s", status_setup);
	if (pipe(serving) || fcntl(serving[0], F_SETFD, FD_CLOEXEC) < 0)
		die("panel transport pipe:");
	snprintf(setup_env, sizeof(setup_env), "MAK4_STATUS_SETUP=%s",
	         status_setup);
	panel_items_vec(&a, cfg, setup_env, host_mode, NULL, NULL);
	host_spawn = state_spawn_start_in(dir, guard_module, "host", (int)a.n,
	                                  a.v, serving[1]);
	vfree(&a);
	close(serving[1]);
	menu_start = now_ms();
	fflush(stdout);
	menu_job = fork_checked();
	if (!menu_job) {
		int failed = bar_menus_run(cfg, "on", NULL, NULL) ||
		             bar_menus_run(cfg, "watch", dir, guard_module);

		part_time_for(guard_module, "global-menu", menu_start);
		fflush(NULL);
		_exit(failed);
	}
	snprintf(top_path, sizeof(top_path), "%s/status-owners.%d", dir,
	         (int)getpid());
	top_fd = open(top_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	top_job = -1;
	if (top_fd >= 0) {
		vpushf(&a, "%s/build/top-windows", root);
		vpush(&a, "--status-owners");
		top_job = spawn_exec(vargv(&a), top_fd, -2);
		vfree(&a);
		close(top_fd);
	}
	while ((acknowledged = read(serving[0], &byte, 1)) < 0 &&
	       errno == EINTR)
		;
	close(serving[0]);
	part_time_for(guard_module, "transport", host_start);
	rc = wait_status(height_job);
	top_rc = top_job > 0 ? wait_status(top_job) : 1;
	status_rc = acknowledged == 1 && byte == 'S' ? 0 : 1;
	status_start = now_ms();
	if (!status_rc && !rc) {
		if (!top_rc)
			setenv("MAK4_STATUS_OWNERS_FILE", top_path, 1);
		status_rc = bar_status_run(dir, "apply", cfg);
		unsetenv("MAK4_STATUS_OWNERS_FILE");
	}
	unlink(top_path);
	if (acknowledged == 1 && byte == 'S' &&
	    notify_post(status_notice) != NOTIFY_STATUS_OK)
		status_rc = 1;
	part_time_for(guard_module, "status", status_start);
	host_rc = wait_status(host_spawn);
	part_time_for(guard_module, "window", host_start);
	menu_rc = wait_status(menu_job);
	if (!host_rc && !rc && !status_rc && !menu_rc) {
		snprintf(status_bin, sizeof(status_bin),
		         "%s/build/panel-items", root);
		if (run_stdout_null((char *[]){ status_bin, "status", NULL }))
			verify_rc = 1;
		if (!mak4_native_menubar_retired(1000)) {
			fputs("ERROR: native menu bar did not retire\n",
			      stderr);
			verify_rc = 1;
		}
	}
	if (host_rc || rc || status_rc || menu_rc || verify_rc) {
		fprintf(stderr,
		        "%s setup: host exit %d, "
		        "WindowServer exit %d, status exit %d, menus exit %d, "
		        "verify exit %d\n",
		        guard_module, host_rc, rc, status_rc, menu_rc,
		        verify_rc);
		return 1;
	}
	return 0;
}

static int
bar_off_in(const char *dir, const char *label_name, const char *cfg,
           int with_dock)
{
	struct jobs jobs = { 0 };
	pid_t pid, menu_stop, host_stop;
	char pending[PATH_MAX], pids[PATH_MAX];
	int result = 0;

	mkdir_p(dir);
	snprintf(pending, sizeof(pending), "%s/restore.pending", dir);
	touch(pending);
	menu_stop = state_stop_start_in(dir, "menus");
	host_stop = state_stop_start_in(dir, "host");
	if (wait_status(menu_stop) || wait_status(host_stop))
		return 1;
	fflush(stdout);
	if ((pid = fork_checked()) == 0) {
		int failed = 0;

		silence_stdout();
		failed |= windowserver("kawase-off") != 0;
		if (with_dock)
			failed |= windowserver("overview-unload") != 0;
		if (bar_menus_run(cfg, "off", NULL, NULL)) {
			fputs("ERROR: native app menu restoration failed\n",
			      stderr);
			failed = 1;
		}
		failed |= windowserver("outputs-restore") != 0;
		failed |= bar_status_run(dir, "restore", cfg) != 0;
		_exit(failed);
	}
	jpush(&jobs, pid);
	if (with_dock) {
		fflush(stdout);
		if ((pid = fork_checked()) == 0) {
			silence_stdout();
			silence_stderr();
			dock_panel("0", "frames-restore");
			dock_panel("0", "fade-off");
			_exit(0);
		}
		jpush(&jobs, pid);
	}
	jwait(&jobs, &result);
	free(jobs.v);
	if (!result && !mak4_native_menubar_present(2000)) {
		fputs("ERROR: native menu bar did not return\n", stderr);
		result = 1;
	}
	if (result) {
		fprintf(stderr,
		        "ERROR: %s processes stopped, but native "
		        "runtime restoration failed (see %s/status.log).\n",
		        label_name, dir);
		return 1;
	}
	snprintf(pids, sizeof(pids), "%s/status.pids", dir);
	unlink(pids);
	unlink(pending);
	return 0;
}

static void
bar_activate(const char *dir, const char *guard_module, const char *host_mode,
             const char *cfg, int with_dock, const char *fail_msg)
{
	if (bar_on_in(dir, guard_module, host_mode, cfg, with_dock)) {
		bar_off_in(dir, guard_module, cfg, with_dock);
		die("%s", fail_msg);
	}
}

static int
bar_status_live(const char *dir, const char *label_name)
{
	char bin[PATH_MAX];
	int status = 0;

	if (state_alive_in(dir, "host") == 0) {
		snprintf(bin, sizeof(bin), "%s/build/panel-items", root);
		if (run_inherit((char *[]){ bin, "status", NULL }))
			status = 1;
	} else {
		printf("ERROR: %s host not running.\n", label_name);
		status = 1;
	}
	if (windowserver("outputs-status"))
		status = 1;
	if (windowserver("kawase-status"))
		status = 1;
	if (!strcmp(label_name, "panel")) {
		char *out = NULL;
		int ov_rc = windowserver_run("overview-status", &out);

		if (!ov_rc && out && strstr(out, "PASS:")) {
			fputs(out, stdout);
		} else {
			fputs((out && *out) ?
			              out :
			              "ERROR: Overview wallpaper runtime is "
			              "not loaded.\n",
			      stdout);
			status = 1;
		}
		free(out);
	}
	if (state_alive_in(dir, "menus") == 0) {
		fputs("PASS: Global Menu watcher running.\n", stdout);
	} else {
		fputs("ERROR: Global Menu watcher not running.\n", stdout);
		status = 1;
	}
	return status;
}

static int
menu_bar_off(int announce)
{
	const char *ms = ensure_menu_bar_state();
	char *cfg;
	int rc;

	if (!is_on("menu-bar") && is_on("panel")) {
		if (announce)
			fputs("HALT: Menu bar disabled by panel.\n", stdout);
		return 0;
	}
	cfg = config_path("menubar.json", 0);
	rc = bar_off_in(ms, "menu-bar", cfg, 0);
	free(cfg);
	if (!rc && announce)
		fputs(is_on("panel") ? "HALT: Menu bar disabled by panel.\n" :
		                       "NATV: Menu bar off.\n",
		      stdout);
	return rc;
}

static int
panel_verify_retirement(void)
{
	pid_t controlcentre = 0;
	int outputs = 0, underbelly = 0, agentbars = 0, shown = 0, kept = 0,
	    retired = -1;
	char pidbuf[32], status_bin[PATH_MAX], *out = NULL;
	const char *field;

	if (!scan_menubar_windows(NULL, &underbelly, &agentbars, &outputs,
	                          &shown, &kept, NULL, &controlcentre)) {
		fputs("ERROR: cannot inspect WindowServer window list.\n",
		      stdout);
		return 1;
	}
	if (controlcentre > 0) {
		snprintf(pidbuf, sizeof(pidbuf), "%d", (int)controlcentre);
		snprintf(status_bin, sizeof(status_bin),
		         "%s/build/menubar-status", root);
		if (capture3((char *[]){ status_bin, root, "status", "--pid",
		                         pidbuf, NULL },
		             1, 0, &out) == 0 &&
		    out && (field = strstr(out, "retiredClocks=")))
			retired = atoi(field + 14);
		free(out);
	}
	printf("menubarOutputs=%d underbellyWindows=%d "
	       "menuBarAgentWindows=%d shownStatusWindows=%d "
	       "controlCentreStatusWindows=%d retiredClocks=%d\n",
	       outputs, underbelly, agentbars, shown, kept, retired);
	if (!controlcentre || outputs || underbelly || agentbars || shown ||
	    kept || retired != 1) {
		fputs("ERROR: native menu bar retirement verification "
		      "failed.\n",
		      stdout);
		return 1;
	}
	fputs("PASS: native menu outputs, underbelly, MenuBarAgent bars, "
	      "status windows and clocks retired.\n",
	      stdout);
	return 0;
}

static int
panel_cmd(int argc, char **argv)
{
	char *cfg = config_path("panel.json", 1);
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	int rc = 0;

	if (is_panel_setting(argv[0])) {
		rc = panel_setting(argc, argv, cfg);
	} else if (!strcmp(argv[0], "on")) {
		rc = is_on("menu-bar") && menu_bar_off(0);
		if (!rc) {
			bar_activate(panel_state, "panel", "panel", cfg, 1,
			             "panel update incomplete; replacement "
			             "retired");
			if (exclude && *exclude)
				printf("PASS: KDE panel on (excluded "
				       "from injection: %s).\n",
				       exclude);
			else
				fputs("PASS: KDE panel on.\n", stdout);
		}
	} else if (!strcmp(argv[0], "off")) {
		if (!(rc = bar_off_in(panel_state, "panel", cfg, 1) != 0))
			fputs("HALT: KDE panel off; Global Menu and status "
			      "runtimes retired.\n",
			      stdout);
	} else if (!strcmp(argv[0], "status")) {
		rc = bar_status_live(panel_state, "panel");
	} else {
		die("-p takes 1, 0, -s, size, opacity, blur, noise or "
		    "contrast (see 'mak4 -p -h')");
	}
	free(cfg);
	return rc;
}
static int
menu_bar_cmd(const char *verb)
{
	const char *ms = ensure_menu_bar_state();
	char *cfg;
	int rc = 0;

	if (strcmp(verb, "on") && strcmp(verb, "off") &&
	    strcmp(verb, "status"))
		die("-m takes 1, 0 or -s (see 'mak4 -m -h')");
	if (!strcmp(verb, "off"))
		return menu_bar_off(1);
	cfg = config_path("menubar.json", 0);
	if (!strcmp(verb, "on")) {
		if (is_on("panel")) {
			fputs("ERROR: panel is active; run mak4 -p 0 "
			      "before mak4 -m 1\n",
			      stderr);
			rc = 1;
		} else {
			bar_activate(
				ms, "menu-bar", "menubar", cfg, 0,
				"menu-bar update incomplete; standalone bar "
				"retired");
			fputs("PASS: Menu bar on.\n", stdout);
		}
	} else if (!is_on("menu-bar")) {
		if (is_on("panel"))
			fputs("HALT: Menu bar disabled by panel.\n", stdout);
		else if (mak4_native_menubar_present(0))
			fputs("NATV: Menu bar is native.\n", stdout);
		else {
			fputs("ERROR: native menu bar is missing.\n", stdout);
			rc = 1;
		}
	} else {
		rc = bar_status_live(ms, "menu-bar");
		if (bar_status_run(ms, "status", cfg))
			rc = 1;
	}
	free(cfg);
	return rc;
}

static char *
defaults_read(const char *domain, const char *key)
{
	return capture_trim((char *[]){ "defaults", "read", (char *)domain,
	                                (char *)key, NULL });
}

static int
finder_tweaks(const char *verb)
{
	static const struct {
		char *domain, *key, *type, *value;
	} tweaks[] = {
		{ "com.apple.finder", "DisableAllAnimations", "-bool",
		  "true" },
		{ "com.apple.finder", "FXDefaultSearchScope", "-string",
		  "SCcf" },
		{ "com.apple.desktopservices", "DSDontWriteNetworkStores",
		  "-bool", "true" },
		{ "com.apple.desktopservices", "DSDontWriteUSBStores", "-bool",
		  "true" },
	};
	char bdir[PATH_MAX], dir[PATH_MAX], previous[PATH_MAX];
	char legacy[PATH_MAX];
	int i, ok = 1, rc = 0, has_legacy;

	if (!mak4_backups_dir(root, bdir, sizeof(bdir)))
		snprintf(bdir, sizeof(bdir), "%s/backups", root);
	snprintf(dir, sizeof(dir), "%s/finder-tweaks", bdir);
	snprintf(previous, sizeof(previous), "%s/previous", dir);
	snprintf(legacy, sizeof(legacy), "%s/backups/finder-tweaks/previous",
	         root);
	has_legacy = strcmp(legacy, previous) && file_exists(legacy);
	if (!strcmp(verb, "on")) {
		mkdir_p(dir);
		if (!file_exists(previous) && !has_legacy) {
			FILE *fp = fopen(previous, "w");

			if (!fp)
				die("open %s:", previous);
			for (i = 0; i < (int)LEN(tweaks); i++) {
				char *cur = defaults_read(tweaks[i].domain,
				                          tweaks[i].key);

				fprintf(fp, "%s\t%s\t%s\t%s\n",
				        tweaks[i].domain, tweaks[i].key,
				        tweaks[i].type, cur ? cur : "<unset>");
				free(cur);
			}
			if (ferror(fp) || fclose(fp) != 0)
				die("write Finder preferences backup:");
		}
		for (i = 0; i < (int)LEN(tweaks); i++)
			rc |= run_inherit((char *[]){
				      "defaults", "write", tweaks[i].domain,
				      tweaks[i].key, tweaks[i].type,
				      tweaks[i].value, NULL }) != 0;
		if (rc || finder_relaunch())
			die("Finder preferences could not be applied; backup "
			    "retained");
		fputs("PASS: Finder tweaks on: no animations, searches the "
		      "current folder, no .DS_Store on network/USB volumes.\n",
		      stdout);
	} else if (!strcmp(verb, "off")) {
		const char *src = file_exists(previous) ? previous :
		                  has_legacy            ? legacy :
		                                          NULL;
		char *text, *line, *save = NULL;

		if (!src)
			return fputs("PASS: Finder tweaks were not on.\n",
			             stdout),
			       0;
		if (!(text = read_text(src)))
			die("read %s:", src);
		for (line = strtok_r(text, "\n", &save); line;
		     line = strtok_r(NULL, "\n", &save)) {
			char *f[4] = { line }, *p;
			int n, err;

			for (n = 1; n < 4; n++) {
				if (!(p = strchr(f[n - 1], '\t')))
					die("malformed Finder preferences "
					    "backup");
				*p = '\0';
				f[n] = p + 1;
			}
			if (!strcmp(f[3], "<unset>")) {
				if (run_null((char *[]){ "defaults", "read",
				                         f[0], f[1], NULL }))
					continue;
				err = run_inherit((char *[]){ "defaults",
				                              "delete", f[0],
				                              f[1], NULL });
			} else {
				if (!strcmp(f[2], "-bool") &&
				    (!strcmp(f[3], "1") || !strcmp(f[3], "0")))
					f[3] = *f[3] == '1' ? "true" : "false";
				err = run_inherit(
					(char *[]){ "defaults", "write", f[0],
					            f[1], f[2], f[3], NULL });
			}
			if (err) {
				fprintf(stderr,
				        "ERROR: restoring Finder "
				        "preference %s %s failed\n",
				        f[0], f[1]);
				rc = 1;
			}
		}
		free(text);
		if (rc || finder_relaunch())
			die("%s failed; %sretained",
			    rc ? "Finder settings restoration" :
			         "Finder relaunch",
			    rc ? "backup " : "preferences backup ");
		unlink(src);
		fputs("PASS: Finder tweaks off; previous settings restored.\n",
		      stdout);
	} else if (!strcmp(verb, "status")) {
		for (i = 0; i < (int)LEN(tweaks); i++) {
			char *cur =
				defaults_read(tweaks[i].domain, tweaks[i].key);

			if (!cur || (strcmp(cur, tweaks[i].value) &&
			             !(!strcmp(tweaks[i].type, "-bool") &&
			               !strcmp(cur, "1")))) {
				printf("ERROR: %s %s is '%s', not %s\n",
				       tweaks[i].domain, tweaks[i].key,
				       cur ? cur : "unset", tweaks[i].value);
				ok = 0;
			}
			free(cur);
		}
		fputs(ok ? "PASS: Finder tweaks on.\n" : "", stdout);
		rc = !ok;
	} else {
		die("-f preferences takes 1, 0 or -s (see 'mak4 -f -h')");
	}
	return rc;
}

static char *
finder_features_on(void)
{
	struct vec a = { 0 };
	char *out;
	int previews, buttons;
	pid_t pid;

	runtime_vec(&a, "run", 3,
	            (char *[]){ "finder-preview", "0", "verify" });
	previews = capture3(vargv(&a), 1, 0, &out) == 0;
	vfree(&a);
	free(out);
	pid = fork_checked();
	if (pid == 0) {
		silence_stdout();
		silence_stderr();
		_exit(window_buttons("status", 1,
		                     (char *[]){ (char *)"Finder" }) ?
		              1 :
		              0);
	}
	buttons = wait_status(pid) == 0;
	return pathf("%s%s", previews ? "folderpreview " : "",
	             buttons ? "windowbuttons " : "");
}

static int
request_restart(const char *app)
{
	const char *dir = getenv("MAK4_RESTART_DIR");
	char path[PATH_MAX];

	if (!dir || !*dir)
		return 0;
	snprintf(path, sizeof(path), "%s/restart-%s", dir, app);
	touch(path);
	snprintf(path, sizeof(path), "%s/restart-%s", dock_state, app);
	touch(path);
	return 1;
}

static int
restart_requested(const char *app)
{
	return path_exists("%s/restart-%s", dock_state, app);
}

static void
restart_complete(const char *app)
{
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "%s/restart-%s", dock_state, app);
	if (unlink(path) < 0 && errno != ENOENT)
		die("unlink %s:", path);
}

static int
finder_relaunch(void)
{
	char *was, *p, *save = NULL;
	int old = 0, i, rc = 0;

	if (request_restart("Finder"))
		return 0;
	was = finder_features_on();
	if (has_word(was, "folderpreview")) {
		if (dock_load("force", 1,
		              (char *[]){ (char *)"finder-preview" })) {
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
			free(was);
			return 1;
		}
	}
	for (p = strtok_r(was, " \n", &save); p;
	     p = strtok_r(NULL, " \n", &save)) {
		pid_t pid = fork_checked();

		if (pid == 0) {
			silence_stdout();
			if (!strcmp(p, "folderpreview"))
				_exit(dock_run(3, (char *[]){ "finder-preview",
				                              "0", "set" }) ?
				              1 :
				              0);
			if (!strcmp(p, "windowbuttons"))
				_exit(window_buttons(
					      "on", 1,
					      (char *[]){ (char *)"Finder" }) ?
				              1 :
				              0);
			_exit(0);
		}
		if (wait_status(pid))
			rc = 1;
	}
	free(was);
	if (!rc)
		restart_complete("Finder");
	return rc;
}

static void
cleanup_legacy_buttons_agent(void)
{
	static const char label[] = "org.mak4.windowbuttons";
	const char *home = getenv("HOME");
	char plist[PATH_MAX], service[64];

	if (!home || !*home)
		return;
	snprintf(plist, sizeof(plist), "%s/Library/LaunchAgents/%s.plist",
	         home, label);
	if (!file_exists(plist))
		return;
	snprintf(service, sizeof(service), "gui/%d/%s", (int)getuid(), label);
	run_null((char *[]){ "/bin/launchctl", "bootout", service, NULL });
	unlink(plist);
}

static int
buttons_service(const char *verb)
{
	char bin[PATH_MAX];
	int rc = 0;

	if (!strcmp(verb, "start")) {
		cleanup_legacy_buttons_agent();
		mkdir_p(dock_state);
		if (wait_status(
			    state_stop_start_in(dock_state, "window-buttons")))
			die("previous window button watcher did not stop");
		snprintf(bin, sizeof(bin), "%s/build/window-buttons", root);
		if (wait_status(state_spawn_start_in(
			    dock_state, NULL, "window-buttons", 3,
			    (char *[]){ bin, root, "watch" }, -1)))
			die("window button watcher failed");
		fputs("Window buttons watcher started for this session.\n",
		      stdout);
	} else if (!strcmp(verb, "stop")) {
		if (wait_status(
			    state_stop_start_in(dock_state, "window-buttons")))
			rc = 1;
		cleanup_legacy_buttons_agent();
	} else if (!strcmp(verb, "status")) {
		if (state_alive_in(dock_state, "window-buttons") == 0 ||
		    buttons_endpoint_alive()) {
			fputs("Launch watcher: running.\n", stdout);
		} else {
			fputs("ERROR: launch watcher stopped (new apps get no "
			      "KDE buttons).\n",
			      stdout);
			rc = 1;
		}
	}
	return rc;
}

static int
window_buttons(const char *verb, int argc, char **argv)
{
	struct vec a = { 0 };
	char call[64];
	int status;

	if (strcmp(verb, "on") && strcmp(verb, "off") &&
	    strcmp(verb, "status"))
		die("-b takes 1, 0 or -s (see 'mak4 -b -h')");
	if (strcmp(verb, "status") != 0 && elevate_once() &&
	    !strcmp(verb, "on"))
		return 1;
	if (argc == 0 && !strcmp(verb, "on") && buttons_service("start"))
		return 1;
	snprintf(call, sizeof(call), "org.mak4.windowbuttons.%d",
	         (int)getuid());
	vpushf(&a, "%s/build/dock-call", root);
	vpushm(&a, call, verb, NULL);
	vpushv(&a, argc, argv);
	status = vrun(&a, run_inherit);
	if (status == 3) {
		vpushf(&a, "%s/build/window-buttons", root);
		vpushm(&a, root, verb, NULL);
		vpushv(&a, argc, argv);
		status = vrun(&a, run_inherit) != 0;
	}
	if (argc == 0 && !strcmp(verb, "off") && buttons_service("stop"))
		status = 1;
	if (argc == 0 && !strcmp(verb, "status") && buttons_service("status"))
		status = 1;
	return status;
}

static const struct module *
find_module(const char *name)
{
	size_t i;

	for (i = 0; i < LEN(modules); i++)
		if (!strcmp(modules[i].name, name))
			return &modules[i];
	return NULL;
}

static const char *
label(const char *name)
{
	const struct module *m = find_module(name);

	return m                       ? m->label :
	       !strcmp(name, "dock")   ? "Dock" :
	       !strcmp(name, "finder") ? "Finder" :
	                                 name;
}

static char *
title(const char *name)
{
	const struct module *m = find_module(name);

	return copy_string(m ? m->title : label(name));
}

static void
mark_path(const char *name, char *out, size_t size)
{
	char dashed[128];
	size_t i;

	if (!strcmp(name, "icon-theme")) {
		snprintf(out, size, "%s/on/icon-theme", settings);
		return;
	}
	snprintf(dashed, sizeof(dashed), "%s", name);
	for (i = 0; dashed[i]; i++)
		if (dashed[i] == '/')
			dashed[i] = '-';
	snprintf(out, size, "%s/on/%s", dock_state, dashed);
}

static int
is_on(const char *name)
{
	char path[PATH_MAX];

	if (!strcmp(name, "panel"))
		return path_exists("%s/restore.pending", panel_state) ||
		       panel_alive("host") == 0 || panel_alive("menus") == 0 ||
		       panel_endpoint_alive();
	if (!strcmp(name, "window-buttons") && buttons_endpoint_alive())
		return 1;
	if (!strcmp(name, "menu-bar")) {
		const char *ms = ensure_menu_bar_state();

		return path_exists("%s/restore.pending", ms) ||
		       state_alive_in(ms, "host") == 0 ||
		       state_alive_in(ms, "menus") == 0;
	}
	if (!strcmp(name, "finder/preferences")) {
		char bdir[PATH_MAX];

		if (mak4_backups_dir(root, bdir, sizeof(bdir)) &&
		    path_exists("%s/finder-tweaks/previous", bdir))
			return 1;
		return path_exists("%s/backups/finder-tweaks/previous", root);
	}
	mark_path(name, path, sizeof(path));
	return file_exists(path);
}

static void
set_mark(const char *name, const char *state)
{
	const struct module *m = find_module(name);
	char path[PATH_MAX];

	if (m && (m->flags & MOD_CUSTOM_MARK))
		return;
	mark_path(name, path, sizeof(path));
	if (!strcmp(state, "on"))
		touch(path);
	else
		unlink(path);
}

static int
do_module(const char *name, const char *verb, int argc, char **argv)
{
	const char *arg = argc ? argv[0] : NULL;

	if (!strcmp(name, "panel"))
		return panel_cmd(1, (char *[]){ (char *)verb });
	if (!strcmp(name, "menu-bar"))
		return menu_bar_cmd(verb);
	if (!strcmp(name, "dock/background"))
		return dock_cmd("dock-background", NULL, verb, arg);
	if (!strcmp(name, "dock/finder-icon"))
		return dock_cmd("dock-tile", "finder", verb, arg);
	if (!strcmp(name, "dock/trash-icon"))
		return dock_cmd("dock-tile", "trash", verb, arg);
	if (!strcmp(name, "finder/preferences"))
		return finder_tweaks(verb);
	if (!strcmp(name, "finder/folder-previews")) {
		const char *cmd = verb_cmd(verb);

		return (!strcmp(cmd, "set") &&
		        dock_load("0", 1,
		                  (char *[]){ (char *)"finder-preview" })) ?
		               1 :
		               dock_run(3, (char *[]){ "finder-preview", "0",
		                                       (char *)cmd });
	}
	if (!strcmp(name, "window-buttons"))
		return window_buttons(verb, argc, argv);
	if (!strcmp(name, "icon-theme")) {
		const char *mapped = !strcmp(verb, "on")  ? "apply" :
		                     !strcmp(verb, "off") ? "restore" :
		                                            verb;
		int rc;

		rc = theme_run(root, mapped, argc, argv);
		if (rc || !strcmp(mapped, "status"))
			return rc;
		if (!argc)
			set_mark("icon-theme",
			         !strcmp(mapped, "restore") ? "off" : "on");
		return restart_dock_finder();
	}
	return 0;
}

static int
restart_applications(unsigned mask, int wait)
{
	const char *apps[] = { "Dock", "Finder" };
	pid_t old[LEN(apps)] = { 0 };
	size_t i;
	int n, alive = 0;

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
	const char *reapply[] = { "dock/background", "dock/finder-icon",
	                          "dock/trash-icon",
	                          "finder/folder-previews" };
	size_t i;
	int result = 0;

	if (request_restart("Dock")) {
		request_restart("Finder");
		return 0;
	}
	if (restart_applications(RESTART_DOCK | RESTART_FINDER, 1))
		return 1;
	if (mak4_env_on("MAK4_RUN"))
		return 0;
	if (panel_alive("host") == 0 &&
	    (dock_panel("1", "fade-on") || dock_panel("0", "frames-retire")))
		result = 1;
	for (i = 0; i < LEN(reapply); i++)
		if (is_on(reapply[i]) && do_module(reapply[i], "on", 0, NULL))
			result = 1;
	return result;
}

static int
has_theme_backup_dir(const char *base, const char *theme_name)
{
	char cand[PATH_MAX];
	DIR *bd;
	struct dirent *de;
	int found = 0;

	if (!base || !*base)
		return 0;
	snprintf(cand, sizeof(cand), "%s/%s-theme", base, theme_name);
	if (dir_nonempty(cand))
		return 1;
	bd = opendir(base);
	while (bd && !found && (de = readdir(bd))) {
		size_t n = strlen(de->d_name);

		if (n > 6 && !strcmp(de->d_name + n - 6, "-theme")) {
			snprintf(cand, sizeof(cand), "%s/%s", base,
			         de->d_name);
			found = dir_nonempty(cand);
		}
	}
	if (bd)
		closedir(bd);
	return found;
}

static void
marks_ready(void)
{
	char ondir[PATH_MAX], setdir[PATH_MAX], applied[PATH_MAX];
	char theme_name[256], bdir[PATH_MAX], legacy[PATH_MAX];
	size_t i;
	int found = 0;

	snprintf(ondir, sizeof(ondir), "%s/on", dock_state);
	snprintf(setdir, sizeof(setdir), "%s/on", settings);
	if (!dir_exists(ondir)) {
		snprintf(applied, sizeof(applied), "%s/applied", dock_state);
		mkdir_p(ondir);
		if (file_exists(applied)) {
			for (i = 0; i < LEN(modules); i++)
				if (!(modules[i].flags & MOD_CUSTOM_MARK) &&
				    strcmp(modules[i].name, "icon-theme") &&
				    !do_module(modules[i].name, "status", 0,
				               NULL))
					set_mark(modules[i].name, "on");
			unlink(applied);
		}
	}
	if (dir_exists(setdir))
		return;
	mkdir_p(setdir);
	if (!mak4_kde_resolve_setting("MAK4_ICON_THEME", "kdeglobals][Icons",
	                              "Theme", "", theme_name,
	                              sizeof(theme_name)) ||
	    !*theme_name)
		mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme",
		                         "name", "oxygen", theme_name,
		                         sizeof(theme_name));
	if (mak4_backups_dir(root, bdir, sizeof(bdir)))
		found = has_theme_backup_dir(bdir, theme_name);
	else
		bdir[0] = '\0';
	if (!found &&
	    snprintf(legacy, sizeof(legacy), "%s/backups", root) <
	            (int)sizeof(legacy) &&
	    strcmp(legacy, bdir))
		found = has_theme_backup_dir(legacy, theme_name);
	if (found)
		set_mark("icon-theme", "on");
}

static void
emit_inactive(const struct module *m, const char *what, const char *suffix)
{
	if (m && (m->flags & MOD_HALT_PANEL) && is_on("panel"))
		printf("HALT: %s disabled by panel%s.\n", what, suffix);
	else if (m && (m->flags & MOD_SERVICE))
		printf("HALT: %s is already off%s.\n", what, suffix);
	else
		printf("NATV: %s is already native%s.\n", what, suffix);
}

static int
module_run(const char *name, const char *verb, int argc, char **argv)
{
	const struct module *m = find_module(name);
	unsigned flags = m ? m->flags : 0;
	char *what = title(name);
	int rc = 0;

	marks_ready();
	if (!strcmp(verb, "on")) {
		if (argc == 0 && (flags & MOD_PERSIST) && is_on(name)) {
			printf("PASS: %s is already on (unchanged).\n", what);
		} else if (!(rc = do_module(name, "on", argc, argv))) {
			if (argc == 0 || starts_with(name, "dock/"))
				set_mark(name, "on");
			printf("PASS: %s on.\n", what);
		}
	} else if (!strcmp(verb, "off")) {
		int recover =
			argc == 0 && !is_on(name) &&
			((!strcmp(name, "menu-bar") && !is_on("panel") &&
			  !mak4_native_menubar_present(0)) ||
			 (!strcmp(name, "window-buttons") &&
			  (state_alive_in(dock_state, "window-buttons") == 0 ||
			   buttons_endpoint_alive())));

		if (argc == 0 && !strcmp(name, "window-buttons"))
			cleanup_legacy_buttons_agent();
		if (argc == 0 && !is_on(name) && !recover) {
			emit_inactive(m, what, " (unchanged)");
		} else if (!(rc = do_module(name, "off", argc, argv)) &&
		           argc == 0) {
			set_mark(name, "off");
			printf("%s: %s off.\n",
			       ((flags & MOD_SERVICE) ||
			        ((flags & MOD_HALT_PANEL) && is_on("panel"))) ?
			               "HALT" :
			               "NATV",
			       what);
		}
	} else if (!strcmp(verb, "status")) {
		if (argc == 0 && !is_on(name)) {
			if (!strcmp(name, "menu-bar") && !is_on("panel"))
				rc = menu_bar_cmd("status");
			else
				emit_inactive(m, what, " (unchanged)");
		} else if (!(rc = do_module(name, "status", argc, argv))) {
			printf("PASS: %s on.\n", what);
		}
	} else {
		rc = do_module(name, verb, argc, argv);
	}
	free(what);
	return rc;
}

static int
group_run(const char *group, const char *verb)
{
	size_t i, n = strlen(group);
	int rc = 0;

	for (i = 0; i < LEN(modules); i++)
		if (starts_with(modules[i].name, group) &&
		    modules[i].name[n] == '/' &&
		    module_run(modules[i].name, verb, 0, NULL))
			rc = 1;
	return rc;
}

static int
included(const char *name, const char *only)
{
	return !only || !*only || !strcmp(name, only) ||
	       (starts_with(name, only) && name[strlen(only)] == '/');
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

/* Writes output, time and status; the caller only waits. */
static pid_t
job_start(const char *name, const char *verb)
{
	pid_t pid = fork_checked(), inner;
	uint64_t start;
	char *file, base[PATH_MAX], timing[PATH_MAX], rcfile[PATH_MAX];
	char peak[PATH_MAX], body[128], rcbody[32];
	struct rusage usage = { 0 };
	FILE *peakfile;
	int rc;

	if (pid != 0)
		return pid;
	start = now_ms();
	file = job_file(name);
	snprintf(base, sizeof(base), "%s/%s", run_tmp, file);
	free(file);
	snprintf(timing, sizeof(timing), "%s.time", base);
	snprintf(rcfile, sizeof(rcfile), "%s.rc", base);
	snprintf(peak, sizeof(peak), "%s.peak", base);
	if ((inner = fork_checked()) == 0) {
		int fd = open(base, O_WRONLY | O_CREAT | O_TRUNC, 0666);
		struct vec a = { 0 };
		char *slash = strchr(name, '/');

		if (fd >= 0) {
			dup2(fd, 1);
			dup2(fd, 2);
			close(fd);
		}
		setenv("MAK4_RUN", "1", 1);
		setenv("MAK4_PEAK", peak, 1);
		setenv("MAK4_PARTS", run_tmp, 1);
		vpush(&a, self);
		if (!strcmp(name, "panel")) {
			vpush(&a, "-p");
		} else if (!strcmp(name, "menu-bar")) {
			vpush(&a, "-m");
		} else if (!strcmp(name, "window-buttons")) {
			vpush(&a, "-b");
		} else if (!strcmp(name, "icon-theme")) {
			vpushm(&a, "-t", "--icons", NULL);
		} else if (slash && !strncmp(name, "dock/", 5)) {
			vpushm(&a, "-d", slash + 1, NULL);
		} else if (slash && !strncmp(name, "finder/", 7)) {
			vpushm(&a, "-f", slash + 1, NULL);
		} else if (slash) {
			vpush_owned(&a, strndup(name, slash - name));
			vpush(&a, slash + 1);
		} else {
			vpush(&a, name);
		}
		vpush(&a, !strcmp(verb, "on")     ? "1" :
		          !strcmp(verb, "off")    ? "0" :
		          !strcmp(verb, "status") ? "-s" :
		                                    verb);
		execv(a.v[0], vargv(&a));
		_exit(127);
	}
	rc = wait_usage(inner, &usage);
	if ((peakfile = fopen(peak, "a"))) {
		fprintf(peakfile, "%ld\n", usage.ru_maxrss);
		fclose(peakfile);
	}
	snprintf(body, sizeof(body), "%llu %llu\n", (unsigned long long)start,
	         (unsigned long long)now_ms());
	snprintf(rcbody, sizeof(rcbody), "%d\n", rc);
	write_text(timing, body);
	write_text(rcfile, rcbody);
	_exit(rc ? 1 : 0);
}

static void
restart_failure(const char *module, const char *message)
{
	char *name = job_file(module), path[PATH_MAX];
	FILE *file;

	snprintf(path, sizeof(path), "%s/%s.rc", run_tmp, name);
	if (write_text(path, "1\n") < 0)
		die("write %s:", path);
	snprintf(path, sizeof(path), "%s/%s", run_tmp, name);
	if (!(file = fopen(path, "a")) ||
	    fprintf(file, "ERROR: %s\n", message) < 0 || fclose(file) != 0)
		die("write %s:", path);
	free(name);
}

static void
spec_only(struct vec *a, const char *module)
{
	if (starts_with(module, "dock/")) {
		vpushm(a, "app", "Dock", NULL);
	} else if (starts_with(module, "finder/")) {
		vpushm(a, "app", "Finder", NULL);
	} else if (!strcmp(module, "window-buttons")) {
		vpush(a, "pidfile");
		vpushf(a, "%s/window-buttons.pid", dock_state);
		vpushm(a, "window-buttons", "output", NULL);
	}
}

static void
print_relaunches(const char *path)
{
	char *text = read_text(path), *line, *save = NULL;

	for (line = text ? strtok_r(text, "\n", &save) : NULL; line;
	     line = strtok_r(NULL, "\n", &save)) {
		char *name = line + 9, *colon, *desc, *org, *close;

		if (strncmp(line, "relaunch ", 9) ||
		    !(colon = strstr(name, ": ")))
			continue;
		*colon = '\0';
		desc = colon + 2;
		while ((org = strstr(desc, " (org.mak4")) &&
		       (close = strchr(org + 1, ')')))
			memmove(org, close + 1, strlen(close + 1) + 1);
		printf("Relaunched %s (%s).\n", name, desc);
	}
	free(text);
}

static void
push_bar_report_rows(struct vec *a, const char *prefix, const char *dir,
                     const char *window_label, int with_dock)
{
	vpushm(a, prefix, "--", "Global Menu", NULL);
	vpushf(a, "%s-global-menu", prefix);
	vpush(a, "pidfile");
	vpushf(a, "%s/menus.pid", dir);
	vpushm(a, "menubar-bar", "output", "--", "System Tray", NULL);
	vpushf(a, "%s-system-tray", prefix);
	vpush(a, "pidlist");
	vpushf(a, "%s/status.pids", dir);
	vpushm(a, "--", window_label, NULL);
	vpushf(a, "%s-window", prefix);
	vpush(a, "pidfile");
	vpushf(a, "%s/host.pid", dir);
	vpush(a, "panel-items");
	if (with_dock)
		vpushm(a, "app", "Dock", NULL);
	vpushm(a, "--", "WindowServer", NULL);
	vpushf(a, "%s-windowserver", prefix);
	vpushm(a, "app", "WindowServer", NULL);
}

static void
report_rows(int *failed, const char *only)
{
	static const char *groups[] = { "panel",          "menu-bar",
	                                "dock",           "finder",
	                                "window-buttons", "icon-theme" };
	size_t g, i;

	for (g = 0; g < LEN(groups); g++) {
		const char *name = groups[g];
		struct vec a = { 0 };

		vpushf(&a, "%s/build/mak4-report", root);
		vpushm(&a, "row", run_tmp, label(name), NULL);
		if (!strcmp(name, "panel")) {
			push_bar_report_rows(&a, "panel", panel_state,
			                     "Panel window", 1);
		} else if (!strcmp(name, "menu-bar") &&
		           (is_on("menu-bar") ||
		            path_exists("%s/menu-bar-window.time", run_tmp) ||
		            path_exists("%s/menu-bar-windowserver.time",
		                        run_tmp))) {
			push_bar_report_rows(&a, "menu-bar",
			                     ensure_menu_bar_state(),
			                     "Bar window", 0);
		} else if (!strcmp(name, "dock") || !strcmp(name, "finder")) {
			vpush(&a, "-");
			for (i = 0; i < LEN(modules); i++)
				if (starts_with(modules[i].name, name) &&
				    modules[i].name[strlen(name)] == '/') {
					char *dashed =
						job_file(modules[i].name);

					vpushm(&a, "--",
					       label(modules[i].name), dashed,
					       NULL);
					spec_only(&a, modules[i].name);
					free(dashed);
				}
		} else {
			vpush(&a, name);
			spec_only(&a, name);
		}
		if (vrun(&a, run_inherit) && included(name, only))
			(*failed)++;
	}
}

static int
report_exec(const char *sub, ...)
{
	struct vec a = { 0 };
	va_list ap;
	const char *s;

	vpushf(&a, "%s/build/mak4-report", root);
	vpushm(&a, sub, run_tmp, NULL);
	va_start(ap, sub);
	while ((s = va_arg(ap, const char *)))
		vpush(&a, s);
	va_end(ap);
	return vrun(&a, run_inherit);
}

static int
run_all(const char *verb, const char *only)
{
	struct jobs jobs = { 0 }, early = { 0 };
	int panel_early = 0, dock_late = 0;
	int is_on_v = !strcmp(verb, "on"), is_off_v = !strcmp(verb, "off");
	int is_status_v = !strcmp(verb, "status"), all = !only || !*only;
	const char *tmp = getenv("TMPDIR");
	const char *report_dir = getenv("MAK4_REPORT_DIR");
	uint64_t run_start;
	int any = 0, failed = 0, rc = 1;
	struct vec a = { 0 };
	char finder_load[PATH_MAX], rb[PATH_MAX], start[32];
	size_t i;

	printf("%s mak4%s%s...\n",
	       is_on_v ? "Starting" : (is_off_v ? "Stopping" : "Checking"),
	       only && *only ? " " : "", only && *only ? only : "");
	fflush(stdout);
	run_start = phase_start = now_ms();
	password_ms = 0;
	marks_ready();
	for (i = 0; i < LEN(modules); i++)
		if (included(modules[i].name, only) && is_on(modules[i].name))
			any = 1;
	if (is_on_v || (is_off_v && any)) {
		begin("Requesting administrator rights");
		if (elevate_once() && !is_off_v) {
			fputc('\n', stdout);
			return 1;
		}
		end();
	}
	if (password_ms && mak4_env_on("MAK4_TIMING"))
		fprintf(stderr, "%6llu ms password\n",
		        (unsigned long long)password_ms);
	phase("administrator rights");
	run_tmp = pathf("%s/mak4-all.XXXXXXXX", tmp && *tmp ? tmp : "/tmp");
	if (!mkdtemp(run_tmp)) {
		free(run_tmp);
		run_tmp = NULL;
		return 1;
	}
	if (is_off_v && included("panel", only) && is_on("panel")) {
		wait_status(job_start("panel", "off"));
		panel_early = 1;
		phase("panel off");
	}
	if (all && !is_status_v) {
		runtime_vec(&a, "tidy", 0, NULL);
		vrun(&a, run_inherit);
	}
	phase("tidy");
	if (all && !is_status_v)
		setenv("MAK4_RESTART_DIR", run_tmp, 1);
	if (is_on_v && all) {
		int force_finder, menu_bar_stopped = 0, load_rc;

		if (is_on("menu-bar")) {
			wait_status(job_start("menu-bar", "off"));
			menu_bar_stopped = 1;
			phase("menu-bar off");
		}
		jpush(&early, job_start("panel", "on"));
		panel_early = 1;
		jpush(&jobs, job_start("finder/preferences", "on"));
		jwait(&jobs, NULL);
		phase("Finder preferences");
		unsetenv("MAK4_RESTART_DIR");
		force_finder = restart_requested("Finder");
		dock_late = restart_requested("Dock");
		begin("Loading Finder runtime");
		snprintf(finder_load, sizeof(finder_load), "%s/finder-load",
		         run_tmp);
		vpushm(&a, "env",
		       force_finder ? "MAK4_RELAUNCH=force" :
		                      "MAK4_RELAUNCH=1",
		       NULL);
		runtime_vec(&a, "load", 1,
		            (char *[]){ (char *)"finder-preview" });
		load_rc = run_into(vargv(&a), finder_load);
		vfree(&a);
		if (!load_rc) {
			restart_complete("Finder");
			setenv("MAK4_NO_RELAUNCH", "1", 1);
		} else {
			char *error = read_text(finder_load);

			unsetenv("MAK4_NO_RELAUNCH");
			fputs("WARNING: Finder preload failed; retrying with "
			      "folder previews\n",
			      stderr);
			if (error)
				fputs(error, stderr);
			free(error);
		}
		phase("Finder runtime loaded");
		end();
		print_relaunches(finder_load);
		jwait(&early, &rc);
		phase("early panel");
		for (i = 0; i < LEN(modules); i++)
			if ((modules[i].flags & MOD_SKIP_ON) &&
			    (strcmp(modules[i].name, "menu-bar") ||
			     !menu_bar_stopped))
				jpush(&jobs,
				      job_start(modules[i].name, "off"));
	}
	for (i = 0; i < LEN(modules); i++) {
		const char *name = modules[i].name;

		if (!included(name, only) ||
		    (is_on_v && all && (modules[i].flags & MOD_SKIP_ON)) ||
		    (!strcmp(name, "panel") && panel_early) ||
		    (!strcmp(name, "icon-theme") && !is_status_v) ||
		    (!strcmp(name, "finder/folder-previews") && is_off_v))
			continue;
		if (!strcmp(name, "finder/preferences")) {
			if (is_on_v)
				continue;
			if (is_off_v) {
				pid_t pid = fork_checked();

				if (pid == 0) {
					wait_status(job_start(
						"finder/folder-previews",
						"off"));
					wait_status(job_start(name, "off"));
					_exit(0);
				}
				jpush(&jobs, pid);
			} else {
				jpush(&jobs, job_start(name, "status"));
			}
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
	if (is_off_v && !all && included("icon-theme", only)) {
		wait_status(job_start("icon-theme", "off"));
		phase("icon theme off");
	}
	if (all && is_off_v) {
		unsigned mask =
			(restart_requested("Dock") ? RESTART_DOCK : 0) |
			(restart_requested("Finder") ? RESTART_FINDER : 0);

		unsetenv("MAK4_RESTART_DIR");
		if (mask && restart_applications(mask, 0))
			restart_failure(mask & RESTART_DOCK ?
			                        "icon-theme" :
			                        "finder/preferences",
			                "restart after restoration failed");
		phase("Dock and Finder restarted");
	}
	if (only && *only) {
		for (i = 0; i < LEN(modules); i++)
			if (!included(modules[i].name, only))
				jpush(&jobs,
				      job_start(modules[i].name, "status"));
		jwait(&jobs, NULL);
	}
	report_rows(&failed, only);
	if (all && is_status_v &&
	    (restart_requested("Dock") || restart_requested("Finder"))) {
		fputs("ERROR: application restart pending; run mak4 1 or 0 "
		      "again\n",
		      stderr);
		failed++;
	}
	snprintf(rb, sizeof(rb), "%s/build/mak4-root", root);
	report_exec("row", "Admin helper", "-", "exe", rb, "mak4-root", NULL);
	snprintf(start, sizeof(start), "%llu",
	         (unsigned long long)(run_start + password_ms));
	report_exec("realtime", start, NULL);
	if (password_ms)
		printf("%-8s %-24s %5llu ms\n", "", "password",
		       (unsigned long long)password_ms);
	if (report_dir && *report_dir)
		copy_dir_files(run_tmp, report_dir);
	fputs(is_on_v ? "Started" : (is_off_v ? "Stopped" : "Checked"),
	      stdout);
	if (failed)
		printf("; %d failed.\n", failed);
	else
		fputs(".\n", stdout);
	rc = failed ? 1 : 0;
	free(jobs.v);
	free(early.v);
	remove_tree(run_tmp);
	free(run_tmp);
	run_tmp = NULL;
	return rc;
}

static const char *
parse_verb(const char *s)
{
	return !strcmp(s, "1")  ? "on" :
	       !strcmp(s, "0")  ? "off" :
	       !strcmp(s, "-s") ? "status" :
	                          NULL;
}

static const char *
verb_arg(const char *arg, const char *what, const char *hint)
{
	const char *v = (!arg || !*arg) ? "status" : parse_verb(arg);

	if (!v)
		die("%s takes 1, 0 or -s (see 'mak4 %s -h')", what, hint);
	return v;
}

static int
run_verb_module(const char *mod, const char *what, const char *hint, int argc,
                char **argv)
{
	return module_run(mod, verb_arg(argc ? argv[0] : NULL, what, hint),
	                  argc > 1 ? argc - 1 : 0, argc > 1 ? argv + 1 : NULL);
}

static void
init_paths(void)
{
	const char *env = getenv("MAK4_ROOT"), *tmp, *home, *cfg_dir;
	char sock[PATH_MAX], rbuf[PATH_MAX], *copy;
	int rc;

	if (mak4_env_on("MAK4_SELF")) {
		self = copy_string(getenv("MAK4_SELF"));
	} else {
		char buf[PATH_MAX], real[PATH_MAX];
		uint32_t size = sizeof(buf);

		if (_NSGetExecutablePath(buf, &size) != 0)
			die("cannot locate the mak4 executable");
		self = copy_string(realpath(buf, real) ? real : buf);
	}
	if (env && *env) {
		root = copy_string(env);
	} else if ((rc = mak4_bundle_extract(rbuf, sizeof(rbuf))) != 0) {
		if (rc < 0)
			die("failed to extract embedded runtime bundle");
		root = copy_string(rbuf);
	} else {
		char base[PATH_MAX], parent[PATH_MAX], real[PATH_MAX];

		copy = copy_string(self);
		root = copy_string(dirname(copy));
		free(copy);
		snprintf(base, sizeof(base), "%s", root);
		if (!strcmp(basename(base), "build")) {
			snprintf(parent, sizeof(parent), "%s/..", root);
			if (realpath(parent, real) &&
			    path_exists("%s/Makefile", real)) {
				free(root);
				root = copy_string(real);
			}
		}
	}
	setenv("MAK4_ROOT", root, 1);
	root_socket(sock, sizeof(sock));
	setenv("MAK4_ROOT_SOCKET", sock, 1);
	tmp = getenv("TMPDIR");
	dock_state = pathf("%s/mak4", tmp && *tmp ? tmp : "/tmp");
	panel_state = pathf("%s/panel", dock_state);
	menu_bar_state = pathf("%s/menu-bar-host", dock_state);
	home = getenv("HOME");
	cfg_dir = getenv("MAK4_CONFIG_DIR");
	settings = (cfg_dir && *cfg_dir) ?
	                   copy_string(cfg_dir) :
	                   pathf("%s/Library/Application Support/mak4",
	                         home ? home : "");
	panel_config = pathf("%s/panel.json", settings);
}

static int
run_bar_verb(const char *mod, const char *verb)
{
	return mak4_env_on("MAK4_RUN") ? module_run(mod, verb, 0, NULL) :
	                                 run_all(verb, mod);
}

static int
cmd_panel(int argc, char **argv)
{
	const char *arg = argc ? argv[0] : "-s", *v;
	int rc;

	if (is_panel_setting(arg))
		return panel_cmd(argc, argv);
	if (!(v = parse_verb(arg)))
		die("-p takes 1, 0, -s, size, opacity, blur, noise or "
		    "contrast (see 'mak4 -p -h')");
	if (argc > 1)
		die("-p takes no arguments after 1, 0 or -s "
		    "(see 'mak4 -p -h')");
	rc = run_bar_verb("panel", v);
	if (verbose && !strcmp(v, "status") && !mak4_env_on("MAK4_RUN") &&
	    panel_verify_retirement())
		rc = 1;
	return rc;
}

static int
cmd_group(const char *command, const char *flag, int argc, char **argv)
{
	const char *part = argc ? argv[0] : "", *v;
	char full[128];

	snprintf(full, sizeof(full), "%s/%s", command, part);
	if (find_module(full))
		return run_verb_module(full, full, flag, argc - 1, argv + 1);
	if (!argc || (v = parse_verb(argv[0]))) {
		if (argc > 1)
			die("mak4 %s %s takes no arguments (see 'mak4 %s -h')",
			    flag, argv[0], flag);
		return group_run(command, argc ? v : "status");
	}
	die("unknown %s part '%s' (see 'mak4 %s -h')", flag, part, flag);
}

static int
has_help_arg(int argc, char **argv)
{
	int i;

	for (i = 0; i < argc && strcmp(argv[i], "--"); i++)
		if (!strcmp(argv[i], "-h"))
			return 1;
	return 0;
}

static int
help_cmd(const char *target)
{
	if (!strcmp(target, "-h"))
		return usage(stdout), 0;
	if (!strcmp(target, "-t"))
		return mak4_theme_switch(root, self, settings, 1,
		                         (char *[]){ (char *)"-h" });
	if (cmd_usage(target, stdout))
		return 0;
	die("unknown option '%s' (see 'mak4 -h')", target);
}

static int
dispatch_cli(int argc, char **argv)
{
	const char *command, *v;
	char **rest;
	int nrest, help = 0, i;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) {
			i++;
			break;
		}
		if (!strcmp(argv[i], "-h"))
			help = 1;
		else
			break;
	}
	if (i >= argc)
		return usage(help ? stdout : stderr), !help;
	if (help) {
		if (argc - i == 2 && !strcmp(argv[i], "-t")) {
			if (!strcmp(argv[i + 1], "--icons"))
				return icons_usage(stdout), 0;
			if (!strcmp(argv[i + 1], "--folder"))
				return folder_icon(root, 1,
				                   (char *[]){ (char *)"-h" });
		}
		if (argc - i > 1)
			die("-h takes at most one option (see 'mak4 -h')");
		return help_cmd(argv[i]);
	}
	command = argv[i++];
	rest = argv + i;
	nrest = argc - i;
	if (!strcmp(command, "-t")) {
		if (nrest && !strcmp(rest[0], "--folder"))
			return folder_icon(root, nrest - 1, rest + 1);
		if (nrest && !strcmp(rest[0], "--icons")) {
			if (has_help_arg(nrest - 1, rest + 1))
				return icons_usage(stdout), 0;
			return run_verb_module("icon-theme", "-t --icons",
			                       "-t --icons", nrest - 1,
			                       rest + 1);
		}
		return mak4_theme_switch(root, self, settings, nrest, rest);
	}
	if (has_help_arg(nrest, rest))
		return help_cmd(command);
	if ((v = parse_verb(command))) {
		if (nrest)
			die("'mak4 %s' takes no arguments (did you mean 'mak4 "
			    "%s %s'?; see 'mak4 -h')",
			    command, rest[0], command);
		return run_all(v, NULL);
	}
	if (!strcmp(command, "-p"))
		return cmd_panel(nrest, rest);
	if (!strcmp(command, "-m")) {
		v = verb_arg(nrest ? rest[0] : NULL, "-m", "-m");
		if (nrest > 1)
			die("mak4 -m %s takes no arguments (see 'mak4 -m -h')",
			    rest[0]);
		return run_bar_verb("menu-bar", v);
	}
	if (!strcmp(command, "-d") || !strcmp(command, "-f"))
		return cmd_group(!strcmp(command, "-d") ? "dock" : "finder",
		                 command, nrest, rest);
	if (!strcmp(command, "-b"))
		return run_verb_module("window-buttons", "-b", "-b", nrest,
		                       rest);
	die("unknown option '%s' (see 'mak4 -h')", command);
}

int
main(int argc, char **argv)
{
	char **args;
	int nargs = 0, i, rc;

	argv0 = "mak4";
	setvbuf(stdout, NULL, _IOLBF, 0);
	init_paths();
	args = ecalloc((size_t)(argc > 0 ? argc : 1) + 1, sizeof(*args));
	if (argc > 0)
		args[nargs++] = argv[0];
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--")) {
			while (i < argc)
				args[nargs++] = argv[i++];
			break;
		}
		if (!strcmp(argv[i], "-v")) {
			verbose = 1;
			setenv("MAK4_VERBOSE", "1", 1);
			continue;
		}
		args[nargs++] = argv[i];
		if ((!strcmp(argv[i], "--accent") ||
		     !strcmp(argv[i], "--decoration") ||
		     !strcmp(argv[i], "--fit") || !strcmp(argv[i], "--for") ||
		     !strcmp(argv[i], "--pid")) &&
		    i + 1 < argc)
			args[nargs++] = argv[++i];
	}
	rc = dispatch_cli(nargs, args);
	free(args);
	return rc;
}
