extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
struct mak4_port_buf {
	char *data;
	size_t len, cap;
};
static int runtime_handle(int, const char *const *, struct mak4_port_buf *);
static void runtime_release(void);
static CFMessagePortRef mak4_control_port;
static int mak4_port_unloading;
static void mak4_port_listen(void);
#define mak4_port_rearm()                                                \
        mak4_unload_rearm_port(&mak4_port_unloading, &mak4_control_port, \
                               mak4_port_listen)
#define mak4_port_unload(g, r)                              \
        mak4_unload_later((const void *)&mak4_control_port, \
                          mak4_control_port, g, r, &mak4_port_unloading)
#define mak4_port_buf_printf(b, ...) (void)mak4_port_reply((b), 0, __VA_ARGS__)
static inline int
mak4_port_reply(struct mak4_port_buf *b, int rc, const char *fmt, ...)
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
static CFDataRef
mak4_port_receive(CFMessagePortRef pt, SInt32 id, CFDataRef data, void *info)
{
	const char *p = (const char *)CFDataGetBytePtr(data);
	const char *end = p + CFDataGetLength(data), *av[32];
	struct mak4_port_buf out = { 0, 0, 0 };
	int ac = 0;
	char st = 1;
	void *pl;
	CFDataRef rep;
	(void)pt, (void)id, (void)info, mak4_port_reply(&out, 0, "\1");
	while (p < end && ac < 32) {
		size_t l = strnlen(p, (size_t)(end - p));
		if (p + l >= end)
			break;
		av[ac++] = p, p += l + 1;
	}
	pl = objc_autoreleasePoolPush();
	if (!mak4_port_rearm()) {
		if (ac == 1 &&
		    (!strcmp(av[0], "restore") || !strcmp(av[0], "release")))
			mak4_port_buf_printf(&out,
			                     "PASS: runtime unloading\n"),
				st = 0;
		else
			mak4_port_buf_printf(&out,
			                     "ERROR: runtime unloading\n");
	} else if (ac == 1 && !strcmp(av[0], "ping"))
		st = 0;
	else if (ac == 1 && !strcmp(av[0], "release"))
		runtime_release(), st = 0;
	else if (!runtime_handle(ac, av, &out))
		st = 0;
	if (objc_autoreleasePoolPop(pl), out.data)
		out.data[0] = st;
	rep = CFDataCreate(0, (const UInt8 *)(out.data ? out.data : &st),
	                   out.data ? (CFIndex)out.len : 1);
	return free(out.data), rep;
}
__attribute__((constructor)) static void
mak4_port_listen(void)
{
	Dl_info di;
	const char *b, *dot;
	char stm[256], nb[300];
	size_t sl;
	CFStringRef nm;
	CFMessagePortRef pt;
	CFRunLoopSourceRef src;
	if (!dladdr((void *)&mak4_port_listen, &di) || !di.dli_fname)
		return;
	b = (b = strrchr(di.dli_fname, '/')) ? b + 1 : di.dli_fname;
	dot = strrchr(b, '.'), sl = dot ? (size_t)(dot - b) : strlen(b);
	sl = sl >= 255 ? 255 : sl, memcpy(stm, b, sl), stm[sl] = 0;
	snprintf(nb, 300,
	         !strncmp(stm, "window-buttons-global-", 22) ?
	                 "org.mak4.%s.%d" :
	                 "org.mak4.%s",
	         stm, (int)getpid());
	if (!(nm = CFStringCreateWithCString(0, nb, kCFStringEncodingUTF8)))
		return;
	pt = CFMessagePortCreateLocal(0, nm, mak4_port_receive, 0, 0);
	if (CFRelease(nm), !pt)
		return;
	src = CFMessagePortCreateRunLoopSource(0, pt, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
	CFRelease(src), mak4_control_port = pt;
}
#define MAK4_PORT_EXPORT_CALL(fn, rmsg)                                      \
        static void fn##_m_(void *ctx)                                       \
        {                                                                    \
                const char **c = (const char **)ctx;                         \
                struct mak4_port_buf out = { 0, 0, 0 };                      \
                void *pl = objc_autoreleasePoolPush();                       \
                if (!mak4_port_rearm())                                      \
                        mak4_port_buf_printf(                                \
                                &out,                                        \
                                !strcmp(c[0], "restore") ||                  \
                                                !strcmp(c[0], "release") ?   \
                                        "PASS: runtime unloading\n" :        \
                                        "ERROR: runtime unloading\n");       \
                else if (!strcmp(c[0], "release"))                           \
                        runtime_release(),                                   \
                                mak4_port_buf_printf(&out, "%s", (rmsg));    \
                else                                                         \
                        runtime_handle(c[1] && *c[1] ? 2 : 1, c, &out);      \
                objc_autoreleasePoolPop(pl);                                 \
                snprintf((char *)c[2], 512, "%s", out.data ? out.data : ""); \
                free(out.data);                                              \
        }                                                                    \
        __attribute__((visibility("default"))) const char *fn(               \
                const char *cmd, const char *arg)                            \
        {                                                                    \
                static char rp[16][512];                                     \
                static unsigned nx;                                          \
                unsigned s = __atomic_fetch_add(&nx, 1, 0) % 16;             \
                const char *ctx[3] = { cmd, arg, rp[s] };                    \
                if (pthread_main_np())                                       \
                        fn##_m_(ctx);                                        \
                else                                                         \
                        dispatch_sync_f(dispatch_get_main_queue(), ctx,      \
                                        fn##_m_);                            \
                return rp[s];                                                \
        }
