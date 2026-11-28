#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <pthread.h>
#include "probe-helpers.h"

static intptr_t slide;
static uint32_t previous;

static int visible(uint32_t wid) {
	CFArrayRef windows = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID);
	int number, found = 0;
	for (CFIndex i = 0; windows && i < CFArrayGetCount(windows); i++) {
		CFNumberGetValue(CFDictionaryGetValue(CFArrayGetValueAtIndex(windows, i), kCGWindowNumber), kCFNumberIntType, &number);
		if ((uint32_t)number == wid) found = 1;
	}
	if (windows) CFRelease(windows);
	return found;
}

static int tilecount(int pid) {
	struct psn { unsigned int high, low; } psn, *cand;
	int (*getpsn)(int, void *) = dlsym(RTLD_DEFAULT, "GetProcessForPID");
	id contents;
	int found = 0;
	if (!getpsn || getpsn(pid, &psn)) return -1;
	contents = *(id *)(0x1003ec0d0ULL + slide);
	for (unsigned long i = 0, n = msg_ulong(contents, "count"); i < n; i++) {
		id tile = ((id (*)(id, SEL, unsigned long))objc_msgSend)(contents, sel_registerName("objectAtIndex:"), i);
		cand = ((struct psn *(*)(id, SEL))objc_msgSend)(tile, sel_registerName("psn"));
		if (cand && !memcmp(cand, &psn, sizeof(psn))) found++;
	}
	return found;
}

static CFDataRef receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *info) {
	const char *cmd = (const char *)CFDataGetBytePtr(data), *error = NULL;
	char report[512];
	int status = 0, length, pid, found = -1;
	pthread_mutex_t *mutex = (pthread_mutex_t *)(0x1003d35c0ULL + slide);
	id window, copy;
	(void)port; (void)message; (void)info;
	if (!CFDataGetLength(data) || cmd[CFDataGetLength(data) - 1]) return NULL;
	pthread_mutex_lock(mutex);
	window = *(id *)(0x1003ec258ULL + slide);
	copy = *(id *)(0x1003ec260ULL + slide);
	if (!strcmp(cmd, "remember")) previous = ((uint32_t (*)(id, SEL))objc_msgSend)(window, sel_registerName("wid"));
	else if (!strcmp(cmd, "copy") && !copy) { id c = msg_cls("Dock.DockWindowCopy", "new"); found = c != nil; msg_void(c, "release"); }
	else if (sscanf(cmd, "tile:%d", &pid) == 1 && pid > 0) found = tilecount(pid);
	else if (strcmp(cmd, "status")) { status = 1; error = "expected remember, copy, tile:PID or status"; }
	length = snprintf(report + 1, sizeof(report) - 1,
	    "%s window=%p copy=%p previous=%u previous_visible=%d found=%d cached_zero=%d %s\n",
	    status ? "ERROR:" : "PASS:", (void *)window, (void *)copy, previous, visible(previous), found,
	    CGRectEqualToRect(*(CGRect *)(0x1003e2cb8ULL + slide), CGRectZero), error ? error : "");
	pthread_mutex_unlock(mutex);
	report[0] = status;
	return CFDataCreate(NULL, (const UInt8 *)report, length + 1);
}

static void listen(void *unused) {
	static const unsigned char want[16] = {0x48,0x5b,0x91,0x45,0x9f,0xf0,0x37,0x38,0xb6,0xfd,0xdc,0x9d,0x9e,0xb5,0x0e,0x6c};
	unsigned char got[16];
	Dl_info image;
	const char *base;
	char name[192];
	size_t length;
	CFStringRef portname;
	CFMessagePortRef port;
	CFRunLoopSourceRef source;
	(void)unused;
	if (!probe_image_uuid(_dyld_get_image_header(0), got) || memcmp(got, want, 16)) return;
	slide = _dyld_get_image_vmaddr_slide(0);
	if (!dladdr((void *)listen, &image) || !image.dli_fname) return;
	base = strrchr(image.dli_fname, '/'); base = base ? base + 1 : image.dli_fname;
	length = strlen(base);
	if (length <= 6 || strcmp(base + length - 6, ".dylib")) return;
	snprintf(name, sizeof(name), "org.mak4.%.*s", (int)length - 6, base);
	portname = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	port = CFMessagePortCreateLocal(NULL, portname, receive, NULL, NULL);
	CFRelease(portname);
	if (!port) return;
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
}

__attribute__((constructor)) static void start(void) { dispatch_async_f(dispatch_get_main_queue(), NULL, listen); }
