/* Read-only Objective-C labels from a selected running image; no instances or
 * hooks. */
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "probe-helpers.h"

static int
appendf(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf + *len, cap - *len, fmt, ap);
	va_end(ap);
	if (n < 0 || *len + (size_t)n >= cap)
		return 0;
	*len += (size_t)n;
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
	unsigned char uuid[16];
	unsigned count = 0, exported = 0, ci, m;
	uint32_t i, nimg;
	Class *classes;
	char matches[1400] = "";
	size_t len = 0, mlen = 0, k;
	int overflow = 0, meta;

	if (!filter || !*filter || !imageName || !*imageName) {
		snprintf(response, 4096,
		         "ERROR: class and image filters required.\n");
		return response;
	}
	nimg = _dyld_image_count();
	for (i = 0; i < nimg; i++) {
		const char *path = _dyld_get_image_name(i);
		const char *name = strrchr(path, '/');

		if (!strcmp(name ? name + 1 : path, imageName)) {
			header = (const struct mach_header_64 *)
				_dyld_get_image_header(i);
			slide = _dyld_get_image_vmaddr_slide(i);
			break;
		}
	}
	if (!header || header->magic != MH_MAGIC_64) {
		snprintf(response, 4096,
		         "ERROR: selected 64-bit image not loaded.\n");
		return response;
	}
	if (!probe_image_uuid(header, uuid)) {
		snprintf(response, 4096,
		         "ERROR: loaded image UUID missing.\n");
		return response;
	}
	appendf(response, 4096, &len,
	        "PASS: runtime method labels.\n# %s UUID ", imageName);
	for (k = 0; k < 16; k++)
		appendf(response, 4096, &len, "%02x", uuid[k]);
	appendf(response, 4096, &len, "\n");
	classes = objc_copyClassList(&count);
	for (ci = 0; ci < count; ci++) {
		Class type = classes[ci];
		const char *cname = class_getName(type);

		if (!strstr(cname, filter))
			continue;
		if (mlen < 1200)
			appendf(matches, sizeof(matches), &mlen, "%s ", cname);
		for (meta = 0; meta <= 1; meta++) {
			unsigned mc = 0;
			Method *methods = class_copyMethodList(
				meta ? object_getClass((id)type) : type, &mc);

			for (m = 0; m < mc; m++) {
				void *code = ptrauth_strip(
					(void *)method_getImplementation(
						methods[m]),
					ptrauth_key_function_pointer);
				Dl_info info = { 0 };

				if (!dladdr(code, &info) ||
				    info.dli_fbase != header)
					continue;
				if (!appendf(
					    response, 4096, &len,
					    "%llx\t%s%s_%s]\t%s\n",
					    (unsigned long long)((uintptr_t)
					                                 code -
					                         slide),
					    meta ? "+[" : "-[", cname,
					    sel_getName(method_getName(
						    methods[m])),
					    method_getTypeEncoding(
						    methods[m])))
					overflow = 1;
				exported++;
			}
			free(methods);
		}
	}
	free(classes);
	if (!exported)
		snprintf(response, 4096,
		         "ERROR: no methods match both filters; matched "
		         "classes: %s\n",
		         matches);
	else if (overflow || len > 3800)
		snprintf(response, 4096,
		         "ERROR: method labels exceed reply capacity; use a "
		         "narrower class filter.\n");
	return response;
}
