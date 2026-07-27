#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include "../src/menubar/menu-notice.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

int
main(void)
{
	struct Mak4MenuNotice n = {0}, saved;

	CHECK(mak4_menu_notice("123 400", &n));
	CHECK(n.pid == 123 && n.end == 400 && !n.reveal);
	CHECK(n.bounds);
	CHECK(mak4_menu_notice("123 r716", &n));
	CHECK(n.space == 716 && n.reveal && !n.bounds);
	CHECK(mak4_menu_notice("123 400 r716", &n));
	CHECK(n.space == 716 && n.reveal);
	CHECK(mak4_menu_notice("123 400 0.37 716", &n));
	CHECK(n.space == 716 && n.reveal);
	CHECK(mak4_menu_notice("123 -1 0", &n) && n.end == -1);
	CHECK(mak4_menu_notice("123 -1 0 0", &n) && !n.reveal);
	saved = n;
	CHECK(!mak4_menu_notice("123 nan", &n));
	CHECK(!mak4_menu_notice("123 400 r-1", &n));
	CHECK(!mak4_menu_notice("123 400 r0", &n));
	CHECK(!mak4_menu_notice("123 400 r1 extra", &n));
	CHECK(!mak4_menu_notice("123 400 r18446744073709551616", &n));
	CHECK(!mak4_menu_notice("123 400 nan 716", &n));
	CHECK(!mak4_menu_notice("0 400", &n));
	CHECK(n.pid == saved.pid && n.end == saved.end);
	CHECK(mak4_menu_notice("123 400 r717", &n));
	puts("PASS: notice parsing, legacy compatibility, failure recovery "
	    "and amount-free reveal wake-ups");
	return 0;
}
