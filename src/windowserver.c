/* mak4-windowserver: stage and run commands in WindowServer/WindowManager. */
#include <sys/event.h>
#include <sys/stat.h>
#include <CommonCrypto/CommonDigest.h>
#include <copyfile.h>
#include <ctype.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "util.h"
#include "digest.h"
#define PM PATH_MAX
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define S(a, b) (!strcmp((a), (b)))
#define P mak4_starts
#define SS strstr
#define AV(...) ((char *[]){ __VA_ARGS__, NULL })
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define D(c, ...) W(c, die(__VA_ARGS__))
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define DEST "/Library/GPUBundles/poc-menubar"
#define WD "/Library/Apple/usr/lib/mak4"
#define DP DEST "/panel"
#define SP(b, ...) snprintf((b), PM, __VA_ARGS__)
#define PF(b, ...) (SP((b), __VA_ARGS__), (b))
#define SIB(b, n, o) SP(o, "%.*s/%s", (int)(strrchr(b, '/') - (b)), b, n)
#define RES(c)                                                        \
        (S(c, "restore") || S(c, OU "-restore") || S(c, KW "-off") || \
         S(c, STY "-restore"))
#define MKR(p)                                                             \
        D((mkdir(p, 0755) < 0 && errno != EEXIST) || chown(p, 0, 0) < 0 || \
                  chmod(p, 0755) < 0,                                      \
          "install %s:", p)
#define OVD(rt, b) (SIB(rt, "overview-wallpaper.dylib", b), (b))
#define WT write_text
#define AX(p) access((p), F_OK)
#define RL(p) mak4_read_line((p), 1)
#define PN mak4_process_named
#define SN snprintf
#define UL unlink
#define F1 fail1
#define RP report
#define WS "WindowServer"
#define KW "kawase"
#define OU "outputs"
#define STY "style"
#define FD mak4_file_digest
#define RM mak4_remove_tree
#define LDF(i, t)                                               \
        (ld = record_for_pid(PF(pc, "%s/loaded", sd[i][0]), t), \
         ld && *ld && !AX(ld) ? ld : (free(ld), (char *)0))
static const char lls[] =
	"settings set symbols.enable-lldb-index-cache true\nsettings set "
	"symbols.enable-external-lookup false\nsettings set target.preload-"
	"symbols false\nsettings set target.memory-module-load-level minimal\n"
	"process attach --pid %d\nthread select 1\nscript o=lldb."
	"SBExpressionOptions(); o.SetTrapExceptions(False); o."
	"SetTryAllThreads(False); o.SetTimeoutInMicroSeconds(10000000); print("
	"lldb.frame.EvaluateExpression('((int(*)(const char*,const char*,"
	"const char*))(void*)dlsym((void*)dlopen(\"%s\",2),\"menubar_run\"))"
	"(\"%s\",\"%s\",\"%s\")', o))\nprocess detach\nquit\n";
static const char *sd[2][2] = { { DEST, "runtime" }, { WD, "overview" } };
char *argv0 = "mak4-windowserver";
static pid_t ws;
static const char *report;
static char injector[PM];
static void
write_text(const char *p, const char *t)
{
	D(mak4_write_text(p, t) < 0, "write %s:", p);
}
static void
awt(const char *p, const char *t)
{
	char tm[PM];
	WT(PF(tm, "%s.tmp", p), t), D(rename(tm, p) < 0, "rename %s:", p);
}
static int
fail1(const char *m)
{
	FILE *f = fopen(RP, "w");
	return W(f, (fprintf(f, "ERROR: %s\n", m), fclose(f))), 1;
}
static int
rhead(const char *p, char *b, size_t n)
{
	FILE *f = fopen(p, "r");
	size_t r;
	return f ? (r = fread(b, 1, n - 1, f), fclose(f), b[r] = 0, (int)r) :
	           (b[0] = 0, -1);
}
static int
herr(const char *p)
{
	char *t = read_text(p);
	int bad = !t || P(t, "ERROR:") || SS(t, "\nERROR:");
	return free(t), bad;
}
static void
cpr(const char *s, const char *d, mode_t m)
{
	char t[PM];
	int i = open(s, O_RDONLY), o;
	D(i < 0, "open %s:", s), UL(PF(t, "%s.tmp", d));
	o = open(t, O_WRONLY | O_CREAT | O_EXCL, m);
	D(o < 0 || fcopyfile(i, o, 0, COPYFILE_DATA) < 0 ||
	          fchown(o, 0, 0) < 0 || fchmod(o, m) < 0 || close(o) < 0,
	  "install %s:", d);
	close(i), D(rename(t, d) < 0, "rename %s:", d);
}
static void
stg(int oi, const char *s, char o[PM])
{
	char h[65];
	MKR(sd[oi][0]), D(FD(s, MAK4_SHA256, h) < 0, "hash %s:", s);
	W(AX(PF(o, "%s/%s-%.16s.dylib", sd[oi][0], sd[oi][1], h)) < 0,
	  cpr(s, o, 0755));
}
static void
walk(const char *s, const char *d, const char *rel, CC_SHA256_CTX *c)
{
	char ps[PM], pd[PM], fh[65], *nm;
	struct stat st;
	struct vec v = { 0 };
	struct dirent *e;
	DIR *dr;
	size_t i;
	int id;
	W(!c, MKR(d)), D(!(dr = opendir(s)), "open %s:", s);
	while ((e = readdir(dr)))
		nm = e->d_name,
		W(*nm != '.' || (!c && !S(nm, ".") && !S(nm, "..")),
		  vpush(&v, nm));
	closedir(dr);
	W(c && v.n > 1, qsort(v.v, v.n, sizeof(*v.v), mak4_name_cmp));
	for (i = 0; i < v.n; i++) {
		D(stat(PF(ps, "%s/%s", s, v.v[i]), &st) < 0, "stat %s:", ps);
		id = S_ISDIR(st.st_mode);
		I(!c, SP(pd, "%s/%s", d, v.v[i]);
		  id ? walk(ps, pd, "", 0) : cpr(ps, pd, 0644); continue);
		SP(pd, "%s%s%s", rel, *rel ? "/" : "", v.v[i]);
		CC_SHA256_Update(c, pd, (CC_LONG)strlen(pd) + 1);
		CC_SHA256_Update(c, id ? "D" : "F", 1);
		I(id, walk(ps, 0, pd, c); continue);
		D(FD(ps, MAK4_SHA256, fh) < 0, "read %s:", ps);
		CC_SHA256_Update(c, fh, 64);
	}
	vfree(&v);
}
static int
spio(char *const av[], const char *o, const char *e)
{
	int f = O_WRONLY | O_CREAT | O_TRUNC, of = MAK4_FD_INHERIT, ef = of, r,
	    p;
	I(o && (of = open(o, f, 0644)) < 0, return 127);
	I(o && (ef = e ? open(e, f, 0644) : of) < 0, return close(of), 127);
	p = mak4_spawn(av, of, ef, 0);
	W(of >= 0, close(of)), W(ef >= 0 && ef != of, close(ef));
	return p < 0 || (r = mak4_wait(p, 0)) < 0 ? 127 : r;
}
static int
sreq(const char *dy, const char *cmd)
{
	static unsigned seq;
	char req[PM], ack[PM], dir[PM], txt[PM + 1280];
	const char *sl = strrchr(RP, '/');
	struct kevent ev;
	struct timespec ts;
	uint64_t t0 = mak4_now_ms(), ps, lim, rem;
	int ok = 0, acked = 0, kq = -1, dfd;
	SP(req, "%.*s.request", (int)(strlen(dy) - 6), dy);
	SP(ack, "%s.ack", RP), UL(RP), UL(ack);
	SN(txt, sizeof(txt), "%d.%llu.%u\n%s\n%s\n", (int)getpid(),
	   (unsigned long long)t0, ++seq, cmd, RP);
	awt(req, txt);
	I(!AX(RP), return UL(req), UL(ack), 0);
	SN(dir, PM, "%.*s", sl ? (sl == RP ? 1 : (int)(sl - RP)) : 1,
	   sl ? RP : ".");
	if ((dfd = open(dir, O_EVTONLY | O_CLOEXEC)) >= 0 &&
	    (kq = kqueue()) >= 0) {
		EV_SET(&ev, (uintptr_t)dfd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
		       NOTE_WRITE, 0, NULL);
		W(kevent(kq, &ev, 1, NULL, 0, NULL) < 0, (close(kq), kq = -1));
	}
	for (;;) {
		I(!AX(RP), ok = 1; break);
		W(!acked && !AX(ack), acked = 1);
		ps = mak4_now_ms() - t0, lim = acked ? 60000 : 1000;
		I(ps >= lim || kq < 0, break);
		rem = lim - ps;
		ts = (struct timespec){ (time_t)(rem / 1000),
		                        (long)((rem % 1000) * 1000000) };
		I(kevent(kq, NULL, 0, &ev, 1, &ts) < 0 && errno != EINTR,
		  break);
	}
	return W(kq >= 0, close(kq)), W(dfd >= 0, close(dfd)), UL(req),
	       UL(ack), ok ? 0 : -1;
}
static int
run_ws(const char *dy, const char *cmd, const char *ld)
{
	const char *m = getenv("MAK4_INJECTOR");
	char pid[16], log[PM], lb[256], msg[320],
		tmp[] = "/tmp/poc-menubar-lldb.XXXXXX";
	FILE *fp;
	int fd;
	I(ld && S(dy, ld) && !sreq(dy, cmd), return herr(RP));
	SP(log, "%s.log", RP);
	if (!m || S(m, "native")) {
		SN(pid, 16, "%d", (int)ws);
		if (spio(AV(injector, pid, (char *)dy), log, 0))
			return rhead(log, lb, 256),
			       SN(msg, 320, "native " WS " loading failed%s%s",
			          *lb ? ": " : "; see the loader log.", lb),
			       F1(msg);
		if (sreq(dy, cmd) < 0 &&
		    (spio(AV(injector, "--call", "--existing", pid, (char *)dy,
		             "mak4_menubar_rearm", "rearm"),
		          log, 0) ||
		     sreq(dy, cmd) < 0))
			return F1(WS " did not answer its request channel.");
	} else if (S(m, "lldb")) {
		UL(RP), D((fd = mkstemp(tmp)) < 0 || !(fp = fdopen(fd, "w")),
		          "mkstemp:");
		fprintf(fp, lls, (int)ws, dy, cmd, DP, RP);
		D(fclose(fp), "write %s:", tmp);
		spio(AV("/usr/bin/xcrun", "lldb", "-x", "-b", "-s", tmp), log,
		     0);
		UL(tmp), chmod(log, 0644);
	} else
		return F1("MAK4_INJECTOR must be native or lldb."), 2;
	return AX(RP) < 0 ?
	               F1("the runtime did not report; see the LLDB log.") :
	               herr(RP);
}
static char *
record_for_pid(const char *p, pid_t t)
{
	char *l = t ? RL(p) : 0, *e, *r = 0;
	I(!l, return 0);
	W(strtol(l, &e, 10) == t && e != l && *e == ' ',
	  r = copy_string(e + 1));
	return free(l), r;
}
static void
record(const char *c)
{
	char t[1024];
	SN(t, sizeof(t), "%d %s\n", (int)ws, c);
	P(c, KW "-on") || P(c, KW "-passive") ?
		WT(DEST "/" KW, t) :
		W(S(c, KW "-off"), UL(DEST "/" KW));
	P(c, OU "-retire") ?
		WT(DEST "/" OU, t) :
		W(S(c, OU "-restore") || S(c, "restore"), UL(DEST "/" OU));
	P(c, STY "-set ") ? WT(DEST "/" STY, t) :
			    W(S(c, STY "-restore") || S(c, "restore") ||
			              P(c, OU "-retire "),
			      UL(DEST "/" STY));
}
static void
sdy(int oi, pid_t p0, const char *kp)
{
	const char *dr = sd[oi][0], *b = kp ? strrchr(kp, '/') : 0, *q;
	char p[PM], tx[PM + 32], *n;
	size_t st = 0;
	struct dirent *e;
	DIR *d;
	I(p0 > 0 && kp, SN(tx, sizeof(tx), "%d %s\n", (int)p0, kp);
	  awt(PF(p, "%s/loaded", dr), tx));
	I(!(d = opendir(dr)), return);
	b = b ? b + 1 : kp;
	W(b, st = (q = strrchr(b, '.')) ? (size_t)(q - b) : strlen(b));
	while ((e = readdir(d))) {
		n = e->d_name, q = strrchr(n, '.');
		W(*n != '.' && q && (!oi || P(n, "overview-")) &&
		          (S(q, ".dylib") || (!oi && S(q, ".request"))) &&
		          (!b || (size_t)(q - n) != st || strncmp(n, b, st)),
		  UL(PF(p, "%s/%s", dr, n)));
	}
	closedir(d);
}
static int
replace(const char *cmd, const char *as, const char *cur, const char *ld)
{
	struct stat sa, sb;
	CC_SHA256_CTX ctx;
	unsigned char dg[32];
	char h[65], stp[80], *bl = record_for_pid(DEST "/" KW, ws),
			     *ou = record_for_pid(DEST "/" OU, ws),
			     *sy = record_for_pid(DEST "/" STY, ws);
	int st;
	RM(DEST "/oxygen", 1);
	if (as && *as && !stat(as, &sa) && S_ISDIR(sa.st_mode) &&
	    (stat(DP, &sb) || sa.st_dev != sb.st_dev ||
	     sa.st_ino != sb.st_ino)) {
		CC_SHA256_Init(&ctx), walk(as, 0, "", &ctx);
		CC_SHA256_Final(dg, &ctx), mak4_digest_hex(dg, 32, h);
		if (AX(DP) || rhead(DEST "/panel.stamp", stp, 80) < 64 ||
		    strncmp(stp, h, 64))
			RM(DP, 1), walk(as, DP, "", 0),
				WT(DEST "/panel.stamp", h);
	}
	if (ld && !S(ld, cur)) {
		if (run_ws(ld, "retire", ld))
			run_ws(ld, "restore", ld), run_ws(ld, KW "-off", ld),
				run_ws(ld, OU "-restore", ld),
				run_ws(ld, STY "-restore", ld);
		W(bl && !P(cmd, KW "-on") && !P(cmd, KW "-passive") &&
		          !run_ws(cur, bl, ld),
		  ld = cur);
		W(ou && !P(cmd, OU "-retire ") && !RES(cmd) &&
		          !run_ws(cur, ou, ld),
		  ld = cur);
		W(sy && !P(cmd, STY "-set ") && !P(cmd, OU "-retire ") &&
		          !RES(cmd) && !run_ws(cur, sy, ld),
		  ld = cur);
	}
	free(bl), free(ou), free(sy), st = run_ws(cur, cmd, ld);
	return W(!st, record(cmd)), sdy(0, st ? 0 : ws, cur), st;
}
static int
ovc(pid_t t, const char *dy, const char *vb, const char *arg, char *r,
    size_t n, int allow_s2)
{
	char pid[32], out[PM], log[PM], msg[512], *e;
	int st, k;
	if (!vb) {
		I((st = ovc(t, dy, "status", 0, r, n, allow_s2)) ||
		          P(r, "PASS:"),
		  return st);
		return (st = ovc(t, dy, "activate", 0, r, n, allow_s2)) ? st :
		       P(r, "PASS:")                                    ? 0 :
		                                                          -3;
	}
	W(r && n, r[0] = 0), SN(pid, 32, "%d", (int)t);
	SP(out, "%s.overview.out", RP), SP(log, "%s.overview.log", RP),
		UL(out);
	if (!spio(AV(injector, "--call", "--existing", pid, (char *)dy,
	             "mak4_overview_call", (char *)vb, (char *)arg),
	          out, log)) {
		k = rhead(out, r, n), UL(out);
		I(k <= 0, return F1("overview runtime returned no output"));
		W(r[k - 1] != '\n' && (size_t)k + 1 < n,
		  (r[k] = '\n', r[k + 1] = 0));
		return 0;
	}
	UL(out), e = RL(log), st = e && SS(e, "runtime unavailable:") ? -1 : 1;
	W(allow_s2 && st == 1 && e && SS(e, "native worker failed at stage 2"),
	  st = -2);
	W(st == 1,
	  (SN(msg, 512, "overview runtime call failed%s%s",
	      e && *e ? ": " : "; see the overview log", e && *e ? e : ""),
	   F1(msg)));
	return free(e), st;
}
static void
wait_unload(void)
{
	dispatch_semaphore_t s = dispatch_semaphore_create(0);
	W(s, (dispatch_semaphore_wait(
		      s, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC)),
	      dispatch_release(s)));
}
static int
load_wallpaper_into(const char *s, char *o, size_t n)
{
	char c[PM], r[4096], pid[32], log[PM], pc[PM], *ld;
	int rc, tr, sm, t = PN("WindowManager");
	I(!t, return F1("the wallpaper owner is not running"));
	I(access(s, R_OK), return F1("the wallpaper runtime is missing"));
	stg(1, s, c), SN(pid, 32, "%d", (int)t),
		SP(log, "%s.overview.log", RP);
	if ((ld = LDF(1, t))) {
		sm = S(ld, c),
		rc = ovc(t, ld, sm ? 0 : "restore", 0, r, 4096, 1), free(ld);
		I(sm && !rc, sdy(1, t, c); W(o && n, SN(o, n, "%s", r));
		  return 0);
		I((rc == -3 || P(r, "ERROR:")) &&
		          !SS(r, "Overview runtime unloading"),
		  return WT(RP, r), 1);
		I(rc > 0, return 1);
		W(rc == -3, wait_unload());
	}
	for (tr = 0;; tr++) {
		I(spio(AV(injector, pid, c), log, 0),
		  return F1("wallpaper runtime loading failed; see the "
		            "overview log"));
		sdy(1, t, c);
		I(!o || !n || !(rc = ovc(t, c, 0, 0, o, n, 0)), return 0);
		I(!tr && (rc == -1 ||
		          (rc == -3 && SS(o, "Overview runtime unloading"))),
		  wait_unload();
		  continue);
		return rc == -3 ? WT(RP, o) :
		                  W(rc == -1,
		                    F1("wallpaper runtime did not remain "
		                       "loaded")),
		       1;
	}
}
static int
cn(const char *s, const char *m)
{
	int d;
	for (; *m; m += 2) {
		for (d = 0; *s >= '0' && *s <= '9'; d++, s++)
			;
		I(d < *m - 48 || d > m[1] - 48 || (m[2] && *s++ != ' '),
		  return 0);
	}
	return !*s;
}
static int
valid_json_obj(const char *s)
{
	const char *p = s;
	int depth = 0, ins = 0, esc = 0, closed = 0;
	size_t n = 0;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p != '{')
		return 0;
	for (; *p; p++, n++) {
		unsigned char c = (unsigned char)*p;
		if (n >= 900u || (c < 0x20u && c != '\t'))
			return 0;
		if (closed) {
			if (c != ' ' && c != '\t')
				return 0;
			continue;
		}
		if (ins) {
			if (esc)
				esc = 0;
			else if (c == '\\')
				esc = 1;
			else if (c == '"')
				ins = 0;
			continue;
		}
		if (c == '"')
			ins = 1;
		else if (c == '{' || c == '[') {
			if (++depth > 16)
				return 0;
		} else if (c == '}' || c == ']') {
			if (--depth < 0)
				return 0;
			if (!depth) {
				if (c != '}')
					return 0;
				closed = 1;
			}
		}
	}
	return closed && !ins && !esc && !depth;
}
static int
valid_cmd(const char *c)
{
	static const char vb[] =
		" overview-load overview-unload overview-status "
		"overview-tiling-status retire outputs-restore outputs-status "
		"outputs-trace track-status kawase-on kawase-passive "
		"kawase-off kawase-status kawase-trace "
		"style-restore style-status ";
	char q[64];
	const char *a;
	return (!strchr(c, ' ') && SN(q, 64, " %s ", c) < 64 && SS(vb, q)) ||
	       ((P(c, KW "-on ") || P(c, KW "-passive ")) &&
	        (a = strchr(c, ' ') + 1,
	         cn(a, "1215121515") || cn(a, "123312"))) ||
	       (P(c, OU "-retire ") &&
	        (cn(c + 15, "131313131315151:") ||
	         cn(c + 15, "13131313131515") || cn(c + 15, "13131313"))) ||
	       (P(c, STY "-set ") && valid_json_obj(c + 10)) ||
	       (P(c, "overview-tiling ") &&
	        (cn(c + 16, "131311") || cn(c + 16, "1313")));
}
static int
run_one(const char *c, const char *rt, const char *as, int skip_ov)
{
	char cur[PM], pc[PM], r[4096], *ld;
	int st = 1, u, t, tl;
	if (P(c, "overview-")) {
		if (S(c, "overview-load")) {
			r[0] = 0;
			I(load_wallpaper_into(OVD(rt, cur), r, 4096),
			  return 1);
			return WT(RP,
			          *r ? r :
			               "PASS: wallpaper runtime loaded.\n"),
			       herr(RP);
		}
		tl = P(c, "overview-tiling "), u = c[9] == 'u';
		I(tl && load_wallpaper_into(OVD(rt, cur), 0, 0), return 1);
		t = PN("WindowManager");
		if ((ld = LDF(1, t))) {
			const char *ov = tl          ? "tiling" :
			                 u           ? "restore" :
			                 c[9] == 't' ? "tiling-status" :
			                               "status";
			st = ovc(t, ld, ov, tl ? c + 16 : 0, r, 4096, 0),
			free(ld);
			I(!st, WT(RP, r); I((st = herr(RP)) || !u, return st));
			I(tl || (st && st != -1), return 1);
			W(st == -1 && !u, UL(WD "/loaded"));
		} else if (tl)
			return F1("overview runtime is not loaded");
		I(u, UL(WD "/loaded"); sdy(1, 0, 0); I(ld && !st, return 0));
		return WT(RP, "HALT: Overview native fade (runtime not "
		              "loaded).\n"),
		       0;
	}
	I(AX(rt) < 0 ||
	          (!(RES(c) || S(c, "retire") || mak4_ends(c, "-status", 0) ||
	             mak4_ends(c, "-trace", 0)) &&
	           AX(PF(pc, "%s/pieces.tsv", as)) < 0),
	  return fputs("Runtime or panel pieces missing.\n", stderr), 1);
	I(!ws && !(ws = PN(WS)), return fputs(WS " is not running.\n", stderr),
	  1);
	stg(0, rt, cur), MKR(DP), ld = LDF(0, ws);
	if (((P(c, OU "-") && !S(c, OU "-restore")) || P(c, "track-") ||
	     (P(c, KW "-") && !S(c, KW "-off")) ||
	     (P(c, STY "-") && !S(c, STY "-restore"))) &&
	    (!ld || !S(ld, cur)))
		st = replace(c, as, cur, ld), free(ld);
	else if (!ld)
		return RES(c) ? (WT(RP,
		                    "PASS: Apple's menu bar (the standalone "
		                    "bar runtime is not loaded).\n"),
		                 0) :
		                F1("the standalone bar runtime is not loaded "
		                   "in this " WS ".");
	else
		W(!(st = run_ws(ld, c, ld)), record(c)), free(ld);
	return !st && !skip_ov && P(c, OU "-retire ") ?
	               load_wallpaper_into(OVD(rt, cur), 0, 0) :
	               st;
}
int
main(int ac, char *av[])
{
	const char *p;
	int i, ok, batch = ac >= 6 && S(av[1], "batch"), skip_ov = 0, st = 0,
		   s0 = batch ? 5 : 1, s1 = batch ? ac : 2;
	I(geteuid(),
	  return fputs("mak4-windowserver must run as root.\n", stderr), 1);
	I(ac != 5 && !batch,
	  return fputs("usage: mak4-windowserver COMMAND|batch RUNTIME.dylib "
	               "ASSET_DIR REPORT [CMD ...]\n",
	               stderr),
	  2);
	for (i = 2; i < 5; i++) {
		ok = av[i][0] == '/' && av[i][1] && !SS(av[i], "..");
		for (p = av[i]; ok && *p; p++)
			ok = isalnum((unsigned char)*p) || strchr("._/ -", *p);
		I(!ok, return fprintf(stderr, "Unsafe path: %s\n", av[i]), 2);
	}
	RP = av[4], SIB(av[2], "mak4-inject", injector);
	for (i = s0; i < s1; i++) {
		if (batch && S(av[i], "no-overview")) {
			skip_ov = 1;
			continue;
		}
		I(!valid_cmd(av[i]),
		  return fprintf(stderr, "Unknown command: %s\n", av[i]), 2);
		skip_ov |= batch && (P(av[i], "overview-tiling ") ||
		                     S(av[i], "overview-load"));
	}
	for (i = s0; i < s1; i++) {
		int rc;
		if (S(av[i], "no-overview") || (st && !RES(av[i])))
			continue;
		if ((rc = run_one(av[i], av[2], av[3], skip_ov)) && !st)
			st = rc;
	}
	return st;
}
