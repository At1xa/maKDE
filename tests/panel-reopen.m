#define TEST_APPKIT
#include "helpers.h"
#import <ApplicationServices/ApplicationServices.h>

static void pump(void) { [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]]; }

static NSDictionary *readJSON(NSString *path) {
	NSData *data = [NSData dataWithContentsOfFile:path];
	return data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
}

static id attribute(AXUIElementRef element, CFStringRef key) {
	CFTypeRef value = NULL;
	AXUIElementCopyAttributeValue(element, key, &value);
	return CFBridgingRelease(value);
}

static AXUIElementRef taskButton(AXUIElementRef element, NSString *label, unsigned depth) {
	if ([attribute(element, kAXRoleAttribute) isEqual:(id)kAXButtonRole] &&
	    ([attribute(element, kAXTitleAttribute) isEqual:label] ||
	     [attribute(element, kAXDescriptionAttribute) isEqual:label]))
		return (AXUIElementRef)CFRetain(element);
	if (depth >= 10) return NULL;
	for (id child in (attribute(element, kAXChildrenAttribute) ?: @[])) {
		AXUIElementRef found = taskButton((__bridge AXUIElementRef)child, label, depth + 1);
		if (found) return found;
	}
	return NULL;
}

static void require(int condition, const char *message) {
	if (!condition) @throw [NSException exceptionWithName:@"PanelReopen" reason:@(message) userInfo:nil];
}

static pid_t panelPID(void) {
	CFMessagePortRef host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	CFDataRef reply = NULL;
	int pid = 0;
	require(host != NULL, "Installed panel is required");
	SInt32 result = CFMessagePortSendRequest(host, 1, NULL, 0.5, 0.5, kCFRunLoopDefaultMode, &reply);
	CFRelease(host);
	require(result == kCFMessagePortSuccess && reply, "Installed panel did not respond");
	NSString *text = [[NSString alloc] initWithData:(__bridge NSData *)reply encoding:NSUTF8StringEncoding];
	CFRelease(reply);
	require(sscanf(text.UTF8String, "PASS: panel host replies; pid=%d", &pid) == 1 && pid > 0, "Invalid installed panel identity");
	return pid;
}

static id fullscreen(pid_t pid) {
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFTypeRef window = NULL, value = NULL;
	AXError error = AXUIElementCopyAttributeValue(app, kAXFocusedWindowAttribute, &window);
	if (error == kAXErrorSuccess && window)
		error = AXUIElementCopyAttributeValue((AXUIElementRef)window, CFSTR("AXFullScreen"), &value);
	id result = error == kAXErrorSuccess && value && CFGetTypeID(value) == CFBooleanGetTypeID() ? (__bridge id)value : NSNull.null;
	if (window) CFRelease(window);
	CFRelease(app);
	if (value) CFRelease(value);
	return result;
}

int main(int argc, char **argv) {
	@autoreleasepool {
		if (argc != 3) return 2;
		test_app_init(0);
		if ([NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier isEqual:@"com.apple.loginwindow"]) {
			fputs("Unlock the macOS desktop before running menu checks.\n", stderr);
			return 2;
		}
		NSString *directory = [NSString stringWithUTF8String:argv[2]];
		NSString *report = [directory stringByAppendingPathComponent:@"fixture.json"];
		[NSFileManager.defaultManager removeItemAtPath:report error:nil];
		NSRunningApplication *original = NSWorkspace.sharedWorkspace.frontmostApplication;
		__block NSRunningApplication *fixture = nil;
		NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]] isDirectory:YES];
		if (![[NSBundle bundleWithURL:url].bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"]) {
			fputs("Expected the dedicated mak4 fixture bundle\n", stderr);
			[original activateWithOptions:0];
			return 2;
		}
		id before = fullscreen(original.processIdentifier);
		@try {
			pid_t host = panelPID();
			NSWorkspaceOpenConfiguration *cfg = NSWorkspaceOpenConfiguration.configuration;
			__block NSError *launchError = nil;
			__block BOOL launched = NO;
			/* Normal windowless app, never a fullscreen fixture; restore existing foreground app/Space. */
			cfg.activates = NO; cfg.hides = YES; cfg.arguments = @[report];
			cfg.allowsRunningApplicationSubstitution = NO;
			[NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:cfg
			    completionHandler:^(NSRunningApplication *app, NSError *error) {
				fixture = app; launchError = error; launched = YES;
			}];
			NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:10];
			while (!launched && deadline.timeIntervalSinceNow > 0) pump();
			require(launched && !launchError && fixture, "Cannot launch dedicated fixture");
			while (!readJSON(report) && deadline.timeIntervalSinceNow > 0) pump();
			NSDictionary *initial = readJSON(report);
			require(initial && ![initial[@"visibleWindow"] boolValue], "Fixture did not start windowless");
			AXUIElementRef application = AXUIElementCreateApplication(host), button = NULL;
			while (!button && deadline.timeIntervalSinceNow > 0) {
				button = taskButton(application, fixture.localizedName, 0);
				if (!button) pump();
			}
			CFRelease(application);
			require(button != NULL, "Fixture task missing from installed panel accessibility");
			AXError pressed = AXUIElementPerformAction(button, kAXPressAction);
			CFRelease(button);
			require(pressed == kAXErrorSuccess, "Installed panel task press failed");
			while ([readJSON(report)[@"reopens"] unsignedIntegerValue] < [initial[@"reopens"] unsignedIntegerValue] + 1 &&
			    deadline.timeIntervalSinceNow > 0)
				pump();
			NSDictionary *after = readJSON(report);
			require([after[@"pid"] isEqual:initial[@"pid"]], "Panel launched another instance");
			require([after[@"reopens"] unsignedIntegerValue] > [initial[@"reopens"] unsignedIntegerValue] &&
			    [after[@"visibleWindow"] boolValue], "Panel did not deliver reopen to the windowless application");
			[original activateWithOptions:0];
			NSDate *settle = [NSDate dateWithTimeIntervalSinceNow:2];
			while (NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != original.processIdentifier &&
			    settle.timeIntervalSinceNow > 0)
				pump();
			id restored = fullscreen(original.processIdentifier);
			require(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier == original.processIdentifier,
			    "Original foreground application was not restored");
			require(before == NSNull.null || [before isEqual:restored], "Original fullscreen state changed");
			puts("PASS: installed panel task reopened the windowless app with the same PID; original foreground/fullscreen restored");
			return 0;
		} @catch (NSException *error) {
			fprintf(stderr, "%s\n", error.reason.UTF8String);
			return 1;
		} @finally {
			if (fixture && [fixture.bundleIdentifier isEqual:@"org.mak4.test.panel-reopen"] &&
			    [fixture.bundleURL.URLByStandardizingPath isEqual:url.URLByStandardizingPath])
				[fixture terminate];
			[original activateWithOptions:0];
		}
	}
}
