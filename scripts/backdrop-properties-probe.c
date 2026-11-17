#include <CoreFoundation/CoreFoundation.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"

int
main(void)
{
	const char *names[] = {"CABackdropLayer", "NSWindow",
	    "NSVisualEffectViewCoreUIImpl"};
	Class cls;
	Method *methods;
	const char *name;
	unsigned i, j, count;
	id layer;
	FILE *file;
	IMP imp;
	Dl_info image;
	const struct mach_header_64 *header;
	const struct load_command *command;
	const struct uuid_command *uuid;
	void *pool = objc_autoreleasePoolPush();

	for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
		cls = objc_getClass(names[i]);
		methods = class_copyMethodList(cls, &count);
		for (j = 0; j < count; j++) {
			name = sel_getName(method_getName(methods[j]));
			if (!i || strstr(name, "aptur") ||
			    strstr(name, "ackdrop") ||
			    strstr(name, "cclu") || strstr(name, "lways"))
				printf("%s %s %s\n", names[i], name,
				    method_getTypeEncoding(methods[j]));
		}
		free(methods);
	}
	layer = MSG(id, CLS("CABackdropLayer"), "layer");
	printf("default disablesOccludedBackdropBlurs=%d\n",
	    MSG(BOOL, layer, "disablesOccludedBackdropBlurs"));
	imp = class_getMethodImplementation(objc_getClass("CABackdropLayer"),
	    sel_registerName("setWindowServerAware:"));
	imp = ptrauth_strip(imp, ptrauth_key_asia);
	file = fopen("build/probe/backdrop-aware-setter.bin", "wb");
	if (!file || fwrite((void *)imp, 1, 128, file) != 128)
		return 1;
	fclose(file);
	printf("setter=%p\n", imp);
	if (dladdr((void *)imp, &image)) {
		header = image.dli_fbase;
		command = (const void *)(header + 1);
		for (i = 0; i < header->ncmds; i++) {
			if (command->cmd == LC_UUID) {
				uuid = (const void *)command;
				printf("image=%s uuid=", image.dli_fname);
				for (j = 0; j < 16; j++)
					printf("%02x", uuid->uuid[j]);
				puts("");
			}
			command = (const void *)((const char *)command +
			    command->cmdsize);
		}
	}
	objc_autoreleasePoolPop(pool);
	return 0;
}
