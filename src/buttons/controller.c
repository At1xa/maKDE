#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <notify.h>
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../asset-path.h"
#include "../inject/api.h"
#include "../menubar/owner-ctl.h"
#include "../objc.h"
#include "../panel/ready.h"
#include "../util.h"

static char lib[PATH_MAX], stem[256], assets[PATH_MAX], sdir[PATH_MAX];
static char *ltok, *atok;
static dispatch_queue_t wq;
static pthread_mutex_t tlock = PTHREAD_MUTEX_INITIALIZER;
static struct mak4_owner_set seen;
static int stopping;
#define EQ(a, b) (!strcmp((a), (b)))
#define RT(v) (EQ(v, "on") ? "set" : EQ(v, "off") ? "restore" : "verify")

static int
pcall(pid_t pid, const char *c, char *rep, size_t rc, char *eb, size_t ec)
{
	char nm[320], req[PATH_MAX + 64];
	CFStringRef n;
	CFMessagePortRef pt;
	CFDataRef d, rd = NULL;
	SInt32 r;
	size_t rl = strlen(c) + 1, al, cp;
	CFIndex g;
	snprintf(nm, sizeof(nm), "org.mak4.%s.%d", stem, (int)pid);
	n = CFStringCreateWithCString(NULL, nm, kCFStringEncodingUTF8);
	pt = n ? CFMessagePortCreateRemote(NULL, n) : NULL;
	if (n)
		CFRelease(n);
	if (!pt)
		return 1;
	memcpy(req, c, rl);
	if (EQ(c, "set")) {
		al = strlen(assets) + 1;
		if (rl + al > sizeof(req))
			return CFRelease(pt),
			       snprintf(eb, ec, "asset path too long"), -1;
		memcpy(req + rl, assets, al), rl += al;
	}
	d = CFDataCreate(NULL, (const UInt8 *)req, (CFIndex)rl);
	r = CFMessagePortSendRequest(pt, 0, d, .5, 2.0, kCFRunLoopDefaultMode,
	                             &rd);
	CFRelease(d), CFMessagePortInvalidate(pt), CFRelease(pt);
	if (r != kCFMessagePortSuccess || !rd ||
	    (g = CFDataGetLength(rd)) < 1) {
		if (rd)
			CFRelease(rd);
		if (r == kCFMessagePortIsInvalid)
			return 1;
		return snprintf(eb, ec,
		                "loaded app did not answer its command port"),
		       -1;
	}
	cp = (size_t)(g - 1);
	if (cp >= rc)
		cp = rc - 1;
	memcpy(rep, (const char *)CFDataGetBytePtr(rd) + 1, cp);
	return rep[cp] = '\0', CFRelease(rd), 0;
}

static int
apply(pid_t pid, const char *nm, const char *c, char **ro)
{
	struct mak4_sb sb = { 0 };
	uint64_t t0;
	char rep[4096] = "", eb[512] = "";
	int pr, ok = 0, is = EQ(c, "set");
	const char *t1 = "", *t2 = "";
	if (pid == getpid())
		return 1;
	t0 = mak4_now_ms();
	if ((pr = pcall(pid, c, rep, sizeof(rep), eb, sizeof(eb))) > 0) {
		if (is || EQ(c, "restore")) {
			pthread_mutex_lock(&tlock);
			if (!ltok)
				ltok = mak4_owner_sandbox_read(sdir, eb,
				                               sizeof(eb));
			if (is && ltok && !atok)
				atok = mak4_owner_sandbox_read(assets, eb,
				                               sizeof(eb));
			t1 = ltok ? ltok : "";
			t2 = is && atok ? atok : "";
			pthread_mutex_unlock(&tlock);
			if (!*t1 || (is && !*t2))
				goto fail;
		}
		pr = mak4_inject_run(pid, lib, c, is ? assets : "", t1, t2,
		                     "mak4_buttons_call", 0, rep, sizeof(rep),
		                     eb, sizeof(eb));
	}
	if (!pr) {
		mak4_sb_addf(&sb, "%s [%d] %llu.000 ms: %s", nm, (int)pid,
		             (unsigned long long)(mak4_now_ms() - t0), rep);
		ok = !strncmp(rep, "PASS:", 5);
		goto done;
	}
fail:
	if (EQ(c, "restore") && !strncmp(eb, "runtime unavailable:", 20))
		mak4_sb_addf(&sb,
		             "%s [%d]: PASS: already using macOS buttons.\n",
		             nm, (int)pid),
			ok = 1;
	else if (mak4_owner_wait_exit(pid))
		mak4_sb_addf(&sb,
		             "%s [%d]: PASS: exited before the runtime "
		             "command.\n",
		             nm, (int)pid),
			ok = 1;
	else
		mak4_sb_addf(&sb, "%s [%d]: %s\n", nm, (int)pid, eb);
done:
	if (ro)
		*ro = sb.data;
	else if (sb.data)
		fputs(sb.data, ok ? stdout : stderr), ok ? fflush(stdout) : 0,
			mak4_sb_free(&sb);
	return ok;
}

static int
elig(id app)
{
	return !MB(app, "isTerminated") &&
	       MSG(pid_t, app, "processIdentifier") != getpid() &&
	       ML(app, "activationPolicy") == 0;
}

static CFDataRef
svc_recv(CFMessagePortRef pt, SInt32 mid, CFDataRef d, void *info)
{
	const char *b = (const char *)CFDataGetBytePtr(d), *args[256];
	const char **av = args;
	size_t len = (size_t)CFDataGetLength(d), off = 0, na = 0;
	__block size_t cnt = 0;
	__block unsigned fail = 0;
	__block char *body = NULL;
	struct mak4_sb r = { 0 };
	CFDataRef out;
	char st;
	(void)pt, (void)mid, (void)info;
	if (!len || len > 32768 || b[len - 1] != '\0')
		return NULL;
	while (off < len && na < 256)
		args[na++] = b + off, off += strnlen(b + off, len - off) + 1;
	if (na == 1 && EQ(args[0], "ping"))
		return CFDataCreate(NULL, (const UInt8 *)"", 1);
	if (!na || (!EQ(args[0], "on") && !EQ(args[0], "off") &&
	            !EQ(args[0], "status")))
		return NULL;
	if (EQ(args[0], "off"))
		__atomic_store_n(&stopping, 1, __ATOMIC_RELEASE);
	else if (EQ(args[0], "on"))
		__atomic_store_n(&stopping, 0, __ATOMIC_RELEASE);
	dispatch_sync(wq, ^{
	  const char *cmd = RT(av[0]);
	  void *p = objc_autoreleasePoolPush();
	  fail = mak4_owner_run_apps(
		  elig, av + 1, na - 1,
		  ^int(pid_t pid, const char *nm, char **ro) {
		    if (EQ(cmd, "set")) {
			    pthread_mutex_lock(&tlock);
			    mak4_owner_set_seen(&seen, pid);
			    pthread_mutex_unlock(&tlock);
		    }
		    return apply(pid, nm, cmd, ro);
		  },
		  &cnt, &body);
	  objc_autoreleasePoolPop(p);
	});
	st = fail || (!cnt && !EQ(args[0], "off")) ? 1 : 0;
	mak4_sb_add(&r, &st, 1);
	if (body)
		mak4_sb_adds(&r, body), free(body);
	mak4_sb_addf(&r, "%zu apps checked, %u unavailable.\n", cnt, fail);
	out = CFDataCreate(NULL, (const UInt8 *)r.data, (CFIndex)r.len);
	mak4_sb_free(&r);
	malloc_zone_pressure_relief(NULL, 0);
	return out;
}

static void
wadd(id app)
{
	pid_t pid;
	char *nm;
	if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE) || !elig(app))
		return;
	pid = MSG(pid_t, app, "processIdentifier");
	if (mak4_owner_set_seen(&seen, pid) == 1) {
		nm = copy_string(mak4_owner_app_name(app));
		dispatch_async(wq, ^{
		  void *p = objc_autoreleasePoolPush();
		  if (!__atomic_load_n(&stopping, __ATOMIC_ACQUIRE))
			  apply(pid, nm, "set", NULL);
		  objc_autoreleasePoolPop(p), free(nm);
		});
	}
}

static void
on_note(id s, SEL c, id note)
{
	void *p = objc_autoreleasePoolPush();
	id app = mak4_get(MID(note, "userInfo"), "NSWorkspaceApplicationKey");
	pid_t pid;
	(void)s;
	if (app) {
		if (c == sel_registerName("launched:"))
			wadd(app);
		else if (mak4_owner_set_remove(
				 &seen,
				 pid = MSG(pid_t, app, "processIdentifier")))
			dispatch_async(wq, ^{
			  mak4_inject_forget(pid);
			});
	}
	objc_autoreleasePoolPop(p);
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	char eb[256], svc[128], rdy[160];
	const char *v, *cmd;
	int st = 1, tok;
	if (argc < 3) {
		fputs("usage: window-buttons ROOT on|off|status|watch "
		      "[--pid PID | APP...]\n",
		      stderr),
			st = 2;
		goto out;
	}
	if (!mak4_asset_dir(argv[1], "buttons", assets, sizeof(assets))) {
		snprintf(eb, sizeof(eb), "root path too long");
		goto fail;
	}
	if (mak4_owner_stage_dylib(argv[1], "global-buttons", "window-buttons",
	                           "window-buttons-global", sdir, sizeof(sdir),
	                           NULL, 0, lib, sizeof(lib), stem,
	                           sizeof(stem), eb, sizeof(eb)))
		goto fail;
	v = argv[2], cmd = RT(v);
	if (EQ(v, "watch")) {
		CFStringRef n;
		CFMessagePortRef mp;
		CFRunLoopSourceRef rs;
		Class cls;
		id w, nc;
		int passive = argc == 4 && EQ(argv[3], "--passive");
		signal(SIGHUP, SIG_IGN);
		wq = mak4_owner_workq("org.mak4.windowbuttons.work");
		snprintf(svc, sizeof(svc), "org.mak4.windowbuttons.%u",
		         (unsigned)getuid());
		n = CFStringCreateWithCString(NULL, svc,
		                              kCFStringEncodingUTF8);
		mp = n ? CFMessagePortCreateLocal(NULL, n, svc_recv, NULL,
		                                  NULL) :
		         NULL;
		if (n)
			CFRelease(n);
		if (!mp) {
			snprintf(eb, sizeof(eb),
			         "window-button watcher is already running");
			goto fail;
		}
		rs = CFMessagePortCreateRunLoopSource(NULL, mp, 0);
		CFRunLoopAddSource(CFRunLoopGetMain(), rs,
		                   kCFRunLoopCommonModes);
		CFRelease(rs);
		cls = objc_allocateClassPair(objc_getClass("NSObject"),
		                             "MAK4ButtonWatcher", 0);
		class_addMethod(cls, sel_registerName("launched:"),
		                (IMP)on_note, "v@:@");
		class_addMethod(cls, sel_registerName("terminated:"),
		                (IMP)on_note, "v@:@");
		objc_registerClassPair(cls);
		w = MID((id)cls, "new"), nc = mak4_ws_nc();
		MSG4(void, nc, "addObserver:selector:name:object:", id, w, SEL,
		     sel_registerName("launched:"), id,
		     STR("NSWorkspaceDidLaunchApplicationNotification"), id,
		     0);
		MSG4(void, nc, "addObserver:selector:name:object:", id, w, SEL,
		     sel_registerName("terminated:"), id,
		     STR("NSWorkspaceDidTerminateApplicationNotification"), id,
		     0);
		if (!passive) {
			id apps = MID(mak4_ws(), "runningApplications");
			unsigned long j, na;
			for (j = 0, na = mak4_count(apps); j < na; j++)
				wadd(mak4_at(apps, j));
		}
		dispatch_async(wq, ^{
		  malloc_zone_pressure_relief(NULL, 0);
		});
		snprintf(rdy, sizeof(rdy), "%s.ready", svc);
		if (notify_register_check(rdy, &tok) == NOTIFY_STATUS_OK)
			notify_set_state(tok, (uint64_t)getpid());
		notify_post(rdy), mak4_panel_ready();
		puts("Watching GUI app launches; idle work is event driven.");
		objc_autoreleasePoolPop(pool), pool = NULL;
		malloc_zone_pressure_relief(NULL, 0);
		fflush(stdout), CFRunLoopRun(), st = 0;
	} else if (!EQ(v, "on") && !EQ(v, "off") && !EQ(v, "status")) {
		snprintf(eb, sizeof(eb), "unknown windowbuttons command");
		goto fail;
	} else if (argc == 5 && EQ(argv[3], "--pid")) {
		char *end = NULL;
		long pid = strtol(argv[4], &end, 10);
		if (!*argv[4] || *end || pid <= 0 || pid > INT32_MAX) {
			snprintf(eb, sizeof(eb), "invalid PID");
			goto fail;
		}
		st = apply((pid_t)pid, "App", cmd, NULL) ? 0 : 1;
	} else {
		size_t n = 0;
		unsigned fail = mak4_owner_run_apps(
			elig, (const char *const *)(argv + 3),
			(size_t)(argc - 3),
			^int(pid_t p, const char *nm, char **r) {
			  return apply(p, nm, cmd, r);
			},
			&n, NULL);
		if (!n && !EQ(v, "off")) {
			fputs("No matching GUI apps are running.\n", stderr);
			goto out;
		}
		printf("%zu apps checked, %u unavailable.\n", n, fail);
		st = fail ? 1 : 0;
	}
out:
	return pool ? objc_autoreleasePoolPop(pool) : (void)0, st;
fail:
	fprintf(stderr, "window-buttons: %s\n", eb);
	goto out;
}
