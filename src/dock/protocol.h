/* Dock MIG compatibility wire contracts. */
enum {
	MKD_DOCK_REGISTER_CLIENT_MSG = 0x17907,
	MKD_DOCK_BOOL_PREF_MSG = 0x17908,
	MKD_DOCK_SET_BOOL_PREF_MSG = 0x17909,
	MKD_DOCK_FLOAT_PREF_MSG = 0x1790a,
	MKD_DOCK_SET_FLOAT_PREF_MSG = 0x1790b,
	MKD_DOCK_ENUM_PREF_MSG = 0x1790c,
	MKD_DOCK_ORIENTATION_PREF_MSG = 0x1790e,
	MKD_DOCK_EXPOSE_CORNERS_MSG = 0x17910,
	MKD_DOCK_EXPOSE_CORNERS_MOD_MSG = 0x17912,
	MKD_DOCK_WORKSPACE_COUNT_MSG = 0x17915,
	MKD_PROCESS_LABEL_MESSAGE = 0x17925,
	MKD_DOCK_CLIENT_GEOMETRY_MSG = 0x17af0,
	MKD_DOCK_HANDOFF_MSG = 0x4d4b0d01,
	MKD_DOCK_RETURN_MSG = 0x4d4b0d02,
	MKD_DOCK_SERVER_START = 0x178f4,
	MKD_DOCK_SERVER_END = 0x17928,
	MKD_DOCK_SERVER_MAXSIZE = 0x48
};
#define MKD_MIG_REQ              \
        mach_msg_header_t header; \
        NDR_record_t ndr
#define MKD_MIG_REP  \
        MKD_MIG_REQ; \
        kern_return_t result
#define MKD_MIG_HDR              \
        mach_msg_header_t header; \
        mach_msg_body_t body
#pragma pack(push, 4)
struct mkd_dock_bool_pref_req {
	MKD_MIG_REQ;
	uint32_t key;
};
struct mkd_dock_bool_pref_reply {
	MKD_MIG_REP;
	int32_t value, status;
};
struct mkd_dock_set_bool_pref_req {
	MKD_MIG_REQ;
	uint32_t key;
	int32_t value;
};
struct mkd_dock_set_bool_pref_reply {
	MKD_MIG_REP;
	int32_t status;
};
struct mkd_dock_float_pref_reply {
	MKD_MIG_REP;
	float value;
	int32_t status;
};
struct mkd_dock_set_float_pref_req {
	MKD_MIG_REQ;
	uint32_t key;
	float value;
	int32_t persist;
};
struct mkd_dock_orientation_pref_reply {
	MKD_MIG_REP;
	int32_t orientation, pinning, status;
};
struct mkd_dock_expose_corners_reply {
	MKD_MIG_REP;
	int32_t corners[4], status;
};
struct mkd_dock_expose_corners_mod_reply {
	MKD_MIG_REP;
	int32_t corners[4], modifiers[4], status;
};
struct mkd_dock_workspace_count_reply {
	MKD_MIG_REP;
	int32_t enabled, count;
};
struct mkd_dock_client_registration {
	MKD_MIG_HDR;
	mach_msg_port_descriptor_t callback;
	NDR_record_t ndr;
	uint64_t processSerial;
};
struct mkd_dock_client_geometry {
	MKD_MIG_REQ;
	double x, y, width, height;
	int32_t reason, orientation, reserved;
};
struct mkd_label_request {
	MKD_MIG_HDR;
	mach_msg_ool_descriptor_t data;
	NDR_record_t ndr;
	uint64_t processSerial;
	uint32_t length;
	double rectangle[4], size[2];
	uint32_t flags;
};
#pragma pack(pop)
struct mkd_dock_handoff {
	MKD_MIG_HDR;
	mach_msg_port_descriptor_t server, forward, back;
};
struct mkd_dock_return {
	MKD_MIG_HDR;
	mach_msg_port_descriptor_t server;
};
int mkd_dock_bool_preference(uint32_t, int32_t *, int32_t *);
int mkd_dock_set_bool_preference(uint32_t, int32_t *);
void mkd_dock_client_registration_init(struct mkd_dock_client_registration *,
                                        mach_port_t, mach_port_t, uint64_t);
int mkd_dock_client_registration_valid(
	const struct mkd_dock_client_registration *);
int mkd_dock_client_geometry_decode(const mach_msg_header_t *, size_t,
                                     struct mkd_dock_client_geometry *);
const char *mkd_dock_label_decode(const struct mkd_label_request *,
                                   CFStringRef *);
int mkd_dock_forward_rewrite(mach_msg_header_t *, mach_port_t, mach_port_t *);
