/*
 * Read-only Objective-C labels from a selected running image; no instances or
 * hooks.
 */
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int
append_text(char *buf, size_t cap, size_t *len, const char *text)
{
	size_t n = strlen(text);

	if (*len + n >= cap)
		return 0;
	memcpy(buf + *len, text, n);
	*len += n;
	buf[*len] = '\0';
	return 1;
}

const char *
mak4_runtime_labels_call(const char *filter, const char *imageName)
{
	static char replies[4][4096];
	static unsigned next_slot;
	char *response =
		replies[__atomic_fetch_add(&next_slot, 1, __ATOMIC_RELAXED) %
		        4];
	const struct mach_header_64 *header = NULL;
	intptr_t slide = 0;
	uint32_t i;
	int uuid = 0;
	const uint8_t *cursor;
	unsigned count = 0, exported = 0, ci, m;
	Class *classes;
	char matches[1400] = "";
	size_t len = 0, mlen = 0;
	int overflow = 0;

	if (!filter || !*filter || !imageName || !*imageName) {
		snprintf(response, 4096,
		         "ERROR: class and image filters required.\n");
		return response;
	}
	for (i = 0; i < _dyld_image_count(); ++i) {
		const char *path = _dyld_get_image_name(i);
		const char *name = strrchr(path, '/');

		if (strcmp(name ? name + 1 : path, imageName))
			continue;
		header = (const struct mach_header_64 *)_dyld_get_image_header(
			i);
		slide = _dyld_get_image_vmaddr_slide(i);
		break;
	}
	if (!header || header->magic != MH_MAGIC_64) {
		snprintf(response, 4096,
		         "ERROR: selected 64-bit image not loaded.\n");
		return response;
	}
	append_text(response, 4096, &len, "PASS: runtime method labels.\n");
	cursor = (const uint8_t *)(header + 1);
	for (i = 0; i < header->ncmds; ++i) {
		const struct load_command *command =
			(const struct load_command *)cursor;

		if (command->cmd == LC_UUID) {
			const struct uuid_command *uc =
				(const struct uuid_command *)command;
			size_t k;

			append_text(response, 4096, &len, "# ");
			append_text(response, 4096, &len, imageName);
			append_text(response, 4096, &len, " UUID ");
			for (k = 0; k < sizeof(uc->uuid); k++) {
				char hex[3];

				snprintf(hex, sizeof(hex), "%02x",
				         uc->uuid[k]);
				append_text(response, 4096, &len, hex);
			}
			append_text(response, 4096, &len, "\n");
			uuid = 1;
			break;
		}
		cursor += command->cmdsize;
	}
	if (!uuid) {
		snprintf(response, 4096,
		         "ERROR: loaded image UUID missing.\n");
		return response;
	}
	classes = objc_copyClassList(&count);
	for (ci = 0; ci < count; ++ci) {
		Class type = classes[ci];
		const char *cname = class_getName(type);
		int meta;

		if (!strstr(cname, filter))
			continue;
		if (mlen < 1200) {
			append_text(matches, sizeof(matches), &mlen, cname);
			append_text(matches, sizeof(matches), &mlen, " ");
		}
		for (meta = 0; meta <= 1; meta++) {
			unsigned methodsCount = 0;
			Method *methods = class_copyMethodList(
				meta ? object_getClass((id)type) : type,
				&methodsCount);

			for (m = 0; m < methodsCount; ++m) {
				void *code = ptrauth_strip(
					(void *)method_getImplementation(
						methods[m]),
					ptrauth_key_function_pointer);
				Dl_info info = { 0 };
				char address[32];

				if (!dladdr(code, &info) ||
				    info.dli_fbase != header)
					continue;
				snprintf(address, sizeof(address), "%llx",
				         (unsigned long long)((uintptr_t)code -
				                              slide));
				if (!append_text(response, 4096, &len,
				                 address) ||
				    !append_text(response, 4096, &len,
				                 meta ? "\t+[" : "\t-[") ||
				    !append_text(response, 4096, &len,
				                 cname) ||
				    !append_text(response, 4096, &len, "_") ||
				    !append_text(response, 4096, &len,
				                 sel_getName(method_getName(
							 methods[m]))) ||
				    !append_text(response, 4096, &len,
				                 "]\t") ||
				    !append_text(response, 4096, &len,
				                 method_getTypeEncoding(
							 methods[m])) ||
				    !append_text(response, 4096, &len, "\n"))
					overflow = 1;
				++exported;
			}
			free(methods);
		}
	}
	free(classes);
	if (!exported)
		snprintf(response, 4096,
		         "ERROR: no methods match both filters; "
		         "matched classes: %s\n",
		         matches);
	else if (overflow || len > 3800)
		snprintf(response, 4096,
		         "ERROR: method labels exceed reply capacity; "
		         "use a narrower class filter.\n");
	return response;
}
