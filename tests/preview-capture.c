#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static _Atomic int reject_buffer = 0, rejected_alloc = 0;

static void *fixture_realloc(void *ptr, size_t size) {
	if (atomic_load(&reject_buffer) && size >= 65536) {
		atomic_store(&rejected_alloc, 1);
		return NULL;
	}
	return realloc(ptr, size);
}

static Class fixture_class(const char *name) {
	return strcmp(name, "ISIconFactory") ? objc_getClass(name) : Nil;
}

#define objc_getClass fixture_class
#define realloc fixture_realloc
#include "../src/finder/preview.c"
#undef realloc
#undef objc_getClass

#include "check.h"
#include "helpers.h"

static volatile sig_atomic_t interruptions;
static void interrupted(int sig) { (void)sig; ++interruptions; }

static void *signal_parent(void *ctx) {
	usleep(50000);
	kill(*(pid_t *)ctx, SIGUSR1);
	return NULL;
}

static int run_child_mode(int argc, char **argv) {
	unsigned char bytes[65536];
	if (!strcmp(argv[1], "--closed-streams")) {
		int report = fcntl(STDOUT_FILENO, F_DUPFD, 100);
		size_t nlen = 0;
		close(STDIN_FILENO); close(STDOUT_FILENO); close(STDERR_FILENO);
		char *cmd[3] = {argv[0], "--binary", NULL};
		unsigned char *nested = capture_cmd(cmd, &nlen);
		int valid = nested && nlen == 256 && nested[0] == 0 && nested[255] == 255;
		free(nested);
		if (valid) { ssize_t wr = write(report, "OK", 2); (void)wr; }
		close(report);
		return valid ? 0 : 1;
	}
	if (!strcmp(argv[1], "--descriptor")) {
		if (argc < 3 || fcntl(atoi(argv[2]), F_GETFD) >= 0) return 7;
		return write(STDOUT_FILENO, "closed", 6) == 6 ? 0 : 1;
	}
	if (!strcmp(argv[1], "--fail")) { ssize_t wr = write(STDOUT_FILENO, "partial", 7); (void)wr; return 7; }
	int delayed = !strcmp(argv[1], "--delayed"), cleanup = !strcmp(argv[1], "--cleanup");
	if (delayed) usleep(150000);
	size_t remaining = !strcmp(argv[1], "--limit") ? (64u << 20) :
	    (!strcmp(argv[1], "--binary") || delayed || cleanup) ? 256 : SIZE_MAX;
	for (size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = (unsigned char)i;
	while (remaining) {
		size_t chunk = remaining < sizeof(bytes) ? remaining : sizeof(bytes);
		ssize_t count = write(STDOUT_FILENO, bytes, chunk);
		if (count < 0 && errno == EINTR) continue;
		if (count <= 0) return 1;
		remaining -= (size_t)count;
	}
	if (cleanup) { close(STDOUT_FILENO); usleep(150000); }
	return 0;
}

int main(int argc, char **argv) {
	static const char *const modes[2] = {"--delayed", "--cleanup"};
	char executable[PATH_MAX], desc_buf[32], *cmd[4], *empty_cmd[1] = {NULL};
	size_t bin_len = 0, nest_len = 0, iso_len = 0, fail_len = 0, bad_len = 0, nil_len = 0;
	size_t lim_len = 0, flood_len = 0, oom_len = 0;
	int status = 0;

	if (argc > 1) return run_child_mode(argc, argv);
	alarm(15);
	CHECK(realpath(argv[0], executable) != NULL);

	cmd[0] = executable; cmd[1] = "--binary"; cmd[2] = NULL;
	unsigned char *binary = capture_cmd(cmd, &bin_len);
	int exact = binary != NULL && bin_len == 256;
	for (size_t i = 0; exact && i < bin_len; ++i) exact &= (binary[i] == (unsigned char)i);
	free(binary);
	check_that(exact, "Subprocess capture preserves binary stdout byte for byte");

	cmd[1] = "--closed-streams";
	unsigned char *nested = capture_cmd(cmd, &nest_len);
	check_that(nested != NULL && nest_len == 2 && memcmp(nested, "OK", 2) == 0,
	    "Capture configures child streams even when the caller has closed stdin, stdout and stderr");
	free(nested);

	struct sigaction action = {0}, previous = {0};
	action.sa_handler = interrupted;
	sigemptyset(&action.sa_mask);
	sigaction(SIGUSR1, &action, &previous);
	int retried = 1;
	for (size_t i = 0; i < 2; i++) {
		pid_t parent = getpid();
		pthread_t signaler;
		size_t out_len = 0;
		interruptions = 0;
		CHECK(pthread_create(&signaler, NULL, signal_parent, &parent) == 0);
		cmd[1] = (char *)modes[i];
		unsigned char *output = capture_cmd(cmd, &out_len);
		pthread_join(signaler, NULL);
		retried &= (output != NULL && out_len == 256 && interruptions > 0);
		free(output);
	}
	sigaction(SIGUSR1, &previous, NULL);
	check_that(retried, "Signals interrupting output reads or child cleanup do not lose valid output");

	int base = open("/dev/null", O_RDONLY);
	CHECK(base >= 0);
	int descriptor = fcntl(base, F_DUPFD, 200);
	close(base);
	snprintf(desc_buf, sizeof(desc_buf), "%d", descriptor);
	cmd[1] = "--descriptor"; cmd[2] = desc_buf; cmd[3] = NULL;
	unsigned char *isolated = capture_cmd(cmd, &iso_len);
	close(descriptor);
	check_that(descriptor >= 200 && isolated != NULL && iso_len == 6 && memcmp(isolated, "closed", 6) == 0,
	    "Subprocesses inherit only explicitly configured descriptors");
	free(isolated);

	cmd[1] = "--fail"; cmd[2] = NULL;
	unsigned char *fail_out = capture_cmd(cmd, &fail_len);
	cmd[0] = "/nonexistent/mak4-capture"; cmd[1] = NULL;
	unsigned char *bad_out = capture_cmd(cmd, &bad_len);
	unsigned char *nil_out = capture_cmd(empty_cmd, &nil_len);
	check_that(!fail_out && !fail_len && !bad_out && !bad_len && !nil_out && !nil_len,
	    "Failed and invalid commands return no partial output");
	free(fail_out); free(bad_out); free(nil_out);

	cmd[0] = executable; cmd[1] = "--limit"; cmd[2] = NULL;
	unsigned char *limit = capture_cmd(cmd, &lim_len);
	check_that(limit != NULL && lim_len == (64u << 20), "Valid output at the 64 MiB limit is preserved");
	free(limit);

	cmd[1] = "--flood";
	unsigned char *flood = capture_cmd(cmd, &flood_len);
	check_that(!flood && !flood_len, "An output flood is terminated and reaped without blocking at the pipe limit");
	free(flood);

	int available_before = dup(STDIN_FILENO);
	close(available_before);
	atomic_store(&rejected_alloc, 0);
	atomic_store(&reject_buffer, 1);
	unsigned char *oom_out = capture_cmd(cmd, &oom_len);
	atomic_store(&reject_buffer, 0);
	check_that(!oom_out && atomic_load(&rejected_alloc),
	    "The fixture rejects output-buffer growth without applying system memory pressure");
	free(oom_out);
	int available_after = dup(STDIN_FILENO);
	close(available_after);
	check_that(available_before >= 0 && available_after == available_before,
	    "Output-buffer allocation failure releases the capture pipe descriptor");

	errno = 0;
	check_that(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD, "Capture leaves no running children or zombies");
	alarm(0);
	return check_finish("Preview subprocess capture");
}
