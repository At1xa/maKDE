#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>

static int
integer(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef value = CFDictionaryGetValue(window, key);
	int result = 0;

	if (value)
		CFNumberGetValue(value, kCFNumberIntType, &result);
	return result;
}

int
mak4_status_transition_state(int fullscreen, uint64_t space)
{
	CFMessagePortRef host;
	CFDataRef data = NULL;
	CFStringRef text, name, identity, line, state;
	CFArrayRef windows, lines;
	CFDictionaryRef window;
	CFIndex i;
	int placed = 0, sources = 0, outputs = 0, layer;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	if (!host)
		return 0;
	if (CFMessagePortSendRequest(host, 1, NULL, .2, .2,
	    kCFRunLoopDefaultMode, &data) == kCFMessagePortSuccess && data) {
		text = CFStringCreateFromExternalRepresentation(NULL, data,
		    kCFStringEncodingUTF8);
		if (text) {
			identity = CFStringCreateWithFormat(NULL, NULL,
			    CFSTR(" space=%llu "), (unsigned long long)space);
			state = fullscreen ? CFSTR("onSpace=1 fullscreen=1") :
			    CFSTR("onSpace=1 fullscreen=0");
			lines = CFStringCreateArrayBySeparatingStrings(NULL,
			    text, CFSTR("\n"));
			for (i = 0; i < CFArrayGetCount(lines); i++) {
				line = CFArrayGetValueAtIndex(lines, i);
				if (CFStringFind(line, identity, 0).location !=
				    kCFNotFound && CFStringFind(line, state,
				    0).location != kCFNotFound)
					placed = 1;
			}
			CFRelease(lines);
			CFRelease(identity);
			CFRelease(text);
		}
	}
	if (data)
		CFRelease(data);
	CFRelease(host);
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	if (!windows)
		return 0;
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		layer = integer(window, kCGWindowLayer);
		name = CFDictionaryGetValue(window, kCGWindowName);
		if (layer == 24 && name && CFEqual(name, CFSTR("Menubar")))
			outputs++;
		if (layer == 25 &&
		    integer(window, kCGWindowOwnerPID) == getpid())
			sources++;
	}
	CFRelease(windows);
	printf("transition space=%llu fullscreen=%d panelOnSpace=%d "
	    "nativeOutputs=%d ownStatusSources=%d\n",
	    (unsigned long long)space, fullscreen, placed, outputs, sources);
	return placed && !outputs && !sources;
}
