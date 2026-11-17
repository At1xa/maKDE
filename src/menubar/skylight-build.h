/* Requires dlfcn.h, mach-o/loader.h and string.h. */
static inline int
mkd_skylight_build(const void *symbol)
{
	const char path[] =
		"/System/Library/PrivateFrameworks/SkyLight.framework";
	const struct mach_header_64 *header;
	const char *name;
	Dl_info image;

	if (!symbol || !dladdr(symbol, &image) || !image.dli_fname)
		return 0;
	header = (const struct mach_header_64 *)image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	if (strncmp(image.dli_fname, path, sizeof(path) - 1))
		return 0;
	name = image.dli_fname + sizeof(path) - 1;
	return !strcmp(name, "/SkyLight") ||
	       !strcmp(name, "/Versions/A/SkyLight");
}

static inline void *
mkd_skylight_sym(const char *name)
{
	void *sym = dlsym(RTLD_DEFAULT, name);

	return mkd_skylight_build(sym) ? sym : NULL;
}

static inline int
mkd_skylight_conn(void)
{
	static int (*fn)(void);
	static int looked;
	int (*f)(void);

	if (!__atomic_load_n(&looked, __ATOMIC_ACQUIRE)) {
		f = (int (*)(void))mkd_skylight_sym("SLSMainConnectionID");
		__atomic_store_n(&fn, f, __ATOMIC_RELEASE);
		__atomic_store_n(&looked, 1, __ATOMIC_RELEASE);
	}
	f = __atomic_load_n(&fn, __ATOMIC_ACQUIRE);
	return f ? f() : 0;
}
