/* mkd-windowserver: stage and run commands in WindowServer/WindowManager. */
#include <sys/event.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <CommonCrypto/CommonDigest.h>
#include <copyfile.h>
#include <ctype.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "digest.h"
#include "menubar/popup-anchor-shm.h"
#include "util.h"

#define AV(...) ((char *[]){ __VA_ARGS__, NULL })
#define DEST "/Library/GPUBundles/poc-menubar"
#define WD "/Library/Apple/usr/lib/makde"
#define DP DEST "/panel"

static const char *sd[2][2] = { { DEST, "runtime" }, { WD, "overview" } };

char *argv0 = "mkd-windowserver";
static pid_t ws;
static const char *report;
static char injector[PATH_MAX];

static void
ensure_popup_anchor_shm(void)
{
	struct stat cs;
	uid_t uid = 0;
	gid_t gid = 0;
	int fd;
	const char *su;

	if (geteuid() != 0)
		return;
	if (stat("/dev/console", &cs) == 0 && cs.st_uid != 0) {
		uid = cs.st_uid;
		gid = cs.st_gid;
	} else if ((su = getenv("SUDO_UID")) && *su) {
		uid = (uid_t)strtoul(su, NULL, 10);
	}
	fd = open(MKD_POPUP_ANCHOR_PATH,
	          O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
	if (fd < 0)
		return;
	(void)ftruncate(fd, 4096);
	(void)fchown(fd, uid, gid);
	(void)fchmod(fd, 0644);
	close(fd);
}

static int
is_restore_cmd(const char *c)
{
	return !strcmp(c, "restore") || !strcmp(c, "outputs-restore") ||
	       !strcmp(c, "kawase-off") || !strcmp(c, "style-restore");
}

static char *
overview_dylib_path(const char *rt, char buf[PATH_MAX])
{
	snprintf(buf, PATH_MAX, "%.*s/%s", (int)(strrchr(rt, '/') - rt), rt,
	         "overview-wallpaper.dylib");
	return buf;
}

static int
open_tmp_excl(const char *dst, mode_t m, char out[PATH_MAX])
{
	int i, fd;

	for (i = 0; i < 64; i++) {
		if (snprintf(out, PATH_MAX, "%s.tmp.%d.%08x", dst,
		             (int)getpid(),
		             (unsigned)arc4random()) >= PATH_MAX) {
			errno = ENAMETOOLONG;
			return -1;
		}
		fd = open(out,
		          O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
		          m);
		if (fd >= 0 || errno != EEXIST)
			return fd;
	}
	return -1;
}

static void
write_text(const char *p, const char *t)
{
	if (geteuid() == 0) {
		int fd = open(p,
		              O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW |
		                      O_CLOEXEC,
		              0644);
		if (fd < 0 || mkd_write_all(fd, t, strlen(t)) < 0 ||
		    close(fd) < 0) {
			int saved = errno;
			if (fd >= 0)
				close(fd);
			errno = saved;
			die("write %s:", p);
		}
		return;
	}
	if (mkd_write_text(p, t) < 0)
		die("write %s:", p);
}

static void
awt(const char *p, const char *t)
{
	char tm[PATH_MAX];
	int fd = open_tmp_excl(p, 0644, tm);

	if (fd < 0)
		die("write %s:", p);
	if (mkd_write_all(fd, t, strlen(t)) < 0 || close(fd) < 0) {
		int saved = errno;
		close(fd);
		unlink(tm);
		errno = saved;
		die("write %s:", p);
	}
	if (rename(tm, p) < 0) {
		int saved = errno;
		unlink(tm);
		errno = saved;
		die("rename %s:", p);
	}
}

static int
fail1(const char *m)
{
	int fd = open(report,
	              O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC,
	              0644);

	if (fd >= 0) {
		(void)dprintf(fd, "ERROR: %s\n", m);
		close(fd);
	}
	return 1;
}

static int
rhead(const char *p, char *b, size_t n)
{
	FILE *f = fopen(p, "r");
	size_t r;

	if (!f) {
		b[0] = 0;
		return -1;
	}
	r = fread(b, 1, n - 1, f);
	fclose(f);
	b[r] = 0;
	return (int)r;
}

static int
herr(const char *p)
{
	char *t = read_text(p);
	int bad = !t || mkd_starts(t, "ERROR:") || strstr(t, "\nERROR:");

	free(t);
	return bad;
}

static void
cpr(const char *s, const char *d, mode_t m)
{
	char t[PATH_MAX];
	int i = open(s, O_RDONLY | O_CLOEXEC), o;

	if (i < 0)
		die("open %s:", s);
	o = open_tmp_excl(d, m, t);
	if (o < 0 || fcopyfile(i, o, 0, COPYFILE_DATA) < 0 ||
	    fchown(o, 0, 0) < 0 || fchmod(o, m) < 0 || close(o) < 0) {
		int saved = errno;
		if (o >= 0) {
			close(o);
			unlink(t);
		}
		close(i);
		errno = saved;
		die("install %s:", d);
	}
	close(i);
	if (rename(t, d) < 0) {
		int saved = errno;
		unlink(t);
		errno = saved;
		die("rename %s:", d);
	}
}

static void
stg(int oi, const char *s, char o[PATH_MAX])
{
	static struct {
		char src[PATH_MAX], dst[PATH_MAX];
		dev_t dev;
		ino_t ino;
		off_t size;
		time_t mtime;
		int valid;
	} cache[2];
	struct stat st;
	char h[65];

	if (stat(s, &st) == 0 && cache[oi].valid &&
	    cache[oi].dev == st.st_dev && cache[oi].ino == st.st_ino &&
	    cache[oi].size == st.st_size && cache[oi].mtime == st.st_mtime &&
	    !strcmp(cache[oi].src, s) && access(cache[oi].dst, F_OK) == 0) {
		snprintf(o, PATH_MAX, "%s", cache[oi].dst);
		return;
	}
	if ((mkdir(sd[oi][0], 0755) < 0 && errno != EEXIST) ||
	    chown(sd[oi][0], 0, 0) < 0 || chmod(sd[oi][0], 0755) < 0)
		die("install %s:", sd[oi][0]);
	if (mkd_file_digest(s, MKD_SHA256, h) < 0)
		die("hash %s:", s);
	snprintf(o, PATH_MAX, "%s/%s-%.16s.dylib", sd[oi][0], sd[oi][1], h);
	if (access(o, F_OK) < 0)
		cpr(s, o, 0755);
	if (stat(s, &st) == 0) {
		snprintf(cache[oi].src, sizeof(cache[oi].src), "%s", s);
		snprintf(cache[oi].dst, sizeof(cache[oi].dst), "%s", o);
		cache[oi].dev = st.st_dev;
		cache[oi].ino = st.st_ino;
		cache[oi].size = st.st_size;
		cache[oi].mtime = st.st_mtime;
		cache[oi].valid = 1;
	}
}

static void
walk(const char *s, const char *d, const char *rel, CC_SHA256_CTX *c)
{
	char ps[PATH_MAX], pd[PATH_MAX], fh[65], *nm;
	struct stat st;
	struct vec v = { 0 };
	struct dirent *e;
	DIR *dr;
	size_t i;
	int id;

	if (!c && ((mkdir(d, 0755) < 0 && errno != EEXIST) ||
	           chown(d, 0, 0) < 0 || chmod(d, 0755) < 0))
		die("install %s:", d);
	if (!(dr = opendir(s)))
		die("open %s:", s);
	while ((e = readdir(dr))) {
		nm = e->d_name;
		if (*nm != '.' ||
		    (!c && strcmp(nm, ".") != 0 && strcmp(nm, "..") != 0))
			vpush(&v, nm);
	}
	closedir(dr);
	if (c && v.n > 1)
		qsort(v.v, v.n, sizeof(*v.v), mkd_name_cmp);
	for (i = 0; i < v.n; i++) {
		snprintf(ps, sizeof(ps), "%s/%s", s, v.v[i]);
		if (stat(ps, &st) < 0)
			die("stat %s:", ps);
		id = S_ISDIR(st.st_mode);
		if (!c) {
			snprintf(pd, sizeof(pd), "%s/%s", d, v.v[i]);
			if (id)
				walk(ps, pd, "", 0);
			else
				cpr(ps, pd, 0644);
			continue;
		}
		snprintf(pd, sizeof(pd), "%s%s%s", rel, *rel ? "/" : "",
		         v.v[i]);
		CC_SHA256_Update(c, pd, (CC_LONG)strlen(pd) + 1);
		CC_SHA256_Update(c, id ? "D" : "F", 1);
		if (id) {
			walk(ps, 0, pd, c);
			continue;
		}
		if (mkd_file_digest(ps, MKD_SHA256, fh) < 0)
			die("read %s:", ps);
		CC_SHA256_Update(c, fh, 64);
	}
	vfree(&v);
}

static int
spio(char *const av[], const char *o, const char *e)
{
	int f = O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC;
	int of = MKD_FD_INHERIT, ef = MKD_FD_INHERIT, r, p;

	if (o && (of = open(o, f, 0644)) < 0)
		return 127;
	if (o && (ef = e ? open(e, f, 0644) : of) < 0) {
		close(of);
		return 127;
	}
	p = mkd_spawn(av, of, ef, 0);
	if (of >= 0)
		close(of);
	if (ef >= 0 && ef != of)
		close(ef);
	if (p < 0 || (r = mkd_wait(p, 0)) < 0)
		return 127;
	return r;
}

static int
make_ws_rep_dir(const char *parent, char wsdir[PATH_MAX])
{
	struct proc_bsdinfo bi;
	uid_t uid = 88;
	gid_t gid = 88;
	int i, fd;

	if (ws > 0 && proc_pidinfo(ws, PROC_PIDTBSDINFO, 0, &bi, sizeof(bi)) ==
	                      sizeof(bi)) {
		uid = bi.pbi_uid;
		gid = bi.pbi_gid;
	}
	for (i = 0; i < 64; i++) {
		if (snprintf(wsdir, PATH_MAX, "%s/ws.%d.%08x", parent,
		             (int)getpid(),
		             (unsigned)arc4random()) >= PATH_MAX)
			return -1;
		if (mkdir(wsdir, 0700) == 0) {
			fd = open(wsdir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW |
			                         O_CLOEXEC);
			if (fd < 0 || fchown(fd, uid, gid) < 0 ||
			    fchmod(fd, 0700) < 0) {
				if (fd >= 0)
					close(fd);
				rmdir(wsdir);
				return -1;
			}
			close(fd);
			return 0;
		}
		if (errno != EEXIST)
			return -1;
	}
	return -1;
}

static int
sreq(const char *dy, const char *cmd)
{
	static unsigned seq;
	char req[PATH_MAX], ack[PATH_MAX], dir[PATH_MAX], txt[PATH_MAX + 1280];
	char wsdir[PATH_MAX] = "", wrep[PATH_MAX], part[PATH_MAX];
	const char *sl = strrchr(report, '/'), *rpath = report, *wdir = dir;
	struct kevent ev;
	struct timespec ts;
	uint64_t t0 = mkd_now_ms(), ps, lim, rem;
	int ok = 0, acked = 0, kq = -1, dfd, use_wsdir = 0;

	snprintf(req, sizeof(req), "%.*s.request", (int)(strlen(dy) - 6), dy);
	snprintf(dir, sizeof(dir), "%.*s",
	         sl ? (sl == report ? 1 : (int)(sl - report)) : 1,
	         sl ? report : ".");
	unlink(report);
	if (geteuid() == 0 && !make_ws_rep_dir(dir, wsdir) &&
	    snprintf(wrep, sizeof(wrep), "%s/report", wsdir) <
	            (int)sizeof(wrep)) {
		rpath = wrep;
		wdir = wsdir;
		use_wsdir = 1;
	}
	snprintf(ack, sizeof(ack), "%s.ack", rpath);
	unlink(ack);
	snprintf(txt, sizeof(txt), "%d.%llu.%u\n%s\n%s\n", (int)getpid(),
	         (unsigned long long)t0, ++seq, cmd, rpath);
	awt(req, txt);
	if (!access(rpath, F_OK)) {
		ok = 1;
		goto done;
	}
	if ((dfd = open(wdir, O_EVTONLY | O_CLOEXEC)) >= 0 &&
	    (kq = kqueue()) >= 0) {
		EV_SET(&ev, (uintptr_t)dfd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
		       NOTE_WRITE, 0, NULL);
		if (kevent(kq, &ev, 1, NULL, 0, NULL) < 0) {
			close(kq);
			kq = -1;
		}
	}
	for (;;) {
		if (!access(rpath, F_OK)) {
			ok = 1;
			break;
		}
		if (!acked && !access(ack, F_OK))
			acked = 1;
		ps = mkd_now_ms() - t0;
		lim = acked ? 60000 : 1000;
		if (ps >= lim || kq < 0)
			break;
		rem = lim - ps;
		ts = (struct timespec){ (time_t)(rem / 1000),
		                        (long)((rem % 1000) * 1000000) };
		if (kevent(kq, NULL, 0, &ev, 1, &ts) < 0 && errno != EINTR)
			break;
	}
	if (kq >= 0)
		close(kq);
	if (dfd >= 0)
		close(dfd);
done:
	if (use_wsdir) {
		if (ok) {
			int rfd =
				open(rpath, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
			char *body = rfd >= 0 ? read_descriptor(rfd, 0) : NULL;
			if (rfd >= 0)
				close(rfd);
			if (body) {
				write_text(report, body);
				free(body);
			} else {
				ok = 0;
			}
		}
		unlink(rpath);
		if (snprintf(part, sizeof(part), "%s.part", rpath) <
		    (int)sizeof(part))
			unlink(part);
		unlink(ack);
		rmdir(wsdir);
	} else {
		unlink(ack);
	}
	unlink(req);
	return ok ? 0 : -1;
}

static int
run_ws(const char *dy, const char *cmd, const char *ld)
{
	char pid[16], log[PATH_MAX], lb[256], msg[320];

	if (ld && !strcmp(dy, ld) && !sreq(dy, cmd))
		return herr(report);
	snprintf(log, sizeof(log), "%s.log", report);
	snprintf(pid, sizeof(pid), "%d", (int)ws);
	if (spio(AV(injector, pid, (char *)dy), log, 0)) {
		rhead(log, lb, sizeof(lb));
		snprintf(msg, sizeof(msg),
		         "native WindowServer loading failed%s%s",
		         *lb ? ": " : "; see the loader log.", lb);
		return fail1(msg);
	}
	if (sreq(dy, cmd) < 0 &&
	    (spio(AV(injector, "--call", "--existing", pid, (char *)dy,
	             "mkd_menubar_rearm", "rearm"),
	          log, 0) ||
	     sreq(dy, cmd) < 0))
		return fail1("WindowServer did not answer its request "
		             "channel.");
	if (access(report, F_OK) < 0)
		return fail1("the runtime did not report; see the loader log.");
	return herr(report);
}

static char *
record_for_pid(const char *p, pid_t t)
{
	char *l = t ? mkd_read_line(p, 1) : 0, *e, *r = 0;

	if (!l)
		return 0;
	if (strtol(l, &e, 10) == t && e != l && *e == ' ')
		r = copy_string(e + 1);
	free(l);
	return r;
}

static char *
loaded_for_pid(int oi, pid_t t)
{
	char pc[PATH_MAX], *ld;

	snprintf(pc, sizeof(pc), "%s/loaded", sd[oi][0]);
	ld = record_for_pid(pc, t);
	if (ld && *ld && !access(ld, F_OK))
		return ld;
	free(ld);
	return 0;
}

static void
record(const char *c)
{
	char t[1024];

	snprintf(t, sizeof(t), "%d %s\n", (int)ws, c);
	if (mkd_starts(c, "kawase-on") || mkd_starts(c, "kawase-passive"))
		write_text(DEST "/kawase", t);
	else if (!strcmp(c, "kawase-off"))
		unlink(DEST "/kawase");

	if (mkd_starts(c, "outputs-retire"))
		write_text(DEST "/outputs", t);
	else if (!strcmp(c, "outputs-restore") || !strcmp(c, "restore"))
		unlink(DEST "/outputs");

	if (mkd_starts(c, "style-set "))
		write_text(DEST "/style", t);
	else if (!strcmp(c, "style-restore") || !strcmp(c, "restore") ||
	         mkd_starts(c, "outputs-retire "))
		unlink(DEST "/style");
}

static void
sdy(int oi, pid_t p0, const char *kp)
{
	const char *dr = sd[oi][0], *b = kp ? strrchr(kp, '/') : 0, *q;
	char p[PATH_MAX], tx[PATH_MAX + 32], *n;
	size_t st = 0;
	struct dirent *e;
	DIR *d;

	if (p0 > 0 && kp) {
		snprintf(tx, sizeof(tx), "%d %s\n", (int)p0, kp);
		snprintf(p, sizeof(p), "%s/loaded", dr);
		awt(p, tx);
	}
	if (!(d = opendir(dr)))
		return;
	b = b ? b + 1 : kp;
	if (b)
		st = (q = strrchr(b, '.')) ? (size_t)(q - b) : strlen(b);
	while ((e = readdir(d))) {
		n = e->d_name;
		q = strrchr(n, '.');
		if (*n != '.' && q && (!oi || mkd_starts(n, "overview-")) &&
		    (!strcmp(q, ".dylib") ||
		     (!oi && !strcmp(q, ".request"))) &&
		    (!b || (size_t)(q - n) != st || strncmp(n, b, st))) {
			snprintf(p, sizeof(p), "%s/%s", dr, n);
			unlink(p);
		}
	}
	closedir(d);
}

static int
replace(const char *cmd, const char *as, const char *cur, const char *ld)
{
	struct stat sa, sb;
	CC_SHA256_CTX ctx;
	unsigned char dg[32];
	char h[65], stp[80];
	char *bl = record_for_pid(DEST "/kawase", ws);
	char *ou = record_for_pid(DEST "/outputs", ws);
	char *sy = record_for_pid(DEST "/style", ws);
	int st;

	mkd_remove_tree(DEST "/oxygen", 1);
	if (mkd_starts(cmd, "style-set ") && as && *as && !stat(as, &sa) &&
	    S_ISDIR(sa.st_mode) &&
	    (stat(DP, &sb) || sa.st_dev != sb.st_dev ||
	     sa.st_ino != sb.st_ino)) {
		CC_SHA256_Init(&ctx);
		walk(as, 0, "", &ctx);
		CC_SHA256_Final(dg, &ctx);
		mkd_digest_hex(dg, 32, h);
		if (access(DP, F_OK) ||
		    rhead(DEST "/panel.stamp", stp, sizeof(stp)) < 64 ||
		    strncmp(stp, h, 64)) {
			mkd_remove_tree(DP, 1);
			walk(as, DP, "", 0);
			write_text(DEST "/panel.stamp", h);
		}
	}
	if (ld && strcmp(ld, cur) != 0) {
		if (run_ws(ld, "retire", ld)) {
			run_ws(ld, "restore", ld);
			run_ws(ld, "kawase-off", ld);
			run_ws(ld, "outputs-restore", ld);
			run_ws(ld, "style-restore", ld);
		}
		if (bl && !mkd_starts(cmd, "kawase-on") &&
		    !mkd_starts(cmd, "kawase-passive") && !run_ws(cur, bl, ld))
			ld = cur;
		if (ou && !mkd_starts(cmd, "outputs-retire ") &&
		    !is_restore_cmd(cmd) && !run_ws(cur, ou, ld))
			ld = cur;
		if (sy && !mkd_starts(cmd, "style-set ") &&
		    !mkd_starts(cmd, "outputs-retire ") &&
		    !is_restore_cmd(cmd) && !run_ws(cur, sy, ld))
			ld = cur;
	}
	free(bl);
	free(ou);
	free(sy);
	st = run_ws(cur, cmd, ld);
	if (!st)
		record(cmd);
	sdy(0, st ? 0 : ws, cur);
	return st;
}

static int
ovc(pid_t t, const char *dy, const char *vb, const char *arg, char *r,
    size_t n, int allow_s2)
{
	char pid[32], out[PATH_MAX], log[PATH_MAX], msg[512], *e;
	int st, k;

	if (!vb) {
		st = ovc(t, dy, "status", 0, r, n, allow_s2);
		if (st || mkd_starts(r, "PASS:"))
			return st;
		st = ovc(t, dy, "activate", 0, r, n, allow_s2);
		if (st)
			return st;
		return mkd_starts(r, "PASS:") ? 0 : -3;
	}
	if (r && n)
		r[0] = 0;
	snprintf(pid, sizeof(pid), "%d", (int)t);
	snprintf(out, sizeof(out), "%s.overview.out", report);
	snprintf(log, sizeof(log), "%s.overview.log", report);
	unlink(out);
	if (!spio(AV(injector, "--call", "--existing", pid, (char *)dy,
	             "mkd_overview_call", (char *)vb, (char *)arg),
	          out, log)) {
		k = rhead(out, r, n);
		unlink(out);
		if (k <= 0)
			return fail1("overview runtime returned no output");
		if (r[k - 1] != '\n' && (size_t)k + 1 < n) {
			r[k] = '\n';
			r[k + 1] = 0;
		}
		return 0;
	}
	unlink(out);
	e = mkd_read_line(log, 1);
	st = e && strstr(e, "runtime unavailable:") ? -1 : 1;
	if (allow_s2 && st == 1 && e &&
	    strstr(e, "native worker failed at stage 2"))
		st = -2;
	if (st == 1) {
		snprintf(msg, sizeof(msg), "overview runtime call failed%s%s",
		         e && *e ? ": " : "; see the overview log",
		         e && *e ? e : "");
		fail1(msg);
	}
	free(e);
	return st;
}

static void
wait_unload(void)
{
	dispatch_semaphore_t s = dispatch_semaphore_create(0);

	if (s) {
		dispatch_semaphore_wait(s, dispatch_time(DISPATCH_TIME_NOW,
		                                         20 * NSEC_PER_MSEC));
		dispatch_release(s);
	}
}

static int
load_wallpaper_pid(const char *s, char *o, size_t n, pid_t *pid_out)
{
	char c[PATH_MAX], r[4096], pid[32], log[PATH_MAX], *ld;
	int rc, tr, sm, t = mkd_process_named("WindowManager");

	if (pid_out)
		*pid_out = t;
	if (!t)
		return fail1("the wallpaper owner is not running");
	if (access(s, R_OK))
		return fail1("the wallpaper runtime is missing");
	stg(1, s, c);
	snprintf(pid, sizeof(pid), "%d", (int)t);
	snprintf(log, sizeof(log), "%s.overview.log", report);
	if ((ld = loaded_for_pid(1, t))) {
		sm = !strcmp(ld, c);
		rc = ovc(t, ld, sm ? 0 : "restore", 0, r, sizeof(r), 1);
		free(ld);
		if (sm && !rc) {
			sdy(1, t, c);
			if (o && n)
				snprintf(o, n, "%s", r);
			return 0;
		}
		if ((rc == -3 || mkd_starts(r, "ERROR:")) &&
		    !strstr(r, "Overview runtime unloading")) {
			write_text(report, r);
			return 1;
		}
		if (rc > 0)
			return 1;
		if (rc == -3)
			wait_unload();
	}
	for (tr = 0;; tr++) {
		if (spio(AV(injector, pid, c), log, 0))
			return fail1("wallpaper runtime loading failed; see "
			             "the overview log");
		sdy(1, t, c);
		if (!o || !n || !(rc = ovc(t, c, 0, 0, o, n, 0)))
			return 0;
		if (!tr &&
		    (rc == -1 ||
		     (rc == -3 && strstr(o, "Overview runtime unloading")))) {
			wait_unload();
			continue;
		}
		if (rc == -3)
			write_text(report, o);
		else if (rc == -1)
			fail1("wallpaper runtime did not remain loaded");
		return 1;
	}
}

static int
load_wallpaper_into(const char *s, char *o, size_t n)
{
	return load_wallpaper_pid(s, o, n, NULL);
}

static int
cn(const char *s, const char *m)
{
	int d;

	for (; *m; m += 2) {
		for (d = 0; *s >= '0' && *s <= '9'; d++, s++)
			;
		if (d < *m - '0' || d > m[1] - '0' || (m[2] && *s++ != ' '))
			return 0;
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

	if (!strchr(c, ' ') && snprintf(q, sizeof(q), " %s ", c) < 64 &&
	    strstr(vb, q))
		return 1;
	if (mkd_starts(c, "kawase-on ") || mkd_starts(c, "kawase-passive ")) {
		a = strchr(c, ' ') + 1;
		return cn(a, "1215121515") || cn(a, "123312");
	}
	if (mkd_starts(c, "outputs-retire "))
		return cn(c + 15, "131313131315151:") ||
		       cn(c + 15, "13131313131515") || cn(c + 15, "13131313");
	if (mkd_starts(c, "style-set "))
		return valid_json_obj(c + 10);
	if (mkd_starts(c, "overview-tiling "))
		return cn(c + 16, "131311") || cn(c + 16, "1313");
	return 0;
}

static pid_t
cached_ws_pid(void)
{
	char b[64], nm[64];
	long v;
	char *e;
	if (rhead(DEST "/loaded", b, sizeof(b)) <= 0)
		return 0;
	v = strtol(b, &e, 10);
	if (e == b || v <= 1 || v > INT32_MAX ||
	    proc_name((int)v, nm, sizeof(nm)) <= 0 ||
	    strcmp(nm, "WindowServer") != 0)
		return 0;
	return (pid_t)v;
}

static int
run_one(const char *c, const char *rt, const char *as, int skip_ov)
{
	char cur[PATH_MAX], pc[PATH_MAX], r[4096], *ld;
	pid_t wm;
	int st = 1, u, tl, ro, can_load;

	if (mkd_starts(c, "overview-")) {
		if (!strcmp(c, "overview-load")) {
			r[0] = 0;
			if (load_wallpaper_into(overview_dylib_path(rt, cur),
			                        r, sizeof(r)))
				return 1;
			write_text(report, *r ? r :
			                        "PASS: wallpaper runtime "
			                        "loaded.\n");
			return herr(report);
		}
		tl = mkd_starts(c, "overview-tiling ");
		u = c[9] == 'u';
		wm = 0;
		if (tl && load_wallpaper_pid(overview_dylib_path(rt, cur), 0,
		                             0, &wm))
			return 1;
		if (!wm)
			wm = mkd_process_named("WindowManager");
		if ((ld = loaded_for_pid(1, wm))) {
			const char *ov = tl          ? "tiling" :
			                 u           ? "restore" :
			                 c[9] == 't' ? "tiling-status" :
			                               "status";
			st = ovc(wm, ld, ov, tl ? c + 16 : 0, r, sizeof(r), 0);
			free(ld);
			if (!st) {
				write_text(report, r);
				st = herr(report);
				if (st || !u)
					return st;
			}
			if (tl || (st && st != -1))
				return 1;
			if (st == -1 && !u)
				unlink(WD "/loaded");
		} else if (tl)
			return fail1("overview runtime is not loaded");
		if (u) {
			unlink(WD "/loaded");
			sdy(1, 0, 0);
			if (ld && !st)
				return 0;
		}
		write_text(report, "HALT: Overview native fade (runtime not "
		                   "loaded).\n");
		return 0;
	}
	ro = is_restore_cmd(c) || !strcmp(c, "retire") ||
	     mkd_ends(c, "-status", 0) || mkd_ends(c, "-trace", 0);
	snprintf(pc, sizeof(pc), "%s/pieces.tsv", as);
	if (access(rt, F_OK) < 0 || (!ro && access(pc, F_OK) < 0)) {
		fputs("Runtime or panel pieces missing.\n", stderr);
		return 1;
	}
	if (!ws && !(ws = cached_ws_pid()) &&
	    !(ws = mkd_process_named("WindowServer"))) {
		fputs("WindowServer is not running.\n", stderr);
		return 1;
	}
	can_load =
		(mkd_starts(c, "outputs-") &&
		 strcmp(c, "outputs-restore") != 0) ||
		mkd_starts(c, "track-") ||
		(mkd_starts(c, "kawase-") && strcmp(c, "kawase-off") != 0) ||
		(mkd_starts(c, "style-") && strcmp(c, "style-restore") != 0);
	ld = loaded_for_pid(0, ws);
	if (!ro) {
		stg(0, rt, cur);
		if ((mkdir(DP, 0755) < 0 && errno != EEXIST) ||
		    chown(DP, 0, 0) < 0 || chmod(DP, 0755) < 0)
			die("install %s:", DP);
		ensure_popup_anchor_shm();
	} else if (can_load && !ld) {
		stg(0, rt, cur);
	}
	if (can_load && (!ld || (!ro && strcmp(ld, cur) != 0))) {
		st = replace(c, as, cur, ld);
		free(ld);
	} else if (!ld) {
		if (is_restore_cmd(c)) {
			write_text(report,
			           "PASS: Apple's menu bar (the standalone "
			           "bar runtime is not loaded).\n");
			return 0;
		}
		return fail1("the standalone bar runtime is not loaded in "
		             "this WindowServer.");
	} else {
		st = run_ws(ld, c, ld);
		if (!st)
			record(c);
		free(ld);
	}
	if (!st && !skip_ov && mkd_starts(c, "outputs-retire "))
		return load_wallpaper_into(overview_dylib_path(rt, cur), 0, 0);
	return st;
}

int
main(int ac, char *av[])
{
	const char *p;
	int i, ok, batch = ac >= 6 && !strcmp(av[1], "batch");
	int skip_ov = 0, st = 0;
	int s0 = batch ? 5 : 1, s1 = batch ? ac : 2;

	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	if (geteuid()) {
		fputs("mkd-windowserver must run as root.\n", stderr);
		return 1;
	}
	if (ac != 5 && !batch) {
		fputs("usage: mkd-windowserver COMMAND|batch RUNTIME.dylib "
		      "ASSET_DIR REPORT [CMD ...]\n",
		      stderr);
		return 2;
	}
	for (i = 2; i < 5; i++) {
		ok = av[i][0] == '/' && av[i][1] && !strstr(av[i], "..");
		for (p = av[i]; ok && *p; p++)
			ok = isalnum((unsigned char)*p) || strchr("._/ -", *p);
		if (!ok) {
			fprintf(stderr, "Unsafe path: %s\n", av[i]);
			return 2;
		}
	}
	report = av[4];
	snprintf(injector, sizeof(injector), "%.*s/%s",
	         (int)(strrchr(av[2], '/') - av[2]), av[2], "mkd-inject");
	for (i = s0; i < s1; i++) {
		if (batch && !strcmp(av[i], "no-overview")) {
			skip_ov = 1;
			continue;
		}
		if (batch && !strcmp(av[i], "wait-stdin"))
			continue;
		if (!valid_cmd(av[i])) {
			fprintf(stderr, "Unknown command: %s\n", av[i]);
			return 2;
		}
		if (batch && (mkd_starts(av[i], "overview-tiling ") ||
		              !strcmp(av[i], "overview-load")))
			skip_ov = 1;
	}
	for (i = s0; i < s1; i++) {
		int rc;
		if (!strcmp(av[i], "no-overview") ||
		    (st && !is_restore_cmd(av[i])))
			continue;
		if (!strcmp(av[i], "wait-stdin")) {
			char ch = 0;
			ssize_t nr;
			while ((nr = read(0, &ch, 1)) < 0 && errno == EINTR)
				;
			if (nr != 1 || ch != 'G')
				break;
			continue;
		}
		if ((rc = run_one(av[i], av[2], av[3], skip_ov)) && !st)
			st = rc;
	}
	return st;
}
