extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
struct mkd_port_buf {
	char *data;
	size_t len, cap;
};
static int runtime_handle(int, const char *const *, struct mkd_port_buf *);
static void runtime_release(void);
static CFMessagePortRef mkd_control_port;
static int mkd_port_unloading;
#ifdef MKD_PORT_ASYNC
static dispatch_queue_t mkd_port_q;
#endif
static void mkd_port_listen(void);
#define mkd_port_rearm()                                                \
        mkd_unload_rearm_port(&mkd_port_unloading, &mkd_control_port, \
                               mkd_port_listen)
#ifdef MKD_PORT_ASYNC
#define mkd_port_unload(g, r)                                                 \
        mkd_unload_later_q((const void *)&mkd_control_port, mkd_control_port, \
                           g, r, &mkd_port_unloading, mkd_port_q)
#else
#define mkd_port_unload(g, r)                                               \
        mkd_unload_later((const void *)&mkd_control_port, mkd_control_port, \
                         g, r, &mkd_port_unloading)
#endif
#define mkd_port_buf_printf(b, ...) (void)mkd_port_reply((b), 0, __VA_ARGS__)
static inline int
mkd_port_reply(struct mkd_port_buf *b, int rc, const char *fmt, ...)
{
	char *s = 0, *g;
	va_list ap;
	size_t nx, n;
	int l;
	if (!b)
		return rc;
	va_start(ap, fmt), l = vasprintf(&s, fmt, ap), va_end(ap);
	if (l > 0 && s) {
		n = (size_t)l;
		if (b->len + n + 1 > b->cap) {
			for (nx = b->cap ? b->cap * 2 : 256;
			     nx < b->len + n + 1; nx *= 2)
				;
			if ((g = (char *)realloc(b->data, nx)))
				b->data = g, b->cap = nx;
		}
		if (b->len + n + 1 <= b->cap)
			memcpy(b->data + b->len, s, n), b->len += n,
				b->data[b->len] = 0;
	}
	return free(s), rc;
}
struct mkd_port_req {
	int ac;
	const char **av;
	struct mkd_port_buf *out;
	char st;
};
static void
mkd_port_exec(void *raw)
{
	struct mkd_port_req *r = raw;
	void *pl = objc_autoreleasePoolPush();
	if (!mkd_port_rearm()) {
		if (r->ac == 1 && (!strcmp(r->av[0], "restore") ||
		                   !strcmp(r->av[0], "release")))
			mkd_port_buf_printf(r->out,
			                    "PASS: runtime unloading\n"),
				r->st = 0;
		else
			mkd_port_buf_printf(r->out,
			                    "ERROR: runtime unloading\n");
	} else if (r->ac == 1 && !strcmp(r->av[0], "ping"))
		r->st = 0;
	else if (r->ac == 1 && !strcmp(r->av[0], "release"))
		runtime_release(), r->st = 0;
	else if (!runtime_handle(r->ac, r->av, r->out))
		r->st = 0;
	objc_autoreleasePoolPop(pl);
}
static CFDataRef
mkd_port_receive(CFMessagePortRef pt, SInt32 id, CFDataRef data, void *info)
{
	const char *p = data ? (const char *)CFDataGetBytePtr(data) : 0;
	const char *end = p ? p + CFDataGetLength(data) : 0, *av[32];
	struct mkd_port_buf out = { 0, 0, 0 };
	struct mkd_port_req req = { 0, av, &out, 1 };
	int ac = 0;
	CFDataRef rep;
	(void)pt, (void)id, (void)info, mkd_port_reply(&out, 0, "\1");
	while (p && p < end && ac < 32) {
		size_t l = strnlen(p, (size_t)(end - p));
		if (p + l >= end)
			break;
		av[ac++] = p, p += l + 1;
	}
	req.ac = ac;
#ifdef MKD_PORT_ASYNC
	if (__atomic_load_n(&mkd_port_unloading, __ATOMIC_ACQUIRE) == 2 &&
	    mkd_unload_in_flight()) {
		int rr = ac == 1 && (!strcmp(av[0], "restore") ||
		                     !strcmp(av[0], "release"));
		mkd_port_buf_printf(&out, rr ? "PASS: runtime unloading\n" :
		                               "ERROR: runtime unloading\n");
		if (rr)
			req.st = 0;
	} else if (!__atomic_load_n(&mkd_port_unloading, __ATOMIC_ACQUIRE) &&
	           !(ac == 1 &&
	             (!strcmp(av[0], "restore") || !strcmp(av[0], "release"))))
		mkd_port_exec(&req);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &req,
		                mkd_port_exec);
#else
	mkd_port_exec(&req);
#endif
	if (out.data)
		out.data[0] = req.st;
	rep = CFDataCreate(0, (const UInt8 *)(out.data ? out.data : &req.st),
	                   out.data ? (CFIndex)out.len : 1);
	return free(out.data), rep;
}
#ifdef MKD_PORT_ASYNC
__attribute__((destructor)) static void
mkd_port_fini(void)
{
	if (mkd_port_q)
		dispatch_release(mkd_port_q), mkd_port_q = 0;
}
#endif
__attribute__((constructor)) static void
mkd_port_listen(void)
{
	Dl_info di;
	const char *b, *dot;
	char stm[256], nb[300];
	size_t sl;
	CFStringRef nm;
	CFMessagePortRef pt;
	CFRunLoopSourceRef src;
	if (!dladdr((void *)&mkd_port_listen, &di) || !di.dli_fname)
		return;
	b = (b = strrchr(di.dli_fname, '/')) ? b + 1 : di.dli_fname;
	dot = strrchr(b, '.'), sl = dot ? (size_t)(dot - b) : strlen(b);
	sl = sl >= 255 ? 255 : sl, memcpy(stm, b, sl), stm[sl] = 0;
	snprintf(nb, 300,
	         !strncmp(stm, "window-buttons-global-", 22) ?
	                 "org.makde.%s.%d" :
	                 "org.makde.%s",
	         stm, (int)getpid());
	if (!(nm = CFStringCreateWithCString(0, nb, kCFStringEncodingUTF8)))
		return;
	pt = CFMessagePortCreateLocal(0, nm, mkd_port_receive, 0, 0);
	if (CFRelease(nm), !pt)
		return;
#ifdef MKD_PORT_ASYNC
	if (!mkd_port_q) {
		dispatch_queue_attr_t at =
			dispatch_queue_attr_make_with_qos_class(
				DISPATCH_QUEUE_SERIAL,
				QOS_CLASS_USER_INITIATED, 0);
		mkd_port_q = dispatch_queue_create("org.makde.port", at);
	}
	if (mkd_port_q) {
		CFMessagePortSetDispatchQueue(pt, mkd_port_q);
		mkd_control_port = pt;
		return;
	}
#endif
	if (!(src = CFMessagePortCreateRunLoopSource(0, pt, 0))) {
		CFMessagePortInvalidate(pt);
		CFRelease(pt);
		return;
	}
	CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
	CFRelease(src), mkd_control_port = pt;
}
#ifdef MKD_PORT_SET_OFFMAIN
#define MKD_PORT_FAST_SET(cmd) \
        (!strcmp((cmd), "set") && MKD_PORT_SET_OFFMAIN())
#else
#define MKD_PORT_FAST_SET(cmd) 0
#endif
#define MKD_PORT_EXPORT_CALL(fn, rmsg)                                        \
        static void fn##_m_(void *ctx)                                        \
        {                                                                     \
                const char **c = (const char **)ctx;                          \
                struct mkd_port_buf out = { 0, 0, 0 };                        \
                void *pl;                                                     \
                if (!pthread_main_np() &&                                     \
                    __atomic_load_n(&mkd_port_unloading, __ATOMIC_ACQUIRE)) { \
                        dispatch_sync_f(dispatch_get_main_queue(), ctx,       \
                                        fn##_m_);                             \
                        return;                                               \
                }                                                             \
                pl = objc_autoreleasePoolPush();                              \
                if (!mkd_port_rearm())                                        \
                        mkd_port_buf_printf(                                  \
                                &out,                                         \
                                !strcmp(c[0], "restore") ||                   \
                                                !strcmp(c[0], "release") ?    \
                                        "PASS: runtime unloading\n" :         \
                                        "ERROR: runtime unloading\n");        \
                else if (!strcmp(c[0], "release"))                            \
                        runtime_release(),                                    \
                                mkd_port_buf_printf(&out, "%s", (rmsg));      \
                else                                                          \
                        runtime_handle(c[1] && *c[1] ? 2 : 1, c, &out);       \
                objc_autoreleasePoolPop(pl);                                  \
                snprintf((char *)c[2], 512, "%s", out.data ? out.data : "");  \
                free(out.data);                                               \
        }                                                                     \
        __attribute__((visibility("default"))) const char *fn(                \
                const char *cmd, const char *arg)                             \
        {                                                                     \
                static char rp[16][512];                                      \
                static unsigned nx;                                           \
                unsigned s = __atomic_fetch_add(&nx, 1, 0) % 16;              \
                const char *ctx[3] = { cmd, arg, rp[s] };                     \
                if (pthread_main_np() || MKD_PORT_FAST_SET(cmd))              \
                        fn##_m_(ctx);                                         \
                else                                                          \
                        dispatch_sync_f(dispatch_get_main_queue(), ctx,       \
                                        fn##_m_);                             \
                return rp[s];                                                 \
        }
