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
	return strcmp(name, "WindowServer") && strcmp(name, "panel-items");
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
	if (AXUIElementCopyAttributeValue(app, CFSTR("AXExtrasMenuBar"),
	    &bar) == kAXErrorSuccess && CFGetTypeID(bar) ==
	    AXUIElementGetTypeID() && AXUIElementGetPid(bar, &owner) ==
	    kAXErrorSuccess && owner == pid)
		AXUIElementGetAttributeValueCount(bar, kAXChildrenAttribute,
		    &count);
	if (bar)
		CFRelease(bar);
	CFRelease(app);
	return count > 0;
}

/* Windowless scene owners have neither server status windows nor an AX
 * extras bar. The icon runtimes already admitted by mak4 name their owners. */
static void
iconowners(NSMutableSet<NSNumber *> *owners)
{
	NSString *directory = [NSTemporaryDirectory()
	    stringByAppendingPathComponent:@"mak4"];
	NSArray *files = [NSFileManager.defaultManager
	    contentsOfDirectoryAtPath:directory error:nil];
	CFMessagePortRef remote;
	FILE *file;
	int pid;
	char port[256];

	for (NSString *name in files) {
		if (![name hasPrefix:@"menubar-icons-"] ||
		    ![name hasSuffix:@".loaded"])
			continue;
		file = fopen([directory stringByAppendingPathComponent:name]
		    .fileSystemRepresentation, "r");
		if (!file)
			continue;
		pid = 0;
		if (fscanf(file, "%d %255s", &pid, port) != 2)
			pid = 0;
		fclose(file);
		if (!eligible(pid))
			continue;
		remote = CFMessagePortCreateRemote(NULL,
		    (__bridge CFStringRef)@(port));
		if (remote) {
			[owners addObject:@(pid)];
			CFRelease(remote);
		}
	}
}

CFSetRef
mak4_status_discover(CFSetRef hosted)
{
	@autoreleasepool {
		NSMutableSet<NSNumber *> *owners = [NSMutableSet new];
		NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
		    kCGWindowListOptionAll, kCGNullWindowID));

		mak4_notification_owners((__bridge CFMutableSetRef)owners);
		iconowners(owners);
		for (NSDictionary *window in windows) {
			NSNumber *pid = window[(__bridge id)kCGWindowOwnerPID];

			if ([window[(__bridge id)kCGWindowLayer] intValue] == 25 &&
			    eligible(pid.intValue))
				[owners addObject:pid];
		}
		if (AXIsProcessTrusted()) {
			for (NSRunningApplication *app in
			    NSWorkspace.sharedWorkspace.runningApplications) {
				NSNumber *pid = @(app.processIdentifier);

				if (![owners containsObject:pid] && (!hosted ||
				    !CFSetContainsValue(hosted, (__bridge CFNumberRef)pid)) &&
				    eligible(pid.intValue) && hasextras(pid.intValue))
					[owners addObject:pid];
			}
		}
		return CFBridgingRetain(owners);
	}
}
