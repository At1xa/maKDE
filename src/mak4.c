#define _DARWIN_C_SOURCE

#include <sys/stat.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/proc.h>
#include <sys/event.h>
#include <sys/select.h>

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
#include "process.h"
#include "digest.h"
#include "panel/exit-wait.h"
#include "panel/process.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define starts_with mak4_starts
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
	*overview_state, *panel_config, *settings, *run_tmp;
static int verbose;
static uint64_t phase_start, password_ms, step_at;
static volatile sig_atomic_t preview_signal;

static int is_on(const char *name);
static int do_module(const char *name, const char *verb, int argc,
                     char **argv);
static int panel_cmd(int argc, char **argv);
static int overview_cmd(int argc, char **argv);
static int menu_bar_cmd(const char *verb);
static int window_buttons(const char *verb, int argc, char **argv);
static int finder_relaunch(void);
static int restart_applications(unsigned mask, int wait);

static const struct module {
	const char *name, *label, *title;
	unsigned flags;
} modules[] = {
	{ "panel", "Panel", "Panel", MOD_SERVICE | MOD_CUSTOM_MARK },
	{ "overview", "Overview", "Overview", MOD_SERVICE | MOD_CUSTOM_MARK },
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

static const char *panel_targets[] = {
	"build/panel-session",
	"build/panel-items",
	"build/menubar-bar",
	"build/menubar-bar.dylib",
	"build/menubar-status",
	"build/menubar-status.dylib",
	"build/top-windows",
	"assets/panel/pieces.tsv",
	"assets/panel/solid/pieces.tsv",
	"assets/tasks/pieces.tsv",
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

static int
write_text(const char *path, const char *text)
{
	return mak4_write_text(path, text);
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

/* MAK4_TIMING=1: milliseconds since mak4 on/off started, at each phase. */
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

static void
silence_stdout(void)
{
	redirect(STDOUT_FILENO, -2);
}
static void
silence_stderr(void)
{
	redirect(STDERR_FILENO, -2);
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

static int
run_make(const char *extra, const char *const *targets, size_t n)
{
	struct vec a = { 0 };
	int rc;

	vpushm(&a, "make", "-s", "-C", root, NULL);
	if (extra)
		vpush(&a, extra);
	vpushv(&a, (int)n, (char **)targets);
	rc = wait_status(spawn_exec(vargv(&a), 2, -1));
	vfree(&a);
	return rc;
}

static int
build_targets(const char *const *targets, size_t n)
{
	if (!mak4_env_on("MAK4_BUILT") && run_make(NULL, targets, n))
		die("runtime build failed");
	return 0;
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
	vpush(a, "luajit");
	vpushf(a, "%s/src/runtime", root);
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
static int
dock_panel(const char *load, const char *cmd)
{
	char panel[PATH_MAX];

	snprintf(panel, sizeof(panel), "%s/assets/panel", root);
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
		} else {
			snprintf(def, sizeof(def), "%s/assets/%s", root,
			         !kind ? "panel" :
			         !strcmp(kind, "finder") ?
			                 "icons/apps/kde/256.png" :
			                 "icons/places");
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
	fputs("usage: mak4 [-v | --verbose] [-V | --version] [-h | --help] "
	      "<command> [<args>]\n"
	      "\n"
	      "Desktop lifecycle:\n"
	      "   on               Start panel, overview, Finder, and window "
	      "buttons\n"
	      "   off              Restore modified modules to native macOS\n"
	      "   status           Show module and native surface state\n"
	      "   build            Rebuild and update the registered "
	      "installation\n"
	      "\n"
	      "Modules (default verb is status):\n"
	      "   panel            KDE panel replacing Apple's menu bar and "
	      "Dock\n"
	      "   overview         Mission Control wallpaper fade runtime\n"
	      "   menu-bar         Standalone KDE top bar replacing Apple's "
	      "menu bar\n"
	      "   dock             Theme look for Apple's Dock (without "
	      "panel)\n"
	      "   finder           Finder preferences and live folder "
	      "previews\n"
	      "   window-buttons   KDE close, minimize and maximize buttons\n"
	      "   icon-theme       KDE application and folder icon cache "
	      "theme\n"
	      "\n"
	      "Single icons and help:\n"
	      "   app-icon         Set or restore one application's icon\n"
	      "   folder-icon      Set or restore folder, drive or type "
	      "icons\n"
	      "   help             Show help for mak4 or a command\n"
	      "\n"
	      "States: OK active, NATV native, HALT stopped/disabled by "
	      "panel, "
	      "FAIL error.\n"
	      "See 'mak4 <command> -h' or 'man mak4' for details.\n",
	      out);
}

static int
cmd_usage(const char *cmd, FILE *out)
{
	static const struct {
		const char *name, *text;
	} cmds[] = {
		{ "on",
		  "usage: mak4 [-v | --verbose] on\n\n"
		  "Starts KDE panel, overview, Finder, and window buttons.\n"
		  "Stops any standalone menu-bar or Dock overrides; leaves "
		  "icon-theme unchanged.\n" },
		{ "off",
		  "usage: mak4 [-v | --verbose] off\n\n"
		  "Stops active modules and restores modified native macOS "
		  "state.\n"
		  "Modules already off are skipped; icon-theme is restored "
		  "separately.\n" },
		{ "status",
		  "usage: mak4 [-v | --verbose] status\n\n"
		  "Reports OK, NATV, HALT or FAIL for each module and native "
		  "surface.\n" },
		{ "build", "usage: mak4 build\n\n"
		           "Rebuilds and updates the registered installation "
		           "from its source "
		           "checkout.\n"
		           "Re-enable active modules afterwards to load "
		           "updated runtimes.\n" },
		{ "panel",
		  "usage: mak4 panel [on | off | status | verify]\n"
		  "   or: mak4 panel size [POINTS]\n"
		  "   or: mak4 panel try [SECONDS]\n\n"
		  "Controls the KDE panel replacing Apple's menu bar and Dock "
		  "(default: status).\n"
		  "   on       Start panel, Global Menu, System Tray and "
		  "native "
		  "retirement\n"
		  "   off      Stop panel and restore native menu bar and "
		  "Dock\n"
		  "   status   Check live panel host, outputs, blur and "
		  "watcher\n"
		  "   verify   Run status checks plus native retirement "
		  "metrics\n"
		  "   size     Read or save body thickness in points "
		  "(20..256; "
		  "default 48)\n"
		  "   try      Run temporary foreground panel (1..3600 s; "
		  "default "
		  "20)\n" },
		{ "overview",
		  "usage: mak4 overview [on | off | status]\n\n"
		  "Controls the Mission Control wallpaper fade runtime in "
		  "WindowManager\n"
		  "(default: status). Requires administrator access for on "
		  "and "
		  "off.\n" },
		{ "menu-bar",
		  "usage: mak4 menu-bar [on | off | status]\n\n"
		  "Controls the standalone 24 pt KDE top bar (default: "
		  "status),\n"
		  "replacing Apple's menu bar while keeping Apple's Dock.\n"
		  "Refuses on while panel runs.\n" },
		{ "dock",
		  "usage: mak4 dock [on | off | status | verify]\n"
		  "   or: mak4 dock <part> [on | off | status] [<arg>]\n"
		  "   or: mak4 dock (test-layout | frames-retire | "
		  "frames-restore)\n\n"
		  "Themes Apple's Dock when panel is off (default: status).\n"
		  "Parts:\n"
		  "   background [DIR]      Dock panel artwork (default: "
		  "assets/panel)\n"
		  "   finder-icon [IMAGE]   KDE logo on Finder's Dock tile\n"
		  "   trash-icon [DIR]      Empty and full Trash Dock "
		  "icons\n\n"
		  "Verification and frame control:\n"
		  "   verify                Verify all Dock parts\n"
		  "   test-layout           Verify live Dock resize hooks\n"
		  "   frames-retire         Retire native Dock frame "
		  "production\n"
		  "   frames-restore        Restore native Dock frame "
		  "production\n" },
		{ "finder",
		  "usage: mak4 finder [on | off | status]\n"
		  "   or: mak4 finder <part> [on | off | status]\n\n"
		  "Controls Finder customizations (default: status).\n"
		  "Parts:\n"
		  "   preferences       No animations, current-folder search, "
		  "no "
		  ".DS_Store\n"
		  "                     on network/USB volumes (relaunches "
		  "Finder)\n"
		  "   folder-previews   Draw live picture previews on folder "
		  "icons\n" },
		{ "window-buttons", "usage: mak4 window-buttons [on | off | "
		                    "status] [--pid PID | "
		                    "APP...]\n\n"
		                    "Themes close, minimize and maximize "
		                    "buttons (default: status).\n"
		                    "Without APP or --pid, targets all "
		                    "eligible apps and installs a "
		                    "watcher\n"
		                    "for future launches; otherwise targets "
		                    "named apps or PID.\n" },
		{ "icon-theme",
		  "usage: mak4 icon-theme [on | off | status | verify | list "
		  "| "
		  "update] [NAME...]\n\n"
		  "Themes application and folder icons in IconServices "
		  "(default: "
		  "status).\n"
		  "Optional NAME filters targets by substring (e.g. Finder).\n"
		  "   on       Apply theme icons, save backups, restart Dock "
		  "and "
		  "Finder\n"
		  "   off      Restore original icons, restart Dock and "
		  "Finder\n"
		  "   status   Compare live cache bytes against saved theme "
		  "backups\n"
		  "   verify   Run full byte-for-byte and rendered-size "
		  "audit\n"
		  "   list     List theme targets and current backup state\n"
		  "   update   Cover newly cached variants and reapply\n" },
		{ "help", "usage: mak4 help [<command>]\n\n"
		          "Shows the command overview or help for a specific "
		          "command.\n" },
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
	if (!path_exists("%s/.installed", root))
		build_targets((const char *[]){ "build/mak4-root" }, 1);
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
	static const char *const targets[] = {
		"build/overview-wallpaper.dylib",
		"build/mak4-inject",
		"build/mak4-windowserver",
		"build/menubar.dylib",
	};
	const char *cmd = verb_cmd(verb);
	char tmp[] = "/private/tmp/mak4-menubar.XXXXXX";
	char report[PATH_MAX], wsbin[PATH_MAX], dylib[PATH_MAX];
	char assets[PATH_MAX], logpath[PATH_MAX], *text, *p, *nl;
	int status;

	if (out)
		*out = NULL;
	build_targets(targets,
	              LEN(targets) - (starts_with(cmd, "overview-") ? 1 : 0));
	if (!mkdtemp(tmp))
		die("mkdtemp:");
	chmod(tmp, 0777);
	snprintf(report, sizeof(report), "%s/report", tmp);
	snprintf(wsbin, sizeof(wsbin), "%s/build/mak4-windowserver", root);
	snprintf(dylib, sizeof(dylib), "%s/build/menubar.dylib", root);
	snprintf(assets, sizeof(assets), "%s/assets/panel", root);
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

static pid_t
state_stop_start_in(const char *dir, const char *name)
{
	char path[PATH_MAX];
	pid_t pid = fork_checked();

	/* Only the host drains: it hands the bar and Dock back first. */
	if (pid == 0) {
		snprintf(path, sizeof(path), "%s/%s.pid", dir, name);
		_exit(mak4_panel_stop(path,
		                      !strcmp(name, "host") ? 30000 : 0) != 0);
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

	vpush(&a, "luajit");
	vpushf(&a, "%s/src/status-owners", root);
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
panel_size(int argc, char **argv, const char *cfg)
{
	struct vec a = { 0 };
	char dir[PATH_MAX];

	if (argc > 2)
		die("panel size [20..256] (see 'mak4 panel -h')");
	build_targets((const char *[]){ "build/panel-items" }, 1);
	if (argc == 1) {
		panel_items_vec(&a, cfg, NULL, "size", NULL, NULL);
		return vrun(&a, run_inherit);
	}
	snprintf(dir, sizeof(dir), "%s", panel_config);
	mkdir_p(dirname(dir));
	panel_items_vec(&a, cfg, NULL, "configure", panel_config, argv[1]);
	if (vrun(&a, run_inherit))
		die("panel size must be an integer from 20 to 256");
	if (panel_alive("host") == 0 || panel_alive("menus") == 0) {
		setenv("MAK4_MENU_CONFIG", panel_config, 1);
		panel_cmd(1, (char *[]){ (char *)"on" });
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

	return value &&
	       CFStringGetCString(value, text, sizeof(text),
	                          kCFStringEncodingUTF8) &&
	       !strcmp(text, name);
}

static int
scan_menubar_windows(int *ws_onscreen, int *agent_bars, int *menubar_outputs,
                     int *shown_status, int *cc_status, pid_t *agent_out,
                     pid_t *cc_out)
{
	CFArrayRef windows;
	CFIndex i, count;
	pid_t ws_pid = ws_onscreen ? mak4_process_named("WindowServer") : 0;
	pid_t agent_pid = mak4_user_process_named("MenuBarAgent");
	pid_t cc_pid = cc_out ? mak4_user_process_named("ControlCenter") : 0;
	int ws = 0, agent = 0, outputs = 0, shown = 0, kept = 0;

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

		if (layer == 24) {
			if (agent_pid > 0 && owner == (int)agent_pid)
				agent++;
			if (cg_window_named(window, kCGWindowName,
			                    "Menubar")) {
				outputs++;
				if (ws_onscreen && shown_now &&
				    (ws_pid > 0 ? owner == (int)ws_pid :
				                  (cg_window_named(
							   window,
							   kCGWindowOwnerName,
							   "Window Server") ||
				                   cg_window_named(
							   window,
							   kCGWindowOwnerName,
							   "WindowServer"))))
					ws++;
			}
		} else if (layer == 25) {
			shown += shown_now;
			if (cc_pid > 0 && owner == (int)cc_pid)
				kept++;
		}
	}
	CFRelease(windows);
	if (ws_onscreen)
		*ws_onscreen = ws;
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
		int ws = 0, agent = 0;
		pid_t agent_pid = 0;

		if (scan_menubar_windows(&ws, &agent, NULL, NULL, NULL,
		                         &agent_pid, NULL) &&
		    (want_present ? (ws > 0 && (agent_pid <= 0 || agent > 0)) :
		                    (ws == 0 && agent == 0)))
			return 1;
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
          const char *cfg)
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
		int failed = bar_status_run(dir, "restore", cfg) != 0;

		silence_stdout();
		failed |= windowserver("kawase-off") != 0;
		failed |= windowserver("outputs-restore") != 0;
		if (bar_menus_run(cfg, "off", NULL, NULL)) {
			fputs("ERROR: native app menu restoration failed\n",
			      stderr);
			failed = 1;
		}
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
	if (bar_on_in(dir, guard_module, host_mode, cfg)) {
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
	int outputs = 0, agentbars = 0, shown = 0, kept = 0, retired = -1;
	char pidbuf[32], status_bin[PATH_MAX], *out = NULL;
	const char *field;

	if (!scan_menubar_windows(NULL, &agentbars, &outputs, &shown, &kept,
	                          NULL, &controlcentre)) {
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
	printf("menubarOutputs=%d menuBarAgentWindows=%d "
	       "shownStatusWindows=%d controlCentreStatusWindows=%d "
	       "retiredClocks=%d\n",
	       outputs, agentbars, shown, kept, retired);
	if (!controlcentre || outputs || agentbars || shown || kept ||
	    retired != 1) {
		fputs("ERROR: native menu bar retirement verification "
		      "failed.\n",
		      stdout);
		return 1;
	}
	fputs("PASS: native menu outputs, MenuBarAgent bars, status windows "
	      "and clocks retired.\n",
	      stdout);
	return 0;
}

static int
panel_cmd(int argc, char **argv)
{
	char *cfg = config_path("panel.json", 1);
	const char *exclude = getenv("MAK4_PANEL_EXCLUDE");
	int rc = 0;

	if (!strcmp(argv[0], "size")) {
		rc = panel_size(argc, argv, cfg);
	} else if (!strcmp(argv[0], "on")) {
		rc = build_targets(panel_targets, LEN(panel_targets)) ||
		     (is_on("menu-bar") && menu_bar_off(0));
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
	} else if (!strcmp(argv[0], "verify")) {
		if (argc > 1)
			die("panel verify takes no arguments (see 'mak4 panel "
			    "-h')");
		rc = bar_status_live(panel_state, "panel");
		if (panel_verify_retirement())
			rc = 1;
	} else {
		die("panel takes on, off, status, verify, size or try "
		    "(see 'mak4 panel -h')");
	}
	free(cfg);
	return rc;
}

static int
overview_cmd(int argc, char **argv)
{
	const char *verb = argc ? argv[0] : "status";
	char marker[PATH_MAX], *out = NULL;
	int active, rc = 0;

	mkdir_p(overview_state);
	snprintf(marker, sizeof(marker), "%s/active", overview_state);
	if (!strcmp(verb, "on")) {
		if (!(rc = windowserver("overview-load")))
			touch(marker);
	} else if (!strcmp(verb, "off")) {
		if (!(rc = windowserver("overview-unload"))) {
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
		} else {
			fputs((out && (active ? strstr(out, "ERROR:") != NULL :
			                        *out != '\0')) ?
			              out :
			      active ?
			              "ERROR: Overview wallpaper runtime is "
			              "not loaded.\n" :
			              "ERROR: Overview status check failed.\n",
			      stderr);
			rc = 1;
		}
		free(out);
	} else {
		die("overview takes on, off or status (see 'mak4 overview "
		    "-h')");
	}
	return rc;
}

static void
preview_handler(int sig)
{
	preview_signal = sig;
}

/* Waits for the recorded host to exit, timeout seconds, or a handled signal.
 */
static void
preview_wait(long seconds)
{
	static const int sigs[] = { SIGINT, SIGTERM, SIGHUP };
	struct kevent ev[LEN(sigs) + 1], out;
	struct timespec ts, *tp = NULL;
	uint64_t deadline = 0, now, left;
	char path[PATH_MAX];
	FILE *f;
	long pid = 0;
	size_t i;
	int kq;

	if (panel_alive("host"))
		return;
	snprintf(path, sizeof(path), "%s/host.pid", panel_state);
	if (!(f = fopen(path, "r")) || fscanf(f, "%ld", &pid) != 1)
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
	if (kevent(kq, ev, LEN(ev), NULL, 0, NULL) == 0) {
		while (!preview_signal) {
			if (seconds > 0) {
				now = now_ms();
				if (now >= deadline)
					break;
				left = deadline - now;
				ts.tv_sec = (time_t)(left / 1000);
				ts.tv_nsec = (long)((left % 1000) * 1000000);
				tp = &ts;
			}
			if (kevent(kq, NULL, 0, &out, 1, tp) >= 0 ||
			    errno != EINTR)
				break;
		}
	}
	close(kq);
}

static int
panel_preview(const char *height, const char *duration)
{
	const char *tmp = getenv("TMPDIR");
	char dir[PATH_MAX], cfg[PATH_MAX], *pcfg;
	struct vec a = { 0 };
	struct sigaction sa = { 0 };
	long wait_sec = strtol(duration, NULL, 10);
	int rc, saved;

	build_targets((const char *[]){ "build/panel-items" }, 1);
	snprintf(dir, sizeof(dir), "%s/mak4-panel-preview.XXXXXXXX",
	         tmp && *tmp ? tmp : "/tmp");
	if (!mkdtemp(dir))
		die("mkdtemp:");
	setenv("MAK4_PANEL_PREVIEW_DIRECTORY", dir, 1);
	pcfg = config_path("panel.json", 1);
	snprintf(cfg, sizeof(cfg), "%s/panel.json", dir);
	panel_items_vec(&a, pcfg, NULL, "configure", cfg, height);
	rc = vrun(&a, run_inherit);
	free(pcfg);
	if (rc) {
		remove_tree(dir);
		die("preview height must be 20..256");
	}
	setenv("MAK4_MENU_CONFIG", cfg, 1);
	setenv("MAK4_PANEL_FOREGROUND", "1", 1);
	sa.sa_handler = preview_handler;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	rc = panel_cmd(1, (char *[]){ (char *)"on" });
	fputs("Current integrated panel preview; Ctrl-C restores native "
	      "owners.\n",
	      stdout);
	fflush(stdout);
	if (!rc && !preview_signal)
		preview_wait(wait_sec);
	if (panel_cmd(1, (char *[]){ (char *)"off" }))
		rc = 1;
	saved = preview_signal ? 128 + preview_signal : rc;
	remove_tree(dir);
	return saved;
}

static int
menu_bar_cmd(const char *verb)
{
	const char *ms = ensure_menu_bar_state();
	char *cfg;
	int rc = 0;

	if (strcmp(verb, "on") && strcmp(verb, "off") &&
	    strcmp(verb, "status"))
		die("menu-bar takes on, off or status "
		    "(see 'mak4 menu-bar -h')");
	if (build_targets(panel_targets, LEN(panel_targets) - 1))
		return 1;
	if (!strcmp(verb, "off"))
		return menu_bar_off(1);
	cfg = config_path("menubar.json", 0);
	if (!strcmp(verb, "on")) {
		if (is_on("panel")) {
			fputs("ERROR: panel is active; run mak4 panel off "
			      "before mak4 menu-bar on\n",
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
	char dir[PATH_MAX], previous[PATH_MAX];
	int i, ok = 1, rc = 0;

	snprintf(dir, sizeof(dir), "%s/backups/finder-tweaks", root);
	snprintf(previous, sizeof(previous), "%s/previous", dir);
	if (!strcmp(verb, "on")) {
		mkdir_p(dir);
		if (!file_exists(previous)) {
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
		char *text, *line, *save = NULL;

		if (!file_exists(previous))
			return fputs("PASS: Finder tweaks were not on.\n",
			             stdout),
			       0;
		if (!(text = read_text(previous)))
			die("read %s:", previous);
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
		unlink(previous);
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
		die("finder preferences takes on, off or status "
		    "(see 'mak4 finder -h')");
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

static char *
xml_text(const char *text)
{
	const char *p, *escape;
	char *out = emalloc(strlen(text) * 5 + 1), *q = out;

	for (p = text; *p; p++) {
		escape = *p == '&' ? "&amp;" :
		         *p == '<' ? "&lt;" :
		         *p == '>' ? "&gt;" :
		                     NULL;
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

/* Waits up to 5 s for the watcher's ready notification. */
static int
watcher_wait(const char *uid)
{
	const char *env = getenv("MAK4_BUTTONS_READY");
	char name[256];
	struct timeval tv = { 5, 0 };
	fd_set set;
	uint64_t state = 0;
	int fd, token, rc;

	if (env && *env)
		snprintf(name, sizeof(name), "%s", env);
	else
		snprintf(name, sizeof(name), "org.mak4.windowbuttons.%s.ready",
		         uid);
	if (notify_register_file_descriptor(name, &fd, 0, &token) !=
	    NOTIFY_STATUS_OK)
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
launchctl(const char *cmd, const char *arg1, const char *arg2)
{
	return run_null((char *[]){ (char *)"/bin/launchctl", (char *)cmd,
	                            (char *)arg1, (char *)arg2, NULL });
}

static int
buttons_service(const char *verb)
{
	static const char label[] = "org.mak4.windowbuttons";
	static const char *bins[] = { "window-buttons",
	                              "window-buttons.dylib" };
	const char *home = getenv("HOME");
	char plist[PATH_MAX], service[64], uid[32], p[PATH_MAX], md[2][33];
	char build_id[80], agents[PATH_MAX], logs[PATH_MAX], logfile[PATH_MAX];
	char domain[64], *previous, *xml_root, *xml_log, *xml;
	int i, rc = 0;

	snprintf(uid, sizeof(uid), "%d", (int)getuid());
	snprintf(plist, sizeof(plist), "%s/Library/LaunchAgents/%s.plist",
	         home, label);
	snprintf(service, sizeof(service), "gui/%s/%s", uid, label);
	if (!strcmp(verb, "start")) {
		for (i = 0; i < 2; i++) {
			strcpy(md[i], "0");
			snprintf(p, sizeof(p), "%s/build/%s", root, bins[i]);
			mak4_file_digest(p, MAK4_MD5, md[i]);
		}
		snprintf(build_id, sizeof(build_id), "%s-%s", md[0], md[1]);
		previous = launchctl("print", service, NULL) == 0 ?
		                   capture_trim((char *[]){
					   "/usr/bin/plutil", "-extract",
					   "EnvironmentVariables.MAK4_BUTTON_"
					   "BUILD",
					   "raw", plist, NULL }) :
		                   NULL;
		if (!previous || strcmp(previous, build_id)) {
			snprintf(agents, sizeof(agents),
			         "%s/Library/LaunchAgents", home);
			snprintf(logs, sizeof(logs), "%s/Library/Logs/mak4",
			         home);
			snprintf(logfile, sizeof(logfile),
			         "%s/windowbuttons.log", logs);
			snprintf(domain, sizeof(domain), "gui/%s", uid);
			xml_root = xml_text(root);
			xml_log = xml_text(logfile);
			xml = pathf(
				"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
				"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST "
				"1.0//EN\" \"http://www.apple.com/DTDs/"
				"PropertyList-1.0.dtd\">\n<plist "
				"version=\"1.0\">"
				"<dict><key>Label</key><string>%s</string>"
				"<key>EnvironmentVariables</key><dict>"
				"<key>MAK4_BUTTON_BUILD</key><string>%s</"
				"string>"
				"</dict><key>ProgramArguments</key><array>"
				"<string>%s/build/window-buttons</string>"
				"<string>%s</string><string>watch</string></"
				"array>"
				"<key>RunAtLoad</key><true/><key>KeepAlive</"
				"key>"
				"<true/><key>StandardOutPath</key><string>%s"
				"</string><key>StandardErrorPath</"
				"key><string>%s"
				"</string></dict></plist>\n",
				label, build_id, xml_root, xml_root, xml_log,
				xml_log);
			mkdir_p(agents);
			mkdir_p(logs);
			free(xml_root);
			free(xml_log);
			if (write_text(plist, xml) < 0)
				die("write %s:", plist);
			free(xml);
			launchctl("bootout", service, NULL);
			if (launchctl("bootstrap", domain, plist) ||
			    watcher_wait(uid))
				die("window button launch watcher failed");
			fputs("Window buttons will also apply to future GUI "
			      "app launches and at login.\n",
			      stdout);
		}
		free(previous);
	} else if (!strcmp(verb, "stop")) {
		launchctl("bootout", service, NULL);
		unlink(plist);
	} else if (!strcmp(verb, "status")) {
		if (launchctl("print", service, NULL) == 0) {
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
		die("window-buttons takes on, off or status "
		    "(see 'mak4 window-buttons -h')");
	build_targets((const char *[]){ "build/window-buttons",
	                                "build/window-buttons.dylib",
	                                "build/dock-call" },
	              3);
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
	if (argc == 0 && !strcmp(verb, "off"))
		buttons_service("stop");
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
		       panel_alive("host") == 0 || panel_alive("menus") == 0;
	if (!strcmp(name, "menu-bar")) {
		const char *ms = ensure_menu_bar_state();

		return path_exists("%s/restore.pending", ms) ||
		       state_alive_in(ms, "host") == 0 ||
		       state_alive_in(ms, "menus") == 0;
	}
	if (!strcmp(name, "overview"))
		return path_exists("%s/active", overview_state);
	if (!strcmp(name, "finder/preferences"))
		return path_exists("%s/backups/finder-tweaks/previous", root);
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
	if (!strcmp(name, "overview"))
		return overview_cmd(1, (char *[]){ (char *)verb });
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

		build_targets((const char *[]){ "build/appicon-core",
		                                "build/foldericon-core" },
		              2);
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

static void
marks_ready(void)
{
	char ondir[PATH_MAX], setdir[PATH_MAX], applied[PATH_MAX];
	char theme_name[256], cand[PATH_MAX], backups[PATH_MAX];
	DIR *bd;
	struct dirent *de;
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
	snprintf(cand, sizeof(cand), "%s/backups/%s-theme", root, theme_name);
	if (dir_nonempty(cand)) {
		found = 1;
	} else {
		snprintf(backups, sizeof(backups), "%s/backups", root);
		bd = opendir(backups);
		while (bd && !found && (de = readdir(bd))) {
			size_t n = strlen(de->d_name);

			if (n > 6 && !strcmp(de->d_name + n - 6, "-theme")) {
				snprintf(cand, sizeof(cand), "%s/%s", backups,
				         de->d_name);
				found = dir_nonempty(cand);
			}
		}
		if (bd)
			closedir(bd);
	}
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
		int recover = argc == 0 && !strcmp(name, "menu-bar") &&
		              !is_on(name) && !is_on("panel") &&
		              !mak4_native_menubar_present(0);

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
		if (slash) {
			vpush_owned(&a, strndup(name, slash - name));
			vpush(&a, slash + 1);
		} else {
			vpush(&a, name);
		}
		vpush(&a, verb);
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
		vpush(a, "cmd");
		vpushf(a, "%s/build/window-buttons %s watch", root, root);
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
report_rows(int *failed)
{
	static const char *groups[] = { "panel",     "overview",
	                                "menu-bar",  "dock",
	                                "finder",    "window-buttons",
	                                "icon-theme" };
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
		if (vrun(&a, run_inherit))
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
	int panel_early = 0, buttons_early = 0, icons_early = 0, dock_late = 0;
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
	if (all) {
		if (!mak4_env_on("MAK4_BUILT") && (is_on_v || any)) {
			begin("Building runtimes");
			if (run_make("all", panel_targets,
			             LEN(panel_targets))) {
				fputc('\n', stdout);
				goto out;
			}
			end();
		}
		setenv("MAK4_BUILT", "1", 1);
		if (!is_status_v) {
			runtime_vec(&a, "tidy", 0, NULL);
			vrun(&a, run_inherit);
		}
	}
	phase("build and tidy");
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
		jpush(&early, job_start("window-buttons", "on"));
		panel_early = buttons_early = 1;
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
		phase("early panel and window buttons");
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
		    (!strcmp(name, "window-buttons") && buttons_early) ||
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
	if (is_off_v && !all && included("icon-theme", only) && !icons_early) {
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
	report_rows(&failed);
	if (all && is_status_v &&
	    (restart_requested("Dock") || restart_requested("Finder"))) {
		fputs("ERROR: application restart pending; run mak4 on or off "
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
out:
	free(jobs.v);
	free(early.v);
	remove_tree(run_tmp);
	free(run_tmp);
	run_tmp = NULL;
	return rc;
}

static const char *
verb_arg(const char *arg, const char *what, const char *hint)
{
	if (!arg || !*arg)
		return "status";
	if (!strcmp(arg, "on") || !strcmp(arg, "off") ||
	    !strcmp(arg, "status"))
		return arg;
	die("%s takes on, off or status (see 'mak4 %s -h')", what, hint);
	return NULL;
}

static void
init_paths(void)
{
	const char *env = getenv("MAK4_ROOT"), *tmp, *home;
	char *copy;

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
	tmp = getenv("TMPDIR");
	dock_state = pathf("%s/mak4", tmp && *tmp ? tmp : "/tmp");
	panel_state = pathf("%s/panel", dock_state);
	menu_bar_state = pathf("%s/menu-bar-host", dock_state);
	overview_state = pathf("%s/overview", dock_state);
	home = getenv("HOME");
	settings =
		pathf("%s/Library/Application Support/mak4", home ? home : "");
	panel_config = pathf("%s/panel.json", settings);
	if (path_exists("%s/.installed", root))
		setenv("MAK4_BUILT", "1", 1);
}

static char *
read_first_line(const char *file)
{
	char path[PATH_MAX], *line;

	snprintf(path, sizeof(path), "%s/%s", root, file);
	if ((line = mak4_read_line(path, 1)))
		chomp(line);
	return line;
}

static int
cmd_version(void)
{
	char receipt[PATH_MAX], id[65];

	snprintf(receipt, sizeof(receipt), "%s/.build-receipt", root);
	if (mak4_file_digest(receipt, MAK4_SHA256, id) < 0)
		fputs("mak4 development checkout\n", stdout);
	else
		printf("mak4 %.12s\n", id);
	return 0;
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
	const char *arg = argc ? argv[0] : "status";

	if (!strcmp(arg, "size") || !strcmp(arg, "verify"))
		return panel_cmd(argc, argv);
	if (!strcmp(arg, "try")) {
		const char *seconds = argc >= 2 ? argv[1] : "20";
		char *end, *height, *cfg;
		long n = strtol(seconds, &end, 10);
		struct vec a = { 0 };
		int rc;

		if (argc > 2)
			die("panel try [SECONDS] (see 'mak4 panel -h')");
		if (!*seconds || *end || n < 1 || n > 3600 ||
		    strlen(seconds) > 4)
			die("panel try takes 1..3600 seconds "
			    "(see 'mak4 panel -h')");
		build_targets(panel_targets, LEN(panel_targets));
		cfg = config_path("panel.json", 1);
		panel_items_vec(&a, cfg, NULL, "size", NULL, NULL);
		height = capture_trim(vargv(&a));
		vfree(&a);
		free(cfg);
		rc = panel_preview(height ? height : "", seconds);
		free(height);
		return rc;
	}
	if (strcmp(arg, "on") && strcmp(arg, "off") && strcmp(arg, "status"))
		die("panel takes on, off, status, verify, size or try "
		    "(see 'mak4 panel -h')");
	if (argc > 1)
		die("panel takes no arguments after on, off or status "
		    "(see 'mak4 panel -h')");
	return run_bar_verb("panel", arg);
}

static int
cmd_group(const char *command, int argc, char **argv)
{
	const char *part = argc ? argv[0] : "";
	char full[128];

	snprintf(full, sizeof(full), "%s/%s", command, part);
	if (find_module(full)) {
		const char *v =
			verb_arg(argc >= 2 ? argv[1] : NULL, full, command);

		return module_run(full, v, argc > 2 ? argc - 2 : 0,
		                  argc > 2 ? argv + 2 : NULL);
	}
	if (!argc || !strcmp(argv[0], "on") || !strcmp(argv[0], "off") ||
	    !strcmp(argv[0], "status")) {
		const char *v =
			verb_arg(argc ? argv[0] : NULL, command, command);

		if (argc > 1)
			die("mak4 %s %s takes no arguments (see 'mak4 %s -h')",
			    command, argv[0], command);
		return group_run(command, v);
	}
	die("unknown %s part '%s' (see 'mak4 %s -h')", command, part, command);
	return 1;
}

static int
has_help_arg(int argc, char **argv)
{
	int i;

	for (i = 0; i < argc && strcmp(argv[i], "--"); i++)
		if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help"))
			return 1;
	return 0;
}

static int
help_cmd(const char *target)
{
	if (!strcmp(target, "app-icon"))
		return app_icon(root, 1, (char *[]){ (char *)"--help" });
	if (!strcmp(target, "folder-icon"))
		return folder_icon(root, 1, (char *[]){ (char *)"--help" });
	if (!strcmp(target, "-h") || !strcmp(target, "--help"))
		return cmd_usage("help", stdout), 0;
	if (cmd_usage(target, stdout))
		return 0;
	die("unknown command '%s' (see 'mak4 -h')", target);
	return 1;
}

int
main(int argc, char **argv)
{
	const char *command;
	char **rest;
	int nrest, help = 0, ver = 0, i;

	argv0 = "mak4";
	setvbuf(stdout, NULL, _IOLBF, 0);
	init_paths();
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) {
			i++;
			break;
		}
		if (!strcmp(argv[i], "-v") || !strcmp(argv[i], "--verbose"))
			verbose = 1;
		else if (!strcmp(argv[i], "-V") ||
		         !strcmp(argv[i], "--version"))
			ver = 1;
		else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help"))
			help = 1;
		else
			die("unknown option '%s' (see 'mak4 -h')", argv[i]);
	}
	if (help) {
		usage(stdout);
		return 0;
	}
	if (ver) {
		if (i < argc)
			die("version takes no arguments (see 'mak4 -h')");
		return cmd_version();
	}
	if (i >= argc) {
		usage(stderr);
		return 1;
	}
	command = argv[i++];
	rest = argv + i;
	nrest = argc - i;
	if (!strcmp(command, "help")) {
		if (!nrest) {
			usage(stdout);
			return 0;
		}
		if (nrest > 1)
			die("help takes at most one command (see 'mak4 -h')");
		return help_cmd(rest[0]);
	}
	if (!strcmp(command, "app-icon") || !strcmp(command, "folder-icon")) {
		int folder = command[0] == 'f';

		if (nrest && !has_help_arg(nrest, rest))
			build_targets(
				(const char *[]){
					folder ? "build/foldericon-core" :
						 "build/appicon-core" },
				1);
		return (folder ? folder_icon : app_icon)(root, nrest, rest);
	}
	if (has_help_arg(nrest, rest))
		return help_cmd(command);
	if (!strcmp(command, "build")) {
		char *sr, *pfx, prefix_arg[PATH_MAX];

		if (nrest)
			die("build takes no arguments (see 'mak4 build -h')");
		sr = read_first_line(".source-root");
		pfx = read_first_line(".installed");
		if (!path_exists("%s/Makefile", sr ? sr : root))
			die("build checkout is unavailable: %s",
			    sr ? sr : root);
		if (pfx)
			snprintf(prefix_arg, sizeof(prefix_arg), "PREFIX=%s",
			         pfx);
		execvp("make",
		       (char *[]){ "make", "-C", sr ? sr : root, "install",
		                   pfx ? prefix_arg : NULL, NULL });
		die("exec make:");
	}
	if (!strcmp(command, "on") || !strcmp(command, "off") ||
	    !strcmp(command, "status")) {
		if (nrest)
			die("'mak4 %s' takes no arguments (did you mean 'mak4 "
			    "%s %s'?; see 'mak4 -h')",
			    command, rest[0], command);
		return run_all(command, NULL);
	}
	if (!strcmp(command, "panel"))
		return cmd_panel(nrest, rest);
	if (!strcmp(command, "overview")) {
		if (nrest > 1)
			die("overview takes on, off or status "
			    "(see 'mak4 overview -h')");
		return module_run("overview",
		                  verb_arg(nrest ? rest[0] : NULL, "overview",
		                           "overview"),
		                  0, NULL);
	}
	if (!strcmp(command, "menu-bar")) {
		const char *v = verb_arg(nrest ? rest[0] : NULL, "menu-bar",
		                         "menu-bar");

		if (nrest > 1)
			die("mak4 menu-bar %s takes no arguments "
			    "(see 'mak4 menu-bar -h')",
			    v);
		return run_bar_verb("menu-bar", v);
	}
	if (!strcmp(command, "dock") || !strcmp(command, "finder")) {
		if (!strcmp(command, "dock") && nrest &&
		    !strcmp(rest[0], "verify")) {
			if (nrest > 1)
				die("mak4 dock verify takes no arguments "
				    "(see 'mak4 dock -h')");
			return group_run("dock", "status");
		}
		if (!strcmp(command, "dock") && nrest &&
		    (!strcmp(rest[0], "test-layout") ||
		     !strcmp(rest[0], "frames-retire") ||
		     !strcmp(rest[0], "frames-restore"))) {
			if (nrest > 1)
				die("mak4 dock %s takes no arguments "
				    "(see 'mak4 dock -h')",
				    rest[0]);
			if (build_targets(
				    (const char *[]){
					    "build/dock-background.dylib",
					    "build/dock-call",
					    "build/mak4-inject",
					    "assets/panel/pieces.tsv" },
				    4))
				return 1;
			return dock_panel(
				!strcmp(rest[0], "frames-retire") ? "1" : "0",
				rest[0]);
		}
		return cmd_group(command, nrest, rest);
	}
	if (!strcmp(command, "window-buttons"))
		return module_run("window-buttons",
		                  verb_arg(nrest ? rest[0] : NULL,
		                           "window-buttons", "window-buttons"),
		                  nrest > 1 ? nrest - 1 : 0,
		                  nrest > 1 ? rest + 1 : NULL);
	if (!strcmp(command, "icon-theme")) {
		const char *arg = nrest ? rest[0] : "status";

		if (!strcmp(arg, "list") || !strcmp(arg, "update") ||
		    !strcmp(arg, "verify")) {
			build_targets(
				(const char *[]){ "build/appicon-core",
				                  "build/foldericon-core" },
				2);
			return theme_run(root, arg, nrest - 1, rest + 1);
		}
		if (strcmp(arg, "on") && strcmp(arg, "off") &&
		    strcmp(arg, "status"))
			die("icon-theme takes on, off, status, verify, list "
			    "or update (see 'mak4 icon-theme -h')");
		return module_run("icon-theme", arg, nrest > 1 ? nrest - 1 : 0,
		                  nrest > 1 ? rest + 1 : NULL);
	}
	die("unknown command '%s' (see 'mak4 -h')", command);
	return 1;
}
