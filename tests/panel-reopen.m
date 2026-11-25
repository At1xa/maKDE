#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <stdio.h>

static void
pump(void)
{
	[NSRunLoop.mainRunLoop runUntilDate:
	    [NSDate dateWithTimeIntervalSinceNow:0.02]];
}

static NSDictionary *
readJSON(NSString *path)
{
	NSData *data = [NSData dataWithContentsOfFile:path];

	return data ?
	    [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] :
	    nil;
}

static id
attribute(AXUIElementRef element, CFStringRef key)
{
	CFTypeRef value = NULL;

	AXUIElementCopyAttributeValue(element, key, &value);
	return CFBridgingRelease(value);
}

static AXUIElementRef
taskButton(AXUIElementRef element, NSString *label, unsigned depth)
{
	NSArray *children;
	id child;

	if ([attribute(element, kAXRoleAttribute)
	    isEqual:(id)kAXButtonRole] &&
	    ([attribute(element, kAXTitleAttribute) isEqual:label] ||
	    [attribute(element, kAXDescriptionAttribute) isEqual:label]))
		return (AXUIElementRef)CFRetain(element);
	if (depth >= 10)
		return NULL;
	children = attribute(element, kAXChildrenAttribute) ?: @[];
	for (child in children) {
		AXUIElementRef found = taskButton((__bridge AXUIElementRef)child,
		    label, depth + 1);

		if (found)
			return found;
	}
	return NULL;
}

static pid_t
panelPID(void)
{
	CFMessagePortRef host = CFMessagePortCreateRemote(NULL,
	    CFSTR("org.mak4.panel.host"));
	CFDataRef reply = NULL;
	SInt32 result;
	NSString *text;
	int pid = 0;

	if (!host)
		@throw [NSException exceptionWithName:@"PanelReopen"
		    reason:@"Installed panel is required" userInfo:nil];
	result = CFMessagePortSendRequest(host, 1, NULL, 0.5, 0.5,
	    kCFRunLoopDefaultMode, &reply);
	CFRelease(host);
	if (result != kCFMessagePortSuccess || !reply)
		@throw [NSException exceptionWithName:@"PanelReopen"
		    reason:@"Installed panel did not respond" userInfo:nil];
	text = [[NSString alloc] initWithData:(__bridge NSData *)reply
	    encoding:NSUTF8StringEncoding];
	CFRelease(reply);
	if (sscanf(text.UTF8String, "PASS: panel host replies; pid=%d",
	    &pid) != 1 || pid <= 0)
		@throw [NSException exceptionWithName:@"PanelReopen"
		    reason:@"Invalid installed panel identity" userInfo:nil];
	return pid;
}

static id
fullscreen(pid_t pid)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFTypeRef window = NULL, value = NULL;
	AXError error = AXUIElementCopyAttributeValue(app,
	    kAXFocusedWindowAttribute, &window);
	id result;

	if (error == kAXErrorSuccess && window)
		error = AXUIElementCopyAttributeValue((AXUIElementRef)window,
		    CFSTR("AXFullScreen"), &value);
	result = error == kAXErrorSuccess && value &&
	    CFGetTypeID(value) == CFBooleanGetTypeID() ?
	    (__bridge id)value : NSNull.null;
	if (window)
		CFRelease(window);
	CFRelease(app);
	if (value)
		CFRelease(value);
	return result;
}

static void
require(int condition, const char *message)
{
	if (!condition)
		@throw [NSException exceptionWithName:@"PanelReopen"
		    reason:@(message) userInfo:nil];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSString *directory, *report;
		NSRunningApplication *original;
		__block NSRunningApplication *fixture = nil;
		NSURL *url;
		id before;

		if (argc != 3)
			return 2;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		if ([NSWorkspace.sharedWorkspace.frontmostApplication
		    .bundleIdentifier isEqual:@"com.apple.loginwindow"]) {
			fputs("Unlock the macOS desktop before running menu "
			    "checks.\n", stderr);
			return 2;
		}
		directory = [NSString stringWithUTF8String:argv[2]];
		report = [directory
		    stringByAppendingPathComponent:@"fixture.json"];
		[NSFileManager.defaultManager removeItemAtPath:report
		    error:nil];
		original = NSWorkspace.sharedWorkspace.frontmostApplication;
		url = [NSURL fileURLWithPath:
		    [NSString stringWithUTF8String:argv[1]] isDirectory:YES];
		if (![[NSBundle bundleWithURL:url].bundleIdentifier
		    isEqual:@"org.mak4.test.panel-reopen"]) {
			fputs("Expected the dedicated mak4 fixture bundle\n",
			    stderr);
			[original activateWithOptions:0];
			return 2;
		}
		before = fullscreen(original.processIdentifier);
		@try {
			pid_t host = panelPID();
			NSWorkspaceOpenConfiguration *configuration =
			    NSWorkspaceOpenConfiguration.configuration;
			__block NSError *launchError = nil;
			__block BOOL launched = NO;
			NSDate *deadline;
			NSDictionary *initial, *after;
			AXUIElementRef application, button = NULL;
			AXError pressed;
			NSDate *settle;
			id restored;

			/*
			 * A normal windowless app, never a fullscreen fixture.
			 * Save and reuse the existing foreground app/Space for
			 * restoration, without toggling fullscreen.
			 */
			configuration.activates = NO;
			configuration.hides = YES;
			configuration.arguments = @[report];
			configuration.allowsRunningApplicationSubstitution = NO;
			[NSWorkspace.sharedWorkspace openApplicationAtURL:url
			    configuration:configuration
			    completionHandler:^(NSRunningApplication *app,
			    NSError *error) {
				fixture = app;
				launchError = error;
				launched = YES;
			    }];
			deadline = [NSDate dateWithTimeIntervalSinceNow:10];
			while (!launched && deadline.timeIntervalSinceNow > 0)
				pump();
			require(launched && !launchError && fixture,
			    "Cannot launch dedicated fixture");
			while (!readJSON(report) &&
			    deadline.timeIntervalSinceNow > 0)
				pump();
			initial = readJSON(report);
			require(initial &&
			    ![initial[@"visibleWindow"] boolValue],
			    "Fixture did not start windowless");
			application = AXUIElementCreateApplication(host);
			while (!button && deadline.timeIntervalSinceNow > 0) {
				button = taskButton(application,
				    fixture.localizedName, 0);
				if (!button)
					pump();
			}
			CFRelease(application);
			require(button != NULL,
			    "Fixture task missing from installed panel "
			    "accessibility");
			pressed = AXUIElementPerformAction(button,
			    kAXPressAction);
			CFRelease(button);
			require(pressed == kAXErrorSuccess,
			    "Installed panel task press failed");
			while ([readJSON(report)[@"reopens"]
			    unsignedIntegerValue] <
			    [initial[@"reopens"] unsignedIntegerValue] + 1 &&
			    deadline.timeIntervalSinceNow > 0)
				pump();
			after = readJSON(report);
			require([after[@"pid"] isEqual:initial[@"pid"]],
			    "Panel launched another instance");
			require([after[@"reopens"] unsignedIntegerValue] >
			    [initial[@"reopens"] unsignedIntegerValue] &&
			    [after[@"visibleWindow"] boolValue],
			    "Panel did not deliver reopen to the windowless "
			    "application");
			[original activateWithOptions:0];
			settle = [NSDate dateWithTimeIntervalSinceNow:2];
			while (NSWorkspace.sharedWorkspace.frontmostApplication
			    .processIdentifier !=
			    original.processIdentifier &&
			    settle.timeIntervalSinceNow > 0)
				pump();
			restored = fullscreen(original.processIdentifier);
			require(NSWorkspace.sharedWorkspace.frontmostApplication
			    .processIdentifier == original.processIdentifier,
			    "Original foreground application was not restored");
			require(before == NSNull.null ||
			    [before isEqual:restored],
			    "Original fullscreen state changed");
			puts("PASS: installed panel task reopened the "
			    "windowless app with the same PID; original "
			    "foreground/fullscreen restored");
			return 0;
		} @catch (NSException *error) {
			fprintf(stderr, "%s\n", error.reason.UTF8String);
			return 1;
		} @finally {
			if (fixture &&
			    [fixture.bundleIdentifier
			    isEqual:@"org.mak4.test.panel-reopen"] &&
			    [fixture.bundleURL.URLByStandardizingPath
			    isEqual:url.URLByStandardizingPath])
				[fixture terminate];
			[original activateWithOptions:0];
		}
	}
}
