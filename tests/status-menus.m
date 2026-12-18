/* Exercise the real bridge with a local stand-in for AppKit's XPC client. */
#define TEST_FOUNDATION
#include "helpers.h"
#include "../src/menubar/status-menus.c"

static unsigned begins, triggers, closes, ends, notices;
static uint64_t last_closed;
static int fail_trigger;
static CGRect frame;

id mkd_remote_own_port(void) { return @"local"; }
id mkd_remote_encode(id value) { return value; }
void mkd_remote_publish(const char *kind, id message)
{
	(void)kind;
	(void)message;
	CHECK(0); /* Hover must not republish the title list. */
}

void
mkd_remote_popup(id message)
{
	CHECK([message[@"pid"] intValue] == 42);
	if ([message[@"kind"] isEqual:@"navigate"]) {
		CHECK([message[@"direction"] intValue] == 1);
		notices++;
	} else {
		CHECK(![message[@"open"] intValue]);
		last_closed = [message[@"id"] unsignedLongLongValue];
	}
}

@interface MenuPeer : NSObject {
@public
	int pid;
	id connection;
}
@end

@implementation MenuPeer
- (id)remoteTarget { return self; }
- (void)menuTrackingSessionDidBegin { begins++; }
- (void)menuTrackingSessionDidEnd { ends++; }
- (void)closeMenuForItemID:(id)item source:(NSNumber *)source
{
	CHECK([item isEqual:current.item] && source.intValue == 5);
	closes++;
}
- (void)layoutDidUpdateWithFrames:(NSDictionary *)frames
{
	CHECK(frames.count == 1);
	frame = [frames[current.item] rectValue];
}
- (void)triggerActionForItemID:(id)item source:(NSNumber *)source
    eventLocation:(NSValue *)location contextIDs:(NSArray *)contexts
    completionHandler:(void (^)(id, id))done
{
	CHECK([item isEqual:current.item] && [contexts isEqual:@[@7]]);
	CHECK(source.intValue == 0 || source.intValue == 2);
	CHECK(CGPointEqualToPoint(location.pointValue, CGPointMake(125, 32)));
	CHECK(CGRectEqualToRect(frame, CGRectMake(110, 8, 30, 48)));
	triggers++;
	done(nil, fail_trigger ? @"failed" : nil);
}
@end

static void
drain(void)
{
	CHECK(test_pump_runloop_until(^BOOL{
	  return !dispatch_group_wait(mkd_calls(), DISPATCH_TIME_NOW);
	}, 1));
}

static int
request(const char *args)
{
	return !strncmp(mkd_status_menus_open(args), "PASS", 4);
}

int
main(void)
{
	@autoreleasepool {
		MenuPeer *peer = [MenuPeer new];
		struct mb_app *app = find_app_pid(42, 1);
		const char *hover = "42 1 100 8 50 48 7 2 1";
		__block id sid = nil;
		void (^started)(id, id) = ^(id token, id error) {
		  CHECK(token && !error);
		  sid = token;
		};

		peer->pid = 42;
		peer->connection = peer;
		off_pid = ivar_getOffset(class_getInstanceVariable(MenuPeer.class, "pid"));
		off_conn = ivar_getOffset(class_getInstanceVariable(MenuPeer.class, "connection"));
		objc_storeWeak(&app->cc_weak, peer);
		app->items = calloc(2, sizeof(*app->items));
		app->nitems = 2;
		app->items[0].item_id = @"a";
		app->items[1].item_id = @"b";
		active = 1;
		CHECK(!request(hover) && !triggers);
		CHECK(request("42 0 100 8 50 48 7 0 1"));
		hk_start_trk(peer, NULL, @"native", started);
		hk_set_hi(peer, NULL, @"a", @NO, nil, nil);
		drain();
		CHECK(request(hover) && request(hover));
		CHECK(begins == 1 && triggers == 2 && !closes && !ends);
		hk_nav(peer, NULL, @1, nil);
		hk_stop_trk(peer, NULL, @"obsolete", nil);
		drain();
		CHECK(notices == 1 && current.pid && !last_closed);
		hk_stop_trk(peer, NULL, sid, nil);
		drain();
		CHECK(!current.pid && last_closed == 1 && !request(hover));
		CHECK(request("42 0 100 8 50 48 7 0 2"));
		CHECK(!request(hover));
		mkd_status_menus_close();
		CHECK(closes == 1 && ends == 1 && last_closed == 2);
		fail_trigger = 1;
		CHECK(request("42 0 100 8 50 48 7 0 3"));
		drain();
		CHECK(!current.pid && last_closed == 3);
		mkd_status_menus_stop();
		[peer release];
	}
	puts("PASS: click-gated menu switching, native sessions and dismissal");
	return 0;
}
