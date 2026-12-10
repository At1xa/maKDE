/*
 * Pure C runtime control port for injected dylibs.
 * Requires CoreFoundation/CoreFoundation.h, dispatch/dispatch.h, dlfcn.h,
 * stdarg.h, stdio.h, stdlib.h, string.h, unistd.h and ../inject/unload.h;
 * pthread.h for MAK4_PORT_EXPORT_CALL.
 */

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);

struct mak4_port_buf {
	char *data;
	size_t len, cap;
};

struct mak4_port_call {
	const char *cmd, *arg;
	char *reply;
	size_t size;
};

static inline void
mak4_port_buf_append(struct mak4_port_buf *b, const char *s, size_t n)
{
	char *grown;
	size_t next;

	if (!n)
		return;
	if (b->len + n + 1 > b->cap) {
		next = b->cap ? b->cap * 2 : 256;
		while (next < b->len + n + 1)
			next *= 2;
		if (!(grown = (char *)realloc(b->data, next)))
			return;
		b->data = grown;
		b->cap = next;
	}
	memcpy(b->data + b->len, s, n);
	b->len += n;
	b->data[b->len] = '\0';
}

static inline void
mak4_port_buf_printf(struct mak4_port_buf *b, const char *fmt, ...)
{
	char *s = NULL;
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vasprintf(&s, fmt, ap);
	va_end(ap);
	if (n > 0 && s)
		mak4_port_buf_append(b, s, (size_t)n);
	free(s);
}

static inline int
mak4_port_reply(struct mak4_port_buf *out, int rc, const char *fmt, ...)
{
	char *s = NULL;
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vasprintf(&s, fmt, ap);
	va_end(ap);
	if (n > 0 && s)
		mak4_port_buf_append(out, s, (size_t)n);
	free(s);
	return rc;
}

static int runtime_handle(int argc, const char *const *argv,
                          struct mak4_port_buf *out);
static void runtime_release(void);
static CFMessagePortRef mak4_control_port;
static int mak4_port_unloading;
static void mak4_port_listen(void);

static inline int
mak4_port_rearm(void)
{
	return mak4_unload_rearm_port(&mak4_port_unloading, &mak4_control_port,
	                              mak4_port_listen);
}

static inline int
mak4_port_unload(dispatch_group_t g, int (*ready)(void))
{
	return mak4_unload_later((const void *)&mak4_control_port,
	                         mak4_control_port, g, ready,
	                         &mak4_port_unloading);
}

static CFDataRef
mak4_port_receive(CFMessagePortRef port, SInt32 msgid, CFDataRef data,
                  void *info)
{
	const char *p = (const char *)CFDataGetBytePtr(data);
	const char *end = p + CFDataGetLength(data), *argv[32];
	struct mak4_port_buf out = { NULL, 0, 0 };
	int argc = 0;
	char status = 1;
	void *pool;
	CFDataRef reply;

	(void)port;
	(void)msgid;
	(void)info;
	mak4_port_buf_append(&out, "\1", 1);
	while (p < end && argc < 32) {
		size_t len = strnlen(p, (size_t)(end - p));

		if (p + len >= end)
			break;
		argv[argc++] = p;
		p += len + 1;
	}
	pool = objc_autoreleasePoolPush();
	if (!mak4_port_rearm()) {
		mak4_port_buf_printf(&out, "ERROR: runtime unloading\n");
	} else if (argc == 1 && !strcmp(argv[0], "ping")) {
		status = 0;
	} else if (argc == 1 && !strcmp(argv[0], "release")) {
		runtime_release();
		status = 0;
	} else if (runtime_handle(argc, argv, &out) == 0) {
		status = 0;
	}
	objc_autoreleasePoolPop(pool);
	if (out.data)
		out.data[0] = status;
	reply = CFDataCreate(NULL,
	                     (const UInt8 *)(out.data ? out.data : &status),
	                     out.data ? (CFIndex)out.len : 1);
	free(out.data);
	return reply;
}

__attribute__((constructor)) static void
mak4_port_listen(void)
{
	Dl_info info;
	const char *base, *dot;
	char stem[256], name_buf[300];
	size_t stem_len;
	CFStringRef name;
	CFMessagePortRef port;
	CFRunLoopSourceRef source;

	if (!dladdr((void *)&mak4_port_listen, &info) || !info.dli_fname)
		return;
	base = strrchr(info.dli_fname, '/');
	base = base ? base + 1 : info.dli_fname;
	dot = strrchr(base, '.');
	stem_len = dot ? (size_t)(dot - base) : strlen(base);
	if (stem_len >= sizeof(stem))
		stem_len = sizeof(stem) - 1;
	memcpy(stem, base, stem_len);
	stem[stem_len] = '\0';
	if (!strncmp(stem, "window-buttons-global-", 22))
		snprintf(name_buf, sizeof(name_buf), "org.mak4.%s.%d", stem,
		         (int)getpid());
	else
		snprintf(name_buf, sizeof(name_buf), "org.mak4.%s", stem);
	if (!(name = CFStringCreateWithCString(NULL, name_buf,
	                                       kCFStringEncodingUTF8)))
		return;
	port = CFMessagePortCreateLocal(NULL, name, mak4_port_receive, NULL,
	                                NULL);
	CFRelease(name);
	if (!port)
		return;
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
	mak4_control_port = port;
}

#define MAK4_PORT_EXPORT_CALL(fn_name, release_msg)                           \
        static void fn_name##_on_main_(void *context)                         \
        {                                                                     \
                struct mak4_port_call *c = (struct mak4_port_call *)context;  \
                struct mak4_port_buf out = { NULL, 0, 0 };                    \
                void *pool = objc_autoreleasePoolPush();                      \
                if (!mak4_port_rearm()) {                                     \
                        mak4_port_buf_printf(&out,                            \
                                             "ERROR: runtime unloading\n");   \
                } else if (!strcmp(c->cmd, "release")) {                      \
                        runtime_release();                                    \
                        mak4_port_buf_printf(&out, "%s", (release_msg));      \
                } else {                                                      \
                        const char *argv[2] = { c->cmd, c->arg };             \
                        runtime_handle(c->arg && *c->arg ? 2 : 1, argv,       \
                                       &out);                                 \
                }                                                             \
                objc_autoreleasePoolPop(pool);                                \
                snprintf(c->reply, c->size, "%s", out.data ? out.data : "");  \
                free(out.data);                                               \
        }                                                                     \
        __attribute__((visibility("default"))) const char *fn_name(           \
                const char *command, const char *arg)                         \
        {                                                                     \
                static char replies[16][512];                                 \
                static unsigned next_slot;                                    \
                unsigned slot =                                               \
                        __atomic_fetch_add(&next_slot, 1, __ATOMIC_RELAXED) % \
                        16;                                                   \
                struct mak4_port_call ctx = { command, arg, replies[slot],    \
                                              sizeof(replies[slot]) };        \
                if (pthread_main_np())                                        \
                        fn_name##_on_main_(&ctx);                             \
                else                                                          \
                        dispatch_sync_f(dispatch_get_main_queue(), &ctx,      \
                                        fn_name##_on_main_);                  \
                return replies[slot];                                         \
        }
