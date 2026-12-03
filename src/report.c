/*
 * mak4-report: the boot log of mak4 1, 0 and -s, without forking Bash
 * once per value (mak4 run_all).
 *
 *   mak4-report row DIR LABEL NAME [SPEC ...] [-- LABEL NAME [SPEC ...]] ...
 *   mak4-report realtime DIR START_MS
 */
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <libproc.h>
#include <limits.h>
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

enum {
	OK,
	FAIL,
	HALT,
	NATV
};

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

char *argv0;
static int colour;

static void
usage(void)
{
	fprintf(stderr,
	        "usage: %s row DIR LABEL NAME [SPEC ...] "
	        "[-- LABEL NAME [SPEC ...]] ...\n"
	        "       %s realtime DIR START_MS\n",
	        argv0, argv0);
	exit(2);
}

static char *
read_suffixed(const char *dir, const char *name, const char *suffix)
{
	char f[PATH_MAX];

	snprintf(f, sizeof(f), "%s/%s%s", dir, name, suffix);
	return read_text(f);
}

/* The process’s arguments joined by spaces, as pgrep -f matches them. */
static int
command(pid_t pid, char *out, size_t size)
{
	static char *buf;
	static size_t max;
	int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid };
	int argmax[2] = { CTL_KERN, KERN_ARGMAX };
	int argc, i, value;
	char *p, *end;
	size_t len, n, o = 0;

	if (!buf) {
		len = sizeof(value);
		if (sysctl(argmax, 2, &value, &len, NULL, 0))
			die("sysctl kern.argmax:");
		buf = emalloc(max = (size_t)value);
	}
	len = max;
	if (sysctl(mib, 3, buf, &len, NULL, 0) || len < sizeof(int))
		return -1;
	memcpy(&argc, buf, sizeof(int));
	end = buf + len;
	p = buf + sizeof(int);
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

static pid_t
find_proc(const char *target, int is_exe)
{
	size_t i, n;
	struct kinfo_proc *list = mak4_processes(&n);
	char buf[8192];
	pid_t pid, best = 0;

	for (i = 0; i < n; i++) {
		pid = list[i].kp_proc.p_pid;
		if (pid <= 0 || (best && pid >= best))
			continue;
		if (is_exe ? (proc_pidpath(pid, buf, sizeof(buf)) > 0 &&
		              !strcmp(buf, target)) :
		             (!command(pid, buf, sizeof(buf)) &&
		              mak4_starts(buf, target)))
			best = pid;
	}
	free(list);
	return best;
}

/* The process a panel supervisor (session.c) runs, or pid itself. */
static pid_t
supervised(pid_t pid)
{
	char name[2 * MAXCOMLEN + 1];
	pid_t children[4];

	if (proc_name(pid, name, sizeof(name)) <= 0 ||
	    strcmp(name, "panel-session"))
		return pid;
	return proc_listchildpids(pid, children, sizeof(children)) > 0 ?
	               children[0] :
	               pid;
}

static pid_t
bypidfile(const char *file)
{
	struct proc_bsdinfo info;
	char *text, *start, when[64], *w, *o;
	pid_t pid;
	time_t t;
	int ok;

	if (!(text = read_text(file)))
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
	char *args[] = { "/bin/ps", "-o", "rss=", "-p", number, NULL };
	FILE *ps;
	unsigned long long kb = 0;
	pid_t child, waited;
	int fd[2], status;

	snprintf(number, sizeof(number), "%d", (int)pid);
	if (pipe(fd) < 0)
		return 0;
	if ((child = fork()) == 0) {
		close(fd[0]);
		if (dup2(fd[1], STDOUT_FILENO) < 0)
			_exit(127);
		if (fd[1] != STDOUT_FILENO)
			close(fd[1]);
		execv(args[0], args);
		_exit(127);
	}
	close(fd[1]);
	if (child < 0)
		return close(fd[0]), 0;
	if ((ps = fdopen(fd[0], "r"))) {
		if (fscanf(ps, "%llu", &kb) != 1)
			kb = 0;
		fclose(ps);
	} else
		close(fd[0]);
	while ((waited = waitpid(child, &status, 0)) < 0 && errno == EINTR)
		;
	return (waited < 0 || !WIFEXITED(status) || WEXITSTATUS(status) ||
	        kb > UINT64_MAX / 1024) ?
	               0 :
	               (uint64_t)kb * 1024;
}

static uint64_t
rss(pid_t pid)
{
	struct proc_taskinfo info;

	errno = 0;
	if (proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &info, sizeof(info)) ==
	    sizeof(info))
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
	static const char *words[] = { "ERROR",     "unavailable",
	                               "failed",    "Could not",
	                               "could not", "not running" };
	const char *line, *next, *err = NULL, *word = NULL, *last = out, *hit;
	size_t i, n;

	for (line = out; *line; line = *next ? next + 1 : next) {
		next = line + strcspn(line, "\n");
		if (next > line)
			last = line;
		if (!err && (((hit = strstr(line, "ERROR:")) && hit < next) ||
		             mak4_starts(line, "mak4:"))) {
			err = line;
			break;
		}
		if (!word)
			for (i = 0; i < sizeof(words) / sizeof(*words); i++)
				if ((hit = strstr(line, words[i])) &&
				    hit < next)
					word = line;
	}
	line = err ? err : (word ? word : last);
	n = strcspn(line, "\n");
	if (mak4_starts(line, "ERROR: "))
		line += 7, n -= 7;
	else if (mak4_starts(line, "mak4: "))
		line += 6, n -= 6;
	printf("%-8s %.*s\n", "", (int)n, line);
}

/* The largest of the numbers on the file's lines, 0 if none. */
static unsigned long long
largest(const char *text)
{
	unsigned long long value, max = 0;
	const char *line;

	for (line = text; line && sscanf(line, "%llu", &value) == 1;
	     line += strcspn(line, "\n"), line += *line == '\n')
		if (value > max)
			max = value;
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
	char *text = read_text(file), *p, *end;
	long pid;

	for (p = text; p && *p; p = end) {
		pid = strtol(p, &end, 10);
		if (end == p)
			end = p + 1;
		else if (pid > 0 && !kill((pid_t)pid, 0))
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
		if (!open || open > next || !(n = (size_t)(open - line)) ||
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
	char *text, *out = NULL, *rcs = NULL;
	int i, rc = 0, skipped;

	if (strcmp(name, "-")) {
		out = read_suffixed(dir, name, "");
		rcs = read_suffixed(dir, name, ".rc");
	}
	e->out = out ? out :
	               (parent && parent->out ? strdup(parent->out) : NULL);
	rc = rcs ? atoi(rcs) : 0;
	free(rcs);
	for (i = 0; i < nspec; i++) {
		if (!strcmp(spec[i], "output"))
			addoutput(e, e->out);
		else if (i + 1 >= nspec)
			usage();
		else if (!strcmp(spec[i], "app"))
			add(e, mak4_process_named(spec[i + 1]), spec[i + 1],
			    0),
				i++;
		else if (!strcmp(spec[i], "pidlist"))
			addpidlist(e, spec[++i]);
		else if (i + 2 >= nspec)
			usage();
		else if (!strcmp(spec[i], "pidfile")) {
			add(e, bypidfile(spec[i + 1]), spec[i + 2], 1);
			i += 2;
		} else if (!strcmp(spec[i], "cmd") ||
		           !strcmp(spec[i], "exe")) {
			add(e, find_proc(spec[i + 1], spec[i][0] == 'e'),
			    spec[i + 2], 1);
			i += 2;
		} else
			usage();
	}
	e->state = !e->out ? (parent ? parent->state : (e->np ? OK : HALT)) :
	           (rc || strstr(e->out, "ERROR:"))                    ? FAIL :
	           (strstr(e->out, "HALT:") || strstr(e->out, "OFF:")) ? HALT :
	           strstr(e->out, "NATV:")                             ? NATV :
	           strstr(e->out, "PASS:")                             ? OK :
	                                                                 FAIL;
	skipped = e->out && strstr(e->out, "(unchanged)");
	if (skipped)
		e->np = 0;
	if (strcmp(name, "-") && !skipped) {
		text = read_suffixed(dir, name, ".time");
		e->timed = text &&
		           sscanf(text, "%llu %llu", &e->start, &e->end) == 2;
		free(text);
		text = read_suffixed(dir, name, ".peak");
		e->peak = largest(text);
		free(text);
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
	char file[PATH_MAX];
	FILE *fp;

	snprintf(file, sizeof(file), "%s/.header", dir);
	if (access(file, F_OK)) {
		if ((fp = fopen(file, "w")))
			fclose(fp);
		printf("%-8s %-*s %8s %9s %9s  %s\n", "", NAMEWIDTH, "NAME",
		       "TIME", "PEAK", "RSS", "PROCESSES");
	}
}

/* One line; NAMEWIDTH counts characters, not the bytes of "├ ". */
static void
print(const struct entry *e, const char *prefix, int listprocs)
{
	static const char *words[] = { "OK", "FAIL", "HALT", "NATV" };
	static const char *colours[] = { "\033[32m", "\033[31m", "\033[33m",
	                                 "\033[36m" };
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
	left = (6 - (int)strlen(words[e->state])) / 2;
	right = 6 - (int)strlen(words[e->state]) - left;
	printf("[%*s%s%s%s%*s] %s%*s %8s %9s %9s", left, "",
	       colour ? colours[e->state] : "", words[e->state],
	       colour ? "\033[0m" : "", right, "", label,
	       width < NAMEWIDTH ? NAMEWIDTH - width : 0, "", elapsed, peak,
	       mem);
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
	char file[PATH_MAX];
	FILE *fp;
	int i;

	snprintf(file, sizeof(file), "%s/.totals", dir);
	if ((fp = fopen(file, "a"))) {
		fprintf(fp, "P %llu\n", e->peak);
		for (i = 0; i < e->np; i++)
			if (e->procs[i].own)
				fprintf(fp, "R %d\n", (int)e->procs[i].pid);
		fclose(fp);
	}
}

static int
row(const char *dir, int argc, char **argv)
{
	struct entry module, parts[MAXPARTS];
	int i, j, n, np = 0, failed, nojob = !strcmp(argv[1], "-");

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
	if (nojob && np > 0)
		module.state = NATV;
	for (i = 0; i < np; i++) {
		if (parts[i].state == FAIL)
			module.state = FAIL;
		else if (nojob) {
			if (parts[i].state == OK && module.state != FAIL)
				module.state = OK;
			else if (parts[i].state == HALT &&
			         module.state == NATV)
				module.state = HALT;
		}
		if (nojob && parts[i].timed) {
			if (!module.timed || parts[i].start < module.start)
				module.start = parts[i].start;
			if (!module.timed || parts[i].end > module.end)
				module.end = parts[i].end;
			module.timed = 1;
		}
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
	char *text, *line, kind, mem[32], top[32], elapsed[32];
	int i, n = 0, dup;

	text = read_suffixed(dir, ".totals", "");
	for (line = text; line && sscanf(line, "%c %llu", &kind, &value) == 2;
	     line += strcspn(line, "\n"), line += *line == '\n') {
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
	colour = isatty(STDOUT_FILENO) && !getenv("NO_COLOR");
	setlocale(LC_TIME, "");
	if (argc >= 5 && !strcmp(argv[1], "row"))
		return row(argv[2], argc - 3, argv + 3);
	if (argc == 4 && !strcmp(argv[1], "realtime"))
		return realtime(argv[2], argv[3]);
	return usage(), 2;
}
