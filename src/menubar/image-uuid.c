#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../objc-hook.h"
#include "image-uuid.h"

static pthread_mutex_t appkit_lk = PTHREAD_MUTEX_INITIALIZER;
static uintptr_t appkit_start;
static unsigned long appkit_size;

int
mkd_image_uuid(const void *image, size_t size, const uint8_t expected[16])
{
	uint8_t uuid[16];

	return expected && mkd_macho_uuid_read(image, size, uuid) &&
	       !memcmp(uuid, expected, sizeof(uuid));
}

int
mkd_symbol_uuid(const void *symbol, const uint8_t expected[16])
{
	Dl_info info;
	const struct mach_header_64 *header;

	if (!symbol || !dladdr(symbol, &info) || !info.dli_fbase)
		return 0;
	header = info.dli_fbase;
	return mkd_image_uuid(header,
	                      sizeof(*header) + (size_t)header->sizeofcmds,
	                      expected);
}

int
mkd_symbol_in_image(const void *symbol, const char *path_prefix)
{
	Dl_info info;
	const struct mach_header_64 *header;
	size_t n;

	if (!symbol || !path_prefix || !(n = strlen(path_prefix)))
		return 0;
	symbol = ptrauth_strip((void *)symbol, ptrauth_key_function_pointer);
	if (!dladdr(symbol, &info) || !info.dli_fbase || !info.dli_fname)
		return 0;
	header = info.dli_fbase;
	return header->magic == MH_MAGIC_64 &&
	       !strncmp(info.dli_fname, path_prefix, n);
}

static int
image_text_bytes(const struct mach_header_64 *header, const uint8_t **start,
                 unsigned long *size)
{
	const uint8_t *sec;
	unsigned long sz = 0;

	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	sec = getsectiondata(header, "__TEXT", "__text", &sz);
	if (!sec || sz < sizeof(uint32_t))
		return 0;
	if (start)
		*start = sec;
	if (size)
		*size = sz;
	return 1;
}

int
mkd_image_text_for_symbol(const void *symbol, const char *path_prefix,
                          const uint32_t **words, size_t *count)
{
	Dl_info info;
	const uint8_t *sec = NULL;
	unsigned long sz = 0;
	size_t n = 0;

	if (!symbol || !words || !count)
		return 0;
	if (path_prefix && !(n = strlen(path_prefix)))
		return 0;
	symbol = ptrauth_strip((void *)symbol, ptrauth_key_function_pointer);
	if (!dladdr(symbol, &info) || !info.dli_fbase)
		return 0;
	if (path_prefix &&
	    (!info.dli_fname || strncmp(info.dli_fname, path_prefix, n)))
		return 0;
	if (!image_text_bytes(info.dli_fbase, &sec, &sz))
		return 0;
	*words = (const uint32_t *)sec;
	*count = sz / sizeof(uint32_t);
	return 1;
}

int
mkd_main_image_text(const char *exact_path, const uint32_t **words,
                    size_t *count)
{
	const struct mach_header_64 *header;
	const char *img;
	const uint8_t *sec = NULL;
	unsigned long sz = 0;

	if (!words || !count)
		return 0;
	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	if (exact_path) {
		img = _dyld_get_image_name(0);
		if (!img || strcmp(img, exact_path))
			return 0;
	}
	if (!image_text_bytes(header, &sec, &sz))
		return 0;
	*words = (const uint32_t *)sec;
	*count = sz / sizeof(uint32_t);
	return 1;
}

static void
cache_appkit_text(void)
{
	static const char appkit[] = "/System/Library/Frameworks/"
				     "AppKit.framework/Versions/C/AppKit";
	const struct mach_header_64 *header;
	const uint8_t *sec = NULL;
	unsigned long size = 0;
	Dl_info image;
	void *h, *sym;

	pthread_mutex_lock(&appkit_lk);
	if (__atomic_load_n(&appkit_start, __ATOMIC_RELAXED)) {
		pthread_mutex_unlock(&appkit_lk);
		return;
	}
	if ((h = dlopen(appkit, RTLD_LAZY | RTLD_NOLOAD))) {
		sym = dlsym(h, "NSApplicationMain");
		dlclose(h);
		if (sym)
			sym = ptrauth_strip(sym, ptrauth_key_function_pointer);
		if (sym && dladdr(sym, &image) && image.dli_fname &&
		    !strcmp(image.dli_fname, appkit)) {
			header = image.dli_fbase;
			if (image_text_bytes(header, &sec, &size)) {
				__atomic_store_n(&appkit_size, size,
				                 __ATOMIC_RELAXED);
				__atomic_store_n(&appkit_start, (uintptr_t)sec,
				                 __ATOMIC_RELEASE);
			}
		}
	}
	pthread_mutex_unlock(&appkit_lk);
}

int
mkd_appkit_implementation(IMP implementation)
{
	uintptr_t address, start;
	unsigned long size;

	start = __atomic_load_n(&appkit_start, __ATOMIC_ACQUIRE);
	if (!start) {
		cache_appkit_text();
		start = __atomic_load_n(&appkit_start, __ATOMIC_ACQUIRE);
	}
	if (!start)
		return 0;
	size = __atomic_load_n(&appkit_size, __ATOMIC_RELAXED);
	address = (uintptr_t)ptrauth_strip(implementation,
	                                   ptrauth_key_function_pointer);
	return address >= start && address - start < size;
}

Method
mkd_appkit_method(Class type, const char *name, const char *encoding,
                   int meta)
{
	Method entry;

	if (!type)
		return NULL;
	if (meta)
		type = object_getClass((id)type);
	entry = mkd_method(type, name, encoding, 1);
	if (!entry || !mkd_appkit_implementation(method_getImplementation(entry)))
		return NULL;
	return entry;
}
