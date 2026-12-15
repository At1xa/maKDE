/* mkd: desktop lifecycle CLI, panel/menu-bar/Finder/Dock/buttons control. */
#define _DARWIN_C_SOURCE
#include <sys/proc.h>
#include <sys/stat.h>
#include <ApplicationServices/ApplicationServices.h>
#include <CommonCrypto/CommonDigest.h>
#include <ctype.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <notify.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "asset-path.h"
#include "bundle.h"
#include "config.h"
#include "diag.h"
#include "digest.h"
#include "dock/call.h"
#include "menubar/skylight-build.h"
#include "util.h"
#include "kde-core.h"
#include "mkd-style.h"
#include "panel/process.h"
#include "process.h"
#include "report.h"
#include "runtime-ctl.h"
#include "status-owners.h"
#include "theme-switch.h"
#include "theme.h"
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define S(a, b) (!strcmp((a), (b)))
#define F(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define PF(b, ...) (snprintf((b), sizeof(b), __VA_ARGS__), (b))
#define AV(...) ((char *[]){ __VA_ARGS__, NULL })
#define R0(...) rcm(AV(__VA_ARGS__), MKD_FD_NULL, MKD_FD_NULL)
#define DF(...) \
        rcm(AV("defaults", __VA_ARGS__), MKD_FD_INHERIT, MKD_FD_INHERIT)
#define VP(a, ...) mkd_vpushm((a), __VA_ARGS__, NULL)
#define VF(...) vpushf(&a, __VA_ARGS__)
#define ULL unsigned long long
#define E(...) fprintf(stderr, __VA_ARGS__)
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define IF(c, a, b) ((c) ? (void)(a) : (void)(b))
#define D(c, ...) W(c, die(__VA_ARGS__))
#define U(c, ...) W(c, usage_err(__VA_ARGS__))
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define LP(i, n, ...)                     \
        for ((i) = 0; (i) < (n); (i)++) { \
                __VA_ARGS__;              \
        }
#define ER "ERROR: "
#define PA "PASS: "
#define WSN "WindowServer"
#define OWT (O_WRONLY | O_CREAT | O_TRUNC)
#define H(s) " (see 'mkd" s "')"
#define MBH "HALT: Menu bar disabled by panel."
#define FF_PREVIEW 1
#define PN "panel"
#define WB "window-buttons"
#define MB "menu-bar"
#define IT "icon-theme"
#define FP "finder/preferences"
#define FV "finder/folder-previews"
#define FR "finder-preview"
#define DB "dock-background"
#define ST "status"
#define panel_alive(n) state_alive_in(panel_state, (n))
#define st0(d, n) stx((d), 0, (n), -1, 0, 0)
#define IN(n, o)                     \
        (!(o) || !*(o) || S(n, o) || \
         (mkd_starts(n, o) && (n)[strlen(o)] == '/'))
#define VC(v)                      \
        (S(v, "on")  ? "set" :     \
         S(v, "off") ? "restore" : \
         S(v, ST)    ? "verify" :  \
                       (v))
#define LIVE()                                         \
        (dock_state && !strstr(dock_state, "/tmp/") && \
         !strstr(dock_state, "/mkd-cli-") &&          \
         !strstr(dock_state, "/mkd-lifecycle-"))
#define wr(c, o) wrv(1, (const char *const[]){ (c) }, (o))
#define wrb(n, v) wrv((n), (v), 0)
#define RSK(s)                                                               \
        (W(!mkd_env_on("MKD_ROOT") && root, setenv("MKD_ROOT", root, 1)), \
         mkd_root_socket(s, PATH_MAX) < 0 ?                                 \
                 PF(s, "/var/run/makde/%d.sock", (int)getuid()) :             \
                 (s))
#define FL(l, t, v) \
        for (l = t ? strtok_r(t, "\n", &v) : 0; l; l = strtok_r(0, "\n", &v))
#define PVV(a, c, x, m, y)                                                 \
        (vpush(a, "env"), vpushf(a, "MKD_MENU_CONFIG=%s", c),              \
         W(x, vpush(a, x)), vpushf(a, "%s/build/%s", root, "panel-items"), \
         VP(a, m, root), W(y, vpush(a, y)))
struct mb_scan {
	int ws, ub, ag, out, sh, cc;
	pid_t ap, cp;
	uint32_t ids[64];
	size_t nids;
};
struct ev_drain {
	int conn;
	int (*nevt)(int, void *, size_t);
};
char *argv0;
static char *root, *self, *dock_state, *panel_state, *panel_config, *settings,
	*rtm;
static int verb;
static uint64_t p0, pm, sa;
static int is_on(const char *), dm(const char *, const char *, int, char **),
	window_buttons(const char *, int, char **), ra(unsigned, int),
	poll_native_menubar(int, int, int), ensure_default_theme(void),
	restart_dock_finder(void);
static void rfd(const char *, int, int, int[2]),
	set_mark(const char *, const char *);
static pid_t (*spawn_proc)(char *const *, int, int, const char *) = mkd_spawn;
static int (*menubar_poll_fn)(int, int, int) = poll_native_menubar;
static int
wait_status(pid_t pid)
{
	int rc = mkd_wait(pid, NULL);
	return rc < 0 ? 1 : rc;
}
/* fl: 1=skip_all 2=persist 4=svc 8=halt_by_panel 16=computed_mark */
static const struct module {
	const char *name, *lb, *tt, *c1;
	unsigned fl;
	int sp;
} modules[] = {
	{ PN, "Panel", "Panel", "-p", 20, 0 },
	{ MB, "Menu bar", "Menu bar", "-m", 9, 0 },
	{ "dock/background", "Background", "Dock background", "-d", 9, 1 },
	{ "dock/finder-icon", "Finder icon", "Dock Finder icon", "-d", 9, 1 },
	{ "dock/trash-icon", "Trash icon", "Dock trash icon", "-d", 9, 1 },
	{ FP, "Preferences", "Finder preferences", "-f", 18, 2 },
	{ FV, "Folder previews", "Finder folder previews", "-f", 0, 2 },
	{ WB, "Window buttons", "Window buttons", "-b", 0, 3 },
	{ IT, "Icon theme", "Icon theme", "-t", 2, 0 },
};
static const char u_top[] =
	"usage: mkd [-v] [-h [CMD...]] CMD [ARGS...]\n\n"
	"Desktop:\n"
	"   1                Start saved modules\n"
	"   0                Stop modules and restore native macOS\n"
	"   -s               Status of modules and native surfaces\n"
	"   -t               Theme: show, list, switch theme or icons\n\n"
	"Modules (1, 0 or -s; default -s; flags may be bundled or chained):\n"
	"   -p               Panel: KDE panel in place of menu bar and Dock\n"
	"   -m               Menu bar: theme Apple's menu bar\n"
	"   -d               Dock: theme Apple's Dock\n"
	"   -f               Finder: preferences and folder previews\n"
	"   -b               Buttons: KDE window buttons\n\n"
	"Options:\n"
	"   -v               Verbose output, timings and full failure logs\n"
	"   -h [CMD...]      Help for mkd or CMD (or bundle, e.g. -ph, "
	"-pmdh)\n\n"
	"States: OK active, NATV native, HALT stopped by panel, FAIL error.\n"
	"See 'mkd -<opt>h' or 'man mkd'.\n";
static const char u_ic[] =
	"usage: mkd [-v] -t -i [1 | 0 | -s] [NAME...]\n"
	"   or: mkd [-v] -ti [1 | 0 | -s] [NAME...]\n\n"
	"Themes app and folder icons from the active KDE theme (default -s).\n"
	"Persists independently of mkd 1 and 0.\n"
	"NAME limits targets to paths containing NAME.\n\n"
	"   1                Apply themed icons, restart Dock and Finder\n"
	"   0                Clear themed icons (macOS restores stock), "
	"restart Dock and Finder\n"
	"   -s               Check whether live icons match the theme\n";
static const char osa_s[] =
	"on run a\nset c to \"\"\nrepeat with w in a\nset c to c & quoted "
	"form of w & \" \"\nend repeat\ndo shell script c with prompt \"mkd "
	"needs your administrator password to change Apple’s menu bar and "
	"Dock.\" with administrator privileges\nend run";
static const char *const u_cmd[10][2] = {
	{ "", u_top },
	{ "1",
	  "[-v] 1\n\n"
	  "Starts the saved module selection in ~/.config/makde/config.json.\n"
	  "Default selection: panel, finder and window-buttons.\n"
	  "Toggling individual modules updates the saved selection; icons "
	  "(-ti) persist separately.\n" },
	{ "0", "[-v] 0\n\n"
	       "Stops active modules and restores native macOS.\n"
	       "Keeps the saved module selection; icons (-ti) are stopped "
	       "separately.\n" },
	{ "-s", "[-v] -s\n\n"
	        "Reports module and native surface status.\n"
	        "States: OK active, NATV native, HALT stopped by panel, FAIL "
	        "error.\n"
	        "With -v, prints host info, admitted UUIDs, install drift and "
	        "saved modules.\n" },
	{ "-p", "[-v] -p [1 | 0 | -s]\n"
	        "   or: mkd [-v] -p [-n] KEY [VALUE] [KEY [VALUE] ...]\n\n"
	        "Runs the KDE panel in place of Apple's menu bar and Dock "
	        "(default -s).\n"
	        "Omitting VALUE prints the current setting; changes reload a "
	        "running panel unless -n.\n"
	        "With -v -s (-pvs), also prints retirement counters and "
	        "active panel settings.\n\n"
	        "Settings:\n"
	        "   size             20..256 points (default 48)\n"
	        "   opacity          adaptive | translucent | opaque (default "
	        "adaptive)\n"
	        "   blur             0..15; 0 disables (default 15)\n"
	        "   noise            0..14 (default 5)\n"
	        "   contrast         1 | 0 | reset | CONTRAST INTENSITY "
	        "SATURATION (0..10)\n"
	        "   floating         1 | 0 (default 1)\n"
	        "   location         top | bottom (default top)\n" },
	{ "-m",
	  "[-v] -m [1 | 0 | -s]\n\n"
	  "Applies the active theme to Apple's menu bar (default -s).\n"
	  "Mutually exclusive with -p (run 'mkd -p 0' before 'mkd -m 1').\n" },
	{ "-d",
	  "[-v] -d [PART] [1 | 0 | -s] [PATH]\n\n"
	  "Applies the active theme to Apple's Dock (default -s).\n"
	  "Mutually exclusive with -p (run 'mkd -p 0' before 'mkd -d 1').\n\n"
	  "Parts:\n"
	  "   background       Dock background from DIR (default active panel "
	  "assets)\n"
	  "   finder-icon      KDE logo on Finder's Dock tile from IMAGE\n"
	  "   trash-icon       Empty and full Trash icons from DIR\n" },
	{ "-f", "[-v] -f [PART] [1 | 0 | -s]\n\n"
	        "Applies Dolphin-style Finder changes (default -s).\n\n"
	        "Parts:\n"
	        "   preferences      No animations, search current folder, no "
	        ".DS_Store on network/USB\n"
	        "   folder-previews  Live picture previews on plain folder "
	        "icons\n" },
	{ "-b",
	  "[-v] -b [1 | 0 | -s] [-p PID | APP...]\n\n"
	  "Replaces traffic-light buttons with KDE window buttons until "
	  "logout (default -s).\n"
	  "Targeted -p PID or APP calls do not change the saved module "
	  "selection.\n\n"
	  "Targets:\n"
	  "   -p PID           Apply only to process PID\n"
	  "   APP...           Apply only to running apps matching APP\n" },
	{ "-v", "-v CMD [ARGS...]\n\n"
	        "Verbose: prints phase timings, full failure logs and extra "
	        "status diagnostics.\n" },
};
static void __attribute__((noreturn, format(printf, 1, 2)))
usage_err(const char *fmt, ...)
{
	va_list ap;

	fprintf(stderr, "%s: ", argv0 ? argv0 : "mkd");
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(2);
}
static const char *
parse_verb(const char *s)
{
	int v;
	return mkd_parse_toggle(s, &v) ? (v ? "on" : "off") :
	       s && S(s, "-s")          ? ST :
	                                  0;
}
static int
hw(const char *ls, const char *s)
{
	char b[48];
	return s && *s && !strchr(s, ' ') && strlen(s) < 40 &&
	       (F(b, " %s ", s), strstr(ls, b) != 0);
}
static pid_t
fork_checked(void)
{
	pid_t p;
	fflush(0);
	D((p = fork()) < 0, "fork:");
	return p;
}
static void
silence_fd(int t)
{
	int fd = open("/dev/null", O_WRONLY);
	W(fd < 0 || dup2(fd, t) < 0, _exit(127));
	W(fd != t, close(fd));
}
static int
rcm(char *const av[], int of, int ef)
{
	pid_t p = spawn_proc(av, of, ef, 0);
	return p < 0 ? 127 : wait_status(p);
}
static int
vr(struct vec *v, int of, int ef)
{
	int r = rcm(vargv(v), of, ef);
	vfree(v);
	return r;
}
static int
dock_load(const char *m, int ac, char **av)
{
	return !mkd_rt_load(root, dock_state, ac, av, m, 0, 0);
}
static int
dc(const char *sub, const char *k, const char *vb, const char *arg)
{
	static const char *ak[3] = { "dock", "icons/places/start-here-kde",
	                             "icons/places" };
	static const char *fb[3] = { PN, "icons/places/start-here-kde/256.png",
	                             "icons/places" };
	const char *c = VC(vb), *u = arg && *arg ? arg : "";
	char d[PATH_MAX], ic[PATH_MAX],
		*av[4] = { (char *)k, (char *)c, 0, 0 };
	int ld = hw(" set toggle fade-on ", c), i, ok;
	if ((!k || S(c, "set")) && !*u) {
		i = !k ? 0 : S(k, "finder") ? 1 : 2, u = d;
		ok = mkd_asset_dir(root, ak[i], ic, PATH_MAX);
		if (!i && (!ok || !mkd_dir_exists(ic)))
			ok = mkd_asset_dir(root, PN, ic, PATH_MAX);
		IF(ok, F(d, i == 1 ? "%s/256.png" : "%s", ic),
		   F(d, "%s/build/assets/%s", root, fb[i]));
	}
	av[2] = (char *)u;
	return mkd_rt_run(root, dock_state, sub, ld, (k ? 3 : 2),
	                   (k ? av : av + 1));
}
int
elevate_once(void)
{
	char sk[PATH_MAX], bn[PATH_MAX], u[32];
	uint64_t t0;
	int r;
	I(!geteuid() || mkd_env_on("MKD_ADMIN_REFUSED"), return !!geteuid());
	RSK(sk);
	F(bn, "%s/build/mkd-root", root);
	F(u, "%d", (int)getuid());
	r = R0(bn, "run", sk) &&
	    R0("/usr/bin/sudo", "-n", bn, "serve", sk, u, root);
	W(r, (t0 = mkd_now_ms(),
	      r = R0("/usr/bin/osascript", "-e", (char *)osa_s, bn, "serve",
	             sk, u, root),
	      pm += mkd_now_ms() - t0));
	return !r ? 0 :
	            (setenv("MKD_ADMIN_REFUSED", "1", 1),
	             E("mkd: administrator password not given.\n"), 1);
}
int
elevate_run(char *const av[], int q)
{
	struct vec a = { 0 };
	char sk[PATH_MAX];
	int i, of = q ? MKD_FD_NULL : MKD_FD_INHERIT;
	I(!geteuid(), return rcm(av, of, MKD_FD_INHERIT));
	I(elevate_once(), return 1);
	for (vpushf((&a), "%s/build/%s", root, "mkd-root"),
	     VP(&a, "run", RSK(sk)), i = 0;
	     av[i]; i++)
		vpush(&a, av[i]);
	return vr(&a, of, MKD_FD_INHERIT);
}
static int
wrv(int n, const char *const *cmds, char **out)
{
	char tmp[] = "/private/tmp/mkd-menubar.XXXXXX", rep[PATH_MAX],
	     wb[PATH_MAX], dy[PATH_MAX], as[PATH_MAX], lp[PATH_MAX], *t, *p,
	     *nl;
	struct vec a = { 0 };
	const char *lbl = n > 1 ? "batch" : cmds[0];
	int i, st;
	W(out, *out = 0);
	I(n <= 0, return 0);
	D(!mkdtemp(tmp), "mkdtemp:");
	chmod(tmp, 0777);
	W(!mkd_asset_dir(root, PN, as, PATH_MAX),
	  F(as, "%s/build/assets/panel", root));
	VP(&a, PF(wb, "%s/build/%s", root, "mkd-windowserver"), (char *)lbl,
	   PF(dy, "%s/build/%s", root, "menubar.dylib"), as,
	   PF(rep, "%s/report", tmp));
	I(n > 1, LP(i, n, vpush(&a, cmds[i])));
	st = elevate_run(vargv(&a), 1);
	vfree(&a);
	if ((t = read_text(rep))) {
		W(!out, fputs(t, stdout));
		for (p = t; p && *p; p = nl ? nl + 1 : 0) {
			nl = strchr(p, '\n');
			st |= mkd_starts(p, "ERROR:");
		}
		IF(out, *out = t, free(t));
	} else {
		st = 1;
		E(mkd_file_exists(rep) ? ER "cannot read " WSN
		                             " report for %s\n" :
		                          "No report from " WSN ".\n",
		  lbl);
	}
	W(st && (t = read_text(PF(lp, "%s.log", rep))),
	  (fputs(t, stderr), free(t)));
	mkd_remove_tree(tmp, 0);
	W(st && !out, E(ER WSN " %s failed\n", lbl));
	return st;
}
static const char *
env_menu_config(char *buf, size_t cap)
{
	const char *e = getenv("MKD_MENU_CONFIG");
	char rp[PATH_MAX];
	if (!e || !*e || strstr(e, "/runtime-"))
		return 0;
	if (strstr(e, "/Library/Application Support/makde/") &&
	    !mkd_file_exists(e))
		return 0;
	if (e[0] != '/' && realpath(e, rp) && mkd_stat_is(rp, S_IFREG) &&
	    snprintf(buf, cap, "%s", rp) < (int)cap)
		return buf;
	return e;
}
static char *
bar_config_path(int pc, const char *cd)
{
	char rb[PATH_MAX];
	const char *e = env_menu_config(rb, sizeof(rb));
	if (!e && pc && panel_config && *panel_config &&
	    mkd_stat_is(panel_config, S_IFREG))
		e = panel_config;
	return e ? copy_string(e) : pathf("%s/config/%s", root, cd);
}
static int
state_alive_in(const char *d, const char *n)
{
	char p[PATH_MAX];
	return mkd_panel_alive(PF(p, "%s/%s.pid", d, n)) != 1;
}
static int
be(void)
{
	char n[64];
	return LIVE() &&
	       mkd_mach_service_alive(
		       PF(n, "org.makde.windowbuttons.%u", (unsigned)getuid()));
}
static pid_t
stx(const char *d, const char *gm, const char *n, int ac, char **av, int srv)
{
	struct vec a = { 0 };
	char p[PATH_MAX], l[PATH_MAX];
	int r, h = S(n, "host"), pid = fork_checked();
	I(pid, return pid);
	PF(p, "%s/%s.pid", d, n);
	if (ac < 0) {
		r = mkd_panel_stop(p, h ? 5000 : 0);
		W(r < 0 && h, r = mkd_panel_stop(p, 0));
		W(!r && LIVE(),
		  r = h && mkd_mach_service_alive("org.makde.panel.host") ?
		              mkd_panel_stop_matching("panel-items", 0,
		                                       30000) :
		      S(n, "menus") ? mkd_panel_stop_matching("menubar-bar",
		                                               "watch", 0) :
		      S(n, WB) && be() ? mkd_panel_stop_matching(WB, "watch",
		                                                  0) :
		                         0);
		_exit(r != 0);
	}
	W(h && gm, (vpushf((&a), "%s/build/%s", root, "panel-session"),
	            VF("--guard=%s", gm)));
	vpushv(&a, ac, av);
	W(h && gm && self && *self && !getenv("MKD_PANEL_RESTORE"),
	  setenv("MKD_PANEL_RESTORE", self, 1));
	unsetenv("MKD_RESTART_DIR");
	unsetenv("MKD_RUN");
	unsetenv("MKD_NO_PROFILE");
	unsetenv("MKD_PEAK");
	unsetenv("MKD_PARTS");
	_exit(mkd_panel_spawn(p, PF(l, "%s/%s.log", d, n), vargv(&a), 10000,
	                       srv) < 0);
}
static int
bs(const char *d, const char *v, const char *cfg, const char *ca)
{
	char tl[PATH_MAX], rc[PATH_MAX], lg[PATH_MAX], ec[PATH_MAX + 32],
		bn[PATH_MAX], *cmd[4] = { "env", ec, bn, root };
	F(rc, "%s/status.pids", d);
	F(lg, "%s/status.log", d);
	F(ec, "MKD_MENU_CONFIG=%s", cfg);
	F(bn, "%s/build/menubar-status", root);
	if (S(v, "apply"))
		return mkd_status_owners_apply(
			PF(tl, "%s/build/%s", root, "top-windows"), ca, rc, lg,
			4, cmd);
	return S(v, "restore") ? mkd_status_owners_restore(rc, lg, 4, cmd) :
	                         mkd_status_owners_status(rc, lg, 4, cmd);
}
static int
inm(const char *s, double lo, double hi, int flt)
{
	char *e;
	double v;
	I(!s || !*s || strchr(" \t\n\r\f\v", *s) ||
	          (flt && *s == '0' && (s[1] == 'x' || s[1] == 'X')),
	  return 0);
	errno = 0, v = flt ? strtod(s, &e) : (double)strtol(s, &e, 10);
	return !errno && e != s && !*e && v >= lo && v <= hi;
}
static int
cgs(CFDictionaryRef w, CFStringRef k, const char *n)
{
	CFStringRef s = CFDictionaryGetValue(w, k);
	char b[128];
	return s && CFStringGetCString(s, b, 128, kCFStringEncodingUTF8) &&
	       (n ? S(b, n) : S(b, "Window Server") || S(b, WSN));
}
static int
cgn(CFDictionaryRef w, CFStringRef k)
{
	CFNumberRef x = CFDictionaryGetValue(w, k);
	int v = 0;
	W(x, CFNumberGetValue(x, kCFNumberIntType, &v));
	return v;
}
static int
smb(struct mb_scan *s, int wws, int wcc)
{
	CFArrayRef ws = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, 0);
	CFIndex i, n;
	struct kinfo_proc *procs;
	size_t pn = 0;
	pid_t wp = 0;
	memset(s, 0, sizeof(*s));
	procs = mkd_processes(&pn);
	if (wws)
		wp = mkd_find_proc_in(procs, pn, WSN, 0, 0);
	s->ap = mkd_find_proc_in(procs, pn, "MenuBarAgent", 3, 0);
	if (wcc)
		s->cp = mkd_find_proc_in(procs, pn, "ControlCenter", 3, 0);
	free(procs);
	I(!ws, return 0);
	for (i = 0, n = CFArrayGetCount(ws); i < n; i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(ws, i);
		CFBooleanRef on = CFDictionaryGetValue(w, kCGWindowIsOnscreen);
		int ly = cgn(w, kCGWindowLayer),
		    ow = cgn(w, kCGWindowOwnerPID),
		    wn = cgn(w, kCGWindowNumber), hit = 0,
		    fw = wp > 0 ? ow == (int)wp :
		                  cgs(w, kCGWindowOwnerName, 0);
		I(fw && cgs(w, kCGWindowName, "underbelly"), s->ub++; hit = 1);
		I(ly == 24, I(s->ap > 0 && ow == (int)s->ap, s->ag++; hit = 1);
		  I(cgs(w, kCGWindowName, "Menubar"), s->out++;
		    W(fw, (s->ws++, hit = 1))));
		W(hit && wn > 0 && s->nids < LEN(s->ids),
		  s->ids[s->nids++] = (uint32_t)wn);
		W(ly == 25, (s->sh += on && CFBooleanGetValue(on),
		             s->cc += s->cp > 0 && ow == (int)s->cp));
	}
	CFRelease(ws);
	return 1;
}
typedef void (*sky_nfn)(uint32_t, void *, uint32_t, void *);
static pthread_mutex_t rl_lock = PTHREAD_MUTEX_INITIALIZER;
static CFRunLoopRef rl_rl;
static CFRunLoopSourceRef rl_src;
static void
sky_cb(uint32_t t, void *b, uint32_t sz, void *ctx)
{
	(void)t, (void)b, (void)sz, (void)ctx;
	pthread_mutex_lock(&rl_lock);
	W(rl_src, (CFRunLoopSourceSignal(rl_src), CFRunLoopWakeUp(rl_rl)));
	pthread_mutex_unlock(&rl_lock);
}
static void
drain_sky_ev(void *ctx)
{
	struct ev_drain *d = ctx;
	uint8_t eb[512];
	while (!d->nevt(d->conn, eb, sizeof(eb)))
		;
}
static struct mb_scan last_mb;
#define MBM()                                                       \
        (smb(&s, 1, 0) &&                                           \
         (last_mb = s, want ? s.ws > 0 && (s.ap <= 0 || s.ag > 0) : \
                              !s.ws && !s.ub && !s.ag))
static int
poll_native_menubar(int want, int wms, int sms)
{
	static const uint32_t ev[3] = { 0x324, 0x32b, 0x335 };
	int (*add)(int, sky_nfn, uint32_t, void *),
		(*rem)(int, sky_nfn, uint32_t, void *),
		(*req)(int, const uint32_t *, uint32_t),
		(*ep_fn)(int, mach_port_t *), (*nevt)(int, void *, size_t);
	CFRunLoopSourceContext sc = { 0 };
	CFRunLoopRef rl;
	CFRunLoopSourceRef src;
	struct mb_scan s;
	struct ev_drain *ed;
	dispatch_source_t ds = 0;
	mach_port_t ep = 0;
	uint64_t end, now;
	int ok, conn, i, nreg = 0, sub = 0;
	(void)sms;
	I((ok = MBM()) || wms <= 0, return ok);
	conn = (add = mkd_skylight_sym("SLS"
	                                "RegisterConnectionNotifyProc")) &&
	                       (rem = mkd_skylight_sym(
					"SLS"
					"RemoveConnectionNotifyProc")) ?
	               mkd_skylight_conn() :
	               0;
	I(!conn || !(src = CFRunLoopSourceCreate(0, 0, &sc)), return MBM());
	req = mkd_skylight_sym("SLS"
	                        "RequestNotificationsForWindows");
	ep_fn = mkd_skylight_sym("SLS"
	                          "GetEventPort");
	nevt = mkd_skylight_sym("SLS"
	                         "GetNextEventRecord");
	rl = CFRunLoopGetCurrent();
	CFRunLoopAddSource(rl, src, kCFRunLoopDefaultMode);
	pthread_mutex_lock(&rl_lock);
	rl_rl = rl;
	rl_src = src;
	pthread_mutex_unlock(&rl_lock);
	for (i = 0; i < 3 && !add(conn, sky_cb, ev[i], 0); i++, nreg++)
		;
	W(!want && req && s.nids && !req(conn, s.ids, (uint32_t)s.nids),
	  sub = 1);
	if (ep_fn && nevt && !ep_fn(conn, &ep) && MACH_PORT_VALID(ep) &&
	    (ds = dispatch_source_create(
		     DISPATCH_SOURCE_TYPE_MACH_RECV, ep, 0,
		     dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0))))
		ed = emalloc(sizeof(*ed)),
		*ed = (struct ev_drain){ conn, nevt },
		dispatch_set_context(ds, ed),
		dispatch_source_set_event_handler_f(ds, drain_sky_ev),
		dispatch_source_set_cancel_handler_f(ds, free),
		dispatch_resume(ds);
	for (end = mkd_now_ms() + (uint64_t)wms;
	     !(ok = MBM()) && (now = mkd_now_ms()) < end;)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode,
		                   (double)(end - now) / 1000.0, 1);
	W(ds, (dispatch_source_cancel(ds), dispatch_release(ds)));
	W(sub, req(conn, 0, 0));
	LP(i, nreg, rem(conn, sky_cb, ev[i], 0));
	pthread_mutex_lock(&rl_lock);
	rl_src = 0;
	pthread_mutex_unlock(&rl_lock);
	CFRunLoopRemoveSource(rl, src, kCFRunLoopDefaultMode);
	CFRelease(src);
	return ok;
}
static int
bm(const char *cfg, const char *c, const char *sd, const char *gm)
{
	const char *ex = getenv("MKD_PANEL_EXCLUDE");
	struct vec a = { 0 };
	int r;
	vpush(&a, "env");
	VF("MKD_MENU_CONFIG=%s", cfg);
	VF("MKD_MENU_EXCLUDE=%s", ex ? ex : "");
	vpush(&a, "MKD_MENU_INITIALIZED=1");
	vpushf((&a), "%s/build/%s", root, "menubar-bar");
	VP(&a, root, c);
	return !sd ? vr(&a, MKD_FD_INHERIT, MKD_FD_INHERIT) :
	             (r = wait_status(stx(sd, gm, "menus", (int)a.n, a.v, -1)),
	              vfree(&a), r);
}
#define notify_tiling()                                                       \
        W(LIVE(),                                                             \
          CFNotificationCenterPostNotification(                               \
                  CFNotificationCenterGetDistributedCenter(),                 \
                  CFSTR("AppleInterfaceMenuBarHidingChangedNotification"), 0, \
                  0, 1))
static int
dock_retired(void)
{
	char lp[PATH_MAX], bn[PATH_MAX], *t, *sp, *out = 0;
	int ok = 0;
	if (!dock_state ||
	    !(t = read_text(PF(lp, "%s/%s.loaded", dock_state, DB))))
		return 0;
	if ((sp = strchr(t, ' ')) && sp[1]) {
		sp[1 + strcspn(sp + 1, "\r\n")] = 0;
		if (sp[1]) {
			if (LIVE()) {
				CFMessagePortRef mp = mkd_dock_port(sp + 1);
				if (mp) {
					char *req[2] = { "frames-status", "" };
					ok = mkd_dock_send(mp, 2, req, NULL) ==
					     0;
					CFRelease(mp);
				}
			} else {
				ok = !mkd_capture(AV(PF(bn, "%s/build/%s",
				                        root, "dock-call"),
				                     sp + 1, "frames-status",
				                     ""),
				                  0, 1, &out);
				free(out);
			}
		}
	}
	free(t);
	return ok;
}
static CFStringRef
cf_pref_app(const char *dom, int *owned)
{
	if (!dom) {
		*owned = 0;
		return kCFPreferencesAnyApplication;
	}
	*owned = 1;
	return CFStringCreateWithCString(NULL, dom, kCFStringEncodingUTF8);
}
static char *
pref_rd(const char *dom, const char *key)
{
	if (LIVE()) {
		int owned = 0;
		CFStringRef app = cf_pref_app(dom, &owned);
		CFStringRef k = CFStringCreateWithCString(
			NULL, key, kCFStringEncodingUTF8);
		CFPropertyListRef v;
		char *res = NULL;
		if (app && k) {
			CFPreferencesAppSynchronize(app);
			v = CFPreferencesCopyAppValue(k, app);
			if (v) {
				if (CFGetTypeID(v) == CFBooleanGetTypeID()) {
					res = copy_string(
						CFBooleanGetValue(v) ? "1" :
								       "0");
				} else if (CFGetTypeID(v) ==
				           CFStringGetTypeID()) {
					char buf[1024];
					if (CFStringGetCString(
						    v, buf, sizeof(buf),
						    kCFStringEncodingUTF8))
						res = copy_string(buf);
				} else if (CFGetTypeID(v) ==
				           CFNumberGetTypeID()) {
					long long lv = 0;
					double dv = 0;
					char buf[64];
					if (CFNumberIsFloatType(v) &&
					    CFNumberGetValue(
						    v, kCFNumberDoubleType,
						    &dv)) {
						snprintf(buf, sizeof(buf),
						         "%g", dv);
						res = copy_string(buf);
					} else if (
						CFNumberGetValue(
							v,
							kCFNumberLongLongType,
							&lv)) {
						snprintf(buf, sizeof(buf),
						         "%lld", lv);
						res = copy_string(buf);
					}
				}
				CFRelease(v);
			}
		}
		if (k)
			CFRelease(k);
		if (owned && app)
			CFRelease(app);
		return res;
	}
	{
		const char *dm = dom ? dom : "-g";
		char *o = 0;
		if (mkd_capture(
			    AV("defaults", "read", (char *)dm, (char *)key), 0,
			    1, &o)) {
			free(o);
			return NULL;
		}
		mkd_chomp(o);
		return o;
	}
}
static int
pref_wr(const char *dom, const char *key, const char *tp, const char *val)
{
	if (LIVE()) {
		int owned = 0, rc = 0;
		CFStringRef app = cf_pref_app(dom, &owned);
		CFStringRef k = CFStringCreateWithCString(
			NULL, key, kCFStringEncodingUTF8);
		CFPropertyListRef v = NULL;
		if (!app || !k) {
			rc = 1;
		} else if (!val) {
			CFPreferencesSetAppValue(k, NULL, app);
			if (!CFPreferencesAppSynchronize(app))
				rc = 1;
		} else {
			if (S(tp, "-bool")) {
				int b = *val == '1' ||
				        !strcasecmp(val, "true");
				v = b ? kCFBooleanTrue : kCFBooleanFalse;
				CFRetain(v);
			} else {
				v = CFStringCreateWithCString(
					NULL, val, kCFStringEncodingUTF8);
			}
			if (!v) {
				rc = 1;
			} else {
				CFPreferencesSetAppValue(k, v, app);
				if (!CFPreferencesAppSynchronize(app))
					rc = 1;
				CFRelease(v);
			}
		}
		if (k)
			CFRelease(k);
		if (owned && app)
			CFRelease(app);
		return rc;
	}
	{
		const char *dm = dom ? dom : "-g";
		if (!val)
			return R0("defaults", "read", (char *)dm,
			          (char *)key) ?
			               0 :
			               DF("delete", (char *)dm, (char *)key);
		if (S(tp, "-bool") && (S(val, "1") || S(val, "0")))
			val = *val == '1' ? "true" : "false";
		return DF("write", (char *)dm, (char *)key, (char *)tp,
		          (char *)val);
	}
}
static void
menubar_autohide(int mode)
{
	I(!LIVE(), return);
	if (mode < 0)
		pref_wr(0, "_HIHideMenuBar", "-bool", 0);
	else
		pref_wr(0, "_HIHideMenuBar", "-bool", mode ? "1" : "0");
}
static int
bo(const char *c)
{
	static const char *const woff[2] = { "kawase-off", "outputs-restore" };
	const char *d = panel_state;
	char p[PATH_MAX], q[PATH_MAX];
	int r, ms, hs, po, p1, p2, sv[2];
	mkdir_p(d);
	D(mkd_write_text(PF(p, "%s/restore.pending", d), "") < 0,
	  "write %s:", PF(p, "%s/restore.pending", d));
	ms = st0(d, "menus");
	hs = st0(d, "host");
	menubar_autohide(-1);
	r = wait_status(ms) != 0;
	W(wait_status(hs), r = 1);
	W(wrb(2, woff), r = 1);
	W(!(po = fork_checked()),
	  (silence_fd(1), _exit(wr("overview-unload", 0) != 0)));
	W(!(p1 = fork_checked()),
	  (r = bm(c, "off", 0, 0) != 0,
	   W(r, E(ER "native app menu restoration failed\n")), _exit(r)));
	W(!(p2 = fork_checked()),
	  (silence_fd(1), _exit(bs(d, "restore", c, 0) != 0)));
	rfd("/dev/null", O_WRONLY, 1, sv);
	W(dc(DB, 0, "frames-restore", 0), r = 1);
	W(dc(DB, 0, "fade-off", 0), r = 1);
	rfd(0, 0, 0, sv);
	r = (r + !!wait_status(p1) + !!wait_status(p2) + !!wait_status(po)) !=
	    0;
	notify_tiling();
	W(!r && !menubar_poll_fn(1, 2000, 10),
	  (E(ER "native menu bar did not return (ws=%d ub=%d ag=%d)\n",
	     last_mb.ws, last_mb.ub, last_mb.ag),
	   r = 1));
	I(r,
	  return E(ER "panel processes stopped, but native runtime "
	              "restoration failed (see %s/status.log).\n",
	           d),
	  1);
	unlink(PF(q, "%s/status.pids", d));
	unlink(p);
	return 0;
}
static void
ptm(const char *pfx, const char *pt, uint64_t t0)
{
	const char *d = getenv("MKD_PARTS");
	char f[PATH_MAX], b[128];
	W(d && *d, (F(b, "%llu %llu\n", (ULL)t0, (ULL)mkd_now_ms()),
	            mkd_write_text(PF(f, "%s/%s-%s.time", d, pfx, pt), b)));
}
static pid_t
ws_child(int ov, int wd, int cf, char *ws, const char *nm, uint64_t wt)
{
	pid_t pid = fork_checked();
	char *ln, *sv0 = 0, buf[8][128];
	const char *cmds[16];
	int nc = 0, f = ov ? 0 : cf;
	I(pid, return pid);
	FL(ln, cf ? 0 : ws, sv0)
	if (mkd_starts(ln, "overview-tiling ") == ov && nc < (ov ? 8 : 15))
		cmds[nc] = ov ? PF(buf[nc], "%s %d", ln, wd ? 1 : 0) : ln,
		nc++;
	I(!cf && (ov ? wd : nc > 0),
	  cmds[nc++] = ov ? "overview-load" : "no-overview");
	I(!f && nc && wrb(nc, cmds), E(WSN " setup failed\n"); f = 1);
	W(!ov, ptm(nm, "windowserver", wt));
	free(ws);
	_exit(f);
}
static int
status_runtime_changed(const char *d)
{
	char sp[PATH_MAX], p[PATH_MAX], lp[PATH_MAX], tb[PATH_MAX], hex[65],
		nd[96], *t, *ln, *sv = 0;
	char *e, *ln2;
	long pid;
	int chg = 0;
	I(!LIVE() || mkd_file_digest(PF(sp, "%s/build/%s", root,
	                                 "menubar-status.dylib"),
	                              MKD_SHA256, hex),
	  return 0);
	F(nd, "/menubar-status-%s.dylib", hex);
	t = read_text(PF(p, "%s/status.pids", d));
	FL(ln, t, sv)
	{
		pid = strtol(ln, &e, 10);
		I(e == ln || *e || pid <= 0 || kill((pid_t)pid, 0), continue);
		PF(lp, "%s/makde/menu-status/%d.loaded",
		   mkd_tmpdir(tb, sizeof(tb)), (int)pid);
		ln2 = mkd_read_line(lp, 2);
		I(ln2 && !strstr(ln2, nd), free(ln2), chg = 1; break);
		free(ln2);
	}
	free(t);
	return chg;
}
static void
menu_bar_style_build(char *kawase, size_t ksz, char *style, size_t ssz)
{
	char mcb[PATH_MAX];
	mkd_menubar_style_build(root, settings,
	                        env_menu_config(mcb, sizeof(mcb)), kawase, ksz,
	                        style, ssz);
}
static int
menu_bar_cmd(const char *vb)
{
	static const char *const woff[2] = { "style-restore", "kawase-off" };
	char kw[96], st[768], *o = 0;
	const char *cmds[2];
	int r = 0, an = !S(vb, "off-quiet");
	U(!hw(" on off status ", vb) && an, "-m takes 1, 0 or -s" H(" -mh"));
	if (S(vb, "off") || !an) {
		I(!is_on(MB) && is_on(PN), return W(an, puts(MBH)), 0);
		r = wrb(2, woff) != 0;
		I(!r, set_mark(MB, "off");
		  W(an, puts(is_on(PN) ? MBH : "NATV: Menu bar off.")));
		return r;
	}
	if (!S(vb, "on")) {
		static const char *const wst[2] = { "kawase-status",
		                                    "style-status" };
		I(is_on(PN), return puts(MBH), 0);
		I(!is_on(MB),
		  return menubar_poll_fn(1, 1500, 50) ?
		                 (puts("NATV: Menu bar is native."), 0) :
		                 (puts(ER "native menu bar is missing."), 1));
		r = wrv(2, wst, &o) != 0 || !o || !strstr(o, PA) ||
		    strstr(o, "style native") != 0;
		IF(o && *o, fputs(o, stdout),
		   puts(ER "native menu-bar style status unavailable."));
		W(o && strstr(o, "style native"),
		  puts(ER "native menu-bar style is not active."));
		free(o);
		return r;
	}
	I(is_on(PN),
	  return E(ER "panel is active; run mkd -p 0 before mkd -m 1\n"), 1);
	menu_bar_style_build(kw, sizeof(kw), st, sizeof(st));
	cmds[0] = kw;
	cmds[1] = st;
	if (wrb(2, cmds)) {
		(void)wrb(2, woff);
		E(ER "native menu-bar styling failed\n");
		return 1;
	}
	set_mark(MB, "on");
	puts(PA "Menu bar on.");
	return 0;
}
static int
panel_bc(const char *vb)
{
	const char *d = panel_state, *x = getenv("MKD_PANEL_EXCLUDE");
	char *c, p[PATH_MAX], tp[PATH_MAX], *o = 0, y, s[64], n[128], se[96],
					    *ws = 0, *tln;
	uint64_t wt, mt, ht, st;
	int r = 0, an = !S(vb, "off-quiet"), h, m, sr, tr, tf, v = 0, sv[2],
	    om, oh, mj, hs, hj, oj, tj = -1, ah = -1, cf, top;
	size_t i;
	ssize_t ak;
	struct vec a = { 0 };
	c = bar_config_path(1, "panel.json");
	I(S(vb, "off") || !an, r = bo(c) != 0;
	  W(!r && an, puts("HALT: KDE panel off; Global Menu and status "
	                   "runtimes retired."));
	  return free(c), r);
	if (!S(vb, "on")) {
		static const char *const wst[3] = { "outputs-status",
		                                    "kawase-status",
		                                    "overview-status" };
		if (!state_alive_in(d, "host"))
			r |= rcm(AV(PF(p, "%s/build/%s", root, "panel-items"),
			            ST),
			         MKD_FD_INHERIT, MKD_FD_INHERIT) != 0;
		else {
			puts(ER "panel host not running.");
			r = 1;
		}
		if (wrv(3, wst, &o))
			r = 1;
		if (!o || !strstr(o, PA))
			r = 1;
		if (o && *o)
			fputs(o, stdout);
		else
			puts(ER "Overview wallpaper runtime is not loaded.");
		free(o);
		if (!state_alive_in(d, "menus"))
			puts(PA "Global Menu watcher running.");
		else {
			puts(ER "Global Menu watcher not running.");
			r = 1;
		}
		free(c);
		return r;
	}
	I(is_on(MB) && menu_bar_cmd("off-quiet"), return free(c), 1);
	for (i = 0; i < LEN(modules); i++)
		if (modules[i].sp == 1 && is_on(modules[i].name)) {
			I(dm(modules[i].name, "off", 0, 0),
			  return E(ER "stopping %s failed\n", modules[i].name),
			  free(c), 1);
			set_mark(modules[i].name, "off");
		}
	mkdir_p(d);
	D(mkd_write_text(PF(p, "%s/restore.pending", d), "") < 0,
	  "write %s:", PF(p, "%s/restore.pending", d));
	om = st0(d, "menus");
	oh = st0(d, "host");
	D(wait_status(om), "previous Global Menu watcher did not stop");
	D(wait_status(oh), "previous panel host did not stop");
	I(mkd_file_exists(PF(p, "%s/status.pids", d)) &&
	          status_runtime_changed(d),
	  D(bo(c), "previous runtime restoration failed before reload");
	  D(mkd_write_text(PF(p, "%s/restore.pending", d), "") < 0,
	    "write %s:", PF(p, "%s/restore.pending", d)));
	wt = ht = mkd_now_ms();
	fflush(stdout);
	F(s, "%d.%llu", getpid(), (ULL)mkd_process_birth(getpid(), 1));
	F(n, "org.makde.panel.status-setup.%s", s);
	F(se, "MKD_STATUS_SETUP=%s", s);
	D(pipe(sv) || fcntl(sv[0], F_SETFD, FD_CLOEXEC) < 0,
	  "panel transport pipe:");
	PVV(&a, c, se, PN, NULL);
	hs = stx(d, PN, "host", (int)a.n, a.v, sv[1]);
	vfree(&a);
	close(sv[1]);
	mt = mkd_now_ms();
	fflush(stdout);
	W(!(mj = fork_checked()),
	  (r = bm(c, "on", 0, 0) || bm(c, "watch", d, PN),
	   ptm(PN, "global-menu", mt), fflush(0), _exit(r)));
	W((tf = open(PF(tp, "%s/status-owners.%d", d, (int)getpid()), OWT,
	             0600)) >= 0,
	  (tj = spawn_proc(AV(PF(p, "%s/build/%s", root, "top-windows"),
	                      "--status-owners"),
	                   tf, MKD_FD_NULL, 0),
	   close(tf)));
	PVV(&a, c, NULL, "server-settings", NULL);
	cf = mkd_capture(vargv(&a), 0, 1, &ws) || !ws || !*ws;
	vfree(&a);
	W(!cf, mkd_chomp(ws));
	W(!cf && (tln = strstr(ws, "outputs-retire ")) &&
	          sscanf(tln + 15, "%*d %*d %*d %d", &top) == 1,
	  ah = top == 0);
	hj = ws_child(0, 1, cf, ws, PN, wt);
	oj = ws_child(1, 1, cf, ws, PN, wt);
	free(ws);
	while ((ak = read(sv[0], &y, 1)) < 0 && errno == EINTR)
		;
	close(sv[0]), ptm(PN, "transport", ht),
		tr = tj > 0 ? wait_status(tj) : 1, st = mkd_now_ms(),
		sr = !(ak == 1 && y == 'S');
	r = wait_status(hj) | wait_status(oj);
	W(!r && !cf && ah >= 0, menubar_autohide(ah));
	W(!r, notify_tiling());
	W(!sr && !r, sr = bs(d, "apply", c, tr ? 0 : tp) != 0);
	unlink(tp);
	W(ak == 1 && y == 'S' && notify_post(n), sr = 1);
	ptm(PN, ST, st);
	h = wait_status(hs);
	ptm(PN, "window", ht);
	m = wait_status(mj);
	if (!h && !r && !sr && !m) {
		if (!LIVE())
			v = rcm(AV(PF(p, "%s/build/%s", root, "panel-items"),
			           ST),
			        MKD_FD_NULL, MKD_FD_INHERIT) != 0;
		else {
			CFMessagePortRef mp = CFMessagePortCreateRemote(
				0, CFSTR("org.makde.panel.host"));
			CFDataRef rep = 0;
			v = !mp || !(!CFMessagePortSendRequest(
					     mp, 1, 0, 2, 2,
					     kCFRunLoopDefaultMode, &rep) &&
			             rep);
			W(rep, CFRelease(rep));
			W(mp, (CFMessagePortInvalidate(mp), CFRelease(mp)));
		}
		W(!menubar_poll_fn(0, 1000, 25),
		  (E(ER "native menu bar did not retire "
		        "(ws=%d ub=%d ag=%d)\n",
		     last_mb.ws, last_mb.ub, last_mb.ag),
		   v = 1));
	}
	if (h || r || sr || m || v) {
		char *hl = h ? mkd_read_line(PF(p, "%s/host.log", d), 1) : 0;
		I(hl && *hl, mkd_chomp(hl); E(ER "panel host: %s\n", hl));
		free(hl);
		E("panel setup: host exit %d, " WSN
		  " exit %d, status exit %d, "
		  "menus exit %d, verify exit %d\n",
		  h, r, sr, m, v);
		bo(c);
		die("panel update incomplete; replacement retired");
	}
	IF(x && *x,
	   printf(PA "KDE panel on (excluded from injection: %s).\n", x),
	   puts(PA "KDE panel on."));
	free(c);
	return 0;
}
static const struct panel_setting_def {
	const char *k, *e, *vs;
	int lo, hi;
} panel_settings[7] = {
	{ "size", "must be an integer from 20 to 256", 0, 20, 256 },
	{ "opacity", "must be adaptive, translucent or opaque",
	  " adaptive translucent opaque ", -1, 0 },
	{ "blur", "must be an integer from 0 to 15", 0, 0, 15 },
	{ "noise", "must be an integer from 0 to 14", 0, 0, 14 },
	{ "contrast", "takes 1, 0, reset or CONTRAST INTENSITY SATURATION", 0,
	  -1, 0 },
	{ "floating", "must be 1 or 0", 0, -1, 0 },
	{ "location", "must be top or bottom", " top bottom ", -1, 0 },
};
static int
panel_setting_idx(const char *k)
{
	int i;
	for (i = 0; i < 7; i++)
		if (k && S(k, panel_settings[i].k))
			return i;
	return -1;
}
static int
panel_cmd_validate(int ac, char **av, int *is_get_out)
{
	int i = 0, idx, tv = 0, all_keys = 1;

	U(ac <= 0,
	  "-p takes 1, 0, -s, size, opacity, blur, noise, contrast, floating "
	  "or location" H(" -ph"));
	for (i = 0; i < ac; i++)
		if (panel_setting_idx(av[i]) < 0)
			all_keys = 0;
	if (all_keys) {
		*is_get_out = 1;
		return 0;
	}
	*is_get_out = 0;
	i = 0;
	while (i < ac) {
		const char *k = av[i], *v;
		const struct panel_setting_def *ps;
		int ok;

		idx = panel_setting_idx(k);
		if (idx < 0) {
			if (i == 0)
				usage_err("-p takes 1, 0, -s, size, opacity, "
				          "blur, noise, contrast, floating or "
				          "location" H(" -ph"));
			usage_err("unexpected argument '%s'" H(" -ph"), k);
		}
		ps = &panel_settings[idx];
		i++;
		U(i >= ac, "missing value for panel %s" H(" -ph"), k);
		if (idx == 4) {
			int rem = ac - i;
			int next_is_key =
				rem >= 2 && panel_setting_idx(av[i + 1]) >= 0;
			if (!next_is_key && rem >= 3 &&
			    panel_setting_idx(av[i]) < 0 &&
			    panel_setting_idx(av[i + 1]) < 0 &&
			    panel_setting_idx(av[i + 2]) < 0) {
				U(!inm(av[i], 0, 10, 1) ||
				          !inm(av[i + 1], 0, 10, 1) ||
				          !inm(av[i + 2], 0, 10, 1),
				  "panel contrast values must be numbers from "
				  "0 to 10");
				i += 3;
				continue;
			}
			if (!next_is_key && rem == 2 &&
			    panel_setting_idx(av[i + 1]) < 0)
				usage_err("panel contrast %s", ps->e);
		}
		v = av[i++];
		ok = (idx == 5 ? mkd_parse_toggle(v, &tv) :
		      idx == 4 ? mkd_parse_toggle(v, &tv) || S(v, "reset") :
		                 0) ||
		     (ps->lo >= 0 && inm(v, ps->lo, ps->hi, 0)) ||
		     (ps->vs && hw(ps->vs, v));
		U(!ok, "panel %s %s", k, ps->e);
		if (i < ac && panel_setting_idx(av[i]) < 0)
			usage_err("unexpected argument '%s'" H(" -ph"), av[i]);
	}
	return 0;
}
static int
panel_cmd(int ac, char **av, int no_reload)
{
	char *c, dir[PATH_MAX];
	struct vec a = { 0 };
	struct mkd_sb sum = { 0 };
	int is_get = 0, i, r = 0;

	panel_cmd_validate(ac, av, &is_get);
	c = bar_config_path(1, "panel.json");
	if (is_get) {
		for (i = 0; i < ac && !r; i++) {
			PVV(&a, c, NULL, "get", av[i]);
			r = vr(&a, MKD_FD_INHERIT, MKD_FD_INHERIT);
		}
		free(c);
		return r;
	}
	D(!settings || !*settings || !panel_config || !*panel_config,
	  "cannot locate configuration directory");
	F(dir, "%s", panel_config);
	mkd_parent_dir(dir);
	mkdir_p(dir);
	PVV(&a, c, NULL, "set", panel_config);
	vpushv(&a, ac, av);
	D(vr(&a, MKD_FD_INHERIT, MKD_FD_INHERIT), "cannot save panel %s",
	  av[0]);
	W(!no_reload && (!panel_alive("host") || !panel_alive("menus")),
	  (D(ensure_default_theme(), "default theme installation failed"),
	   setenv("MKD_MENU_CONFIG", panel_config, 1), panel_bc("on")));
	for (i = 0; i < ac;) {
		int idx = panel_setting_idx(av[i]);
		if (sum.len)
			mkd_sb_adds(&sum, ", ");
		if (idx == 4 && i + 3 < ac &&
		    panel_setting_idx(av[i + 1]) < 0 &&
		    panel_setting_idx(av[i + 2]) < 0 &&
		    panel_setting_idx(av[i + 3]) < 0) {
			mkd_sb_addf(&sum, "%s %s %s %s", av[i], av[i + 1],
			            av[i + 2], av[i + 3]);
			i += 4;
		} else {
			mkd_sb_addf(&sum, "%s %s%s", av[i], av[i + 1],
			            idx == 0 ? " points" : "");
			i += 2;
		}
	}
	printf(PA "panel %s (saved in %s).\n", sum.data ? sum.data : "",
	       panel_config);
	mkd_sb_free(&sum);
	free(c);
	return 0;
}
static void
rfd(const char *p, int fl, int e2, int sv[2])
{
	int fd;
	fflush(0);
	I(!p, W(sv[1] >= 0, (dup2(sv[1], 2), close(sv[1])));
	  W(sv[0] >= 0, (dup2(sv[0], 1), close(sv[0]))); return);
	sv[0] = dup(1), sv[1] = e2 ? dup(2) : -1;
	W(sv[0] >= 0 && (fd = open(p, fl, 0666)) >= 0,
	  (dup2(fd, 1), W(fd != 1, close(fd))));
	W(sv[1] >= 0, dup2(1, 2));
}
static unsigned
finder_features_on(void)
{
	pid_t p2;
	int sv[2], r1;
	I(!(p2 = fork_checked()), silence_fd(1); silence_fd(2);
	  _exit(window_buttons(ST, 1, AV("Finder")) != 0));
	rfd("/dev/null", O_WRONLY, 1, sv);
	r1 = mkd_rt_run(root, dock_state, FR, 0, 1, AV("verify"));
	rfd(0, 0, 0, sv);
	return (!r1 ? FF_PREVIEW : 0) | (!wait_status(p2) ? 2 : 0);
}
static const char *const finder_pref_keys[4] = {
	"DisableAllAnimations",
	"FXDefaultSearchScope",
	"DSDontWriteNetworkStores",
	"DSDontWriteUSBStores",
};
static int
finder_prefs_matched(int *any_set)
{
	int i, matched = 0, any = 0;

	for (i = 0; i < 4; i++) {
		const char *dm = i < 2 ? "com.apple.finder" :
		                         "com.apple.desktopservices";
		const char *vl = i == 1 ? "SCcf" : "true";
		char *cur = pref_rd(dm, finder_pref_keys[i]);
		if (cur) {
			any = 1;
			if (S(cur, vl) || (i != 1 && S(cur, "1")))
				matched++;
			free(cur);
		}
	}
	if (any_set)
		*any_set = any;
	return matched;
}
static int
finder_tweaks(const char *vb)
{
	char rb[PATH_MAX], *cur;
	const char *dm, *tp, *vl, *rd;
	int i, ok = 1, r = 0, on = S(vb, "on"), md = on - S(vb, "off"), sv2[2];
	unsigned was;

	U(!hw(" on off status ", vb),
	  "-f preferences takes 1, 0 or -s" H(" -fh"));
	if (md >= 0) {
		for (i = 0; i < 4; i++) {
			dm = i < 2 ? "com.apple.finder" :
			             "com.apple.desktopservices";
			tp = i == 1 ? "-string" : "-bool";
			vl = i == 1 ? "SCcf" : "true";
			if (!on) {
				cur = pref_rd(dm, finder_pref_keys[i]);
				if (!cur || (!S(cur, vl) &&
				             !(i != 1 && S(cur, "1")))) {
					printf(ER "%s %s is '%s', not %s\n",
					       dm, finder_pref_keys[i],
					       cur ? cur : "unset", vl);
					ok = 0;
				}
				free(cur);
			} else {
				r |= pref_wr(dm, finder_pref_keys[i], tp,
				             vl) != 0;
			}
		}
		if (!on) {
			if (ok)
				puts(PA "Finder preferences on.");
			return !ok;
		}
	} else {
		for (i = 0; i < 4; i++) {
			dm = i < 2 ? "com.apple.finder" :
			             "com.apple.desktopservices";
			tp = i == 1 ? "-string" : "-bool";
			if (pref_wr(dm, finder_pref_keys[i], tp, 0)) {
				E(ER "restoring Finder preference %s %s "
				     "failed\n",
				  dm, finder_pref_keys[i]);
				r = 1;
			}
		}
	}
	D(r, on ? "Finder preferences could not be applied" :
	          "Finder preferences restoration failed");
	if ((rd = getenv("MKD_RESTART_DIR")) && *rd && mkd_dir_exists(rd) &&
	    !access(rd, W_OK)) {
		mkdir_p(dock_state);
		D(mkd_write_text(PF(rb, "%s/restart-Finder", rd), "") < 0,
		  "write %s:", PF(rb, "%s/restart-Finder", rd));
		D(mkd_write_text(PF(rb, "%s/restart-Finder", dock_state), "") <
		          0,
		  "write %s:", PF(rb, "%s/restart-Finder", dock_state));
	} else {
		was = finder_features_on();
		r = was & FF_PREVIEW ? dock_load("force", 1, AV(FR)) :
		                       ra(2, 1);
		if (!r && was) {
			rfd("/dev/null", O_WRONLY, 0, sv2);
			W(was & FF_PREVIEW,
			  r |= mkd_rt_run(root, dock_state, FR, 0, 1,
			                  AV("set")) != 0);
			W(was & 2,
			  r |= window_buttons("on", 1, AV("Finder")) != 0);
			rfd(0, 0, 0, sv2);
		}
		D(r, on ? "Finder preferences could not be applied" :
		          "Finder relaunch failed");
		unlink(PF(rb, "%s/restart-Finder", dock_state));
	}
	puts(on ? PA "Finder preferences on: no animations, searches the "
	             "current folder, no .DS_Store on network/USB volumes." :
	          "NATV: Finder preferences off; macOS defaults restored.");
	return 0;
}
static void
clb(void)
{
	const char *h = getenv("HOME");
	char pl[PATH_MAX], s[64];
	if (h && *h &&
	    mkd_file_exists(PF(
		    pl, "%s/Library/LaunchAgents/org.makde.windowbuttons.plist",
		    h))) {
		R0("/bin/launchctl", "bootout",
		   PF(s, "gui/%d/org.makde.windowbuttons", (int)getuid()));
		unlink(pl);
	}
}
static int
window_buttons(const char *vb, int ac, char **av)
{
	struct vec a = { 0 };
	char cl[64], bn[PATH_MAX];
	int st;
	U(!hw(" on off status ", vb), "-b takes 1, 0 or -s" H(" -bh"));
	I(!S(vb, ST) && elevate_once() && S(vb, "on"), return 1);
	I(!ac && S(vb, "on"), clb(); mkdir_p(dock_state);
	  D(wait_status(st0(dock_state, WB)),
	    "previous window button watcher did not stop");
	  D(wait_status(stx(dock_state, 0, WB, 4,
	                    AV(PF(bn, "%s/build/%s", root, WB), root, "watch",
	                       "--passive"),
	                    -1)),
	    "window button watcher failed");
	  puts("Window buttons watcher started for this session."));
	F(cl, "org.makde.windowbuttons.%d", (int)getuid());
	if (LIVE()) {
		CFMessagePortRef mp = mkd_dock_port(cl);
		if (mp) {
			struct vec req = { 0 };
			vpush(&req, vb);
			vpushv(&req, ac, av);
			st = mkd_dock_send(mp, (int)req.n, req.v, stdout);
			CFRelease(mp);
			vfree(&req);
		} else {
			st = 3;
		}
	} else {
		vpushf((&a), "%s/build/%s", root, "dock-call");
		VP(&a, cl, vb);
		vpushv(&a, ac, av);
		st = vr(&a, MKD_FD_INHERIT, MKD_FD_INHERIT);
	}
	I(st == 3 || (st && S(vb, "off")),
	  vpushf((&a), "%s/build/%s", root, WB), VP(&a, root, vb),
	  vpushv(&a, ac, av),
	  st = vr(&a, MKD_FD_INHERIT, MKD_FD_INHERIT) != 0);
	W(!ac && S(vb, "off"),
	  (st |= wait_status(st0(dock_state, WB)) != 0, clb()));
	W(!ac && S(vb, ST),
	  IF(!state_alive_in(dock_state, WB) || be(),
	     puts("Launch watcher: running."),
	     (puts(ER "launch watcher stopped (new apps get no KDE buttons)."),
	      st = 1)));
	return st;
}
static const struct module *
fm(const char *n)
{
	size_t i;
	for (i = 0; i < LEN(modules); i++)
		if (S(modules[i].name, n))
			return &modules[i];
	return 0;
}
static char *
job_file(const char *n)
{
	char *f = copy_string(n), *p;
	for (p = f; *p; p++)
		*p = *p == '/' ? '-' : *p;
	return f;
}
static int
assets_complete(const char *base)
{
	char p[PATH_MAX];
	return base && *base &&
	       mkd_file_exists(PF(p, "%s/panel/pieces.tsv", base)) &&
	       mkd_file_exists(PF(p, "%s/tasks/pieces.tsv", base)) &&
	       mkd_file_exists(
		       PF(p, "%s/buttons/close_active@2x.png", base)) &&
	       mkd_file_exists(PF(p, "%s/tray/colors", base)) &&
	       mkd_dir_exists(PF(p, "%s/icons", base));
}
static int
has_theme_assets(void)
{
	char dd[PATH_MAX], p[PATH_MAX];
	if (mkd_kde_data_dir(dd, sizeof(dd)) &&
	    assets_complete(PF(p, "%s/assets", dd)))
		return 1;
	return root && *root &&
	       (assets_complete(PF(p, "%s/build/assets", root)) ||
	        assets_complete(PF(p, "%s/assets", root)));
}
static int
ensure_default_theme(void)
{
	int r;
	if (mkd_env_on("MKD_THEME_NO_AUTO") || has_theme_assets())
		return 0;
	r = mkd_theme_switch(root, self, settings, 2, AV("oxygen", "-n"));
	if (r)
		E(ER "default theme installation failed\n");
	return r != 0;
}
static int
is_on(const char *n)
{
	char p[PATH_MAX], *f;
	if (S(n, PN))
		return mkd_file_exists(
			       PF(p, "%s/restore.pending", panel_state)) ||
		       !state_alive_in(panel_state, "host") ||
		       !state_alive_in(panel_state, "menus") ||
		       (LIVE() &&
		        mkd_mach_service_alive("org.makde.panel.host"));
	I(S(n, WB) && be(), return 1);
	I(S(n, FP), return finder_prefs_matched(0) == 4);
	I(S(n, IT), return settings && *settings &&
	                   mkd_config_icons_enabled(settings) &&
	                   theme_active_in(root));
	f = job_file(n);
	F(p, "%s/on/%s", dock_state, f);
	free(f);
	return mkd_file_exists(p);
}
static void
set_mark(const char *n, const char *st)
{
	const struct module *m = fm(n);
	char p[PATH_MAX], dir[PATH_MAX], *f;
	I(m && (m->fl & 16), return);
	if (S(n, IT)) {
		if (settings && *settings)
			(void)mkd_config_set_icons_enabled(settings,
			                                   S(st, "on"));
		return;
	}
	f = job_file(n);
	F(p, "%s/on/%s", dock_state, f);
	free(f);
	if (S(st, "on")) {
		F(dir, "%s", p);
		W(mkd_parent_dir(dir), mkdir_p(dir));
		D(mkd_write_text(p, "") < 0, "write %s:", p);
	} else
		unlink(p);
}
static int
dm(const char *n, const char *v, int ac, char **av)
{
	const struct module *m = fm(n);
	const char *c, *x, *k;
	int r;
	I(S(n, PN), return panel_bc(v));
	I(S(n, MB), return menu_bar_cmd(v));
	I(m && m->sp == 1,
	  I(S(v, "on") && is_on(PN),
	    return E(ER "panel is active; run mkd -p 0 before mkd -d 1\n"),
	    1);
	  k = n[5] == 'f' ? "finder" :
	      n[5] == 't' ? "trash" :
	                    0;
	  return dc(k ? "dock-tile" : DB, k, v, ac ? av[0] : 0));
	I(S(n, FP), return finder_tweaks(v));
	I(S(n, FV), c = VC(v);
	  I(S(c, "set") && mkd_env_on("MKD_NO_RELAUNCH") &&
	            !mkd_rt_run(root, dock_state, FR, 0, 1, AV("set")),
	    return 0);
	  return S(c, "set") && dock_load("0", 1, AV(FR)) ?
	                 1 :
	                 mkd_rt_run(root, dock_state, FR, 0, 1,
	                             AV((char *)c)));
	I(S(n, WB), return window_buttons(v, ac, av));
	I(!S(n, IT), return 0);
	x = S(v, "on") ? "apply" : S(v, "off") ? "restore" : v;
	I((r = theme_run(root, x, ac, av)) || S(x, ST), return r);
	set_mark(IT, (!ac && S(x, "restore")) || !theme_active_in(root) ||
	                             (S(x, "restore") && !is_on(IT)) ?
	                     "off" :
	                     "on");
	return restart_dock_finder();
}
static int
ra(unsigned mk, int wt)
{
	static const char *const ap[2] = { "Dock", "Finder" };
	pid_t old[2] = { 0 };
	char p[PATH_MAX];
	int i;
	LP(i, 2,
	   I((mk & (1U << i)) &&
	             (old[i] = mkd_user_process_named(ap[i])) > 0 &&
	             kill(old[i], SIGTERM) < 0 && errno != ESRCH,
	     return 1));
	LP(i, 2,
	   I(old[i] > 0 && mkd_exit_wait(old[i], 5000) != 1,
	     return E(ER "Dock or Finder did not exit before runtime "
	                 "reload\n"),
	     1));
	for (i = 0; wt && i < 2; i++)
		I((mk & (1U << i)) &&
		          !mkd_wait_proc_launch(ap[i], old[i], 10000, 0, 0),
		  return E("%s is not running.\n", ap[i]), 1);
	LP(i, 2,
	   W(mk & (1U << i),
	     unlink(PF(p, "%s/restart-%s", dock_state, ap[i]))));
	return 0;
}
static int
restart_dock_finder(void)
{
	static const char *re[4] = { "dock/background", "dock/finder-icon",
	                             "dock/trash-icon", FV };
	const char *d = getenv("MKD_RESTART_DIR");
	char p[PATH_MAX];
	int i, r = 0;
	I(d && *d && mkd_dir_exists(d) && !access(d, W_OK),
	  return mkdir_p(dock_state),
	  D(mkd_write_text(PF(p, "%s/restart-Dock", d), "") < 0,
	    "write %s:", PF(p, "%s/restart-Dock", d)),
	  D(mkd_write_text(PF(p, "%s/restart-Dock", dock_state), "") < 0,
	    "write %s:", PF(p, "%s/restart-Dock", dock_state)),
	  D(mkd_write_text(PF(p, "%s/restart-Finder", d), "") < 0,
	    "write %s:", PF(p, "%s/restart-Finder", d)),
	  D(mkd_write_text(PF(p, "%s/restart-Finder", dock_state), "") < 0,
	    "write %s:", PF(p, "%s/restart-Finder", dock_state)),
	  0);
	I(ra(3, 1), return 1);
	I(mkd_env_on("MKD_RUN"), return 0);
	W(!panel_alive("host") &&
	          (dc(DB, 0, "fade-on", 0) || dc(DB, 0, "frames-retire", 0)),
	  r = 1);
	LP(i, 4, W(is_on(re[i]) && dm(re[i], "on", 0, 0), r = 1));
	return r;
}
static void
mr(void)
{
	char p[PATH_MAX];
	size_t i;
	I(!mkd_dir_exists(PF(p, "%s/on", dock_state)), mkdir_p(p);
	  I(mkd_file_exists(PF(p, "%s/applied", dock_state)),
	    LP(i, LEN(modules),
	       W(!(modules[i].fl & 16) && !S(modules[i].name, IT) &&
	                 !dm(modules[i].name, ST, 0, 0),
	         set_mark(modules[i].name, "on")));
	    unlink(p)));
}
static int
module_run(const char *n, const char *v, int ac, char **av)
{
	const struct module *m = fm(n);
	unsigned fl = m ? m->fl : 0;
	const char *w = m ? m->tt : n;
	const char *u = (fl & 8) && is_on(PN) ?
	                        "HALT: %s disabled by panel (unchanged).\n" :
	                (fl & 4) ? "HALT: %s is already off (unchanged).\n" :
	                           "NATV: %s is already native (unchanged).\n";
	int r = 0, rec;
	mr();
	I(S(v, "on"),
	  I(!ac && (fl & 2) && is_on(n),
	    return printf(PA "%s is already on (unchanged).\n", w), 0);
	  I(!S(n, FP) && ensure_default_theme(), return 1);
	  return W(!(r = dm(n, "on", ac, av)),
	           (W(!S(n, IT) && (!ac || mkd_starts(n, "dock/")),
	              set_mark(n, "on")),
	            printf(PA "%s on.\n", w))),
	         r);
	if (S(v, "off")) {
		int fp_any = 0;
		rec = !ac && !is_on(n) &&
		      ((S(n, PN) && dock_retired()) ||
		       (S(n, MB) && !is_on(PN) &&
		        !menubar_poll_fn(1, 0, 50)) ||
		       (S(n, FP) && (finder_prefs_matched(&fp_any) > 0)) ||
		       (S(n, WB) &&
		        (!state_alive_in(dock_state, WB) || be())) ||
		       (S(n, IT) && theme_active_in(root)));
		W(!ac && S(n, WB), clb());
		I(!ac && !is_on(n) && !rec, return printf(u, w), 0);
		if (!(r = dm(n, "off", ac, av)) && !ac) {
			set_mark(n, "off");
			if (!S(n, PN) && !S(n, MB) && !S(n, FP))
				printf("%s: %s off.\n",
				       (fl & 4) || ((fl & 8) && is_on(PN)) ?
				               "HALT" :
				               "NATV",
				       w);
		}
		return r;
	}
	I(S(v, ST), I(!ac && !is_on(n), return S(n, MB) && !is_on(PN) ?
	                                               menu_bar_cmd(ST) :
	                                               (printf(u, w), 0));
	  return W(!(r = dm(n, ST, ac, av)), printf(PA "%s on.\n", w)), r);
	return dm(n, v, ac, av);
}
static pid_t
job_start(const char *n, const char *v)
{
	char *f, b[PATH_MAX], pk[PATH_MAX], bd[128];
	uint64_t t0;
	long mx = 0;
	FILE *fp;
	int r, pid = fork_checked(), in;
	I(pid, return pid);
	t0 = mkd_now_ms();
	f = job_file(n);
	F(b, "%s/%s", rtm, f);
	free(f);
	F(pk, "%s.peak", b);
	if (!(in = fork_checked())) {
		int fd = open(b, OWT, 0666);
		const struct module *m = fm(n);
		const char *s2 = m ? strchr(m->name, '/') : 0;
		struct vec a = { 0 };
		W(fd >= 0, (dup2(fd, 1), dup2(fd, 2), close(fd)));
		setenv("MKD_RUN", "1", 1);
		setenv("MKD_PEAK", pk, 1);
		setenv("MKD_PARTS", rtm, 1);
		vpush(&a, self);
		IF(m && m->c1,
		   (vpush(&a, m->c1),
		    W(s2 || S(n, IT), vpush(&a, (s2 ? s2 + 1 : "-i")))),
		   vpush(&a, n));
		vpush(&a, (S(v, "on")  ? "1" :
		           S(v, "off") ? "0" :
		           S(v, ST)    ? "-s" :
		                         v));
		execv(a.v[0], vargv(&a));
		_exit(127);
	}
	r = mkd_wait(in, &mx);
	W(r < 0, r = 1);
	W((fp = fopen(pk, "a")), (fprintf(fp, "%ld\n", mx), fclose(fp)));
	mkd_write_text(PF(pk, "%s.time", b),
	                PF(bd, "%llu %llu\n", (ULL)t0, (ULL)mkd_now_ms()));
	mkd_write_text(PF(pk, "%s.rc", b), PF(bd, "%d\n", r));
	_exit(r != 0);
}
#define PRELOAD_F(m)                                               \
        (!dock_load((m), 1, AV(FR)) ?                              \
                 (unlink(PF(rb, "%s/restart-Finder", dock_state)), \
                  setenv("MKD_NO_RELAUNCH", "1", 1), 0) :         \
                 (unsetenv("MKD_NO_RELAUNCH"), 1))
static pid_t
root_helper_exe(const char *sk, char *rb, size_t cap)
{
	pid_t pid;
	char pp[PATH_MAX], ex[PROC_PIDPATHINFO_MAXSIZE], *t;
	size_t n;
	long v;
	if ((pid = mkd_diag_exe_pid(rb)) > 0)
		return pid;
	n = strlen(sk);
	if (n >= 5 && S(sk + n - 5, ".sock"))
		n -= 5;
	if (snprintf(pp, sizeof(pp), "%.*s.pid", (int)n, sk) >=
	            (int)sizeof(pp) ||
	    !(t = read_text(pp)))
		return 0;
	v = strtol(t, NULL, 10);
	free(t);
	if (v <= 1 || v > INT32_MAX ||
	    !mkd_proc_path((pid_t)v, ex, sizeof(ex)) ||
	    !mkd_ends(ex, "/mkd-root", 0) || strlen(ex) >= cap)
		return 0;
	snprintf(rb, cap, "%s", ex);
	return (pid_t)v;
}
static unsigned
mod_mask(const char *tok)
{
	unsigned mk = 0;
	size_t i, n;
	if (!tok || !*tok)
		return 0;
	n = strlen(tok);
	for (i = 0; i < LEN(modules); i++)
		if (!S(modules[i].name, IT) &&
		    (S(modules[i].name, tok) || S(modules[i].c1, tok) ||
		     S(modules[i].c1 + 1, tok) ||
		     (mkd_starts(modules[i].name, tok) &&
		      modules[i].name[n] == '/')))
			mk |= 1U << i;
	return mk;
}
static unsigned
default_profile_mask(void)
{
	return mod_mask(PN) | mod_mask("finder") | mod_mask(WB);
}
static unsigned
profile_normalize(unsigned mk)
{
	return (mk & mod_mask(PN)) ?
	               (mk & ~(mod_mask(MB) | mod_mask("dock"))) :
	               mk;
}
static int
profile_path(char *out, size_t cap)
{
	return mkd_config_file(settings, out, cap);
}
struct profile_slot {
	const char *mod;
	const char *sec;
	const char *sub;
};
static const struct profile_slot profile_slots[8] = {
	{ PN, "panel", NULL },
	{ MB, "menubar", NULL },
	{ "dock/background", "dock", "background" },
	{ "dock/finder-icon", "dock", "finderIcon" },
	{ "dock/trash-icon", "dock", "trashIcon" },
	{ FP, "finder", "preferences" },
	{ FV, "finder", "folderPreviews" },
	{ WB, "windowButtons", NULL },
};
static CFMutableDictionaryRef
ensure_subdict(CFMutableDictionaryRef parent, const char *key)
{
	CFTypeRef cur = mkd_json_get(parent, key);
	CFMutableDictionaryRef sub;

	if (cur && CFGetTypeID(cur) == CFDictionaryGetTypeID())
		return (CFMutableDictionaryRef)cur;
	sub = CFDictionaryCreateMutable(NULL, 0,
	                                &kCFTypeDictionaryKeyCallBacks,
	                                &kCFTypeDictionaryValueCallBacks);
	if (!sub)
		return NULL;
	mkd_json_set(parent, key, sub);
	CFRelease(sub);
	return sub;
}
static int
profile_load(unsigned *out)
{
	char p[PATH_MAX], err[256];
	CFMutableDictionaryRef cfg = NULL;
	size_t i;
	unsigned mk = 0, def = default_profile_mask();
	int r, any = 0;

	if (!profile_path(p, sizeof(p))) {
		W(out, *out = def);
		return 0;
	}
	r = mkd_json_load_dict(p, &cfg, err, sizeof(err));
	if (r < 0) {
		E(ER "%s\n", *err ? err : "cannot read config.json");
		return -1;
	}
	if (r == 0) {
		CFRelease(cfg);
		W(out, *out = def);
		return 0;
	}
	for (i = 0; i < LEN(profile_slots); i++) {
		unsigned bit = mod_mask(profile_slots[i].mod);
		CFTypeRef obj = mkd_json_get(cfg, profile_slots[i].sec);
		CFTypeRef ev;

		if (profile_slots[i].sub)
			obj = mkd_json_get(obj, profile_slots[i].sub);
		ev = mkd_json_get(obj, "enabled");
		if (!ev) {
			if (def & bit)
				mk |= bit;
			continue;
		}
		if (CFGetTypeID(ev) != CFBooleanGetTypeID()) {
			CFRelease(cfg);
			E(ER "invalid enabled flag in %s\n", p);
			return -1;
		}
		any = 1;
		if (CFBooleanGetValue((CFBooleanRef)ev))
			mk |= bit;
	}
	CFRelease(cfg);
	if (!any) {
		W(out, *out = def);
		return 0;
	}
	W(out, *out = profile_normalize(mk));
	return 1;
}
static void
seed_default_theme_def(const char *theme_name)
{
	char path[PATH_MAX];
	CFMutableDictionaryRef d;

	if (!settings || !*settings || !theme_name || !S(theme_name, "oxygen"))
		return;
	if (!mkd_theme_file(settings, theme_name, path, sizeof(path)) ||
	    mkd_file_exists(path))
		return;
	d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	                              &kCFTypeDictionaryValueCallBacks);
	if (!d)
		return;
	mkd_json_set_str(d, "name", "oxygen");
	mkd_json_set_str(d, "lookAndFeel", "org.kde.oxygen");
	mkd_json_set_str(d, "plasmaTheme", "oxygen");
	mkd_json_set_str(d, "colorScheme", "OxygenDark");
	mkd_json_set_str(d, "colorFile", "");
	mkd_json_set_str(d, "iconTheme", "oxygen");
	mkd_json_set_str(d, "decoration", "");
	mkd_json_set_str(d, "accent", "");
	(void)mkd_json_save_file(path, d);
	CFRelease(d);
}
static void
seed_config_defaults(CFMutableDictionaryRef cfg)
{
	char theme_name[256] = "oxygen";

	if (!mkd_json_str(cfg, "theme", theme_name, sizeof(theme_name))) {
		mkd_json_set_str(cfg, "theme", "oxygen");
		F(theme_name, "oxygen");
	}
	seed_default_theme_def(theme_name);
}
static int
profile_save(unsigned mk)
{
	char p[PATH_MAX], err[256];
	CFMutableDictionaryRef cfg = NULL;
	size_t i;
	int rc = 0;

	if (mkd_env_on("MKD_NO_PROFILE") || !profile_path(p, sizeof(p)))
		return 0;
	if (mkd_json_load_dict(p, &cfg, err, sizeof(err)) < 0 || !cfg) {
		E(ER "%s\n", *err ? err : "cannot load config.json");
		return -1;
	}
	seed_config_defaults(cfg);
	mk = profile_normalize(mk);
	for (i = 0; i < LEN(profile_slots); i++) {
		unsigned bit = mod_mask(profile_slots[i].mod);
		CFMutableDictionaryRef obj =
			ensure_subdict(cfg, profile_slots[i].sec);
		if (obj && profile_slots[i].sub)
			obj = ensure_subdict(obj, profile_slots[i].sub);
		if (obj)
			mkd_json_set_bool(obj, "enabled", (mk & bit) != 0);
	}
	if (mkd_config_save_path(p, cfg) < 0) {
		E(ER "cannot save %s: %s\n", p, strerror(errno));
		rc = -1;
	}
	CFRelease(cfg);
	return rc;
}
static void
print_saved_profile(void)
{
	unsigned mk = 0;
	size_t i;
	int had = profile_load(&mk), first = 1;

	if (had < 0)
		return;
	printf("saved:%s", had ? " " : " (default) ");
	for (i = 0; i < LEN(modules); i++) {
		if (!S(modules[i].name, IT) && (mk & (1U << i))) {
			printf("%s%s", first ? "" : ", ", modules[i].name);
			first = 0;
		}
	}
	puts(first ? "(none)" : "");
}
static int
profile_persist(const char *target, const char *vb)
{
	unsigned cur = 0, mk;
	size_t i;
	int on, had;
	if (mkd_env_on("MKD_RUN") || mkd_env_on("MKD_NO_PROFILE") || !vb ||
	    (!(on = S(vb, "on")) && !S(vb, "off")) || !(mk = mod_mask(target)))
		return 0;
	if ((had = profile_load(&cur)) < 0)
		return 1;
	if (!had) {
		for (cur = 0, i = 0; i < LEN(modules); i++)
			W(!S(modules[i].name, IT) && is_on(modules[i].name),
			  cur |= 1U << i);
		if (!(cur = profile_normalize(cur)) && !on)
			return 0;
	}
	cur = on ? (cur | mk) : (cur & ~mk);
	W(on, cur &= ~(mk & mod_mask(PN) ? (mod_mask(MB) | mod_mask("dock")) :
	               mk & (mod_mask(MB) | mod_mask("dock")) ? mod_mask(PN) :
	                                                        0));
	return profile_save(cur) < 0;
}
static int
run_all(const char *vb, const char *only)
{
	static const char *const grp[6] = { PN, MB, "dock", "finder", WB, IT };
	static const char *const gls[6] = { "Panel",          "Menu bar",
	                                    "Dock",           "Finder",
	                                    "Window buttons", "Icon theme" };
	static const char *const br[4][4] = {
		{ "Global Menu", "global-menu", "pidfile", "menus.pid" },
		{ "System Tray", "system-tray", "pidlist", "status.pids" },
		{ 0, "window", "pidfile", "host.pid" },
		{ WSN, "windowserver", "app", WSN },
	};
	static const char *const vs[3] = { "Check", "Start", "Stopp" };
	struct mkd_report rep;
	int jb[32], er = 0, nj = 0, pe = 0, dl = 0, fr_pend = 0, any = 0, dr,
		    fail = 0, onv = S(vb, "on"), offv = S(vb, "off"),
		    stv = S(vb, ST), all = !only || !*only,
		    vi = onv  ? 1 :
		         offv ? 2 :
		                0;
	unsigned want = 0;
	int wp = 0, wm = 0, wd = 0, wfp = 0, wfv = 0, wwb = 0, had_prof = 1;
	pid_t pp = 0;
	const char *rd = getenv("MKD_REPORT_DIR"), *rm = 0, *rg = 0,
		   *am = "-";
	uint64_t t0;
	char fl[PATH_MAX], rb[PATH_MAX], sk[PATH_MAX], derr[256], dmsg[300],
		*fn;
	FILE *fp;
	size_t i, g;
	printf("%sing mkd%s%s...\n", vs[vi], all ? "" : " ", all ? "" : only);
	fflush(stdout);
	t0 = p0 = mkd_now_ms();
	pm = 0;
	mr();
	if (onv && all) {
		I((had_prof = profile_load(&want)) < 0, return 1);
		wp = (want & mod_mask(PN)) != 0;
		wm = (want & mod_mask(MB)) != 0;
		wd = (want & mod_mask("dock")) != 0;
		wfp = (want & mod_mask(FP)) != 0;
		wfv = (want & mod_mask(FV)) != 0;
		wwb = (want & mod_mask(WB)) != 0;
	}
	I(onv && (all ? (want & ~mod_mask(FP)) : !S(only, FP)) &&
	          ensure_default_theme(),
	  return 1);
	if (onv && all && !had_prof && !mkd_env_on("MKD_RUN"))
		I(profile_save(want) < 0, return 1);
	dr = 0;
	if (offv) {
		for (i = 0; i < LEN(modules); i++)
			any |= IN(modules[i].name, only) &&
			       is_on(modules[i].name);
		dr = IN(PN, only) && !is_on(PN) && dock_retired();
		any |= dr;
	}
	I((onv && (!all || want != 0)) || (offv && any),
	  printf("Requesting administrator rights...");
	  fflush(stdout); sa = mkd_now_ms();
	  I(elevate_once() && !offv, return putchar('\n'), 1);
	  W(verb, printf(" %llu ms", (ULL)(mkd_now_ms() - sa)));
	  putchar('\n'); fflush(stdout));
	W(pm && ((verb && !stv) || mkd_env_on("MKD_TIMING")),
	  E("%6llu ms password\n", (ULL)pm));
	W((verb && !stv) || mkd_env_on("MKD_TIMING"),
	  E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
	    "administrator rights"));
	I(!(rtm = mkd_mktemp(0, "mkd-all", 1)), return 1);
	W(all && !stv, mkd_rt_tidy(root, dock_state));
	W((verb && !stv) || mkd_env_on("MKD_TIMING"),
	  E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0), "tidy"));
	if (offv) {
		W(all, setenv("MKD_RESTART_DIR", rtm, 1));
		I(IN(PN, only) && (is_on(PN) || dr), pp = job_start(PN, "off");
		  pe = 1);
		W(IN(WB, only), jb[nj++] = job_start(WB, "off"));
		W(IN(FP, only) && !(jb[nj++] = fork_checked()),
		  (W(IN(FV, only), wait_status(job_start(FV, "off"))),
		   wait_status(job_start(FP, "off")), _exit(0)));
		W(pp > 0, (wait_status(pp),
		           W(mkd_env_on("MKD_TIMING"),
		             E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
		               "panel off"))));
	} else if (onv && all) {
		int ff = 0, mbs = 0, mbf = 0, pof = 0, lrc, sv0[2];
		char *t, *l, *sv = 0;
		if (wp) {
			I(is_on(MB),
			  mbf = wait_status(job_start(MB, "off")) != 0;
			  mbs = 1;
			  W(mkd_env_on("MKD_TIMING"),
			    E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
			      "menu-bar off")));
			I(!mbf, er = job_start(PN, "on"); pe = 1);
		} else if ((wm || wd) && (is_on(PN) || dock_retired())) {
			pof = wait_status(job_start(PN, "off")) != 0;
			pe = 1;
			W(mkd_env_on("MKD_TIMING"),
			  E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
			    "panel off"));
		}
		if (wfp) {
			setenv("MKD_RESTART_DIR", rtm, 1);
			wait_status(job_start(FP, "on"));
			W(mkd_env_on("MKD_TIMING"),
			  E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
			    "Finder preferences"));
			unsetenv("MKD_RESTART_DIR");
		}
		ff = mkd_file_exists(
			PF(rb, "%s/restart-%s", dock_state, "Finder"));
		dl = mkd_file_exists(
			PF(rb, "%s/restart-%s", dock_state, "Dock"));
		if (wfv) {
			sa = mkd_now_ms();
			printf("Loading Finder runtime...");
			fflush(stdout);
			rfd(PF(fl, "%s/finder-load", rtm), OWT, 1, sv0);
			lrc = PRELOAD_F(ff ? "force" : "1");
			rfd(0, 0, 0, sv0);
			I(lrc, E("WARNING: Finder preload failed; retrying "
			         "with folder previews\n");
			  W((t = read_text(fl)), (fputs(t, stderr), free(t))));
			jb[nj++] = job_start(FV, "on");
			W(mkd_env_on("MKD_TIMING"),
			  E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
			    "Finder runtime loaded"));
			W(verb, printf(" %llu ms", (ULL)(mkd_now_ms() - sa)));
			putchar('\n');
			fflush(stdout);
			t = read_text(fl);
			FL(l, t, sv)
			{
				char *n = l + 9, *c, *ds, *og, *cl;
				I(!mkd_starts(l, "relaunch ") ||
				          !(c = strstr(n, ": ")),
				  continue);
				for (*c = 0, ds = c + 2;
				     (og = strstr(ds, " (org.makde")) &&
				     (cl = strchr(og + 1, ')'));)
					memmove(og, cl + 1,
					        strlen(cl + 1) + 1);
				printf("Relaunched %s (%s).\n", n, ds);
			}
			free(t);
		} else if (ff)
			fr_pend = 1;
		W(wwb, jb[nj++] = job_start(WB, "on"));
		W(wm && !pof, jb[nj++] = job_start(MB, "on"));
		if (wd && !pof && !(jb[nj++] = fork_checked())) {
			for (i = 0; i < LEN(modules); i++)
				if (modules[i].sp == 1 && (want & (1U << i)))
					(void)wait_status(job_start(
						modules[i].name, "on"));
			_exit(0);
		}
		if (wp) {
			int pnf = er ? wait_status(er) != 0 : 1;
			er = 0;
			W(!mbf, W(mkd_env_on("MKD_TIMING"),
			          E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
			            "early panel")));
			LP(i, LEN(modules),
			   W((modules[i].fl & 1) &&
			             (!S(modules[i].name, MB) || !mbs),
			     jb[nj++] = job_start(modules[i].name,
			                          pnf ? ST : "off")));
		}
		W(!pe, jb[nj++] = job_start(PN, ST));
		W(!wp && (!wm || pof), jb[nj++] = job_start(MB, ST));
		if (!wp)
			for (i = 0; i < LEN(modules); i++)
				if (modules[i].sp == 1 &&
				    (!(want & (1U << i)) || pof))
					jb[nj++] =
						job_start(modules[i].name, ST);
		W(!wfp, jb[nj++] = job_start(FP, ST));
		W(!wfv, jb[nj++] = job_start(FV, ST));
		W(!wwb, jb[nj++] = job_start(WB, ST));
	}
	if (!(onv && all))
		for (i = 0; i < LEN(modules); i++) {
			const char *n = modules[i].name;
			if (IN(n, only) && !(S(n, PN) && pe) &&
			    !(S(n, IT) && !stv) &&
			    (offv ? ((modules[i].fl & 8) || S(n, PN)) :
			            !(onv && S(n, FP))))
				jb[nj++] = job_start(
					n, !offv && S(n, FP) ? ST : vb);
		}
	while (nj > 0)
		wait_status(jb[--nj]);
	W(er, wait_status(er));
	W(mkd_env_on("MKD_TIMING"),
	  E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0), "module jobs"));
	W(offv && !all && IN(IT, only),
	  (wait_status(job_start(IT, "off")),
	   W(mkd_env_on("MKD_TIMING"),
	     E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
	       "icon theme off"))));
	if (dl || fr_pend || (all && offv)) {
		unsigned mk =
			all && offv ?
				(unsigned)(mkd_file_exists(
						   PF(rb, "%s/restart-%s",
						      dock_state, "Dock")) |
				           (mkd_file_exists(
						    PF(rb, "%s/restart-%s",
						       dock_state, "Finder"))
		                            << 1)) :
				(unsigned)((dl ? 1U : 0U) |
				           (fr_pend ? 2U : 0U));
		W(all && offv, unsetenv("MKD_RESTART_DIR"));
		W(mk && ra(mk, 0),
		  (rm = mk & 1 ? IT : FP,
		   rg = dl ? "Dock restart after theme application failed" :
		             "restart after restoration failed"));
		W(mkd_env_on("MKD_TIMING"),
		  E("%6llu ms %s\n", (ULL)(mkd_now_ms() - p0),
		    (dl ? "Dock restarted" : "Dock and Finder restarted")));
	}
	I(rm, fn = job_file(rm);
	  D(mkd_write_text(PF(fl, "%s/%s.rc", rtm, fn), "1\n") < 0 ||
	            !(fp = fopen(PF(fl, "%s/%s", rtm, fn), "a")) ||
	            fprintf(fp, ER "%s\n", rg) < 0 || fclose(fp),
	    "write %s:", fl);
	  free(fn));
	mkd_report_init(&rep);
	rep.verbose = verb;
	for (g = 0; g < 6; g++) {
		struct vec a = { 0 };
		if (!all && !IN(grp[g], only))
			continue;
		vpush(&a, gls[g]);
		if (!g) {
			const char *d = panel_state;
			vpush(&a, PN);
			LP(i, 4,
			   VP(&a, "--", br[i][0] ? br[i][0] : "Panel window");
			   VF("panel-%s", br[i][1]); vpush(&a, br[i][2]);
			   i < 3 ? VF("%s/%s", d, br[i][3]) :
			           vpush(&a, br[i][3]);
			   W(!i, VP(&a, "menubar-bar", "output"));
			   W(i == 2, (vpush(&a, "panel-items"),
			              VP(&a, "app", "Dock"))));
		} else if (g == 1) {
			vpush(&a, grp[g]);
			VP(&a, "app", WSN);
		} else if (g == 2 || g == 3) {
			vpush(&a, "-");
			LP(i, LEN(modules),
			   I(modules[i].sp == (int)(g - 1),
			     fn = job_file(modules[i].name);
			     VP(&a, "--", modules[i].lb, fn, "app", gls[g]);
			     free(fn)));
		} else {
			vpush(&a, grp[g]);
			W(g == 4, (vpush(&a, "pidfile"),
			           VF("%s/window-buttons.pid", dock_state),
			           VP(&a, WB, "output")));
		}
		W(mkd_report_row(&rep, rtm, (int)a.n, vargv(&a)) &&
		          IN(grp[g], only),
		  fail++);
		vfree(&a);
	}
	W(all && stv &&
	          (mkd_file_exists(
			   PF(rb, "%s/restart-%s", dock_state, "Dock")) ||
	           mkd_file_exists(
			   PF(rb, "%s/restart-%s", dock_state, "Finder"))),
	  (E(ER "application restart pending; run mkd 1 or 0 again\n"),
	   fail++));
	if (all) {
		PF(rb, "%s/build/%s", root, "mkd-root");
		W(root_helper_exe(RSK(sk), rb, sizeof(rb)) > 0 &&
		          mkd_diag_ping_root(sk, derr, sizeof(derr)) < 0,
		  (am = "admin-helper",
		   mkd_write_text(PF(fl, "%s/%s.rc", rtm, am), "1\n"),
		   mkd_write_text(PF(fl, "%s/%s", rtm, am),
		                  PF(dmsg, ER "%s\n", derr))));
		W(mkd_report_row(&rep, rtm, 5,
		                 AV("Admin helper", (char *)am, "exe", rb,
		                    "mkd-root")),
		  fail++);
	}
	mkd_report_realtime(&rep, t0 + pm);
	W(pm, printf("%-8s %-24s %5llu ms\n", "", "password", (ULL)pm));
	if (!fail && only && *only && profile_persist(only, vb))
		fail++;
	W(rd && *rd, mkd_copy_tree(rtm, rd, 0));
	printf("%sed%s", vs[vi], fail ? "" : ".\n");
	W(fail, printf("; %d failed.\n", fail));
	W(stv && all,
	  IF(verb,
	     (mkd_diag_print_verbose(self, "./build/mkd"),
	      print_saved_profile()),
	     W(mkd_diag_binary_drift(self, "./build/mkd") == MKD_DRIFT_DIFF,
	       puts("note: installed mkd differs from ./build/mkd"))));
	mkd_remove_tree(rtm, 0);
	free(rtm);
	rtm = 0;
	return fail != 0;
}
static int
rvm(const char *m, const char *w, const char *h, int ac, char **av)
{
	const char *v = !ac || !av[0][0] ? ST : parse_verb(av[0]);
	U(!v, "%s takes 1, 0 or -s (see 'mkd %s')", w, h ? h : w);
	return module_run(m, v, ac > 1 ? ac - 1 : 0, ac > 1 ? av + 1 : 0);
}
static int
hc(const char *t)
{
	size_t i;
	I(S(t, "-t"),
	  return mkd_theme_switch(root, self, settings, 1, AV("-h")));
	I(S(t, "-ti"), return fputs(u_ic, stdout), 0);
	W(S(t, "-h"), t = "");
	LP(i, LEN(u_cmd),
	   I(S(u_cmd[i][0], t),
	     return printf("%s%s", i ? "usage: mkd " : "", u_cmd[i][1]), 0));
	usage_err("unknown option '%s'" H(" -h"), t);
}
enum cli_kind {
	CK_ALL,
	CK_PANEL,
	CK_MENUBAR,
	CK_DOCK,
	CK_FINDER,
	CK_BUTTONS,
	CK_THEME,
	CK_ICONS
};
struct cli_act {
	enum cli_kind kind;
	int no_reload;
	struct vec args;
};
static int
is_pos_pid(const char *s)
{
	char *e = NULL;
	long v;
	if (!s || !*s || !isdigit((unsigned char)*s))
		return 0;
	errno = 0;
	v = strtol(s, &e, 10);
	return !errno && e != s && !*e && v > 1 && v <= INT32_MAX;
}
static int
is_top_flag_token(const char *s)
{
	const char *p;
	if (!s || s[0] != '-' || !s[1] || s[1] == '-')
		return 0;
	for (p = s + 1; *p; p++) {
		if (*p == 't')
			return 1;
		if (!strchr("vhspmdfbnt", *p))
			return 0;
	}
	return 1;
}
static int
is_action_starter(const char *s, int in_buttons, const char *next)
{
	const char *p;
	if (!s || s[0] != '-' || !s[1] || s[1] == '-')
		return 0;
	if (in_buttons && S(s, "-p"))
		return next &&
		       (parse_verb(next) || panel_setting_idx(next) >= 0);
	if (in_buttons && s[1] == 'p' && !strpbrk(s + 2, "mdfbvhsn"))
		return 0;
	for (p = s + 1; *p; p++)
		if (strchr("pmdfbt", *p))
			return 1;
	return 0;
}
static void
push_help_target(struct vec *ht, const char *tok)
{
	if (!mkd_vec_has(ht, tok))
		vpush(ht, tok);
}
static int
print_panel_verbose_status(void)
{
	struct mb_scan sc;
	char re[PATH_MAX], pb[32], *out = 0, *c;
	const char *fld;
	struct vec a = { 0 };
	int ret = -1, r0 = 0;

	if (!smb(&sc, 0, 1)) {
		puts(ER "cannot inspect " WSN " window list.");
		return 1;
	}
	if (sc.cp > 0) {
		if (!mkd_capture(
			    AV(PF(re, "%s/build/%s", root, "menubar-status"),
			       root, ST, "--pid", PF(pb, "%d", (int)sc.cp)),
			    1, 0, &out) &&
		    out && (fld = strstr(out, "retiredClocks=")))
			ret = atoi(fld + 14);
		free(out);
	}
	printf("menubarOutputs=%d underbellyWindows=%d menuBarAgentWindows=%d "
	       "shownStatusWindows=%d controlCentreStatusWindows=%d "
	       "retiredClocks=%d\n",
	       sc.out, sc.ub, sc.ag, sc.sh, sc.cc, ret);
	if (!sc.cp || sc.out || sc.ub || sc.ag || sc.sh || sc.cc || ret != 1) {
		puts(ER "native menu bar retirement verification failed.");
		r0 = 1;
	} else {
		puts(PA "native menu outputs, underbelly, MenuBarAgent bars, "
		        "status windows and clocks retired.");
	}
	c = bar_config_path(1, "panel.json");
	PVV(&a, c, NULL, "get", "all");
	if (vr(&a, MKD_FD_INHERIT, MKD_FD_INHERIT))
		r0 = 1;
	free(c);
	return r0;
}
static void
validate_action(const struct cli_act *act)
{
	const char *v, *grp, *pt;
	char full[128];
	int nr = (int)act->args.n, is_get = 0;
	char **r = act->args.v;

	switch (act->kind) {
	case CK_ALL:
		U(nr != 1 || !parse_verb(r[0]),
		  "invalid desktop action" H(" -h"));
		break;
	case CK_PANEL:
		if (!nr)
			break;
		if ((v = parse_verb(r[0]))) {
			U(act->no_reload,
			  "-n is only valid with panel settings" H(" -ph"));
			U(nr > 1,
			  "-p takes no arguments after 1, 0 or -s" H(" -ph"));
		} else {
			panel_cmd_validate(nr, r, &is_get);
			U(act->no_reload && is_get,
			  "-n is only valid when changing panel settings" H(
				  " -ph"));
		}
		break;
	case CK_MENUBAR:
		if (!nr)
			break;
		U(!(v = parse_verb(r[0])), "-m takes 1, 0 or -s" H(" -mh"));
		U(nr > 1, "mkd -m %s takes no arguments" H(" -mh"), r[0]);
		break;
	case CK_DOCK:
	case CK_FINDER:
		grp = act->kind == CK_DOCK ? "dock" : "finder";
		pt = nr ? r[0] : "";
		F(full, "%s/%s", grp, pt);
		if (fm(full)) {
			if (nr > 1) {
				U(!parse_verb(r[1]),
				  "%s takes 1, 0 or -s (see 'mkd -%ch')", full,
				  grp[0]);
				if (act->kind == CK_FINDER)
					U(nr > 2,
					  "mkd -f %s %s takes no arguments "
					  "(see 'mkd -fh')",
					  pt, r[1]);
				else
					U(nr > 3,
					  "mkd -d %s takes at most one path "
					  "(see 'mkd -dh')",
					  pt);
			}
			break;
		}
		U(nr && !parse_verb(r[0]),
		  "unknown -%c part '%s' (see 'mkd -%ch')", grp[0], pt,
		  grp[0]);
		U(nr > 1, "mkd -%c %s takes no arguments (see 'mkd -%ch')",
		  grp[0], r[0], grp[0]);
		break;
	case CK_BUTTONS:
		if (!nr)
			break;
		U(!parse_verb(r[0]), "-b takes 1, 0 or -s" H(" -bh"));
		if (nr > 1 && S(r[1], "-p")) {
			U(nr != 3 || !is_pos_pid(r[2]),
			  "-b -p requires a valid PID" H(" -bh"));
		}
		break;
	case CK_ICONS:
		if (!nr)
			break;
		U(!parse_verb(r[0]), "-t -i takes 1, 0 or -s" H(" -tih"));
		break;
	case CK_THEME:
		break;
	}
}
static int
exec_action(const struct cli_act *act)
{
	const char *v, *grp, *pt, *a, *n;
	char full[128], rb[PATH_MAX], *td;
	int nr = (int)act->args.n, r0 = 0, p;
	char **r = act->args.v;
	size_t m;

	switch (act->kind) {
	case CK_ALL:
		return run_all(parse_verb(r[0]), 0);
	case CK_THEME:
		return mkd_theme_switch(root, self, settings, nr, r);
	case CK_ICONS:
		return rvm(IT, "-t -i", "-tih", nr, r);
	case CK_BUTTONS:
		r0 = rvm(WB, "-b", "-bh", nr, r);
		if (!r0 && nr == 1)
			r0 = profile_persist(WB, parse_verb(r[0]));
		return r0;
	case CK_DOCK:
	case CK_FINDER:
		grp = act->kind == CK_DOCK ? "dock" : "finder";
		pt = nr ? r[0] : "";
		F(full, "%s/%s", grp, pt);
		if (fm(full)) {
			r0 = rvm(full, full,
			         act->kind == CK_DOCK ? "-dh" : "-fh", nr - 1,
			         r + 1);
			if (!r0 && nr > 1)
				r0 = profile_persist(full, parse_verb(r[1]));
			return r0;
		}
		v = nr ? parse_verb(r[0]) : ST;
		if (act->kind == CK_FINDER && nr && S(v, "on")) {
			if (ensure_default_theme())
				return 1;
			if (!getenv("MKD_RESTART_DIR") &&
			    (td = mkd_mktemp(0, "mkd-f", 1))) {
				setenv("MKD_RESTART_DIR", td, 1);
				r0 = module_run(FP, "on", 0, 0);
				unsetenv("MKD_RESTART_DIR");
				mkd_remove_tree(td, 0);
				free(td);
			} else {
				r0 = module_run(FP, "on", 0, 0);
			}
			if (!r0) {
				(void)PRELOAD_F("force");
				r0 = module_run(FV, "on", 0, 0);
				unsetenv("MKD_NO_RELAUNCH");
			}
		} else {
			r0 = 0;
			LP(m, LEN(modules),
			   W(mkd_starts(modules[m].name, grp) &&
			             modules[m].name[strlen(grp)] == '/' &&
			             module_run(modules[m].name, nr ? v : ST,
			                        0, 0),
			     r0 = 1));
		}
		if (!r0 && nr)
			r0 = profile_persist(grp, v);
		return r0;
	case CK_PANEL:
	case CK_MENUBAR:
		p = act->kind == CK_PANEL;
		n = p ? PN : MB;
		a = nr ? r[0] : "-s";
		if (p && nr && !parse_verb(a))
			return panel_cmd(nr, r, act->no_reload);
		v = parse_verb(a);
		r0 = mkd_env_on("MKD_RUN") ? module_run(n, v, 0, 0) :
		                             run_all(v, n);
		if (verb && S(v, ST) && !mkd_env_on("MKD_RUN")) {
			if (!p) {
				if (is_on(MB))
					(void)wr("style-status", 0);
			} else if (print_panel_verbose_status()) {
				r0 = 1;
			}
		}
		return r0;
	}
	return 1;
}
static enum cli_kind
mod_kind_for_char(char ch)
{
	switch (ch) {
	case 'p':
		return CK_PANEL;
	case 'm':
		return CK_MENUBAR;
	case 'd':
		return CK_DOCK;
	case 'f':
		return CK_FINDER;
	default:
		return CK_BUTTONS;
	}
}
static void
collect_action_args(struct cli_act *act, const char *help_tag, int ac,
                    char **av, int *ip, int *want_help, struct vec *htargets)
{
	int i = *ip;

	while (i < ac) {
		if (act->kind == CK_THEME) {
			if (S(av[i], "--")) {
				vpush(&act->args, av[i++]);
				while (i < ac)
					vpush(&act->args, av[i++]);
				break;
			}
			if (S(av[i], "-h")) {
				*want_help = 1;
				push_help_target(htargets, help_tag);
				i++;
				break;
			}
			if (av[i][0] == '-' && av[i][1] && av[i][1] != '-' &&
			    strpbrk(av[i] + 1, "pmfb"))
				break;
			if (S(av[i], "-a") || S(av[i], "-d")) {
				vpush(&act->args, av[i++]);
				if (i < ac)
					vpush(&act->args, av[i++]);
				continue;
			}
			vpush(&act->args, av[i++]);
			continue;
		}
		if (is_action_starter(av[i], act->kind == CK_BUTTONS,
		                      i + 1 < ac ? av[i + 1] : NULL))
			break;
		if (S(av[i], "--")) {
			i++;
			while (i < ac)
				vpush(&act->args, av[i++]);
			break;
		}
		if (S(av[i], "-h")) {
			*want_help = 1;
			push_help_target(htargets, help_tag);
			i++;
			break;
		}
		if (S(av[i], "-v")) {
			verb = 1;
			setenv("MKD_VERBOSE", "1", 1);
			i++;
			continue;
		}
		if (act->kind == CK_PANEL && S(av[i], "-n")) {
			act->no_reload = 1;
			i++;
			continue;
		}
		if (act->kind == CK_BUTTONS && av[i][0] == '-' &&
		    av[i][1] == 'p') {
			if (av[i][2]) {
				vpush(&act->args, "-p");
				vpush(&act->args, av[i] + 2);
				i++;
			} else {
				vpush(&act->args, av[i++]);
				if (i < ac)
					vpush(&act->args, av[i++]);
			}
			continue;
		}
		vpush(&act->args, av[i++]);
	}
	*ip = i;
}
int
main(int ac, char **av)
{
	const char *e;
	char sk[PATH_MAX], rb[PATH_MAX], b[PATH_MAX], re[PATH_MAX],
		par[PATH_MAX], *sl;
	uint32_t sz = PATH_MAX;
	int i, r0 = 0, want_help = 0, nacts = 0, k;
	struct cli_act acts[32];
	struct vec htargets = { 0 };

	memset(acts, 0, sizeof(acts));
	argv0 = "mkd";
	setvbuf(stdout, 0, _IOLBF, 0);
	I(!mkd_env_on("MKD_RUN") ||
	          ((e = getenv("MKD_RESTART_DIR")) &&
	           (!*e || !mkd_dir_exists(e) || access(e, W_OK))),
	  unsetenv("MKD_RESTART_DIR"));
	self = mkd_env_on("MKD_SELF") ?
	               copy_string(getenv("MKD_SELF")) :
	               (D(_NSGetExecutablePath(b, &sz),
	                  "cannot locate the mkd executable"),
	                copy_string(realpath(b, re) ? re : b));
	if ((e = getenv("MKD_ROOT")) && *e && !strstr(e, "/runtime-"))
		root = copy_string(e);
	else if ((r0 = mkd_bundle_extract(rb, PATH_MAX))) {
		D(r0 < 0, "failed to extract embedded runtime bundle");
		root = copy_string(rb);
		r0 = 0;
	} else if (e && *e && mkd_file_exists(PF(b, "%s/.ready", e)) &&
	           mkd_file_exists(PF(re, "%s/build/panel-items", e)))
		root = copy_string(e);
	else {
		F(b, "%s", self);
		mkd_parent_dir(b);
		root = copy_string(b);
		W((sl = strrchr(root, '/')) && S(sl + 1, "build") &&
		          realpath(PF(par, "%s/..", root), re) &&
		          mkd_file_exists(PF(b, "%s/Makefile", re)),
		  (free(root), root = copy_string(re)));
	}
	unsetenv("MKD_ROOT_SOCKET");
	setenv("MKD_ROOT", root, 1);
	RSK(sk);
	if (access(sk, F_OK)) {
		char hx[65], lg[PATH_MAX], bn[PATH_MAX];

		mkd_sha256_bytes(root, strlen(root), hx);
		PF(lg, "/var/run/makde/%d-%.32s.sock", (int)getuid(), hx);
		if (!access(lg, F_OK) &&
		    mkd_file_exists(PF(bn, "%s/build/mkd-root", root)) &&
		    !R0(bn, "run", lg))
			snprintf(sk, sizeof(sk), "%s", lg);
	}
	setenv("MKD_ROOT_SOCKET", sk, 1);
	dock_state = pathf("%s/makde", mkd_tmpdir(b, sizeof(b)));
	panel_state = pathf("%s/panel", dock_state);
	settings = mkd_config_dir(b, sizeof(b)) ? copy_string(b) :
	                                          copy_string("");
	panel_config = mkd_config_file(settings, b, sizeof(b)) ?
	                       copy_string(b) :
	                       copy_string("");
	if (ac <= 1) {
		fputs(u_top, stderr);
		r0 = 2;
		goto fin;
	}
	i = 1;
	while (i < ac) {
		const char *tok = av[i];
		if (S(tok, "--")) {
			i++;
			if (i >= ac)
				break;
			tok = av[i];
		}
		if (want_help) {
			if (S(tok, "-h")) {
				i++;
				continue;
			}
			if (S(tok, "-v")) {
				push_help_target(&htargets, "-v");
				i++;
				continue;
			}
			if (S(tok, "1") || S(tok, "0")) {
				push_help_target(&htargets, tok);
				i++;
				continue;
			}
			if (tok[0] == '-' && tok[1] && tok[1] != '-') {
				const char *f;
				int seen_t = 0;
				for (f = tok + 1; *f; f++) {
					char opt[4] = { '-', *f, 0, 0 };
					if (seen_t && *f == 'i') {
						push_help_target(&htargets,
						                 "-ti");
						seen_t = 0;
						continue;
					}
					if (seen_t) {
						push_help_target(&htargets,
						                 "-t");
						seen_t = 0;
					}
					if (*f == 'h')
						continue;
					if (*f == 't') {
						seen_t = 1;
						continue;
					}
					if (strchr("spmdfbv", *f)) {
						push_help_target(&htargets,
						                 opt);
						continue;
					}
					usage_err(
						"unknown option '%s'" H(" -h"),
						tok);
				}
				if (seen_t) {
					if (i + 1 < ac && S(av[i + 1], "-i")) {
						push_help_target(&htargets,
						                 "-ti");
						i++;
					} else
						push_help_target(&htargets,
						                 "-t");
				}
				i++;
				continue;
			}
			usage_err("unknown option '%s'" H(" -h"), tok);
		}
		if (S(tok, "1") || S(tok, "0")) {
			i++;
			if (i < ac && S(av[i], "-h")) {
				want_help = 1;
				push_help_target(&htargets, tok);
				i++;
				continue;
			}
			if (i < ac && !is_top_flag_token(av[i]))
				usage_err(
					"'mkd %s' takes no arguments (did you "
					"mean 'mkd %s %s'?; see 'mkd -h')",
					tok, av[i], tok);
			U(nacts >= (int)LEN(acts), "too many commands");
			acts[nacts].kind = CK_ALL;
			vpush(&acts[nacts].args, tok);
			nacts++;
			continue;
		}
		if (tok[0] != '-' || !tok[1] || tok[1] == '-')
			usage_err("unknown option '%s'" H(" -h"), tok);
		{
			const char *f;
			char mods[8];
			int nmods = 0, has_s = 0, has_n = 0, has_t = 0,
			    has_ti = 0, has_h = 0;
			const char *t_tail = NULL;

			for (f = tok + 1; *f; f++) {
				if (*f == 'v') {
					verb = 1;
					setenv("MKD_VERBOSE", "1", 1);
				} else if (*f == 'h') {
					has_h = 1;
				} else if (*f == 's') {
					has_s = 1;
				} else if (*f == 'n') {
					has_n = 1;
				} else if (*f == 't') {
					has_t = 1;
					if (!nmods) {
						t_tail = f + 1;
						break;
					}
					mods[nmods++] = 't';
				} else if (strchr("pmdfb", *f)) {
					if (!memchr(mods, *f, (size_t)nmods) &&
					    nmods < (int)sizeof(mods))
						mods[nmods++] = *f;
				} else {
					usage_err(
						"unknown option '%s'" H(" -h"),
						tok);
				}
			}
			i++;
			if (has_t && !nmods) {
				const char *tf;
				int ti_h = has_h, ti_s = has_s;
				struct vec targs = { 0 };
				for (tf = t_tail; tf && *tf; tf++) {
					if (*tf == 'i') {
						has_ti = 1;
					} else if (*tf == 'h') {
						ti_h = 1;
					} else if (*tf == 'v') {
						verb = 1;
						setenv("MKD_VERBOSE", "1", 1);
					} else if (has_ti && *tf == 's') {
						ti_s = 1;
					} else if (has_ti) {
						usage_err("unknown option "
						          "'-%c'" H(" -tih"),
						          *tf);
					} else {
						char fb[64];
						if (*tf == 'a' || *tf == 'd') {
							snprintf(fb,
							         sizeof(fb),
							         "-%s", tf);
							vpush(&targs, fb);
							break;
						}
						snprintf(fb, sizeof(fb), "-%c",
						         *tf);
						vpush(&targs, fb);
					}
				}
				if (!has_ti && !targs.n && !ti_h && i < ac &&
				    av[i][0] == '-' && av[i][1] != '-' &&
				    strchr(av[i] + 1, 'i')) {
					const char *q;
					has_ti = 1;
					for (q = av[i] + 1; *q; q++) {
						if (*q == 'i')
							continue;
						else if (*q == 'h')
							ti_h = 1;
						else if (*q == 'v') {
							verb = 1;
							setenv("MKD_VERBOSE",
							       "1", 1);
						} else if (*q == 's')
							ti_s = 1;
						else
							usage_err(
								"unknown "
								"option "
								"'-%c'" H(
									" -ti"
									"h"),
								*q);
					}
					i++;
				}
				if (has_ti) {
					if (ti_h) {
						want_help = 1;
						push_help_target(&htargets,
						                 "-ti");
						vfree(&targs);
						continue;
					}
					U(nacts >= (int)LEN(acts),
					  "too many commands");
					acts[nacts].kind = CK_ICONS;
					if (ti_s)
						vpush(&acts[nacts].args, "-s");
					collect_action_args(
						&acts[nacts], "-ti", ac, av,
						&i, &want_help, &htargets);
					vfree(&targs);
					if (!want_help)
						nacts++;
					continue;
				}
				if (ti_h) {
					want_help = 1;
					push_help_target(&htargets, "-t");
					vfree(&targs);
					continue;
				}
				U(nacts >= (int)LEN(acts),
				  "too many commands");
				acts[nacts].kind = CK_THEME;
				if (ti_s)
					vpush(&acts[nacts].args, "-s");
				for (k = 0; k < (int)targs.n; k++)
					vpush(&acts[nacts].args, targs.v[k]);
				vfree(&targs);
				collect_action_args(&acts[nacts], "-t", ac, av,
				                    &i, &want_help, &htargets);
				if (!want_help)
					nacts++;
				continue;
			}
			if (has_h) {
				want_help = 1;
				for (k = 0; k < nmods; k++) {
					char opt[3] = { '-', mods[k], 0 };
					push_help_target(&htargets, opt);
				}
				if (has_s && !nmods)
					push_help_target(&htargets, "-s");
				continue;
			}
			if (!nmods) {
				if (has_n)
					usage_err("-n requires -p or -t" H(
						" -h"));
				if (has_s) {
					if (i < ac && S(av[i], "-h")) {
						want_help = 1;
						push_help_target(&htargets,
						                 "-s");
						i++;
						continue;
					}
					U(nacts >= (int)LEN(acts),
					  "too many commands");
					acts[nacts].kind = CK_ALL;
					vpush(&acts[nacts].args, "-s");
					nacts++;
				}
				continue;
			}
			if (nmods > 1) {
				const char *vb = has_s ? "-s" : NULL;
				int has_p = 0, has_md = 0;
				U(has_t,
				  "cannot bundle -t with other modules" H(
					  " -h"));
				U(has_n, "-n cannot be bundled with multiple "
				         "modules" H(" -h"));
				if (!vb && i < ac && parse_verb(av[i]))
					vb = av[i++];
				if (i < ac && S(av[i], "-h")) {
					want_help = 1;
					for (k = 0; k < nmods; k++) {
						char opt[3] = { '-', mods[k],
						                0 };
						push_help_target(&htargets,
						                 opt);
					}
					i++;
					continue;
				}
				if (!vb)
					vb = "-s";
				for (k = 0; k < nmods; k++) {
					if (mods[k] == 'p')
						has_p = 1;
					if (mods[k] == 'm' || mods[k] == 'd')
						has_md = 1;
				}
				U(S(vb, "1") && has_p && has_md,
				  "-p cannot be enabled together with -m or "
				  "-d" H(" -h"));
				for (k = 0; k < nmods; k++) {
					U(nacts >= (int)LEN(acts),
					  "too many commands");
					acts[nacts].kind =
						mod_kind_for_char(mods[k]);
					vpush(&acts[nacts].args, vb);
					nacts++;
				}
				continue;
			}
			/* Single module in this token. */
			{
				char opt[3] = { '-', mods[0], 0 };
				U(has_n && mods[0] != 'p',
				  "-n is only valid with -p or -t" H(" -h"));
				U(nacts >= (int)LEN(acts),
				  "too many commands");
				acts[nacts].kind = mod_kind_for_char(mods[0]);
				acts[nacts].no_reload = has_n;
				if (has_s)
					vpush(&acts[nacts].args, "-s");
				collect_action_args(&acts[nacts], opt, ac, av,
				                    &i, &want_help, &htargets);
				if (!want_help)
					nacts++;
			}
		}
	}
	if (want_help) {
		if (!htargets.n) {
			fputs(u_top, stdout);
			r0 = 0;
		} else {
			for (k = 0; k < (int)htargets.n; k++) {
				if (k)
					putchar('\n');
				if (hc(htargets.v[k]))
					r0 = 1;
			}
		}
		goto fin;
	}
	if (!nacts) {
		fputs(u_top, stderr);
		r0 = 2;
		goto fin;
	}
	for (k = 0; k < nacts; k++)
		validate_action(&acts[k]);
	if (nacts == 1) {
		r0 = exec_action(&acts[0]);
	} else {
		int need_root = 0;
		char *rdir = NULL;
		for (k = 0; k < nacts; k++) {
			const char *v0 =
				acts[k].args.n ?
					parse_verb(acts[k].args.v[0]) :
					NULL;
			if (acts[k].kind != CK_THEME &&
			    acts[k].kind != CK_ICONS && (!v0 || !S(v0, ST)))
				need_root = 1;
		}
		if (need_root && !mkd_env_on("MKD_RUN") && elevate_once()) {
			r0 = 1;
			goto fin;
		}
		if (!getenv("MKD_RESTART_DIR")) {
			rdir = mkd_mktemp(0, "mkd-chain", 1);
			if (rdir)
				setenv("MKD_RESTART_DIR", rdir, 1);
		}
		for (k = 0; k < nacts; k++) {
			const char *v0 =
				acts[k].args.n ?
					parse_verb(acts[k].args.v[0]) :
					NULL;
			int is_status = v0 && S(v0, ST);
			if (exec_action(&acts[k])) {
				r0 = 1;
				if (!is_status)
					break;
			}
		}
		if (rdir) {
			unsigned mk =
				(unsigned)(mkd_file_exists(
						   PF(rb, "%s/restart-Dock",
						      rdir)) |
				           (mkd_file_exists(
						    PF(rb, "%s/restart-Finder",
						       rdir))
			                    << 1));
			unsetenv("MKD_RESTART_DIR");
			mkd_remove_tree(rdir, 0);
			free(rdir);
			if (mk && ra(mk, 0))
				r0 = 1;
		}
	}
fin:
	vfree(&htargets);
	for (k = 0; k < (int)LEN(acts); k++)
		vfree(&acts[k].args);
	return r0;
}
