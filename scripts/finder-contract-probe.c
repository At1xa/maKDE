#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/objc.h"

static int
method(const char *type, const char *selector, const char *directory)
{
	Method m;
	void *code;
	Dl_info info;
	const struct mach_header_64 *header;
	const struct load_command *command;
	uint32_t i;
	intptr_t slide = 0;
	char path[1024];
	FILE *file;

	m = class_getInstanceMethod(objc_getClass(type),
				    sel_registerName(selector));
	if (!m) {
		printf("MISSING %s %s\n", type, selector);
		return 0;
	}
	code = ptrauth_strip((void *)method_getImplementation(m),
			     ptrauth_key_function_pointer);
	if (!dladdr(code, &info))
		return 0;
	for (i = 0; i < _dyld_image_count(); i++)
		if (_dyld_get_image_header(i) == info.dli_fbase)
			slide = _dyld_get_image_vmaddr_slide(i);
	printf("%s %s %s address=0x%lx image=%s uuid=", type, selector,
	       method_getTypeEncoding(m),
	       (unsigned long)((uintptr_t)code - slide), info.dli_fname);
	header = info.dli_fbase;
	command = (const struct load_command *)(header + 1);
	for (i = 0; i < header->ncmds; i++) {
		if (command->cmd == LC_UUID) {
			const struct uuid_command *uuid =
			    (const void *)command;
			unsigned n;
			for (n = 0; n < 16; n++)
				printf("%02x", uuid->uuid[n]);
		}
		command =
		    (const void *)((const char *)command + command->cmdsize);
	}
	putchar('\n');
	snprintf(path, sizeof(path), "%s/%s-%s.bin", directory, type,
		 selector);
	file = fopen(path, "wbx");
	if (!file)
		return 0;
	i = fwrite(code, 1, 4096, file) == 4096;
	fclose(file);
	return i;
}

int
main(int argc, char **argv)
{
	void *pool;
	id base, icon, descriptor, image, images, bag;
	char path[] = "/private/tmp/mak4-folder-contract-XXXXXX";
	int ok;

	if (argc != 2)
		return 2;
	if (!dlopen("/System/Library/PrivateFrameworks/IconServices.framework/"
		    "IconServices",
		    RTLD_NOW))
		return 1;
	pool = objc_autoreleasePoolPush();
	ok = method("ISIconFactory", "initWithURL:", argv[1]);
	ok &= method("ISIconFactory", "initWithURL:options:", argv[1]);
	ok &=
	    method("ISIconFactory", "initWithURL:iconConfiguration:", argv[1]);
	ok &= method("ISImageBagIcon", "imageForDescriptor:", argv[1]);
	ok &= method("ISImageBagIcon", "imageForImageDescriptor:", argv[1]);
	ok &= method("ISImageDescriptor", "initWithSize:scale:", argv[1]);
	ok &= method("IFCacheImage",
		     "initWithData:uuid:validationToken:", argv[1]);
	ok &= method("IFImage", "bitmapData", argv[1]);
	ok &= method("ISTypeIcon", "type", argv[1]);
	ok &= method("ISTypeIcon", "initWithType:", argv[1]);
	ok &= method("IFImage", "initWithData:uuid:validationToken:", argv[1]);
	ok &=
	    method("IFImage",
		   "initWithCGImage:scale:minimumSize:placeholder:", argv[1]);
	if (!mkdtemp(path))
		return 1;
	base = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:", id,
		    MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(path)));
	descriptor = MSG2(id, MSG(id, CLS("ISImageDescriptor"), "alloc"),
			  "initWithSize:scale:", CGSize, CGSizeMake(128, 128),
			  double, 2);
	image = MSG1(id, base, "generateImageWithDescriptor:", id, descriptor);
	{
		id data = MSG(id, image, "bitmapData");
		char output[1024];
		FILE *f;
		snprintf(output, sizeof(output), "%s/native.isdata", argv[1]);
		f = fopen(output, "wbx");
		if (!f)
			return 1;
		fwrite(MSG(const void *, data, "bytes"), 1,
		       MSG(size_t, data, "length"), f);
		fclose(f);
	}
	printf("folder=%s image=%s pixels=%zux%zu placeholder=%d\n",
	       object_getClassName(base), object_getClassName(image),
	       CGImageGetWidth(MSG(CGImageRef, image, "CGImage")),
	       CGImageGetHeight(MSG(CGImageRef, image, "CGImage")),
	       MSG(BOOL, image, "placeholder"));
	images = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, image);
	bag = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithImages:", id,
		   images);
	icon = MSG1(id, bag, "imageForDescriptor:", id, descriptor);
	ok &= icon && !MSG(BOOL, icon, "placeholder") &&
	      !strcmp(object_getClassName(base), "ISGenericFolderIcon") &&
	      !strcmp(object_getClassName(bag), "ISImageBagIcon");
	printf("bag=%s image=%s PASS=%d\n", object_getClassName(bag),
	       object_getClassName(icon), ok);
	MSG(void, bag, "release");
	MSG(void, descriptor, "release");
	MSG(void, base, "release");
	rmdir(path);
	objc_autoreleasePoolPop(pool);
	return !ok;
}
