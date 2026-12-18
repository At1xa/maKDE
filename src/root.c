/* mkd-root: root broker for allowlisted mkd commands and task ports. */
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach/mach.h>
#include <dirent.h>
#include <pthread.h>
#include <pwd.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "inject/task-port.h"
#include "util.h"
#define MX 65536
#define MP(f, ...) mach_port_##f(__VA_ARGS__)
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define SC(a, b) (!strcmp((a), (b)))
#define permitted(c) path_in(root, al, 3, (c), NULL)
#define mkd_root_task_permitted(r, c) path_in((r), al + 3, 5, (c), NULL)
static const char *al[8] = { "build/mkd-windowserver", "build/appicon-core",
                             "build/foldericon-core",  "build/mkd-inject",
                             "build/mkd-reclaim",      "build/window-buttons",
                             "build/menubar-status",   "build/panel-items" };
static const char *root;
static uid_t owner;
static int
fullio(int f, void *b, size_t n, int o)
{
	char *p = b;
	ssize_t r;
	for (; n; W(r > 0, (p += r, n -= (size_t)r)))
		if ((errno = 0, r = o ? write(f, p, n) : read(f, p, n)) <= 0 &&
		    errno != EINTR)
			return -1;
	return 0;
}
static int
unix_sock(const char *p, struct sockaddr_un *s)
{
	memset(s, 0, sizeof(*s));
	s->sun_family = AF_UNIX;
	return strlen(p) >= sizeof(s->sun_path) ?
	               -1 :
	               (strcpy(s->sun_path, p),
	                socket(AF_UNIX, SOCK_STREAM, 0));
}
static int
uc(const char *p, long t)
{
	struct sockaddr_un sa;
	struct timeval tv = { t, 0 };
	int s = unix_sock(p, &sa), o = 1;
	I(s < 0, return -1);
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &o, sizeof(o));
	W(t, (setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)),
	      setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv))));
	while (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		I(errno != EINTR, return close(s), -1);
	return s;
}
static int
fx(int s, int o, uint32_t *l, int f[3], int *g)
{
	char ct[CMSG_SPACE(12)] = { 0 };
	struct iovec iv = { l, 4 };
	struct msghdr m = { 0, 0, &iv, 1, ct, sizeof(ct), 0 };
	struct cmsghdr *cm;
	ssize_t n;
	if (o)
		return cm = CMSG_FIRSTHDR(&m), cm->cmsg_level = SOL_SOCKET,
		       cm->cmsg_type = SCM_RIGHTS, cm->cmsg_len = CMSG_LEN(12),
		       memcpy(CMSG_DATA(cm), f, 12),
		       sendmsg(s, &m, 0) == 4 ? 0 : -1;
	while ((n = recvmsg(s, &m, MSG_WAITALL)) < 0 && errno == EINTR)
		;
	I(n != 4, return -1);
	cm = CMSG_FIRSTHDR(&m);
	*g = cm && cm->cmsg_type == SCM_RIGHTS && cm->cmsg_len == CMSG_LEN(12);
	W(*g, memcpy(f, CMSG_DATA(cm), 12));
	return 0;
}
static int
owned_safe(const char *p, mode_t type)
{
	struct stat st;
	return !lstat(p, &st) && (st.st_mode & S_IFMT) == type &&
	       (st.st_uid == owner || st.st_uid == 0) && !(st.st_mode & 0022);
}
static int
runtime_path_in(const char *const *ls, size_t n, const char *r)
{
	struct passwd *pw = getpwuid(owner);
	char cf[PATH_MAX], rcd[PATH_MAX], rdir[PATH_MAX], rdy[PATH_MAX];
	const char *p, *h, *tail;
	size_t rl, i;
	I(!pw || !pw->pw_dir || !*pw->pw_dir ||
	          snprintf(cf, PATH_MAX, "%s/Library/Caches/makde",
	                   pw->pw_dir) >= PATH_MAX ||
	          !realpath(cf, rcd) || !owned_safe(rcd, S_IFDIR),
	  return 0);
	rl = strlen(rcd);
	I(strncmp(r, rcd, rl) || strncmp(r + rl, "/runtime-", 9), return 0);
	h = r + rl + 9;
	for (i = 0; i < 16; i++)
		I(!((h[i] >= '0' && h[i] <= '9') ||
		    (h[i] >= 'a' && h[i] <= 'f')),
		  return 0);
	I(h[16] != '/', return 0);
	p = h + 16;
	tail = p + 1;
	I((size_t)(p - r) >= PATH_MAX ||
	          snprintf(rdir, PATH_MAX, "%.*s", (int)(p - r), r) >=
	                  PATH_MAX ||
	          snprintf(rdy, PATH_MAX, "%s/.ready", rdir) >= PATH_MAX ||
	          !owned_safe(rdir, S_IFDIR) || !owned_safe(rdy, S_IFREG) ||
	          !owned_safe(r, S_IFREG),
	  return 0);
	for (i = 0; i < n; i++)
		if (SC(tail, ls[i]))
			return 1;
	return 0;
}
static int
dev_path_in(const char *const *ls, size_t n, const char *r)
{
	struct passwd *pw = getpwuid(owner);
	char hd[PATH_MAX], dir[PATH_MAX], mk[PATH_MAX], mc[PATH_MAX];
	size_t hl, rl, i;
	I(!pw || !pw->pw_dir || !*pw->pw_dir || !realpath(pw->pw_dir, hd),
	  return 0);
	hl = strlen(hd);
	rl = strlen(r);
	I(rl <= hl || strncmp(r, hd, hl) || r[hl] != '/', return 0);
	for (i = 0; i < n; i++) {
		size_t ll = strlen(ls[i]);
		if (rl > ll + 1 && r[rl - ll - 1] == '/' &&
		    SC(r + rl - ll, ls[i])) {
			int dl = (int)(rl - ll - 1);
			if (dl <= 0 || dl >= PATH_MAX ||
			    snprintf(dir, PATH_MAX, "%.*s", dl, r) >=
			            PATH_MAX ||
			    snprintf(mk, PATH_MAX, "%s/Makefile", dir) >=
			            PATH_MAX ||
			    snprintf(mc, PATH_MAX, "%s/src/mkd.c", dir) >=
			            PATH_MAX)
				return 0;
			return owned_safe(dir, S_IFDIR) &&
			       owned_safe(mk, S_IFREG) &&
			       owned_safe(mc, S_IFREG) &&
			       owned_safe(r, S_IFREG);
		}
	}
	return 0;
}
static int
path_in(const char *d, const char *const *ls, size_t n, const char *c,
        char out[PATH_MAX])
{
	char w[PATH_MAX], p[PATH_MAX], r[PATH_MAX];
	size_t i;
	int ok = 0;
	I(!d || !*d || !c || !*c || !realpath(c, r), return 0);
	for (i = 0; i < n; i++)
		if (snprintf(p, PATH_MAX, "%s/%s", d, ls[i]) < PATH_MAX &&
		    realpath(p, w) && SC(w, r)) {
			ok = 1;
			break;
		}
	if (!ok && d == root)
		ok = runtime_path_in(ls, n, r) || dev_path_in(ls, n, r);
	if (ok && out)
		snprintf(out, PATH_MAX, "%s", r);
	return ok;
}
static void
handle(int c)
{
	char b[MX + 1], *av[MX / 2 + 1], *p, *e, cp[4096], resolved[PATH_MAX];
	struct rusage ru;
	struct proc_bsdinfo bi;
	struct mkd_task_rep rp;
	ipc_info_space_t in;
	ipc_info_name_array_t nm;
	ipc_info_tree_name_array_t tr;
	unsigned cn, nt, j, dp, ob = 0, ln, ct = 0, tt = 0, rm = 0, ex, nn,
				na = 0, u, gd;
	int64_t pk = 0;
	int f[3], g, ac = 0, st, o = 1, i, ps, cd = 1, pid, cp0 = 0, tp = 0,
		     kr = 0;
	setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &o, sizeof(o));
	W(getpeereid(c, &u, &gd) < 0 || u != owner || fx(c, 0, &ln, f, &g) < 0,
	  _exit(1));
	if (ln != MKD_ROOT_TASK_MAGIC) {
		W(ln > MX || !g || fullio(c, b, ln, 0) < 0, _exit(1));
		for (b[ln] = 0, e = b + ln, p = b + strlen(b) + 1; p < e;
		     p += strlen(p) + 1) {
			if (ac >= MX / 2)
				_exit(1);
			av[ac++] = p;
		}
		av[ac] = NULL;
		if (!ac)
			cd = 0;
		else if (!path_in(root, al, 3, av[0], resolved)) {
			dprintf(f[2], "mkd-root: not a mkd root command: %s\n",
			        av[0]);
			cd = 126;
		} else if (!(pid = fork())) {
			int k;
			dup2(f[0], 0);
			dup2(f[1], 1);
			dup2(f[2], 2);
			for (k = 0; k < 3; k++)
				if (f[k] > 2 && (!k || f[k] != f[0]) &&
				    (k < 2 || f[k] != f[1]))
					close(f[k]);
			if (c > 2)
				close(c);
			W(chdir(b) < 0, chdir("/"));
			execv(resolved, av);
			dprintf(2, "mkd-root: %s: %s\n", resolved,
			        strerror(errno));
			_exit(127);
		} else if (pid > 0) {
			pid_t wr;
			while ((wr = wait4(pid, &st, 0, &ru)) < 0 &&
			       errno == EINTR)
				;
			if (wr == pid) {
				cd = WIFEXITED(st) ? WEXITSTATUS(st) :
				                     128 + WTERMSIG(st);
				pk = ru.ru_maxrss;
			}
		}
		fullio(c, &cd, 4, 1);
		fullio(c, &pk, 8, 1);
		_exit(0);
	}
	W(fullio(c, &tp, 4, 0) < 0, _exit(0));
	if (!tp) {
		struct proc_taskinfo ti;
		pid_t dp = getppid();
		if (dp <= 1 || proc_pidinfo(dp, PROC_PIDTASKINFO, 0, &ti,
		                            sizeof(ti)) != sizeof(ti))
			dp = getpid();
		if (proc_pidinfo(dp, PROC_PIDTASKINFO, 0, &ti, sizeof(ti)) ==
		    sizeof(ti)) {
			uint64_t kb = ti.pti_resident_size >> 10;
			rm = kb >= UINT32_MAX ? UINT32_MAX - 1 : (uint32_t)kb;
		}
		goto rep;
	}
	if (getsockopt(c, SOL_LOCAL, LOCAL_PEERPID, &cp0, &(socklen_t){ 4 }) ||
	    cp0 <= 0 || proc_pidpath(cp0, cp, 4096) <= 0 ||
	    !mkd_root_task_permitted(root, cp))
		kr = KERN_NO_ACCESS;
	else if (tp < 0 ||
	         proc_pidinfo(tp, PROC_PIDTBSDINFO, 0, &bi, sizeof(bi)) !=
	                 sizeof(bi) ||
	         bi.pbi_uid != owner)
		kr = KERN_INVALID_ARGUMENT;
	I(kr, goto rep);
	I((kr = task_for_pid(mach_task_self(), cp0, &ct)) ||
	          (kr = task_for_pid(mach_task_self(), tp, &tt)),
	  goto dun);
	for (i = 0; i < 128 &&
	            !(kr = MP(allocate, ct, MACH_PORT_RIGHT_DEAD_NAME, &na));
	     i++) {
		MP(deallocate, ct, na);
		kr = MP(insert_right, ct, na, tt, MACH_MSG_TYPE_COPY_SEND);
		I(kr != KERN_NAME_EXISTS && kr != KERN_FAILURE,
		  W(!kr, rm = na);
		  break);
	}
	I(kr != KERN_RIGHT_EXISTS, goto dun);
	for (ps = 0; ps < 2; ps++) {
		I((kr = MP(space_info, ps ? ct : mach_task_self(), &in, &nm,
		           &cn, &tr, &nt)),
		  break);
		W(nt, vm_deallocate(mach_task_self(), (vm_address_t)tr,
		                    nt * sizeof(*tr)));
		kr = KERN_INVALID_NAME;
		for (j = 0; j < cn && (ps ? kr : !ob); j++) {
			I(!(nm[j].iin_type & MACH_PORT_TYPE_SEND), continue);
			nn = nm[j].iin_name;
			I(!ps, W(nn == tt, ob = nm[j].iin_object); continue);
			if (nm[j].iin_object != ob ||
			    MP(extract_right, ct, nn, MACH_MSG_TYPE_COPY_SEND,
			       &ex, &dp))
				continue;
			W(ex == tt && dp == MACH_MSG_TYPE_PORT_SEND &&
			          !(kr = MP(mod_refs, ct, nn, 0, 1)),
			  rm = nn);
			MP(deallocate, mach_task_self(), ex);
		}
		vm_deallocate(mach_task_self(), (vm_address_t)nm,
		              cn * sizeof(*nm));
		I(!ob, kr = KERN_INVALID_NAME; break);
	}
dun:
	W(MACH_PORT_VALID(tt), MP(deallocate, mach_task_self(), tt)),
		W(MACH_PORT_VALID(ct), MP(deallocate, mach_task_self(), ct));
rep:
	rp.kr = kr == KERN_NOT_SUPPORTED ? KERN_FAILURE : kr,
	rp.port = !kr && MACH_PORT_VALID(rm) ? rm : 0;
	fullio(c, &rp, sizeof(rp), 1);
	_exit(0);
}
static int
ping_task_broker(const char *p)
{
	struct mkd_task_req q = { MKD_ROOT_TASK_MAGIC, 0 };
	struct mkd_task_rep r;
	int s = uc(p, 2), ok;
	return s < 0 ? 1 :
	               (ok = !fullio(s, &q, 8, 1) && !fullio(s, &r, 8, 0) &&
	                     !r.kr,
	                close(s), !ok);
}
static int
run(const char *p, int ac, char **av)
{
	char cwd[PATH_MAX], b[MX];
	const char *f;
	FILE *fp;
	uint32_t ln = 0;
	int64_t pk;
	int s, cd, fd[3] = { 0, 1, 2 }, i;
	size_t n;
	W(!getcwd(cwd, PATH_MAX), strcpy(cwd, "/"));
	for (i = -1; i < ac; i++) {
		n = strlen(i < 0 ? cwd : av[i]) + 1;
		I(ln + n > MX, return 2);
		memcpy(b + ln, i < 0 ? cwd : av[i], n);
		ln += (uint32_t)n;
	}
	I((s = uc(p, 0)) < 0, return 1);
	if (fx(s, 1, &ln, fd, 0) < 0 || fullio(s, b, ln, 1) < 0 ||
	    fullio(s, &cd, 4, 0) < 0) {
		close(s);
		return 1;
	}
	W(!fullio(s, &pk, 8, 0) && (f = getenv("MKD_PEAK")) &&
	          (fp = fopen(f, "a")),
	  (fprintf(fp, "%lld\n", (long long)pk), fclose(fp)));
	return close(s), !ac && !cd ? ping_task_broker(p) : cd;
}
static void
reap_pidfile(const char *pp, const char *sk, const char *self_pp)
{
	char ex[4096], sp[PATH_MAX];
	const char *dot;
	size_t l;
	int i;
	pid_t old;
	long v;
	FILE *fp;
	if ((fp = fopen(pp, "r"))) {
		i = fscanf(fp, "%ld", &v);
		fclose(fp);
		old = (pid_t)v;
		if (i == 1 && v > 1 && v <= INT32_MAX && old != getpid() &&
		    proc_pidpath(old, ex, 4096) > 0 &&
		    (l = strlen(ex)) >= sizeof("/mkd-root") - 1 &&
		    SC(ex + l - (sizeof("/mkd-root") - 1), "/mkd-root") &&
		    (!kill(old, SIGTERM) || errno == ESRCH)) {
			if (mkd_exit_wait(old, 500) != 1 &&
			    !kill(old, SIGKILL))
				mkd_exit_wait(old, 250);
		}
	}
	if (strcmp(pp, self_pp)) {
		unlink(pp);
		dot = strrchr(pp, '.');
		if (dot &&
		    snprintf(sp, PATH_MAX, "%.*s.sock", (int)(dot - pp), pp) <
		            PATH_MAX &&
		    strcmp(sp, sk))
			unlink(sp);
	}
}
static void
reap_siblings(const char *d, const char *sk, const char *self_pp)
{
	const char *base, *p;
	char ep[PATH_MAX], pr[PATH_MAX];
	size_t ulen, nl;
	DIR *dp;
	struct dirent *de;
	base = strrchr(sk, '/'), base = base ? base + 1 : sk;
	for (p = base; *p >= '0' && *p <= '9'; p++)
		;
	if (p == base || (*p != '.' && *p != '-') || !(dp = opendir(d))) {
		if (*self_pp)
			reap_pidfile(self_pp, sk, self_pp);
		return;
	}
	ulen = (size_t)(p - base);
	while ((de = readdir(dp))) {
		if (strncmp(de->d_name, base, ulen) ||
		    (de->d_name[ulen] != '.' && de->d_name[ulen] != '-'))
			continue;
		nl = strlen(de->d_name);
		if (nl > 4 && SC(de->d_name + nl - 4, ".pid") &&
		    snprintf(ep, PATH_MAX, "%s/%s", d, de->d_name) < PATH_MAX)
			reap_pidfile(ep, sk, self_pp);
	}
	rewinddir(dp);
	while ((de = readdir(dp))) {
		if (strncmp(de->d_name, base, ulen) ||
		    (de->d_name[ulen] != '.' && de->d_name[ulen] != '-'))
			continue;
		nl = strlen(de->d_name);
		if (nl > 5 && SC(de->d_name + nl - 5, ".sock") &&
		    snprintf(ep, PATH_MAX, "%s/%s", d, de->d_name) <
		            PATH_MAX &&
		    strcmp(ep, sk) &&
		    snprintf(pr, PATH_MAX, "%s/%.*s.pid", d, (int)(nl - 5),
		             de->d_name) < PATH_MAX &&
		    access(pr, F_OK) != 0)
			unlink(ep);
	}
	closedir(dp);
}
int
main(int ac, char *av[])
{
	struct sockaddr_un sa;
	char d[PATH_MAX], pp[PATH_MAX], *sl;
	const char *sk;
	size_t n;
	int s, c, i, pid;
	FILE *fp;
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	I(ac >= 3 && SC(av[1], "run"), return run(av[2], ac - 3, av + 3));
	if (ac < 5 || !SC(av[1], "serve")) {
		fputs("usage: mkd-root serve SOCKET UID ROOT\n"
		      "       mkd-root run SOCKET [COMMAND "
		      "[ARG...]]\n",
		      stderr);
		return 2;
	}
	sk = av[2];
	owner = (uid_t)strtoul(av[3], 0, 10);
	root = av[4];
	n = strlen(sk);
	snprintf(d, PATH_MAX, "%s", sk);
	sl = strrchr(d, '/');
	sl ? (void)(sl[sl == d ? 1 : 0] = 0) : (void)strcpy(d, ".");
	if ((mkdir(d, 0755) < 0 && errno != EEXIST) ||
	    (s = unix_sock(sk, &sa)) < 0)
		return 1;
	W(n >= 5 && SC(sk + n - 5, ".sock"), n -= 5);
	W(snprintf(pp, PATH_MAX, "%.*s.pid", (int)n, sk) >= PATH_MAX, *pp = 0);
	reap_siblings(d, sk, pp);
	unlink(sk);
	if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
	    chown(sk, owner, (gid_t)-1) < 0 || chmod(sk, 0600) < 0 ||
	    listen(s, 16) < 0) {
		perror("mkd-root");
		close(s);
		return 1;
	}
	if ((pid = fork()) != 0) {
		W(pid > 0 && *pp && (fp = fopen(pp, "w")),
		  (fprintf(fp, "%d\n", (int)pid), fclose(fp)));
		_exit(pid < 0);
	}
	setsid();
	signal(SIGTERM, SIG_DFL);
	i = open("/dev/null", O_RDWR);
	W(i >= 0, (dup2(i, 0), dup2(i, 1), dup2(i, 2), W(i > 2, close(i))));
	signal(SIGCHLD, SIG_IGN);
	for (;;) {
		if ((c = accept(s, 0, 0)) < 0) {
			if (errno == EINTR || errno == ECONNABORTED ||
			    errno == EAGAIN || errno == EWOULDBLOCK)
				continue;
			break;
		}
		W(!fork(), (signal(SIGCHLD, SIG_DFL), close(s), handle(c)));
		close(c);
	}
	close(s);
	return 0;
}
