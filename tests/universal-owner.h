/* Own-process universal-owner, Spaces, wallpaper and AMFI contract probes. */
/* Requires CoreGraphics, mach/mach.h, stddef.h and stdint.h. */

enum {
	MKD_OWNERSHIP_ENTITLED_UNIVERSAL = 1 << 0,
	MKD_OWNERSHIP_ENTITLED_WINDOWMANAGER = 1 << 1,
	MKD_OWNERSHIP_ENTITLED_SYSTEM_GESTURES = 1 << 2,
	MKD_OWNERSHIP_ENTITLED_DESKTOP_EFFECTS = 1 << 3,
	MKD_OWNERSHIP_ENTITLED_WALLPAPER = 1 << 4,
	MKD_OWNERSHIP_ENTITLED_WM_CLIENT = 1 << 5,
	MKD_OWNERSHIP_ENTITLED_DOCK_SPACES = 1 << 6
};

extern const uint8_t mkd_skylight_26b131_uuid[16];

struct mkd_dock_ownership_contract {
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

uint32_t mkd_dock_ownership_entitlements(void);
int mkd_dock_ownership_probe(struct mkd_dock_ownership_contract *out);
int mkd_dock_ownership_amfi_probe(const char *helper, int *plain_exit,
                                   int *entitled_sig, int *entitled_exit);
int mkd_dock_ownership_transferable(
	const struct mkd_dock_ownership_contract *contract);
void mkd_dock_ownership_format_uuid(const uint8_t uuid[16], char out[37]);
