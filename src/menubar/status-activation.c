#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "status-activation.h"

/* ControlCenter StatusItemView action: 100350be4 -> 10036a970.
 * The UUID and entry signature are documented in mak4-tray(7). */
int
mak4_status_activation_admit(struct mak4_status_activation *b)
{
	const unsigned char uuid[] = {0x22, 0x2b, 0xb8, 0x87, 0x2e, 0x44,
	    0x3d, 0x95, 0xbe, 0xd5, 0x81, 0xf8, 0xc8, 0x0d, 0x88, 0x05};
	const uint32_t signature[] = {0xd503237f, 0xd10143ff, 0xa90257f6,
	    0xa9034ff4};
	const struct mach_header_64 *header;
	const struct load_command *command;
	uintptr_t image = 0;
	uint32_t i, j;
	Ivar module;

	if (b->base)
		return 1;
	for (i = 0; i < _dyld_image_count(); i++) {
		header = (const void *)_dyld_get_image_header(i);
		if (header->magic != MH_MAGIC_64)
			continue;
		command = (const void *)(header + 1);
		for (j = 0; j < header->ncmds; j++) {
			if (command->cmd == LC_UUID &&
			    command->cmdsize >= sizeof(struct uuid_command) &&
			    !memcmp(((const struct uuid_command *)command)->
			    uuid,
			    uuid, sizeof(uuid)))
				image = (uintptr_t)header;
			command = (const void *)((const char *)command +
			    command->cmdsize);
		}
	}
	if (!image || memcmp((void *)(image + 0x36a970), signature,
	    sizeof(signature)))
		return 0;
	b->item_class = objc_getClass("ControlCenterApp.StatusItem");
	if (!b->item_class)
		b->item_class =
		    objc_getClass("_TtC16ControlCenterApp10StatusItem");
	module = b->item_class ? class_getInstanceVariable(b->item_class,
	    "module") : NULL;
	if (!module)
		return 0;
	b->module_offset = ivar_getOffset(module);
	if (b->module_offset < 0 || (size_t)b->module_offset + sizeof(void *) >
	    class_getInstanceSize(b->item_class))
		return 0;
	b->weak_init = dlsym(RTLD_DEFAULT, "swift_weakInit");
	b->weak_destroy = dlsym(RTLD_DEFAULT, "swift_weakDestroy");
	if (!b->weak_init || !b->weak_destroy)
		return 0;
	b->activate = ptrauth_sign_unauthenticated((void *)(image + 0x36a970),
	    ptrauth_key_function_pointer, 0);
	b->base = image;
	return 1;
}

static int
state(struct mak4_status_activation *b, id item, void **module,
    void **coordinator)
{
	Class type;

	if (!mak4_status_activation_admit(b))
		return 0;
	for (type = object_getClass(item); type;
	    type = class_getSuperclass(type))
		if (type == b->item_class)
			break;
	if (!type)
		return 0;
	memcpy(module, (const char *)item + b->module_offset, sizeof(*module));
	memcpy(coordinator, (void *)(b->base + 0x6dcae8),
	    sizeof(*coordinator));
	return *module && *coordinator;
}

int
mak4_status_activation_ready(struct mak4_status_activation *b, id item)
{
	void *module, *coordinator;

	return state(b, item, &module, &coordinator);
}

int
mak4_status_activation_press(struct mak4_status_activation *b, id item)
{
	uintptr_t box[4] __attribute__((aligned(16))) = {0};
	void *module, *coordinator, *strong;
	void *(*load)(void *);
	void (*release)(void *);

	if (!state(b, item, &module, &coordinator))
		return 0;
	load = dlsym(RTLD_DEFAULT, "swift_weakLoadStrong");
	release = dlsym(RTLD_DEFAULT, "swift_release");
	if (!load || !release)
		return 0;
	/* Native closure box has Swift weak storage at +16. */
	b->weak_init(box + 2, coordinator);
	strong = load(box + 2);
	if (strong != coordinator) {
		if (strong)
			release(strong);
		b->weak_destroy(box + 2);
		return 0;
	}
	release(strong);
	b->activate(box, module);
	b->weak_destroy(box + 2);
	return 1;
}
