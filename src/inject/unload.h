static dispatch_group_t mkd_uc;
static const void *mkd_ua;
static CFMessagePortRef mkd_up;
static uint64_t mkd_ug;
#define MKD_UQ dispatch_get_main_queue()
#define MKD_UF(g, c, f)                                                     \
        ((g) ? dispatch_group_notify_f(g, MKD_UQ, c, (void (*)(void *))f) : \
               dispatch_async_f(MKD_UQ, c, (void (*)(void *))f))
#define MKD_DL(a)                                              \
        (dladdr(a, &di) && di.dli_fname ?                       \
                 dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD) : \
                 0)
__attribute__((destructor)) static void
mkd_unload_dispose(void)
{
	if (mkd_up)
		CFMessagePortInvalidate(mkd_up), CFRelease(mkd_up);
	if (mkd_uc)
		dispatch_release(mkd_uc);
}
static inline int
mkd_unload_rearm(int *p)
{
	Dl_info di;
	if (!*p)
		return 1;
	if (*p == 1)
		return mkd_ug++, *p = 0, 1;
	if (!mkd_uc || dispatch_group_wait(mkd_uc, 0) || !MKD_DL(mkd_ua))
		return 0;
	return dispatch_release(mkd_uc), mkd_uc = 0, mkd_up = 0, *p = 0, 1;
}
static inline int64_t
mkd_unload_delay_ns(void)
{
	const char *v = getenv("MKD_UNLOAD_DELAY_MS");
	char *end = 0;
	long ms;
	if (!v || !*v)
		return (int64_t)NSEC_PER_SEC;
	ms = strtol(v, &end, 10);
	if (end == v || *end)
		return (int64_t)NSEC_PER_SEC;
	if (ms < 1)
		ms = 1;
	else if (ms > 1000)
		ms = 1000;
	return (int64_t)ms * (int64_t)NSEC_PER_MSEC;
}
static inline int
mkd_unload_rearm_port(int *p, CFMessagePortRef *pt, void (*ls)(void))
{
	if (!*p)
		return 1;
	if (!mkd_unload_rearm(p))
		return 0;
	if (!*pt || !CFMessagePortIsValid(*pt)) {
		if (*pt)
			CFMessagePortInvalidate(*pt), CFRelease(*pt);
		*pt = 0;
		ls();
	}
	return 1;
}
struct mkd_unload {
	const void *address;
	CFMessagePortRef port;
	dispatch_group_t group;
	int (*ready)(void);
	int *pending;
	void *handle;
	int tries;
	uint64_t gen;
};
static void
mkd_unload_now(void *ctx)
{
	struct mkd_unload *u = ctx;
	dispatch_group_t g;
	if (u->gen != mkd_ug)
		return dlclose(u->handle), free(u);
	if (u->ready && !u->ready()) {
		if (u->group && dispatch_group_wait(u->group, 0) &&
		    u->tries++ < 8) {
			dispatch_group_notify_f(u->group, MKD_UQ, u,
			                        mkd_unload_now);
			return;
		}
		if (!u->tries++) {
			dispatch_async_f(MKD_UQ, u, mkd_unload_now);
			return;
		}
		*u->pending = 0;
		dlclose(u->handle);
		free(u);
		return;
	}
	mkd_uc = g = dispatch_group_create(), mkd_ua = u->address;
	mkd_up = u->port, dispatch_group_enter(g), dispatch_retain(g);
	*u->pending = 2;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
	MKD_UF(u->group, u->handle, dlclose);
	MKD_UF(u->group, u->handle, dlclose);
	MKD_UF(u->group, g, dispatch_group_leave);
	MKD_UF(u->group, g, dispatch_release);
#pragma clang diagnostic pop
	free(u);
}
static void
mkd_unload_wait(void *ctx)
{
	struct mkd_unload *u = ctx;
	if (u->gen != mkd_ug)
		return dlclose(u->handle), free(u);
	MKD_UF(u->group, u, mkd_unload_now);
}
static inline int
mkd_unload_later(const void *addr, CFMessagePortRef pt, dispatch_group_t g,
                  int (*rdy)(void), int *pend)
{
	struct mkd_unload *u;
	Dl_info di;
	void *h;
	if (*pend)
		return 1;
	if (!(h = MKD_DL(addr)))
		return 0;
	if (!(u = calloc(1, sizeof(*u))))
		return dlclose(h), 0;
	*u = (struct mkd_unload){ addr, pt, g, rdy, pend, h, 0, ++mkd_ug },
	*pend = 1;
	dispatch_after_f(dispatch_time(0, mkd_unload_delay_ns()), MKD_UQ, u,
	                 mkd_unload_wait);
	return 1;
}
