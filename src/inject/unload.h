static dispatch_group_t mkd_uc;
static const void *mkd_ua;
static CFMessagePortRef mkd_up;
static dispatch_queue_t mkd_uq;
static uint64_t mkd_ug;
static int mkd_ulk;
#define MKD_UQ dispatch_get_main_queue()
#define MKD_UF(g, c, f)                                                     \
        ((g) ? dispatch_group_notify_f(g, MKD_UQ, c, (void (*)(void *))f) : \
               dispatch_async_f(MKD_UQ, c, (void (*)(void *))f))
#define MKD_DL(a)                                               \
        (dladdr(a, &di) && di.dli_fname ?                       \
                 dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD) : \
                 0)
static inline void
mkd_ulock(void)
{
	while (__atomic_test_and_set(&mkd_ulk, __ATOMIC_ACQUIRE))
		;
}
static inline void
mkd_uunlock(void)
{
	__atomic_clear(&mkd_ulk, __ATOMIC_RELEASE);
}
static inline int
mkd_unload_in_flight(void)
{
	int busy;

	mkd_ulock();
	busy = mkd_uc && dispatch_group_wait(mkd_uc, 0) != 0;
	mkd_uunlock();
	return busy;
}
static void
mkd_unload_noop(void *ctx)
{
	(void)ctx;
}
__attribute__((destructor)) static void
mkd_unload_dispose(void)
{
	if (mkd_up)
		CFMessagePortInvalidate(mkd_up), CFRelease(mkd_up);
	if (mkd_uq)
		dispatch_sync_f(mkd_uq, 0, mkd_unload_noop),
			dispatch_release(mkd_uq);
	if (mkd_uc)
		dispatch_release(mkd_uc);
}
static inline int
mkd_unload_rearm(int *p)
{
	Dl_info di;
	int st = __atomic_load_n(p, __ATOMIC_ACQUIRE);

	if (!st)
		return 1;
	if (st == 1) {
		mkd_ug++;
		__atomic_store_n(p, 0, __ATOMIC_RELEASE);
		return 1;
	}
	if (!mkd_uc || dispatch_group_wait(mkd_uc, 0) || !MKD_DL(mkd_ua))
		return 0;
	mkd_ulock();
	dispatch_release(mkd_uc);
	mkd_uc = 0;
	mkd_uunlock();
	if (mkd_uq)
		dispatch_release(mkd_uq), mkd_uq = 0;
	mkd_up = 0;
	__atomic_store_n(p, 0, __ATOMIC_RELEASE);
	return 1;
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
	if (!__atomic_load_n(p, __ATOMIC_ACQUIRE))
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
	dispatch_queue_t port_q;
	int port_drained;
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
		__atomic_store_n(u->pending, 0, __ATOMIC_RELEASE);
		dlclose(u->handle);
		free(u);
		return;
	}
	/* Drain any in-flight async port callback before entering pending=2
	 * without invalidating u->port (resident images must stay reachable).
	 */
	if (u->port_q && !u->port_drained) {
		dispatch_group_t dg = dispatch_group_create();
		u->port_drained = 1;
		if (dg) {
			dispatch_group_enter(dg);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
			dispatch_async_f(
				u->port_q, dg,
				(void (*)(void *))dispatch_group_leave);
#pragma clang diagnostic pop
			dispatch_group_notify_f(dg, MKD_UQ, u, mkd_unload_now);
			dispatch_release(dg);
			return;
		}
	}
	g = dispatch_group_create();
	dispatch_group_enter(g);
	dispatch_retain(g);
	mkd_ulock();
	mkd_uc = g;
	mkd_uunlock();
	mkd_ua = u->address;
	mkd_up = u->port;
	if (mkd_uq)
		dispatch_release(mkd_uq), mkd_uq = 0;
	if (u->port_q)
		dispatch_retain(u->port_q), mkd_uq = u->port_q;
	__atomic_store_n(u->pending, 2, __ATOMIC_RELEASE);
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
mkd_unload_later_q(const void *addr, CFMessagePortRef pt, dispatch_group_t g,
                   int (*rdy)(void), int *pend, dispatch_queue_t port_q)
{
	struct mkd_unload *u;
	Dl_info di;
	void *h;
	if (__atomic_load_n(pend, __ATOMIC_ACQUIRE))
		return 1;
	if (!(h = MKD_DL(addr)))
		return 0;
	if (!(u = calloc(1, sizeof(*u))))
		return dlclose(h), 0;
	*u = (struct mkd_unload){ addr, pt, g,        rdy,    pend,
	                          h,    0,  ++mkd_ug, port_q, 0 };
	__atomic_store_n(pend, 1, __ATOMIC_RELEASE);
	dispatch_after_f(dispatch_time(0, mkd_unload_delay_ns()), MKD_UQ, u,
	                 mkd_unload_wait);
	return 1;
}
static inline int
mkd_unload_later(const void *addr, CFMessagePortRef pt, dispatch_group_t g,
                 int (*rdy)(void), int *pend)
{
	return mkd_unload_later_q(addr, pt, g, rdy, pend, 0);
}
