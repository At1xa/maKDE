#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach/mach.h>
#include <poll.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../util.h"
#include "process.h"

extern char **environ;
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RET(c, v) \
        if (c)    \
        return (v)
#define REP(i, n) for ((i) = 0; (i) < (n); (i)++)
#define FN(r, n, a, ...)    \
        r n a               \
        {                   \
                __VA_ARGS__ \
        }
#define ERR(f, ...) fprintf(stderr, "panel-process: " f "\n", __VA_ARGS__)
#define BASE(p) (strrchr(p, '/') ? strrchr(p, '/') + 1 : (p))
#define PBI(p, i) \
        (proc_pidinfo(p, PROC_PIDTBSDINFO, 0, &(i), sizeof(i)) == sizeof(i))
#define PP(p, b) (proc_pidpath(p, b, sizeof(b)) > 0)
#define FAD(a, b) posix_spawn_file_actions_adddup2(&act, a, b)
#define FAO(d, p, f, m) posix_spawn_file_actions_addopen(&act, d, p, f, m)
#define FAI posix_spawn_file_actions_init
#define FAF posix_spawn_file_actions_destroy
#define SAI posix_spawnattr_init
#define SAF posix_spawnattr_setflags
#define SAD posix_spawnattr_destroy
#define SE strerror(errno)

FN(static int, ident, (pid_t pid, char *o, size_t sz),
   static const char *wd = "SunMonTueWedThuFriSat",
   *mo = "JanFebMarAprMayJunJulAugSepOctNovDec";
   struct proc_bsdinfo bi; struct tm tm; time_t st; int n;
   RET(!PBI(pid, bi),
       errno == ESRCH ? 0 : (ERR("cannot inspect %d: %s", (int)pid, SE), -1));
   RET(bi.pbi_status == SZOMB || bi.pbi_uid != getuid(), 0);
   st = (time_t)bi.pbi_start_tvsec;
   RET(!localtime_r(&st, &tm) || (unsigned)tm.tm_wday > 6 ||
               (unsigned)tm.tm_mon > 11,
       -1);
   n = snprintf(o, sz, "%.3s %.3s %d %02d:%02d:%02d %d", wd + tm.tm_wday * 3,
                mo + tm.tm_mon * 3, tm.tm_mday, tm.tm_hour, tm.tm_min,
                tm.tm_sec, tm.tm_year + 1900);
   return n > 0 && (size_t)n < sz ? 1 : -1;)
FN(static int, record, (const char *p, pid_t *pid, char *st, size_t sz),
   char ln[256], *e;
   long n; FILE * f; size_t l;
   RET(!(f = fopen(p, "r")),
       errno == ENOENT ? 0 : (ERR("cannot read %s", p), -1));
   l = fread(ln, 1, sizeof(ln) - 1, f), fclose(f);
   IF(l && ln[l - 1] == '\n', l--);
   ln[l] = 0, errno = 0, n = strtol(ln, &e, 10);
   RET(e == ln || *ln < '0' || *ln > '9' || *e != ' ' || !e[1] ||
               strchr(e + 1, '\n') || errno || n < 1 || n > 2147483647 ||
               strlen(e + 1) >= sz,
       0);
   return *pid = (pid_t)n, strcpy(st, e + 1), 1;)
FN(static int, alive_at, (pid_t p, const char *st), char b[64];
   int r = ident(p, b, sizeof(b)); return r <= 0 ? r : !strcmp(b, st);)
FN(
	static int, stop_one,
	(pid_t pid, const char *st, int dr, const char *sfx),
	static const int sigs[] = { SIGTERM, SIGKILL };
	char b[64]; int i, r;
	RET(!st && ((r = ident(pid, b, sizeof(b))) <= 0 || ((st = b), 0)), r);
	for (i = 0, r = 1; r && i < (dr > 0 ? 1 : 2); i++) {
		if ((r = alive_at(pid, st)) <= 0)
			break;
		RET(kill(-pid, sigs[i]) < 0 && kill(pid, sigs[i]) < 0 &&
		            errno != ESRCH,
		    (ERR("cannot signal %d: %s", (int)pid, SE), -1));
		RET(mak4_exit_wait(pid, dr > 0 ? dr : 1000) < 0, -1);
		r = alive_at(pid, st);
	} return r ?
		(ERR("%d did not stop%s", (int)pid, sfx), -1) :
		0;)
FN(int, mak4_panel_alive, (const char *p), char st[256]; pid_t pid;
   int r = record(p, &pid, st, sizeof(st));
   return r <= 0 ? r : alive_at(pid, st);)
FN(int, mak4_panel_stop, (const char *p, int dr), char st[256]; pid_t pid;
   int r = record(p, &pid, st, sizeof(st));
   RET(r < 0 || (r && stop_one(pid, st, dr, "; retaining its PID record") < 0),
       -1);
   RET(unlink(p) < 0 && errno != ENOENT, (ERR("cannot remove %s", p), -1));
   return 0;)
FN(int, mak4_mach_service_alive, (const char *nm),
   mach_port_t pt = MACH_PORT_NULL;
   RET(!nm || !*nm || bootstrap_look_up(bootstrap_port, nm, &pt), 0);
   IF(pt != MACH_PORT_NULL, mach_port_deallocate(mach_task_self(), pt));
   return 1;)
FN(
	static int, has_arg, (pid_t pid, const char *want),
	int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid }, ok = 0;
	size_t len = 0, p, e; int32_t ac, a; char *b;
	RET(sysctl(mib, 3, 0, &len, 0, 0) || len <= 4 || !(b = malloc(len)),
	    0);
	if (!sysctl(mib, 3, b, &len, 0, 0) && len > 4) {
		memcpy(&ac, b, 4);
		for (p = 4; p < len && b[p]; p++)
			;
		for (; p < len && !b[p]; p++)
			;
		for (a = 0; a < ac && p < len && !ok; a++, p = e + 1) {
			for (e = p; e < len && b[e]; e++)
				;
			ok = e < len && !strcmp(b + p, want);
		}
	} return free(b),
	ok;)
int
mak4_panel_stop_matching(const char *exe, const char *arg, int dr)
{
	uid_t uid = getuid();
	pid_t self = getpid(), *ps, tg[256], pid, t, ppid;
	struct proc_bsdinfo bi, pi;
	char p[PROC_PIDPATHINFO_MAXSIZE], pp[PROC_PIDPATHINFO_MAXSIZE];
	size_t cap;
	int n, cnt, i, j, nt = 0, rc = 0;
	RET(!exe || !*exe || (n = proc_listallpids(0, 0)) <= 0, 0);
	RET(!(ps = calloc((cap = (size_t)n + 64), sizeof(*ps))), -1);
	if ((cnt = proc_listallpids(ps, (int)(cap * sizeof(*ps)))) <= 0)
		return free(ps), 0;
	IF((size_t)cnt > cap, cnt = (int)cap);
	for (i = 0; i < cnt; i++) {
		pid = ps[i];
		if (pid <= 1 || pid == self || !PBI(pid, bi) ||
		    bi.pbi_status == SZOMB || bi.pbi_uid != uid ||
		    !PP(pid, p) || strcmp(BASE(p), exe) ||
		    !strncmp(p, "/tmp/", 5) ||
		    !strncmp(p, "/private/tmp/", 13) ||
		    strstr(p, "/T/mak4-") || (arg && !has_arg(pid, arg)))
			continue;
		ppid = (pid_t)bi.pbi_ppid, t = pid;
		IF(ppid > 1 && PBI(ppid, pi) && pi.pbi_status != SZOMB &&
		           pi.pbi_uid == uid && PP(ppid, pp) &&
		           !strcmp(BASE(pp), "panel-session"),
		   t = ppid);
		for (j = 0; j < nt && tg[j] != t; j++)
			;
		IF(j == nt && nt < 256, tg[nt++] = t);
	}
	REP(i, nt) IF(stop_one(tg[i], 0, dr, "") < 0, rc = -1);
	return free(ps), rc;
}
pid_t
mak4_panel_spawn(const char *path, const char *log, char *const argv[], int ms,
                 int srv)
{
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	struct pollfd pfd;
	char **env, st[64], c;
	const char *err = 0;
	uint64_t dl, now;
	pid_t pid = -1;
	FILE *f;
	size_t n, i, j;
	ssize_t wn;
	int fd[3] = { -1, -1, srv }, acked = 0, r;
	if (mak4_panel_alive(path)) {
		ERR("%s is already running", path);
		goto out;
	}
	if (pipe(fd) < 0 || fcntl(fd[0], F_SETFD, FD_CLOEXEC) < 0 ||
	    fcntl(fd[1], F_SETFD, FD_CLOEXEC) < 0) {
		perror("panel-process: readiness pipe");
		goto out;
	}
	for (n = 0; environ[n]; n++)
		;
	if (!(env = calloc(n + 2, sizeof(*env)))) {
		perror("panel-process");
		goto out;
	}
	env[0] = "MAK4_PANEL_READY_FD=3", j = 1;
	REP(i, n)
	IF(strncmp(environ[i], "MAK4_PANEL_READY_FD=", 20) &&
	           strncmp(environ[i], "MAK4_PANEL_SERVING_FD=", 22),
	   env[j++] = environ[i]);
	FAI(&act), FAD(fd[1], 3), FAO(0, "/dev/null", O_RDONLY, 0);
	FAO(1, log, O_WRONLY | O_CREAT | O_TRUNC, 0600), FAD(1, 2);
	SAI(&attr),
		SAF(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSID);
	IF((errno = posix_spawnp(&pid, argv[0], &act, &attr, argv, env)),
	   (ERR("cannot launch %s: %s", argv[0], SE), pid = -1));
	FAF(&act), SAD(&attr), free(env), close(fd[1]), fd[1] = -1;
	if (pid <= 0)
		goto out;
	pfd = (struct pollfd){ fd[0], POLLIN, 0 };
	for (dl = mak4_now_ms() + (ms > 0 ? (uint64_t)ms : 0); !err;) {
		if ((now = mak4_now_ms()) >= dl)
			err = "startup timed out";
		else if ((r = poll(&pfd, 1, (int)(dl - now))) < 0 &&
		         errno != EINTR)
			err = "cannot wait for readiness";
		else if (r > 0) {
			while ((r = (int)read(fd[0], &c, 1)) < 0 &&
			       errno == EINTR)
				;
			if (r == 1 && (c == 'R' || (c == 'S' && !acked))) {
				acked |= c == 'S';
				if (fd[2] >= 0) {
					while ((wn = write(fd[2], "S", 1)) <
					               0 &&
					       errno == EINTR)
						;
					close(fd[2]), fd[2] = -1;
					IF(wn != 1, err = "cannot acknowledge "
					                  "transport");
				}
				if (c == 'R')
					break;
			} else
				err = "exited before ready";
		}
	}
	if (!err) {
		if (ident(pid, st, sizeof(st)) != 1 || !(f = fopen(path, "w")))
			err = "cannot record process";
		else {
			int werr = fprintf(f, "%d %s\n", (int)pid, st) < 0;
			if (fclose(f) || werr)
				err = "cannot record process";
		}
	}
	if (err) {
		ERR("%s; see %s", err, log);
		if (!waitpid(pid, 0, WNOHANG)) {
			kill(pid, SIGTERM);
			IF(mak4_exit_wait(pid, ms) != 1 &&
			           kill(-pid, SIGKILL) < 0,
			   kill(pid, SIGKILL));
			while (waitpid(pid, 0, 0) < 0 && errno == EINTR)
				;
		}
		pid = -1;
	}
out:
	REP(i, 3) IF(fd[i] >= 0, close(fd[i]));
	return pid;
}
