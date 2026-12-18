#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <mach/mach.h>
#include <pthread.h>
#include <servers/bootstrap.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../inject/api.h"
#include "../util.h"
#include "menubar-ipc.h"
#include "owner-ctl.h"

extern void mkd_owner_ax_poke(pid_t pid);

static const char rt_name[] = "menubar-status";
static const char rt_entry[] = "mkd_menubar_status_call";
static const char rt_state[] = "menu-status";
static char libp[PATH_MAX], sdir[PATH_MAX], *etok;

static int
fmsg(const char *fmt, ...)
{
	va_list ap;
	fprintf(stderr, "%s: ", rt_name);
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
unsent(struct mkd_owner *o, const char *nm, const char *c, int unl,
       const char *why)
{
	static const char *const m[4] = {
		NULL, "already using native menu titles.",
		"exited before the runtime command.",
		"native menu actions available through accessibility; "
		"runtime unavailable: "
	};
	enum mkd_owner_verdict v = mkd_owner_unsent(o, c, unl, 0);
	if (!v)
		return 0;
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
			      pid, sp, "remote-capability", pa, tok, rt_entry,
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
	pl = (size_t)snprintf(pfx, sizeof(pfx), "%s-", rt_name);
	while ((de = readdir(dp))) {
		size_t dl = strlen(de->d_name);
		int n;
		if (dl <= pl + 6 || strncmp(de->d_name, pfx, pl) ||
		    strcmp(de->d_name + dl - 6, ".dylib"))
			continue;
		n = snprintf(cand, sizeof(cand), "%s/%s", sdir, de->d_name);
		if (n < 0 || (size_t)n >= sizeof(cand) || !strcmp(cand, sel))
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
apply(pid_t pid, const char *nm, const char *cmd)
{
	struct mkd_owner o;
	char rec[PATH_MAX], sel[PATH_MAX], rep[4096] = "", eb[512] = "";
	char svc[256] = "";
	int is_set = !strcmp(cmd, "set"), is_res = !strcmp(cmd, "restore");
	int is_ref = !strcmp(cmd, "refresh"), is_ins = !strcmp(cmd, "inspect");
	const char *arg = is_set ? sdir : "", *tok = etok ? etok : "";
	int rc = 0, ok, need_offer = 0, offered = 0, applied = 0;

	mkd_owner_read(sdir, rt_name, pid, &o);
	if (!o.birth && o.state != MKD_OWNER_EXITED) {
		snprintf(eb, sizeof(eb), "cannot identify menu-owner process");
		goto fail;
	}
	if (o.state == MKD_OWNER_EXITED && unsent(&o, nm, cmd, 0, ""))
		return 1;
	snprintf(rec, sizeof(rec), "%s/%d.loaded", sdir, (int)pid);
	snprintf(sel, sizeof(sel), "%s",
	         !is_set && !is_ins && *o.runtime ? o.runtime : libp);
	if (is_set && *o.runtime && strcmp(o.runtime, libp) != 0) {
		char orp[256] = "";
		(void)sctl(o.runtime, pid, "restore", "", 0, orp, sizeof(orp),
		           NULL, 0);
	}
	if (is_set) {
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
			        !strcmp(o.runtime, sel));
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
	if (is_ref)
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
	if (!rc && is_set)
		mkd_owner_ax_poke(pid);
	if (!rc) {
		if (is_res && o.state != MKD_OWNER_LOADED) {
			rc = restore_scan(pid, sel, cmd, arg, rep, sizeof(rep),
			                  eb, sizeof(eb));
			if (rc <= 0 && unsent(&o, nm, cmd, 0, "")) {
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
			if (!rc && lr) {
				snprintf(eb, sizeof(eb), "%s", leb);
				goto fail;
			}
		}
		if (!rc) {
			int si = is_set || is_ins;
			if (mkd_inject_run(pid, sel, cmd, si ? arg : "",
			                   si ? tok : "", "", rt_entry, is_ref,
			                   rep, sizeof(rep), eb, sizeof(eb)))
				goto fail;
		}
	}
	ok = !strncmp(rep, "PASS:", 5);
	if (ok && (is_set || !strcmp(cmd, "verify"))) {
		if (mkd_owner_write(sdir, &o, sel) < 0) {
			snprintf(eb, sizeof(eb),
			         "cannot record menu owner: %s",
			         strerror(errno));
			goto fail;
		}
	} else if (ok && is_res)
		unlink(rec);
	printf("%s [%d]: %s", nm, (int)pid, rep);
	fflush(stdout);
	return ok;
fail:
	if (unsent(&o, nm, cmd, !strncmp(eb, "runtime unavailable:", 20),
	           eb)) {
		if (is_res)
			unlink(rec);
		return 1;
	}
	if (mkd_owner_wait_exit(pid)) {
		printf("%s [%d]: PASS: exited before the runtime command.\n",
		       nm, (int)pid);
		return 1;
	}
	fprintf(stderr, "%s [%d]: %s\n", nm, (int)pid, eb);
	return 0;
}

int
main(int argc, char **argv)
{
	static const struct {
		const char *v, *c;
	} vs[5] = { { "on", "set" },
	            { "off", "restore" },
	            { "status", "verify" },
	            { "refresh", "refresh" },
	            { "inspect", "inspect" } };
	const char *v, *cmd = NULL;
	char src[PATH_MAX], eb[512];
	int f;
	size_t i;

	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	if (argc < 3) {
		fprintf(stderr,
		        "usage: %s ROOT on|off|status|refresh|inspect "
		        "(--pid PID | --pids PID...)\n",
		        rt_name);
		return 2;
	}
	for (v = argv[2], i = 0; i < 5; i++)
		if (!strcmp(v, vs[i].v))
			cmd = vs[i].c;
	if (!cmd)
		return fmsg("unknown command");
	if (argc < 4)
		return fmsg("an explicit status owner is required");
	if (mkd_owner_stage_dylib(argv[1], rt_state, rt_name, rt_name, sdir,
	                          sizeof(sdir), src, sizeof(src), libp,
	                          sizeof(libp), NULL, 0, eb, sizeof(eb)))
		return fmsg("%s", eb);
	if (!strcmp(v, "on") || !strcmp(v, "inspect")) {
		if (!strcmp(v, "on") &&
		    mkd_title_copy_style(argv[1], src, sdir,
		                         "/config/menubar.json", "bar.json",
		                         eb, sizeof(eb)))
			return fmsg("%s", eb);
		if (!(etok = mkd_owner_sandbox_read(sdir, eb, sizeof(eb))))
			return fmsg("%s", eb);
	}
	if (strcmp(argv[3], "--pids") != 0 && strcmp(argv[3], "--pid") != 0)
		return fmsg("status runtime requires --pid or --pids");
	if (!strcmp(argv[3], "--pid") && argc != 5)
		return fmsg("one PID is required");
	f = mkd_owner_batch(argc - 4, (const char *const *)(argv + 4),
	                    ^int(int pid) {
			      return apply(pid, "App", cmd);
			    });
	return f < 0 ? fmsg("invalid PID list") : (f ? 1 : 0);
}
