#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <notify.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../asset-path.h"
#include "../dock/call.h"
#include "../inject/api.h"
#include "../menubar/owner-ctl.h"
#include "../panel/ready.h"
#include "../util.h"

static char lib[PATH_MAX], stem[256], assets[PATH_MAX], sdir[PATH_MAX];
static char *ltok, *atok;
static dev_t atok_dev;
static ino_t atok_ino;
static int atok_valid;
static dispatch_queue_t wq;
static pthread_mutex_t tlock = PTHREAD_MUTEX_INITIALIZER;
static struct mkd_owner_set seen;
static int stopping;
#define EQ(a, b) (!strcmp((a), (b)))
#define RT(v) (EQ(v, "on") ? "set" : EQ(v, "off") ? "restore" : "verify")
#define FAIL(msg)                                      \
        do {                                           \
                snprintf(eb, sizeof(eb), "%s", (msg)); \
                goto fail;                             \
        } while (0)

static int
seen_op(pid_t pid, int rm)
{
	int r;
	pthread_mutex_lock(&tlock);
	r = rm ? mkd_owner_set_remove(&seen, pid) :
	         mkd_owner_set_seen(&seen, pid);
	pthread_mutex_unlock(&tlock);
	return r;
}
static CFMessagePortRef
mk_local_port(const char *nm, CFMessagePortCallBack cb)
{
	CFStringRef n =
		CFStringCreateWithCString(NULL, nm, kCFStringEncodingUTF8);
	CFMessagePortRef pt = NULL;
	if (!n)
		return NULL;
	pt = CFMessagePortCreateLocal(NULL, n, cb, NULL, NULL);
	CFRelease(n);
	return pt;
}
static int
pcall(pid_t pid, const char *c, char *rep, size_t rc, char *eb, size_t ec)
{
	char nm[320];
	const char *av[2];
	CFMessagePortRef pt;
	int ac = 1, r;
	snprintf(nm, sizeof(nm), "org.makde.%s.%d", stem, (int)pid);
	if (!(pt = mkd_dock_port(nm)))
		return 1;
	av[0] = c;
	if (EQ(c, "set")) {
		av[1] = assets;
		ac = 2;
	}
	r = mkd_dock_send_buf(pt, ac, av, 0.5, 2.0, rep, rc, NULL);
	CFMessagePortInvalidate(pt);
	CFRelease(pt);
	if (!r)
		return 0;
	if (r == 3)
		return 1;
	snprintf(eb, ec, "loaded app did not answer its command port");
	return -1;
}
static int
apply(pid_t pid, const char *nm, const char *c, char **ro)
{
	struct mkd_sb sb = { 0 };
	uint64_t t0;
	char rep[4096] = "", eb[512] = "";
	int pr, ok = 0, is = EQ(c, "set"), tr;
	const char *t1 = "", *t2 = "";
	if (pid == getpid())
		return 1;
	if (mkd_owner_translated(pid)) {
		mkd_sb_addf(&sb,
		            "%s [%d]: PASS: skipped Rosetta x86_64 app.\n", nm,
		            (int)pid);
		ok = 1;
		goto done;
	}
	t0 = mkd_now_ms();
	pr = pcall(pid, c, rep, sizeof(rep), eb, sizeof(eb));
	for (tr = 0; is && !pr && strstr(rep, "runtime unloading") && tr < 8;
	     tr++) {
		usleep(15000);
		rep[0] = '\0';
		eb[0] = '\0';
		pr = pcall(pid, c, rep, sizeof(rep), eb, sizeof(eb));
	}
	if (pr > 0) {
		if (is || EQ(c, "restore")) {
			struct stat asb;
			int aok = is && stat(assets, &asb) == 0;
			pthread_mutex_lock(&tlock);
			if (!ltok)
				ltok = mkd_owner_sandbox_read(sdir, eb,
				                               sizeof(eb));
			if (is && ltok &&
			    (!atok || !atok_valid || !aok ||
			     asb.st_dev != atok_dev ||
			     asb.st_ino != atok_ino)) {
				free(atok);
				atok = mkd_owner_sandbox_read(assets, eb,
				                               sizeof(eb));
				atok_valid = atok && aok;
				if (atok_valid) {
					atok_dev = asb.st_dev;
					atok_ino = asb.st_ino;
				}
			}
			t1 = ltok ? ltok : "", t2 = is && atok ? atok : "";
			pthread_mutex_unlock(&tlock);
			if (!*t1 || (is && !*t2))
				goto fail;
		}
		pr = mkd_inject_run(pid, lib, c, is ? assets : "", t1, t2,
		                     "mkd_buttons_call", 0, rep, sizeof(rep),
		                     eb, sizeof(eb));
	}
	if (!pr) {
		mkd_sb_addf(&sb, "%s [%d] %llu.000 ms: %s", nm, (int)pid,
		             (unsigned long long)(mkd_now_ms() - t0), rep);
		ok = !strncmp(rep, "PASS:", 5);
		goto done;
	}
fail:
	if (EQ(c, "restore") && (!strncmp(eb, "runtime unavailable:", 20) ||
	                         EQ(eb, "target shared cache differs")))
		mkd_sb_addf(&sb,
		            "%s [%d]: PASS: already using macOS buttons.\n",
		            nm, (int)pid),
			ok = 1;
	else if (!EQ(eb, "target shared cache differs") &&
	         mkd_owner_wait_exit(pid)) {
		mkd_sb_addf(&sb,
		             "%s [%d]: PASS: exited before the runtime "
		             "command.\n",
		             nm, (int)pid);
		ok = 1;
	} else
		mkd_sb_addf(&sb, "%s [%d]: %s\n", nm, (int)pid, eb);
done:
	if (ro)
		*ro = sb.data;
	else if (sb.data)
		fputs(sb.data, ok ? stdout : stderr), ok ? fflush(stdout) : 0,
			mkd_sb_free(&sb);
	return ok;
}
static int
elig(const struct mkd_owner_app *app)
{
	return app->policy == 0 && app->pid > 0 && app->pid != getpid() &&
	       !mkd_owner_translated(app->pid);
}
static CFDataRef
svc_recv(CFMessagePortRef pt, SInt32 mid, CFDataRef d, void *info)
{
	const char *b, *args[256];
	const char **av = args;
	size_t len, off = 0, na = 0;
	__block size_t cnt = 0;
	__block unsigned fail = 0;
	__block char *body = NULL;
	struct mkd_sb r = { 0 };
	CFDataRef out;
	char st;
	(void)pt, (void)mid, (void)info;
	if (!d)
		return NULL;
	b = (const char *)CFDataGetBytePtr(d);
	len = (size_t)CFDataGetLength(d);
	if (!b || !len || len > 32768 || b[len - 1] != '\0')
		return NULL;
	while (off < len && na < 256) {
		args[na++] = b + off;
		off += strnlen(b + off, len - off) + 1;
	}
	if (na == 1 && EQ(args[0], "ping"))
		return CFDataCreate(NULL, (const UInt8 *)"", 1);
	if (!na || (!EQ(args[0], "on") && !EQ(args[0], "off") &&
	            !EQ(args[0], "status")))
		return NULL;
	if (EQ(args[0], "off") || EQ(args[0], "on"))
		__atomic_store_n(&stopping, EQ(args[0], "off"),
		                 __ATOMIC_RELEASE);
	dispatch_sync(wq, ^{
	  const char *cmd = RT(av[0]);
	  if (na == 3 && (EQ(av[1], "-p") || EQ(av[1], "--pid"))) {
		  char *end = NULL;
		  long pid = strtol(av[2], &end, 10);
		  if (*av[2] && !*end && pid > 0 && pid <= INT32_MAX) {
			  char *ro = NULL;
			  cnt = 1;
			  if (EQ(cmd, "set"))
				  seen_op((pid_t)pid, 0);
			  if (!apply((pid_t)pid, "App", cmd, &ro))
				  fail = 1;
			  body = ro;
		  } else {
			  fail = 1;
		  }
		  return;
	  }
	  fail = mkd_owner_run_apps(
		  elig, av + 1, na - 1,
		  ^int(pid_t pid, const char *nm, char **ro) {
		    if (EQ(cmd, "set"))
			    seen_op(pid, 0);
		    return apply(pid, nm, cmd, ro);
		  },
		  &cnt, &body);
	});
	st = fail || (!cnt && !EQ(args[0], "off")) ? 1 : 0;
	mkd_sb_add(&r, &st, 1);
	if (body) {
		mkd_sb_adds(&r, body);
		free(body);
	}
	mkd_sb_addf(&r, "%zu apps checked, %u unavailable.\n", cnt, fail);
	out = CFDataCreate(NULL, (const UInt8 *)r.data, (CFIndex)r.len);
	mkd_sb_free(&r);
	mkd_owner_relief_sched();
	return out;
}
static void
wadd(const struct mkd_owner_app *app)
{
	pid_t pid = app->pid;
	char *nm;
	if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE) ||
	    seen_op(pid, 0) != 1)
		return;
	nm = copy_string(app->name);
	dispatch_async(wq, ^{
	  if (!__atomic_load_n(&stopping, __ATOMIC_ACQUIRE))
		  apply(pid, nm, "set", NULL);
	  free(nm), mkd_owner_relief_sched();
	});
}
int
main(int argc, char **argv)
{
	char eb[256], svc[128], rdy[160];
	const char *v, *cmd;
	int st = 1, tok;
	if (argc < 3) {
		fputs("usage: window-buttons ROOT on|off|status|watch "
		      "[-p PID | APP...]\n",
		      stderr);
		return 2;
	}
	if (!mkd_asset_dir(argv[1], "buttons", assets, sizeof(assets)))
		FAIL("root path too long");
	if (mkd_owner_stage_dylib(argv[1], "global-buttons", "window-buttons",
	                           "window-buttons-global", sdir, sizeof(sdir),
	                           NULL, 0, lib, sizeof(lib), stem,
	                           sizeof(stem), eb, sizeof(eb)))
		goto fail;
	v = argv[2];
	cmd = RT(v);
	setenv("MKD_OWNER_REVERSE", "1", 1);
	if (EQ(v, "watch")) {
		CFMessagePortRef mp;
		CFRunLoopSourceRef rs;
		int passive = argc == 4 && EQ(argv[3], "--passive");
		signal(SIGHUP, SIG_IGN);
		wq = mkd_owner_workq("org.makde.windowbuttons.work");
		snprintf(svc, sizeof(svc), "org.makde.windowbuttons.%u",
		         (unsigned)getuid());
		if (!(mp = mk_local_port(svc, svc_recv)))
			FAIL("window-button watcher is already running");
		if (!(rs = CFMessagePortCreateRunLoopSource(NULL, mp, 0))) {
			CFMessagePortInvalidate(mp);
			CFRelease(mp);
			FAIL("cannot create window-button watcher source");
		}
		CFRunLoopAddSource(CFRunLoopGetMain(), rs,
		                   kCFRunLoopCommonModes);
		CFRelease(rs);
		if (mkd_owner_watch(
			    elig, !passive,
			    ^(const struct mkd_owner_app *app, int init) {
			      (void)init, wadd(app);
			    },
			    ^(pid_t pid) {
			      if (seen_op(pid, 1))
				      dispatch_async(wq, ^{
					mkd_inject_forget(pid);
					mkd_owner_relief_sched();
				      });
			    }) < 0)
			FAIL("cannot watch GUI app launches");
		dispatch_async(wq, ^{
		  mkd_owner_relief_sched();
		});
		snprintf(rdy, sizeof(rdy), "%s.ready", svc);
		if (notify_register_check(rdy, &tok) == NOTIFY_STATUS_OK)
			notify_set_state(tok, (uint64_t)getpid());
		notify_post(rdy);
		mkd_panel_ready();
		puts("Watching GUI app launches; idle work is event driven.");
		mkd_owner_relief_sched();
		fflush(stdout);
		CFRunLoopRun();
		st = 0;
	} else if (!EQ(v, "on") && !EQ(v, "off") && !EQ(v, "status")) {
		st = 2;
		FAIL("unknown windowbuttons command");
	} else if (argc >= 4 && (EQ(argv[3], "-p") || EQ(argv[3], "--pid"))) {
		char *end = NULL;
		long pid;
		if (argc != 5) {
			st = 2;
			FAIL("-p requires PID");
		}
		pid = strtol(argv[4], &end, 10);
		if (!*argv[4] || *end || pid <= 0 || pid > INT32_MAX) {
			st = 2;
			FAIL("invalid PID");
		}
		st = apply((pid_t)pid, "App", cmd, NULL) ? 0 : 1;
	} else {
		size_t n = 0;
		unsigned fail = mkd_owner_run_apps(
			elig, (const char *const *)(argv + 3),
			(size_t)(argc - 3),
			^int(pid_t p, const char *nm, char **r) {
			  return apply(p, nm, cmd, r);
			},
			&n, NULL);
		if (!n && !EQ(v, "off")) {
			fputs("No matching GUI apps are running.\n", stderr);
			return 1;
		}
		printf("%zu apps checked, %u unavailable.\n", n, fail);
		st = fail ? 1 : 0;
	}
	return st;
fail:
	fprintf(stderr, "window-buttons: %s\n", eb);
	return st;
}
