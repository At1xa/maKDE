#include "helpers.h"
#include <signal.h>
#include <time.h>

static volatile sig_atomic_t interrupted;
static void stop(int sig) { interrupted = sig; }

static double milliseconds(void) {
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) { perror("clock_gettime"); exit(2); }
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

static int running(void) {
	pid_t child = fork();
	if (!child) { execl("/usr/bin/pgrep", "pgrep", "-fl", "panel-items panel", (char *)NULL); _exit(127); }
	return child > 0 && test_wait_pid(child) == 0;
}

static double password_time(const char *path) {
	FILE *file = fopen(path, "r");
	char line[256];
	unsigned long long ms = 0, value;
	if (!file) return 0;
	while (fgets(line, sizeof(line), file)) {
		int n = 0;
		if (sscanf(line, " %llu ms password%n", &value, &n) == 1 && n > 0 && (line[n] == '\n' || !line[n]))
			ms += value;
	}
	fclose(file);
	return (double)ms;
}

static int command(const char *program, const char *module, const char *verb,
    const char *directory, long sample, double *elapsed) {
	char path[PATH_MAX];
	double start, wall, password;
	pid_t child;
	int output, result;

	if (snprintf(path, sizeof(path), "%s/%ld-%s.log", directory, sample, verb) >= (int)sizeof(path)) return 2;
	if ((output = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0) { perror(path); return 2; }
	fflush(stdout);
	start = milliseconds();
	if (!(child = fork())) {
		signal(SIGINT, SIG_DFL); signal(SIGTERM, SIG_DFL); signal(SIGHUP, SIG_DFL);
		if (dup2(output, STDOUT_FILENO) < 0 || dup2(output, STDERR_FILENO) < 0) _exit(127);
		close(output);
		if (module) execl(program, program, module, verb, (char *)NULL);
		else execl(program, program, verb, (char *)NULL);
		_exit(127);
	}
	close(output);
	result = child < 0 ? 2 : test_wait_pid(child);
	wall = milliseconds() - start;
	password = password_time(path);
	*elapsed = wall > password ? wall - password : 0;
	printf("%ld\t%s\t%.3f\t%.3f\t%d\t%s\n", sample, verb, *elapsed, password, result,
	    result ? "ERROR" : *elapsed <= 500 ? "PASS" : "OVER");
	return result;
}

int main(int argc, char **argv) {
	static const char *env[] = {"MAK4_PEAK", "MAK4_MENU_CONFIG", "MAK4_MENUBAR_RC", "MAK4_ICONS_RC", "MAK4_NO_RELAUNCH"};
	const char *module = argc == 4 ? argv[3] : NULL;
	struct sigaction action = {.sa_handler = stop};
	char *end, directory[] = "build/probe/panel-command.XXXXXX";
	double elapsed;
	long samples = 3;
	int failed = 0;

	if (argc >= 3) {
		errno = 0; samples = strtol(argv[2], &end, 10);
		if (errno || !*argv[2] || *end || samples < 1 || samples > 100) samples = 0;
	}
	if (argc < 2 || argc > 4 || !samples || argv[1][0] != '/' || (module && strcmp(module, "panel"))) {
		fputs("usage: panel-command-test INSTALLED_MAK4 [SAMPLES [panel]]\n", stderr);
		return 2;
	}
	if (access(argv[1], X_OK) || !running()) { fputs("A running installed panel is required.\n", stderr); return 2; }
	if (!mkdtemp(directory)) { perror(directory); return 2; }
	for (size_t i = 0; i < TEST_LEN(env); i++) unsetenv(env[i]);
	setenv("MAK4_TIMING", "1", 1);
	sigemptyset(&action.sa_mask);
	sigaction(SIGINT, &action, NULL); sigaction(SIGTERM, &action, NULL); sigaction(SIGHUP, &action, NULL);
	printf("logs=%s budgetMs=500 timing=whole-command module=%s\n", directory, module ? module : "all");
	puts("sample\tcommand\telapsedMs\tpasswordMs\texit\tbudget");
	for (long sample = 1; sample <= samples && !interrupted; sample++) {
		int result, restore;
		if (!running()) { failed = 1; break; }
		result = command(argv[1], module, "off", directory, sample, &elapsed);
		failed |= result != 0 || elapsed > 500;
		restore = command(argv[1], module, "on", directory, sample, &elapsed);
		failed |= restore != 0 || elapsed > 500;
		if (restore && !interrupted) {
			fputs("Retrying panel restoration.\n", stderr);
			restore = command(argv[1], module, "on", directory, 0, &elapsed);
		}
		if (result || restore) break;
	}
	if (!running()) failed = 1;
	return interrupted ? 128 + interrupted : failed;
}
