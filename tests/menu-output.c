#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/menu-output.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static unsigned char spaces[3][0xc0];
static unsigned rebuilds;
static void *prepared[4];
static uint64_t prepared_flags[4];
static unsigned prepared_count;

static void
collect_prepare(void *space, uint64_t flags)
{
	CHECK(prepared_count < 4);
	prepared[prepared_count] = space;
	prepared_flags[prepared_count] = flags;
	prepared_count++;
}

static void
walk_empty(void (^visit)(void *))
{
	visit(NULL);
}

static void
walk_single(void (^visit)(void *))
{
	visit(spaces[0]);
	visit(NULL);
}

static void
rebuild(int type, Mak4MenuOutputTest test)
{
	unsigned i;

	CHECK(type == 0);
	CHECK(test(NULL));
	for (i = 0; i < 3; i++) {
		CHECK(spaces[i][0xb2] == 1);
		CHECK(test(spaces[i]));
	}
	rebuilds++;
}

static void
walk(void (^visit)(void *))
{
	unsigned i;

	visit(NULL);
	for (i = 0; i < 3; i++)
		visit(spaces[i]);
}

int
main(void)
{
	unsigned char expected[sizeof(spaces)];
	void *output = spaces;
	unsigned i;

	CHECK(mak4_menu_output_count(walk) == 0);
	memcpy(spaces[0] + 0x58, &output, sizeof(output));
	memcpy(spaces[2] + 0x58, &output, sizeof(output));
	CHECK(mak4_menu_output_count(walk) == 2);
	memcpy(expected, spaces, sizeof(spaces));
	for (i = 0; i < 3; i++)
		expected[i * sizeof(spaces[0]) + 0xb2] = 1;
	mak4_menu_output_recreate(walk);
	CHECK(!memcmp(expected, spaces, sizeof(spaces)));
	mak4_menu_output_recreate(walk);
	CHECK(!memcmp(expected, spaces, sizeof(spaces)));
	CHECK(mak4_menu_output_count(walk) == 2);
	memset(spaces, 0, sizeof(spaces));
	CHECK(mak4_menu_output_count(walk) == 0);
	mak4_menu_output_rebuild(walk, rebuild);
	CHECK(rebuilds == 1);
	CHECK(!mak4_menu_output_count(walk));
	prepared_count = 0;
	CHECK(mak4_menu_output_prepare(walk_empty, collect_prepare, 0x803u) ==
	      0);
	CHECK(prepared_count == 0);
	CHECK(mak4_menu_output_prepare(walk_single, collect_prepare, 0x803u) ==
	      0);
	CHECK(prepared_count == 1 && prepared[0] == spaces[0] &&
	      prepared_flags[0] == 0x803u);
	prepared_count = 0;
	CHECK(mak4_menu_output_prepare(walk, collect_prepare, 0x803u) == 0);
	CHECK(prepared_count == 3);
	CHECK(prepared[0] == spaces[0] && prepared_flags[0] == 0xc03u);
	CHECK(prepared[1] == spaces[1] && prepared_flags[1] == 0xc03u);
	CHECK(prepared[2] == spaces[2] && prepared_flags[2] == 0x803u);
	puts("PASS: menu output census and isolated recreate flags");
	return 0;
}
