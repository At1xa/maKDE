#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

#include "../src/panel/menu-query.h"

static CFArrayRef fixture;
static int gate[2], resumed;

static AXError
attribute(AXUIElementRef object, CFStringRef key, CFTypeRef *value)
{
	char byte;
	ssize_t count;
	CFTypeRef found;

	*value = NULL;
	if (CFEqual(key, kAXMenuBarAttribute)) {
		do {
			count = read(gate[0], &byte, 1);
		} while (count < 0 && errno == EINTR);
		if (count != 1)
			return kAXErrorFailure;
		*value = CFRetain(kCFBooleanTrue);
	} else if (CFEqual(key, kAXChildrenAttribute)) {
		*value = CFRetain(fixture);
	} else {
		found = CFDictionaryGetValue((CFDictionaryRef)object,
		    CFEqual(key, kAXTitleAttribute) ?
		    CFSTR("title") : CFSTR("enabled"));
		if (found)
			*value = CFRetain(found);
	}
	return *value ? kAXErrorSuccess : kAXErrorAttributeUnsupported;
}

static void
deadline(int signal)
{
	static const char message[] = "FAIL: menu query blocked completion\n";

	(void)signal;
	write(STDERR_FILENO, message, sizeof(message) - 1);
	_exit(2);
}

int
main(void)
{
	const void *keys[] = {CFSTR("title"), CFSTR("enabled")};
	const void *values[] = {CFSTR("Apple"), kCFBooleanTrue,
	    CFSTR("File"), kCFBooleanTrue, CFSTR("Edit"), kCFBooleanFalse};
	CFDictionaryRef menus[3], item;
	struct mak4_menu_query *query;
	__block int success = 0;
	int i;

	if (pipe(gate))
		return 2;
	for (i = 0; i < 3; i++)
		menus[i] = CFDictionaryCreate(NULL, keys, values + i * 2, 2,
		    &kCFTypeDictionaryKeyCallBacks,
		    &kCFTypeDictionaryValueCallBacks);
	fixture = CFArrayCreate(NULL, (const void **)menus, 3,
	    &kCFTypeArrayCallBacks);
	for (i = 0; i < 3; i++)
		CFRelease(menus[i]);
	signal(SIGALRM, deadline);
	alarm(3);
	query = mak4_menu_query_start(getpid(), attribute,
	    ^(CFArrayRef items) {
		CFDictionaryRef last;

		if (pthread_main_np() && resumed &&
		    CFArrayGetCount(items) == 2) {
			last = CFArrayGetValueAtIndex(items, 1);
			success = CFEqual(CFDictionaryGetValue(last,
			    CFSTR("title")), CFSTR("Edit")) &&
			    CFEqual(CFDictionaryGetValue(last,
			    CFSTR("enabled")), kCFBooleanFalse);
		}
		CFRunLoopStop(CFRunLoopGetMain());
	});
	dispatch_async(dispatch_get_main_queue(), ^{
		resumed = 1;
		write(gate[1], "x", 1);
	});
	CFRunLoopRun();
	alarm(0);
	mak4_menu_query_stop(query);
	close(gate[0]);
	close(gate[1]);
	item = CFArrayGetValueAtIndex(fixture, 1);
	if (!CFEqual(CFDictionaryGetValue(item, CFSTR("title")),
	    CFSTR("File")))
		success = 0;
	CFRelease(fixture);
	printf("%s: main queue remains responsive during menu discovery; "
	    "completion preserves order and enabled states\n",
	    success ? "PASS" : "FAIL");
	return !success;
}
