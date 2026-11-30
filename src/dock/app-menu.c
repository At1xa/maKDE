#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/dyld_images.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/ndr.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "../inject/task-port.h"
#include "app-menu.h"

#define MSELF mach_task_self()
#define STRIP(p) ptrauth_strip((p), ptrauth_key_function_pointer)

#pragma pack(push, 4)
struct mak4_app_menu_command {
	mach_msg_header_t hdr;
	NDR_record_t ndr;
	uint32_t cmd;
	uint64_t tag;
	uint32_t mod, win;
	int32_t disp;
};
#pragma pack(pop)

_Static_assert(sizeof(struct mak4_app_menu_command) == 56,
               "DoMenuCommandWithDisplay request must be 56 bytes");

static struct {
	pid_t pid;
	mach_port_t port;
} *ents;
static size_t nents, cap;

static void *
hisvc(const char *n)
{
	static void *img;

	if (!img)
		img = dlopen("/System/Library/Frameworks/"
		             "ApplicationServices.framework/Frameworks/"
		             "HIServices.framework/HIServices",
		             RTLD_NOW | RTLD_NOLOAD);
	return img ? dlsym(img, n) : NULL;
}

static int64_t
sext(uint64_t v, int b)
{
	uint64_t m = 1ULL << (b - 1);

	return (int64_t)((v ^ m) - m);
}

const mach_port_t *
mak4_app_menu_client_port_slot(void)
{
	const uint32_t *c = STRIP(hisvc("CoreDockRegisterClientWithRunLoop"));
	const void *get = STRIP(hisvc("MSHGetMachPortFromSource"));
	int i;

	for (i = 0; c && get && i < 80; i++) {
		uint32_t adrp, ins, reg;
		uintptr_t base;

		if ((c[i] & 0xFC000000u) != 0x94000000u ||
		    (const void *)(c + i + sext(c[i] & 0x3FFFFFFu, 26)) != get)
			continue;
		adrp = c[i + 1];
		if ((adrp & 0x9F000000u) != 0x90000000u)
			return NULL;
		base = (((uintptr_t)(c + i + 1)) & ~0xfffUL) +
		       ((uint64_t)sext(((adrp >> 29) & 3u) |
		                               (((adrp >> 5) & 0x7FFFFu) << 2),
		                       21)
		        << 12);
		reg = adrp & 31u;
		ins = c[i + 2];
		if ((ins & 0xFF800000u) == 0x91000000u &&
		    ((ins >> 5) & 31u) == reg) {
			base += (uintptr_t)((ins >> 10) & 0xFFFu)
			        << (((ins >> 22) & 1u) ? 12 : 0);
			reg = ins & 31u;
			ins = c[i + 3];
		}
		return ((ins & 0xFFC0001Fu) == 0xB9000000u &&
		        ((ins >> 5) & 31u) == reg) ?
		               (const mach_port_t *)(base +
		                                     ((ins >> 10) & 0xFFFu) *
		                                             4) :
		               NULL;
	}
	return NULL;
}

uint64_t
mak4_app_menu_adjust_slot(uint64_t slot, uint64_t self_s, uint64_t tgt_s)
{
	return slot ? slot - self_s + tgt_s : 0;
}

uint32_t
mak4_app_menu_decode_dynamic_modifiers(uint32_t dyn)
{
	static const uint32_t m[4] = { 0x80000u, 0x100000u, 0x40000u,
	                               0x20000u };
	uint32_t f = 0;
	unsigned i;

	for (i = 0; i < 4; i++)
		if (dyn & (1u << i))
			f |= m[i];
	return f;
}

static int
dyld_cache(mach_port_t task, uint64_t *slide, uint8_t uuid[16])
{
	struct task_dyld_info ti;
	mach_msg_type_number_t cnt = TASK_DYLD_INFO_COUNT;
	struct dyld_all_image_infos ii;
	mach_vm_size_t min = offsetof(struct dyld_all_image_infos,
	                              sharedCacheUUID) +
	                     16,
		       want, rd = 0;

	if (task_info(task, TASK_DYLD_INFO, (task_info_t)&ti, &cnt) ||
	    ti.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64 ||
	    !ti.all_image_info_addr || ti.all_image_info_size < min)
		return 0;
	memset(&ii, 0, sizeof(ii));
	want = ti.all_image_info_size < sizeof(ii) ? ti.all_image_info_size :
	                                             sizeof(ii);
	if (mach_vm_read_overwrite(task, ti.all_image_info_addr, want,
	                           (mach_vm_address_t)&ii, &rd) ||
	    rd != want || ii.version < 13)
		return 0;
	*slide = (uint64_t)ii.sharedCacheSlide;
	memcpy(uuid, ii.sharedCacheUUID, 16);
	return 1;
}

mach_port_t
mak4_app_menu_take_port(pid_t pid)
{
	static int chk, ok;
	static uint64_t ss;
	static uint8_t su[16];
	const mach_port_t *slot = mak4_app_menu_client_port_slot();
	mach_port_t t = 0, send = 0, nm = 0;
	uint64_t addr, ts = 0;
	uint8_t tu[16];
	mach_vm_size_t rd = 0;
	mach_port_type_t ty = 0;
	mach_msg_type_name_t acq = 0;

	if (!slot || pid <= 0 || mak4_task_for_pid(pid, &t))
		return 0;
	if (!chk) {
		chk = 1;
		ok = dyld_cache(MSELF, &ss, su);
	}
	addr = (uint64_t)(uintptr_t)slot;
	if (ok && dyld_cache(t, &ts, tu) && !memcmp(su, tu, 16))
		addr = mak4_app_menu_adjust_slot(addr, ss, ts);
	if (!mach_vm_read_overwrite(t, addr, sizeof(nm),
	                            (mach_vm_address_t)&nm, &rd) &&
	    rd == sizeof(nm) && MACH_PORT_VALID(nm) &&
	    !mach_port_type(t, nm, &ty) && (ty & MACH_PORT_TYPE_RECEIVE))
		mach_port_extract_right(t, nm, MACH_MSG_TYPE_MAKE_SEND, &send,
		                        &acq);
	mach_port_deallocate(MSELF, t);
	return send;
}

CFArrayRef
mak4_app_menu_copy(mach_port_t port, mach_msg_timeout_t to)
{
	int (*unser)(const void *, uint64_t, CFTypeRef *) =
		hisvc("UnserializeCFType");
	mach_port_t rep = 0;
	union {
		mach_msg_header_t hdr;
		uint8_t b[256];
	} m = { 0 };
	kern_return_t rc;
	CFArrayRef arr = NULL;

	if (!port || !unser ||
	    mach_port_allocate(MSELF, MACH_PORT_RIGHT_RECEIVE, &rep))
		return NULL;
	m.hdr = (mach_msg_header_t){ .msgh_bits = MACH_MSGH_BITS(
					     MACH_MSG_TYPE_COPY_SEND,
					     MACH_MSG_TYPE_MAKE_SEND_ONCE),
	                             .msgh_size = sizeof(mach_msg_header_t),
	                             .msgh_remote_port = port,
	                             .msgh_local_port = rep,
	                             .msgh_id = MAK4_APP_MENU_COPY_MSG };
	rc = mach_msg(&m.hdr,
	              MACH_SEND_MSG | MACH_RCV_MSG | MACH_SEND_TIMEOUT |
	                      MACH_RCV_TIMEOUT,
	              sizeof(mach_msg_header_t), sizeof(m), rep, to, 0);
	mach_port_mod_refs(MSELF, rep, MACH_PORT_RIGHT_RECEIVE, -1);
	if (rc)
		return NULL;
	if (m.hdr.msgh_id == MAK4_APP_MENU_COPY_MSG + 100 &&
	    (m.hdr.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    m.hdr.msgh_size == 64) {
		mach_msg_body_t body;
		mach_msg_ool_descriptor_t data;
		uint32_t len;
		int32_t st;
		CFTypeRef dec = NULL;

		memcpy(&body, m.b + sizeof(mach_msg_header_t), sizeof(body));
		memcpy(&data, m.b + 28, sizeof(data));
		memcpy(&len, m.b + 0x38, sizeof(len));
		memcpy(&st, m.b + 0x3c, sizeof(st));
		if (body.msgh_descriptor_count == 1 &&
		    data.type == MACH_MSG_OOL_DESCRIPTOR && data.address &&
		    !st && len <= data.size &&
		    !unser(data.address, len, &dec) && dec) {
			if (CFGetTypeID(dec) == CFArrayGetTypeID())
				arr = (CFArrayRef)dec;
			else
				CFRelease(dec);
		}
	}
	mach_msg_destroy(&m.hdr);
	return arr;
}

int
mak4_app_menu_perform_with_display(mach_port_t port, uint32_t cmd,
                                   uint64_t tag, uint32_t mod, int32_t disp)
{
	struct mak4_app_menu_command m;

	if (!port)
		return 0;
	m = (struct mak4_app_menu_command){
		.hdr = { .msgh_bits =
		                 MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0),
		         .msgh_size = sizeof(m),
		         .msgh_remote_port = port,
		         .msgh_id = MAK4_APP_MENU_DO_COMMAND_MSG },
		.ndr = NDR_record,
		.cmd = cmd,
		.tag = tag,
		.mod = mod,
		.disp = disp
	};
	return !mach_msg(&m.hdr, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(m),
	                 0, 0, 200, 0);
}

int
mak4_app_menu_perform(mach_port_t port, uint32_t cmd, uint64_t tag)
{
	return mak4_app_menu_perform_with_display(port, cmd, tag, 0, 0);
}

static void
drop(size_t i)
{
	mach_port_deallocate(MSELF, ents[i].port);
	ents[i] = ents[--nents];
}

mach_port_t
mak4_app_menu_port_for_pid(pid_t pid)
{
	mach_port_t taken;
	size_t i;

	for (i = 0; i < nents; i++) {
		mach_port_type_t ty = 0;

		if (ents[i].pid != pid)
			continue;
		if (!mach_port_type(MSELF, ents[i].port, &ty) &&
		    !(ty & MACH_PORT_TYPE_DEAD_NAME))
			return ents[i].port;
		drop(i--);
		break;
	}
	if (!(taken = mak4_app_menu_take_port(pid)))
		return 0;
	if (nents == cap) {
		size_t next = cap ? cap * 2 : 16;
		void *p = realloc(ents, next * sizeof(*ents));

		if (!p) {
			mach_port_deallocate(MSELF, taken);
			return 0;
		}
		ents = p;
		cap = next;
	}
	ents[nents].pid = pid;
	ents[nents++].port = taken;
	return taken;
}

void
mak4_app_menu_invalidate_pid(pid_t pid)
{
	size_t i;

	for (i = 0; i < nents; i++)
		if (ents[i].pid == pid) {
			drop(i);
			return;
		}
}

size_t
mak4_app_menu_port_count(void)
{
	return nents;
}
