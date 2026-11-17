#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/owner-set.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	struct mak4_owner_set set = {0};
	__block int exits = 0;
	int i;

	mak4_owner_set_begin(&set);
	for (i = 1; i <= 256; i++) {
		CHECK(mak4_owner_set_seen(&set, i) == 1);
		CHECK(mak4_owner_set_seen(&set, i) == 0);
	}
	mak4_owner_set_end(&set, ^(int pid) { (void)pid; exits++; });
	CHECK(!exits && set.count == 256);
	mak4_owner_set_begin(&set);
	for (i = 256; i >= 1; i--)
		if (i % 2)
			CHECK(mak4_owner_set_seen(&set, i) == 0);
	mak4_owner_set_end(&set, ^(int pid) {
		CHECK(pid % 2 == 0);
		exits++;
	});
	CHECK(exits == 128 && set.count == 128);
	mak4_owner_set_begin(&set);
	for (i = 1; i <= 256; i++)
		CHECK(mak4_owner_set_seen(&set, i) == (i % 2 == 0));
	mak4_owner_set_end(&set, ^(int pid) { (void)pid; exits++; });
	CHECK(exits == 128 && set.count == 256);
	CHECK(mak4_owner_set_remove(&set, 42));
	CHECK(!mak4_owner_set_remove(&set, 42));
	CHECK(set.count == 255);
	CHECK(mak4_owner_set_seen(&set, 42) == 1);
	mak4_owner_set_begin(&set);
	mak4_owner_set_end(&set, ^(int pid) { (void)pid; exits++; });
	CHECK(exits == 384 && !set.count);
	mak4_owner_set_begin(&set);
	mak4_owner_set_end(&set, ^(int pid) { (void)pid; exits++; });
	CHECK(exits == 384);
	mak4_owner_set_clear(&set);
	CHECK(!set.members && !set.count && !set.capacity);
	mak4_owner_set_clear(&set);
	puts("PASS: owner launch, duplicates, reordering, exit "
	    "and reappearance");
	return 0;
}
