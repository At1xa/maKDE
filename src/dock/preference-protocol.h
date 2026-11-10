/* Dock 485b9145..., _DSGetBooleanPreference server stub 0x1001195a0. */
#ifndef MAK4_DOCK_PREFERENCE_PROTOCOL_H
#define MAK4_DOCK_PREFERENCE_PROTOCOL_H

#include <mach/mach.h>
#include <mach/ndr.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	MAK4_DOCK_BOOL_PREF_MSG = 0x17908,
	MAK4_DOCK_SET_BOOL_PREF_MSG = 0x17909,
	MAK4_DOCK_FLOAT_PREF_MSG = 0x1790a,
	MAK4_DOCK_SET_FLOAT_PREF_MSG = 0x1790b,
	MAK4_DOCK_ENUM_PREF_MSG = 0x1790c,
	MAK4_DOCK_ORIENTATION_PREF_MSG = 0x1790e,
	MAK4_DOCK_EXPOSE_CORNERS_MSG = 0x17910,
	MAK4_DOCK_EXPOSE_CORNERS_MOD_MSG = 0x17912,
	MAK4_DOCK_WORKSPACE_COUNT_MSG = 0x17915
};

#pragma pack(push, 4)
struct mak4_dock_bool_pref_req {
	mach_msg_header_t header;
	NDR_record_t ndr;
	uint32_t key;
};

struct mak4_dock_bool_pref_reply {
	mach_msg_header_t header;
	NDR_record_t ndr;
	kern_return_t result;
	int32_t value, status;
};

struct mak4_dock_set_bool_pref_req {
	mach_msg_header_t header;
	NDR_record_t ndr;
	uint32_t key;
	int32_t value;
};

struct mak4_dock_set_bool_pref_reply {
	mach_msg_header_t header;
	NDR_record_t ndr;
	kern_return_t result;
	int32_t status;
};

struct mak4_dock_float_pref_reply {
	mach_msg_header_t header;
	NDR_record_t ndr;
	kern_return_t result;
	float value;
	int32_t status;
};

struct mak4_dock_set_float_pref_req {
	mach_msg_header_t header;
	NDR_record_t ndr;
	uint32_t key;
	float value;
	int32_t persist;
};

struct mak4_dock_orientation_pref_reply {
	mach_msg_header_t header;
	NDR_record_t ndr;
	kern_return_t result;
	int32_t orientation, pinning, status;
};

struct mak4_dock_expose_corners_reply {
	mach_msg_header_t header;
	NDR_record_t ndr;
	kern_return_t result;
	int32_t corners[4], status;
};

struct mak4_dock_expose_corners_mod_reply {
	mach_msg_header_t header;
	NDR_record_t ndr;
	kern_return_t result;
	int32_t corners[4], modifiers[4], status;
};

struct mak4_dock_workspace_count_reply {
	mach_msg_header_t header;
	NDR_record_t ndr;
	kern_return_t result;
	int32_t enabled, count;
};
#pragma pack(pop)

int mak4_dock_bool_preference(uint32_t key, int32_t *value, int32_t *status);
int mak4_dock_set_bool_preference(uint32_t key, int32_t *status);

#ifdef __cplusplus
}
#endif

#endif
