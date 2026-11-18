#include <dlfcn.h>
#include <mach/mach.h>
#include <mach-o/loader.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <servers/bootstrap.h>
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif

static uint32_t boolean_set_requests, float_requests;

/* Exact HIServices builds used by the isolated native-client fixtures. */
static unsigned
build(void)
{
	static const unsigned char uuids[][16] = {
		{0xd0,0x41,0x16,0x16,0xd5,0x8f,0x31,0x32,
		 0x9e,0xe0,0xd4,0x23,0x4e,0x59,0xc6,0xbf},
		{0xab,0xa0,0xf4,0xbe,0x28,0xd3,0x38,0x1e,
		 0x9e,0x35,0x20,0xc4,0xe8,0x36,0x9f,0x8f}
	};
	void *symbol = dlsym(RTLD_DEFAULT, "CoreDockSetProcessLabel");
	Dl_info image;
	const struct mach_header_64 *header;
	const struct load_command *command;
	const char *end;
	unsigned i, j;

	if (!symbol || !dladdr(symbol, &image))
		return 0;
	header = image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	command = (const struct load_command *)(header + 1);
	end = (const char *)(header + 1) + header->sizeofcmds;
	for (i = 0; i < header->ncmds; i++) {
		if ((const char *)command + sizeof(*command) > end ||
		    command->cmdsize < sizeof(*command) ||
		    (const char *)command + command->cmdsize > end)
			return 0;
		if (command->cmd == LC_UUID &&
		    command->cmdsize >= sizeof(struct uuid_command)) {
			for (j = 0; j < sizeof(uuids) / sizeof(*uuids); j++)
				if (!memcmp(((const struct uuid_command *)
				    command)->uuid,
				    uuids[j], 16))
					return j + 1;
			return 0;
		}
		command = (const struct load_command *)
		    ((const char *)command + command->cmdsize);
	}
	return 0;
}

static mach_msg_return_t
redirected(mach_msg_header_t *message, mach_msg_option_t options,
    mach_msg_size_t send_size, mach_msg_size_t receive_size,
    mach_port_name_t receive_name, mach_msg_timeout_t timeout,
    mach_port_name_t notify)
{
	const char *target = getenv("MAK4_DOCK_TEST_SERVICE");
	mach_msg_id_t id = message ? message->msgh_id : 0;
	mach_port_t port, original;
	mach_msg_return_t result;
	int recovered;

	recovered = message &&
	    ((send_size == 116 && id == 0x17925) ||
	    (send_size == 36 && (id == 0x17908 || id == 0x1790a)) ||
	    (send_size == 40 && id == 0x17909) ||
	    (send_size == 44 && id == 0x1790b) ||
	    (send_size == 24 && (id == 0x1790e || id == 0x17915)));
	if (!target || strcmp(getprogname(), "dock-client-probe") ||
	    !(options & MACH_SEND_MSG) || !recovered)
		return mach_msg(message, options, send_size, receive_size,
		    receive_name, timeout, notify);
	if ((strncmp(target, "org.mak4.dock-contract.", 23) &&
	    strncmp(target, "org.mak4.dockd.", 15)) || !build())
		return MACH_SEND_INVALID_DEST;
	if (bootstrap_look_up(bootstrap_port, target, &port) != KERN_SUCCESS)
		return MACH_SEND_INVALID_DEST;
	original = message->msgh_remote_port;
	message->msgh_remote_port = port;
	result = mach_msg(message, options, send_size, receive_size,
	    receive_name, timeout, notify);
	if (send_size == 40 && result == MACH_MSG_SUCCESS)
		boolean_set_requests++;
	if ((id == 0x1790a || id == 0x1790b) && result == MACH_MSG_SUCCESS)
		float_requests++;
	/* A synchronous call has replaced the request with its reply. */
	if (!(options & MACH_RCV_MSG))
		message->msgh_remote_port = original;
	mach_port_deallocate(mach_task_self(), port);
	return result;
}

__attribute__((used,section("__DATA,__interpose")))
static const struct { const void *replacement, *original; } interpose = {
	(const void *)&redirected, (const void *)&mach_msg
};

uint32_t
mak4_dock_boolean_set_count(void)
{
	return boolean_set_requests;
}

uint32_t
mak4_dock_float_count(void)
{
	return float_requests;
}

kern_return_t
mak4_dock_register_probe(mach_port_t callback, uint64_t serial)
{
	static const uint32_t prologue[] = {
		0xd503237f, 0xd10183ff, 0xa9044ff4, 0xa9057bfd
	};
	const char *target = getenv("MAK4_DOCK_TEST_SERVICE");
	Dl_info info;
	unsigned version = build();
	void *entry;
	mach_port_t port;
	kern_return_t result;
	kern_return_t (*send)(mach_port_t, mach_msg_timeout_t, uint64_t,
	    mach_port_t);

	if (strcmp(getprogname(), "dock-client-probe") || !target ||
	    strncmp(target, "org.mak4.dockd.", 15) || !version)
		return KERN_NOT_SUPPORTED;
	if (!dladdr(dlsym(RTLD_DEFAULT, "CoreDockSetProcessLabel"), &info))
		return KERN_NOT_SUPPORTED;
	/* REA: _registerWithDock calls the same four-argument producer. */
	entry = (char *)info.dli_fbase + (version == 1 ? 0x8d8c : 0x2a00);
	if (memcmp(entry, prologue, sizeof(prologue)))
		return KERN_NOT_SUPPORTED;
#if __has_feature(ptrauth_calls)
	entry = ptrauth_sign_unauthenticated(entry,
	    ptrauth_key_function_pointer, 0);
#endif
	send = (kern_return_t (*)(mach_port_t, mach_msg_timeout_t, uint64_t,
	    mach_port_t))entry;
	result = bootstrap_look_up(bootstrap_port, target, &port);
	if (result != KERN_SUCCESS)
		return result;
	result = send(port, 2000, serial, callback);
	mach_port_deallocate(mach_task_self(), port);
	return result;
}
