#ifndef MKD_TESTS_HELPERS_H
#define MKD_TESTS_HELPERS_H

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__OBJC__) && defined(TEST_APPKIT)
#import <AppKit/AppKit.h>
#elif defined(__OBJC__) && defined(TEST_FOUNDATION)
#import <Foundation/Foundation.h>
#endif

static inline void
test_failf(const char *file, int line, const char *fmt, ...)
{
	va_list ap;

	fprintf(stderr, "%s:%d: ", file, line);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}
static inline void
test_check_line(int ok, const char *file, int line, const char *expr)
{
	if (!ok)
		test_failf(file, line, "failed %s", expr);
}
#define TEST_H_ASSERT_(e) test_check_line(!!(e), __FILE__, __LINE__, #e)
#ifndef CHECK
#define CHECK(e) TEST_H_ASSERT_(e)
#endif
#ifndef CHECKF
#define CHECKF(e, ...)                                               \
        do {                                                         \
                if (!(e))                                            \
                        test_failf(__FILE__, __LINE__, __VA_ARGS__); \
        } while (0)
#endif
#ifndef REQUIRE
#define REQUIRE(e, msg) CHECKF((e), "%s", (msg))
#endif
#ifndef TEST_LEN
#define TEST_LEN(a) (sizeof(a) / sizeof((a)[0]))
#endif

static inline int *
check_counts_(void)
{
	static int counts[2];

	return counts;
}

static inline void
check_section(const char *name)
{
	printf("\n== %s\n", name);
}

static inline void
check_that(int ok, const char *description)
{
	int *c = check_counts_();

	printf("  %s  %s\n", ok ? "PASS" : "FAIL", description);
	c[ok ? 0 : 1]++;
}

static inline void
check_equal_ull(unsigned long long actual, unsigned long long expected,
                const char *description)
{
	int ok = actual == expected;

	check_that(ok, description);
	if (!ok)
		printf("        got %llu, expected %llu\n", actual, expected);
}

static inline int
check_finish(const char *suite)
{
	int *c = check_counts_();

	printf("\n%s: %d passed, %d failed\n", suite, c[0], c[1]);
	return c[1] ? 1 : 0;
}

static inline char *test_vaprintf(const char *fmt, va_list ap) {
	va_list copy;
	int n;
	char *buf;
	va_copy(copy, ap); n = vsnprintf(NULL, 0, fmt, copy); va_end(copy);
	TEST_H_ASSERT_(n >= 0);
	buf = (char *)malloc((size_t)n + 1);
	TEST_H_ASSERT_(buf != NULL);
	vsnprintf(buf, (size_t)n + 1, fmt, ap);
	return buf;
}
static inline char *test_aprintf(const char *fmt, ...) {
	va_list ap; char *buf;
	va_start(ap, fmt); buf = test_vaprintf(fmt, ap); va_end(ap);
	return buf;
}

static inline void test_mkdir_p(const char *path) {
	char tmp[PATH_MAX], *p;
	size_t len = strlen(path);
	TEST_H_ASSERT_(len > 0 && len < sizeof(tmp));
	memcpy(tmp, path, len + 1);
	for (p = tmp + 1; *p; p++) {
		if (*p != '/') continue;
		*p = '\0'; TEST_H_ASSERT_(mkdir(tmp, 0755) == 0 || errno == EEXIST); *p = '/';
	}
	TEST_H_ASSERT_(mkdir(tmp, 0755) == 0 || errno == EEXIST);
}
static inline void test_mkdir_parents(const char *path) {
	const char *slash = strrchr(path, '/');
	char dir[PATH_MAX];
	size_t n;
	if (!slash || slash == path) return;
	n = (size_t)(slash - path);
	TEST_H_ASSERT_(n < sizeof(dir));
	memcpy(dir, path, n); dir[n] = '\0';
	test_mkdir_p(dir);
}
static inline char *test_mkdtemp(char *buf, size_t cap, const char *prefix) {
	TEST_H_ASSERT_(snprintf(buf, cap, "/private/tmp/%s-XXXXXX", prefix) < (int)cap);
	TEST_H_ASSERT_(mkdtemp(buf) != NULL);
	return buf;
}
static inline void test_rmtree(const char *path) {
	struct stat st;
	DIR *dir;
	struct dirent *ent;
	char child[PATH_MAX];
	if (lstat(path, &st) != 0) return;
	if (!S_ISDIR(st.st_mode)) { unlink(path); return; }
	if ((dir = opendir(path))) {
		while ((ent = readdir(dir)) != NULL) {
			if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
			snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
			test_rmtree(child);
		}
		closedir(dir);
	}
	rmdir(path);
}
static inline void test_write_bytes(const char *path, const void *data, size_t len, mode_t mode) {
	int fd;
	const char *p = (const char *)data;
	size_t off = 0;
	test_mkdir_parents(path);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
	TEST_H_ASSERT_(fd >= 0);
	while (off < len) {
		ssize_t n = write(fd, p + off, len - off);
		TEST_H_ASSERT_(n > 0);
		off += (size_t)n;
	}
	TEST_H_ASSERT_(chmod(path, mode) == 0 && close(fd) == 0);
}
static inline void test_write_text(const char *path, const char *text) { test_write_bytes(path, text, strlen(text), 0644); }
static inline void test_write_textf(const char *dir, const char *rel, const char *text) {
	char *p = test_aprintf("%s/%s", dir, rel); test_write_text(p, text); free(p);
}
static inline void test_write_exec(const char *path, const char *text) { test_write_bytes(path, text, strlen(text), 0755); }

static inline char *test_read_alloc(const char *path, size_t *out_len) {
	FILE *f = fopen(path, "rb");
	size_t cap = 4096, len = 0, n;
	char *buf;
	TEST_H_ASSERT_(f != NULL);
	buf = (char *)malloc(cap);
	TEST_H_ASSERT_(buf != NULL);
	while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
		len += n;
		if (cap - len - 1 == 0) { cap *= 2; buf = (char *)realloc(buf, cap); TEST_H_ASSERT_(buf != NULL); }
	}
	TEST_H_ASSERT_(!ferror(f) && fclose(f) == 0);
	buf[len] = '\0';
	if (out_len) *out_len = len;
	return buf;
}
static inline void test_read_buf(const char *path, char *buf, size_t cap) {
	FILE *f; size_t n;
	TEST_H_ASSERT_(cap > 0);
	f = fopen(path, "rb"); TEST_H_ASSERT_(f != NULL);
	n = fread(buf, 1, cap - 1, f);
	TEST_H_ASSERT_(!ferror(f) && fclose(f) == 0);
	buf[n] = '\0';
}
static inline int
test_is_file(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}
static inline int
test_exists(const char *path)
{
	struct stat st;
	return lstat(path, &st) == 0;
}
static inline int test_is_filef(const char *dir, const char *rel) {
	char *p = test_aprintf("%s/%s", dir, rel); int ok = test_is_file(p); free(p); return ok;
}
static inline int test_absentf(const char *dir, const char *rel) {
	char *p = test_aprintf("%s/%s", dir, rel); int ok = access(p, F_OK) < 0; free(p); return ok;
}
static inline void test_symlink_tool(const char *binary, const char *path) {
	test_mkdir_parents(path); TEST_H_ASSERT_(symlink(binary, path) == 0);
}
static inline void
test_symlink_tools(const char *binary, const char *root,
                   const char *const *rels, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		char *p = test_aprintf("%s/%s", root, rels[i]);

		test_symlink_tool(binary, p);
		free(p);
	}
}
static inline int
test_wait_pid(pid_t pid)
{
	int status;
	while (waitpid(pid, &status, 0) < 0)
		TEST_H_ASSERT_(errno == EINTR);
	return WIFEXITED(status) ? WEXITSTATUS(status) :
	                           128 + WTERMSIG(status);
}
static inline void
test_expect_tracef(const char *trace_path, int want, const char *file,
                   int line, const char *fmt, ...)
{
	va_list ap; char *needle, *text;
	va_start(ap, fmt); needle = test_vaprintf(fmt, ap); va_end(ap);
	text = test_read_alloc(trace_path, NULL);
	if ((strstr(text, needle) != NULL) != !!want) {
		fprintf(stderr, "%s:%d: %s trace: %s\n%s", file, line, want ? "missing" : "unexpected", needle, text);
		exit(1);
	}
	free(needle); free(text);
}
#define TEST_EXPECT_TRACE(trace, ...) test_expect_tracef((trace), 1, __FILE__, __LINE__, __VA_ARGS__)
#define TEST_REJECT_TRACE(trace, ...) test_expect_tracef((trace), 0, __FILE__, __LINE__, __VA_ARGS__)

static inline void test_fd_transfer(int fd, void *bytes, size_t size, int writing) {
	while (size) {
		ssize_t count = writing ? write(fd, bytes, size) : read(fd, bytes, size);
		if (count < 0 && errno == EINTR) continue;
		TEST_H_ASSERT_(count > 0);
		bytes = (char *)bytes + count; size -= (size_t)count;
	}
}

#ifdef TEST_MACH
#include <mach/mach.h>

static inline mach_port_t test_mach_alloc_recv(int make_send) {
	mach_port_t port = MACH_PORT_NULL;
	TEST_H_ASSERT_(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port) == KERN_SUCCESS);
	if (make_send)
		TEST_H_ASSERT_(mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS);
	return port;
}
static inline void
test_mach_set_qlimit(mach_port_t port, mach_port_msgcount_t qlimit)
{
	mach_port_limits_t limits = { .mpl_qlimit = qlimit };
	TEST_H_ASSERT_(mach_port_set_attributes(
			       mach_task_self(), port, MACH_PORT_LIMITS_INFO,
			       (mach_port_info_t)&limits,
			       MACH_PORT_LIMITS_INFO_COUNT) == KERN_SUCCESS);
}
#endif

#if defined(TEST_FOUNDATION) || defined(TEST_APPKIT)
#ifdef TEST_APPKIT
static inline int test_server_has_window(long number) {
	CFArrayRef windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
	CFIndex i, n;
	int found = 0;
	TEST_H_ASSERT_(windows != NULL);
	n = CFArrayGetCount(windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef w = (CFDictionaryRef)CFArrayGetValueAtIndex(windows, i);
		CFNumberRef num = (CFNumberRef)CFDictionaryGetValue(w, kCGWindowNumber);
		long val = 0;
		if (num && CFNumberGetValue(num, kCFNumberLongType, &val) && val == number) {
			found = 1;
			break;
		}
	}
	CFRelease(windows);
	return found;
}
#endif
static inline void
test_runloop_signal(void)
{
	CFRunLoopStop(CFRunLoopGetMain());
}
#if defined(__OBJC__)
static inline NSString *test_json_str(id value) {
	NSData *data = [NSJSONSerialization dataWithJSONObject:value options:0 error:nil];
	TEST_H_ASSERT_(data != nil);
	return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
}
static inline void test_write_bar_json(NSString *dir, NSDictionary *cfg) {
	NSString *path = [dir stringByAppendingPathComponent:@"bar.json"];
	TEST_H_ASSERT_([test_json_str(cfg) writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:nil]);
}
static inline NSString *test_mkdtemp_ns(void) {
	NSString *dir = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
	TEST_H_ASSERT_([NSFileManager.defaultManager createDirectoryAtPath:dir
	    withIntermediateDirectories:YES attributes:nil error:nil]);
	return dir;
}
static inline int
test_pump_runloop_until(BOOL (^done)(void), double timeout_s)
{
	CFAbsoluteTime deadline;

	if (!done) {
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, timeout_s, false);
		return 1;
	}
	deadline = CFAbsoluteTimeGetCurrent() + timeout_s;
	while (CFAbsoluteTimeGetCurrent() < deadline) {
		if (done())
			return 1;
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.002, true);
	}
	return done();
}
static inline void
test_pump_runloop_for(double seconds)
{
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, false);
}
static inline int
test_drain_runloop_until(BOOL (^done)(void), double timeout_s)
{
	CFAbsoluteTime deadline;

	if (!done) {
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, timeout_s, false);
		return 1;
	}
	deadline = CFAbsoluteTimeGetCurrent() + timeout_s;
	while (!done()) {
		double rem = deadline - CFAbsoluteTimeGetCurrent();
		CFRunLoopRunResult res;

		if (rem <= 0)
			break;
		res = CFRunLoopRunInMode(kCFRunLoopDefaultMode, rem, true);
		if (res == kCFRunLoopRunFinished)
			usleep(1000);
	}
	return done();
}

#ifdef TEST_APPKIT
static inline void
test_app_init(int finish_launch)
{
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
	if (finish_launch)
		[NSApp finishLaunching];
}
static inline int
test_pump_app_until(BOOL (^done)(void), double timeout_s)
{
	NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:timeout_s];

	while (deadline.timeIntervalSinceNow > 0) {
		NSDate *step;
		NSEvent *ev;

		if (done && done())
			return 1;
		step = [NSDate dateWithTimeIntervalSinceNow:0.002];
		if ([step compare:deadline] == NSOrderedDescending)
			step = deadline;
		ev = [NSApp nextEventMatchingMask:NSEventMaskAny
					untilDate:step
					   inMode:NSDefaultRunLoopMode
					  dequeue:YES];
		if (ev)
			[NSApp sendEvent:ev];
	}
	return done ? done() : 1;
}
static inline void test_pump_app_for(double seconds) { test_pump_app_until(nil, seconds); }
static inline void test_status_set_view(NSStatusItem *item, NSView *view) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	item.view = view;
#pragma clang diagnostic pop
}
static inline NSView *test_status_get_view(NSStatusItem *item) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	return item.view;
#pragma clang diagnostic pop
}
#endif
#else
static inline int
test_pump_runloop_until(int (*done)(void *), void *ctx, double timeout_s)
{
	CFAbsoluteTime deadline;
	if (!done) {
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, timeout_s, false);
		return 1;
	}
	deadline = CFAbsoluteTimeGetCurrent() + timeout_s;
	while (CFAbsoluteTimeGetCurrent() < deadline) {
		if (done(ctx))
			return 1;
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.002, true);
	}
	return done(ctx);
}
static inline void
test_pump_runloop_for(double seconds)
{
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, false);
}
static inline int
test_drain_runloop_until(int (*done)(void *), void *ctx, double timeout_s)
{
	CFAbsoluteTime deadline;

	if (!done) {
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, timeout_s, false);
		return 1;
	}
	deadline = CFAbsoluteTimeGetCurrent() + timeout_s;
	while (!done(ctx)) {
		double rem = deadline - CFAbsoluteTimeGetCurrent();
		CFRunLoopRunResult res;

		if (rem <= 0)
			break;
		res = CFRunLoopRunInMode(kCFRunLoopDefaultMode, rem, true);
		if (res == kCFRunLoopRunFinished)
			usleep(1000);
	}
	return done(ctx);
}

#ifdef TEST_APPKIT
static inline void
test_app_init(int finish_launch)
{
	id app = ((id (*)(id, SEL))objc_msgSend)(
		(id)objc_getClass("NSApplication"),
		sel_registerName("sharedApplication"));

	((BOOL (*)(id, SEL, long))objc_msgSend)(
		app, sel_registerName("setActivationPolicy:"), 2);
	if (finish_launch)
		((void (*)(id, SEL))objc_msgSend)(
			app, sel_registerName("finishLaunching"));
}
static inline int
test_pump_app_until(int (*done)(void *), void *ctx, double timeout_s)
{
	id app = ((id (*)(id, SEL))objc_msgSend)(
		(id)objc_getClass("NSApplication"),
		sel_registerName("sharedApplication"));
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + timeout_s;

	while (CFAbsoluteTimeGetCurrent() < deadline) {
		double rem;
		id step, ev;

		if (done && done(ctx))
			return 1;
		rem = deadline - CFAbsoluteTimeGetCurrent();
		if (rem > 0.002)
			rem = 0.002;
		if (rem < 0)
			rem = 0;
		step = ((id (*)(id, SEL, double))objc_msgSend)(
			(id)objc_getClass("NSDate"),
			sel_registerName("dateWithTimeIntervalSinceNow:"),
			rem);
		ev = ((id (*)(id, SEL, unsigned long, id, id,
		              BOOL))objc_msgSend)(
			app,
			sel_registerName(
				"nextEventMatchingMask:untilDate:inMode:"
				"dequeue:"),
			~0UL, step, (id)kCFRunLoopDefaultMode, YES);
		if (ev)
			((void (*)(id, SEL, id))objc_msgSend)(
				app, sel_registerName("sendEvent:"), ev);
	}
	return done ? done(ctx) : 1;
}
static inline void
test_pump_app_for(double seconds)
{
	test_pump_app_until(NULL, NULL, seconds);
}
#endif
#endif
#endif

#ifdef MKD_MENUBAR_CONTRACTS_SUITE
extern int test_menubar_fade(void);
extern int test_menubar_control_port(void);
extern int test_menubar_control_port_serve(void);
extern int test_owner_record(void);
extern int test_binary_contract(const char *nc_path);
#define MKD_SUITE_ENTRY(name) int name(void)
#define MKD_SUITE_DISPATCH_SERVE(argc, argv)                      \
        do {                                                      \
                if ((argc) == 2 && !strcmp((argv)[1], "serve"))   \
                        return test_menubar_control_port_serve(); \
        } while (0)
#define MKD_RUN_CONTRACTS_SUITE(argc, argv)                                   \
        do {                                                                  \
                CHECK(test_menubar_fade() == 0);                              \
                CHECK(test_menubar_control_port() == 0);                      \
                CHECK(test_owner_record() == 0);                              \
                CHECK(test_binary_contract((argc) >= 2 ? (argv)[1] : NULL) == \
                      0);                                                     \
                puts("PASS: consolidated menubar contracts suite");           \
        } while (0)
#define MKD_CONTROL_PORT_MAIN(client_fn, serve_fn) \
        int test_menubar_control_port(void)        \
        {                                          \
                return client_fn();                \
        }
#define MKD_BINARY_CONTRACT_MAIN(fn)            \
        int test_binary_contract(const char *p) \
        {                                       \
                return fn(p);                   \
        }
#define MKD_OWNER_RECORD_MAIN(fn)   \
        int test_owner_record(void) \
        {                           \
                return fn();        \
        }
#else
#define MKD_SUITE_ENTRY(name) int main(void)
#define MKD_SUITE_DISPATCH_SERVE(argc, argv) ((void)0)
#define MKD_RUN_CONTRACTS_SUITE(argc, argv) ((void)0)
#define MKD_CONTROL_PORT_MAIN(client_fn, serve_fn)          \
        int main(int argc, char **argv)                     \
        {                                                   \
                if (argc == 2 && !strcmp(argv[1], "serve")) \
                        return serve_fn();                  \
                CHECK(argc == 1);                           \
                return client_fn();                         \
        }
#define MKD_BINARY_CONTRACT_MAIN(fn)                   \
        int main(int argc, char **argv)                \
        {                                              \
                return fn(argc == 2 ? argv[1] : NULL); \
        }
#define MKD_OWNER_RECORD_MAIN(fn)                                            \
        int main(int argc, char **argv)                                      \
        {                                                                    \
                if (argc == 2 && !strcmp(argv[1], "--owner-zombie-child")) { \
                        char b;                                              \
                        (void)read(0, &b, 1);                                \
                        _exit(0);                                            \
                }                                                            \
                return fn();                                                 \
        }
#endif

#endif
