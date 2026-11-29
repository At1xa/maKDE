/* Read-only own-process probe of Dock universal-owner and AMFI gates. */
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <mach/mach.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/universal-owner.h"

int
main(int argc, char **argv)
{
	struct mak4_dock_ownership_contract c;
	char self[PATH_MAX];
	char uuid_str[37];
	int match_26b131 = 0;

	if (argc == 2 && !strcmp(argv[1], "--amfi-noop"))
		return 0;
	if (!realpath(argv[0], self)) {
		perror("realpath");
		return 1;
	}
	if (!mak4_dock_ownership_probe(&c)) {
		fprintf(stderr, "ERROR: ownership probe failed\n");
		return 1;
	}
	if (!mak4_dock_ownership_amfi_probe(self, &c.amfi_plain_exit,
	                                    &c.amfi_entitled_signal,
	                                    &c.amfi_entitled_exit)) {
		fprintf(stderr, "ERROR: AMFI child probe failed\n");
		return 1;
	}
	c.amfi_checked = 1;
	if (c.skylight_uuid_valid) {
		mak4_dock_ownership_format_uuid(c.skylight_uuid, uuid_str);
		match_26b131 =
			!memcmp(c.skylight_uuid, mak4_skylight_26b131_uuid,
			        sizeof(mak4_skylight_26b131_uuid));
	} else {
		snprintf(uuid_str, sizeof(uuid_str), "unavailable");
	}
	printf("skylight_admitted=%d\n", c.skylight_admitted);
	printf("skylight_uuid=%s\n", uuid_str);
	printf("skylight_26b131_match=%d\n", match_26b131);
	printf("entitlements_mask=0x%02x\n", c.entitlements);
	printf("entitled_universal_owner=%d\n",
	       !!(c.entitlements & MAK4_OWNERSHIP_ENTITLED_UNIVERSAL));
	printf("entitled_skylight_windowmanager=%d\n",
	       !!(c.entitlements & MAK4_OWNERSHIP_ENTITLED_WINDOWMANAGER));
	printf("entitled_system_gestures=%d\n",
	       !!(c.entitlements & MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES));
	printf("entitled_desktop_effects=%d\n",
	       !!(c.entitlements & MAK4_OWNERSHIP_ENTITLED_DESKTOP_EFFECTS));
	printf("entitled_wallpaper=%d\n",
	       !!(c.entitlements & MAK4_OWNERSHIP_ENTITLED_WALLPAPER));
	printf("entitled_windowmanager_client=%d\n",
	       !!(c.entitlements & MAK4_OWNERSHIP_ENTITLED_WM_CLIENT));
	printf("entitled_dock_spaces=%d\n",
	       !!(c.entitlements & MAK4_OWNERSHIP_ENTITLED_DOCK_SPACES));
	printf("universal_owner_rc=%d (0x%x)\n", (int)c.universal_owner_rc,
	       (unsigned)c.universal_owner_rc);
	printf("managed_space_id=%llu\n",
	       (unsigned long long)c.managed_space_id);
	printf("checkin_dock_server=%d (0x%x)\n", c.dock_server_checkin,
	       (unsigned)c.dock_server_checkin);
	printf("checkin_dock_spaces=%d (0x%x)\n", c.dock_spaces_checkin,
	       (unsigned)c.dock_spaces_checkin);
	printf("checkin_dock_fullscreen=%d (0x%x)\n",
	       c.dock_fullscreen_checkin, (unsigned)c.dock_fullscreen_checkin);
	printf("checkin_dock_remotedesktoppicture=%d (0x%x)\n",
	       c.dock_wallpaper_checkin, (unsigned)c.dock_wallpaper_checkin);
	printf("amfi_plain_exit=%d\n", c.amfi_plain_exit);
	printf("amfi_entitled_signal=%d\n", c.amfi_entitled_signal);
	printf("amfi_entitled_exit=%d\n", c.amfi_entitled_exit);
	printf("transferable=%d\n", mak4_dock_ownership_transferable(&c));
	return 0;
}
