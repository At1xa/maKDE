/* Dock MIG compatibility wire contracts. */
enum {
	MAK4_DOCK_REGISTER_CLIENT_MSG = 0x17907,
	MAK4_DOCK_BOOL_PREF_MSG = 0x17908,
	MAK4_DOCK_SET_BOOL_PREF_MSG = 0x17909,
	MAK4_DOCK_FLOAT_PREF_MSG = 0x1790a,
	MAK4_DOCK_SET_FLOAT_PREF_MSG = 0x1790b,
	MAK4_DOCK_ENUM_PREF_MSG = 0x1790c,
	MAK4_DOCK_ORIENTATION_PREF_MSG = 0x1790e,
	MAK4_DOCK_EXPOSE_CORNERS_MSG = 0x17910,
	MAK4_DOCK_EXPOSE_CORNERS_MOD_MSG = 0x17912,
	MAK4_DOCK_WORKSPACE_COUNT_MSG = 0x17915,
	MAK4_PROCESS_LABEL_MESSAGE = 0x17925,
	MAK4_DOCK_CLIENT_GEOMETRY_MSG = 0x17af0,
	MAK4_DOCK_HANDOFF_MSG = 0x4d4b0d01,
	MAK4_DOCK_RETURN_MSG = 0x4d4b0d02,
	MAK4_DOCK_SERVER_START = 0x178f4,
	MAK4_DOCK_SERVER_END = 0x17928,
	MAK4_DOCK_SERVER_MAXSIZE = 0x48
};
#define MAK4_MIG_REQ              \
        mach_msg_header_t header; \
        NDR_record_t ndr
#define MAK4_MIG_REP  \
        MAK4_MIG_REQ; \
        kern_return_t result
#define MAK4_MIG_HDR              \
        mach_msg_header_t header; \
        mach_msg_body_t body
#pragma pack(push, 4)
struct mak4_dock_bool_pref_req {
	MAK4_MIG_REQ;
	uint32_t key;
};
struct mak4_dock_bool_pref_reply {
	MAK4_MIG_REP;
	int32_t value, status;
};
struct mak4_dock_set_bool_pref_req {
	MAK4_MIG_REQ;
	uint32_t key;
	int32_t value;
};
struct mak4_dock_set_bool_pref_reply {
	MAK4_MIG_REP;
	int32_t status;
};
struct mak4_dock_float_pref_reply {
	MAK4_MIG_REP;
	float value;
	int32_t status;
};
struct mak4_dock_set_float_pref_req {
	MAK4_MIG_REQ;
	uint32_t key;
	float value;
	int32_t persist;
};
struct mak4_dock_orientation_pref_reply {
	MAK4_MIG_REP;
	int32_t orientation, pinning, status;
};
struct mak4_dock_expose_corners_reply {
	MAK4_MIG_REP;
	int32_t corners[4], status;
};
struct mak4_dock_expose_corners_mod_reply {
	MAK4_MIG_REP;
	int32_t corners[4], modifiers[4], status;
};
struct mak4_dock_workspace_count_reply {
	MAK4_MIG_REP;
	int32_t enabled, count;
};
struct mak4_dock_client_registration {
	MAK4_MIG_HDR;
	mach_msg_port_descriptor_t callback;
	NDR_record_t ndr;
	uint64_t processSerial;
};
struct mak4_dock_client_geometry {
	MAK4_MIG_REQ;
	double x, y, width, height;
	int32_t reason, orientation, reserved;
};
struct mak4_label_request {
	MAK4_MIG_HDR;
	mach_msg_ool_descriptor_t data;
	NDR_record_t ndr;
	uint64_t processSerial;
	uint32_t length;
	double rectangle[4], size[2];
	uint32_t flags;
};
#pragma pack(pop)
struct mak4_dock_handoff {
	MAK4_MIG_HDR;
	mach_msg_port_descriptor_t server, forward, back;
};
struct mak4_dock_return {
	MAK4_MIG_HDR;
	mach_msg_port_descriptor_t server;
};
int mak4_dock_bool_preference(uint32_t, int32_t *, int32_t *);
int mak4_dock_set_bool_preference(uint32_t, int32_t *);
void mak4_dock_client_registration_init(struct mak4_dock_client_registration *,
                                        mach_port_t, mach_port_t, uint64_t);
int mak4_dock_client_registration_valid(
	const struct mak4_dock_client_registration *);
int mak4_dock_client_geometry_decode(const mach_msg_header_t *, size_t,
                                     struct mak4_dock_client_geometry *);
const char *mak4_dock_label_decode(const struct mak4_label_request *,
                                   CFStringRef *);
int mak4_dock_forward_rewrite(mach_msg_header_t *, mach_port_t, mach_port_t *);
