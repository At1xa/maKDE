/* Runtime loader, command runner and stale-state tidier for Dock/Finder. */
#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "digest.h"
#include "dock/call.h"
#include "runtime-ctl.h"
#include "util.h"

#define AV(...) ((char *[]){ __VA_ARGS__, NULL })

struct rt_ctx {
	const char *root, *state;
	char *inject_tool;
	pid_t (*find_proc)(const char *);
	int (*proc_path)(pid_t, char *, size_t);
	int (*call_port)(const char *, int, char *const *, FILE *);
};

static int
has_suffix_strict(const char *s, const char *suffix)
{
	return strlen(s) > strlen(suffix) && mkd_ends(s, suffix, 0);
}

static int
all_digits(const char *s)
{
	return s && *s && !s[strspn(s, "0123456789")];
}

static const char *
runtime_app(const char *name)
{
	return mkd_starts(name, "finder-") ? "Finder" : "Dock";
}

static char *
runtime_dylib(const struct rt_ctx *c, const char *name)
{
	return pathf("%s/build/%s.dylib", c->root, name);
}

static int
port_ping(const struct rt_ctx *c, const char *port)
{
	return c->call_port(port, 1, (char *[]){ "ping" }, 0) == 0;
}

static int
proc_info(pid_t p, struct proc_bsdinfo *out)
{
	return p > 0 && proc_pidinfo(p, PROC_PIDTBSDINFO, 0, out,
	                             (int)sizeof(*out)) == (int)sizeof(*out);
}

static int
has_word(const char *list, const char *word)
{
	return mkd_has_word(list, word);
}

static int
def_call(const char *pt, int ac, char *const *av, FILE *out)
{
	CFMessagePortRef mp = mkd_dock_port(pt);
	int r;

	if (!mp)
		return 3;
	r = mkd_dock_send(mp, ac, av, out);
	if (CFGetTypeID(mp) == CFMessagePortGetTypeID())
		CFMessagePortInvalidate(mp);
	CFRelease(mp);
	return r;
}

static pid_t
find_cb(const char *a, void *ctx)
{
	return ((const struct rt_ctx *)ctx)->find_proc(a);
}

static pid_t
wait_app(const struct rt_ctx *c, const char *a, int n)
{
	pid_t p = mkd_wait_proc_launch(a, 0, n > 1 ? n * 10 : 0, find_cb,
	                               (void *)c);

	if (p > 0)
		return p;
	fprintf(stderr, "%s is not running.\n", a);
	return 0;
}

static int
read_loaded_rec(const char *st, const char *nm, char pid[64], char pt[256])
{
	char *p = pathf("%s/%s.loaded", st, nm);
	char *t = read_text(p), *sp, *e;
	size_t pn;

	free(p);
	pid[0] = pt[0] = 0;
	if (!t)
		return 0;
	sp = strchr(t, ' ');
	if (sp) {
		pn = (size_t)(sp - t);
		if (pn >= 64)
			pn = 63;
		memcpy(pid, t, pn);
		pid[pn] = 0;
		for (e = sp + 1; *e && *e != '\n' && *e != '\r'; e++)
			;
		snprintf(pt, 256, "%.*s", (int)(e - (sp + 1)), sp + 1);
	}
	free(t);
	return 1;
}

static int
runtime_loaded(const struct rt_ctx *c, const char *nm, const char *ps,
               char *pt, size_t n)
{
	char rp[64], pb[256];

	if (!ps || !*ps || !read_loaded_rec(c->state, nm, rp, pb) ||
	    strcmp(rp, ps) != 0 || !*pb)
		return 0;
	snprintf(pt, n, "%s", pb);
	return 1;
}

static int
runtime_mark(const char *st, const char *nm, pid_t pid, const char *pt)
{
	char rp[64], pb[256], exp[64];
	char *p, *b;
	int r;

	if (pid > 0)
		snprintf(exp, sizeof(exp), "%d", (int)pid);
	else
		exp[0] = 0;
	if (read_loaded_rec(st, nm, rp, pb) && !strcmp(rp, exp) &&
	    !strcmp(pb, pt))
		return 0;
	p = pathf("%s/%s.loaded", st, nm);
	b = pid > 0 ? pathf("%d %s\n", (int)pid, pt) : pathf(" %s\n", pt);
	r = mkd_write_atomic(p, b, strlen(b), 0644);
	free(b);
	free(p);
	return r;
}

static int
run_injector(const char *tl, int np, char *const *px, int nd, char *const *dy,
             const char *lg, pid_t *ap)
{
	struct vec a = { 0 };
	int fd = open(lg, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	pid_t p = -1;

	if (fd >= 0) {
		vpush(&a, tl);
		vpushv(&a, np, (char **)px);
		vpushv(&a, nd, (char **)dy);
		p = mkd_spawn(vargv(&a), fd, fd, 0);
		vfree(&a);
		close(fd);
	}
	if (ap) {
		*ap = p;
		return p < 0 ? -1 : 0;
	}
	return p < 0 ? 127 : mkd_wait(p, 0);
}

static int
runtime_load_pid(const struct rt_ctx *c, int nn, char *const *ns,
                 const char *mi, const char *dov, pid_t pov, pid_t *pid_out,
                 char *port_out, size_t port_cap)
{
	const char *md = mi && *mi ? mi : "0";
	const char *app = nn > 0 ? runtime_app(ns[0]) : "";
	char **mn, **mp, **mdy, **pt, **sr, (*sm)[33], *lg = 0, *t, *d;
	unsigned char *up;
	char pfx[128], pb[32], op[256];
	struct vec fl;
	size_t nm = 0, j, k;
	int all, i, ok = 0, rel, rok, pid = 0, ch, old;

	if (nn <= 0)
		return 0;
	if (strcmp(md, "wait") != 0) {
		pid = pov > 0 ? pov : c->find_proc(app);
		if (pid <= 0 && (!strcmp(md, "1") || !strcmp(md, "force")))
			md = "wait";
		if (pid <= 0 && strcmp(md, "wait") != 0) {
			fprintf(stderr, "%s is not running.\n", app);
			return 0;
		}
	}
	if (access(c->inject_tool, X_OK)) {
		fprintf(stderr, "missing %s\n", c->inject_tool);
		return 0;
	}
	mkdir_p(c->state);
	sm = ecalloc((size_t)nn, 33);
	up = ecalloc((size_t)nn, 1);
	mn = ecalloc((size_t)nn * 5, sizeof(*mn));
	mp = mn + nn;
	mdy = mp + nn;
	pt = mdy + nn;
	sr = pt + nn;
	all = !strcmp(md, "wait") || !strcmp(md, "force");
	for (i = 0; i < nn; i++) {
		sr[i] = dov ? copy_string(dov) : runtime_dylib(c, ns[i]);
		if (access(sr[i], R_OK) ||
		    mkd_file_digest(sr[i], MKD_MD5, sm[i]) < 0) {
			fprintf(stderr, "Cannot read %s\n", sr[i]);
			goto out;
		}
		pt[i] = pathf("org.makde.%s-%s", ns[i], sm[i]);
		if (!strcmp(md, "1")) {
			if (port_ping(c, pt[i])) {
				up[i] = 1;
			} else {
				all = 1;
				fprintf(stderr,
				        "relaunch %s: %s runtime not "
				        "answering (%s)\n",
				        app, ns[i], pt[i]);
			}
		}
	}
	for (i = 0; i < nn; i++) {
		if (!all &&
		    (up[i] || (strcmp(md, "1") != 0 && port_ping(c, pt[i])))) {
			runtime_mark(c->state, ns[i], pid, pt[i]);
			continue;
		}
		if (strcmp(md, "wait") != 0 && strcmp(md, "force") != 0) {
			snprintf(pb, sizeof(pb), "%d", (int)pid);
			if (runtime_loaded(c, ns[i], pb, op, sizeof(op)))
				c->call_port(op, 1, (char *[]){ "release" },
				             0);
		}
		d = pathf("%s/%s-%s.dylib", c->state, ns[i], sm[i]);
		if (!mkd_file_exists(d)) {
			if (mkd_copy_atomic(sr[i], d, 0, 0) < 0) {
				free(d);
				fprintf(stderr, "Cannot stage %s\n", ns[i]);
				goto out;
			}
		}
		mn[nm] = ns[i];
		mp[nm] = pt[i];
		mdy[nm++] = d;
	}
	if (!nm) {
		ok = 1;
		goto out;
	}
	if (!(lg = mkd_mktemp(0, "mkd-runtime-log", 0)))
		goto out;
	rel = !strcmp(md, "1") || !strcmp(md, "wait") || !strcmp(md, "force");
	old = rel && !strcmp(md, "wait") ? 0 : pid;
	rok = 0;
	if (!rel) {
		snprintf(pb, sizeof(pb), "%d", (int)pid);
		run_injector(c->inject_tool, 1, (char *[]){ pb }, (int)nm, mdy,
		             lg, 0);
	} else {
		const char *ex = getenv("MKD_LOAD_EXTRA");
		char **ldys = mdy;
		size_t nld = nm;
		if (ex && *ex && !access(ex, R_OK)) {
			ldys = ecalloc(nm + 1, sizeof(*ldys));
			memcpy(ldys, mdy, nm * sizeof(*ldys));
			ldys[nm] = (char *)ex;
			nld = nm + 1;
		}
		snprintf(pb, sizeof(pb), "%d", old > 0 ? (int)old : 0);
		if (!run_injector(c->inject_tool, 3,
		                  (char *[]){ "--launch", (char *)app, pb },
		                  (int)nld, ldys, lg, &ch)) {
			const char *gt = getenv("MKD_LOAD_GATE");
			pid_t op = -1;
			if (gt && *gt) {
				CFMessagePortRef wp = mkd_dock_port(mp[0]);
				if (wp) {
					if (CFGetTypeID(wp) ==
					    CFMessagePortGetTypeID())
						CFMessagePortInvalidate(wp);
					CFRelease(wp);
				}
				mkd_wait_file(gt, 500);
			}
			if (old > 0) {
				kill(old, SIGTERM);
				if (mkd_exit_wait(old, 2000) != 1)
					kill(old, SIGKILL);
			}
			if (!strcmp(app, "Finder") && old <= 0)
				op = mkd_spawn(AV("/usr/bin/open", "-g", "-b",
				                  "com.apple.finder"),
				               MKD_FD_NULL, MKD_FD_NULL, 0);
			rok = !mkd_wait(ch, 0);
			if (op > 0)
				(void)mkd_wait(op, 0);
		}
		if (ldys != mdy)
			free(ldys);
	}
	if (rel && !rok) {
		if ((t = read_text(lg))) {
			fputs(t, stderr);
			free(t);
		}
		fprintf(stderr, "Could not relaunch %s with the %s runtime.\n",
		        app, mn[0]);
		goto out;
	}
	if (rel) {
		pid = 0;
		if ((t = read_text(lg))) {
			char *ln, *p = t;
			for (ln = p; *p; p++)
				if (*p == '\n' && p[1])
					ln = p + 1;
			{
				char *end = 0;
				long v = strtol(ln, &end, 10);
				if (end != ln && v > 0 && v <= INT32_MAX &&
				    (*end == '\0' || *end == '\n' ||
				     *end == '\r') &&
				    (!kill((pid_t)v, 0) || errno == EPERM))
					pid = (pid_t)v;
			}
			free(t);
		}
		if (pid <= 0 && (pid = wait_app(c, app, 1000)) <= 0)
			goto out;
		{
			const char *pf = getenv("MKD_LAUNCHED_PID_FILE");
			if (pf && *pf) {
				char pbuf[32];
				snprintf(pbuf, sizeof(pbuf), "%d\n", (int)pid);
				(void)mkd_write_text(pf, pbuf);
			}
		}
	}
	for (j = 0; j < nm; j++) {
		if (!port_ping(c, mp[j])) {
			if ((t = read_text(lg))) {
				fputs(t, stderr);
				free(t);
			}
			fprintf(stderr,
			        "Could not load the %s runtime into %s; no "
			        "security settings were changed.\n",
			        mn[j], app);
			goto out;
		}
		runtime_mark(c->state, mn[j], pid, mp[j]);
	}
	if (!mkd_list_entries(c->state, &fl, 0)) {
		for (j = 0; j < nm; j++) {
			snprintf(pfx, sizeof(pfx), "%s-", mn[j]);
			for (k = 0; k < fl.n; k++) {
				if (mkd_starts(fl.v[k], pfx) &&
				    has_suffix_strict(fl.v[k], ".dylib")) {
					d = pathf("%s/%s", c->state, fl.v[k]);
					if (strcmp(d, mdy[j]) != 0)
						unlink(d);
					free(d);
				}
			}
		}
		vfree(&fl);
	}
	ok = 1;
out:
	if (ok && pid_out)
		*pid_out = pid;
	if (ok && port_out && port_cap && nn > 0 && pt[0])
		snprintf(port_out, port_cap, "%s", pt[0]);
	if (lg) {
		unlink(lg);
		free(lg);
	}
	for (i = 0; i < nn; i++) {
		free(pt[i]);
		free(sr[i]);
	}
	for (j = 0; j < nm; j++)
		free(mdy[j]);
	free(sm);
	free(up);
	free(mn);
	return ok;
}

static int
runtime_load(const struct rt_ctx *c, int nn, char *const *ns, const char *mi,
             const char *dov, pid_t pov)
{
	return runtime_load_pid(c, nn, ns, mi, dov, pov, 0, 0, 0);
}

static int
runtime_run(const struct rt_ctx *c, const char *nm, int ld, int ac,
            char *const *av)
{
	const char *app = runtime_app(nm);
	char *fp[2] = { "set", (char *)c->root };
	char pb[32], pt[256] = "", md5[33], *dy;
	int r = 3, i, pid, have_pt = 0;

	if (!strcmp(nm, "finder-preview") && ac == 1 &&
	    !strcmp(av[0], "set")) {
		ac = 2;
		av = fp;
	}
	pid = 0;
	if (ld) {
		if (!runtime_load_pid(c, 1, (char *[]){ (char *)nm },
		                      getenv("MKD_RELAUNCH"), 0, 0, &pid, pt,
		                      sizeof(pt)))
			return 1;
		have_pt = pt[0] != '\0';
	}
	if (pid <= 0 && (pid = wait_app(c, app, 1)) <= 0)
		return 1;
	if (have_pt) {
		fflush(stdout);
		r = c->call_port(pt, ac, av, stdout);
	} else {
		snprintf(pb, sizeof(pb), "%d", (int)pid);
		if (runtime_loaded(c, nm, pb, pt, sizeof(pt))) {
			fflush(stdout);
			r = c->call_port(pt, ac, av, stdout);
		}
		if (r == 3 && (dy = runtime_dylib(c, nm))) {
			if (!mkd_file_digest(dy, MKD_MD5, md5)) {
				snprintf(pt, sizeof(pt), "org.makde.%s-%s", nm,
				         md5);
				fflush(stdout);
				r = c->call_port(pt, ac, av, stdout);
			}
			free(dy);
		}
	}
	if (r != 3)
		return r;
	for (i = 0; i < ac; i++) {
		if (!strcmp(av[i], "restore") ||
		    !strcmp(av[i], "frames-restore") ||
		    !strcmp(av[i], "fade-off")) {
			printf("PASS: not applied in this %s process.\n", app);
			return 0;
		}
	}
	printf("ERROR: not applied in this %s process (it may have "
	       "restarted; run on again).\n",
	       app);
	return 1;
}

static void
runtime_tidy(const struct rt_ctx *c)
{
	struct vec fl = { 0 }, kp = { 0 };
	struct proc_bsdinfo bi;
	uid_t uid = getuid();
	char pb[64], pt[256], pp[PATH_MAX], pfx[128], sfx[64], nm[128];
	char p[PATH_MAX], *f;
	size_t i;
	long num;
	int rel, st;

	mkdir_p(c->state);
	if (mkd_list_entries(c->state, &fl, 0) < 0)
		return;
	for (i = 0; i < fl.n; i++) {
		f = fl.v[i];
		if (!has_suffix_strict(f, ".loaded"))
			continue;
		snprintf(nm, sizeof(nm), "%.*s", (int)(strlen(f) - 7), f);
		snprintf(p, sizeof(p), "%s/%s", c->state, f);
		read_loaded_rec(c->state, nm, pb, pt);
		rel = !has_word(" dock-background dock-tile finder-preview ",
		                nm);
		st = 0;
		snprintf(pfx, sizeof(pfx), "org.makde.%s-", nm);
		snprintf(sfx, sizeof(sfx), "/%s", runtime_app(nm));
		if (!rel) {
			num = strtol(pb, 0, 10);
			st = !all_digits(pb) || !mkd_starts(pt, pfx) ||
			     num <= 0 || num > INT_MAX ||
			     !c->proc_path((pid_t)num, pp, PATH_MAX) ||
			     !proc_info((pid_t)num, &bi) ||
			     bi.pbi_ruid != uid || !has_suffix_strict(pp, sfx);
		}
		if ((rel || !st) && *pt)
			st |= c->call_port(
				      pt, 1,
				      (char *[]){ rel ? "release" : "ping" },
				      0) ||
			      rel;
		else
			st = 1;
		if (st)
			(void)unlink(p);
		else
			vpush(&kp, pt);
	}
	for (i = 0; i < fl.n; i++) {
		f = fl.v[i];
		if (!has_suffix_strict(f, ".dylib"))
			continue;
		snprintf(nm, sizeof(nm), "org.makde.%.*s",
		         (int)(strlen(f) - 6), f);
		if (!mkd_vec_has(&kp, nm)) {
			snprintf(p, sizeof(p), "%s/%s", c->state, f);
			unlink(p);
		}
	}
	vfree(&fl);
	vfree(&kp);
}

static pid_t
proc_find(const char *name)
{
	return mkd_user_process_named(name);
}

static void
ctx_init(struct rt_ctx *c, const char *r, const char *s)
{
	c->root = r;
	c->state = s;
	c->inject_tool = pathf("%s/build/mkd-inject", r);
	c->find_proc = proc_find;
	c->proc_path = mkd_proc_path;
	c->call_port = def_call;
}

int
mkd_rt_load(const char *r, const char *s, int n, char *const *nm,
            const char *m, const char *dy, pid_t pid)
{
	struct rt_ctx c;
	int ok;

	ctx_init(&c, r, s);
	ok = runtime_load(&c, n, nm, m, dy, pid);
	free(c.inject_tool);
	return ok;
}

int
mkd_rt_run(const char *r, const char *s, const char *nm, int ld, int ac,
           char *const *av)
{
	struct rt_ctx c;
	int rc;

	ctx_init(&c, r, s);
	rc = runtime_run(&c, nm, ld, ac, av);
	free(c.inject_tool);
	return rc;
}

void
mkd_rt_tidy(const char *r, const char *s)
{
	struct rt_ctx c;

	ctx_init(&c, r, s);
	runtime_tidy(&c);
	free(c.inject_tool);
}
