/*
 * mak4-report: the result rows of mak4 on, off and status, without forking
 * Bash once per value (mak4 run_all).
 *
 *   mak4-report [-v] row DIR NAME [SPEC ...]
 *   mak4-report total DIR START_MS
 *
 * row reads the job's DIR/NAME (output), NAME.time ("start end" ms), NAME.rc
 * and NAME.peak (peak RSS lines from mak4-stat), prints its line and, on
 * failure, the line that explains it; it exits 1 if the job failed. Without
 * DIR/NAME it prints a line only if a process is found, for processes mak4
 * leaves running. SPEC names the processes the job's code runs in:
 *   app NAME            the first process called NAME
 *   pidfile PATH LABEL  mak4's process recorded in PATH ("pid start"), if it
 *                       still runs
 *   cmd PREFIX LABEL    the first process whose command line begins PREFIX
 *   exe PATH LABEL      the first process running PATH (root processes, whose
 *                       arguments are not readable)
 * The resident memory of pidfile, cmd and exe processes is reported; -v adds
 * the PIDs. Each row adds its peak and memory to DIR/.totals for total.
 */
#include <sys/sysctl.h>
#include <sys/types.h>

#include <errno.h>
#include <libproc.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "arg.h"
#include "util.h"

#define MAXPROCS 8

struct proc {
	pid_t pid;
	const char *label;
	int own;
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
static int passed(const char *out, int rc);
static void explain(const char *out);
static unsigned long long largest(const char *file);
static int row(const char *dir, const char *name, char **spec, int nspec);
static int total(const char *dir, const char *start);

char *argv0;
static int verbose;

static void
usage(void)
{
	fprintf(stderr, "usage: %s [-v] row DIR NAME [SPEC ...]\n"
	    "       %s total DIR START_MS\n", argv0, argv0);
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
 * time (ps -o lstart, spaces collapsed).
 */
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
		strftime(when, sizeof(when), "%a %b %e %H:%M:%S %Y",
		    localtime(&t));
		for (w = o = when; *w; w++)
			if (*w != ' ' || (o > when && o[-1] != ' '))
				*o++ = *w;
		*o = '\0';
		ok = !strcmp(when, start);
	}
	free(text);
	return ok ? pid : 0;
}

/*
 * Resident bytes. Another user's task (mak4-root runs as root) is not
 * readable here; setuid ps reads it.
 */
static uint64_t
rss(pid_t pid)
{
	struct proc_taskinfo info;
	char cmd[64];
	FILE *ps;
	unsigned long long kb = 0;

	if (proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &info,
	    sizeof(info)) == sizeof(info))
		return info.pti_resident_size;
	snprintf(cmd, sizeof(cmd), "/bin/ps -o rss= -p %d", (int)pid);
	if ((ps = popen(cmd, "r"))) {
		if (fscanf(ps, "%llu", &kb) != 1)
			kb = 0;
		pclose(ps);
	}
	return (uint64_t)kb * 1024;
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

/* The feature reported PASS and no error. */
static int
passed(const char *out, int rc)
{
	return rc == 0 && strstr(out, "PASS:") && !strstr(out, "ERROR:");
}

/* The first line naming a problem, else the last line, without its prefix. */
static void
explain(const char *out)
{
	static const char *words[] = {"ERROR", "unavailable", "failed",
	    "Could not", "could not", "not running"};
	const char *line, *next, *found = NULL, *last = out, *hit;
	size_t i, n;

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
	printf("%-6s %.*s\n", "", (int)n, line);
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

static int
row(const char *dir, const char *name, char **spec, int nspec)
{
	struct proc procs[MAXPROCS], p;
	char *file, *out, *text, peak[32], mem[32], elapsed[32] = "-";
	char pids[128] = "", names[256] = "", n[32];
	unsigned long long a, b, maxpeak;
	uint64_t total = 0;
	int i, np = 0, rc = 1, ok;
	FILE *fp;

	for (i = 0; i < nspec; i++) {
		p.own = 1;
		if (!strcmp(spec[i], "app") && i + 1 < nspec) {
			p.pid = byname(spec[i + 1]);
			p.label = spec[i + 1];
			p.own = 0;
			i += 1;
		} else if (i + 2 < nspec && !strcmp(spec[i], "pidfile")) {
			p.pid = bypidfile(spec[i + 1]);
			p.label = spec[i += 2];
		} else if (i + 2 < nspec && !strcmp(spec[i], "cmd")) {
			p.pid = bycommand(spec[i + 1]);
			p.label = spec[i += 2];
		} else if (i + 2 < nspec && !strcmp(spec[i], "exe")) {
			p.pid = byexe(spec[i + 1]);
			p.label = spec[i += 2];
		} else {
			usage();
		}
		if (p.pid && np < MAXPROCS)
			procs[np++] = p;
	}
	for (i = 0; i < np; i++) {
		if (procs[i].own)
			total += rss(procs[i].pid);
		snprintf(n, sizeof(n), "%s%d", i ? "," : "",
		    (int)procs[i].pid);
		strlcat(pids, n, sizeof(pids));
		if (i)
			strlcat(names, ",", sizeof(names));
		strlcat(names, procs[i].label, sizeof(names));
	}

	file = path(dir, name, "");
	out = slurp(file);
	free(file);
	if (!out && !np)
		return 0;
	file = path(dir, name, ".time");
	text = slurp(file);
	if (text && sscanf(text, "%llu %llu", &a, &b) == 2)
		snprintf(elapsed, sizeof(elapsed), "%llu ms", b - a);
	free(text);
	free(file);
	file = path(dir, name, ".peak");
	maxpeak = largest(file);
	free(file);
	file = path(dir, name, ".rc");
	if ((text = slurp(file)))
		rc = atoi(text);
	free(text);
	free(file);

	file = path(dir, ".header", "");
	if (access(file, F_OK)) {
		if ((fp = fopen(file, "w")))
			fclose(fp);
		printf("%-6s %-16s %8s %9s %9s", "", "NAME", "TIME", "PEAK",
		    "RSS");
		if (verbose)
			printf("  %-13s %s", "PID", "COMMAND");
		putchar('\n');
	}
	free(file);

	ok = !out || passed(out, rc);
	if (out)
		megabytes(maxpeak, peak, sizeof(peak));
	else
		snprintf(peak, sizeof(peak), "-");
	megabytes(total, mem, sizeof(mem));
	printf("%-6s %-16s %8s %9s %9s", out ? (ok ? "[ OK ]" : "[FAIL]") : "",
	    name, out ? elapsed : "-", peak, mem);
	if (verbose && np)
		printf("  %-13s %s", pids, names);
	putchar('\n');
	if (!ok)
		explain(out);
	free(out);

	file = path(dir, ".totals", "");
	if ((fp = fopen(file, "a"))) {
		fprintf(fp, "%llu %llu\n", maxpeak, (unsigned long long)total);
		fclose(fp);
	}
	free(file);
	fflush(stdout);
	return !ok;
}

static int
total(const char *dir, const char *start)
{
	struct timespec ts;
	unsigned long long p, r, maxpeak = 0, sum = 0, now;
	char *file, *text, *line, peak[32], mem[32], elapsed[32];

	file = path(dir, ".totals", "");
	text = slurp(file);
	free(file);
	for (line = text; line && sscanf(line, "%llu %llu", &p, &r) == 2;
	    line++) {
		if (p > maxpeak)
			maxpeak = p;
		sum += r;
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
	megabytes(maxpeak, peak, sizeof(peak));
	megabytes(sum, mem, sizeof(mem));
	printf("%-6s %-16s %8s %9s %9s\n", "", "total", elapsed, peak, mem);
	return 0;
}

int
main(int argc, char *argv[])
{
	ARGBEGIN {
	case 'v':
		verbose = 1;
		break;
	default:
		usage();
	} ARGEND
	setlocale(LC_TIME, "");
	if (argc >= 3 && !strcmp(argv[0], "row"))
		return row(argv[1], argv[2], argv + 3, argc - 3);
	if (argc == 3 && !strcmp(argv[0], "total"))
		return total(argv[1], argv[2]);
	usage();
	return 2;
}
