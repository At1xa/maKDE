#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <errno.h>
#include <stdarg.h>
#include <limits.h>
#include <mach/mach_time.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <pwd.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/objc.h"

static int output = -1;

static void
say(const char *format, ...)
{
	char text[8192];
	va_list args;
	int length;
	size_t count, written = 0;
	ssize_t step;

	va_start(args, format);
	length = vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	if (length < 0 || output < 0)
		return;
	count = (size_t)length < sizeof(text) ? (size_t)length :
	    sizeof(text) - 1;
	while (written < count) {
		step = write(output, text + written, count - written);
		if (step < 0 && errno == EINTR)
			continue;
		if (step <= 0)
			return;
		written += (size_t)step;
	}
}

static void
paths(void)
{
	char process[PATH_MAX];
	const char *home = getenv("HOME"), *tmp = getenv("TMPDIR");

	confstr(_CS_DARWIN_USER_TEMP_DIR, process, sizeof(process));
	say("pid=%d HOME=%s TMPDIR=%s confstr=%s\n", getpid(),
	    home ? home : "-", tmp ? tmp : "-", process);
}

static const char *
string(id value)
{
	if (!value)
		return "-";
	return MSG(const char *, MSG(id, value, "description"), "UTF8String");
}

static unsigned
context_id(id value)
{
	Method method;

	method = class_getInstanceMethod(object_getClass(value),
	    sel_registerName("contextId"));
	if (!method || strcmp(method_getTypeEncoding(method), "I16@0:8"))
		return 0;
	return MSG(unsigned, value, "contextId");
}

static void
tree(id layer, unsigned depth)
{
	id children, filters, child;
	CGRect frame, bounds;
	CGColorRef background;
	unsigned long i, count;

	if (!layer || depth > 32)
		return;
	say("%*s%p %s name=%s opacity=%.3f filters=%s\n",
	    depth * 2, "", layer, object_getClassName(layer),
	    string(MSG(id, layer, "name")),
	    (double)MSG(float, layer, "opacity"),
	    string(MSG(id, layer, "filters")));
	frame = MSG(CGRect, layer, "frame");
	bounds = MSG(CGRect, layer, "bounds");
	background = MSG(CGColorRef, layer, "backgroundColor");
	say("%*sframe=%.2f,%.2f,%.2f,%.2f bounds=%.2f,%.2f,%.2f,%.2f "
	    "hostContext=%u backgroundAlpha=%.4f backgroundFilters=%s "
	    "compositingFilter=%s\n", depth * 2 + 2, "",
	    frame.origin.x, frame.origin.y, frame.size.width, frame.size.height,
	    bounds.origin.x, bounds.origin.y, bounds.size.width, bounds.size.height,
	    context_id(layer), background ? CGColorGetAlpha(background) : 0,
	    string(MSG(id, layer, "backgroundFilters")),
	    string(MSG(id, layer, "compositingFilter")));
	filters = MSG(id, layer, "filters");
	count = MSG(unsigned long, filters, "count");
	for (i = 0; i < count; i++) {
		child = MSG1(id, filters, "objectAtIndex:", unsigned long, i);
		say("%*sfilter %s %s\n", depth * 2 + 2, "",
		    object_getClassName(child), string(child));
	}
	children = MSG(id, layer, "sublayers");
	count = MSG(unsigned long, children, "count");
	for (i = 0; i < count; i++)
		tree(MSG1(id, children, "objectAtIndex:", unsigned long, i),
		    depth + 1);
}

static void
snapshot(unsigned index)
{
	id contexts, context;
	void *pool;
	unsigned long i, count;

	pool = objc_autoreleasePoolPush();
	if (!index)
		paths();
	say("snapshot=%u time=%llu\n", index,
	    (unsigned long long)mach_absolute_time());
	contexts = MSG(id, CLS("CAContext"), "allContexts");
	count = MSG(unsigned long, contexts, "count");
	for (i = 0; i < count; i++) {
		context = MSG1(id, contexts, "objectAtIndex:", unsigned long, i);
		say("context=%p class=%s contextId=%u\n", context,
		    object_getClassName(context), context_id(context));
		tree(MSG(id, context, "layer"), 0);
	}
	objc_autoreleasePoolPop(pool);
}

static void
tick(CFRunLoopTimerRef timer, void *info)
{
	static unsigned index;

	(void)info;
	snapshot(index++);
	if (index == 12) {
		CFRunLoopTimerInvalidate(timer);
		close(output);
		output = -1;
	}
}

#ifndef MAK4_OVERVIEW_PROBE_TEST
__attribute__((constructor))
#endif
static void
start(void)
{
	char base[PATH_MAX], path[PATH_MAX];
	const char *override;
	CFRunLoopTimerRef timer;
	CFArrayRef modes;
	CFStringRef mode;
	int fd;

	override = getenv("MAK4_OVERVIEW_PROBE_FILE");
	if (override && *override) {
		if (snprintf(path, sizeof(path), "%s", override) >=
		    (int)sizeof(path))
			return;
	} else {
		if (!confstr(_CS_DARWIN_USER_TEMP_DIR, base, sizeof(base)))
			return;
		if (snprintf(path, sizeof(path),
		    "%soverview-context-%d-%llu.txt", base, (int)getpid(),
		    (unsigned long long)mach_absolute_time()) >= (int)sizeof(path))
			return;
	}
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0)
		return;
	output = fd;
	say("constructor fd=%d errno=%d\n", fd, errno);
	paths();
	modes = CFRunLoopCopyAllModes(CFRunLoopGetMain());
	mode = CFRunLoopCopyCurrentMode(CFRunLoopGetMain());
	say("constructor main=%d mainloop=%p current=%p modes=%s mode=%s\n",
	    pthread_main_np(), CFRunLoopGetMain(), CFRunLoopGetCurrent(),
	    string((id)modes), string((id)mode));
	if (modes)
		CFRelease(modes);
	if (mode)
		CFRelease(mode);
	timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent(), 1,
	    0, 0, tick, NULL);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	CFRelease(timer);
	CFRunLoopWakeUp(CFRunLoopGetMain());
}
