#include <CoreFoundation/CoreFoundation.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

#include "../src/panel/docking.h"
#include "../src/panel/space-state.h"
#include "../src/panel/space-reveal.h"

#define CHECK(x) do { if (!(x)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
        exit(1); } } while (0)

static double amount;
static unsigned reads;

double
mak4_space_reveal_read(uint64_t space)
{
	CHECK(space == 100 || space == 101);
	++reads;
	return amount;
}

static void
message(struct mak4_space_state *state, CFStringRef expected)
{
	CFStringRef text = mak4_space_fronts(state);

	CHECK(CFEqual(text, expected));
	CFRelease(text);
}

int
main(void)
{
	struct mak4_space_state state = {0};
	struct mak4_docking docking = {0};
	const void *key = CFSTR("display:2");
	CFSetRef live = CFSetCreate(NULL, &key, 1, &kCFTypeSetCallBacks);
	CFSetRef empty = CFSetCreate(NULL, NULL, 0, &kCFTypeSetCallBacks);
	char transient[64];
	unsigned i;

	CHECK(live && empty);
	amount = .25;
	CHECK(mak4_space_reveal(&state, "display:2", 100, 0) == .25);
	CHECK(reads == 1);
	amount = .75;
	CHECK(mak4_space_reveal(&state, "display:2", 100, 0) == .25);
	CHECK(reads == 1);
	CHECK(mak4_space_reveal(&state, "display:2", 100, 1) == .75);
	CHECK(reads == 2);
	amount = NAN;
	CHECK(mak4_space_reveal(&state, "display:2", 100, 1) == .75);
	mak4_space_reveals_invalidate(&state);
	CHECK(mak4_space_reveal(&state, "display:2", 100, 0) == .75);
	amount = 1;
	CHECK(mak4_space_reveal(&state, "display:2", 100, 0) == 1);
	amount = INFINITY;
	CHECK(mak4_space_reveal(&state, "display:2", 101, 0) == 0);
	amount = .5;
	CHECK(mak4_space_reveal(&state, "display:2", 101, 0) == .5);
	mak4_space_reveals_reset(&state);
	amount = -1;
	CHECK(mak4_space_reveal(&state, "display:2", 101, 0) == 0);
	amount = 0;
	CHECK(mak4_space_reveal(&state, "display:2", 101, 0) == 0);
	puts("PASS: reveal cache, refresh, invalidation, recovery "
	    "and visit reset");
	mak4_space_set_front(&state, "display:2", 22);
	mak4_space_set_front(&state, "display:1", 11);
	CHECK(mak4_space_select_owner(&state, "display:1", 99) == 11);
	CHECK(mak4_space_select_owner(&state, "display:2", 99) == 22);
	CHECK(mak4_space_select_owner(&state, "display:3", 99) == 99);
	CHECK(mak4_space_count(&state) == 3);
	message(&state, CFSTR("display:1=11 display:2=22"));
	mak4_docking_adopt(&docking, "display:2");
	mak4_docking_touch(&docking, 1);
	mak4_docking_adopt(&docking, "display:1");
	mak4_docking_touch(&docking, 1);
	mak4_space_retain(&state, &docking, NULL);
	mak4_space_retain(&state, &docking, empty);
	CHECK(mak4_space_owner(&state, "display:1") == 11);
	CHECK(mak4_docking_current(&docking, "display:1"));
	mak4_space_retain(&state, &docking, live);
	CHECK(!mak4_space_front(&state, "display:1"));
	CHECK(!mak4_space_owner(&state, "display:1"));
	CHECK(!mak4_space_owner(&state, "display:3"));
	CHECK(!mak4_docking_saved(&docking, "display:1"));
	CHECK(!docking.desktop && !docking.docked);
	CHECK(mak4_space_front(&state, "display:2") == 22);
	CHECK(mak4_space_owner(&state, "display:2") == 22);
	CHECK(mak4_docking_saved(&docking, "display:2"));
	message(&state, CFSTR("display:2=22"));
	for (i = 0; i < 1000; i++) {
		snprintf(transient, sizeof(transient), "display:%u", i + 100);
		mak4_space_set_front(&state, transient, 33);
		CHECK(mak4_space_select_owner(&state, transient, 44) == 33);
		mak4_docking_adopt(&docking, transient);
		mak4_docking_touch(&docking, 1);
		mak4_space_retain(&state, &docking, live);
		CHECK(mak4_space_count(&state) == 1);
		CHECK(!mak4_space_front(&state, transient));
		CHECK(!mak4_space_owner(&state, transient));
		CHECK(!mak4_docking_saved(&docking, transient));
	}
	message(&state, CFSTR("display:2=22"));
	mak4_space_forget_pid(&state, 22);
	CHECK(!mak4_space_front(&state, "display:2"));
	CHECK(!mak4_space_owner(&state, "display:2"));
	message(&state, CFSTR(""));
	CHECK(mak4_space_select_owner(&state, "display:2", 44) == 44);
	mak4_docking_adopt(&docking, "display:2");
	CHECK(docking.docked);
	mak4_space_clear(&state);
	mak4_space_clear(&state);
	mak4_docking_clear(&docking);
	CHECK(!state.entries);
	CFRelease(live);
	CFRelease(empty);
	puts("PASS: removed Spaces release owners and poses; surviving Spaces "
	    "and empty topology preserve state; owner exit clears owners");
	return 0;
}
