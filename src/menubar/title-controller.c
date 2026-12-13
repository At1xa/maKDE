#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
#include <servers/bootstrap.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../inject/api.h"
#include "../panel/ready.h"
#include "../util.h"
#include "menubar-ipc.h"
#include "owner-ctl.h"

static const struct {
	const char *rt, *ent, *st, *use;
	int cap;
} modes[2] = {
	{ "menubar-bar", "mak4_menubar_bar_call", "menu-bar",
	  "on|off|status|watch [--pid PID | --pids PID... | APP...]", 0 },
	{ "menubar-status", "mak4_menubar_status_call", "menu-status",
	  "on|off|status|refresh|inspect (--pid PID | --pids PID... | APP...)",
	  1 },
};
static char libp[PATH_MAX], sdir[PATH_MAX], *etok;
static dispatch_queue_t wq;
static struct mak4_owner_set seen;
#define CFG (&modes[MAK4_TITLE_MODE])
#define EQ(a, b) (!strcmp((a), (b)))
#define DIE(...)                        \
        do {                            \
                st = fmsg(__VA_ARGS__); \
                goto out;               \
        } while (0)

static int
fmsg(const char *fmt, ...)
{
	va_list ap;
	fprintf(stderr, "%s: ", CFG->rt);
	va_start(ap, fmt), vfprintf(stderr, fmt, ap), va_end(ap);
	return fputc('\n', stderr), 1;
}

static int
sctl(const char *p, pid_t pid, const char *c, const char *a, char *rep,
     size_t rc, char *eb, size_t ec)
{
	CFDataRef resp = NULL;
	int r = mak4_control_send_image(p, pid, c, a, &resp);
	size_t n;
	if (r <= 0) {
		if (r < 0 && eb && ec)
			snprintf(eb, ec,
			         "menu runtime delivery failed (%d); command "
			         "was not replayed",
			         r);
		return r;
	}
	if (rep && rc) {
		n = resp ? (size_t)CFDataGetLength(resp) : 0;
		if (n >= rc)
			n = rc - 1;
		if (n)
			memcpy(rep, CFDataGetBytePtr(resp), n);
		rep[n] = '\0';
	}
	if (resp)
		CFRelease(resp);
	return 1;
}

static int
elig(const struct mak4_owner_app *app)
{
	static struct vec excl;
	static int init;
	if (!init) {
		const char *e = getenv("MAK4_MENU_EXCLUDE");
		init = 1;
		if (e && *e) {
			char *cp = copy_string(e), *p = cp, *cm;
			for (; *p; p = cm ? cm + 1 : p + strlen(p)) {
				if ((cm = strchr(p, ',')))
					*cm = '\0';
				if (*p)
					vpush(&excl, p);
			}
			free(cp);
		}
	}
	if (*app->bundle_id && mak4_vec_has(&excl, app->bundle_id))
		return 0;
	return (app->policy == 0 || (CFG->cap && app->policy == 1)) &&
	       app->pid > 0 && app->pid != getpid();
}

static int
unsent(struct mak4_owner *o, const char *nm, const char *c, int unl,
       const char *why)
{
	static const char *const m[4] = {
		NULL, "already using native menu titles.",
		"exited before the runtime command.",
		"native menu actions available through accessibility; "
		"runtime unavailable: "
	};
	enum mak4_owner_verdict v = mak4_owner_unsent(o, c, unl, !CFG->cap);
	return v ? (printf("%s [%d]: PASS: %s%s\n", nm, o->pid, m[v],
	                   v == MAK4_OWNER_AX ? why : ""),
	            1) :
	           0;
}

static int
offer(pid_t pid, const char *nm, const char *sp, const char *tok,
      const char *svc, int hc)
{
	__block int ok = 0;
	kern_return_t kr = mak4_status_offer(
		pid, svc, ^int(mach_port_t pt, mach_port_t tk, int *ow) {
		  char pa[32], rp[4096], e2[512];
		  int r = 0;
		  snprintf(pa, sizeof(pa), "%u", (unsigned)pt);
		  if (hc)
			  r = sctl(sp, pid, "remote-capability", pa, rp,
			           sizeof(rp), NULL, 0);
		  if (r == kCFMessagePortIsInvalid)
			  r = 0;
		  if (r < 0)
			  return fprintf(stderr,
			                 "%s [%d]: status capability "
			                 "control: %d\n",
			                 nm, (int)pid, r),
			         r == kCFMessagePortReceiveTimeout ? -1 : 0;
		  if (!r &&
		      mak4_inject_run_with_right(
			      pid, sp, "remote-capability", pa, tok, CFG->ent,
			      tk, pt, ow, rp, sizeof(rp), e2, sizeof(e2)))
			  return fprintf(stderr,
			                 "%s [%d]: status capability: %s\n",
			                 nm, (int)pid, e2),
			         *ow ? -1 : 0;
		  ok = !strncmp(rp, "PASS:", 5);
		  return ok ? 1 :
		              (fprintf(stderr, "%s [%d]: %s", nm, (int)pid,
		                       rp),
		               0);
		});
	if (kr != KERN_SUCCESS && kr != BOOTSTRAP_UNKNOWN_SERVICE)
		fprintf(stderr, "%s [%d]: status capability offer: %s (%d)\n",
		        nm, (int)pid, mach_error_string(kr), kr);
	return ok;
}

static int
apply(pid_t pid, const char *nm, const char *cmd)
{
	struct mak4_owner o;
	char rec[PATH_MAX], sel[PATH_MAX], rep[4096] = "", eb[512] = "";
	char svc[256] = "";
	const char *arg = EQ(cmd, "set") ? sdir : "", *tok = etok ? etok : "";
	int rc, ok, need_offer = 0, offered = 0;
	mak4_owner_read(sdir, CFG->rt, pid, &o);
	if (!o.birth && o.state != MAK4_OWNER_EXITED) {
		snprintf(eb, sizeof(eb), "cannot identify menu-owner process");
		goto fail;
	}
	if (o.state == MAK4_OWNER_EXITED && unsent(&o, nm, cmd, 0, ""))
		return 1;
	snprintf(rec, sizeof(rec), "%s/%d.loaded", sdir, (int)pid);
	snprintf(sel, sizeof(sel), "%s",
	         !EQ(cmd, "set") && !EQ(cmd, "inspect") && *o.runtime ?
	                 o.runtime :
	                 libp);
	if (EQ(cmd, "set") && *o.runtime && !EQ(o.runtime, libp)) {
		char orp[256] = "";
		(void)sctl(o.runtime, pid, "restore", "", orp, sizeof(orp),
		           NULL, 0);
	}
	if (CFG->cap && EQ(cmd, "set")) {
		const char *ch = getenv("MAK4_PANEL_CHANNEL");
		char vr[4096] = "";
		int vrc, live;
		snprintf(svc, sizeof(svc), "org.mak4.panel.status-control%s%s",
		         ch && *ch ? "." : "", ch && *ch ? ch : "");
		if ((vrc = sctl(sel, pid, "verify", "", vr, sizeof(vr), eb,
		                sizeof(eb))) < 0) {
			if (vrc != kCFMessagePortIsInvalid)
				goto fail;
			vrc = 0;
			eb[0] = '\0';
		}
		live = (vrc == 1 && !strncmp(vr, "PASS:", 5) &&
		        strstr(vr, "directTransport=1,") &&
		        strstr(vr, "pixelLastResult=0,") &&
		        strstr(vr, "restricted=0,")) ||
		       (!vrc && o.state == MAK4_OWNER_LOADED &&
		        EQ(o.runtime, sel));
		need_offer = !live || !mak4_status_has_host_right(pid, svc);
		if (need_offer)
			offered = offer(pid, nm, sel, tok, svc, vrc == 1);
	}
	if (CFG->cap && (EQ(cmd, "set") || EQ(cmd, "refresh")) &&
	    AXIsProcessTrusted()) {
		AXUIElementRef ap = AXUIElementCreateApplication(pid);
		CFTypeRef kd = NULL;
		if (ap) {
			AXUIElementSetMessagingTimeout(ap, .25f);
			if (AXUIElementCopyAttributeValue(
				    ap, kAXChildrenAttribute, &kd) ==
			            kAXErrorSuccess &&
			    kd)
				CFRelease(kd);
			CFRelease(ap);
		}
	}
	if ((rc = sctl(sel, pid, cmd, arg, rep, sizeof(rep), eb, sizeof(eb))) <
	    0) {
		if (rc != kCFMessagePortIsInvalid)
			goto fail;
		rc = 0;
		eb[0] = '\0';
	}
	if (!rc) {
		if (EQ(cmd, "restore") && o.state != MAK4_OWNER_LOADED) {
			DIR *dp = opendir(sdir);
			if (dp) {
				struct dirent *de;
				char pfx[64], cand[PATH_MAX];
				size_t pl = (size_t)snprintf(pfx, sizeof(pfx),
				                             "%s-", CFG->rt);
				while ((de = readdir(dp))) {
					size_t dl = strlen(de->d_name);
					int n;
					if (dl <= pl + 6 ||
					    strncmp(de->d_name, pfx, pl) ||
					    strcmp(de->d_name + dl - 6,
					           ".dylib"))
						continue;
					n = snprintf(cand, sizeof(cand),
					             "%s/%s", sdir,
					             de->d_name);
					if (n < 0 ||
					    (size_t)n >= sizeof(cand) ||
					    EQ(cand, sel))
						continue;
					rc = sctl(cand, pid, cmd, arg, rep,
					          sizeof(rep), eb, sizeof(eb));
					if (rc > 0)
						break;
					rc = 0;
					eb[0] = '\0';
				}
				closedir(dp);
			}
			if (rc <= 0 && unsent(&o, nm, cmd, 0, ""))
				return unlink(rec), 1;
		}
		if (!rc) {
			if (EQ(cmd, "set") && need_offer && !offered) {
				char leb[512] = "";
				int lr = mak4_inject_run(pid, sel, "", "", tok,
				                         "", "", 0, NULL, 0,
				                         leb, sizeof(leb));
				if (!lr)
					offered = offer(pid, nm, sel, tok, svc,
					                1);
				if ((rc = sctl(sel, pid, cmd, arg, rep,
				               sizeof(rep), eb, sizeof(eb))) <
				    0)
					goto fail;
				if (!rc &&
				    (lr ? (snprintf(eb, sizeof(eb), "%s", leb),
				           1) :
				          mak4_inject_run(pid, sel, cmd, arg,
				                          tok, "", CFG->ent, 0,
				                          rep, sizeof(rep), eb,
				                          sizeof(eb))))
					goto fail;
			} else if (EQ(cmd, "set") || EQ(cmd, "inspect")) {
				if (mak4_inject_run(pid, sel, cmd, arg, tok,
				                    "", CFG->ent, 0, rep,
				                    sizeof(rep), eb,
				                    sizeof(eb)))
					goto fail;
			} else if (mak4_inject_run(
					   pid, sel, cmd, "", "", "", CFG->ent,
					   EQ(cmd, "refresh"), rep,
					   sizeof(rep), eb, sizeof(eb))) {
				goto fail;
			}
		}
	}
	ok = !strncmp(rep, "PASS:", 5);
	if (ok && (EQ(cmd, "set") || EQ(cmd, "verify"))) {
		if (mak4_owner_write(sdir, &o, sel) < 0) {
			snprintf(eb, sizeof(eb),
			         "cannot record menu owner: %s",
			         strerror(errno));
			goto fail;
		}
	} else if (ok && EQ(cmd, "restore")) {
		unlink(rec);
	}
	return printf("%s [%d]: %s", nm, (int)pid, rep), fflush(stdout), ok;
fail:
	if (unsent(&o, nm, cmd, !strncmp(eb, "runtime unavailable:", 20),
	           eb)) {
		if (EQ(cmd, "restore"))
			unlink(rec);
		return 1;
	}
	if (mak4_owner_wait_exit(pid))
		return printf("%s [%d]: PASS: exited before the runtime "
		              "command.\n",
		              nm, (int)pid),
		       1;
	return fprintf(stderr, "%s [%d]: %s\n", nm, (int)pid, eb), 0;
}

static void
wadd(const struct mak4_owner_app *app, int init)
{
	struct mak4_owner o;
	pid_t pid = app->pid;
	char *nm;
	if (mak4_owner_set_seen(&seen, pid) == 1 &&
	    !(init && getenv("MAK4_MENU_INITIALIZED") &&
	      mak4_owner_read(sdir, CFG->rt, pid, &o) == MAK4_OWNER_LOADED)) {
		nm = copy_string(app->name);
		dispatch_async(wq, ^{
		  apply(pid, nm, "set"), free(nm);
		});
	}
}

int
main(int argc, char **argv)
{
	static const struct {
		const char *v, *c;
		int m;
	} vs[] = { { "on", "set", 3 },          { "off", "restore", 3 },
	           { "status", "verify", 3 },   { "watch", "verify", 1 },
	           { "refresh", "refresh", 2 }, { "inspect", "inspect", 2 } };
	const char *v, *cmd = NULL;
	char src[PATH_MAX], eb[512];
	int st = 1, f, bit = CFG->cap ? 2 : 1;
	size_t i, n;
	if (argc < 3) {
		fprintf(stderr, "usage: %s ROOT %s\n", CFG->rt, CFG->use);
		st = 2;
		goto out;
	}
	for (v = argv[2], i = 0; i < 6; i++)
		if (EQ(v, vs[i].v) && (vs[i].m & bit))
			cmd = vs[i].c;
	if (!cmd)
		DIE("unknown command");
	if (CFG->cap && argc < 4)
		DIE("an explicit status owner is required");
	if (mak4_owner_stage_dylib(argv[1], CFG->st, CFG->rt, CFG->rt, sdir,
	                           sizeof(sdir), src, sizeof(src), libp,
	                           sizeof(libp), NULL, 0, eb, sizeof(eb)))
		DIE("%s", eb);
	if (EQ(v, "on") || EQ(v, "watch") || EQ(v, "inspect")) {
		if (!EQ(v, "inspect") &&
		    mak4_title_copy_style(argv[1], src, sdir,
		                          "/config/menubar.json", "bar.json",
		                          eb, sizeof(eb)))
			DIE("%s", eb);
		if (!(etok = mak4_owner_sandbox_read(sdir, eb, sizeof(eb))))
			DIE("%s", eb);
	}
	if (!CFG->cap && EQ(v, "watch")) {
		if (argc != 3)
			DIE("watch observes all regular GUI app launches; no "
			    "app arguments");
		signal(SIGHUP, SIG_IGN);
		wq = mak4_owner_workq("org.mak4.menu-titles");
		if (mak4_owner_watch(
			    elig, 1,
			    ^(const struct mak4_owner_app *app, int init) {
			      wadd(app, init);
			    },
			    ^(pid_t pid) {
			      if (mak4_owner_set_remove(&seen, pid))
				      dispatch_async(wq, ^{
					char rec[PATH_MAX];
					mak4_inject_forget(pid);
					snprintf(rec, sizeof(rec),
					         "%s/%d.loaded", sdir,
					         (int)pid);
					unlink(rec);
				      });
			    }) < 0)
			DIE("cannot watch menu owners");
		dispatch_async(wq, ^{
		  malloc_zone_pressure_relief(NULL, 0);
		});
		puts("Watching menu owners; no idle polling. Stop this "
		     "watcher before turning titles off.");
		fflush(stdout);
		CFRunLoopPerformBlock(CFRunLoopGetCurrent(),
		                      kCFRunLoopCommonModes, ^{
					mak4_panel_ready();
				      });
		malloc_zone_pressure_relief(NULL, 0);
		CFRunLoopRun(), st = 0;
		goto out;
	}
	if (argc >= 4 && (EQ(argv[3], "--pids") || EQ(argv[3], "--pid"))) {
		if (EQ(argv[3], "--pid") && argc != 5)
			DIE("one PID is required");
		f = mak4_owner_batch(argc - 4, (const char *const *)(argv + 4),
		                     ^int(int pid) {
				       return apply(pid, "App", cmd);
				     });
		st = f < 0 ? fmsg("invalid PID list") : (f ? 1 : 0);
		goto out;
	}
	if (CFG->cap)
		DIE("status runtime requires --pid or --pids");
	f = (int)mak4_owner_run_apps(
		elig, (const char *const *)(argv + 3), (size_t)(argc - 3),
		^int(pid_t p, const char *nm, char **r) {
		  return (void)r, apply(p, nm, cmd);
		},
		&n, NULL);
	if (!n)
		DIE("no matching menu owners");
	printf("%zu apps checked, %d unavailable.\n", n, f), st = f ? 1 : 0;
out:
	return st;
}
