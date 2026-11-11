#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char image[PATH_MAX], report[PATH_MAX];
static int cycles, polls, resident;

static void check(void *context);

static void
reject_styling(int (*run)(const char *, const char *, const char *))
{
	const char *commands[] = {"set", "set-over", "refresh", "toggle",
	    "restore", "verify", "dump", "titles-hide", "titles-show"};
	char actual[256], expected[256];
	size_t i, count;
	FILE *file;

	for (i = 0; i < sizeof(commands) / sizeof(*commands); i++) {
		if (run(commands[i], ".", report) != 1) {
			fprintf(stderr, "FAIL: runtime accepted native styling command %s\n",
			    commands[i]);
			exit(1);
		}
		snprintf(expected, sizeof(expected), "ERROR: Unknown command: %s\n",
		    commands[i]);
		file = fopen(report, "r");
		if (!file)
			exit(1);
		count = fread(actual, 1, sizeof(actual) - 1, file);
		actual[count] = 0;
		if (fclose(file) || strcmp(actual, expected)) {
			fprintf(stderr, "FAIL: styling command %s: %s", commands[i], actual);
			exit(1);
		}
	}
}

static void
load(void)
{
	void *handle;
	int (*run)(const char *, const char *, const char *);
	int i;

	handle = dlopen(image, RTLD_NOW | RTLD_LOCAL);
	if (!handle || !(run = dlsym(handle, "menubar_run"))) {
		fprintf(stderr, "load: %s\n", dlerror());
		exit(1);
	}
	if (resident && !cycles)
		for (i = 0; i < 8; i++)
			if (!dlopen(image, RTLD_NOW | RTLD_NOLOAD))
				exit(1);
	if (!cycles || resident)
		reject_styling(run);
	if (run("retire", ".", report)) {
		fputs("FAIL: WindowServer runtime retirement refused\n",
		      stderr);
		exit(1);
	}
	polls = 0;
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC),
	                 dispatch_get_main_queue(), NULL, check);
}

static void
reload(void *context)
{
	(void)context;
	load();
}

static void
check(void *context)
{
	uint32_t i;
	const char *name;

	(void)context;
	for (i = 0; i < _dyld_image_count(); i++) {
		name = _dyld_get_image_name(i);
		if (name && !strcmp(name, image)) {
			if (resident && polls >= 60)
				break;
			if (++polls < 100) {
				dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,
				    20 * NSEC_PER_MSEC), dispatch_get_main_queue(),
				    NULL, check);
				return;
			}
			fputs("FAIL: retired WindowServer runtime remains "
			      "mapped\n",
			      stderr);
			exit(1);
		}
	}
	if (resident && i == _dyld_image_count()) {
		fputs("FAIL: resident WindowServer fixture unmapped\n",
		    stderr);
		exit(1);
	}
	if (++cycles < 3) {
		if (resident)
			dispatch_async_f(dispatch_get_global_queue(
			    QOS_CLASS_USER_INITIATED, 0), NULL, reload);
		else
			load();
		return;
	}
	unlink(report);
	puts(resident ? "PASS: resident WindowServer runtime re-arms its "
	     "request channel across three retirements" :
	     "PASS: WindowServer runtime drains its request source and "
	     "unloads across three reloads");
	exit(0);
}

int
main(int argc, char **argv)
{
	if (argc != 2 || !realpath(argv[1], image))
		return 2;
	resident = getenv("MAK4_TEST_RESIDENT") != NULL;
	snprintf(report, sizeof(report), "/private/tmp/mak4-server-unload-%d",
	         getpid());
	load();
	CFRunLoopRun();
	return 1;
}
