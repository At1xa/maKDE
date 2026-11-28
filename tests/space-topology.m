#define TEST_APPKIT
#include "helpers.h"
#include "../src/objc.h"
#include "../src/menubar/spaces.h"
#include "../src/panel/docking.h"
#include "../src/panel/space-state.h"

static NSDictionary *desktop_space(uint64_t sid) { return @{@"id64": @(sid), @"type": @0}; }
static NSDictionary *tiled_space(uint64_t parent, uint64_t wall) {
	return @{@"id64": @(parent), @"type": @4, @"WallSpace": @{@"id64": @(wall), @"type": @6},
	    @"TileLayoutManager": @{@"TileSpaces": @[@{@"id64": @(parent + 100), @"type": @5}]}};
}
static NSArray *topo(NSDictionary *cur, NSArray *spaces) {
	return @[@{@"Display Identifier": @"Main", @"Current Space": cur, @"Spaces": spaces}];
}

int main(void) {
	@autoreleasepool {
		NSScreen *screen = NSScreen.screens.firstObject;
		NSArray *t1, *t2, *t3;
		struct mak4_space_target targets[8];
		struct mak4_space_state state = {0};
		struct mak4_docking docking = {0};
		char k10[48], k20[48], k31[48];

		CHECK(screen != nil && mak4_screen_display(screen) != 0);
		t1 = topo(desktop_space(10), @[desktop_space(10)]);
		CHECK(mak4_space_targets(t1, targets, 8) == 1 && targets[0].parent == 10 &&
		    targets[0].space == 10 && !targets[0].fullscreen && mak4_space_current(&targets[0], t1) == 1);

		t2 = topo(tiled_space(30, 31), @[desktop_space(10), desktop_space(20), tiled_space(30, 31)]);
		CHECK(mak4_space_targets(t2, targets, 8) == 3 &&
		    targets[0].parent == 10 && targets[0].space == 10 && !targets[0].fullscreen &&
		    targets[1].parent == 20 && targets[1].space == 20 && !targets[1].fullscreen &&
		    targets[2].parent == 30 && targets[2].space == 31 && targets[2].fullscreen &&
		    !mak4_space_current(&targets[0], t2) && !mak4_space_current(&targets[1], t2) && mak4_space_current(&targets[2], t2));

		mak4_space_key(&targets[0], k10); mak4_space_key(&targets[1], k20); mak4_space_key(&targets[2], k31);
		mak4_space_set_front(&state, k10, 1001); mak4_space_set_front(&state, k20, 1002); mak4_space_set_front(&state, k31, 1003);
		CHECK(mak4_space_front(&state, k10) == 1001 && mak4_space_front(&state, k20) == 1002 && mak4_space_front(&state, k31) == 1003);

		t3 = topo(desktop_space(20), @[desktop_space(10), desktop_space(20)]);
		CHECK(mak4_space_targets(t3, targets, 8) == 2 && mak4_space_current(&targets[1], t3) == 1);
		mak4_space_retain(&state, &docking, (__bridge CFSetRef)[NSSet setWithObjects:@(k10), @(k20), nil]);
		CHECK(mak4_space_front(&state, k10) == 1001 && mak4_space_front(&state, k20) == 1002 && mak4_space_front(&state, k31) == 0);
		mak4_space_clear(&state); mak4_docking_clear(&docking);
		puts("PASS: new desktop and tiled Space creation, active matching and teardown");
	}
	return 0;
}
