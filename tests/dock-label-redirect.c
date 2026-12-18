#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <servers/bootstrap.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/image-uuid.h"

static uint32_t boolean_set_requests, float_requests;

static unsigned
build(void)
{
	static const unsigned char uuids[][16] = {
		{ 0xd0, 0x41, 0x16, 0x16, 0xd5, 0x8f, 0x31, 0x32, 0x9e, 0xe0,
		  0xd4, 0x23, 0x4e, 0x59, 0xc6, 0xbf },
		{ 0xab, 0xa0, 0xf4, 0xbe, 0x28, 0xd3, 0x38, 0x1e, 0x9e, 0x35,
		  0x20, 0xc4, 0xe8, 0x36, 0x9f, 0x8f }
	};
	void *symbol = dlsym(RTLD_DEFAULT, "CoreDockSetProcessLabel");
	const struct mach_header_64 *hdr;
	Dl_info image;
	unsigned char got[16];
	unsigned j;

	if (!symbol || !dladdr(symbol, &image) || !image.dli_fbase)
		return 0;
	hdr = (const struct mach_header_64 *)image.dli_fbase;
	if (hdr->magic != MH_MAGIC_64 ||
	    !mkd_macho_uuid_read(hdr, sizeof(*hdr) + (size_t)hdr->sizeofcmds,
	                         got))
		return 0;
	for (j = 0; j < 2; j++)
		if (!memcmp(got, uuids[j], 16))
			return j + 1;
	return 0;
}

static mach_msg_return_t
redirected(mach_msg_header_t *msg, mach_msg_option_t opts,
           mach_msg_size_t send_sz, mach_msg_size_t rcv_sz,
           mach_port_name_t rcv_name, mach_msg_timeout_t timeout,
           mach_port_name_t notify)
{
	const char *target = getenv("MKD_DOCK_TEST_SERVICE");
	mach_msg_id_t id = msg ? msg->msgh_id : 0;
	mach_port_t port, original;
	mach_msg_return_t res;
	int recovered =
		msg && ((send_sz == 116 && id == 0x17925) ||
		        (send_sz == 36 && (id == 0x17908 || id == 0x1790a)) ||
		        (send_sz == 40 && id == 0x17909) ||
		        (send_sz == 44 && id == 0x1790b) ||
		        (send_sz == 24 && (id == 0x1790e || id == 0x17915)));

	if (!target || strcmp(getprogname(), "dock-daemon-contract") ||
	    !(opts & MACH_SEND_MSG) || !recovered)
		return mach_msg(msg, opts, send_sz, rcv_sz, rcv_name, timeout,
		                notify);
	if ((strncmp(target, "org.makde.dock-contract.", 23) &&
	     strncmp(target, "org.makde.dockd.", 15)) ||
	    !build() ||
	    bootstrap_look_up(bootstrap_port, target, &port) != KERN_SUCCESS)
		return MACH_SEND_INVALID_DEST;
	original = msg->msgh_remote_port;
	msg->msgh_remote_port = port;
	res = mach_msg(msg, opts, send_sz, rcv_sz, rcv_name, timeout, notify);
	if (send_sz == 40 && res == MACH_MSG_SUCCESS)
		boolean_set_requests++;
	if ((id == 0x1790a || id == 0x1790b) && res == MACH_MSG_SUCCESS)
		float_requests++;
	if (!(opts & MACH_RCV_MSG))
		msg->msgh_remote_port = original;
	mach_port_deallocate(mach_task_self(), port);
	return res;
}

__attribute__((used, section("__DATA,__interpose"))) static const struct {
	const void *replacement, *original;
} interpose = { (const void *)&redirected, (const void *)&mach_msg };

uint32_t
mkd_dock_boolean_set_count(void)
{
	return boolean_set_requests;
}

uint32_t
mkd_dock_float_count(void)
{
	return float_requests;
}

kern_return_t
mkd_dock_register_probe(mach_port_t callback, uint64_t serial)
{
	static const uint32_t prologue[] = { 0xd503237f, 0xd10183ff,
	                                     0xa9044ff4, 0xa9057bfd };
	const char *target = getenv("MKD_DOCK_TEST_SERVICE");
	Dl_info info;
	unsigned version = build();
	void *entry;
	mach_port_t port;
	kern_return_t res;

	if (strcmp(getprogname(), "dock-daemon-contract") || !target ||
	    strncmp(target, "org.makde.dockd.", 15) || !version ||
	    !dladdr(dlsym(RTLD_DEFAULT, "CoreDockSetProcessLabel"), &info))
		return KERN_NOT_SUPPORTED;
	entry = (char *)info.dli_fbase + (version == 1 ? 0x8d8c : 0x2a00);
	if (memcmp(entry, prologue, sizeof(prologue)))
		return KERN_NOT_SUPPORTED;
	entry = ptrauth_sign_unauthenticated(entry,
	                                     ptrauth_key_function_pointer, 0);
	res = bootstrap_look_up(bootstrap_port, target, &port);
	if (res != KERN_SUCCESS)
		return res;
	res = ((kern_return_t (*)(mach_port_t, mach_msg_timeout_t, uint64_t,
	                          mach_port_t))entry)(port, 2000, serial,
	                                              callback);
	mach_port_deallocate(mach_task_self(), port);
	return res;
}
