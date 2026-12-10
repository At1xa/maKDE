/* Status-owner discovery, batch adoption and parallel restore/status runner.
 */
#define _DARWIN_C_SOURCE

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "util.h"

char *argv0 = "status-owners";
extern char **environ;

static int
pid_cmp(const void *a, const void *b)
{
	pid_t x = *(const pid_t *)a;
	pid_t y = *(const pid_t *)b;

	return (x > y) - (x < y);
}

static int
owners_alive(pid_t pid)
{
	return pid > 0 && kill(pid, 0) == 0;
}

static int
owners_path(pid_t pid, char *buf, size_t cap)
{
	int len;

	if (pid <= 0 || !buf || cap == 0)
		return 0;
	len = proc_pidpath(pid, buf, (uint32_t)cap);
	if (len <= 0 || (size_t)len >= cap)
		return 0;
	buf[len] = '\0';
	return 1;
}

static pid_t
parse_positive_pid(const char *s, const char *e, int check_alive)
{
	const char *q;
	char buf[32];
	size_t len;
	long val;

	while (s < e && isspace((unsigned char)*s))
		s++;
	while (e > s && isspace((unsigned char)e[-1]))
		e--;
	len = (size_t)(e - s);
	if (len == 0 || len >= sizeof(buf))
		return 0;
	for (q = s; q < e; q++)
		if (!isdigit((unsigned char)*q))
			return 0;
	memcpy(buf, s, len);
	buf[len] = '\0';
	errno = 0;
	val = strtol(buf, NULL, 10);
	if (errno || val <= 0 || val > INT_MAX)
		return 0;
	if (check_alive && !owners_alive((pid_t)val))
		return 0;
	return (pid_t)val;
}

static int
owners_parse(const char *text, int check_alive, pid_t **out, size_t *count)
{
	pid_t *pids = NULL;
	size_t n = 0, cap = 0, i, unique = 0;
	const char *p = text;

	*out = NULL;
	*count = 0;
	if (!text)
		return 0;
	while (*p) {
		const char *nl = strchr(p, '\n');
		const char *end = nl ? nl : p + strlen(p);
		pid_t pid = parse_positive_pid(p, end, check_alive);

		if (pid > 0) {
			if (n == cap) {
				cap = cap ? cap * 2 : 16;
				pids = erealloc(pids, cap * sizeof(*pids));
			}
			pids[n++] = pid;
		}
		p = nl ? nl + 1 : end;
	}
	if (n > 1) {
		qsort(pids, n, sizeof(*pids), pid_cmp);
		for (i = 0; i < n; i++)
			if (unique == 0 || pids[i] != pids[unique - 1])
				pids[unique++] = pids[i];
		n = unique;
	}
	*out = pids;
	*count = n;
	return 0;
}

static int
owners_excluded(const char *path)
{
	size_t len;
	const char sfx[] = "/panel-items";
	size_t slen = sizeof(sfx) - 1;

	if (!path || !*path)
		return 1;
	if (strstr(path, "WindowServer"))
		return 1;
	len = strlen(path);
	if (len >= slen && !strcmp(path + len - slen, sfx))
		return 1;
	if (strstr(path, ".appex/"))
		return 1;
	return 0;
}

static int
wait_child(pid_t pid)
{
	int status;

	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return 127;
	return WIFEXITED(status) ? WEXITSTATUS(status) :
	                           128 + WTERMSIG(status);
}

static int
capture_tool(const char *tool, char **out_text)
{
	int pfd[2] = { -1, -1 };
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	int act_ok = 0, attr_ok = 0, err;
	pid_t pid = -1;
	char *argv[3];

	*out_text = NULL;
	if (pipe(pfd) < 0)
		return 127;
	if (fcntl(pfd[0], F_SETFD, FD_CLOEXEC) < 0 ||
	    fcntl(pfd[1], F_SETFD, FD_CLOEXEC) < 0) {
		close(pfd[0]);
		close(pfd[1]);
		return 127;
	}
	if ((err = posix_spawn_file_actions_init(&act)))
		goto fail;
	act_ok = 1;
	if ((err = posix_spawn_file_actions_addopen(
		     &act, STDIN_FILENO, "/dev/null", O_RDONLY, 0)) ||
	    (err = posix_spawn_file_actions_adddup2(&act, pfd[1],
	                                            STDOUT_FILENO)) ||
	    (err = posix_spawn_file_actions_addinherit_np(&act,
	                                                  STDERR_FILENO)))
		goto fail;
	if ((err = posix_spawnattr_init(&attr)))
		goto fail;
	attr_ok = 1;
	if ((err = posix_spawnattr_setflags(&attr,
	                                    POSIX_SPAWN_CLOEXEC_DEFAULT)))
		goto fail;
	argv[0] = (char *)tool;
	argv[1] = "--status-owners";
	argv[2] = NULL;
	err = posix_spawnp(&pid, tool, &act, &attr, argv, environ);
fail:
	if (act_ok)
		posix_spawn_file_actions_destroy(&act);
	if (attr_ok)
		posix_spawnattr_destroy(&attr);
	close(pfd[1]);
	if (err) {
		close(pfd[0]);
		return 127;
	}
	*out_text = read_descriptor(pfd[0], 1);
	close(pfd[0]);
	return wait_child(pid);
}

static int
owners_list_with(const char *tool, int (*path_fn)(pid_t, char *, size_t),
                 pid_t **out, size_t *count)
{
	const char *cached = getenv("MAK4_STATUS_OWNERS_FILE");
	char *text = NULL;
	pid_t *pids = NULL;
	size_t n = 0, i, keep = 0;

	*out = NULL;
	*count = 0;
	if (cached && *cached)
		text = read_text(cached);
	if (!text) {
		int status = capture_tool(tool, &text);

		if (status != 0) {
			free(text);
			fprintf(stderr,
			        "status-owners: %s could not list status "
			        "owners "
			        "(status %d)\n",
			        tool, status);
			return -1;
		}
	}
	owners_parse(text, 0, &pids, &n);
	free(text);
	for (i = 0; i < n; i++) {
		char path[PATH_MAX];

		if (path_fn(pids[i], path, sizeof(path)) &&
		    !owners_excluded(path))
			pids[keep++] = pids[i];
	}
	*out = pids;
	*count = keep;
	return 0;
}

static int
owners_list(const char *tool, pid_t **out, size_t *count)
{
	return owners_list_with(tool, owners_path, out, count);
}

static void
owners_recorded(const char *record, pid_t **out, size_t *count)
{
	char *text = read_text(record);

	if (!text) {
		*out = NULL;
		*count = 0;
		return;
	}
	owners_parse(text, 1, out, count);
	free(text);
}

static int
owners_append(const char *record, const pid_t *pids, size_t n)
{
	int fd;
	size_t i;

	if (n == 0)
		return 0;
	if ((fd = open(record, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
	               0644)) < 0)
		return -1;
	for (i = 0; i < n; i++) {
		char line[32];
		int len = snprintf(line, sizeof(line), "%d\n", (int)pids[i]);
		ssize_t off = 0, w;

		while (off < len) {
			w = write(fd, line + off, (size_t)(len - off));
			if (w < 0) {
				if (errno == EINTR)
					continue;
				close(fd);
				return -1;
			}
			off += w;
		}
	}
	return close(fd);
}

static int
spawn_logged(char *const argv[], const char *log_path, pid_t *pid_out)
{
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	int act_ok = 0, attr_ok = 0, err = 0;
	pid_t pid = -1;

	*pid_out = -1;
	if ((err = posix_spawn_file_actions_init(&act)))
		goto fail;
	act_ok = 1;
	if ((err = posix_spawn_file_actions_addopen(&act, STDIN_FILENO,
	                                            "/dev/null", O_RDONLY, 0)))
		goto fail;
	if (log_path && *log_path) {
		if ((err = posix_spawn_file_actions_addopen(
			     &act, STDOUT_FILENO, log_path,
			     O_WRONLY | O_CREAT | O_APPEND, 0644)))
			goto fail;
	} else {
		if ((err = posix_spawn_file_actions_addinherit_np(
			     &act, STDOUT_FILENO)))
			goto fail;
	}
	if ((err = posix_spawn_file_actions_adddup2(&act, STDOUT_FILENO,
	                                            STDERR_FILENO)))
		goto fail;
	if ((err = posix_spawnattr_init(&attr)))
		goto fail;
	attr_ok = 1;
	if ((err = posix_spawnattr_setflags(&attr,
	                                    POSIX_SPAWN_CLOEXEC_DEFAULT)))
		goto fail;
	err = posix_spawnp(&pid, argv[0], &act, &attr, argv, environ);
fail:
	if (act_ok)
		posix_spawn_file_actions_destroy(&act);
	if (attr_ok)
		posix_spawnattr_destroy(&attr);
	if (err) {
		errno = err;
		return -1;
	}
	*pid_out = pid;
	return 0;
}

static int
owners_run(int cmd_argc, char **cmd_argv, const char *verb, const pid_t *pids,
           size_t npids, const char *log_path, pid_t **passed_out,
           size_t *npassed, pid_t **failed_out, size_t *nfailed)
{
	pid_t *children, *passed, *failed;
	size_t i, np = 0, nf = 0;

	children = ecalloc(npids ? npids : 1, sizeof(*children));
	passed = ecalloc(npids ? npids : 1, sizeof(*passed));
	failed = ecalloc(npids ? npids : 1, sizeof(*failed));
	for (i = 0; i < npids; i++) {
		struct vec a = { 0 };
		pid_t child = -1;

		vpushv(&a, cmd_argc, cmd_argv);
		vpush(&a, verb);
		vpush(&a, "--pid");
		vpushf(&a, "%d", (int)pids[i]);
		if (spawn_logged(vargv(&a), log_path, &child) == 0)
			children[i] = child;
		else
			children[i] = -1;
		vfree(&a);
	}
	for (i = 0; i < npids; i++) {
		if (children[i] > 0 && wait_child(children[i]) == 0)
			passed[np++] = pids[i];
		else
			failed[nf++] = pids[i];
	}
	free(children);
	if (passed_out)
		*passed_out = passed;
	else
		free(passed);
	if (npassed)
		*npassed = np;
	if (failed_out)
		*failed_out = failed;
	else
		free(failed);
	if (nfailed)
		*nfailed = nf;
	return nf == 0 ? 0 : 1;
}

static int
owners_batch(int cmd_argc, char **cmd_argv, const char *verb,
             const pid_t *pids, size_t npids, const char *record,
             const char *log_path)
{
	struct vec a = { 0 };
	pid_t child = -1;
	size_t i;
	int ok = 0;

	if (npids == 0)
		return 1;
	if (owners_append(record, pids, npids) < 0) {
		fprintf(stderr, "status-owners: cannot write %s: %s\n", record,
		        strerror(errno));
		return 0;
	}
	vpushv(&a, cmd_argc, cmd_argv);
	vpush(&a, verb);
	vpush(&a, "--pids");
	for (i = 0; i < npids; i++)
		vpushf(&a, "%d", (int)pids[i]);
	if (spawn_logged(vargv(&a), log_path, &child) == 0)
		ok = wait_child(child) == 0;
	vfree(&a);
	return ok;
}

static int
usage_err(void)
{
	fputs("status-owners: usage: status-owners TOOL; status-owners apply "
	      "TOOL RECORD LOG COMMAND...; status-owners restore|status "
	      "RECORD LOG COMMAND...\n",
	      stderr);
	return 1;
}

int
main(int argc, char **argv)
{
	pid_t *pids = NULL;
	size_t npids = 0, i;
	int rc = 1;

	if (argc < 2)
		return usage_err();
	if (!strcmp(argv[1], "apply")) {
		const char *tool, *record, *log;

		if (argc < 6)
			return usage_err();
		tool = argv[2];
		record = argv[3];
		log = argv[4];
		if (owners_list(tool, &pids, &npids) < 0)
			return 1;
		rc = owners_batch(argc - 5, argv + 5, "on", pids, npids,
		                  record, log) ?
		             0 :
		             1;
		if (rc != 0)
			fprintf(stderr,
			        "ERROR: status owner batch failed (see %s)\n",
			        log);
		free(pids);
		return rc;
	}
	if (!strcmp(argv[1], "restore")) {
		const char *record, *log;
		size_t nfailed = 0;

		if (argc < 5)
			return usage_err();
		record = argv[2];
		log = argv[3];
		owners_recorded(record, &pids, &npids);
		owners_run(argc - 4, argv + 4, "off", pids, npids, log, NULL,
		           NULL, NULL, &nfailed);
		free(pids);
		return nfailed == 0 ? 0 : 1;
	}
	if (!strcmp(argv[1], "status")) {
		const char *record, *log;
		size_t nfailed = 0;

		if (argc < 5)
			return usage_err();
		record = argv[2];
		log = argv[3];
		owners_recorded(record, &pids, &npids);
		if (npids == 0) {
			fputs("ERROR: no active status owners.\n", stdout);
			free(pids);
			return 1;
		}
		owners_run(argc - 4, argv + 4, "status", pids, npids, log,
		           NULL, NULL, NULL, &nfailed);
		free(pids);
		return nfailed == 0 ? 0 : 1;
	}
	if (argc != 2)
		return usage_err();
	if (owners_list(argv[1], &pids, &npids) < 0)
		return 1;
	for (i = 0; i < npids; i++)
		printf("%d\n", (int)pids[i]);
	free(pids);
	fflush(stdout);
	return 0;
}
