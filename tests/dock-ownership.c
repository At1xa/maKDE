/* Offline own-process contract tests for Dock universal ownership. */
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/universal-owner.h"

#define REQUIRE(expr)                                                      \
        do {                                                               \
                if (!(expr)) {                                             \
                        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, \
                                #expr);                                    \
                        return 1;                                          \
                }                                                          \
        } while (0)

static int
test_policy_matrix(void)
{
	static const uint32_t req = MAK4_OWNERSHIP_ENTITLED_UNIVERSAL |
	                            MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES |
	                            MAK4_OWNERSHIP_ENTITLED_WALLPAPER |
	                            MAK4_OWNERSHIP_ENTITLED_WM_CLIENT;
	static const uint32_t req_bits[4] = {
		MAK4_OWNERSHIP_ENTITLED_UNIVERSAL,
		MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES,
		MAK4_OWNERSHIP_ENTITLED_WALLPAPER,
		MAK4_OWNERSHIP_ENTITLED_WM_CLIENT
	};
	struct mak4_dock_ownership_contract base;
	struct mak4_dock_ownership_contract cur;
	char uuid_str[37];
	size_t i;

	memset(&base, 0, sizeof(base));
	base.skylight_admitted = 1;
	base.skylight_uuid_valid = 1;
	memcpy(base.skylight_uuid, mak4_skylight_26b131_uuid,
	       sizeof(base.skylight_uuid));
	base.entitlements = req;
	base.universal_owner_rc = kCGErrorSuccess;
	base.managed_space_id = 42;
	base.dock_server_checkin = KERN_SUCCESS;
	base.dock_spaces_checkin = KERN_SUCCESS;
	base.dock_fullscreen_checkin = KERN_SUCCESS;
	base.dock_wallpaper_checkin = KERN_SUCCESS;
	base.amfi_checked = 1;
	base.amfi_plain_exit = 0;
	base.amfi_entitled_signal = 0;
	base.amfi_entitled_exit = 0;

	REQUIRE(mak4_dock_ownership_transferable(NULL) == 0);
	REQUIRE(mak4_dock_ownership_transferable(&base) == 1);

	mak4_dock_ownership_format_uuid(mak4_skylight_26b131_uuid, uuid_str);
	REQUIRE(!strcmp(uuid_str, "1AD26AFB-B313-3086-95F0-43FC18B8FBCA"));

	cur = base;
	cur.skylight_admitted = 0;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	for (i = 0; i < 4; i++) {
		cur = base;
		cur.entitlements &= ~req_bits[i];
		REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);
	}

	cur = base;
	cur.universal_owner_rc = kCGErrorInvalidConnection;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	cur = base;
	cur.managed_space_id = 0;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	cur = base;
	cur.dock_server_checkin = BOOTSTRAP_NOT_PRIVILEGED;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	cur = base;
	cur.dock_spaces_checkin = BOOTSTRAP_NOT_PRIVILEGED;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	cur = base;
	cur.dock_fullscreen_checkin = BOOTSTRAP_NOT_PRIVILEGED;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	cur = base;
	cur.dock_wallpaper_checkin = BOOTSTRAP_NOT_PRIVILEGED;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	cur = base;
	cur.amfi_entitled_signal = SIGKILL;
	REQUIRE(mak4_dock_ownership_transferable(&cur) == 0);

	return 0;
}

int
main(int argc, char **argv)
{
	struct mak4_dock_ownership_contract c;
	char self[PATH_MAX];

	if (argc == 2 && !strcmp(argv[1], "--amfi-noop"))
		return 0;
	if (test_policy_matrix() != 0)
		return 1;
	if (!realpath(argv[0], self)) {
		fprintf(stderr, "%s:%d: realpath failed\n", __FILE__,
		        __LINE__);
		return 1;
	}
	REQUIRE(mak4_dock_ownership_probe(&c) == 1);
	REQUIRE(c.skylight_admitted == 1);
	REQUIRE(c.skylight_uuid_valid == 1);
	REQUIRE(!memcmp(c.skylight_uuid, mak4_skylight_26b131_uuid,
	                sizeof(mak4_skylight_26b131_uuid)));
	REQUIRE(c.entitlements == 0);
	REQUIRE(c.universal_owner_rc == kCGErrorInvalidConnection);
	REQUIRE(c.managed_space_id == 0);
	REQUIRE(c.dock_server_checkin == BOOTSTRAP_NOT_PRIVILEGED);
	REQUIRE(c.dock_spaces_checkin == BOOTSTRAP_NOT_PRIVILEGED);
	REQUIRE(c.dock_fullscreen_checkin == BOOTSTRAP_NOT_PRIVILEGED);
	REQUIRE(c.dock_wallpaper_checkin == BOOTSTRAP_NOT_PRIVILEGED);

	REQUIRE(mak4_dock_ownership_amfi_probe(self, &c.amfi_plain_exit,
	                                       &c.amfi_entitled_signal,
	                                       &c.amfi_entitled_exit) == 1);
	c.amfi_checked = 1;
	REQUIRE(c.amfi_plain_exit == 0);
	REQUIRE(c.amfi_entitled_signal == SIGKILL);
	REQUIRE(c.amfi_entitled_exit == -1);
	REQUIRE(mak4_dock_ownership_transferable(&c) == 0);

	puts("PASS: dock ownership contract");
	return 0;
}
