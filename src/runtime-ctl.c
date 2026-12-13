/* Runtime loader, command runner and stale-state tidier for Dock/Finder. */
#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "digest.h"
#include "dock/call.h"
#include "runtime-ctl.h"
#include "util.h"
#define PM PATH_MAX
#define S(a, b) (!strcmp((a), (b)))
#define P mak4_starts
#define AV(...) ((char *[]){ __VA_ARGS__, NULL })
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define LP(i, n, ...)                     \
        for ((i) = 0; (i) < (n); (i)++) { \
                __VA_ARGS__;              \
        }
#define E(...) fprintf(stderr, __VA_ARGS__)
#define EN(s, x) (strlen(s) > strlen(x) && mak4_ends((s), (x), 0))
#define DIG(s) ((s) && *(s) && !(s)[strspn((s), "0123456789")])
#define proc_info(p, o)                                         \
        ((p) > 0 && proc_pidinfo((p), PROC_PIDTBSDINFO, 0, (o), \
                                 (int)sizeof(*(o))) == (int)sizeof(*(o)))
#define proc_find mak4_user_process_named
#define runtime_app(n) (P((n), "finder-") ? "Finder" : "Dock")
#define runtime_dylib(c, n) pathf("%s/build/%s.dylib", (c)->root, (n))
#define PG(c, p) (!((c)->call_port((p), 1, (char *[]){ "ping" }, 0)))
#define GE(k, d) ((e = getenv(k)) && *e ? e : (d))
#define PF pathf
#define SN snprintf
#define UL unlink
#define MW mak4_wait
#define CS copy_string
#define RD read_text
#define LE mak4_list_entries
#define FN MAK4_FD_NULL
#define ST c->state
#define CP c->call_port
#define RL runtime_loaded
#define RM runtime_mark
#define RA runtime_app
#define RDY runtime_dylib
#define DL(l) W((t = RD(l)), (fputs(t, stderr), free(t)))
#define OFN() mak4_run(AV("/usr/bin/open", "-b", "com.apple.finder"), FN, FN)
struct rt_ctx {
	const char *root, *state;
	char *inject_tool;
	pid_t (*find_proc)(const char *);
	int (*proc_path)(pid_t, char *, size_t);
	int (*call_port)(const char *, int, char *const *, FILE *);
};
static int
hw(const char *ls, const char *s)
{
	char b[48];
	return s && !strchr(s, ' ') && strlen(s) < 40 &&
	       (SN(b, 48, " %s ", s), strstr(ls, b) != 0);
}
static int
def_call(const char *pt, int ac, char *const *av, FILE *out)
{
	CFMessagePortRef mp = mak4_dock_port(pt);
	int r;
	I(!mp, return 3);
	return r = mak4_dock_send(mp, ac, av, out),
	       (CFGetTypeID(mp) == CFMessagePortGetTypeID() ?
	                CFMessagePortInvalidate(mp) :
	                (void)0),
	       CFRelease(mp), r;
}
typedef void (*rt_nfn)(uint32_t, void *, uint32_t, void *);
struct rt_wait {
	CFRunLoopRef rl;
	CFRunLoopSourceRef src;
};
static pthread_mutex_t rt_wlock = PTHREAD_MUTEX_INITIALIZER;
static struct rt_wait *rt_wcur;
static void
rt_wcb(uint32_t t, void *b, uint32_t sz, void *ctx)
{
	(void)t, (void)b, (void)sz, (void)ctx;
	pthread_mutex_lock(&rt_wlock);
	if (rt_wcur)
		CFRunLoopSourceSignal(rt_wcur->src),
			CFRunLoopWakeUp(rt_wcur->rl);
	pthread_mutex_unlock(&rt_wlock);
}
static pid_t
wa(const struct rt_ctx *c, const char *a, int n)
{
	int (*cid)(void), (*add)(int, rt_nfn, uint32_t, void *),
		(*rem)(int, rt_nfn, uint32_t, void *),
		(*ep_fn)(int, mach_port_t *), (*nevt)(int, void *, size_t);
	CFRunLoopSourceContext sc = { 0 };
	struct rt_wait w;
	dispatch_source_t ds = NULL;
	mach_port_t ep = 0;
	uint64_t end, now;
	void *sky;
	pid_t p;
	int conn = 0, reg = 0;
	if ((p = c->find_proc(a)) > 0)
		return p;
	if (n <= 1)
		return E("%s is not running.\n", a), 0;
	sky = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/"
	             "SkyLight",
	             RTLD_LAZY);
	cid = sky ? dlsym(sky, "SLSMainConnectionID") : 0;
	add = sky ? dlsym(sky, "SLSRegisterConnectionNotifyProc") : 0;
	rem = sky ? dlsym(sky, "SLSRemoveConnectionNotifyProc") : 0;
	ep_fn = sky ? dlsym(sky, "SLSGetEventPort") : 0;
	nevt = sky ? dlsym(sky, "SLSGetNextEventRecord") : 0;
	if ((w.src = CFRunLoopSourceCreate(NULL, 0, &sc))) {
		w.rl = CFRunLoopGetCurrent();
		CFRunLoopAddSource(w.rl, w.src, kCFRunLoopDefaultMode);
		pthread_mutex_lock(&rt_wlock);
		rt_wcur = &w;
		pthread_mutex_unlock(&rt_wlock);
		if (cid && add && rem && (conn = cid()) &&
		    !add(conn, rt_wcb, 0x32b, NULL)) {
			reg = 1;
			if (ep_fn && nevt && !ep_fn(conn, &ep) &&
			    MACH_PORT_VALID(ep) &&
			    (ds = dispatch_source_create(
				     DISPATCH_SOURCE_TYPE_MACH_RECV, ep, 0,
				     dispatch_get_global_queue(
					     QOS_CLASS_USER_INITIATED, 0)))) {
				dispatch_source_set_event_handler(ds, ^{
				  uint8_t ev[512];
				  while (nevt(conn, ev, sizeof(ev)) == 0)
					  ;
				});
				dispatch_resume(ds);
			}
		}
		end = mak4_now_ms() + (uint64_t)n * 10ULL;
		while ((p = c->find_proc(a)) <= 0 &&
		       (now = mak4_now_ms()) < end)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode,
			                   (double)(end - now) / 1000.0, true);
		if (ds)
			dispatch_source_cancel(ds), dispatch_release(ds);
		if (reg)
			rem(conn, rt_wcb, 0x32b, NULL);
		pthread_mutex_lock(&rt_wlock);
		rt_wcur = NULL;
		pthread_mutex_unlock(&rt_wlock);
		CFRunLoopRemoveSource(w.rl, w.src, kCFRunLoopDefaultMode);
		CFRelease(w.src);
	}
	return p > 0 ? p : (E("%s is not running.\n", a), 0);
}
static int
rec(const char *st, const char *nm, char pid[64], char pt[256])
{
	char *p = PF("%s/%s.loaded", st, nm), *t = RD(p), *sp, *e;
	size_t pn;
	free(p), pid[0] = pt[0] = 0;
	I(!t, return 0);
	sp = strchr(t, ' ');
	if (sp) {
		pn = (size_t)(sp - t);
		I(pn >= 64, pn = 63);
		memcpy(pid, t, pn), pid[pn] = 0;
		for (e = sp + 1; *e && *e != '\n' && *e != '\r'; e++)
			;
		SN(pt, 256, "%.*s", (int)(e - (sp + 1)), sp + 1);
	}
	return free(t), 1;
}
static int
runtime_loaded(const struct rt_ctx *c, const char *nm, const char *ps,
               char *pt, size_t n)
{
	char rp[64], pb[256];
	I(!ps || !*ps || !rec(ST, nm, rp, pb) || !S(rp, ps) || !*pb, return 0);
	return SN(pt, n, "%s", pb), 1;
}
static int
runtime_mark(const char *st, const char *nm, pid_t pid, const char *pt)
{
	char *p = PF("%s/%s.loaded", st, nm),
	     *b = pid > 0 ? PF("%d %s\n", (int)pid, pt) : PF(" %s\n", pt);
	int r = mak4_write_atomic(p, b, strlen(b), 0644);
	return free(b), free(p), r;
}
static int
inj(const char *tl, int np, char *const *px, int nd, char *const *dy,
    const char *lg, pid_t *ap)
{
	struct vec a = { 0 };
	int fd = open(lg, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	pid_t p = -1;
	if (fd >= 0)
		vpush(&a, tl), vpushv(&a, np, (char **)px),
			vpushv(&a, nd, (char **)dy),
			p = mak4_spawn(vargv(&a), fd, fd, 0), vfree(&a),
			close(fd);
	I(ap, return *ap = p, p < 0 ? -1 : 0);
	return p < 0 ? 127 : MW(p, 0);
}
static int
lldb(const struct rt_ctx *c, const char *app, pid_t pid, int wf, int nd,
     char *const *dy, const char *lg)
{
	static const char hdr[] =
		"settings set symbols.enable-lldb-index-cache true\nsettings "
		"set symbols.enable-external-lookup false\nsettings set "
		"target.preload-symbols false\nsettings set "
		"target.memory-module-load-level minimal\n";
	struct proc_bsdinfo bi;
	char *cp = mak4_mktemp(0, "mak4-lldb", 0), pb[32];
	const char *v;
	int ch[256], i, j, n, fnd, ok, lp, np;
	FILE *fp;
	I(!cp, return 0);
	I(!(fp = fopen(cp, "w")), return UL(cp), free(cp), 0);
	fputs(hdr, fp);
	if (wf)
		fprintf(fp,
		        "process attach --name %s --waitfor\nbreakpoint set "
		        "-n NSApplicationMain\nprocess continue\nbreakpoint "
		        "delete --force\n",
		        app);
	else
		fprintf(fp, "process attach --pid %d\nthread select 1\n",
		        (int)pid);
	for (i = 0; i < nd; i++) {
		fputs("expr -- (void*)dlopen(\"", fp);
		for (v = dy[i]; *v; v++)
			W(*v == '\\' || *v == '"', fputc('\\', fp)),
				fputc(*v, fp);
		fputs("\", 2)\n", fp);
	}
	fputs("process detach\nquit\n", fp), ok = !ferror(fp) && !fclose(fp);
	I(!ok || inj("/usr/bin/xcrun", 5,
	             (char *[]){ "lldb", "-x", "-b", "-s", cp }, 0, 0, lg,
	             &lp) < 0,
	  ok = 0;
	  goto dn);
	I(!wf || pid <= 0, MW(lp, 0); goto dn);
	for (i = fnd = 0; i < 100 && !fnd; i++, W(!fnd, usleep(50000))) {
		n = proc_listchildpids(lp, ch, (int)sizeof(ch));
		I(n > 256, n = 256);
		LP(j, n,
		   fnd |=
		   proc_info(ch[j], &bi) && S(bi.pbi_comm, "debugserver"));
	}
	usleep(300000), kill(pid, SIGTERM);
	I(mak4_exit_wait(lp, 30000) > 0, MW(lp, 0); goto dn);
	kill(lp, SIGTERM), MW(lp, 0), OFN();
	if ((np = wa(c, app, 1000)) > 0)
		usleep(1000000), SN(pb, 32, "%d", (int)np),
			inj(c->inject_tool, 1, (char *[]){ pb }, nd, dy, lg,
			    0);
	else
		ok = 0;
dn:
	return UL(cp), free(cp), ok;
}
static int
runtime_load(const struct rt_ctx *c, int nn, char *const *ns, const char *mi,
             const char *dov, pid_t pov)
{
	const char *md = mi && *mi ? mi : "0", *ij = getenv("MAK4_INJECTOR"),
		   *app = nn > 0 ? RA(ns[0]) : "";
	char **mn, **mp, **mdy, **pt, **sr, (*sm)[33], *lg = 0, *t, *d, *tm;
	char pfx[128], pb[32], op[256];
	struct vec fl;
	size_t nm = 0, j, k;
	int all, i, ok = 0, rel, rok, pid = 0, ch, old;
	I(nn <= 0, return 0);
	W(!ij || !*ij, ij = "native");
	I(!S(ij, "native") && !S(ij, "lldb"),
	  return E("MAK4_INJECTOR must be native or lldb.\n"), 0);
	I(!S(md, "wait"), pid = pov > 0 ? pov : c->find_proc(app);
	  W(pid <= 0 && (S(md, "1") || S(md, "force")), md = "wait");
	  I(pid <= 0 && !S(md, "wait"), return E("%s is not running.\n", app),
	    0));
	I(S(ij, "native") && access(c->inject_tool, X_OK),
	  return E("missing %s\n", c->inject_tool), 0);
	mkdir_p(ST), sm = ecalloc((size_t)nn, 33),
		     mn = ecalloc((size_t)nn * 5, sizeof(*mn));
	mp = mn + nn, mdy = mp + nn, pt = mdy + nn, sr = pt + nn;
	all = S(md, "wait") || S(md, "force");
	for (i = 0; i < nn; i++) {
		sr[i] = dov ? CS(dov) : RDY(c, ns[i]);
		I(access(sr[i], R_OK) ||
		          mak4_file_digest(sr[i], MAK4_MD5, sm[i]) < 0,
		  E("Cannot read %s\n", sr[i]);
		  goto out);
		pt[i] = PF("org.mak4.%s-%s", ns[i], sm[i]);
		W(S(md, "1") && !PG(c, pt[i]),
		  (all = 1, E("relaunch %s: %s runtime not answering (%s)\n",
		              app, ns[i], pt[i])));
	}
	for (i = 0; i < nn; i++) {
		I(!all && PG(c, pt[i]), RM(ST, ns[i], pid, pt[i]); continue);
		W(!S(md, "wait"), (SN(pb, 32, "%d", (int)pid),
		                   W(RL(c, ns[i], pb, op, 256),
		                     CP(op, 1, (char *[]){ "release" }, 0))));
		d = PF("%s/%s-%s.dylib", ST, ns[i], sm[i]);
		if (!mak4_file_exists(d)) {
			tm = PF("%s.tmp.%d", d, (int)getpid());
			I(mak4_copy_file(sr[i], tm, 0) < 0 ||
			          rename(tm, d) < 0,
			  UL(tm);
			  free(tm); free(d); E("Cannot stage %s\n", ns[i]);
			  goto out);
			free(tm);
		}
		mn[nm] = ns[i], mp[nm] = pt[i], mdy[nm++] = d;
	}
	I(!nm, ok = 1; goto out);
	I(!(lg = mak4_mktemp(0, "mak4-runtime-log", 0)), goto out);
	rel = S(md, "1") || S(md, "wait") || S(md, "force");
	old = rel && S(md, "wait") ? 0 : pid, rok = 0;
	if (!S(ij, "native"))
		rok = lldb(c, app, old, rel, (int)nm, mdy, lg);
	else if (!rel)
		SN(pb, 32, "%d", (int)pid),
			inj(c->inject_tool, 1, (char *[]){ pb }, (int)nm, mdy,
			    lg, 0);
	else {
		SN(pb, 32, "%d", old > 0 ? (int)old : 0);
		if (!inj(c->inject_tool, 3,
		         (char *[]){ "--launch", (char *)app, pb }, (int)nm,
		         mdy, lg, &ch)) {
			if (old > 0)
				kill(old, SIGTERM),
					W(mak4_exit_wait(old, 2000) != 1,
					  kill(old, SIGKILL));
			else
				W(S(app, "Finder"), OFN());
			rok = !MW(ch, 0);
		}
	}
	I(rel && !rok, DL(lg);
	  E("Could not relaunch %s with the %s runtime.\n", app, mn[0]);
	  goto out);
	I(rel && (pid = wa(c, app, 1000)) <= 0, goto out);
	for (j = 0; j < nm; j++) {
		I(!PG(c, mp[j]), DL(lg);
		  E("Could not load the %s runtime into %s; no security "
		    "settings were changed.\n",
		    mn[j], app);
		  goto out);
		RM(ST, mn[j], pid, mp[j]), SN(pfx, 128, "%s-", mn[j]);
		I(!LE(ST, &fl, 0),
		  LP(k, fl.n,
		     W(P(fl.v[k], pfx) && EN(fl.v[k], ".dylib"),
		       (d = PF("%s/%s", ST, fl.v[k]), W(!S(d, mdy[j]), UL(d)),
		        free(d))));
		  vfree(&fl));
	}
	ok = 1;
out:
	W(lg, (UL(lg), free(lg)));
	LP(i, nn, free(pt[i]); free(sr[i]));
	LP(j, nm, free(mdy[j]));
	return free(sm), free(mn), ok;
}
static int
runtime_run(const struct rt_ctx *c, const char *nm, int ld, int ac,
            char *const *av)
{
	const char *app = RA(nm);
	char *fp[2] = { "set", (char *)c->root }, pb[32], pt[256], md5[33],
	     *dy;
	int r = 3, i, pid;
	W(S(nm, "finder-preview") && ac == 1 && S(av[0], "set"),
	  (ac = 2, av = fp));
	I(ld && !runtime_load(c, 1, (char *[]){ (char *)nm },
	                      getenv("MAK4_RELAUNCH"), 0, 0),
	  return 1);
	I((pid = wa(c, app, 1)) <= 0, return 1);
	SN(pb, 32, "%d", (int)pid);
	W(RL(c, nm, pb, pt, 256),
	  (fflush(stdout), r = CP(pt, ac, av, stdout)));
	if (r == 3 && (dy = RDY(c, nm))) {
		if (!mak4_file_digest(dy, MAK4_MD5, md5))
			SN(pt, 256, "org.mak4.%s-%s", nm, md5), fflush(stdout),
				r = CP(pt, ac, av, stdout);
		free(dy);
	}
	I(r != 3, return r);
	LP(i, ac,
	   I(S(av[i], "restore") || S(av[i], "frames-restore") ||
	             S(av[i], "fade-off"),
	     return printf("PASS: not applied in this %s process.\n", app),
	     0));
	return printf("ERROR: not applied in this %s process (it may have "
	              "restarted; run on again).\n",
	              app),
	       1;
}
static void
runtime_tidy(const struct rt_ctx *c)
{
	struct vec fl = { 0 }, kp = { 0 };
	struct proc_bsdinfo bi;
	uid_t uid = getuid();
	char pb[64], pt[256], pp[PM], pfx[128], sfx[64], nm[128], p[PM], *f;
	size_t i;
	long num;
	int rel, st;
	mkdir_p(ST);
	I(LE(ST, &fl, 0) < 0, return);
	for (i = 0; i < fl.n; i++) {
		f = fl.v[i];
		I(!EN(f, ".loaded"), continue);
		SN(nm, 128, "%.*s", (int)(strlen(f) - 7), f);
		SN(p, PM, "%s/%s", ST, f), rec(ST, nm, pb, pt);
		rel = !hw(" dock-background dock-tile dock-services "
		          "finder-preview ",
		          nm),
		st = 0;
		SN(pfx, 128, "org.mak4.%s-", nm), SN(sfx, 64, "/%s", RA(nm));
		if (!rel)
			num = strtol(pb, 0, 10),
			st = !DIG(pb) || !P(pt, pfx) || num <= 0 ||
			     num > INT_MAX ||
			     !c->proc_path((pid_t)num, pp, PM) ||
			     !proc_info((pid_t)num, &bi) ||
			     bi.pbi_ruid != uid || !EN(pp, sfx);
		st |= (rel || !st) && *pt ?
		              CP(pt, 1, (char *[]){ rel ? "release" : "ping" },
		                 0) || rel :
		              rel || !st;
		st ? (void)UL(p) : vpush(&kp, pt);
	}
	LP(i, fl.n, f = fl.v[i];
	   I(EN(f, ".dylib"),
	     SN(nm, 128, "org.mak4.%.*s", (int)(strlen(f) - 6), f);
	     W(!mak4_vec_has(&kp, nm), (SN(p, PM, "%s/%s", ST, f), UL(p)))));
	vfree(&fl), vfree(&kp);
}
static void
ctx_init(struct rt_ctx *c, const char *r, const char *s)
{
	c->root = r, ST = s, c->inject_tool = PF("%s/build/mak4-inject", r);
	c->find_proc = proc_find, c->proc_path = mak4_proc_path, CP = def_call;
}
int
mak4_rt_load(const char *r, const char *s, int n, char *const *nm,
             const char *m, const char *dy, pid_t pid)
{
	struct rt_ctx c;
	int ok;
	return ctx_init(&c, r, s), ok = runtime_load(&c, n, nm, m, dy, pid),
	                           free(c.inject_tool), ok;
}
int
mak4_rt_run(const char *r, const char *s, const char *nm, int ld, int ac,
            char *const *av)
{
	struct rt_ctx c;
	int rc;
	return ctx_init(&c, r, s), rc = runtime_run(&c, nm, ld, ac, av),
	                           free(c.inject_tool), rc;
}
void
mak4_rt_tidy(const char *r, const char *s)
{
	struct rt_ctx c;
	ctx_init(&c, r, s), runtime_tidy(&c), free(c.inject_tool);
}
int
mak4_rt_cli(int ac, char **av)
{
	static const char cm[] = " tidy load run loaded pid launched app ";
	const char *r, *s, *cmd, *md, *dy = 0, *e;
	char *as = 0, **rs, pt[256], tb[PM];
	int nr, rc = 2, cnt, sh, pid = 0;
	struct rt_ctx c;
	if (ac >= 2 && hw(cm, av[1]) && !(ac >= 4 && hw(cm, av[3]))) {
		r = GE("MAK4_ROOT", "."), e = getenv("MAK4_STATE_DIR");
		s = e && *e ?
		            e :
		            (as = PF("%s/mak4", mak4_tmpdir(tb, sizeof(tb))));
		cmd = av[1], rs = av + 2, nr = ac - 2;
	} else if (ac >= 4 && hw(cm, av[3]))
		r = av[1], s = av[2], cmd = av[3], rs = av + 4, nr = ac - 4;
	else
		return 2;
	ctx_init(&c, r, s);
	if (S(cmd, "tidy") && !nr)
		runtime_tidy(&c), rc = 0;
	else if (S(cmd, "load") && nr >= 1) {
		for (md = getenv("MAK4_RELAUNCH"); nr >= 2; rs += 2, nr -= 2)
			if (S(rs[0], "--pid") && DIG(rs[1]))
				pid = (pid_t)strtol(rs[1], 0, 10);
			else if (S(rs[0], "--dylib"))
				dy = rs[1];
			else
				break;
		if (nr >= 1)
			cnt = nr,
			W(nr >= 2 && hw(" 0 1 wait force ", rs[nr - 1]),
			  md = rs[--cnt]),
			rc = !runtime_load(&c, cnt, rs, md, dy, pid);
	} else if (S(cmd, "run") && nr >= 2)
		sh = S(rs[1], "0") || S(rs[1], "1") ? 2 : 1,
		W(nr > sh,
		  rc = runtime_run(&c, rs[0], sh == 2 && rs[1][0] == '1',
		                   nr - sh, rs + sh));
	else if (S(cmd, "loaded") && nr == 2)
		rc = !RL(&c, rs[0], rs[1], pt, 256), W(!rc, fputs(pt, stdout));
	else if ((S(cmd, "pid") || S(cmd, "launched")) && nr == 1)
		rc = (pid = wa(&c, rs[0], *cmd == 'p' ? 1 : 1000)) <= 0,
		W(!rc, printf("%d\n", (int)pid));
	else
		W(S(cmd, "app") && nr == 1,
		  (printf("%s\n", RA(rs[0])), rc = 0));
	return free(c.inject_tool), free(as), fflush(stdout), rc;
}
