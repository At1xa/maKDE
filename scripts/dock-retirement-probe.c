#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static intptr_t slide;
static uint32_t previous;

static int
visible(uint32_t wid)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFIndex i;
	int number, found = 0;

	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,
	    kCGNullWindowID);
	for (i = 0; windows && i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		CFNumberGetValue(CFDictionaryGetValue(window, kCGWindowNumber),
		    kCFNumberIntType, &number);
		if ((uint32_t)number == wid)
			found = 1;
	}
	if (windows)
		CFRelease(windows);
	return found;
}

static int
tilecount(int pid)
{
	struct psn { unsigned int high, low; } psn, *candidate;
	int (*getpsn)(int, void *);
	id contents, tile;
	unsigned long count, i;
	int found = 0;

	getpsn = dlsym(RTLD_DEFAULT, "GetProcessForPID");
	if (!getpsn || getpsn(pid, &psn))
		return -1;
	contents = *(id *)(0x1003ec0d0ULL + slide);
	count = ((unsigned long (*)(id, SEL))objc_msgSend)(contents,
	    sel_registerName("count"));
	for (i = 0; i < count; i++) {
		tile = ((id (*)(id, SEL, unsigned long))objc_msgSend)(contents,
		    sel_registerName("objectAtIndex:"), i);
		candidate = ((struct psn *(*)(id, SEL))objc_msgSend)(tile,
		    sel_registerName("psn"));
		if (candidate && !memcmp(candidate, &psn, sizeof(psn)))
			found++;
	}
	return found;
}

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *info)
{
	const char *command, *error = NULL;
	char report[512];
	int status = 0, length, pid, found = -1;
	pthread_mutex_t *mutex;
	id window, copy;
	id created;

	(void)port, (void)message, (void)info;
	command = (const char *)CFDataGetBytePtr(data);
	if (!CFDataGetLength(data) || command[CFDataGetLength(data) - 1])
		return NULL;
	mutex = (pthread_mutex_t *)(0x1003d35c0ULL + slide);
	pthread_mutex_lock(mutex);
	window = *(id *)(0x1003ec258ULL + slide);
	copy = *(id *)(0x1003ec260ULL + slide);
	if (!strcmp(command, "remember"))
		previous = ((uint32_t (*)(id, SEL))objc_msgSend)(window,
		    sel_registerName("wid"));
	else if (!strcmp(command, "copy") && !copy) {
		created = ((id (*)(id, SEL))objc_msgSend)(
		    (id)objc_getClass("Dock.DockWindowCopy"),
		    sel_registerName("new"));
		found = created != nil;
		((void (*)(id, SEL))objc_msgSend)(created,
		    sel_registerName("release"));
	}
	else if (sscanf(command, "tile:%d", &pid) == 1 && pid > 0)
		found = tilecount(pid);
	else if (strcmp(command, "status"))
		status = 1,
		    error = "expected remember, copy, tile:PID or status";
	length = snprintf(report + 1, sizeof(report) - 1,
	    "%s window=%p copy=%p previous=%u previous_visible=%d "
	    "found=%d cached_zero=%d %s\n", status ? "ERROR:" : "PASS:",
	    (void *)window, (void *)copy, previous, visible(previous), found,
	    CGRectEqualToRect(*(CGRect *)(0x1003e2cb8ULL + slide), CGRectZero),
	    error ? error : "");
	pthread_mutex_unlock(mutex);
	report[0] = status;
	return CFDataCreate(NULL, (const UInt8 *)report, length + 1);
}

static void
listen(void *unused)
{
	const struct mach_header_64 *h;
	const struct load_command *lc;
	unsigned int i;
	CFMessagePortRef port;
	CFRunLoopSourceRef source;
	CFStringRef portname;
	Dl_info image;
	const char *base;
	char name[192];
	size_t length;
	static const unsigned char uuid[] = {
		0x48, 0x5b, 0x91, 0x45, 0x9f, 0xf0, 0x37, 0x38,
		0xb6, 0xfd, 0xdc, 0x9d, 0x9e, 0xb5, 0x0e, 0x6c
	};

	(void)unused;
	h = (const struct mach_header_64 *)_dyld_get_image_header(0);
	if (!h || h->magic != MH_MAGIC_64)
		return;
	lc = (const struct load_command *)(h + 1);
	for (i = 0; i < h->ncmds; i++) {
		if (lc->cmd == LC_UUID && !memcmp(
		    ((const struct uuid_command *)lc)->uuid, uuid,
		    sizeof(uuid)))
			break;
		lc = (const struct load_command *)((const char *)lc +
		    lc->cmdsize);
	}
	if (i == h->ncmds)
		return;
	slide = _dyld_get_image_vmaddr_slide(0);
	if (!dladdr((void *)listen, &image) || !image.dli_fname)
		return;
	base = strrchr(image.dli_fname, '/');
	base = base ? base + 1 : image.dli_fname;
	length = strlen(base);
	if (length <= 6 || strcmp(base + length - 6, ".dylib"))
		return;
	snprintf(name, sizeof(name), "org.mak4.%.*s", (int)length - 6, base);
	portname = CFStringCreateWithCString(NULL, name,
	    kCFStringEncodingUTF8);
	port = CFMessagePortCreateLocal(NULL, portname,
	    receive, NULL, NULL);
	CFRelease(portname);
	if (!port)
		return;
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_async_f(dispatch_get_main_queue(), NULL, listen);
}
