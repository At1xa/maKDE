/* Own-process universal-owner, Spaces, wallpaper and AMFI contract probes. */
/* Requires CoreGraphics, mach/mach.h, stddef.h and stdint.h. */

enum {
	MAK4_OWNERSHIP_ENTITLED_UNIVERSAL = 1 << 0,
	MAK4_OWNERSHIP_ENTITLED_WINDOWMANAGER = 1 << 1,
	MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES = 1 << 2,
	MAK4_OWNERSHIP_ENTITLED_DESKTOP_EFFECTS = 1 << 3,
	MAK4_OWNERSHIP_ENTITLED_WALLPAPER = 1 << 4,
	MAK4_OWNERSHIP_ENTITLED_WM_CLIENT = 1 << 5,
	MAK4_OWNERSHIP_ENTITLED_DOCK_SPACES = 1 << 6
};

extern const uint8_t mak4_skylight_26b131_uuid[16];

struct mak4_dock_ownership_contract {
	int skylight_admitted;
	int skylight_uuid_valid;
	uint8_t skylight_uuid[16];
	uint32_t entitlements;
	CGError universal_owner_rc;
	uint64_t managed_space_id;
	kern_return_t dock_server_checkin;
	kern_return_t dock_spaces_checkin;
	kern_return_t dock_fullscreen_checkin;
	kern_return_t dock_wallpaper_checkin;
	int amfi_checked;
	int amfi_plain_exit;
	int amfi_entitled_signal;
	int amfi_entitled_exit;
};

int mak4_dock_ownership_self_entitled(const char *key);
uint32_t mak4_dock_ownership_entitlements(void);
int mak4_dock_ownership_probe(struct mak4_dock_ownership_contract *out);
int mak4_dock_ownership_amfi_probe(const char *helper, int *plain_exit,
                                   int *entitled_sig, int *entitled_exit);
int mak4_dock_ownership_transferable(
	const struct mak4_dock_ownership_contract *contract);
void mak4_dock_ownership_format_uuid(const uint8_t uuid[16], char out[37]);
