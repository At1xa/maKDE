#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/owner-batch.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned calls, seen[4];

static int
apply(int pid)
{
	CHECK(pid > 0 && pid < 4);
	CHECK(!pthread_mutex_lock(&lock));
	calls++;
	seen[pid]++;
	CHECK(!pthread_mutex_unlock(&lock));
	return pid != 2;
}

int
main(void)
{
	const char *pids[] = {"1", "2", "3"};
	const char *invalid[] = {"", "0", "-1", "1x", "2147483648",
	    "99999999999999999999", " 1", "+1", NULL};
	const char *test[] = {"1", NULL};
	size_t i;

	CHECK(mak4_owner_batch(0, pids, ^(int pid){return apply(pid);}) < 0);
	CHECK(mak4_owner_batch(3, NULL, ^(int pid){return apply(pid);}) < 0);
	CHECK(mak4_owner_batch(3, pids, NULL) < 0);
	for (i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
		test[1] = invalid[i];
		CHECK(mak4_owner_batch(2, test,
		    ^(int pid){return apply(pid);}) < 0);
		CHECK(!calls);
	}
	test[1] = "1";
	CHECK(mak4_owner_batch(2, test, ^(int pid){return apply(pid);}) < 0);
	CHECK(!calls);
	CHECK(mak4_owner_batch(3, pids, ^(int pid){return apply(pid);}) == 1);
	CHECK(calls == 3 && seen[1] == 1 && seen[2] == 1 && seen[3] == 1);
	CHECK(mak4_owner_batch(1, pids, ^(int pid){return apply(pid);}) == 0);
	CHECK(calls == 4 && seen[1] == 2);
	puts("PASS: batch validation precedes callbacks; partial failure "
	    "joins every owner and later application succeeds");
	return 0;
}
