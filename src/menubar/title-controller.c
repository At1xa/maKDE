#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
#include <pthread.h>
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

extern void mkd_owner_relief_sched(void);
extern void mkd_owner_ax_poke(pid_t pid);

static const struct {
	const char *rt, *ent, *st, *use;
	int cap;
} modes[2] = {
	{ "menubar-bar", "mkd_menubar_bar_call", "menu-bar",
	  "on|off|status|watch [--pid PID | --pids PID... | APP...]", 0 },
	{ "menubar-status", "mkd_menubar_status_call", "menu-status",
	  "on|off|status|refresh|inspect (--pid PID | --pids PID... | APP...)",
	  1 },
};
static char libp[PATH_MAX], sdir[PATH_MAX], *etok;
static dispatch_queue_t wq;
static struct mkd_owner_set seen;
static pthread_mutex_t seen_mu = PTHREAD_MUTEX_INITIALIZER;
#define CFG (&modes[MKD_TITLE_MODE])
#define EQ(a, b) (!strcmp((a), (b)))
#define DIE(...)                        \
        do {                            \
                st = fmsg(__VA_ARGS__); \
                goto out;               \
        } while (0)
#define EFAIL(...)                                     \
        do {                                           \
                snprintf(eb, sizeof(eb), __VA_ARGS__); \
                goto fail;                             \
        } while (0)

static int
fmsg(const char *fmt, ...)
{
	va_list ap;
	fprintf(stderr, "%s: ", CFG->rt);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	return 1;
}
static int
sctl(const char *p, pid_t pid, const char *c, const char *a, int live,
     char *rep, size_t rc, char *eb, size_t ec)
{
	CFDataRef resp = NULL;
	int r = mkd_control_send_image(p, pid, c, a, &resp);
	size_t n;
	if (r <= 0) {
		if (live && r == kCFMessagePortIsInvalid)
			return eb && ec ? (eb[0] = '\0', 0) : 0;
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
elig(const struct mkd_owner_app *app)
{
	static struct vec excl;
	static int init;
	if (!init) {
		const char *e = getenv("MKD_MENU_EXCLUDE");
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
	if (*app->bundle_id && mkd_vec_has(&excl, app->bundle_id))
		return 0;
	return (app->policy == 0 || (CFG->cap && app->policy == 1)) &&
	       app->pid > 0 && app->pid != getpid();
}
static int
unsent(struct mkd_owner *o, const char *nm, const char *c, int unl,
       const char *why, char **out)
{
	static const char *const m[4] = {
		NULL, "already using native menu titles.",
		"exited before the runtime command.",
		"native menu actions available through accessibility; "
		"runtime unavailable: "
	};
	enum mkd_owner_verdict v = mkd_owner_unsent(o, c, unl, !CFG->cap);
	if (!v)
		return 0;
	if (out)
		(void)asprintf(out, "%s [%d]: PASS: %s%s\n", nm, o->pid, m[v],
		               v == MKD_OWNER_AX ? why : "");
	else
		printf("%s [%d]: PASS: %s%s\n", nm, o->pid, m[v],
		       v == MKD_OWNER_AX ? why : "");
	return 1;
}
static int
offer(pid_t pid, const char *nm, const char *sp, const char *tok,
      const char *svc, int hc, const char *set_arg, char *out_rep,
      size_t out_sz)
{
	__block int ok = 0;
	kern_return_t kr = mkd_status_offer(
		pid, svc, ^int(mach_port_t pt, mach_port_t tk, int *ow) {
		  char pa[PATH_MAX + 64], rp[4096], e2[512];
		  int r = 0, tr;
		  if (set_arg && *set_arg)
			  snprintf(pa, sizeof(pa), "%u %s", (unsigned)pt,
			           set_arg);
		  else
			  snprintf(pa, sizeof(pa), "%u", (unsigned)pt);
		  if (hc) {
			  r = sctl(sp, pid, "remote-capability", pa, 1, rp,
			           sizeof(rp), NULL, 0);
			  for (tr = 0;
			       r == 1 && strstr(rp, "runtime unloading") &&
			       tr < 8;
			       tr++) {
				  usleep(15000);
				  rp[0] = '\0';
				  r = sctl(sp, pid, "remote-capability", pa, 1,
				           rp, sizeof(rp), NULL, 0);
			  }
		  }
		  if (r < 0)
			  return fprintf(stderr,
			                 "%s [%d]: status capability "
			                 "control: %d\n",
			                 nm, (int)pid, r),
			         r == kCFMessagePortReceiveTimeout ? -1 : 0;
		  if (!r &&
		      mkd_inject_run_with_right(
			      pid, sp, "remote-capability", pa, tok, CFG->ent,
			      tk, pt, ow, rp, sizeof(rp), e2, sizeof(e2)))
			  return fprintf(stderr,
			                 "%s [%d]: status capability: %s\n",
			                 nm, (int)pid, e2),
			         *ow ? -1 : 0;
		  ok = !strncmp(rp, "PASS:", 5);
		  if (ok && out_rep && out_sz)
			  snprintf(out_rep, out_sz, "%s", rp);
		  return ok ? 1 :
		              (fprintf(stderr, "%s [%d]: %s", nm, (int)pid,
		                       rp),
		               set_arg && *set_arg &&
		                               strcmp(rp,
		                                      "ERROR: status "
		                                      "capability "
		                                      "handshake failed.\n") ?
		                       -1 :
		                       0);
		});
	if (kr != KERN_SUCCESS && kr != BOOTSTRAP_UNKNOWN_SERVICE)
		fprintf(stderr, "%s [%d]: status capability offer: %s (%d)\n",
		        nm, (int)pid, mach_error_string(kr), kr);
	return ok;
}
static int
restore_scan(pid_t pid, const char *sel, const char *cmd, const char *arg,
             char *rep, size_t rsz, char *eb, size_t esz)
{
	DIR *dp = opendir(sdir);
	struct dirent *de;
	char pfx[64], cand[PATH_MAX];
	size_t pl;
	int rc = 0;
	if (!dp)
		return 0;
	pl = (size_t)snprintf(pfx, sizeof(pfx), "%s-", CFG->rt);
	while ((de = readdir(dp))) {
		size_t dl = strlen(de->d_name);
		int n;
		if (dl <= pl + 6 || strncmp(de->d_name, pfx, pl) ||
		    strcmp(de->d_name + dl - 6, ".dylib"))
			continue;
		n = snprintf(cand, sizeof(cand), "%s/%s", sdir, de->d_name);
		if (n < 0 || (size_t)n >= sizeof(cand) || EQ(cand, sel))
			continue;
		if ((rc = sctl(cand, pid, cmd, arg, 1, rep, rsz, eb, esz)) > 0)
			break;
		rc = 0;
		eb[0] = '\0';
	}
	closedir(dp);
	return rc;
}
static int
apply(pid_t pid, const char *nm, const char *cmd, char **out)
{
	struct mkd_owner o;
	char rec[PATH_MAX], sel[PATH_MAX], rep[4096] = "", eb[512] = "";
	char svc[256] = "";
	int is_set = EQ(cmd, "set"), is_res = EQ(cmd, "restore");
	const char *arg = is_set ? sdir : "", *tok = etok ? etok : "";
	int rc = 0, ok, need_offer = 0, offered = 0, applied = 0;
	mkd_owner_read(sdir, CFG->rt, pid, &o);
	if (!o.birth && o.state != MKD_OWNER_EXITED)
		EFAIL("cannot identify menu-owner process");
	if (o.state == MKD_OWNER_EXITED && unsent(&o, nm, cmd, 0, "", out))
		return 1;
	snprintf(rec, sizeof(rec), "%s/%d.loaded", sdir, (int)pid);
	if (!CFG->cap && mkd_owner_translated(pid)) {
		if (unsent(&o, nm, cmd, 1, "translated x86_64 app", out)) {
			if (is_res)
				unlink(rec);
			return 1;
		}
		if (out)
			(void)asprintf(out, "%s [%d]: translated x86_64 app\n",
			               nm, (int)pid);
		else
			fprintf(stderr, "%s [%d]: translated x86_64 app\n", nm,
			        (int)pid);
		return 0;
	}
	snprintf(sel, sizeof(sel), "%s",
	         !is_set && !EQ(cmd, "inspect") && *o.runtime ? o.runtime :
	                                                        libp);
	if (is_set && *o.runtime && !EQ(o.runtime, libp)) {
		char orp[256] = "";
		(void)sctl(o.runtime, pid, "restore", "", 0, orp, sizeof(orp),
		           NULL, 0);
	}
	if (CFG->cap && is_set) {
		const char *ch = getenv("MKD_PANEL_CHANNEL");
		snprintf(svc, sizeof(svc),
		         "org.makde.panel.status-control%s%s",
		         ch && *ch ? "." : "", ch && *ch ? ch : "");
		if (!mkd_status_has_host_right(pid, svc)) {
			need_offer = 1;
			if ((offered = offer(pid, nm, sel, tok, svc, 1, arg,
			                     rep, sizeof(rep)))) {
				rc = 1;
				applied = 1;
			}
		} else {
			char vr[4096] = "";
			int vrc, live;
			if ((vrc = sctl(sel, pid, "verify", "", 1, vr,
			                sizeof(vr), eb, sizeof(eb))) < 0)
				goto fail;
			live = (vrc == 1 && !strncmp(vr, "PASS:", 5) &&
			        strstr(vr, "directTransport=1,") &&
			        strstr(vr, "pixelLastResult=0,") &&
			        strstr(vr, "restricted=0,")) ||
			       (!vrc && o.state == MKD_OWNER_LOADED &&
			        EQ(o.runtime, sel));
			if ((need_offer = !live)) {
				if ((offered = offer(pid, nm, sel, tok, svc,
				                     vrc == 1, arg, rep,
				                     sizeof(rep)))) {
					rc = 1;
					applied = 1;
				}
			}
		}
	}
	if (CFG->cap && EQ(cmd, "refresh"))
		mkd_owner_ax_poke(pid);
	if (!applied) {
		int tr;
		rc = sctl(sel, pid, cmd, arg, 1, rep, sizeof(rep), eb,
		          sizeof(eb));
		for (tr = 0; is_set && rc == 1 &&
		             strstr(rep, "runtime unloading") && tr < 8;
		     tr++) {
			usleep(15000);
			rep[0] = '\0';
			eb[0] = '\0';
			rc = sctl(sel, pid, cmd, arg, 1, rep, sizeof(rep), eb,
			          sizeof(eb));
		}
		if (rc < 0)
			goto fail;
	}
	if (CFG->cap && !rc && is_set)
		mkd_owner_ax_poke(pid);
	if (!rc) {
		if (is_res && o.state != MKD_OWNER_LOADED) {
			rc = restore_scan(pid, sel, cmd, arg, rep, sizeof(rep),
			                  eb, sizeof(eb));
			if (rc <= 0 && unsent(&o, nm, cmd, 0, "", out)) {
				unlink(rec);
				return 1;
			}
		}
		if (!rc && is_set && need_offer && !offered) {
			char leb[512] = "";
			int lr = mkd_inject_run(pid, sel, "", "", tok, "", "",
			                        0, NULL, 0, leb, sizeof(leb));
			if (!lr)
				offered = offer(pid, nm, sel, tok, svc, 1,
				                NULL, NULL, 0);
			if ((rc = sctl(sel, pid, cmd, arg, 0, rep, sizeof(rep),
			               eb, sizeof(eb))) < 0)
				goto fail;
			if (!rc && lr)
				EFAIL("%s", leb);
		}
		if (!rc) {
			int si = is_set || EQ(cmd, "inspect");
			if (mkd_inject_run(pid, sel, cmd, si ? arg : "",
			                   si ? tok : "", "", CFG->ent,
			                   EQ(cmd, "refresh"), rep,
			                   sizeof(rep), eb, sizeof(eb)))
				goto fail;
		}
	}
	ok = !strncmp(rep, "PASS:", 5);
	if (ok && (is_set || EQ(cmd, "verify"))) {
		if (mkd_owner_write(sdir, &o, sel) < 0)
			EFAIL("cannot record menu owner: %s", strerror(errno));
	} else if (ok && is_res)
		unlink(rec);
	if (out)
		(void)asprintf(out, "%s [%d]: %s", nm, (int)pid, rep);
	else {
		printf("%s [%d]: %s", nm, (int)pid, rep);
		fflush(stdout);
	}
	return ok;
fail:
	if (unsent(&o, nm, cmd, !strncmp(eb, "runtime unavailable:", 20), eb,
	           out)) {
		if (is_res)
			unlink(rec);
		return 1;
	}
	if (mkd_owner_wait_exit(pid)) {
		if (out)
			(void)asprintf(out,
			               "%s [%d]: PASS: exited before the "
			               "runtime command.\n",
			               nm, (int)pid);
		else
			printf("%s [%d]: PASS: exited before the runtime "
			       "command.\n",
			       nm, (int)pid);
		return 1;
	}
	if (out)
		(void)asprintf(out, "%s [%d]: %s\n", nm, (int)pid, eb);
	else
		fprintf(stderr, "%s [%d]: %s\n", nm, (int)pid, eb);
	return 0;
}
static void
wadd(const struct mkd_owner_app *app, int init)
{
	struct mkd_owner o;
	pid_t pid = app->pid;
	char *nm;
	int fresh;
	pthread_mutex_lock(&seen_mu);
	fresh = mkd_owner_set_seen(&seen, pid) == 1;
	pthread_mutex_unlock(&seen_mu);
	if (fresh &&
	    !(init && getenv("MKD_MENU_INITIALIZED") &&
	      mkd_owner_read(sdir, CFG->rt, pid, &o) == MKD_OWNER_LOADED)) {
		nm = copy_string(app->name);
		dispatch_async(wq, ^{
		  apply(pid, nm, "set", NULL), free(nm),
			  mkd_owner_relief_sched();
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
	if (CFG->cap)
		pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	if (argc < 3) {
		fprintf(stderr, "usage: %s ROOT %s\n", CFG->rt, CFG->use);
		return 2;
	}
	for (v = argv[2], i = 0; i < 6; i++)
		if (EQ(v, vs[i].v) && (vs[i].m & bit))
			cmd = vs[i].c;
	if (!cmd)
		DIE("unknown command");
	if (CFG->cap && argc < 4)
		DIE("an explicit status owner is required");
	if (mkd_owner_stage_dylib(argv[1], CFG->st, CFG->rt, CFG->rt, sdir,
	                           sizeof(sdir), src, sizeof(src), libp,
	                           sizeof(libp), NULL, 0, eb, sizeof(eb)))
		DIE("%s", eb);
	if (EQ(v, "on") || EQ(v, "watch") || EQ(v, "inspect")) {
		if (!EQ(v, "inspect") &&
		    mkd_title_copy_style(argv[1], src, sdir,
		                          "/config/menubar.json", "bar.json",
		                          eb, sizeof(eb)))
			DIE("%s", eb);
		if (!(etok = mkd_owner_sandbox_read(sdir, eb, sizeof(eb))))
			DIE("%s", eb);
	}
	if (!CFG->cap && EQ(v, "watch")) {
		const char *do_apply = getenv("MKD_MENU_APPLY");
		int init_apply = do_apply && EQ(do_apply, "1");
		CFMessagePortRef wport = NULL;
		char wsvc[96];
		CFStringRef wname;
		if (argc != 3)
			DIE("watch observes all regular GUI app launches; no "
			    "app arguments");
		signal(SIGHUP, SIG_IGN);
		snprintf(wsvc, sizeof(wsvc), "org.makde.menubar-bar.%u",
		         (unsigned)getuid());
		if ((wname = CFStringCreateWithCString(
			     NULL, wsvc, kCFStringEncodingUTF8))) {
			wport = CFMessagePortCreateLocal(NULL, wname, NULL,
			                                 NULL, NULL);
			CFRelease(wname);
		}
		(void)wport;
		wq = mkd_owner_workq("org.makde.menu-titles");
		if (mkd_owner_watch(
			    elig,
			    init_apply                     ? 0 :
			    getenv("MKD_MENU_INITIALIZED") ? 2 :
							     1,
			    ^(const struct mkd_owner_app *app, int init) {
			      wadd(app, init);
			    },
			    ^(pid_t pid) {
			      int had;
			      pthread_mutex_lock(&seen_mu);
			      had = mkd_owner_set_remove(&seen, pid);
			      pthread_mutex_unlock(&seen_mu);
			      if (had)
				      dispatch_async(wq, ^{
					char rec[PATH_MAX];
					mkd_inject_forget(pid);
					snprintf(rec, sizeof(rec),
					         "%s/%d.loaded", sdir,
					         (int)pid);
					unlink(rec);
				      });
			    }) < 0)
			DIE("cannot watch menu owners");
		if (init_apply) {
			const char *aout = getenv("MKD_MENU_APPLY_OUT");
			char *rep = NULL;
			FILE *af = NULL;
			f = (int)mkd_owner_run_apps(
				elig, NULL, 0,
				^int(pid_t p, const char *nm, char **r) {
				  pthread_mutex_lock(&seen_mu);
				  mkd_owner_set_seen(&seen, p);
				  pthread_mutex_unlock(&seen_mu);
				  return apply(p, nm, "set", r);
				},
				&n, &rep);
			if (aout && *aout)
				af = fopen(aout, "w");
			if (af) {
				if (rep)
					fputs(rep, af);
				fprintf(af,
				        "%zu apps checked, %d unavailable.\n",
				        n, f);
				fclose(af);
			} else {
				if (rep)
					fputs(rep, f ? stderr : stdout);
				printf("%zu apps checked, %d unavailable.\n",
				       n, f);
				fflush(stdout);
			}
			free(rep);
			if (!n)
				DIE("no matching menu owners");
			if (f) {
				st = 1;
				goto out;
			}
		}
		dispatch_async(wq, ^{
		  mkd_owner_relief_sched();
		});
		puts("Watching menu owners; no idle polling. Stop this "
		     "watcher before turning titles off.");
		fflush(stdout);
		CFRunLoopPerformBlock(CFRunLoopGetCurrent(),
		                      kCFRunLoopCommonModes, ^{
					mkd_panel_ready();
				      });
		mkd_owner_relief_sched();
		CFRunLoopRun();
		st = 0;
		goto out;
	}
	if (argc >= 4 && (EQ(argv[3], "--pids") || EQ(argv[3], "--pid"))) {
		if (EQ(argv[3], "--pid") && argc != 5)
			DIE("one PID is required");
		f = mkd_owner_batch(argc - 4, (const char *const *)(argv + 4),
		                    ^int(int pid) {
				      return apply(pid, "App", cmd, NULL);
				    });
		st = f < 0 ? fmsg("invalid PID list") : (f ? 1 : 0);
		goto out;
	}
	if (CFG->cap)
		DIE("status runtime requires --pid or --pids");
	f = (int)mkd_owner_run_apps(
		elig, (const char *const *)(argv + 3), (size_t)(argc - 3),
		^int(pid_t p, const char *nm, char **r) {
		  return (void)r, apply(p, nm, cmd, NULL);
		},
		&n, NULL);
	if (!n)
		DIE("no matching menu owners");
	printf("%zu apps checked, %d unavailable.\n", n, f), st = f ? 1 : 0;
out:
	return st;
}
