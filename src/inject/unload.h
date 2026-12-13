static dispatch_group_t mak4_uc;
static const void *mak4_ua;
static CFMessagePortRef mak4_up;
static uint64_t mak4_ug;
#define MAK4_UQ dispatch_get_main_queue()
#define MAK4_UF(g, c, f)                                                     \
        ((g) ? dispatch_group_notify_f(g, MAK4_UQ, c, (void (*)(void *))f) : \
               dispatch_async_f(MAK4_UQ, c, (void (*)(void *))f))
#define MAK4_DL(a)                                              \
        (dladdr(a, &di) && di.dli_fname ?                       \
                 dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD) : \
                 0)
__attribute__((destructor)) static void
mak4_unload_dispose(void)
{
	if (mak4_up)
		CFMessagePortInvalidate(mak4_up), CFRelease(mak4_up);
	if (mak4_uc)
		dispatch_release(mak4_uc);
}
static inline int
mak4_unload_rearm(int *p)
{
	Dl_info di;
	if (!*p)
		return 1;
	if (*p == 1)
		return mak4_ug++, *p = 0, 1;
	if (!mak4_uc || dispatch_group_wait(mak4_uc, 0) || !MAK4_DL(mak4_ua))
		return 0;
	return dispatch_release(mak4_uc), mak4_uc = 0, mak4_up = 0, *p = 0, 1;
}
static inline int
mak4_unload_rearm_port(int *p, CFMessagePortRef *pt, void (*ls)(void))
{
	if (!*p)
		return 1;
	if (!mak4_unload_rearm(p))
		return 0;
	if (!*pt || !CFMessagePortIsValid(*pt))
		(*pt ? CFRelease(*pt) : (void)0), *pt = 0, ls();
	return 1;
}
struct mak4_unload {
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
mak4_unload_now(void *ctx)
{
	struct mak4_unload *u = ctx;
	dispatch_group_t g;
	if (u->gen != mak4_ug)
		return dlclose(u->handle), free(u);
	if (u->ready && !u->ready()) {
		if (u->group && dispatch_group_wait(u->group, 0) &&
		    u->tries++ < 8) {
			dispatch_group_notify_f(u->group, MAK4_UQ, u,
			                        mak4_unload_now);
			return;
		}
		if (!u->tries++) {
			dispatch_async_f(MAK4_UQ, u, mak4_unload_now);
			return;
		}
		*u->pending = 0;
		dlclose(u->handle);
		free(u);
		return;
	}
	mak4_uc = g = dispatch_group_create(), mak4_ua = u->address;
	mak4_up = u->port, dispatch_group_enter(g), dispatch_retain(g);
	*u->pending = 2;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
	MAK4_UF(u->group, u->handle, dlclose);
	MAK4_UF(u->group, u->handle, dlclose);
	MAK4_UF(u->group, g, dispatch_group_leave);
	MAK4_UF(u->group, g, dispatch_release);
#pragma clang diagnostic pop
	free(u);
}
static void
mak4_unload_wait(void *ctx)
{
	struct mak4_unload *u = ctx;
	if (u->gen != mak4_ug)
		return dlclose(u->handle), free(u);
	MAK4_UF(u->group, u, mak4_unload_now);
}
static inline int
mak4_unload_later(const void *addr, CFMessagePortRef pt, dispatch_group_t g,
                  int (*rdy)(void), int *pend)
{
	struct mak4_unload *u;
	Dl_info di;
	void *h;
	if (*pend)
		return 1;
	if (!(h = MAK4_DL(addr)))
		return 0;
	if (!(u = calloc(1, sizeof(*u))))
		return dlclose(h), 0;
	*u = (struct mak4_unload){ addr, pt, g, rdy, pend, h, 0, ++mak4_ug },
	*pend = 1;
	dispatch_after_f(dispatch_time(0, NSEC_PER_SEC), MAK4_UQ, u,
	                 mak4_unload_wait);
	return 1;
}
