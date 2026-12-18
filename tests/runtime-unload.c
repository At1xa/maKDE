/*
 * A retired runtime leaves its owner: loaded, applied and restored, the image
 * is unmapped, and the owner's windows and icons keep working.
 * usage:
 *   runtime-unload --batch-cf
 *   runtime-unload --batch-appkit-nonres
 *   runtime-unload --batch-appkit-res
 *   runtime-unload DYLIB ENTRY|port|idle RESTORE [ARGUMENT]
 *   runtime-unload DYLIB menubar_run [retire]
 */
#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include <copyfile.h>
#include <dlfcn.h>
#include <libgen.h>
#include <mach-o/dyld.h>
#include <stdint.h>

#include "../src/objc.h"

/* --- Absorbed unload-fence proof (counted dlopen/dlclose) --- */

static int uf_dlopen_count, uf_dlclose_count;

static void *
uf_counted_dlopen(const char *path, int mode)
{
	void *h = dlopen(path, mode);

	if (h)
		__atomic_add_fetch(&uf_dlopen_count, 1, __ATOMIC_RELAXED);
	return h;
}

static int
uf_counted_dlclose(void *h)
{
	int rc = dlclose(h);

	if (rc == 0)
		__atomic_add_fetch(&uf_dlclose_count, 1, __ATOMIC_RELAXED);
	return rc;
}

#define dlopen uf_counted_dlopen
#define dlclose uf_counted_dlclose
#include "../src/inject/unload.h"
#undef dlclose
#undef dlopen

static Dl_info uf_sys_img;
static int uf_ready_calls, uf_ready_after, uf_ls_calls;
static int uf_fence_pending, uf_fence_saw_blocked, uf_fence_saw_completed;
static dispatch_group_t uf_active_grp;
static CFMessagePortRef uf_rearm_port_slot;

static void
uf_drain_stop(void *ctx)
{
	*(int *)ctx = 1;
	CFRunLoopStop(CFRunLoopGetMain());
}

static void
uf_drain_main_queue(void)
{
	int done = 0;

	dispatch_async_f(dispatch_get_main_queue(), &done, uf_drain_stop);
	while (!done)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, false);
}

static void
uf_wait_ms(int ms)
{
	int done = 0;

	dispatch_after_f(dispatch_time(0, (int64_t)ms * NSEC_PER_MSEC),
	                 dispatch_get_main_queue(), &done, uf_drain_stop);
	while (!done)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, false);
}

static int
uf_cb_never_ready(void)
{
	uf_ready_calls++;
	return 0;
}

static int
uf_cb_ready_after_k(void)
{
	int c = ++uf_ready_calls;

	if (uf_active_grp && c <= uf_ready_after) {
		dispatch_group_enter(uf_active_grp);
		dispatch_async_f(dispatch_get_main_queue(), uf_active_grp,
		                 (dispatch_function_t)dispatch_group_leave);
	}
	return c > uf_ready_after;
}

static int
uf_cb_ready_never_busy(void)
{
	uf_ready_calls++;
	if (uf_active_grp) {
		dispatch_group_enter(uf_active_grp);
		dispatch_async_f(dispatch_get_main_queue(), uf_active_grp,
		                 (dispatch_function_t)dispatch_group_leave);
	}
	return 0;
}

static int
uf_cb_later_ready(void)
{
	uf_ready_calls++;
	return 1;
}

static void
uf_fence_completed_cb(void *ctx)
{
	(void)ctx;
	CHECK(uf_fence_pending == 2);
	CHECK(mkd_unload_rearm(&uf_fence_pending));
	CHECK(uf_fence_pending == 0);
	uf_fence_saw_completed = 1;
	CFRunLoopStop(CFRunLoopGetMain());
}

static void
uf_fence_blocked_cb(void *ctx)
{
	(void)ctx;
	CHECK(uf_fence_pending == 2);
	CHECK(!mkd_unload_rearm(&uf_fence_pending));
	CHECK(uf_fence_pending == 2);
	uf_fence_saw_blocked = 1;
	dispatch_async_f(dispatch_get_main_queue(), NULL,
	                 uf_fence_completed_cb);
}

static int
uf_cb_fence_ready(void)
{
	dispatch_async_f(dispatch_get_main_queue(), NULL, uf_fence_blocked_cb);
	return 1;
}

static CFDataRef
uf_dummy_port_cb(CFMessagePortRef p, SInt32 idv, CFDataRef d, void *info)
{
	(void)p, (void)idv, (void)d, (void)info;
	return NULL;
}

static void
uf_rearm_listen(void)
{
	CFMessagePortContext ctx = { 0 };
	char nm[64];
	CFStringRef s;

	uf_ls_calls++;
	snprintf(nm, sizeof(nm), "org.makde.test.unload-fence.%d.%d",
	         (int)getpid(), uf_ls_calls);
	s = CFStringCreateWithCString(NULL, nm, kCFStringEncodingUTF8);
	CHECK(s != NULL);
	uf_rearm_port_slot = CFMessagePortCreateLocal(
		NULL, s, uf_dummy_port_cb, &ctx, NULL);
	CFRelease(s);
	CHECK(uf_rearm_port_slot != NULL);
}

static void
uf_test_delay_ns_bounds(void)
{
	static const struct {
		const char *env;
		int64_t want_ms;
	} cases[] = {
		{ NULL, 1000 },   { "", 1000 },     { "abc", 1000 },
		{ "15ms", 1000 }, { "-10", 1 },     { "0", 1 },
		{ "1", 1 },       { "15", 15 },     { "500", 500 },
		{ "1000", 1000 }, { "1001", 1000 }, { "999999", 1000 },
	};
	size_t i;

	for (i = 0; i < TEST_LEN(cases); i++) {
		if (cases[i].env)
			CHECK(setenv("MKD_UNLOAD_DELAY_MS", cases[i].env, 1) ==
			      0);
		else
			CHECK(unsetenv("MKD_UNLOAD_DELAY_MS") == 0);
		CHECK(mkd_unload_delay_ns() ==
		      cases[i].want_ms * (int64_t)NSEC_PER_MSEC);
	}
	CHECK(setenv("MKD_UNLOAD_DELAY_MS", "1", 1) == 0);
}

static void
uf_test_stale_generation_immunity(void)
{
	struct mkd_unload *stale_w, *stale_n;
	int pending = 0;
	uint64_t gen0;

	CHECK(mkd_unload_rearm(&pending) == 1 && pending == 0);
	uf_ls_calls = 0;
	CHECK(mkd_unload_rearm_port(&pending, &uf_rearm_port_slot,
	                            uf_rearm_listen) == 1 &&
	      uf_ls_calls == 0);

	uf_ready_calls = 0;
	CHECK(mkd_unload_later((const void *)malloc, NULL, NULL,
	                       uf_cb_later_ready, &pending));
	CHECK(pending == 1);
	gen0 = mkd_ug;
	CHECK(mkd_unload_later((const void *)malloc, NULL, NULL,
	                       uf_cb_later_ready, &pending));
	CHECK(pending == 1 && mkd_ug == gen0);

	stale_w = calloc(1, sizeof(*stale_w));
	stale_n = calloc(1, sizeof(*stale_n));
	CHECK(stale_w && stale_n);
	stale_w->address = (const void *)malloc;
	stale_w->handle = uf_counted_dlopen(uf_sys_img.dli_fname,
	                                    RTLD_NOW | RTLD_NOLOAD);
	stale_w->pending = &pending;
	stale_w->ready = uf_cb_later_ready;
	stale_w->gen = gen0;
	stale_n->address = (const void *)malloc;
	stale_n->handle = uf_counted_dlopen(uf_sys_img.dli_fname,
	                                    RTLD_NOW | RTLD_NOLOAD);
	stale_n->pending = &pending;
	stale_n->ready = uf_cb_later_ready;
	stale_n->gen = gen0;
	CHECK(stale_w->handle && stale_n->handle);

	CHECK(mkd_unload_rearm(&pending) && pending == 0 && mkd_ug > gen0);
	dispatch_async_f(dispatch_get_main_queue(), stale_w, mkd_unload_wait);
	dispatch_async_f(dispatch_get_main_queue(), stale_n, mkd_unload_now);
	uf_wait_ms(10);
	uf_drain_main_queue();
	CHECK(pending == 0 && uf_ready_calls == 0);
	CHECK(uf_dlopen_count == uf_dlclose_count);
}

static void
uf_test_ready_retry_fsm(void)
{
	static const int ks[] = { 0, 1, 4, 8 };
	struct mkd_unload *u;
	void *load_h;
	int pending;
	size_t i;

	pending = 1;
	uf_ready_calls = 0;
	u = calloc(1, sizeof(*u));
	CHECK(u != NULL);
	u->address = (const void *)malloc;
	u->handle = uf_counted_dlopen(uf_sys_img.dli_fname,
	                              RTLD_NOW | RTLD_NOLOAD);
	u->pending = &pending;
	u->ready = uf_cb_never_ready;
	u->gen = mkd_ug;
	CHECK(u->handle != NULL);
	dispatch_async_f(dispatch_get_main_queue(), u, mkd_unload_now);
	uf_drain_main_queue();
	uf_drain_main_queue();
	CHECK(pending == 0 && uf_ready_calls == 2);
	CHECK(uf_dlopen_count == uf_dlclose_count);

	pending = 1;
	uf_ready_calls = 0;
	uf_ready_after = 1;
	uf_active_grp = NULL;
	load_h = uf_counted_dlopen(uf_sys_img.dli_fname,
	                           RTLD_NOW | RTLD_NOLOAD);
	u = calloc(1, sizeof(*u));
	CHECK(load_h && u);
	u->address = (const void *)malloc;
	u->handle = uf_counted_dlopen(uf_sys_img.dli_fname,
	                              RTLD_NOW | RTLD_NOLOAD);
	u->pending = &pending;
	u->ready = uf_cb_ready_after_k;
	u->gen = mkd_ug;
	CHECK(u->handle != NULL);
	dispatch_async_f(dispatch_get_main_queue(), u, mkd_unload_now);
	while (pending == 1)
		uf_drain_main_queue();
	uf_drain_main_queue();
	CHECK(pending == 2 && uf_ready_calls == 2);
	CHECK(mkd_unload_rearm(&pending) && pending == 0);
	CHECK(uf_counted_dlclose(load_h) == 0);
	CHECK(uf_dlopen_count == uf_dlclose_count);

	for (i = 0; i < TEST_LEN(ks); i++) {
		pending = 1;
		uf_ready_calls = 0;
		uf_ready_after = ks[i];
		uf_active_grp = dispatch_group_create();
		load_h = uf_counted_dlopen(uf_sys_img.dli_fname,
		                           RTLD_NOW | RTLD_NOLOAD);
		u = calloc(1, sizeof(*u));
		CHECK(uf_active_grp && load_h && u);
		u->address = (const void *)malloc;
		u->group = uf_active_grp;
		u->handle = uf_counted_dlopen(uf_sys_img.dli_fname,
		                              RTLD_NOW | RTLD_NOLOAD);
		u->pending = &pending;
		u->ready = uf_cb_ready_after_k;
		u->gen = mkd_ug;
		CHECK(u->handle != NULL);
		dispatch_async_f(dispatch_get_main_queue(), u, mkd_unload_now);
		while (pending == 1)
			uf_drain_main_queue();
		uf_drain_main_queue();
		CHECK(pending == 2 && uf_ready_calls == ks[i] + 1);
		CHECK(mkd_unload_rearm(&pending) && pending == 0);
		CHECK(uf_counted_dlclose(load_h) == 0);
		dispatch_release(uf_active_grp);
		uf_active_grp = NULL;
		CHECK(uf_dlopen_count == uf_dlclose_count);
	}

	pending = 1;
	uf_ready_calls = 0;
	uf_active_grp = dispatch_group_create();
	u = calloc(1, sizeof(*u));
	CHECK(uf_active_grp && u);
	u->address = (const void *)malloc;
	u->group = uf_active_grp;
	u->handle = uf_counted_dlopen(uf_sys_img.dli_fname,
	                              RTLD_NOW | RTLD_NOLOAD);
	u->pending = &pending;
	u->ready = uf_cb_ready_never_busy;
	u->gen = mkd_ug;
	CHECK(u->handle != NULL);
	dispatch_async_f(dispatch_get_main_queue(), u, mkd_unload_now);
	while (pending == 1)
		uf_drain_main_queue();
	uf_drain_main_queue();
	CHECK(pending == 0 && uf_ready_calls == 9);
	dispatch_release(uf_active_grp);
	uf_active_grp = NULL;
	CHECK(uf_dlopen_count == uf_dlclose_count);
}

static void
uf_test_inflight_fence_and_port_rearm(void)
{
	struct mkd_unload *u;
	void *load_h, *h;
	int pending;

	uf_fence_pending = 1;
	uf_fence_saw_blocked = 0;
	uf_fence_saw_completed = 0;
	load_h = uf_counted_dlopen(uf_sys_img.dli_fname,
	                           RTLD_NOW | RTLD_NOLOAD);
	u = calloc(1, sizeof(*u));
	CHECK(load_h && u);
	u->address = (const void *)malloc;
	u->handle = uf_counted_dlopen(uf_sys_img.dli_fname,
	                              RTLD_NOW | RTLD_NOLOAD);
	u->pending = &uf_fence_pending;
	u->ready = uf_cb_fence_ready;
	u->gen = mkd_ug;
	CHECK(u->handle != NULL);
	dispatch_async_f(dispatch_get_main_queue(), u, mkd_unload_now);
	while (!uf_fence_saw_completed)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, false);
	CHECK(uf_fence_saw_blocked && uf_fence_saw_completed &&
	      uf_fence_pending == 0);
	CHECK(uf_counted_dlclose(load_h) == 0);
	CHECK(uf_dlopen_count == uf_dlclose_count);

	uf_ls_calls = 0;
	uf_rearm_port_slot = NULL;
	pending = 1;
	CHECK(mkd_unload_rearm_port(&pending, &uf_rearm_port_slot,
	                            uf_rearm_listen) == 1);
	CHECK(pending == 0 && uf_ls_calls == 1 && uf_rearm_port_slot != NULL &&
	      CFMessagePortIsValid(uf_rearm_port_slot));

	pending = 1;
	CHECK(mkd_unload_rearm_port(&pending, &uf_rearm_port_slot,
	                            uf_rearm_listen) == 1);
	CHECK(pending == 0 && uf_ls_calls == 1);

	CFMessagePortInvalidate(uf_rearm_port_slot);
	pending = 1;
	CHECK(mkd_unload_rearm_port(&pending, &uf_rearm_port_slot,
	                            uf_rearm_listen) == 1);
	CHECK(pending == 0 && uf_ls_calls == 2 && uf_rearm_port_slot != NULL &&
	      CFMessagePortIsValid(uf_rearm_port_slot));

	pending = 2;
	CHECK(mkd_unload_rearm_port(&pending, &uf_rearm_port_slot,
	                            uf_rearm_listen) == 0);
	CHECK(pending == 2 && uf_ls_calls == 2);
	CFMessagePortInvalidate(uf_rearm_port_slot);
	CFRelease(uf_rearm_port_slot);
	uf_rearm_port_slot = NULL;

	pending = 0;
	uf_ready_calls = 0;
	h = uf_counted_dlopen(uf_sys_img.dli_fname, RTLD_NOW | RTLD_NOLOAD);
	CHECK(h != NULL);
	CHECK(mkd_unload_later((const void *)malloc, NULL, NULL,
	                       uf_cb_later_ready, &pending));
	CHECK(pending == 1);
	while (pending == 1)
		uf_wait_ms(2);
	uf_drain_main_queue();
	CHECK(pending == 2 && uf_ready_calls == 1);
	CHECK(mkd_unload_rearm(&pending) && pending == 0);
	CHECK(uf_counted_dlclose(h) == 0);
	CHECK(uf_dlopen_count == uf_dlclose_count);
}

static void
run_unload_fence(void)
{
	const char *prev = getenv("MKD_UNLOAD_DELAY_MS");
	char saved[64];
	int had_prev = 0;

	if (prev) {
		CHECK(snprintf(saved, sizeof(saved), "%s", prev) <
		      (int)sizeof(saved));
		had_prev = 1;
	}
	uf_dlopen_count = 0;
	uf_dlclose_count = 0;
	CHECK(dladdr((const void *)malloc, &uf_sys_img) &&
	      uf_sys_img.dli_fname);
	uf_test_delay_ns_bounds();
	uf_test_stale_generation_immunity();
	uf_test_ready_retry_fsm();
	uf_test_inflight_fence_and_port_rearm();
	CHECK(uf_dlopen_count == uf_dlclose_count && uf_dlopen_count > 10);
	if (had_prev)
		CHECK(setenv("MKD_UNLOAD_DELAY_MS", saved, 1) == 0);
	else
		CHECK(unsetenv("MKD_UNLOAD_DELAY_MS") == 0);
	puts("PASS: unload-fence delay bounds, stale-generation immunity, "
	     "retry FSM and exact dlopen/dlclose conservation");
}

/* --- Runtime unload harness --- */

extern id NSTemporaryDirectory(void);

typedef const char *(*Call)(const char *, const char *);
typedef int (*MenubarRun)(const char *, const char *, const char *);

struct req_ctx {
	CFStringRef service;
	CFDataRef data;
	dispatch_semaphore_t done;
	int off;
	int menu;
	int passed;
};

static char fixture[PATH_MAX];
static int owned;

static void
cleanup(void)
{
	if (owned)
		test_rmtree(fixture);
}

static long
unload_delay_ms(void)
{
	const char *v = getenv("MKD_UNLOAD_DELAY_MS");
	char *end = NULL;
	long ms;

	if (!v || !*v)
		return 1000;
	ms = strtol(v, &end, 10);
	if (end == v || *end)
		return 1000;
	if (ms < 1)
		ms = 1;
	else if (ms > 1000)
		ms = 1000;
	return ms;
}

static void
draw(id view)
{
	CGRect bounds = MSG(CGRect, view, "bounds");
	id bitmap;

	bitmap =
		MSG1(id, view,
		     "bitmapImageRepForCachingDisplayInRect:", CGRect, bounds);
	CHECK(bitmap);
	MSG2(void, view, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
	     bounds, id, bitmap);
}

static int
mapped(const char *path)
{
	uint32_t i, count = _dyld_image_count();

	for (i = 0; i < count; i++)
		if (!strcmp(_dyld_get_image_name(i), path))
			return 1;
	return 0;
}

static void
noop_timer_cb(CFRunLoopTimerRef t, void *info)
{
	(void)t, (void)info;
}

static int
is_unmapped(void *ctx)
{
	return !mapped((const char *)ctx);
}

static Class
leftover(const char *prefix)
{
	unsigned count, i;
	Class *classes = objc_copyClassList(&count), found = Nil;
	size_t n = strlen(prefix);

	for (i = 0; i < count; i++)
		if (!strncmp(class_getName(classes[i]), prefix, n))
			found = classes[i];
	free(classes);
	return found;
}

static void
request_worker(void *arg)
{
	struct req_ctx *ctx = arg;
	CFMessagePortRef port;
	CFDataRef reply = NULL;

	port = CFMessagePortCreateRemote(NULL, ctx->service);
	if (port &&
	    CFMessagePortSendRequest(port, 0, ctx->data, 5, 5,
	                             kCFRunLoopDefaultMode,
	                             &reply) == kCFMessagePortSuccess &&
	    reply && CFDataGetLength(reply) > 0) {
		const unsigned char *bytes = CFDataGetBytePtr(reply);
		CFIndex len = CFDataGetLength(reply);

		ctx->passed =
			ctx->off ? (strnstr((const char *)bytes, "preview off",
			                    (size_t)len) != NULL) :
			ctx->menu ? (len >= 4 && !memcmp(bytes, "PASS", 4)) :
				    bytes[0] == 0;
	}
	if (reply)
		CFRelease(reply);
	if (port)
		CFRelease(port);
	dispatch_semaphore_signal(ctx->done);
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static int
request(const char *path, const char *command, const char *argument)
{
	char copy[PATH_MAX], stem[PATH_MAX], name[PATH_MAX + 16];
	char body[PATH_MAX + 64], *dot;
	size_t length;
	int off = !strcmp(command, "verify-off"), menu;
	const char *wire = off ? "verify" : command;
	struct req_ctx ctx;

	snprintf(copy, sizeof(copy), "%s", path);
	snprintf(stem, sizeof(stem), "%s", basename(copy));
	if ((dot = strrchr(stem, '.')))
		*dot = '\0';
	menu = !strncmp(stem, "menubar-status-", 15);
	snprintf(name, sizeof(name),
	         menu ? "org.makde.menu.%s.%d" : "org.makde.%s", stem,
	         getpid());
	length = strlen(wire) + 1;
	memcpy(body, wire, length);
	if (argument && (*argument || menu)) {
		memcpy(body + length, argument, strlen(argument) + 1);
		length += strlen(argument) + 1;
	}
	ctx.service =
		CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	ctx.data = CFDataCreate(NULL, (const UInt8 *)body, (CFIndex)length);
	ctx.done = dispatch_semaphore_create(0);
	ctx.off = off;
	ctx.menu = menu;
	ctx.passed = 0;
	dispatch_async_f(
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), &ctx,
		request_worker);
	while (dispatch_semaphore_wait(ctx.done, DISPATCH_TIME_NOW))
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.002, true);
	dispatch_release(ctx.done);
	CFRelease(ctx.data);
	CFRelease(ctx.service);
	return ctx.passed;
}

/* --- Absorbed server-unload (menubar_run) mode --- */

struct mb_bg_ctx {
	const char *image;
	const char *report;
	int cycle;
	dispatch_semaphore_t done;
};

static void
mb_reject_styling(MenubarRun run, const char *report)
{
	static const char *const commands[] = { "set", "verify" };
	char actual[256], expected[256];
	size_t i;

	for (i = 0; i < TEST_LEN(commands); i++) {
		CHECKF(run(commands[i], ".", report) == 1,
		       "FAIL: runtime accepted native styling command %s",
		       commands[i]);
		snprintf(expected, sizeof(expected),
		         "ERROR: Unknown command: %s\n", commands[i]);
		test_read_buf(report, actual, sizeof(actual));
		CHECKF(!strcmp(actual, expected),
		       "FAIL: styling command %s: %s", commands[i], actual);
	}
	CHECKF(!run("style-status", ".", report), "FAIL: style-status failed");
	test_read_buf(report, actual, sizeof(actual));
	CHECKF(strstr(actual, "PASS: native menu-bar style native (0/5 hooks"),
	       "FAIL: unexpected style-status: %s", actual);
	CHECKF(!run("style-restore", ".", report),
	       "FAIL: style-restore failed");
	test_read_buf(report, actual, sizeof(actual));
	CHECKF(strstr(actual, "PASS: native menu-bar style native (0/5 hooks"),
	       "FAIL: unexpected style-restore: %s", actual);
	CHECKF(run("style-set bad", ".", report) == 1,
	       "FAIL: accepted invalid style-set");
	test_read_buf(report, actual, sizeof(actual));
	CHECKF(!strncmp(actual, "ERROR:", 6),
	       "FAIL: unexpected invalid style-set report: %s", actual);
}

static void
mb_resident_rearm_worker(void *arg)
{
	struct mb_bg_ctx *ctx = arg;
	void *handle = dlopen(ctx->image, RTLD_NOW | RTLD_LOCAL);
	MenubarRun run =
		handle ? (MenubarRun)dlsym(handle, "menubar_run") : NULL;
	Call rearm = handle ? (Call)dlsym(handle, "mkd_menubar_rearm") : NULL;

	CHECK(handle && run && rearm);
	CHECK(!strcmp(rearm("rearm", ""), "PASS\n"));
	CHECKF(!run("retire", ".", ctx->report),
	       "FAIL: WindowServer runtime retirement refused");
	dispatch_semaphore_signal(ctx->done);
}

static int
run_menubar_unload(const char *path, int resident, double delay_s, int idx)
{
	char report[PATH_MAX];
	double res_wait = delay_s * 1.2 + 0.02;
	double unmap_wait = delay_s < 0.25 ? 1.0 : delay_s * 2.0;
	int cycle, i;

	CHECK(snprintf(report, sizeof(report), "%s/server-report-%d", fixture,
	               idx < 0 ? 0 : idx) < (int)sizeof(report));
	for (cycle = 0; cycle < 2; cycle++) {
		if (resident && cycle > 0) {
			struct mb_bg_ctx ctx;

			ctx.image = path;
			ctx.report = report;
			ctx.cycle = cycle;
			ctx.done = dispatch_semaphore_create(0);
			dispatch_async_f(dispatch_get_global_queue(
						 QOS_CLASS_USER_INITIATED, 0),
			                 &ctx, mb_resident_rearm_worker);
			while (dispatch_semaphore_wait(ctx.done,
			                               DISPATCH_TIME_NOW))
				test_pump_runloop_until(NULL, NULL, 0.002);
			dispatch_release(ctx.done);
		} else {
			void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
			MenubarRun run =
				handle ? (MenubarRun)dlsym(handle,
				                           "menubar_run") :
					 NULL;

			CHECKF(run != NULL, "load: %s", dlerror());
			if (resident && !cycle)
				for (i = 0; i < 8; i++)
					CHECK(dlopen(path,
					             RTLD_NOW | RTLD_NOLOAD));
			if (!cycle)
				mb_reject_styling(run, report);
			CHECKF(!run("retire", ".", report),
			       "FAIL: WindowServer runtime retirement "
			       "refused");
		}
		if (resident) {
			test_pump_runloop_until(NULL, NULL, res_wait);
			CHECKF(mapped(path),
			       "FAIL: resident WindowServer fixture unmapped");
		} else {
			test_pump_runloop_until(is_unmapped, (void *)path,
			                        unmap_wait);
			CHECKF(!mapped(path),
			       "FAIL: retired WindowServer runtime remains "
			       "mapped");
		}
	}
	puts(resident ? "PASS: resident WindowServer runtime re-arms its "
	                "request channel across two retirements" :
	                "PASS: WindowServer runtime drains its request source "
	                "and unloads across two reloads");
	return 0;
}

static void
stage_dylib(const char *dylib_path, int idx, char *path, size_t cap,
            char *label, size_t lcap)
{
	char source[PATH_MAX], basecopy[PATH_MAX], *base, *dot;

	CHECK(realpath(dylib_path, source) != NULL);
	snprintf(basecopy, sizeof(basecopy), "%s", source);
	base = basename(basecopy);
	CHECK(snprintf(label, lcap, "%s", base) < (int)lcap);
	if ((dot = strrchr(base, '.')))
		*dot = '\0';
	if (idx >= 0)
		CHECK(snprintf(path, cap, "%s/%s-fixture-%d-%d.dylib", fixture,
		               base, getpid(), idx) < (int)cap);
	else
		CHECK(snprintf(path, cap, "%s/%s-fixture-%d.dylib", fixture,
		               base, getpid()) < (int)cap);
	CHECK(copyfile(source, path, NULL, COPYFILE_ALL) == 0);
}

static void
check_runloop_modes_intact(void)
{
	static const char *const modes[2] = { "NSEventTrackingRunLoopMode",
	                                      "NSModalPanelRunLoopMode" };
	CFRunLoopRef rl = CFRunLoopGetMain();
	CFArrayRef all = CFRunLoopCopyAllModes(rl);
	CFRunLoopTimerRef t;
	CFIndex mi, mn;

	CHECK(all);
	for (mi = 0, mn = CFArrayGetCount(all); mi < mn; mi++) {
		CFStringRef mode = CFArrayGetValueAtIndex(all, mi);
		CFRetain(mode);
		CHECK(CFStringGetLength(mode) > 0);
		CFRelease(mode);
	}
	CFRelease(all);
	t = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + 60.0, 0, 0,
	                         0, noop_timer_cb, NULL);
	CHECK(t);
	CFRunLoopAddTimer(rl, t, kCFRunLoopCommonModes);
	for (mi = 0; mi < 2; mi++) {
		CFStringRef m = CFStringCreateWithCString(
			NULL, modes[mi], kCFStringEncodingUTF8);
		CHECK(m);
		CFRunLoopAddTimer(rl, t, m);
		CFRelease(m);
	}
	CFRunLoopTimerInvalidate(t);
	CFRelease(t);
}

static void
drain_mark(void *ctx)
{
	*(int *)ctx = 1;
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static void
drain_main_queue(void)
{
	int pass;

	for (pass = 0; pass < 3; pass++) {
		int done = 0;

		dispatch_async_f(dispatch_get_main_queue(), &done, drain_mark);
		while (!done)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.002, true);
	}
}

static int
run_one(const char *dylib_path, const char *entry, const char *restore,
        const char *argument, int resident, int idx, double delay_s,
        id close_btn)
{
	char path[PATH_MAX], label[PATH_MAX], status_cfg[PATH_MAX];
	double grace_wait = delay_s + 0.015;
	double res_wait = delay_s * 2.0 + 0.04;
	double unmap_wait = delay_s < 0.25 ? 1.0 : delay_s * 2.0;
	id statusItem = nil, bar = nil;
	Class tracker, factory;
	void *image;
	unsigned i, cycle;

	stage_dylib(dylib_path, idx, path, sizeof(path), label, sizeof(label));
	if (!strcmp(entry, "menubar_run"))
		return run_menubar_unload(path, resident, delay_s, idx);

	if (!argument)
		argument = "";
	if (!strcmp(entry, "mkd_menubar_status_call") &&
	    (!*argument || !strcmp(argument, "auto") ||
	     !strcmp(argument, "tests/status-unload"))) {
		CHECK(snprintf(status_cfg, sizeof(status_cfg),
		               "%s/status-cfg-%d", fixture,
		               idx < 0 ? 0 : idx) < (int)sizeof(status_cfg));
		test_write_textf(status_cfg, "bar.json",
		                 "{\"integrated\": true, \"thickness\": 48, "
		                 "\"customViews\": true}\n");
		argument = status_cfg;
	}
	if (!strcmp(entry, "mkd_menubar_status_call")) {
		bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
		statusItem =
			MSG1(id, bar, "statusItemWithLength:", double, 22.0);
		CFRetain(statusItem);
		MSG1(void, MSG(id, statusItem, "button"), "setTitle:", id,
		     STR("T"));
		MSG1(void, statusItem, "setVisible:", BOOL, YES);
		test_pump_runloop_until(NULL, NULL, 0.002);
	}

	image = dlopen(path, RTLD_NOW);
	CHECK(image && mapped(path));
	if (resident)
		for (i = 0; i < 8; i++)
			CHECK(dlopen(path, RTLD_NOW | RTLD_NOLOAD));
	if (!strcmp(entry, "idle")) {
		CHECK(request(path, restore, ""));
	} else if (!strcmp(entry, "port")) {
		CHECK(request(path, "set", argument));
		if (!resident) {
			const char *prev_ms = getenv("MKD_UNLOAD_DELAY_MS");
			char saved_ms[32] = "";
			int had_ms = 0;
			double port_grace =
				delay_s < 0.08 ? 0.095 : grace_wait;

			if (prev_ms) {
				snprintf(saved_ms, sizeof(saved_ms), "%s",
				         prev_ms);
				had_ms = 1;
			}
			if (delay_s < 0.08)
				CHECK(setenv("MKD_UNLOAD_DELAY_MS", "80", 1) ==
				      0);
			CHECK(request(path, restore, ""));
			CHECK(request(path, "set", argument));
			if (delay_s < 0.08) {
				if (had_ms)
					CHECK(setenv("MKD_UNLOAD_DELAY_MS",
					             saved_ms, 1) == 0);
				else
					CHECK(unsetenv(
						      "MKD_UNLOAD_DELAY_MS") ==
					      0);
			}
			test_pump_runloop_until(NULL, NULL, port_grace);
			CHECK(mapped(path) && request(path, "verify", "") &&
			      request(path, restore, ""));
		} else {
			CHECK(request(path, restore, ""));
		}
	} else {
		Call call = (Call)dlsym(image, entry);

		CHECK(call && !strncmp(call("set", argument), "PASS", 4));
		if (statusItem)
			CHECK(strstr(call("verify", ""), "hosted=1,") != NULL);
		if (close_btn)
			draw(close_btn);
		CHECK(!strncmp(call(restore, ""), "PASS", 4));
		if (!resident) {
			CHECK(!strncmp(call("set", argument), "PASS", 4));
			test_pump_runloop_until(NULL, NULL, grace_wait);
			CHECK(mapped(path) &&
			      !strncmp(call("verify", ""), "PASS", 4) &&
			      !strncmp(call(restore, ""), "PASS", 4));
		}
	}
	dlclose(image);
	if (resident) {
		for (cycle = 0; cycle < 2; cycle++) {
			test_pump_runloop_until(NULL, NULL, res_wait);
			drain_main_queue();
			CHECK(mapped(path) &&
			      (image = dlopen(path, RTLD_NOW | RTLD_NOLOAD)));
			if (!strcmp(entry, "idle")) {
				CHECK(request(path, "ping", "") &&
				      request(path, restore, ""));
			} else if (!strcmp(entry, "port")) {
				CHECK(request(path, "set", argument) &&
				      request(path, "verify", "") &&
				      request(path, restore, ""));
			} else {
				Call call = (Call)dlsym(image, entry);

				CHECK(call);
				if (!cycle &&
				    !strcmp(entry, "mkd_buttons_call"))
					CHECK(request(path, "ping", ""));
				CHECK(!strncmp(call("set", argument), "PASS",
				               4) &&
				      !strncmp(call("verify", ""), "PASS",
				               4) &&
				      request(path, "verify", "") &&
				      !strncmp(call(restore, ""), "PASS", 4));
			}
			CHECK(dlclose(image) == 0);
		}
		if (statusItem) {
			id btn = MSG(id, statusItem, "button");

			MSG1(void, btn, "setNeedsDisplay:", BOOL, YES);
			draw(btn);
			MSG1(void, bar, "removeStatusItem:", id, statusItem);
			CFRelease(statusItem);
		}
		printf("PASS: %s re-arms twice after resident retirement\n",
		       label);
		return 0;
	}
	test_pump_runloop_until(is_unmapped, path, unmap_wait);
	CHECK(!mapped(path));
	check_runloop_modes_intact();
	if (statusItem) {
		id btn = MSG(id, statusItem, "button");

		CHECK(!leftover("MKDStatusView_"));
		MSG1(void, btn, "setNeedsDisplay:", BOOL, YES);
		draw(btn);
		MSG1(void, bar, "removeStatusItem:", id, statusItem);
		CFRelease(statusItem);
	}
	if (close_btn) {
		MSG1(void, close_btn, "setNeedsDisplay:", BOOL, YES);
		draw(close_btn);
		if ((tracker = leftover("MKDButtonTracker_"))) {
			id owner =
				MSG(id, MSG(id, (id)tracker, "alloc"), "init");

			MSG1(void, owner, "mouseEntered:", id, nil);
			MSG1(void, owner, "mouseExited:", id, nil);
			MSG(void, owner, "release");
		}
		if ((factory = objc_getClass("ISIconFactory"))) {
			id folder, icon;

			folder = MSG2(id, CLS("NSURL"),
			              "fileURLWithPath:isDirectory:", id,
			              NSTemporaryDirectory(), BOOL, YES);
			icon = MSG1(id, MSG(id, (id)factory, "alloc"),
			            "initWithURL:", id, folder);
			CHECK(icon);
			MSG(void, icon, "release");
		}
	}
	printf("PASS: %s unloads after %s and its owner keeps working\n",
	       label, restore);
	return 0;
}

static int
run_status_with_channel(const char *channel, int resident, int idx,
                        double delay_s, id close_btn)
{
	const char *prev = getenv("MKD_PANEL_CHANNEL");
	char saved[128];
	int had_prev = 0, rc;

	if (prev) {
		CHECK(snprintf(saved, sizeof(saved), "%s", prev) <
		      (int)sizeof(saved));
		had_prev = 1;
	}
	CHECK(setenv("MKD_PANEL_CHANNEL", channel, 1) == 0);
	rc = run_one("build/menubar-status.dylib", "mkd_menubar_status_call",
	             "restore", "auto", resident, idx, delay_s, close_btn);
	if (had_prev)
		CHECK(setenv("MKD_PANEL_CHANNEL", saved, 1) == 0);
	else
		CHECK(unsetenv("MKD_PANEL_CHANNEL") == 0);
	return rc;
}

static int
run_batch_cf(void)
{
	double delay_s;
	int idx = 0;

	run_unload_fence();
	delay_s = (double)unload_delay_ms() / 1000.0;
	CHECK(!run_one("build/menubar.dylib", "menubar_run", "", "", 0, idx++,
	               delay_s, nil));
	CHECK(!run_one("build/dock-tile.dylib", "idle", "release", "", 0,
	               idx++, delay_s, nil));
	CHECK(!run_one("build/dock-background.dylib", "idle", "release", "", 0,
	               idx++, delay_s, nil));
	CHECK(!run_one("build/menubar.dylib", "menubar_run", "", "", 1, idx++,
	               delay_s, nil));
	CHECK(!run_one("build/dock-tile.dylib", "idle", "release", "", 1,
	               idx++, delay_s, nil));
	CHECK(!run_one("build/dock-background.dylib", "idle", "release", "", 1,
	               idx++, delay_s, nil));
	return 0;
}

static int
run_batch_appkit(int resident)
{
	char cwd[PATH_MAX];
	double delay_s = (double)unload_delay_ms() / 1000.0;
	id window, close_btn;
	int idx = 0;

	CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
	test_app_init(0);
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, 200, 120), unsigned long,
	              1UL | 2UL | 4UL, unsigned long, 2UL, BOOL, YES);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	close_btn =
		MSG1(id, window, "standardWindowButton:", unsigned long, 0UL);

	CHECK(!run_status_with_channel(resident ? "unload-status-res" :
	                                          "unload-status",
	                               resident, idx++, delay_s, close_btn));
	CHECK(!run_one("build/window-buttons.dylib", "mkd_buttons_call",
	               "restore", "build/assets/buttons", resident, idx++,
	               delay_s, close_btn));
	CHECK(!run_one("build/window-buttons.dylib", "mkd_buttons_call",
	               "release", "build/assets/buttons", resident, idx++,
	               delay_s, close_btn));
	CHECK(!run_one("build/finder-preview.dylib", "port", "restore", cwd,
	               resident, idx++, delay_s, close_btn));
	CHECK(!run_one("build/finder-preview.dylib", "port", "release", cwd,
	               resident, idx++, delay_s, close_btn));

	MSG(void, window, "close");
	MSG(void, window, "release");
	return 0;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	int rc;

	test_mkdtemp(fixture, sizeof(fixture), "mkd-unload");
	owned = 1;
	CHECK(atexit(cleanup) == 0);

	if (argc == 2 && !strcmp(argv[1], "--batch-cf")) {
		rc = run_batch_cf();
	} else if (argc == 2 && !strcmp(argv[1], "--batch-appkit-nonres")) {
		rc = run_batch_appkit(0);
	} else if (argc == 2 && !strcmp(argv[1], "--batch-appkit-res")) {
		rc = run_batch_appkit(1);
	} else {
		fputs("usage: runtime-unload-test --batch-cf | "
		      "--batch-appkit-nonres | --batch-appkit-res\n",
		      stderr);
		rc = 2;
	}
	objc_autoreleasePoolPop(pool);
	return rc;
}
