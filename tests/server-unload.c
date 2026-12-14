#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>

static char image[PATH_MAX], report[PATH_MAX];
static int cycles, polls, resident;
static void check(void *context);

static void
reject_styling(int (*run)(const char *, const char *, const char *))
{
	static const char *const commands[] = {
		"set", "set-over", "refresh", "toggle", "restore", "verify", "dump", "titles-hide", "titles-show"
	};
	char actual[256], expected[256];
	size_t i;

	for (i = 0; i < TEST_LEN(commands); i++) {
		CHECKF(run(commands[i], ".", report) == 1,
		       "FAIL: runtime accepted native styling command %s",
		       commands[i]);
		snprintf(expected, sizeof(expected),
		         "ERROR: Unknown command: %s\n", commands[i]);
		test_read_buf(report, actual, sizeof(actual));
		CHECKF(!strcmp(actual, expected),
		       "FAIL: styling command %s: %s", commands[i], actual);
	}
	CHECKF(!run("style-status", ".", report), "FAIL: style-status failed");
	test_read_buf(report, actual, sizeof(actual));
	CHECKF(strstr(actual, "PASS: native menu-bar style native (0/5 hooks"),
	       "FAIL: unexpected style-status: %s", actual);
	CHECKF(!run("style-restore", ".", report),
	       "FAIL: style-restore failed");
	test_read_buf(report, actual, sizeof(actual));
	CHECKF(strstr(actual, "PASS: native menu-bar style native (0/5 hooks"),
	       "FAIL: unexpected style-restore: %s", actual);
	CHECKF(run("style-set bad", ".", report) == 1,
	       "FAIL: accepted invalid style-set");
	test_read_buf(report, actual, sizeof(actual));
	CHECKF(!strncmp(actual, "ERROR:", 6),
	       "FAIL: unexpected invalid style-set report: %s", actual);
}

static void
load(void)
{
	void *handle = dlopen(image, RTLD_NOW | RTLD_LOCAL);
	int (*run)(const char *, const char *, const char *) =
		handle ? dlsym(handle, "menubar_run") : NULL;
	int i;

	if (!run) {
		fprintf(stderr, "load: %s\n", dlerror());
		exit(1);
	}
	if (resident && !cycles)
		for (i = 0; i < 8; i++)
			CHECK(dlopen(image, RTLD_NOW | RTLD_NOLOAD));
	if (resident && cycles > 0) {
		const char *(*rearm)(const char *, const char *) = dlsym(handle, "mak4_menubar_rearm");
		CHECK(rearm && !strcmp(rearm("rearm", ""), "PASS\n"));
	}
	if (!cycles || resident) reject_styling(run);
	CHECKF(!run("retire", ".", report), "FAIL: WindowServer runtime retirement refused");
	polls = 0;
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC), dispatch_get_main_queue(), NULL, check);
}

static void reload(void *context) { (void)context; load(); }

static void
check(void *context)
{
	uint32_t i;

	(void)context;
	for (i = 0; i < _dyld_image_count(); i++) {
		const char *name = _dyld_get_image_name(i);
		if (name && !strcmp(name, image)) {
			if (resident && polls >= 60) break;
			if (++polls < 100) {
				dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC),
				    dispatch_get_main_queue(), NULL, check);
				return;
			}
			fputs("FAIL: retired WindowServer runtime remains mapped\n", stderr);
			exit(1);
		}
	}
	if (resident && i == _dyld_image_count()) {
		fputs("FAIL: resident WindowServer fixture unmapped\n", stderr);
		exit(1);
	}
	if (++cycles < 3) {
		if (resident) dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), NULL, reload);
		else load();
		return;
	}
	unlink(report);
	puts(resident ? "PASS: resident WindowServer runtime re-arms its request channel across three retirements"
	    : "PASS: WindowServer runtime drains its request source and unloads across three reloads");
	exit(0);
}

int
main(int argc, char **argv)
{
	if (argc != 2 || !realpath(argv[1], image)) return 2;
	resident = getenv("MAK4_TEST_RESIDENT") != NULL;
	snprintf(report, sizeof(report), "/private/tmp/mak4-server-unload-%d", getpid());
	load();
	CFRunLoopRun();
	return 1;
}
