#define TEST_APPKIT
#include "helpers.h"
#include <stdint.h>

#include "../src/menubar/spaces.h"
#include "../src/panel/docking.h"
#include "../src/panel/space-state.h"

static id
u64_num(uint64_t value)
{
	return MSG1(id, CLS("NSNumber"),
	            "numberWithUnsignedLongLong:", unsigned long long, value);
}

static id
arr_of(const id *items, unsigned long count)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", const id *,
	            items, unsigned long, count);
}

static id
dict_of(const id *keys, const id *vals, unsigned long count)
{
	return MSG3(id, CLS("NSDictionary"),
	            "dictionaryWithObjects:forKeys:count:", const id *, vals,
	            const id *, keys, unsigned long, count);
}

static id
desktop_space(uint64_t sid)
{
	id keys[2];
	id vals[2];

	keys[0] = STR("id64");
	keys[1] = STR("type");
	vals[0] = u64_num(sid);
	vals[1] = mak4_integer(0);
	return dict_of(keys, vals, 2);
}

static id
tiled_space(uint64_t parent, uint64_t wall)
{
	id wk[2], wv[2], tk[2], tv[2], tarr[1], lk[1], lv[1], keys[4], vals[4];

	wk[0] = STR("id64");
	wk[1] = STR("type");
	wv[0] = u64_num(wall);
	wv[1] = mak4_integer(6);

	tk[0] = STR("id64");
	tk[1] = STR("type");
	tv[0] = u64_num(parent + 100);
	tv[1] = mak4_integer(5);
	tarr[0] = dict_of(tk, tv, 2);

	lk[0] = STR("TileSpaces");
	lv[0] = arr_of(tarr, 1);

	keys[0] = STR("id64");
	keys[1] = STR("type");
	keys[2] = STR("WallSpace");
	keys[3] = STR("TileLayoutManager");
	vals[0] = u64_num(parent);
	vals[1] = mak4_integer(4);
	vals[2] = dict_of(wk, wv, 2);
	vals[3] = dict_of(lk, lv, 1);
	return dict_of(keys, vals, 4);
}

static id
topo(id cur, id spaces)
{
	id keys[3], vals[3], items[1];

	keys[0] = STR("Display Identifier");
	keys[1] = STR("Current Space");
	keys[2] = STR("Spaces");
	vals[0] = STR("Main");
	vals[1] = cur;
	vals[2] = spaces;
	items[0] = dict_of(keys, vals, 3);
	return arr_of(items, 1);
}

int
main(void)
{
	void *pool;
	id screen, t1, t2, t3, keep;
	id s1[1], s2[3], s3[2], ks[2];
	struct mak4_space_target targets[8];
	struct mak4_space_state state = { 0 };
	struct mak4_docking docking = { 0 };
	char k10[48], k20[48], k31[48];

	pool = objc_autoreleasePoolPush();
	screen = MSG(id, MSG(id, CLS("NSScreen"), "screens"), "firstObject");
	CHECK(screen != nil && mak4_screen_display(screen) != 0);

	s1[0] = desktop_space(10);
	t1 = topo(desktop_space(10), arr_of(s1, 1));
	CHECK(mak4_space_targets(t1, targets, 8) == 1 &&
	      targets[0].parent == 10 && targets[0].space == 10 &&
	      !targets[0].fullscreen &&
	      mak4_space_current(&targets[0], t1) == 1);

	s2[0] = desktop_space(10);
	s2[1] = desktop_space(20);
	s2[2] = tiled_space(30, 31);
	t2 = topo(tiled_space(30, 31), arr_of(s2, 3));
	CHECK(mak4_space_targets(t2, targets, 8) == 3 &&
	      targets[0].parent == 10 && targets[0].space == 10 &&
	      !targets[0].fullscreen && targets[1].parent == 20 &&
	      targets[1].space == 20 && !targets[1].fullscreen &&
	      targets[2].parent == 30 && targets[2].space == 31 &&
	      targets[2].fullscreen && !mak4_space_current(&targets[0], t2) &&
	      !mak4_space_current(&targets[1], t2) &&
	      mak4_space_current(&targets[2], t2));

	mak4_space_key(&targets[0], k10);
	mak4_space_key(&targets[1], k20);
	mak4_space_key(&targets[2], k31);
	mak4_space_set_front(&state, k10, 1001);
	mak4_space_set_front(&state, k20, 1002);
	mak4_space_set_front(&state, k31, 1003);
	CHECK(mak4_space_front(&state, k10) == 1001 &&
	      mak4_space_front(&state, k20) == 1002 &&
	      mak4_space_front(&state, k31) == 1003);

	s3[0] = desktop_space(10);
	s3[1] = desktop_space(20);
	t3 = topo(desktop_space(20), arr_of(s3, 2));
	CHECK(mak4_space_targets(t3, targets, 8) == 2 &&
	      mak4_space_current(&targets[1], t3) == 1);
	ks[0] = STR(k10);
	ks[1] = STR(k20);
	keep = MSG2(id, CLS("NSSet"), "setWithObjects:count:", const id *, ks,
	            unsigned long, 2);
	mak4_space_retain(&state, &docking, (CFSetRef)keep);
	CHECK(mak4_space_front(&state, k10) == 1001 &&
	      mak4_space_front(&state, k20) == 1002 &&
	      mak4_space_front(&state, k31) == 0);
	mak4_space_clear(&state);
	mak4_docking_clear(&docking);
	puts("PASS: new desktop and tiled Space creation, active matching and "
	     "teardown");
	objc_autoreleasePoolPop(pool);
	return 0;
}
