#ifndef MAK4_TESTS_HELPERS_H
#define MAK4_TESTS_HELPERS_H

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
#define CHECKF(e, ...) do { \
	if (!(e)) \
		test_failf(__FILE__, __LINE__, __VA_ARGS__); \
} while (0)
#endif

#ifndef REQUIRE
#define REQUIRE(e, msg) CHECKF((e), "%s", (msg))
#endif

#ifndef TEST_LEN
#define TEST_LEN(a) (sizeof(a) / sizeof((a)[0]))
#endif

static inline char *
test_vaprintf(const char *fmt, va_list ap)
{
	va_list copy;
	int n;
	char *buf;

	va_copy(copy, ap);
	n = vsnprintf(NULL, 0, fmt, copy);
	va_end(copy);
	TEST_H_ASSERT_(n >= 0);
	buf = (char *)malloc((size_t)n + 1);
	TEST_H_ASSERT_(buf != NULL);
	vsnprintf(buf, (size_t)n + 1, fmt, ap);
	return buf;
}

static inline char *
test_aprintf(const char *fmt, ...)
{
	va_list ap;
	char *buf;

	va_start(ap, fmt);
	buf = test_vaprintf(fmt, ap);
	va_end(ap);
	return buf;
}

static inline void
test_mkdir_p(const char *path)
{
	char tmp[PATH_MAX];
	char *p;
	size_t len;

	len = strlen(path);
	TEST_H_ASSERT_(len > 0 && len < sizeof(tmp));
	memcpy(tmp, path, len + 1);
	for (p = tmp + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		TEST_H_ASSERT_(mkdir(tmp, 0755) == 0 || errno == EEXIST);
		*p = '/';
	}
	TEST_H_ASSERT_(mkdir(tmp, 0755) == 0 || errno == EEXIST);
}

static inline void
test_mkdir_parents(const char *path)
{
	const char *slash = strrchr(path, '/');
	char dir[PATH_MAX];
	size_t n;

	if (!slash || slash == path)
		return;
	n = (size_t)(slash - path);
	TEST_H_ASSERT_(n < sizeof(dir));
	memcpy(dir, path, n);
	dir[n] = '\0';
	test_mkdir_p(dir);
}

static inline char *
test_mkdtemp(char *buf, size_t cap, const char *prefix)
{
	TEST_H_ASSERT_(snprintf(buf, cap, "/private/tmp/%s-XXXXXX", prefix) < (int)cap);
	TEST_H_ASSERT_(mkdtemp(buf) != NULL);
	return buf;
}

static inline void
test_rmtree(const char *path)
{
	struct stat st;
	DIR *dir;
	struct dirent *ent;
	char child[PATH_MAX];

	if (lstat(path, &st) != 0)
		return;
	if (!S_ISDIR(st.st_mode)) {
		unlink(path);
		return;
	}
	dir = opendir(path);
	if (dir) {
		while ((ent = readdir(dir)) != NULL) {
			if (!strcmp(ent->d_name, ".") ||
			    !strcmp(ent->d_name, ".."))
				continue;
			snprintf(child, sizeof(child), "%s/%s", path,
			         ent->d_name);
			test_rmtree(child);
		}
		closedir(dir);
	}
	rmdir(path);
}

static inline void
test_write_bytes(const char *path, const void *data, size_t len, mode_t mode)
{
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
	TEST_H_ASSERT_(chmod(path, mode) == 0);
	TEST_H_ASSERT_(close(fd) == 0);
}

static inline void
test_write_text(const char *path, const char *text)
{
	test_write_bytes(path, text, strlen(text), 0644);
}

static inline void
test_write_textf(const char *dir, const char *rel, const char *text)
{
	char *p = test_aprintf("%s/%s", dir, rel);

	test_write_text(p, text);
	free(p);
}

static inline void
test_write_exec(const char *path, const char *text)
{
	test_write_bytes(path, text, strlen(text), 0755);
}

static inline char *
test_read_alloc(const char *path, size_t *out_len)
{
	FILE *f;
	size_t cap = 4096, len = 0, n;
	char *buf;

	f = fopen(path, "rb");
	TEST_H_ASSERT_(f != NULL);
	buf = (char *)malloc(cap);
	TEST_H_ASSERT_(buf != NULL);
	while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
		len += n;
		if (cap - len - 1 == 0) {
			cap *= 2;
			buf = (char *)realloc(buf, cap);
			TEST_H_ASSERT_(buf != NULL);
		}
	}
	TEST_H_ASSERT_(!ferror(f));
	TEST_H_ASSERT_(fclose(f) == 0);
	buf[len] = '\0';
	if (out_len)
		*out_len = len;
	return buf;
}

static inline void
test_read_buf(const char *path, char *buf, size_t cap)
{
	FILE *f;
	size_t n;

	TEST_H_ASSERT_(cap > 0);
	f = fopen(path, "rb");
	TEST_H_ASSERT_(f != NULL);
	n = fread(buf, 1, cap - 1, f);
	TEST_H_ASSERT_(!ferror(f));
	TEST_H_ASSERT_(fclose(f) == 0);
	buf[n] = '\0';
}

static inline int
test_is_file(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static inline int
test_is_dir(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static inline int
test_exists(const char *path)
{
	struct stat st;

	return lstat(path, &st) == 0;
}

static inline int
test_is_filef(const char *dir, const char *rel)
{
	char *p = test_aprintf("%s/%s", dir, rel);
	int ok = test_is_file(p);

	free(p);
	return ok;
}

static inline int
test_absentf(const char *dir, const char *rel)
{
	char *p = test_aprintf("%s/%s", dir, rel);
	int ok = access(p, F_OK) < 0;

	free(p);
	return ok;
}

static inline void
test_symlink_tool(const char *binary, const char *path)
{
	test_mkdir_parents(path);
	TEST_H_ASSERT_(symlink(binary, path) == 0);
}

static inline void
test_symlink_tools(const char *binary, const char *root,
    const char *const *rels, size_t n)
{
	size_t i;
	char *p;

	for (i = 0; i < n; i++) {
		p = test_aprintf("%s/%s", root, rels[i]);
		test_symlink_tool(binary, p);
		free(p);
	}
}

static inline void
test_readlink_str(const char *path, char *buf, size_t cap)
{
	ssize_t n = readlink(path, buf, cap - 1);

	TEST_H_ASSERT_(n > 0 && (size_t)n < cap);
	buf[n] = '\0';
}

static inline void
test_silence_fd(int fd)
{
	int devnull = open("/dev/null", O_WRONLY);

	TEST_H_ASSERT_(devnull >= 0);
	TEST_H_ASSERT_(dup2(devnull, fd) >= 0);
	close(devnull);
}

static inline int
test_wait_pid(pid_t pid)
{
	int status;

	while (waitpid(pid, &status, 0) < 0)
		TEST_H_ASSERT_(errno == EINTR);
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return 128 + WTERMSIG(status);
}

static inline int
test_run_fn(int (*fn)(void *), void *ctx, int quiet_stderr)
{
	pid_t pid = fork();

	TEST_H_ASSERT_(pid >= 0);
	if (!pid) {
		if (quiet_stderr)
			test_silence_fd(STDERR_FILENO);
		_exit(fn(ctx));
	}
	return test_wait_pid(pid);
}

static inline void
test_expect_tracef(const char *trace_path, int want, const char *file, int line,
    const char *fmt, ...)
{
	va_list ap;
	char *needle;
	char *text;

	va_start(ap, fmt);
	needle = test_vaprintf(fmt, ap);
	va_end(ap);
	text = test_read_alloc(trace_path, NULL);
	if ((strstr(text, needle) != NULL) != !!want) {
		fprintf(stderr, "%s:%d: %s trace: %s\n%s", file, line,
		    want ? "missing" : "unexpected", needle, text);
		exit(1);
	}
	free(needle);
	free(text);
}

#define TEST_EXPECT_TRACE(trace, ...) \
	test_expect_tracef((trace), 1, __FILE__, __LINE__, __VA_ARGS__)
#define TEST_REJECT_TRACE(trace, ...) \
	test_expect_tracef((trace), 0, __FILE__, __LINE__, __VA_ARGS__)

static inline void
test_fd_transfer(int fd, void *bytes, size_t size, int writing)
{
	ssize_t count;

	while (size) {
		count = writing ? write(fd, bytes, size) : read(fd, bytes, size);
		if (count < 0 && errno == EINTR)
			continue;
		TEST_H_ASSERT_(count > 0);
		bytes = (char *)bytes + count;
		size -= (size_t)count;
	}
}

#ifdef TEST_MACH
#include <mach/mach.h>

static inline mach_port_t
test_mach_alloc_recv(int make_send)
{
	mach_port_t port = MACH_PORT_NULL;

	TEST_H_ASSERT_(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &port) == KERN_SUCCESS);
	if (make_send)
		TEST_H_ASSERT_(mach_port_insert_right(mach_task_self(), port, port,
		    MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS);
	return port;
}

static inline void
test_mach_set_qlimit(mach_port_t port, mach_port_msgcount_t qlimit)
{
	mach_port_limits_t limits;

	limits.mpl_qlimit = qlimit;
	TEST_H_ASSERT_(mach_port_set_attributes(mach_task_self(), port,
	    MACH_PORT_LIMITS_INFO, (mach_port_info_t)&limits,
	    MACH_PORT_LIMITS_INFO_COUNT) == KERN_SUCCESS);
}

static inline kern_return_t
test_mach_rpc(mach_port_t service, const void *req,
    mach_msg_size_t req_size, void *rep, mach_msg_size_t rep_cap,
    mach_msg_timeout_t timeout_ms)
{
	mach_port_t reply = test_mach_alloc_recv(0);
	mach_msg_header_t *hdr = (mach_msg_header_t *)rep;
	mach_msg_bits_t complex_bit;
	kern_return_t kr;

	TEST_H_ASSERT_(rep_cap >= req_size);
	if (req != rep)
		memcpy(rep, req, req_size);
	complex_bit = hdr->msgh_bits & MACH_MSGH_BITS_COMPLEX;
	hdr->msgh_bits = complex_bit |
	    MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
	hdr->msgh_remote_port = service;
	hdr->msgh_local_port = reply;
	hdr->msgh_size = req_size;
	kr = mach_msg(hdr, MACH_SEND_MSG | MACH_RCV_MSG | MACH_RCV_TIMEOUT,
	    req_size, rep_cap, reply, timeout_ms, MACH_PORT_NULL);
	mach_port_mod_refs(mach_task_self(), reply, MACH_PORT_RIGHT_RECEIVE, -1);
	return kr;
}
#endif

#if defined(__OBJC__) && (defined(TEST_FOUNDATION) || defined(TEST_APPKIT))
#ifdef TEST_APPKIT
#import <AppKit/AppKit.h>
#else
#import <Foundation/Foundation.h>
#endif

static inline NSString *
test_json_str(id value)
{
	NSData *data = [NSJSONSerialization dataWithJSONObject:value
	    options:0 error:nil];

	TEST_H_ASSERT_(data != nil);
	return [[NSString alloc] initWithData:data
	    encoding:NSUTF8StringEncoding];
}

static inline void
test_write_bar_json(NSString *dir, NSDictionary *cfg)
{
	NSString *path = [dir stringByAppendingPathComponent:@"bar.json"];

	TEST_H_ASSERT_([test_json_str(cfg) writeToFile:path atomically:YES
	    encoding:NSUTF8StringEncoding error:nil]);
}

static inline NSString *
test_mkdtemp_ns(void)
{
	NSString *dir = [NSTemporaryDirectory()
	    stringByAppendingPathComponent:NSUUID.UUID.UUIDString];

	TEST_H_ASSERT_([NSFileManager.defaultManager createDirectoryAtPath:dir
	    withIntermediateDirectories:YES attributes:nil error:nil]);
	return dir;
}

static inline int
test_drain_main_queue(double timeout_s)
{
	__block BOOL drained = NO;
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + timeout_s;

	dispatch_async(dispatch_get_main_queue(), ^{ drained = YES; });
	while (!drained && CFAbsoluteTimeGetCurrent() < deadline)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
	return drained;
}

static inline int
test_pump_runloop_until(BOOL (^done)(void), double timeout_s)
{
	NSDate *deadline;

	if (!done) {
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, timeout_s, false);
		return 1;
	}
	deadline = [NSDate dateWithTimeIntervalSinceNow:timeout_s];
	while (deadline.timeIntervalSinceNow > 0) {
		if (done())
			return 1;
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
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
	NSDate *step;
	NSEvent *ev;

	while (deadline.timeIntervalSinceNow > 0) {
		if (done && done())
			return 1;
		step = [NSDate dateWithTimeIntervalSinceNow:0.02];
		if ([step compare:deadline] == NSOrderedDescending)
			step = deadline;
		ev = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:step
		    inMode:NSDefaultRunLoopMode dequeue:YES];
		if (ev)
			[NSApp sendEvent:ev];
	}
	return done ? done() : 1;
}

static inline void
test_pump_app_for(double seconds)
{
	test_pump_app_until(nil, seconds);
}

static inline int
test_server_has_window(NSInteger number)
{
	NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll, kCGNullWindowID));
	NSUInteger i;

	TEST_H_ASSERT_(windows != nil);
	for (i = 0; i < windows.count; i++)
		if ([windows[i][(id)kCGWindowNumber] integerValue] == number)
			return 1;
	return 0;
}

static inline void
test_status_set_view(NSStatusItem *item, NSView *view)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	item.view = view;
#pragma clang diagnostic pop
}

static inline NSView *
test_status_get_view(NSStatusItem *item)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	return item.view;
#pragma clang diagnostic pop
}
#endif
#endif

#endif
