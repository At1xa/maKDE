#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static const struct mach_header_64 image = {.magic = MH_MAGIC_64};
static const char *image_path = "/tmp/SkyLight";
static double amount;
static unsigned lookups, calls;

static double
readamount(uint64_t space)
{
	CHECK(space == 100);
	++calls;
	return amount;
}

static void *
lookup(void *scope, const char *name)
{
	(void)scope;
	CHECK(!strcmp(name, "SLSGetSpaceMenuBarReveal"));
	++lookups;
	return readamount;
}

static int
imageinfo(const void *symbol, Dl_info *info)
{
	(void)symbol;
	memset(info, 0, sizeof(*info));
	info->dli_fbase = (void *)&image;
	info->dli_fname = image_path;
	return 1;
}

#define dlsym lookup
#define dladdr imageinfo
#include "../src/panel/space-reveal.c"
#undef dladdr
#undef dlsym

int
main(void)
{
	pid_t child;
	int status;

	CHECK(mak4_space_reveal_read(0) == -1 && !lookups);
	child = fork();
	CHECK(child >= 0);
	if (!child) {
		CHECK(mak4_space_reveal_read(100) == -1);
		CHECK(mak4_space_reveal_read(100) == -1);
		CHECK(lookups == 1 && !calls);
		_exit(0);
	}
	CHECK(waitpid(child, &status, 0) == child && status == 0);
	image_path = "/System/Library/PrivateFrameworks/"
	    "SkyLight.framework/SkyLight";
	amount = .625;
	CHECK(mak4_space_reveal_read(100) == .625);
	amount = .25;
	CHECK(mak4_space_reveal_read(100) == .25);
	CHECK(lookups == 1 && calls == 2);
	amount = NAN;
	CHECK(mak4_space_reveal_read(100) == -1);
	amount = INFINITY;
	CHECK(mak4_space_reveal_read(100) == -1);
	amount = -1;
	CHECK(mak4_space_reveal_read(100) == -1);
	amount = 2;
	CHECK(mak4_space_reveal_read(100) == -1);
	amount = 0;
	CHECK(mak4_space_reveal_read(100) == 0);
	amount = 1;
	CHECK(mak4_space_reveal_read(100) == 1);
	puts("PASS: Space reveal admission, value validation "
	    "and symbol reuse");
	return 0;
}
