/* Native app-wide controller. No shell subprocess per app, and no idle polling. */
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <copyfile.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../digest.h"
#include "../inject/api.h"
#include "../menubar/owner-record.h"
#include "../objc.h"

extern char *sandbox_extension_issue_file(const char *, const char *, unsigned);
extern id NSTemporaryDirectory(void);
extern BOOL NSApplicationLoad(void);

static void
init_appkit(void)
{
	(void)NSApplicationLoad();
}

static void
ensure_appkit(void)
{
	static pthread_once_t once = PTHREAD_ONCE_INIT;
	pthread_once(&once, init_appkit);
}

struct str_buf {
	char *data;
	size_t len, cap;
};

struct app_item {
	pid_t pid;
	char *name;
	char *reply;
	int ok;
};

static char library[PATH_MAX], library_stem[256], assets[PATH_MAX];
static char state_dir[PATH_MAX];
static char *library_token, *assets_token;
static dispatch_queue_t work_queue;
static pthread_mutex_t token_lock = PTHREAD_MUTEX_INITIALIZER;
static pid_t *seen_pids;
static size_t seen_count;

static void
buf_append(struct str_buf *b, const char *s, size_t n)
{
	char *grown;

	if (!n)
		return;
	if (b->len + n + 1 > b->cap) {
		size_t next = b->cap ? b->cap * 2 : 256;
		while (next < b->len + n + 1)
			next *= 2;
		if (!(grown = realloc(b->data, next)))
			return;
		b->data = grown;
		b->cap = next;
	}
	memcpy(b->data + b->len, s, n);
	b->len += n;
	b->data[b->len] = '\0';
}

static void
buf_printf(struct str_buf *b, const char *fmt, ...)
{
	char stack[1024];
	va_list ap, copy;
	int n;

	va_start(ap, fmt);
	va_copy(copy, ap);
	n = vsnprintf(stack, sizeof(stack), fmt, ap);
	va_end(ap);
	if (n < 0) {
		va_end(copy);
		return;
	}
	if ((size_t)n < sizeof(stack)) {
		buf_append(b, stack, (size_t)n);
		va_end(copy);
		return;
	}
	{
		char *heap = malloc((size_t)n + 1);
		if (heap) {
			vsnprintf(heap, (size_t)n + 1, fmt, copy);
			buf_append(b, heap, (size_t)n);
			free(heap);
		}
	}
	va_end(copy);
}

static double
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static int
mkdirs(const char *path)
{
	char tmp[PATH_MAX], *p;

	if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp))
		return -1;
	for (p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
				return -1;
			*p = '/';
		}
	}
	return mkdir(tmp, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

static int
copy_dylib(const char *src, const char *dst)
{
	char tmp[PATH_MAX];
	int in, out;

	if (snprintf(tmp, sizeof(tmp), "%s.tmp.%d", dst, (int)getpid()) >=
	    (int)sizeof(tmp))
		return -1;
	if ((in = open(src, O_RDONLY | O_CLOEXEC)) < 0)
		return -1;
	out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755);
	if (out < 0) {
		close(in);
		return -1;
	}
	if (fcopyfile(in, out, NULL, COPYFILE_DATA) != 0 ||
	    fchmod(out, 0755) != 0 || close(out) != 0) {
		close(in);
		unlink(tmp);
		return -1;
	}
	close(in);
	if (rename(tmp, dst) != 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

static char *
issue_token(const char *path, char *err, size_t cap)
{
	char *tok = sandbox_extension_issue_file("com.apple.app-sandbox.read",
	    path, 0);

	if (!tok)
		snprintf(err, cap, "cannot issue sandbox read extension");
	return tok;
}

/* Returns 0 on reply, 1 when port absent, -1 on error. */
static int
port_call(pid_t pid, const char *command, char *reply, size_t reply_cap,
    char *err, size_t err_cap)
{
	char name[320], req[PATH_MAX + 64];
	CFStringRef n;
	CFMessagePortRef port;
	CFDataRef data, reply_data = NULL;
	SInt32 rc;
	size_t clen, req_len;
	CFIndex rlen;

	snprintf(name, sizeof(name), "org.mak4.%s.%d", library_stem, (int)pid);
	n = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	port = n ? CFMessagePortCreateRemote(NULL, n) : NULL;
	if (n)
		CFRelease(n);
	if (!port)
		return 1;
	clen = strlen(command) + 1;
	memcpy(req, command, clen);
	req_len = clen;
	if (strcmp(command, "set") == 0) {
		size_t alen = strlen(assets) + 1;
		if (req_len + alen > sizeof(req)) {
			CFRelease(port);
			snprintf(err, err_cap, "asset path too long");
			return -1;
		}
		memcpy(req + req_len, assets, alen);
		req_len += alen;
	}
	data = CFDataCreate(NULL, (const UInt8 *)req, (CFIndex)req_len);
	rc = CFMessagePortSendRequest(port, 0, data, 0.5, 2.0,
	    kCFRunLoopDefaultMode, &reply_data);
	CFRelease(data);
	CFRelease(port);
	if (rc != kCFMessagePortSuccess || !reply_data ||
	    (rlen = CFDataGetLength(reply_data)) < 1) {
		if (reply_data)
			CFRelease(reply_data);
		snprintf(err, err_cap, "loaded app did not answer its command port");
		return -1;
	}
	{
		const char *bytes = (const char *)CFDataGetBytePtr(reply_data);
		size_t copy = (size_t)(rlen - 1);
		if (copy >= reply_cap)
			copy = reply_cap - 1;
		memcpy(reply, bytes + 1, copy);
		reply[copy] = '\0';
	}
	CFRelease(reply_data);
	return 0;
}

#ifndef MAK4_BUTTONS_OWNER_EXITED
static int
owner_exited(pid_t pid)
{
	return mak4_owner_wait_exit(pid);
}
#endif

static int
apply_one(pid_t pid, const char *name, const char *command,
    struct str_buf *report)
{
	double t0;
	char reply[4096], err[512];
	int prc, is_set;

	if (pid == getpid())
		return 1;
	t0 = now_ms();
	reply[0] = '\0';
	err[0] = '\0';
	is_set = strcmp(command, "set") == 0;
	prc = port_call(pid, command, reply, sizeof(reply), err, sizeof(err));
	if (prc > 0) {
		const char *t1 = "", *t2 = "";
		if (is_set) {
			pthread_mutex_lock(&token_lock);
			if (!library_token) {
				library_token = issue_token(state_dir,
				    err, sizeof(err));
				if (library_token)
					assets_token = issue_token(assets,
					    err, sizeof(err));
			}
			t1 = library_token ? library_token : "";
			t2 = assets_token ? assets_token : "";
			pthread_mutex_unlock(&token_lock);
			if (!*t1 || !*t2) {
				prc = -1;
				goto failed;
			}
		}
		prc = mak4_inject_run(pid, library, command,
		    is_set ? assets : "", t1, t2, "mak4_buttons_call", 0,
		    reply, sizeof(reply), err, sizeof(err));
	}
	if (prc == 0) {
		double ms = now_ms() - t0;
		if (report)
			buf_printf(report, "%s [%d] %.3f ms: %s",
			    name, (int)pid, ms, reply);
		else {
			printf("%s [%d] %.3f ms: %s", name, (int)pid, ms,
			    reply);
			fflush(stdout);
		}
		return strncmp(reply, "PASS:", 5) == 0;
	}
failed:
	if (strcmp(command, "restore") == 0 &&
	    strncmp(err, "runtime unavailable:", 20) == 0) {
		if (report)
			buf_printf(report,
			    "%s [%d]: PASS: already using macOS buttons.\n",
			    name, (int)pid);
		else
			printf("%s [%d]: PASS: already using macOS buttons.\n",
			    name, (int)pid);
		return 1;
	}
	if (owner_exited(pid)) {
		if (report)
			buf_printf(report,
			    "%s [%d]: PASS: exited before the runtime command.\n",
			    name, (int)pid);
		else
			printf("%s [%d]: PASS: exited before the runtime command.\n",
			    name, (int)pid);
		return 1;
	}
	if (report)
		buf_printf(report, "%s [%d]: %s\n", name, (int)pid, err);
	else
		fprintf(stderr, "%s [%d]: %s\n", name, (int)pid, err);
	return 0;
}

struct apply_batch {
	struct app_item *items;
	const char *command;
};

static void
apply_worker(void *ctx, size_t i)
{
	struct apply_batch *batch = ctx;
	struct app_item *it = &batch->items[i];
	struct str_buf buf = { NULL, 0, 0 };
	void *pool = objc_autoreleasePoolPush();

	it->ok = apply_one(it->pid, it->name, batch->command, &buf);
	it->reply = buf.data;
	objc_autoreleasePoolPop(pool);
}

static unsigned
apply_all(struct app_item *items, size_t count, const char *command,
    struct str_buf *report)
{
	struct apply_batch batch = { items, command };
	unsigned failed = 0;

	if (!count)
		return 0;
	dispatch_apply_f(count,
	    dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	    &batch, apply_worker);
	for (size_t i = 0; i < count; i++) {
		if (!items[i].ok)
			failed++;
		if (items[i].reply) {
			if (report)
				buf_append(report, items[i].reply,
				    strlen(items[i].reply));
			else
				fputs(items[i].reply,
				    items[i].ok ? stdout : stderr);
			free(items[i].reply);
			items[i].reply = NULL;
		}
	}
	if (!report)
		fflush(stdout);
	return failed;
}

static int
eligible(id app)
{
	long policy;
	id url, path;
	const char *p;

	if (MSG(BOOL, app, "isTerminated") ||
	    MSG(pid_t, app, "processIdentifier") == getpid())
		return 0;
	policy = MSG(long, app, "activationPolicy");
	if (policy == 2 /* NSApplicationActivationPolicyProhibited */)
		return 0;
	if (policy == 0 /* NSApplicationActivationPolicyRegular */)
		return 1;
	url = MSG(id, app, "bundleURL");
	path = url ? MSG(id, url, "path") : nil;
	p = path ? MSG(const char *, path, "UTF8String") : NULL;
	if (!p)
		return 0;
	{
		size_t n = strlen(p);
		if (n < 4 || strcmp(p + n - 4, ".app") != 0)
			return 0;
	}
	return strncmp(p, "/System/Library/", 16) != 0 &&
	    strncmp(p, "/System/Cryptexes/", 18) != 0 &&
	    strncmp(p, "/usr/", 5) != 0;
}

static size_t
matching_apps(const char *const *names, size_t nnames, struct app_item **out)
{
	id apps, ws;
	unsigned long total;
	struct app_item *list;
	size_t count = 0;

	ensure_appkit();
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	apps = ws ? MSG(id, ws, "runningApplications") : nil;
	total = mak4_count(apps);
	list = total ? calloc(total, sizeof(*list)) : NULL;

	*out = NULL;
	if (!list)
		return 0;
	for (unsigned long i = 0; i < total; i++) {
		id app = mak4_at(apps, i);
		const char *lname, *ename;
		id exe;
		int match = nnames == 0;

		if (!eligible(app))
			continue;
		lname = MSG(const char *, MSG(id, app, "localizedName"),
		    "UTF8String");
		exe = MSG(id, MSG(id, app, "executableURL"),
		    "lastPathComponent");
		ename = exe ? MSG(const char *, exe, "UTF8String") : NULL;
		for (size_t j = 0; !match && j < nnames; j++) {
			if ((lname && strcmp(lname, names[j]) == 0) ||
			    (ename && strcmp(ename, names[j]) == 0))
				match = 1;
		}
		if (!match)
			continue;
		list[count].pid = MSG(pid_t, app, "processIdentifier");
		list[count].name = strdup(lname ? lname : "App");
		count++;
	}
	*out = list;
	return count;
}

static void
free_apps(struct app_item *items, size_t count)
{
	for (size_t i = 0; i < count; i++)
		free(items[i].name);
	free(items);
}

static const char *
runtime_command(const char *verb)
{
	if (strcmp(verb, "on") == 0) return "set";
	if (strcmp(verb, "off") == 0) return "restore";
	return "verify";
}

struct service_ctx {
	const char **args;
	size_t nargs;
	struct str_buf report;
	unsigned count, failed;
};

static void
service_work(void *raw)
{
	struct service_ctx *c = raw;
	struct app_item *apps = NULL;
	void *pool = objc_autoreleasePoolPush();

	c->count = (unsigned)matching_apps(c->args + 1, c->nargs - 1, &apps);
	c->failed = apply_all(apps, c->count, runtime_command(c->args[0]),
	    &c->report);
	free_apps(apps, c->count);
	objc_autoreleasePoolPop(pool);
}

static CFDataRef
service_receive(CFMessagePortRef port, SInt32 msgid, CFDataRef data, void *info)
{
	const char *bytes = (const char *)CFDataGetBytePtr(data);
	size_t length = (size_t)CFDataGetLength(data), off = 0;
	const char *args[256];
	size_t nargs = 0;
	struct service_ctx ctx;
	struct str_buf resp = { NULL, 0, 0 };
	CFDataRef out;

	(void)port; (void)msgid; (void)info;
	if (!length || length > 32768 || bytes[length - 1] != '\0')
		return NULL;
	while (off < length && nargs < 256) {
		size_t n = strnlen(bytes + off, length - off);
		args[nargs++] = bytes + off;
		off += n + 1;
	}
	if (nargs == 1 && strcmp(args[0], "ping") == 0)
		return CFDataCreate(NULL, (const UInt8 *)"", 1);
	if (!nargs || (strcmp(args[0], "on") != 0 &&
	    strcmp(args[0], "off") != 0 && strcmp(args[0], "status") != 0))
		return NULL;
	memset(&ctx, 0, sizeof(ctx));
	ctx.args = args;
	ctx.nargs = nargs;
	dispatch_sync_f(work_queue, &ctx, service_work);
	buf_printf(&ctx.report, "%u apps checked, %u unavailable.\n",
	    ctx.count, ctx.failed);
	{
		char status = (ctx.failed ||
		    (!ctx.count && strcmp(args[0], "off") != 0)) ? 1 : 0;
		buf_append(&resp, &status, 1);
	}
	if (ctx.report.data) {
		buf_append(&resp, ctx.report.data, ctx.report.len);
		free(ctx.report.data);
	}
	out = CFDataCreate(NULL, (const UInt8 *)resp.data, (CFIndex)resp.len);
	free(resp.data);
	return out;
}

struct async_job {
	pid_t pid;
	char *name;
};

static void
async_apply(void *raw)
{
	struct async_job *job = raw;
	void *pool = objc_autoreleasePoolPush();

	apply_one(job->pid, job->name, "set", NULL);
	objc_autoreleasePoolPop(pool);
	free(job->name);
	free(job);
}

static void
async_forget(void *raw)
{
	pid_t pid = (pid_t)(intptr_t)raw;
	mak4_inject_forget(pid);
}

static int
pid_in_list(const pid_t *list, size_t n, pid_t pid)
{
	for (size_t i = 0; i < n; i++)
		if (list[i] == pid)
			return 1;
	return 0;
}

static void
watcher_observe(id self, SEL cmd, id key, id object, id change, void *ctx)
{
	id apps = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	    "runningApplications");
	unsigned long total = mak4_count(apps);
	pid_t *cur = total ? calloc(total, sizeof(*cur)) : NULL;
	size_t ncur = 0;

	(void)self; (void)cmd; (void)key; (void)object; (void)change; (void)ctx;
	for (unsigned long i = 0; i < total; i++) {
		id app = mak4_at(apps, i);
		pid_t pid;
		if (!eligible(app))
			continue;
		pid = MSG(pid_t, app, "processIdentifier");
		if (cur)
			cur[ncur++] = pid;
		if (!pid_in_list(seen_pids, seen_count, pid)) {
			const char *lname = MSG(const char *,
			    MSG(id, app, "localizedName"), "UTF8String");
			struct async_job *job = malloc(sizeof(*job));
			if (job) {
				job->pid = pid;
				job->name = strdup(lname ? lname : "App");
				if (job->name)
					dispatch_async_f(work_queue, job,
					    async_apply);
				else
					free(job);
			}
		}
	}
	for (size_t i = 0; i < seen_count; i++) {
		if (!pid_in_list(cur, ncur, seen_pids[i]))
			dispatch_async_f(work_queue,
			    (void *)(intptr_t)seen_pids[i], async_forget);
	}
	free(seen_pids);
	seen_pids = cur;
	seen_count = ncur;
}

static int
prepare(const char *root, char *err, size_t cap)
{
	char src[PATH_MAX], hex[65];
	const char *tmp;

	if (snprintf(assets, sizeof(assets), "%s/assets/buttons", root) >=
	    (int)sizeof(assets))
		return snprintf(err, cap, "root path too long"), -1;
	tmp = MSG(const char *, NSTemporaryDirectory(), "UTF8String");
	if (!tmp || snprintf(state_dir, sizeof(state_dir),
	    "%smak4/global-buttons", tmp) >= (int)sizeof(state_dir) ||
	    mkdirs(state_dir) != 0)
		return snprintf(err, cap, "cannot create state directory"), -1;
	if (snprintf(src, sizeof(src), "%s/build/window-buttons.dylib", root) >=
	    (int)sizeof(src) ||
	    mak4_file_digest(src, MAK4_SHA256, hex) != 0)
		return snprintf(err, cap, "window-buttons.dylib is missing; run make"), -1;
	snprintf(library_stem, sizeof(library_stem),
	    "window-buttons-global-%s", hex);
	if (snprintf(library, sizeof(library), "%s/%s.dylib", state_dir,
	    library_stem) >= (int)sizeof(library))
		return snprintf(err, cap, "library path too long"), -1;
	if (access(library, F_OK) != 0 && copy_dylib(src, library) != 0)
		return snprintf(err, cap, "cannot stage window-buttons.dylib"), -1;
	return 0;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	char err[256];
	const char *verb, *command;
	int status = 1;

	if (argc < 3) {
		fprintf(stderr,
		    "usage: window-buttons ROOT on|off|status|watch [--pid PID | APP...]\n");
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	if (prepare(argv[1], err, sizeof(err)) != 0)
		goto fail;
	ensure_appkit();
	verb = argv[2];
	command = runtime_command(verb);
	if (strcmp(verb, "watch") == 0) {
		char svc[128], ready[160];
		CFStringRef n;
		CFMessagePortRef service;
		CFRunLoopSourceRef source;
		Class cls;
		id watcher;
		int token;

		work_queue = dispatch_queue_create("org.mak4.windowbuttons.work",
		    dispatch_queue_attr_make_with_qos_class(
		    DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
		snprintf(svc, sizeof(svc), "org.mak4.windowbuttons.%u",
		    (unsigned)getuid());
		n = CFStringCreateWithCString(NULL, svc, kCFStringEncodingUTF8);
		service = n ? CFMessagePortCreateLocal(NULL, n,
		    service_receive, NULL, NULL) : NULL;
		if (n)
			CFRelease(n);
		if (!service) {
			snprintf(err, sizeof(err),
			    "window-button watcher is already running");
			goto fail;
		}
		source = CFMessagePortCreateRunLoopSource(NULL, service, 0);
		CFRunLoopAddSource(CFRunLoopGetMain(), source,
		    kCFRunLoopCommonModes);
		CFRelease(source);
		cls = objc_allocateClassPair(objc_getClass("NSObject"),
		    "MAK4ButtonWatcher", 0);
		class_addMethod(cls,
		    sel_registerName("observeValueForKeyPath:ofObject:change:context:"),
		    (IMP)watcher_observe, "v@:@@@@");
		objc_registerClassPair(cls);
		watcher = MSG(id, (id)cls, "new");
		MSG4(void, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
		    "addObserver:forKeyPath:options:context:",
		    id, watcher, id, STR("runningApplications"),
		    unsigned long, 1UL, void *, NULL);
		snprintf(ready, sizeof(ready), "%s.ready", svc);
		if (notify_register_check(ready, &token) == NOTIFY_STATUS_OK)
			notify_set_state(token, (uint64_t)getpid());
		notify_post(ready);
		fprintf(stdout,
		    "Watching GUI app launches; idle work is event driven.\n");
		fflush(stdout);
		CFRunLoopRun();
		objc_autoreleasePoolPop(pool);
		return 0;
	}
	if (strcmp(verb, "on") != 0 && strcmp(verb, "off") != 0 &&
	    strcmp(verb, "status") != 0) {
		snprintf(err, sizeof(err), "unknown windowbuttons command");
		goto fail;
	}
	if (argc == 5 && strcmp(argv[3], "--pid") == 0) {
		char *end = NULL;
		long pid = strtol(argv[4], &end, 10);
		if (!*argv[4] || *end || pid <= 0 || pid > INT32_MAX) {
			snprintf(err, sizeof(err), "invalid PID");
			goto fail;
		}
		status = apply_one((pid_t)pid, "App", command, NULL) ? 0 : 1;
		objc_autoreleasePoolPop(pool);
		return status;
	}
	{
		struct app_item *apps = NULL;
		size_t count = matching_apps((const char *const *)(argv + 3),
		    (size_t)(argc - 3), &apps);
		unsigned failed = apply_all(apps, count, command, NULL);
		free_apps(apps, count);
		if (!count && strcmp(verb, "off") != 0) {
			fprintf(stderr, "No matching GUI apps are running.\n");
			objc_autoreleasePoolPop(pool);
			return 1;
		}
		fprintf(stdout, "%zu apps checked, %u unavailable.\n",
		    count, failed);
		status = failed ? 1 : 0;
	}
	objc_autoreleasePoolPop(pool);
	return status;
fail:
	fprintf(stderr, "window-buttons: %s\n", err);
	objc_autoreleasePoolPop(pool);
	return 1;
}
