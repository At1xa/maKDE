/*
 * Explicit PID only. Reuse the production injector and scoped sandbox read
 * extension.
 */
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/inject/api.h"

extern char *sandbox_extension_issue_file(const char *, const char *,
                                          uint32_t);

int
main(int argc, char **argv)
{
	char *end = NULL;
	long pid;
	char *issued;
	char resp[4096] = "", err[512] = "";
	int rc;

	if (argc != 5) {
		fputs("usage: runtime-labeler PID DYLIB CLASS_SUBSTRING "
		      "IMAGE_BASENAME\n",
		      stderr);
		return 2;
	}
	pid = strtol(argv[1], &end, 10);
	if (!*argv[1] || *end || pid <= 0 || pid > INT_MAX) {
		fputs("Invalid PID\n", stderr);
		return 2;
	}
	issued = sandbox_extension_issue_file("com.apple.app-sandbox.read",
	                                      argv[2], 0);
	if (!issued) {
		fputs("runtime-labeler: Cannot issue research-library read "
		      "extension\n",
		      stderr);
		return 1;
	}
	rc = mak4_inject_run((pid_t)pid, argv[2], argv[3], argv[4], issued, "",
	                     "mak4_runtime_labels_call", 0, resp, sizeof(resp),
	                     err, sizeof(err));
	free(issued);
	if (rc != 0) {
		fprintf(stderr, "runtime-labeler: %s\n",
		        err[0] ? err : "injection failed");
		return 1;
	}
	fputs(resp, stdout);
	return strncmp(resp, "PASS:", 5) == 0 ? 0 : 1;
}
