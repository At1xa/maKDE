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

#include "app-menu.h"

#pragma pack(push, 4)
struct mak4_app_menu_command {
	mach_msg_header_t header;
	NDR_record_t ndr;
	uint32_t command;
	uint64_t tag;
	uint32_t modifiers;
	uint32_t window;
	int32_t display;
};
#pragma pack(pop)

_Static_assert(sizeof(struct mak4_app_menu_command) == 56,
               "DoMenuCommandWithDisplay request must be 56 bytes");

static void *
hiservices(const char *name)
{
	static void *image;

	if (!image)
		image = dlopen("/System/Library/Frameworks/"
		               "ApplicationServices.framework/Frameworks/"
		               "HIServices.framework/HIServices",
		               RTLD_NOW | RTLD_NOLOAD);
	return image ? dlsym(image, name) : NULL;
}

static const void *
hiservices_code(const char *name)
{
	return ptrauth_strip(hiservices(name), ptrauth_key_function_pointer);
}

const mach_port_t *
mak4_app_menu_client_port_slot(void)
{
	const uint32_t *code = (const uint32_t *)hiservices_code(
		"CoreDockRegisterClientWithRunLoop");
	const void *getter = hiservices_code("MSHGetMachPortFromSource");
	int i;

	for (i = 0; code && getter && i < 80; i++) {
		int64_t jump = code[i] & 0x3FFFFFF, pages;
		uint32_t adrp, next, store;
		uintptr_t base;

		if (jump & 0x2000000)
			jump -= 0x4000000;
		if ((code[i] & 0xFC000000) != 0x94000000 ||
		    (const void *)(code + i + jump) != getter)
			continue;
		adrp = code[i + 1];
		next = code[i + 2];
		if ((adrp & 0x9F000000) != 0x90000000)
			return NULL;
		pages = ((adrp >> 29) & 3) | (((adrp >> 5) & 0x7FFFF) << 2);
		if (pages & 0x100000)
			pages -= 0x200000;
		base = (((uintptr_t)(code + i + 1)) & ~0xfffUL) +
		       ((uint64_t)pages << 12);
		if ((next & 0xFFC0001F) == 0xB9000000 &&
		    ((next >> 5) & 31) == (adrp & 31))
			return (const mach_port_t *)(base +
			                             ((next >> 10) & 0xFFF) *
			                                     4);
		if ((next & 0xFF800000) == 0x91000000 &&
		    ((next >> 5) & 31) == (adrp & 31)) {
			uintptr_t imm = (uintptr_t)((next >> 10) & 0xFFF)
			                << (((next >> 22) & 1) ? 12 : 0);

			store = code[i + 3];
			if ((store & 0xFFC0001F) == 0xB9000000 &&
			    ((store >> 5) & 31) == (next & 31))
				return (const mach_port_t *)(base + imm +
				                             ((store >> 10) &
				                              0xFFF) *
				                                     4);
		}
		return NULL;
	}
	return NULL;
}

uint64_t
mak4_app_menu_adjust_slot(uint64_t slot, uint64_t self_slide,
                          uint64_t target_slide)
{
	if (!slot)
		return 0;
	return slot - self_slide + target_slide;
}

uint32_t
mak4_app_menu_decode_dynamic_modifiers(uint32_t dynamic)
{
	uint32_t flags = 0;

	if (dynamic & 1u)
		flags |= 0x80000u;
	if (dynamic & 2u)
		flags |= 0x100000u;
	if (dynamic & 4u)
		flags |= 0x40000u;
	if (dynamic & 8u)
		flags |= 0x20000u;
	return flags;
}

static int
task_dyld_cache_info(mach_port_t task, uint64_t *slide_out,
                     uint8_t uuid_out[16])
{
	struct task_dyld_info info;
	mach_msg_type_number_t count = TASK_DYLD_INFO_COUNT;
	struct dyld_all_image_infos infos;
	mach_vm_size_t min_size;
	mach_vm_size_t want;
	mach_vm_size_t read = 0;

	min_size = (mach_vm_size_t)(offsetof(struct dyld_all_image_infos,
	                                     sharedCacheUUID) +
	                            sizeof(infos.sharedCacheUUID));
	if (task_info(task, TASK_DYLD_INFO, (task_info_t)&info, &count) !=
	    KERN_SUCCESS)
		return 0;
	if (info.all_image_info_format != TASK_DYLD_ALL_IMAGE_INFO_64 ||
	    !info.all_image_info_addr || info.all_image_info_size < min_size)
		return 0;
	memset(&infos, 0, sizeof(infos));
	want = info.all_image_info_size < sizeof(infos) ?
	               info.all_image_info_size :
	               sizeof(infos);
	if (mach_vm_read_overwrite(task, info.all_image_info_addr, want,
	                           (mach_vm_address_t)&infos,
	                           &read) != KERN_SUCCESS ||
	    read != want || infos.version < 13)
		return 0;
	*slide_out = (uint64_t)infos.sharedCacheSlide;
	memcpy(uuid_out, infos.sharedCacheUUID, sizeof(infos.sharedCacheUUID));
	return 1;
}

mach_port_t
mak4_app_menu_take_port(pid_t pid)
{
	static int self_checked;
	static int self_ok;
	static uint64_t self_slide;
	static uint8_t self_uuid[16];
	const mach_port_t *slot = mak4_app_menu_client_port_slot();
	mach_port_t task = MACH_PORT_NULL, send = MACH_PORT_NULL;
	mach_port_t name = MACH_PORT_NULL;
	uint64_t target_addr, target_slide = 0;
	uint8_t target_uuid[16];
	mach_vm_size_t read = 0;
	mach_port_type_t type = 0;
	mach_msg_type_name_t acquired = 0;

	if (!slot || pid <= 0 ||
	    task_for_pid(mach_task_self(), pid, &task) != KERN_SUCCESS)
		return MACH_PORT_NULL;
	if (!self_checked) {
		self_checked = 1;
		self_ok = task_dyld_cache_info(mach_task_self(), &self_slide,
		                               self_uuid);
	}
	target_addr = (uint64_t)(uintptr_t)slot;
	if (self_ok &&
	    task_dyld_cache_info(task, &target_slide, target_uuid) &&
	    memcmp(self_uuid, target_uuid, sizeof(self_uuid)) == 0)
		target_addr = mak4_app_menu_adjust_slot(
			target_addr, self_slide, target_slide);
	if (mach_vm_read_overwrite(task, (mach_vm_address_t)target_addr,
	                           sizeof(name), (mach_vm_address_t)&name,
	                           &read) == KERN_SUCCESS &&
	    read == sizeof(name) && MACH_PORT_VALID(name) &&
	    mach_port_type(task, name, &type) == KERN_SUCCESS &&
	    (type & MACH_PORT_TYPE_RECEIVE))
		mach_port_extract_right(task, name, MACH_MSG_TYPE_MAKE_SEND,
		                        &send, &acquired);
	mach_port_deallocate(mach_task_self(), task);
	return send;
}

CFArrayRef
mak4_app_menu_copy(mach_port_t port, mach_msg_timeout_t timeout)
{
	int (*unserialize)(const void *, uint64_t, CFTypeRef *);
	mach_port_t reply = MACH_PORT_NULL;
	union {
		mach_msg_header_t header;
		uint8_t bytes[256];
	} message = { 0 };
	kern_return_t result;
	CFArrayRef items = NULL;

	unserialize = (int (*)(const void *, uint64_t, CFTypeRef *))hiservices(
		"UnserializeCFType");
	if (!port || !unserialize ||
	    mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	                       &reply))
		return NULL;
	message.header.msgh_bits = MACH_MSGH_BITS(
		MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
	message.header.msgh_size = sizeof(mach_msg_header_t);
	message.header.msgh_remote_port = port;
	message.header.msgh_local_port = reply;
	message.header.msgh_id = MAK4_APP_MENU_COPY_MSG;
	result = mach_msg(&message.header,
	                  MACH_SEND_MSG | MACH_RCV_MSG | MACH_SEND_TIMEOUT |
	                          MACH_RCV_TIMEOUT,
	                  sizeof(mach_msg_header_t), sizeof(message), reply,
	                  timeout, MACH_PORT_NULL);
	mach_port_mod_refs(mach_task_self(), reply, MACH_PORT_RIGHT_RECEIVE,
	                   -1);
	if (result != KERN_SUCCESS)
		return NULL;
	if (message.header.msgh_id == MAK4_APP_MENU_COPY_MSG + 100 &&
	    (message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    message.header.msgh_size == 64) {
		mach_msg_body_t body;
		mach_msg_ool_descriptor_t data;
		uint32_t length;
		int32_t status;
		CFTypeRef decoded = NULL;

		memcpy(&body, message.bytes + sizeof(mach_msg_header_t),
		       sizeof(body));
		memcpy(&data, message.bytes + 28, sizeof(data));
		memcpy(&length, message.bytes + 0x38, sizeof(length));
		memcpy(&status, message.bytes + 0x3c, sizeof(status));
		if (body.msgh_descriptor_count == 1 &&
		    data.type == MACH_MSG_OOL_DESCRIPTOR && data.address &&
		    !status && length <= data.size &&
		    !unserialize(data.address, length, &decoded) && decoded) {
			if (CFGetTypeID(decoded) == CFArrayGetTypeID())
				items = (CFArrayRef)decoded;
			else
				CFRelease(decoded);
		}
	}
	mach_msg_destroy(&message.header);
	return items;
}

int
mak4_app_menu_perform_with_display(mach_port_t port, uint32_t command,
                                   uint64_t tag, uint32_t modifiers,
                                   int32_t display)
{
	struct mak4_app_menu_command msg = { 0 };

	if (!port)
		return 0;
	msg.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
	msg.header.msgh_size = sizeof(msg);
	msg.header.msgh_remote_port = port;
	msg.header.msgh_id = MAK4_APP_MENU_DO_COMMAND_MSG;
	msg.ndr = NDR_record;
	msg.command = command;
	msg.tag = tag;
	msg.modifiers = modifiers;
	msg.window = 0;
	msg.display = display;
	return mach_msg(&msg.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	                sizeof(msg), 0, MACH_PORT_NULL, 200,
	                MACH_PORT_NULL) == KERN_SUCCESS;
}

int
mak4_app_menu_perform(mach_port_t port, uint32_t command, uint64_t tag)
{
	return mak4_app_menu_perform_with_display(port, command, tag, 0, 0);
}

static struct {
	pid_t pid;
	mach_port_t port;
} *port_entries;
static size_t port_entry_count, port_entry_cap;

mach_port_t
mak4_app_menu_port_for_pid(pid_t pid)
{
	mach_port_t taken;
	size_t i;

	for (i = 0; i < port_entry_count; i++) {
		mach_port_type_t type = 0;

		if (port_entries[i].pid != pid)
			continue;
		if (mach_port_type(mach_task_self(), port_entries[i].port,
		                   &type) == KERN_SUCCESS &&
		    !(type & MACH_PORT_TYPE_DEAD_NAME))
			return port_entries[i].port;
		mach_port_deallocate(mach_task_self(), port_entries[i].port);
		port_entries[i] = port_entries[--port_entry_count];
		break;
	}
	if (!(taken = mak4_app_menu_take_port(pid)))
		return MACH_PORT_NULL;
	if (port_entry_count == port_entry_cap) {
		size_t next = port_entry_cap ? port_entry_cap * 2 : 16;
		void *grown =
			realloc(port_entries, next * sizeof(*port_entries));

		if (!grown) {
			mach_port_deallocate(mach_task_self(), taken);
			return MACH_PORT_NULL;
		}
		port_entries = grown;
		port_entry_cap = next;
	}
	port_entries[port_entry_count].pid = pid;
	port_entries[port_entry_count++].port = taken;
	return taken;
}

void
mak4_app_menu_invalidate_pid(pid_t pid)
{
	size_t i;

	for (i = 0; i < port_entry_count; i++) {
		if (port_entries[i].pid != pid)
			continue;
		mach_port_deallocate(mach_task_self(), port_entries[i].port);
		port_entries[i] = port_entries[--port_entry_count];
		return;
	}
}

size_t
mak4_app_menu_port_count(void)
{
	return port_entry_count;
}
