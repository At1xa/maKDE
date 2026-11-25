#include <dlfcn.h>
#include <mach/mach_vm.h>
#include <ptrauth.h>
#include <stdlib.h>
#include <string.h>

#include "app-menu.h"

static void *
hiservices(const char *name)
{
	static void *image;
	if (!image)
		image = dlopen("/System/Library/Frameworks/ApplicationServices.framework/Frameworks/HIServices.framework/HIServices",
		    RTLD_NOW | RTLD_NOLOAD);
	return image ? dlsym(image, name) : NULL;
}

static const void *hiservices_code(const char *name) { return ptrauth_strip(hiservices(name), ptrauth_key_function_pointer); }

const mach_port_t *
mak4_app_menu_client_port_slot(void)
{
	const uint32_t *code = (const uint32_t *)hiservices_code("CoreDockRegisterClientWithRunLoop");
	const void *getter = hiservices_code("MSHGetMachPortFromSource");

	for (int i = 0; code && getter && i < 80; i++) {
		int64_t jump = code[i] & 0x3FFFFFF;
		uint32_t adrp, next, store;
		int64_t pages;
		uintptr_t base;

		if (jump & 0x2000000) jump -= 0x4000000;
		if ((code[i] & 0xFC000000) != 0x94000000 || (const void *)(code + i + jump) != getter)
			continue;
		adrp = code[i + 1];
		next = code[i + 2];
		if ((adrp & 0x9F000000) != 0x90000000)
			return NULL;
		pages = ((adrp >> 29) & 3) | (((adrp >> 5) & 0x7FFFF) << 2);
		if (pages & 0x100000) pages -= 0x200000;
		base = (((uintptr_t)(code + i + 1)) & ~0xfffUL) + ((uint64_t)pages << 12);
		if ((next & 0xFFC0001F) == 0xB9000000 && ((next >> 5) & 31) == (adrp & 31))
			return (const mach_port_t *)(base + ((next >> 10) & 0xFFF) * 4);
		if ((next & 0xFF800000) == 0x91000000 && ((next >> 5) & 31) == (adrp & 31)) {
			uintptr_t imm = (uintptr_t)((next >> 10) & 0xFFF) << (((next >> 22) & 1) ? 12 : 0);
			store = code[i + 3];
			if ((store & 0xFFC0001F) == 0xB9000000 && ((store >> 5) & 31) == (next & 31))
				return (const mach_port_t *)(base + imm + ((store >> 10) & 0xFFF) * 4);
		}
		return NULL;
	}
	return NULL;
}

mach_port_t
mak4_app_menu_take_port(pid_t pid)
{
	const mach_port_t *slot = mak4_app_menu_client_port_slot();
	mach_port_t task = MACH_PORT_NULL, send = MACH_PORT_NULL, name = MACH_PORT_NULL;
	mach_vm_size_t read = 0;
	mach_port_type_t type = 0;
	mach_msg_type_name_t acquired = 0;

	if (!slot || task_for_pid(mach_task_self(), pid, &task) != KERN_SUCCESS) return MACH_PORT_NULL;
	if (mach_vm_read_overwrite(task, (mach_vm_address_t)slot, sizeof(name), (mach_vm_address_t)&name, &read) == KERN_SUCCESS &&
	    read == sizeof(name) && MACH_PORT_VALID(name) &&
	    mach_port_type(task, name, &type) == KERN_SUCCESS && (type & MACH_PORT_TYPE_RECEIVE))
		mach_port_extract_right(task, name, MACH_MSG_TYPE_MAKE_SEND, &send, &acquired);
	mach_port_deallocate(mach_task_self(), task);
	return send;
}

CFArrayRef
mak4_app_menu_copy(mach_port_t port, mach_msg_timeout_t timeout)
{
	int (*unserialize)(const void *, uint64_t, CFTypeRef *) = (int (*)(const void *, uint64_t, CFTypeRef *))hiservices("UnserializeCFType");
	mach_port_t reply = MACH_PORT_NULL;
	union { mach_msg_header_t header; uint8_t bytes[256]; } message = { 0 };
	kern_return_t result;
	CFArrayRef items = NULL;

	if (!port || !unserialize || mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &reply)) return NULL;
	message.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
	message.header.msgh_size = sizeof(mach_msg_header_t);
	message.header.msgh_remote_port = port;
	message.header.msgh_local_port = reply;
	message.header.msgh_id = MAK4_APP_MENU_COPY_MSG;
	result = mach_msg(&message.header, MACH_SEND_MSG | MACH_RCV_MSG | MACH_SEND_TIMEOUT | MACH_RCV_TIMEOUT,
	    sizeof(mach_msg_header_t), sizeof(message), reply, timeout, MACH_PORT_NULL);
	mach_port_mod_refs(mach_task_self(), reply, MACH_PORT_RIGHT_RECEIVE, -1);
	if (result != KERN_SUCCESS) return NULL;
	if (message.header.msgh_id == MAK4_APP_MENU_COPY_MSG + 100 &&
	    (message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) && message.header.msgh_size == 64) {
		mach_msg_body_t body;
		mach_msg_ool_descriptor_t data;
		uint32_t length;
		int32_t status;
		CFTypeRef decoded = NULL;
		memcpy(&body, message.bytes + sizeof(mach_msg_header_t), sizeof(body));
		memcpy(&data, message.bytes + 28, sizeof(data));
		memcpy(&length, message.bytes + 0x38, sizeof(length));
		memcpy(&status, message.bytes + 0x3c, sizeof(status));
		if (body.msgh_descriptor_count == 1 && data.type == MACH_MSG_OOL_DESCRIPTOR &&
		    data.address && !status && length <= data.size &&
		    !unserialize(data.address, length, &decoded) && decoded) {
			if (CFGetTypeID(decoded) == CFArrayGetTypeID()) items = (CFArrayRef)decoded;
			else CFRelease(decoded);
		}
	}
	mach_msg_destroy(&message.header);
	return items;
}

int
mak4_app_menu_perform(mach_port_t port, uint32_t command, uint64_t tag)
{
	struct mak4_app_menu_command msg = { 0 };
	if (!port) return 0;
	msg.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
	msg.header.msgh_size = sizeof(msg);
	msg.header.msgh_remote_port = port;
	msg.header.msgh_id = MAK4_APP_MENU_DO_COMMAND_MSG;
	msg.ndr = NDR_record; msg.command = command; msg.tag = tag;
	return mach_msg(&msg.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(msg), 0, MACH_PORT_NULL, 200, MACH_PORT_NULL) == KERN_SUCCESS;
}

static struct { pid_t pid; mach_port_t port; } *port_entries;
static size_t port_entry_count, port_entry_cap;

mach_port_t
mak4_app_menu_port_for_pid(pid_t pid)
{
	mach_port_t taken;
	for (size_t i = 0; i < port_entry_count; i++) {
		mach_port_type_t type = 0;
		if (port_entries[i].pid != pid) continue;
		if (mach_port_type(mach_task_self(), port_entries[i].port, &type) == KERN_SUCCESS && !(type & MACH_PORT_TYPE_DEAD_NAME))
			return port_entries[i].port;
		mach_port_deallocate(mach_task_self(), port_entries[i].port);
		port_entries[i] = port_entries[--port_entry_count];
		break;
	}
	if (!(taken = mak4_app_menu_take_port(pid))) return MACH_PORT_NULL;
	if (port_entry_count == port_entry_cap) {
		size_t next = port_entry_cap ? port_entry_cap * 2 : 16;
		void *grown = realloc(port_entries, next * sizeof(*port_entries));
		if (!grown) return mach_port_deallocate(mach_task_self(), taken), MACH_PORT_NULL;
		port_entries = grown; port_entry_cap = next;
	}
	port_entries[port_entry_count].pid = pid;
	port_entries[port_entry_count++].port = taken;
	return taken;
}

size_t mak4_app_menu_port_count(void) { return port_entry_count; }
