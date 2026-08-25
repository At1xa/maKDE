#include <ApplicationServices/ApplicationServices.h>
#include <CoreServices/CoreServices.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CFMessagePortRef runtime;
static CFDataRef request;
static CFURLRef missioncontrol;
static int opened, finished, failed;

static int
status(char *text, size_t size)
{
	CFDataRef reply = NULL;
	const UInt8 *bytes;
	CFIndex length;
	SInt32 result;

	result = CFMessagePortSendRequest(runtime, 0, request, 1, 1,
	    kCFRunLoopDefaultMode, &reply);
	if (result || !reply)
		return 0;
	length = CFDataGetLength(reply);
	bytes = CFDataGetBytePtr(reply);
	if (length < 1 || bytes[0] || length >= (CFIndex)size) {
		CFRelease(reply);
		return 0;
	}
	memcpy(text, bytes + 1, (size_t)length - 1);
	text[length - 1] = '\0';
	CFRelease(reply);
	fputs(text, stdout);
	return 1;
}

static double
field(const char *text, const char *name)
{
	const char *value = strstr(text, name);

	return value ? strtod(value + strlen(name), NULL) : -1;
}

static void
changed(AXObserverRef observer, AXUIElementRef element, CFStringRef name,
    void *context)
{
	char text[4096];

	(void)observer;
	(void)element;
	(void)context;
	if (finished)
		return;
	if (CFEqual(name, CFSTR("AXExposeShowAllWindows"))) {
		if (!status(text, sizeof(text)) ||
		    field(text, " minAlpha=") != 0 ||
		    field(text, " applied=") <= 0)
			failed = 1;
		LSOpenCFURLRef(missioncontrol, NULL);
	} else {
		opened = 0;
		if (!status(text, sizeof(text)) || field(text, " alpha=") != 1)
			failed = 1;
		finished = 1;
		CFRunLoopStop(CFRunLoopGetMain());
	}
}

int
main(int argc, char **argv)
{
	char path[PATH_MAX], port[128], text[4096];
	const char *temporary;
	CFMutableDataRef data;
	CFStringRef name;
	AXUIElementRef dock;
	AXObserverRef observer;
	CFRunLoopTimerRef deadline;
	FILE *file;
	int pid;

	if (argc != 2)
		return 2;
	temporary = getenv("TMPDIR");
	snprintf(path, sizeof(path), "%s/mak4/dock-background.loaded",
	    temporary ? temporary : "/tmp");
	if (!(file = fopen(path, "r")))
		return 2;
	if (fscanf(file, "%d %127s", &pid, port) != 2) {
		fclose(file);
		return 2;
	}
	fclose(file);
	name = CFStringCreateWithCString(NULL, port, kCFStringEncodingUTF8);
	runtime = CFMessagePortCreateRemote(NULL, name);
	CFRelease(name);
	if (!runtime)
		return 2;
	snprintf(path, sizeof(path), "%s/assets/oxygen-panel", argv[1]);
	data = CFDataCreateMutable(NULL, 0);
	CFDataAppendBytes(data, (const UInt8 *)"fade-status", 12);
	CFDataAppendBytes(data, (const UInt8 *)path,
	    (CFIndex)strlen(path) + 1);
	request = data;
	if (!status(text, sizeof(text)) || field(text, " alpha=") != 1)
		return 2;
	dock = AXUIElementCreateApplication(pid);
	AXUIElementSetMessagingTimeout(dock, .1);
	if (AXObserverCreate(pid, changed, &observer) ||
	    AXObserverAddNotification(observer, dock,
	    CFSTR("AXExposeShowAllWindows"), NULL) ||
	    AXObserverAddNotification(observer, dock,
	    CFSTR("AXExposeExit"), NULL))
		return 2;
	CFRunLoopAddSource(CFRunLoopGetMain(),
	    AXObserverGetRunLoopSource(observer), kCFRunLoopCommonModes);
	missioncontrol = CFURLCreateWithFileSystemPath(NULL,
	    CFSTR("/System/Applications/Mission Control.app"),
	    kCFURLPOSIXPathStyle, true);
	deadline = CFRunLoopTimerCreateWithHandler(NULL,
	    CFAbsoluteTimeGetCurrent() + 3, 0, 0, 0,
	    ^(CFRunLoopTimerRef timer) {
		(void)timer;
		failed = 1;
		CFRunLoopStop(CFRunLoopGetMain());
	});
	CFRunLoopAddTimer(CFRunLoopGetMain(), deadline, kCFRunLoopCommonModes);
	if (LSOpenCFURLRef(missioncontrol, NULL))
		return 2;
	opened = 1;
	CFRunLoopRun();
	finished = 1;
	if (opened)
		LSOpenCFURLRef(missioncontrol, NULL);
	CFRunLoopTimerInvalidate(deadline);
	CFRelease(deadline);
	CFRunLoopRemoveSource(CFRunLoopGetMain(),
	    AXObserverGetRunLoopSource(observer), kCFRunLoopCommonModes);
	CFRelease(observer);
	CFRelease(dock);
	CFRelease(missioncontrol);
	CFRelease(request);
	CFRelease(runtime);
	printf("%s: native Mission Control fade and restore\n",
	    failed ? "FAIL" : "PASS");
	return failed;
}
