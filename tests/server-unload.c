#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char image[PATH_MAX], report[PATH_MAX];
static int cycles, polls;

static void check(void *context);

static void
load(void)
{
	void *handle;
	int (*run)(const char *, const char *, const char *);

	handle = dlopen(image, RTLD_NOW | RTLD_LOCAL);
	if (!handle || !(run = dlsym(handle, "menubar_run"))) {
		fprintf(stderr, "load: %s\n", dlerror());
		exit(1);
	}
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
check(void *context)
{
	uint32_t i;
	const char *name;

	(void)context;
	for (i = 0; i < _dyld_image_count(); i++) {
		name = _dyld_get_image_name(i);
		if (name && !strcmp(name, image)) {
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
	if (++cycles < 3) {
		load();
		return;
	}
	unlink(report);
	puts("PASS: WindowServer runtime drains its request source and "
	     "unloads across three reloads");
	exit(0);
}

int
main(int argc, char **argv)
{
	if (argc != 2 || !realpath(argv[1], image))
		return 2;
	snprintf(report, sizeof(report), "/private/tmp/mak4-server-unload-%d",
	         getpid());
	load();
	dispatch_main();
}
