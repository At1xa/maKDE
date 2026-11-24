#import <AppKit/AppKit.h>
#include <ApplicationServices/ApplicationServices.h>
#include <libproc.h>
#include <stdio.h>
#include <string.h>

#include "status-discovery.h"
#include "../menubar/notification-owner.h"

static int
eligible(pid_t pid)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const char *name;
	if (pid <= 0 || proc_pidpath(pid, path, sizeof(path)) <= 0)
		return 0;
	name = strrchr(path, '/');
	name = name ? name + 1 : path;
	return strcmp(name, "WindowServer") && strcmp(name, "panel-items") && !strstr(path, ".appex/");
}

static int
hasextras(pid_t pid)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFTypeRef bar = NULL;
	CFIndex count = 0;
	pid_t owner;

	if (!app)
		return 0;
	AXUIElementSetMessagingTimeout(app, 0.1f);
	if (AXUIElementCopyAttributeValue(app, CFSTR("AXExtrasMenuBar"), &bar) == kAXErrorSuccess &&
	    CFGetTypeID(bar) == AXUIElementGetTypeID() &&
	    AXUIElementGetPid(bar, &owner) == kAXErrorSuccess && owner == pid)
		AXUIElementGetAttributeValueCount(bar, kAXChildrenAttribute, &count);
	if (bar) CFRelease(bar);
	CFRelease(app);
	return count > 0;
}

CFSetRef
mak4_status_discover(CFSetRef hosted)
{
	@autoreleasepool {
		NSMutableSet<NSNumber *> *owners = [NSMutableSet new];
		NSArray *windows = CFBridgingRelease(
		    CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID));

		mak4_notification_owners((__bridge CFMutableSetRef)owners);
		mak4_status_client_owners((__bridge CFMutableSetRef)owners);
		for (NSNumber *pid in [owners copy])
			if (!eligible(pid.intValue))
				[owners removeObject:pid];
		for (NSDictionary *window in windows) {
			NSNumber *pid = window[(__bridge id)kCGWindowOwnerPID];
			if ([window[(__bridge id)kCGWindowLayer] intValue] == 25 && eligible(pid.intValue))
				[owners addObject:pid];
		}
		if (AXIsProcessTrusted()) {
			for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications) {
				NSNumber *pid = @(app.processIdentifier);
				if (![owners containsObject:pid] &&
				    (!hosted || !CFSetContainsValue(hosted, (__bridge CFNumberRef)pid)) &&
				    eligible(pid.intValue) && hasextras(pid.intValue))
					[owners addObject:pid];
			}
		}
		return CFBridgingRetain(owners);
	}
}
