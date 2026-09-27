#import <AppKit/AppKit.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/menubar/spaces.h"
#include "../src/panel/docking.h"
#include "../src/panel/space-state.h"

static NSDictionary *
desktop_space(uint64_t sid)
{
	return @{@"id64": @(sid), @"type": @0};
}

static NSDictionary *
tiled_space(uint64_t parent, uint64_t wall)
{
	return @{
		@"id64": @(parent),
		@"type": @4,
		@"WallSpace": @{@"id64": @(wall), @"type": @6},
		@"TileLayoutManager": @{@"TileSpaces": @[@{@"id64": @(parent + 100), @"type": @5}]}
	};
}

int
main(void)
{
	@autoreleasepool {
		NSScreen *screen = NSScreen.screens.firstObject;
		uint32_t display;
		NSArray *topo1, *topo2, *topo3;
		struct mak4_space_target targets[8];
		size_t n;
		struct mak4_space_state state = {0};
		struct mak4_docking docking = {0};
		char k10[48], k20[48], k31[48];
		NSSet *live;

		assert(screen != nil);
		display = mak4_screen_display(screen);
		assert(display != 0);

		/* 1. Initial single desktop */
		topo1 = @[@{
			@"Display Identifier": @"Main",
			@"Current Space": desktop_space(10),
			@"Spaces": @[desktop_space(10)]
		}];
		n = mak4_space_targets(topo1, targets, 8);
		assert(n == 1);
		assert(targets[0].parent == 10 && targets[0].space == 10 && !targets[0].fullscreen);
		assert(mak4_space_current(&targets[0], topo1) == 1);

		/* 2. New desktop (20) and new tiled Space (parent=30, wall=31) created after startup */
		topo2 = @[@{
			@"Display Identifier": @"Main",
			@"Current Space": tiled_space(30, 31),
			@"Spaces": @[desktop_space(10), desktop_space(20), tiled_space(30, 31)]
		}];
		n = mak4_space_targets(topo2, targets, 8);
		assert(n == 3);
		assert(targets[0].parent == 10 && targets[0].space == 10 && !targets[0].fullscreen);
		assert(targets[1].parent == 20 && targets[1].space == 20 && !targets[1].fullscreen);
		assert(targets[2].parent == 30 && targets[2].space == 31 && targets[2].fullscreen);
		assert(mak4_space_current(&targets[0], topo2) == 0);
		assert(mak4_space_current(&targets[1], topo2) == 0);
		assert(mak4_space_current(&targets[2], topo2) == 1);

		mak4_space_key(&targets[0], k10);
		mak4_space_key(&targets[1], k20);
		mak4_space_key(&targets[2], k31);
		mak4_space_set_front(&state, k10, 1001);
		mak4_space_set_front(&state, k20, 1002);
		mak4_space_set_front(&state, k31, 1003);
		assert(mak4_space_front(&state, k10) == 1001);
		assert(mak4_space_front(&state, k20) == 1002);
		assert(mak4_space_front(&state, k31) == 1003);

		/* 3. Tiled Space closed, returning to desktop 20 */
		topo3 = @[@{
			@"Display Identifier": @"Main",
			@"Current Space": desktop_space(20),
			@"Spaces": @[desktop_space(10), desktop_space(20)]
		}];
		n = mak4_space_targets(topo3, targets, 8);
		assert(n == 2);
		assert(mak4_space_current(&targets[1], topo3) == 1);
		live = [NSSet setWithObjects:@(k10), @(k20), nil];
		mak4_space_retain(&state, &docking, (__bridge CFSetRef)live);
		assert(mak4_space_front(&state, k10) == 1001);
		assert(mak4_space_front(&state, k20) == 1002);
		assert(mak4_space_front(&state, k31) == 0);
		mak4_space_clear(&state);
		mak4_docking_clear(&docking);

		puts("PASS: new desktop and tiled Space creation, active matching and teardown");
	}
	return 0;
}
