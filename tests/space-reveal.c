#include "helpers.h"
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <math.h>
#include <stdint.h>

static const struct mach_header_64 image = {.magic = MH_MAGIC_64};
static const char *image_path = "/tmp/SkyLight";
static double amount;
static unsigned lookups, calls;

static double readamount(uint64_t space) { CHECK(space == 100); ++calls; return amount; }
static void *lookup(void *scope, const char *name) { (void)scope; CHECK(!strcmp(name, "SLSGetSpaceMenuBarReveal")); ++lookups; return readamount; }
static int imageinfo(const void *symbol, Dl_info *info) {
	(void)symbol; memset(info, 0, sizeof(*info)); info->dli_fbase = (void *)&image; info->dli_fname = image_path; return 1;
}

#define dlsym lookup
#define dladdr imageinfo
#include "../src/panel/space-reveal.c"
#undef dladdr
#undef dlsym

int main(void) {
	static const struct { double in, want; } cases[] = {
		{.625, .625}, {.25, .25}, {NAN, -1}, {INFINITY, -1}, {-1, -1}, {2, -1}, {0, 0}, {1, 1},
	};
	pid_t child;

	CHECK(mak4_space_reveal_read(0) == -1 && !lookups);
	CHECK((child = fork()) >= 0);
	if (!child) {
		CHECK(mak4_space_reveal_read(100) == -1 && mak4_space_reveal_read(100) == -1 && lookups == 1 && !calls);
		_exit(0);
	}
	CHECK(test_wait_pid(child) == 0);
	image_path = "/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight";
	for (size_t i = 0; i < TEST_LEN(cases); i++) {
		amount = cases[i].in;
		CHECK(mak4_space_reveal_read(100) == cases[i].want);
		if (i == 1) CHECK(lookups == 1 && calls == 2);
	}
	puts("PASS: Space reveal admission, value validation and symbol reuse");
	return 0;
}
