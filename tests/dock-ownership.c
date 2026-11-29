#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/universal-owner.h"

static void
req(int ok, const char *expr, int line)
{
	if (!ok) {
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, line, expr);
		exit(1);
	}
}
#define REQ(x) req(!!(x), #x, __LINE__)

static void
test_policy_matrix(void)
{
	static const uint32_t bits[4] = {
		MAK4_OWNERSHIP_ENTITLED_UNIVERSAL,
		MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES,
		MAK4_OWNERSHIP_ENTITLED_WALLPAPER,
		MAK4_OWNERSHIP_ENTITLED_WM_CLIENT
	};
	struct mak4_dock_ownership_contract base = {
		.skylight_admitted = 1,
		.skylight_uuid_valid = 1,
		.entitlements = bits[0] | bits[1] | bits[2] | bits[3],
		.universal_owner_rc = kCGErrorSuccess,
		.managed_space_id = 42,
		.amfi_checked = 1
	};
	struct mak4_dock_ownership_contract c;
	kern_return_t *slots[4];
	char uuid[37];
	size_t i;

	REQ(!mak4_dock_ownership_transferable(NULL) &&
	    mak4_dock_ownership_transferable(&base));
	mak4_dock_ownership_format_uuid(mak4_skylight_26b131_uuid, uuid);
	REQ(!strcmp(uuid, "1AD26AFB-B313-3086-95F0-43FC18B8FBCA"));

	c = base;
	c.skylight_admitted = 0;
	REQ(!mak4_dock_ownership_transferable(&c));
	for (i = 0; i < 4; i++) {
		c = base;
		c.entitlements &= ~bits[i];
		REQ(!mak4_dock_ownership_transferable(&c));
	}
	c = base;
	c.universal_owner_rc = kCGErrorInvalidConnection;
	REQ(!mak4_dock_ownership_transferable(&c));
	c = base;
	c.managed_space_id = 0;
	REQ(!mak4_dock_ownership_transferable(&c));
	slots[0] = &c.dock_server_checkin;
	slots[1] = &c.dock_spaces_checkin;
	slots[2] = &c.dock_fullscreen_checkin;
	slots[3] = &c.dock_wallpaper_checkin;
	for (i = 0; i < 4; i++) {
		c = base;
		*slots[i] = BOOTSTRAP_NOT_PRIVILEGED;
		REQ(!mak4_dock_ownership_transferable(&c));
	}
	c = base;
	c.amfi_entitled_signal = SIGKILL;
	REQ(!mak4_dock_ownership_transferable(&c));
}

int
main(int argc, char **argv)
{
	struct mak4_dock_ownership_contract c;
	char self[PATH_MAX];

	if (argc > 1 && !strcmp(argv[1], "--amfi-noop"))
		return 0;
	test_policy_matrix();
	REQ(realpath(argv[0], self) && !mak4_dock_ownership_probe(&c));
	REQ(c.skylight_admitted == 1 && c.skylight_uuid_valid == 1 &&
	    !memcmp(c.skylight_uuid, mak4_skylight_26b131_uuid, 16) &&
	    !c.entitlements &&
	    c.universal_owner_rc == kCGErrorInvalidConnection &&
	    !c.managed_space_id &&
	    c.dock_server_checkin == BOOTSTRAP_NOT_PRIVILEGED &&
	    c.dock_spaces_checkin == BOOTSTRAP_NOT_PRIVILEGED &&
	    c.dock_fullscreen_checkin == BOOTSTRAP_NOT_PRIVILEGED &&
	    c.dock_wallpaper_checkin == BOOTSTRAP_NOT_PRIVILEGED);
	REQ(!mak4_dock_ownership_amfi_probe(self, &c.amfi_plain_exit,
	                                    &c.amfi_entitled_signal,
	                                    &c.amfi_entitled_exit) &&
	    !c.amfi_plain_exit && c.amfi_entitled_signal == SIGKILL &&
	    c.amfi_entitled_exit == -1);
	c.amfi_checked = 1;
	REQ(!mak4_dock_ownership_transferable(&c));
	puts("PASS: dock ownership contract");
	return 0;
}
