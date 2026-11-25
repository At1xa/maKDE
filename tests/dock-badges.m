/*
 * Badge path into the panel: a real AppKit client's NSDockTile label reaches
 * mak4-dockd (redirected to an isolated name), MAK4DockBadges and the task
 * model.
 */
#import "../src/panel/dock-badges.h"
#import "../src/panel/dock-items.h"
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdio.h>
#include <unistd.h>

@interface MAK4DockBadges (BatchFixture)
- (void)consume:(NSData *)data;
@end

static unsigned failures;

static void
check(int pass, const char *name)
{
	printf("%s: %s\n", pass ? "PASS" : "FAIL", name);
	if (!pass)
		++failures;
}

static int
waitFor(BOOL (^done)(void))
{
	NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:5];

	while (!done() && deadline.timeIntervalSinceNow > 0)
		[NSRunLoop.mainRunLoop runUntilDate:
		    [NSDate dateWithTimeIntervalSinceNow:0.02]];
	return done();
}

static NSData *
json(NSString *text)
{
	return [text dataUsingEncoding:NSUTF8StringEncoding];
}

@interface BadgeFixtureItems : MAK4DockItems
@property(nonatomic, copy) NSArray *sourceApplications;
@end

@implementation BadgeFixtureItems
- (NSDictionary *)readPreferences
{
	return @{};
}

- (NSArray *)runningApplications
{
	return self.sourceApplications ?: @[];
}
@end

static NSString *
badgeOf(MAK4DockItems *model, NSString *url)
{
	NSDictionary *item;

	for (item in model.items)
		if ([item[@"url"] isEqual:url])
			return item[@"badge"];
	return nil;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		MAK4DockBadges *parser, *badges;
		BadgeFixtureItems *model;
		__block NSUInteger changes = 0;
		__block NSUInteger readies = 0;
		__weak MAK4DockBadges *weakParser;
		NSString *service;
		NSError *error = nil;
		NSNumber *exitWithBadge;

		if (argc != 4) {
			fputs("usage: dock-badges-test MAK4_DOCKD "
			    "CLIENT_PROBE REDIRECT_DYLIB\n", stderr);
			return 2;
		}
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];

		parser = [[MAK4DockBadges alloc] initWithDaemon:@"/nonexistent"
		    service:@"org.mak4.dockd.unused"];
		parser.changed = ^(NSDictionary *unused) {
			(void)unused;
			++changes;
		};
		[parser receive:json(@"{\"pid\":40,\"pidVersion\":1,"
		    "\"label\":\"3\",\"event\":\"set\"}")];
		[parser receive:json(@"{\"pid\":40,\"pidVersion\":2,"
		    "\"label\":null,\"event\":\"exit\"}")];
		check([parser.badges isEqual:@{@40: @"3"}],
		    "An exit for another incarnation of a reused pid keeps "
		    "the badge");
		[parser receive:json(@"not json")];
		[parser receive:json(@"{\"pid\":-1,\"pidVersion\":1,"
		    "\"label\":\"x\",\"event\":\"set\"}")];
		[parser receive:json(@"{\"pid\":40,\"pidVersion\":1,"
		    "\"label\":\"3\",\"event\":\"set\"}")];
		check(changes == 1,
		    "Malformed and repeated events publish nothing");
		[parser receive:json(@"{\"pid\":40,\"pidVersion\":1,"
		    "\"label\":null,\"event\":\"clear\"}")];
		check(!parser.badges.count && changes == 2,
		    "A clear from the owning incarnation removes the badge");
		parser.ready = ^{ ++readies; };
		[parser receive:json(@"{\"event\":\"listening\"}")];
		[parser receive:json(@"{\"event\":\"serving\"}")];
		check(readies == 1 && changes == 2,
		    "The listening line reports readiness and changes no badge");

		[parser consume:json(@"{\"pid\":40,\"pidVersion\":1,"
		    "\"label\":\"1\",\"event\":\"set\"}\ninvalid\n"
		    "{\"pid\":40,\"pidVersion\":1,\"label\":\"2\","
		    "\"event\":\"set\"}\n{\"pid\":40,")];
		check(changes == 4 && [parser.badges[@40] isEqual:@"2"],
		    "A batch publishes valid events in order and retains its "
		    "partial final line");
		[parser consume:json(@"\"pidVersion\":1,\"label\":\"3\","
		    "\"event\":\"set\"}\n")];
		check(changes == 5 && [parser.badges[@40] isEqual:@"3"],
		    "The next read completes a split badge event exactly once");
		weakParser = parser;
		parser.changed = ^(NSDictionary *labels) {
			if ([labels[@40] isEqual:@"4"])
				[weakParser stop];
		};
		[parser consume:json(@"{\"pid\":40,\"pidVersion\":1,"
		    "\"label\":\"4\",\"event\":\"set\"}\n"
		    "{\"pid\":40,\"pidVersion\":1,\"label\":\"5\","
		    "\"event\":\"set\"}\n")];
		check(!parser.badges.count,
		    "Stopping from a callback discards the remaining batch");

		service = [NSString stringWithFormat:
		    @"org.mak4.dockd.test.badges.%d", getpid()];
		badges = [[MAK4DockBadges alloc] initWithDaemon:@(argv[1])
		    service:service];
		model = [BadgeFixtureItems new];
		[model start];
		badges.changed = ^(NSDictionary *labels) {
			model.badges = labels;
		};
		check([badges start:&error] && badges.running,
		    "Panel starts its badge daemon as a child");
		check(waitFor(^BOOL {
			mach_port_t port = MACH_PORT_NULL;
			BOOL found = bootstrap_look_up(bootstrap_port,
			    service.UTF8String, &port) == KERN_SUCCESS;

			if (found)
				mach_port_deallocate(mach_task_self(), port);
			return found;
		}), "Badge daemon publishes its service");
		for (exitWithBadge in @[@NO, @YES]) {
			NSTask *client = [NSTask new];
			NSMutableDictionary *environment;
			NSPipe *input;
			NSString *url;

			client.executableURL = [NSURL fileURLWithPath:@(argv[2])];
			client.arguments = exitWithBadge.boolValue ?
			    @[@"--label", @"12", @"--hold",
			    @"--exit-with-badge"] :
			    @[@"--label", @"12", @"--hold"];
			environment = [NSProcessInfo.processInfo.environment
			    mutableCopy];
			environment[@"DYLD_INSERT_LIBRARIES"] = @(argv[3]);
			environment[@"MAK4_DOCK_TEST_SERVICE"] = service;
			client.environment = environment;
			input = [NSPipe pipe];
			client.standardInput = input;
			client.standardOutput =
			    NSFileHandle.fileHandleWithNullDevice;
			if (![client launchAndReturnError:&error]) {
				check(0, "launch native badge client");
				break;
			}
			url = [NSString stringWithFormat:
			    @"file:///Applications/Badge%d.app",
			    client.processIdentifier];
			model.sourceApplications = @[@{
				@"url": url,
				@"bundleIdentifier": @"test.badge",
				@"pid": @(client.processIdentifier),
				@"active": @NO,
				@"hidden": @NO
			}];
			[model refresh];
			check(waitFor(^BOOL {
				return [badgeOf(model, url) isEqual:@"12"];
			}), exitWithBadge.boolValue ?
			    "Second client's badge reaches its task" :
			    "Native client's badge reaches its task in the "
			    "panel model");
			if (exitWithBadge.boolValue)
				[input.fileHandleForWriting closeFile];
			else
				[input.fileHandleForWriting writeData:
				    [@"c" dataUsingEncoding:
				    NSUTF8StringEncoding]];
			check(waitFor(^BOOL {
				return badgeOf(model, url) == nil;
			}), exitWithBadge.boolValue ?
			    "Owner exit removes the task badge" :
			    "Native clear removes the task badge");
			[input.fileHandleForWriting closeFile];
			[client waitUntilExit];
		}
		[badges stop];
		check(!badges.running,
		    "Stopping the panel stops its badge daemon");
		check([badges start:&error] && badges.running,
		    "Immediate restart starts a new child after the old "
		    "service is released");
		check(waitFor(^BOOL {
			mach_port_t port = MACH_PORT_NULL;
			BOOL found = bootstrap_look_up(bootstrap_port,
			    service.UTF8String, &port) == KERN_SUCCESS;

			if (found)
				mach_port_deallocate(mach_task_self(), port);
			return found;
		}) && badges.running,
		    "Restarted child owns the service and survives stale "
		    "termination callbacks");
		[badges stop];
		check(waitFor(^BOOL {
			mach_port_t port = MACH_PORT_NULL;
			BOOL found = bootstrap_look_up(bootstrap_port,
			    service.UTF8String, &port) == KERN_SUCCESS;

			if (found)
				mach_port_deallocate(mach_task_self(), port);
			return !found;
		}), "Badge daemon releases its service");
		[model stop];
		puts(failures ? "Dock badges: FAILED" : "Dock badges: passed");
		return failures ? 1 : 0;
	}
}
