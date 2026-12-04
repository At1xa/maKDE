#define TEST_APPKIT
#include "helpers.h"
#include <stdint.h>

#include "../src/panel/window-query.h"

static id
arr_of(const id *items, unsigned long count)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	            items, unsigned long, count);
}

int
main(void)
{
	void *pool;
	id a, b, info, first, second;
	id one[1], two[2], zero[1], big[1];
	CFArrayRef list;

	pool = objc_autoreleasePoolPush();
	test_app_init(0);
	a = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	         "initWithContentRect:styleMask:backing:defer:", CGRect,
	         CGRectMake(0, 0, 40, 40), unsigned long, 0, unsigned long, 2,
	         BOOL, NO);
	b = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	         "initWithContentRect:styleMask:backing:defer:", CGRect,
	         CGRectMake(0, 0, 40, 40), unsigned long, 0, unsigned long, 2,
	         BOOL, NO);
	MSG1(void, a, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, b, "setReleasedWhenClosed:", BOOL, NO);
	first = mak4_integer(MSG(long, a, "windowNumber"));
	second = mak4_integer(MSG(long, b, "windowNumber"));

	one[0] = first;
	list = mak4_window_descriptions((CFArrayRef)arr_of(one, 1));
	CHECK(list && CFArrayGetCount(list) == 1);
	info = (id)CFArrayGetValueAtIndex(list, 0);
	CHECK(MSG1(BOOL, mak4_get_key(info, kCGWindowNumber), "isEqual:", id,
	           first));
	CHECK(MSG(int, mak4_get_key(info, kCGWindowOwnerPID), "intValue") ==
	      getpid());
	CHECK(!mak4_flag(mak4_get_key(info, kCGWindowIsOnscreen)));
	CFRelease(list);

	two[0] = first;
	two[1] = second;
	list = mak4_window_descriptions((CFArrayRef)arr_of(two, 2));
	CHECK(list && CFArrayGetCount(list) == 2);
	CFRelease(list);

	list = mak4_window_descriptions((CFArrayRef)arr_of(NULL, 0));
	CHECK(list && CFArrayGetCount(list) == 0);
	CFRelease(list);

	zero[0] = mak4_integer(0);
	CHECK(!mak4_window_descriptions((CFArrayRef)arr_of(zero, 1)));
	big[0] = MSG1(id, CLS("NSNumber"),
	              "numberWithUnsignedLongLong:", unsigned long long,
	              UINT64_C(1) << 32);
	CHECK(!mak4_window_descriptions((CFArrayRef)arr_of(big, 1)));

	MSG(void, a, "close");
	MSG(void, b, "close");
	MSG(void, a, "release");
	MSG(void, b, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: exact native window IDs, off-screen ownership, "
	     "unrelated-window exclusion and invalid IDs");
	return 0;
}
