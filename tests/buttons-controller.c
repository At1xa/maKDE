#include "helpers.h"
#include "check.h"
#include <sys/types.h>

static pid_t exited_fixture;
static int owner_exited(pid_t pid) { return pid == exited_fixture; }

#define MAK4_BUTTONS_OWNER_EXITED
#define main buttons_controller_main
#define mak4_inject_forget mock_inject_forget
#define mak4_inject_run mock_inject_run
#define mak4_panel_ready mock_panel_ready
#include "../src/buttons/controller.c"
#undef mak4_panel_ready
#undef mak4_inject_run
#undef mak4_inject_forget
#undef main

static unsigned test_active, test_peak, test_calls, test_arguments;

void mock_panel_ready(void) {}
void mock_inject_forget(pid_t pid) { (void)pid; }

int
mock_inject_run(pid_t pid, const char *path, const char *command, const char *argument,
    const char *token1, const char *token2, const char *entry, int existing_only,
    char *reply, size_t reply_cap, char *err, size_t err_cap)
{
	unsigned run, prev;

	(void)path; (void)entry; (void)existing_only;
	if (strcmp(command, "set") == 0
	    ? (!strcmp(argument, "fixture-assets") && !strcmp(token1, "fixture-runtime-token") &&
	       !strcmp(token2, "fixture-artwork-token"))
	    : (!argument[0] && !token1[0] && !token2[0]))
		__atomic_fetch_add(&test_arguments, 1, __ATOMIC_RELAXED);
	run = __atomic_add_fetch(&test_active, 1, __ATOMIC_SEQ_CST);
	prev = __atomic_load_n(&test_peak, __ATOMIC_RELAXED);
	while (prev < run && !__atomic_compare_exchange_n(&test_peak, &prev, run, 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) ;
	__atomic_fetch_add(&test_calls, 1, __ATOMIC_RELAXED);
	usleep(30000);
	__atomic_fetch_sub(&test_active, 1, __ATOMIC_SEQ_CST);
	if (pid == 500003) { snprintf(err, err_cap, "fixture failure"); return -1; }
	snprintf(reply, reply_cap, "PASS: fixture reply\n");
	return 0;
}

int
main(void)
{
	struct app_item apps[4];
	char names[4][32];
	struct str_buf report;
	unsigned failed;
	const char *pos;
	int ordered = 1, lifecycle = 1;

	snprintf(library, sizeof(library), "/fixture/buttons-controller-%d.dylib", (int)getpid());
	for (int i = 0; i < 4; i++) {
		apps[i].pid = (pid_t)(500001 + i);
		snprintf(names[i], sizeof(names[i]), "Fixture%d", 500001 + i);
		apps[i].name = names[i];
	}

	memset(&report, 0, sizeof(report));
	failed = apply_all(apps, 4, "verify", &report);
	check_that(__atomic_load_n(&test_calls, __ATOMIC_RELAXED) == 4 &&
	    __atomic_load_n(&test_peak, __ATOMIC_RELAXED) > 1,
	    "Independent application commands run concurrently exactly once");
	check_that(failed == 1 && report.data && strstr(report.data, "fixture failure") != NULL,
	    "One failed owner does not prevent other owners from completing");

	pos = report.data ? report.data : "";
	for (int i = 0; i < 4 && ordered; i++) {
		char tag[40];
		snprintf(tag, sizeof(tag), "Fixture%d [", 500001 + i);
		if (!(pos = strstr(pos, tag))) ordered = 0;
		else pos++;
	}
	check_that(ordered, "Parallel command reports preserve application order");
	check_that(__atomic_load_n(&test_arguments, __ATOMIC_RELAXED) == 4, "Status commands carry no load-only arguments");
	free(report.data);

	snprintf(assets, sizeof(assets), "fixture-assets");
	library_token = "fixture-runtime-token"; assets_token = "fixture-artwork-token";
	for (int i = 0; i < 2; i++) {
		const char *cmds[2] = { "set", "restore" };
		memset(&report, 0, sizeof(report));
		__atomic_store_n(&test_calls, 0, __ATOMIC_RELAXED);
		__atomic_store_n(&test_arguments, 0, __ATOMIC_RELAXED);
		lifecycle &= apply_all(apps, 4, cmds[i], &report) == 1 &&
		    __atomic_load_n(&test_calls, __ATOMIC_RELAXED) == 4 &&
		    __atomic_load_n(&test_arguments, __ATOMIC_RELAXED) == 4;
		free(report.data);
	}
	check_that(lifecycle, "On and off preserve per-owner results and command arguments");

	exited_fixture = 500003;
	memset(&report, 0, sizeof(report));
	failed = apply_all(apps, 4, "set", &report);
	check_that(failed == 0 && report.data && strstr(report.data, "Fixture500003 [500003]: PASS: exited") != NULL,
	    "An owner that quit during its command is not a failure");
	free(report.data);
	exited_fixture = 0;

	memset(&report, 0, sizeof(report));
	__atomic_store_n(&test_calls, 0, __ATOMIC_RELAXED);
	failed = apply_all(apps, 0, "verify", &report);
	check_that(failed == 0 && report.len == 0 && __atomic_load_n(&test_calls, __ATOMIC_RELAXED) == 0,
	    "An empty application group performs no runtime calls");
	free(report.data);

	ensure_appkit();
	check_that(CLS("NSWorkspace") != nil && MSG(id, CLS("NSWorkspace"), "sharedWorkspace") != nil,
	    "AppKit NSWorkspace initializes via NSApplicationLoad");
	return check_finish("Window-button controller");
}
