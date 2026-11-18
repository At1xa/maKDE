#include <dlfcn.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int
main(int argc, char **argv)
{
	unsigned char (*get)(void);
	void (*set)(unsigned char);
	Dl_info info;
	const struct mach_header_64 *header;
	const struct load_command *lc;
	unsigned int i;
	static const unsigned char uuid[] = {
		0xd0, 0x41, 0x16, 0x16, 0xd5, 0x8f, 0x31, 0x32,
		0x9e, 0xe0, 0xd4, 0x23, 0x4e, 0x59, 0xc6, 0xbf
	};
	static const unsigned char current_uuid[] = {
		0xab, 0xa0, 0xf4, 0xbe, 0x28, 0xd3, 0x38, 0x1e,
		0x9e, 0x35, 0x20, 0xc4, 0xe8, 0x36, 0x9f, 0x8f
	};
	static const uint32_t getter[] = {0xd503237f, 0xd10083ff};
	static const uint32_t setter[] = {0xaa0003e1, 0x52800060};

	if (argc > 2 || (argc == 2 && strcmp(argv[1], "0") &&
	    strcmp(argv[1], "1"))) {
		fputs("usage: dock-autohide-probe [0|1]\n", stderr);
		return 2;
	}
	if (!dlopen("/System/Library/Frameworks/ApplicationServices.framework/"
	    "ApplicationServices", RTLD_LAZY | RTLD_GLOBAL))
		return 1;
	get = dlsym(RTLD_DEFAULT, "CoreDockGetAutoHideEnabled");
	set = dlsym(RTLD_DEFAULT, "CoreDockSetAutoHideEnabled");
	if (!get || !set || !dladdr((void *)get, &info))
		return 1;
	header = info.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 1;
	lc = (const struct load_command *)(header + 1);
	for (i = 0; i < header->ncmds; i++) {
		if (lc->cmd == LC_UUID && (!memcmp(
		    ((const struct uuid_command *)lc)->uuid, uuid,
		    sizeof(uuid)) || !memcmp(
		    ((const struct uuid_command *)lc)->uuid, current_uuid,
		    sizeof(current_uuid))))
			break;
		lc = (const struct load_command *)((const char *)lc +
		    lc->cmdsize);
	}
	if (i == header->ncmds || memcmp(ptrauth_strip(get,
	    ptrauth_key_function_pointer), getter, sizeof(getter)) ||
	    memcmp(ptrauth_strip(set, ptrauth_key_function_pointer),
	    setter, sizeof(setter)))
		return 1;
	if (argc == 2) {
		set(argv[1][0] == '1');
		if (get() != (argv[1][0] == '1'))
			return 1;
	}
	printf("%d\n", get());
	return 0;
}
