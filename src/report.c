/*
 * mak4-report: the boot log of mak4 on, off and status, without forking Bash
 * once per value (mak4 run_all).
 *
 *   mak4-report row DIR LABEL NAME [SPEC ...] [-- LABEL NAME [SPEC ...]] ...
 *   mak4-report realtime DIR START_MS
 *
 * row prints a module's line from its job files in DIR: NAME (output),
 * NAME.rc, NAME.time ("start end" ms) and NAME.peak (peak RSS lines from
 * mak4-stat). NAME "-" has no job. Each "--" adds a part, printed nested
 * under the module; a part without output of its own takes the module's
 * result. The output decides the state: ERROR or a non-zero rc fails,
 * "OFF:" is off (shown as STOP), "PASS:" is on, and "(unchanged)" means
 * nothing was done, so no time, peak or process is shown. A row without any
 * job is on while one of its processes runs. SPEC names the processes a
 * module started or injected into:
 *   app NAME            the first process called NAME
 *   pidfile PATH LABEL  mak4's process recorded in PATH ("pid start"), if it
 *                       still runs
 *   cmd PREFIX LABEL    the first process whose command line begins PREFIX
 *   exe PATH LABEL      the first process running PATH (root processes, whose
 *                       arguments are not readable)
 *   pidlist FILE        the running processes whose PIDs FILE lists
 *   output              the "NAME [PID]" lines of the output
 * Resident memory counts mak4's own processes (pidfile, cmd, exe). realtime
 * prints the run's wall-clock time, its largest peak and the memory of every
 * process mak4 leaves running, each counted once.
 */
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <libproc.h>
#include <locale.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <xlocale.h>

#include "util.h"

#define MAXPROCS 64
#define MAXPARTS 8
#define NAMEWIDTH 24

enum { OK, FAIL, OFF };

struct proc {
	pid_t pid;
	char name[2 * MAXCOMLEN + 1];
	int own;
};

struct entry {
	const char *label;
	char *out;
	int state, timed;
	unsigned long long start, end, peak;
	struct proc procs[MAXPROCS];
	int np;
};

static void usage(void);
static char *slurp(const char *file);
static char *path(const char *dir, const char *name, const char *suffix);
static struct kinfo_proc *processes(size_t *n);
static pid_t byname(const char *name);
static int command(pid_t pid, char *out, size_t size);
static pid_t bycommand(const char *prefix);
static pid_t byexe(const char *exe);
static pid_t bypidfile(const char *file);
static uint64_t rss(pid_t pid);
static void megabytes(uint64_t bytes, char *out, size_t size);
static void explain(const char *out);
static unsigned long long largest(const char *file);
static void add(struct entry *e, pid_t pid, const char *name, int own);
static void addpidlist(struct entry *e, const char *file);
static void addoutput(struct entry *e, const char *out);
static void measure(const char *dir, const char *name, char **spec, int nspec,
    const struct entry *parent, struct entry *e);
static uint64_t memory(const struct entry *e);
static void header(const char *dir);
static void print(const struct entry *e, const char *prefix, int listprocs);
static void record(const char *dir, const struct entry *e);
static int row(const char *dir, int argc, char **argv);
static int realtime(const char *dir, const char *start);

char *argv0;
static int colour;

static void
usage(void)
{
	fprintf(stderr, "usage: %s row DIR LABEL NAME [SPEC ...] "
	    "[-- LABEL NAME [SPEC ...]] ...\n"
	    "       %s realtime DIR START_MS\n", argv0, argv0);
	exit(2);
}

/* The file's contents, NUL-terminated, or NULL if it cannot be read. */
static char *
slurp(const char *file)
{
	FILE *fp;
	char *buf = NULL;
	size_t n = 0, cap = 0, r;

	if (!(fp = fopen(file, "r")))
		return NULL;
	do {
		if (n + 4097 > cap) {
			cap = (n + 4097) * 2;
			buf = erealloc(buf, cap);
		}
		r = fread(buf + n, 1, 4096, fp);
		n += r;
	} while (r > 0);
	fclose(fp);
	buf[n] = '\0';
	return buf;
}

static char *
path(const char *dir, const char *name, const char *suffix)
{
	size_t n = strlen(dir) + strlen(name) + strlen(suffix) + 2;
	char *p = emalloc(n);

	snprintf(p, n, "%s/%s%s", dir, name, suffix);
	return p;
}

/* Every process, from the kernel's table as pgrep reads it. */
static struct kinfo_proc *
processes(size_t *n)
{
	int mib[3] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL};
	struct kinfo_proc *list = NULL;
	size_t len = 0;

	for (;;) {
		if (sysctl(mib, 3, NULL, &len, NULL, 0))
			die("sysctl kern.proc:");
		len += len / 8;
		list = erealloc(list, len);
		if (!sysctl(mib, 3, list, &len, NULL, 0))
			break;
		if (errno != ENOMEM)
			die("sysctl kern.proc:");
	}
	*n = len / sizeof(*list);
	return list;
}

/*
 * pgrep -x NAME | head -1: the lowest PID called NAME. The kernel keeps the
 * first MAXCOMLEN characters; a longer name is confirmed with proc_name.
 */
static pid_t
byname(const char *name)
{
	struct kinfo_proc *list;
	char full[2 * MAXCOMLEN + 1];
	const char *comm;
	size_t i, n;
	pid_t pid, best = 0;
	int match;

	list = processes(&n);
	for (i = 0; i < n; i++) {
		pid = list[i].kp_proc.p_pid;
		comm = list[i].kp_proc.p_comm;
		if (pid <= 0 || (best && pid >= best))
			continue;
		if (strlen(name) <= MAXCOMLEN)
			match = !strcmp(comm, name);
		else
			match = !strncmp(comm, name, MAXCOMLEN) &&
			    proc_name(pid, full, sizeof(full)) > 0 &&
			    !strcmp(full, name);
		if (match)
			best = pid;
	}
	free(list);
	return best;
}

/* The process's arguments joined by spaces, as pgrep -f matches them. */
static int
command(pid_t pid, char *out, size_t size)
{
	static char *buf;
	static size_t max;
	int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid};
	int argmax[2] = {CTL_KERN, KERN_ARGMAX};
	int argc, i, value;
	char *p, *end;
	size_t len, n, o = 0;

	if (!buf) {
		len = sizeof(value);
		if (sysctl(argmax, 2, &value, &len, NULL, 0))
			die("sysctl kern.argmax:");
		max = (size_t)value;
		buf = emalloc(max);
	}
	len = max;
	if (sysctl(mib, 3, buf, &len, NULL, 0) || len < sizeof(int))
		return -1;
	memcpy(&argc, buf, sizeof(int));
	end = buf + len;
	p = buf + sizeof(int);
	/* Skip the executable path and its padding. */
	p += strnlen(p, end - p);
	while (p < end && !*p)
		p++;
	for (i = 0; i < argc && p < end; i++) {
		n = strnlen(p, end - p);
		if (o + n + 2 > size)
			return -1;
		if (i)
			out[o++] = ' ';
		memcpy(out + o, p, n);
		o += n;
		p += n + 1;
	}
	out[o] = '\0';
	return 0;
}

/* pgrep -f "^PREFIX" | head -1 */
static pid_t
bycommand(const char *prefix)
{
	struct kinfo_proc *list;
	char cmd[8192];
	size_t i, n;
	pid_t pid, best = 0;

	list = processes(&n);
	for (i = 0; i < n; i++) {
		pid = list[i].kp_proc.p_pid;
		if (pid <= 0 || (best && pid >= best))
			continue;
		if (!command(pid, cmd, sizeof(cmd)) &&
		    !strncmp(cmd, prefix, strlen(prefix)))
			best = pid;
	}
	free(list);
	return best;
}

static pid_t
byexe(const char *exe)
{
	struct kinfo_proc *list;
	char p[PROC_PIDPATHINFO_MAXSIZE];
	size_t i, n;
	pid_t pid, best = 0;

	list = processes(&n);
	for (i = 0; i < n; i++) {
		pid = list[i].kp_proc.p_pid;
		if (pid <= 0 || (best && pid >= best))
			continue;
		if (proc_pidpath(pid, p, sizeof(p)) > 0 && !strcmp(p, exe))
			best = pid;
	}
	free(list);
	return best;
}

/*
 * mak4 panel_alive: the recorded PID still runs and started at the recorded
 * time (C-locale ps -o lstart, spaces collapsed), whatever LC_TIME says.
 */
/* The process a panel supervisor (session.c) runs, or pid itself. */
static pid_t
supervised(pid_t pid)
{
	char name[2 * MAXCOMLEN + 1];
	pid_t children[4];
	int n;

	if (proc_name(pid, name, sizeof(name)) <= 0 ||
	    strcmp(name, "panel-session"))
		return pid;
	n = proc_listchildpids(pid, children, sizeof(children));
	return n > 0 ? children[0] : pid;
}

static pid_t
bypidfile(const char *file)
{
	struct proc_bsdinfo info;
	char *text, *start, when[64], *w, *o;
	pid_t pid;
	time_t t;
	int ok;

	if (!(text = slurp(file)))
		return 0;
	pid = (pid_t)strtol(text, &start, 10);
	while (*start == ' ')
		start++;
	start[strcspn(start, "\n")] = '\0';
	ok = pid > 0 && proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info,
	    sizeof(info)) == sizeof(info);
	if (ok) {
		t = (time_t)info.pbi_start_tvsec;
		strftime_l(when, sizeof(when), "%a %b %e %H:%M:%S %Y",
		    localtime(&t), LC_C_LOCALE);
		for (w = o = when; *w; w++)
			if (*w != ' ' || (o > when && o[-1] != ' '))
				*o++ = *w;
		*o = '\0';
		ok = !strcmp(when, start);
	}
	free(text);
	return ok ? supervised(pid) : 0;
}

/*
 * Resident bytes. Another user's task (mak4-root runs as root) is not
 * readable here; setuid ps reads it.
 */
static uint64_t
psrss(pid_t pid)
{
	char number[32];
	char *args[] = {"/bin/ps", "-o", "rss=", "-p", number, NULL};
	FILE *ps;
	unsigned long long kb = 0;
	pid_t child, waited;
	int fd[2], status;

	snprintf(number, sizeof(number), "%d", (int)pid);
	if (pipe(fd) < 0)
		return 0;
	child = fork();
	if (!child) {
		close(fd[0]);
		if (dup2(fd[1], STDOUT_FILENO) < 0)
			_exit(127);
		if (fd[1] != STDOUT_FILENO)
			close(fd[1]);
		execv(args[0], args);
		_exit(127);
	}
	close(fd[1]);
	if (child < 0) {
		close(fd[0]);
		return 0;
	}
	if ((ps = fdopen(fd[0], "r"))) {
		if (fscanf(ps, "%llu", &kb) != 1)
			kb = 0;
		fclose(ps);
	} else {
		close(fd[0]);
	}
	do {
		waited = waitpid(child, &status, 0);
	} while (waited < 0 && errno == EINTR);
	if (waited < 0 || !WIFEXITED(status) || WEXITSTATUS(status) ||
	    kb > UINT64_MAX / 1024)
		return 0;
	return (uint64_t)kb * 1024;
}

static uint64_t
rss(pid_t pid)
{
	struct proc_taskinfo info;

	errno = 0;
	if (proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &info,
	    sizeof(info)) == sizeof(info))
		return info.pti_resident_size;
	if (errno == EPERM || errno == EACCES)
		return psrss(pid);
	return 0;
}

/* mak4 mb: "12.3 MB", or "-" when nothing was measured. */
static void
megabytes(uint64_t bytes, char *out, size_t size)
{
	if (!bytes)
		snprintf(out, size, "-");
	else
		snprintf(out, size, "%llu.%llu MB",
		    (unsigned long long)(bytes / 1048576),
		    (unsigned long long)(bytes % 1048576 * 10 / 1048576));
}
/* The first line naming a problem, else the last line, without its prefix. */
static void
explain(const char *out)
{
	static const char *words[] = {"ERROR", "unavailable", "failed",
	    "Could not", "could not", "not running"};
	const char *line, *next, *found = NULL, *last = out, *hit;
	size_t i, n;

	for (line = out; *line; line = next) {
		next = line + strcspn(line, "\n");
		if (((hit = strstr(line, "ERROR:")) && hit < next) ||
		    !strncmp(line, "mak4:", 5)) {
			found = line;
			break;
		}
		if (*next)
			next++;
	}
	for (line = out; *line && !found; line = next) {
		next = line + strcspn(line, "\n");
		if (next > line)
			last = line;
		for (i = 0; i < sizeof(words) / sizeof(*words); i++)
			if ((hit = strstr(line, words[i])) && hit < next)
				found = line;
		if (!strncmp(line, "mak4:", 5))
			found = line;
		if (*next)
			next++;
	}
	line = found ? found : last;
	n = strcspn(line, "\n");
	if (!strncmp(line, "ERROR: ", 7)) {
		line += 7;
		n -= 7;
	}
	if (!strncmp(line, "mak4: ", 6)) {
		line += 6;
		n -= 6;
	}
	printf("%-8s %.*s\n", "", (int)n, line);
}

/* The largest of the numbers on the file's lines, 0 if none. */
static unsigned long long
largest(const char *file)
{
	unsigned long long value, max = 0;
	char *text = slurp(file), *line;

	if (!text)
		return 0;
	for (line = text; sscanf(line, "%llu", &value) == 1; line++) {
		if (value > max)
			max = value;
		line += strcspn(line, "\n");
		if (!*line)
			break;
	}
	free(text);
	return max;
}


/* Adds a running process once; an own process stays own. */
static void
add(struct entry *e, pid_t pid, const char *name, int own)
{
	int i;

	if (pid <= 0)
		return;
	for (i = 0; i < e->np; i++)
		if (e->procs[i].pid == pid) {
			e->procs[i].own |= own;
			return;
		}
	if (e->np == MAXPROCS)
		return;
	e->procs[e->np].pid = pid;
	e->procs[e->np].own = own;
	if (name)
		snprintf(e->procs[e->np].name, sizeof(e->procs[e->np].name),
		    "%s", name);
	else if (proc_name(pid, e->procs[e->np].name,
	    sizeof(e->procs[e->np].name)) <= 0)
		return;
	e->np++;
}

static void
addpidlist(struct entry *e, const char *file)
{
	char *text = slurp(file), *p, *end;
	long pid;

	for (p = text; p && *p; p = end) {
		pid = strtol(p, &end, 10);
		if (end == p) {
			end = p + 1;
			continue;
		}
		if (pid > 0 && !kill((pid_t)pid, 0))
			add(e, (pid_t)pid, NULL, 0);
	}
	free(text);
}

/* Lines "NAME [PID]...": the apps a watcher reports it injected into. */
static void
addoutput(struct entry *e, const char *out)
{
	const char *line, *open, *next;
	char name[2 * MAXCOMLEN + 1];
	long pid;
	size_t n;

	for (line = out; line && *line; line = *next ? next + 1 : next) {
		next = line + strcspn(line, "\n");
		open = strstr(line, " [");
		if (!open || open > next || (n = (size_t)(open - line)) == 0 ||
		    n >= sizeof(name))
			continue;
		pid = strtol(open + 2, NULL, 10);
		memcpy(name, line, n);
		name[n] = '\0';
		if (pid > 0 && !kill((pid_t)pid, 0))
			add(e, (pid_t)pid, name, 0);
	}
}

static void
measure(const char *dir, const char *name, char **spec, int nspec,
    const struct entry *parent, struct entry *e)
{
	char *file, *text, *out, *rcs;
	int i, rc = 0, skipped;

	out = rcs = NULL;
	if (strcmp(name, "-")) {
		file = path(dir, name, "");
		out = slurp(file);
		free(file);
		file = path(dir, name, ".rc");
		rcs = slurp(file);
		free(file);
	}
	e->out = out;
	if (!out && parent && parent->out)
		e->out = strdup(parent->out);
	rc = rcs ? atoi(rcs) : 0;
	free(rcs);

	for (i = 0; i < nspec; i++) {
		if (!strcmp(spec[i], "app") && i + 1 < nspec) {
			add(e, byname(spec[i + 1]), spec[i + 1], 0);
			i += 1;
		} else if (!strcmp(spec[i], "pidlist") && i + 1 < nspec) {
			addpidlist(e, spec[++i]);
		} else if (!strcmp(spec[i], "output")) {
			addoutput(e, e->out);
		} else if (i + 2 < nspec && !strcmp(spec[i], "pidfile")) {
			add(e, bypidfile(spec[i + 1]), spec[i + 2], 1);
			i += 2;
		} else if (i + 2 < nspec && !strcmp(spec[i], "cmd")) {
			add(e, bycommand(spec[i + 1]), spec[i + 2], 1);
			i += 2;
		} else if (i + 2 < nspec && !strcmp(spec[i], "exe")) {
			add(e, byexe(spec[i + 1]), spec[i + 2], 1);
			i += 2;
		} else {
			usage();
		}
	}

	if (!e->out)
		e->state = parent ? parent->state : e->np ? OK : OFF;
	else if (rc || strstr(e->out, "ERROR:"))
		e->state = FAIL;
	else if (strstr(e->out, "OFF:"))
		e->state = OFF;
	else if (strstr(e->out, "PASS:"))
		e->state = OK;
	else
		e->state = FAIL;
	skipped = e->out && strstr(e->out, "(unchanged)");
	if (skipped)
		e->np = 0;
	if (strcmp(name, "-") && !skipped) {
		file = path(dir, name, ".time");
		text = slurp(file);
		e->timed = text &&
		    sscanf(text, "%llu %llu", &e->start, &e->end) == 2;
		free(text);
		free(file);
		file = path(dir, name, ".peak");
		e->peak = largest(file);
		free(file);
	}
}

static uint64_t
memory(const struct entry *e)
{
	uint64_t total = 0;
	int i;

	for (i = 0; i < e->np; i++)
		if (e->procs[i].own)
			total += rss(e->procs[i].pid);
	return total;
}

static void
header(const char *dir)
{
	char *file = path(dir, ".header", "");
	FILE *fp;

	if (access(file, F_OK)) {
		if ((fp = fopen(file, "w")))
			fclose(fp);
		printf("%-8s %-*s %8s %9s %9s  %s\n", "", NAMEWIDTH, "NAME",
		    "TIME", "PEAK", "RSS", "PROCESSES");
	}
	free(file);
}

/* One line; NAMEWIDTH counts characters, not the bytes of "├ ". */
static void
print(const struct entry *e, const char *prefix, int listprocs)
{
	static const char *words[] = {"OK", "FAIL", "STOP"};
	static const char *colours[] = {"\033[32m", "\033[31m", "\033[33m"};
	char label[256], elapsed[32] = "-", peak[32], mem[32];
	const char *c;
	int i, width = 0, left, right;

	snprintf(label, sizeof(label), "%s%s", prefix, e->label);
	for (c = label; *c; c++)
		width += (*c & 0xc0) != 0x80;
	if (e->timed)
		snprintf(elapsed, sizeof(elapsed), "%llu ms",
		    e->end - e->start);
	megabytes(e->peak, peak, sizeof(peak));
	megabytes(memory(e), mem, sizeof(mem));
	/* The word centred in six columns, in its colour on a terminal. */
	left = (6 - (int)strlen(words[e->state])) / 2;
	right = 6 - (int)strlen(words[e->state]) - left;
	printf("[%*s%s%s%s%*s] ", left, "", colour ? colours[e->state] : "",
	    words[e->state], colour ? "\033[0m" : "", right, "");
	printf("%s%*s %8s %9s %9s", label,
	    width < NAMEWIDTH ? NAMEWIDTH - width : 0, "", elapsed, peak, mem);
	for (i = 0; listprocs && i < e->np; i++)
		printf("%s %d %s", i ? "," : " ", (int)e->procs[i].pid,
		    e->procs[i].name);
	putchar('\n');
	if (e->state == FAIL && e->out)
		explain(e->out);
}

/* Peak and own processes for realtime, which counts each process once. */
static void
record(const char *dir, const struct entry *e)
{
	char *file = path(dir, ".totals", "");
	FILE *fp;
	int i;

	if ((fp = fopen(file, "a"))) {
		fprintf(fp, "P %llu\n", e->peak);
		for (i = 0; i < e->np; i++)
			if (e->procs[i].own)
				fprintf(fp, "R %d\n", (int)e->procs[i].pid);
		fclose(fp);
	}
	free(file);
}

static int
row(const char *dir, int argc, char **argv)
{
	struct entry module, parts[MAXPARTS];
	int i, j, n, np = 0, failed;

	memset(&module, 0, sizeof(module));
	memset(parts, 0, sizeof(parts));
	for (n = 0; n < argc && strcmp(argv[n], "--"); n++)
		;
	if (n < 2)
		usage();
	module.label = argv[0];
	measure(dir, argv[1], argv + 2, n - 2, NULL, &module);
	while (n < argc) {
		i = ++n;
		for (; n < argc && strcmp(argv[n], "--"); n++)
			;
		if (n - i < 2 || np == MAXPARTS)
			usage();
		parts[np].label = argv[i];
		measure(dir, argv[i + 1], argv + i + 2, n - i - 2, &module,
		    &parts[np]);
		np++;
	}

	/*
	 * A module made of parts: a failed part fails it. Without a job of its
	 * own it is on while any part is, and spans its parts' times.
	 */
	for (i = 0; i < np; i++) {
		if (parts[i].state == FAIL)
			module.state = FAIL;
		else if (parts[i].state == OK && module.state == OFF &&
		    !strcmp(argv[1], "-"))
			module.state = OK;
		if (!parts[i].timed || strcmp(argv[1], "-"))
			continue;
		if (!module.timed || parts[i].start < module.start)
			module.start = parts[i].start;
		if (!module.timed || parts[i].end > module.end)
			module.end = parts[i].end;
		module.timed = 1;
	}
	for (i = 0; i < np; i++) {
		if (parts[i].peak > module.peak)
			module.peak = parts[i].peak;
		for (j = 0; j < parts[i].np; j++)
			add(&module, parts[i].procs[j].pid,
			    parts[i].procs[j].name, parts[i].procs[j].own);
	}

	header(dir);
	print(&module, "", !np);
	for (i = 0; i < np; i++)
		print(&parts[i], i + 1 < np ? "├ " : "└ ", 1);
	record(dir, &module);
	failed = module.state == FAIL;
	free(module.out);
	for (i = 0; i < np; i++)
		free(parts[i].out);
	fflush(stdout);
	return failed;
}

static int
realtime(const char *dir, const char *start)
{
	struct timespec ts;
	unsigned long long value, peak = 0, now;
	uint64_t total = 0;
	pid_t seen[4 * MAXPROCS];
	char *file, *text, *line, kind, mem[32], top[32], elapsed[32];
	int i, n = 0, dup;

	file = path(dir, ".totals", "");
	text = slurp(file);
	free(file);
	for (line = text; line && sscanf(line, "%c %llu", &kind, &value) == 2;
	    line++) {
		if (kind == 'P' && value > peak)
			peak = value;
		if (kind == 'R') {
			for (dup = i = 0; i < n; i++)
				dup |= seen[i] == (pid_t)value;
			if (!dup && n < (int)(sizeof(seen) / sizeof(*seen))) {
				seen[n++] = (pid_t)value;
				total += rss((pid_t)value);
			}
		}
		line += strcspn(line, "\n");
		if (!*line)
			break;
	}
	free(text);
	if (clock_gettime(CLOCK_MONOTONIC, &ts))
		die("clock_gettime:");
	now = (unsigned long long)ts.tv_sec * 1000 +
	    (unsigned long long)ts.tv_nsec / 1000000;
	snprintf(elapsed, sizeof(elapsed), "%llu ms",
	    now - strtoull(start, NULL, 10));
	megabytes(peak, top, sizeof(top));
	megabytes(total, mem, sizeof(mem));
	printf("%-8s %-*s %8s %9s %9s\n", "", NAMEWIDTH, "realtime", elapsed,
	    top, mem);
	return 0;
}

int
main(int argc, char *argv[])
{
	argv0 = argv[0];
	/* Green, red and yellow state words on a terminal, unless NO_COLOR. */
	colour = isatty(STDOUT_FILENO) && !getenv("NO_COLOR");
	setlocale(LC_TIME, "");
	if (argc >= 5 && !strcmp(argv[1], "row"))
		return row(argv[2], argc - 3, argv + 3);
	if (argc == 4 && !strcmp(argv[1], "realtime"))
		return realtime(argv[2], argv[3]);
	usage();
	return 2;
}
