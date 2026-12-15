/* Runtime loader, command runner and stale-state tidier for Dock/Finder. */
#define _DARWIN_C_SOURCE
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <poll.h>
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
	char b[48];

	if (!word || strchr(word, ' ') || strlen(word) >= 40)
		return 0;
	snprintf(b, sizeof(b), " %s ", word);
	return strstr(list, b) != 0;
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
	char *p = pathf("%s/%s.loaded", st, nm);
	char *b =
		pid > 0 ? pathf("%d %s\n", (int)pid, pt) : pathf(" %s\n", pt);
	int r = mkd_write_atomic(p, b, strlen(b), 0644);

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
run_lldb(const struct rt_ctx *c, const char *app, pid_t pid, int wf, int nd,
         char *const *dy, const char *lg)
{
	static const char hdr[] =
		"settings set symbols.enable-lldb-index-cache true\nsettings "
		"set symbols.enable-external-lookup false\nsettings set "
		"target.preload-symbols false\nsettings set "
		"target.memory-module-load-level minimal\n";
	char *cp = mkd_mktemp(0, "mkd-lldb", 0), pb[32], buf[512];
	const char *v;
	struct pollfd pf;
	uint64_t end, now;
	ssize_t nr;
	int i, ok, lp, np, pfd[2] = { -1, -1 }, lfd = -1, seen = 0, eof = 0;
	FILE *fp;

	if (!cp)
		return 0;
	if (!(fp = fopen(cp, "w"))) {
		unlink(cp);
		free(cp);
		return 0;
	}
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
		for (v = dy[i]; *v; v++) {
			if (*v == '\\' || *v == '"')
				fputc('\\', fp);
			fputc(*v, fp);
		}
		fputs("\", 2)\n", fp);
	}
	fputs("process detach\nquit\n", fp);
	ok = !ferror(fp) && !fclose(fp);
	if (!ok)
		goto dn;
	if (!wf || pid <= 0) {
		ok = !run_injector("/usr/bin/xcrun", 5,
		                   (char *[]){ "lldb", "-x", "-b", "-s", cp },
		                   0, 0, lg, &lp);
		if (ok)
			mkd_wait(lp, 0);
		goto dn;
	}
	if (pipe(pfd) < 0 ||
	    (lfd = open(lg, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644)) <
	            0 ||
	    (lp = mkd_spawn(AV("/usr/bin/xcrun", "lldb", "-x", "-b", "-s", cp),
	                    pfd[1], pfd[1], 0)) < 0) {
		ok = 0;
		goto dn;
	}
	close(pfd[1]);
	pfd[1] = -1;
	pf.fd = pfd[0];
	pf.events = POLLIN;
	for (end = mkd_now_ms() + 5000; !eof && (now = mkd_now_ms()) < end;) {
		int pr = poll(&pf, 1, seen ? 150 : (int)(end - now));
		if (pr < 0 && errno == EINTR)
			continue;
		if (pr <= 0)
			break;
		if ((nr = read(pfd[0], buf, sizeof(buf) - 1)) <= 0) {
			eof = 1;
			break;
		}
		(void)mkd_write_all(lfd, buf, (size_t)nr);
		buf[nr] = 0;
		seen |= strstr(buf, "attach") != 0;
	}
	kill(pid, SIGTERM);
	for (end = mkd_now_ms() + 30000; !eof && (now = mkd_now_ms()) < end;) {
		int pr = poll(&pf, 1, (int)(end - now));
		if (pr < 0 && errno == EINTR)
			continue;
		if (pr <= 0)
			break;
		if ((nr = read(pfd[0], buf, sizeof(buf))) <= 0) {
			eof = 1;
			break;
		}
		(void)mkd_write_all(lfd, buf, (size_t)nr);
	}
	if (eof || mkd_exit_wait(lp, 0) > 0) {
		mkd_wait(lp, 0);
		goto dn;
	}
	kill(lp, SIGTERM);
	mkd_wait(lp, 0);
	mkd_run(AV("/usr/bin/open", "-b", "com.apple.finder"), MKD_FD_NULL,
	        MKD_FD_NULL);
	if ((np = wait_app(c, app, 1000)) > 0) {
		snprintf(pb, sizeof(pb), "%d", (int)np);
		run_injector(c->inject_tool, 1, (char *[]){ pb }, nd, dy, lg,
		             0);
	} else
		ok = 0;
dn:
	if (pfd[0] >= 0)
		close(pfd[0]);
	if (pfd[1] >= 0)
		close(pfd[1]);
	if (lfd >= 0)
		close(lfd);
	unlink(cp);
	free(cp);
	return ok;
}

static int
runtime_load(const struct rt_ctx *c, int nn, char *const *ns, const char *mi,
             const char *dov, pid_t pov)
{
	const char *md = mi && *mi ? mi : "0";
	const char *ij = getenv("MKD_INJECTOR");
	const char *app = nn > 0 ? runtime_app(ns[0]) : "";
	char **mn, **mp, **mdy, **pt, **sr, (*sm)[33], *lg = 0, *t, *d, *tm;
	char pfx[128], pb[32], op[256];
	struct vec fl;
	size_t nm = 0, j, k;
	int all, i, ok = 0, rel, rok, pid = 0, ch, old;

	if (nn <= 0)
		return 0;
	if (!ij || !*ij)
		ij = "native";
	if (strcmp(ij, "native") != 0 && strcmp(ij, "lldb") != 0) {
		fprintf(stderr, "MKD_INJECTOR must be native or lldb.\n");
		return 0;
	}
	if (strcmp(md, "wait") != 0) {
		pid = pov > 0 ? pov : c->find_proc(app);
		if (pid <= 0 && (!strcmp(md, "1") || !strcmp(md, "force")))
			md = "wait";
		if (pid <= 0 && strcmp(md, "wait") != 0) {
			fprintf(stderr, "%s is not running.\n", app);
			return 0;
		}
	}
	if (!strcmp(ij, "native") && access(c->inject_tool, X_OK)) {
		fprintf(stderr, "missing %s\n", c->inject_tool);
		return 0;
	}
	mkdir_p(c->state);
	sm = ecalloc((size_t)nn, 33);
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
		if (!strcmp(md, "1") && !port_ping(c, pt[i])) {
			all = 1;
			fprintf(stderr,
			        "relaunch %s: %s runtime not answering (%s)\n",
			        app, ns[i], pt[i]);
		}
	}
	for (i = 0; i < nn; i++) {
		if (!all && port_ping(c, pt[i])) {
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
			tm = pathf("%s.tmp.%d", d, (int)getpid());
			if (mkd_copy_file(sr[i], tm, 0) < 0 ||
			    rename(tm, d) < 0) {
				unlink(tm);
				free(tm);
				free(d);
				fprintf(stderr, "Cannot stage %s\n", ns[i]);
				goto out;
			}
			free(tm);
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
	if (strcmp(ij, "native") != 0)
		rok = run_lldb(c, app, old, rel, (int)nm, mdy, lg);
	else if (!rel) {
		snprintf(pb, sizeof(pb), "%d", (int)pid);
		run_injector(c->inject_tool, 1, (char *[]){ pb }, (int)nm, mdy,
		             lg, 0);
	} else {
		snprintf(pb, sizeof(pb), "%d", old > 0 ? (int)old : 0);
		if (!run_injector(c->inject_tool, 3,
		                  (char *[]){ "--launch", (char *)app, pb },
		                  (int)nm, mdy, lg, &ch)) {
			if (old > 0) {
				kill(old, SIGTERM);
				if (mkd_exit_wait(old, 2000) != 1)
					kill(old, SIGKILL);
			} else if (!strcmp(app, "Finder")) {
				mkd_run(AV("/usr/bin/open", "-b",
				           "com.apple.finder"),
				        MKD_FD_NULL, MKD_FD_NULL);
			}
			rok = !mkd_wait(ch, 0);
		}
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
	if (rel && (pid = wait_app(c, app, 1000)) <= 0)
		goto out;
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
	free(mn);
	return ok;
}

static int
runtime_run(const struct rt_ctx *c, const char *nm, int ld, int ac,
            char *const *av)
{
	const char *app = runtime_app(nm);
	char *fp[2] = { "set", (char *)c->root };
	char pb[32], pt[256], md5[33], *dy;
	int r = 3, i, pid;

	if (!strcmp(nm, "finder-preview") && ac == 1 &&
	    !strcmp(av[0], "set")) {
		ac = 2;
		av = fp;
	}
	if (ld && !runtime_load(c, 1, (char *[]){ (char *)nm },
	                        getenv("MKD_RELAUNCH"), 0, 0))
		return 1;
	if ((pid = wait_app(c, app, 1)) <= 0)
		return 1;
	snprintf(pb, sizeof(pb), "%d", (int)pid);
	if (runtime_loaded(c, nm, pb, pt, sizeof(pt))) {
		fflush(stdout);
		r = c->call_port(pt, ac, av, stdout);
	}
	if (r == 3 && (dy = runtime_dylib(c, nm))) {
		if (!mkd_file_digest(dy, MKD_MD5, md5)) {
			snprintf(pt, sizeof(pt), "org.makde.%s-%s", nm, md5);
			fflush(stdout);
			r = c->call_port(pt, ac, av, stdout);
		}
		free(dy);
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
		rel = !has_word(" dock-background dock-tile dock-services "
		                "finder-preview ",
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
			st |= rel || !st;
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

static pid_t __attribute__((unused))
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

int
mkd_rt_cli(int ac, char **av)
{
	static const char cm[] = " tidy load run loaded pid launched app ";
	const char *r, *s, *cmd, *md, *dy = 0, *e;
	char *as = 0, **rs, pt[256], tb[PATH_MAX];
	int nr, rc = 2, cnt, sh, pid = 0;
	struct rt_ctx c;

	if (ac >= 2 && has_word(cm, av[1]) &&
	    !(ac >= 4 && has_word(cm, av[3]))) {
		e = getenv("MKD_ROOT");
		r = e && *e ? e : ".";
		e = getenv("MKD_STATE_DIR");
		s = e && *e ? e :
		              (as = pathf("%s/makde",
		                          mkd_tmpdir(tb, sizeof(tb))));
		cmd = av[1];
		rs = av + 2;
		nr = ac - 2;
	} else if (ac >= 4 && has_word(cm, av[3])) {
		r = av[1];
		s = av[2];
		cmd = av[3];
		rs = av + 4;
		nr = ac - 4;
	} else
		return 2;
	ctx_init(&c, r, s);
	if (!strcmp(cmd, "tidy") && !nr) {
		runtime_tidy(&c);
		rc = 0;
	} else if (!strcmp(cmd, "load") && nr >= 1) {
		for (md = getenv("MKD_RELAUNCH"); nr >= 2; rs += 2, nr -= 2) {
			if (!strcmp(rs[0], "--pid") && all_digits(rs[1]))
				pid = (pid_t)strtol(rs[1], 0, 10);
			else if (!strcmp(rs[0], "--dylib"))
				dy = rs[1];
			else
				break;
		}
		if (nr >= 1) {
			cnt = nr;
			if (nr >= 2 &&
			    has_word(" 0 1 wait force ", rs[nr - 1]))
				md = rs[--cnt];
			rc = !runtime_load(&c, cnt, rs, md, dy, pid);
		}
	} else if (!strcmp(cmd, "run") && nr >= 2) {
		sh = !strcmp(rs[1], "0") || !strcmp(rs[1], "1") ? 2 : 1;
		if (nr > sh)
			rc = runtime_run(&c, rs[0], sh == 2 && rs[1][0] == '1',
			                 nr - sh, rs + sh);
	} else if (!strcmp(cmd, "loaded") && nr == 2) {
		rc = !runtime_loaded(&c, rs[0], rs[1], pt, sizeof(pt));
		if (!rc)
			fputs(pt, stdout);
	} else if ((!strcmp(cmd, "pid") || !strcmp(cmd, "launched")) &&
	           nr == 1) {
		pid = wait_app(&c, rs[0], *cmd == 'p' ? 1 : 1000);
		rc = pid <= 0;
		if (!rc)
			printf("%d\n", (int)pid);
	} else if (!strcmp(cmd, "app") && nr == 1) {
		printf("%s\n", runtime_app(rs[0]));
		rc = 0;
	}
	free(c.inject_tool);
	free(as);
	fflush(stdout);
	return rc;
}
