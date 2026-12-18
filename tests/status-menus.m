/* Exercise the real bridge with a local stand-in for AppKit's XPC client. */
#define TEST_FOUNDATION
#include "helpers.h"
#ifdef MKD_STATUS_UNIT_SUITE
#define mkd_remote_own_port sm_test_remote_own_port
#define mkd_remote_encode sm_test_remote_encode
#define mkd_remote_publish sm_test_remote_publish
#define mkd_remote_popup sm_test_remote_popup
#endif
#include "../src/menubar/status-menus.c"

static unsigned begins, triggers, closes, ends, notices, closed_notices;
static unsigned publishes, orig_sets, acks;
static uint64_t last_closed, last_nav_serial, last_ack_serial, last_ack_gen;
static int last_popup_pid, last_nav_dir, last_pub_pid, last_source;
static int last_ack_ok, last_pub_open;
static int allow_publish, fail_trigger, defer_trigger;
static double last_pub_end;
static NSUInteger last_pub_surfs, last_ctx_count;
static unsigned int last_ctx0;
static NSArray *last_pub_titles;
static CGRect last_frame;
static CGPoint last_loc;
static void (^deferred_done)(id, id);

id
mkd_remote_own_port(void)
{
	return @"local";
}

id
mkd_remote_encode(id value)
{
	return value;
}

void
mkd_remote_publish(const char *kind, id message)
{
	NSArray *surfs;

	CHECK(allow_publish);
	CHECK(kind && !strcmp(kind, "menu"));
	publishes++;
	last_pub_pid = [message[@"pid"] intValue];
	last_pub_end = [message[@"end"] doubleValue];
	surfs = message[@"surfaces"];
	last_pub_surfs = surfs.count;
	[last_pub_titles release];
	last_pub_titles = nil;
	if (surfs.count) {
		NSMutableArray *t = [NSMutableArray array];
		last_pub_open = [surfs[0][@"open"] intValue];
		for (NSDictionary *entry in surfs[0][@"titles"])
			[t addObject:entry[@"title"]];
		last_pub_titles = [t copy];
	} else {
		last_pub_open = -1;
	}
}

void
mkd_remote_popup(id message)
{
	last_popup_pid = [message[@"pid"] intValue];
	if ([message[@"kind"] isEqual:@"navigate"]) {
		last_nav_dir = [message[@"direction"] intValue];
		last_nav_serial = [message[@"id"] unsignedLongLongValue];
		notices++;
	} else if ([message[@"kind"] isEqual:@"menu-ack"]) {
		last_ack_serial = [message[@"id"] unsignedLongLongValue];
		last_ack_gen = [message[@"gen"] unsignedLongLongValue];
		last_ack_ok = [message[@"ok"] intValue];
		acks++;
	} else {
		CHECK([message[@"kind"] isEqual:@"menu"]);
		CHECK(![message[@"open"] intValue]);
		last_closed = [message[@"id"] unsignedLongLongValue];
		closed_notices++;
	}
}

@interface MenuContent : NSObject {
@public
	id title;
}
@end

@implementation MenuContent
- (id)title { return title; }
- (void)dealloc
{
	[title release];
	[super dealloc];
}
@end

@interface MenuItem : NSObject {
@public
	unsigned long long tags;
	id itemID;
	id content;
}
@end

@implementation MenuItem
- (unsigned long long)tags { return tags; }
- (id)itemID { return itemID; }
- (id)content { return content; }
- (void)dealloc
{
	[itemID release];
	[content release];
	[super dealloc];
}
@end

@interface MenuFence : NSObject {
@public
	unsigned invalidated;
}
@end

@implementation MenuFence
- (void)invalidate { invalidated++; }
@end

@interface MenuPeer : NSObject {
@public
	int pid;
	uint64_t psn;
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
	last_frame = [frames[current.item] rectValue];
}
- (void)triggerActionForItemID:(id)item source:(NSNumber *)source
    eventLocation:(NSValue *)location contextIDs:(NSArray *)contexts
    completionHandler:(void (^)(id, id))done
{
	CHECK([item isEqual:current.item]);
	last_source = source.intValue;
	last_loc = location.pointValue;
	last_ctx_count = contexts.count;
	last_ctx0 = contexts.count ? [contexts[0] unsignedIntValue] : 0;
	triggers++;
	if (defer_trigger) {
		if (deferred_done)
			Block_release(deferred_done);
		deferred_done = Block_copy(done);
		return;
	}
	done(nil, fail_trigger ? @"failed" : nil);
}
@end

static MenuItem *
make_item(unsigned long long tags, id iid, id title, int has_content)
{
	MenuItem *it = [MenuItem new];

	it->tags = tags;
	it->itemID = [iid retain];
	if (has_content) {
		MenuContent *c = [MenuContent new];
		c->title = [title retain];
		it->content = c;
	}
	return [it autorelease];
}

static void
orig_set_spy(id self, SEL cmd, id items, id handler)
{
	(void)self;
	(void)cmd;
	(void)items;
	orig_sets++;
	if (handler)
		((void (^)(id))handler)(nil);
}

static void
reset_counters(void)
{
	begins = triggers = closes = ends = notices = closed_notices = 0;
	publishes = orig_sets = acks = 0;
	last_closed = last_nav_serial = last_ack_serial = last_ack_gen = 0;
	last_popup_pid = last_nav_dir = last_pub_pid = last_source = 0;
	last_ack_ok = 0;
	last_pub_open = -1;
	last_pub_end = 0;
	last_pub_surfs = last_ctx_count = 0;
	last_ctx0 = 0;
	last_frame = CGRectZero;
	last_loc = CGPointZero;
	fail_trigger = defer_trigger = 0;
	if (deferred_done) {
		Block_release(deferred_done);
		deferred_done = NULL;
	}
	[last_pub_titles release];
	last_pub_titles = nil;
}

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

static void
init_peer_offsets(void)
{
	off_pid = ivar_getOffset(
		class_getInstanceVariable(MenuPeer.class, "pid"));
	off_psn = ivar_getOffset(
		class_getInstanceVariable(MenuPeer.class, "psn"));
	off_conn = ivar_getOffset(
		class_getInstanceVariable(MenuPeer.class, "connection"));
}

static void
test_apple_filtering_and_items(void)
{
	MenuPeer *peer = [MenuPeer new];
	NSMutableArray *list = [NSMutableArray array];
	NSMutableArray *many = [NSMutableArray array];
	struct mb_app *app;
	unsigned i;
	__block int cb_ran = 0;

	reset_counters();
	allow_publish = 1;
	active = 1;
	peer->pid = 42;
	peer->psn = 0x1042ULL;
	peer->connection = peer;

	/* tags & 1, U+F8FF, "Apple", missing ID/content/title must be cut. */
	[list addObject:make_item(1, @"t1", @"File", 1)];
	[list addObject:make_item(3, @"t3", @"Edit", 1)];
	[list addObject:make_item(2, @"ok0", @"File", 1)];
	[list addObject:make_item(0, @"ap1", @"\xef\xa3\xbf", 1)];
	[list addObject:make_item(0, @"ap2", @"Apple", 1)];
	[list addObject:make_item(0, @"ap3", @"Apple Pay", 1)];
	[list addObject:make_item(0, nil, @"NoID", 1)];
	[list addObject:make_item(0, @"nc", nil, 0)];
	[list addObject:make_item(0, @"et", @"", 1)];
	[list addObject:make_item(0, @"nt", nil, 1)];
	[list addObject:make_item(0, @"ok1", @"Edit", 1)];

	hk_set_items(peer, NULL, list, ^(id err) {
		CHECK(!err);
		cb_ran = 1;
	});
	drain();
	CHECK(cb_ran == 1);
	app = find_app_pid(42, 0);
	CHECK(app && app->nitems == 3 && app->psn == 0x1042ULL);
	CHECK(find_app_psn(0x1042ULL) == app && !find_app_psn(0));
	CHECK(app->published == 1 && publishes == 1 && last_pub_pid == 42);
	CHECK(last_pub_end == 0.0 && last_pub_surfs == 1);
	CHECK([last_pub_titles isEqual:(@[@"File", @"Apple Pay", @"Edit"])]);
	CHECK([app->items[0].item_id isEqual:@"ok0"]);
	CHECK([app->items[1].item_id isEqual:@"ap3"]);
	CHECK([app->items[2].item_id isEqual:@"ok1"]);

	/* Republish emits live apps only while active. */
	mkd_status_menus_republish();
	CHECK(publishes == 2);

	/* MAX_ITEMS cap truncates to 64. */
	for (i = 0; i < MAX_ITEMS + 6; i++)
		[many addObject:make_item(
			0, [NSString stringWithFormat:@"i%u", i],
			[NSString stringWithFormat:@"M%u", i], 1)];
	apply_mb_items(42, 0x1042ULL, peer, many);
	CHECK(app->nitems == MAX_ITEMS && publishes == 3);

	/* All-filtered list withdraws cleanly (end == -1.0). */
	apply_mb_items(42, 0x1042ULL, peer, @[
		make_item(1, @"a", @"File", 1),
		make_item(0, @"b", @"\xef\xa3\xbf", 1),
		make_item(0, @"c", @"Apple", 1)
	]);
	CHECK(app->nitems == 0 && app->published == 0 && publishes == 4);
	CHECK(last_pub_end == -1.0 && last_pub_surfs == 0);

	/* Republish skips apps with zero items. */
	mkd_status_menus_republish();
	CHECK(publishes == 4);

	/* Stop replays orig_set for dirty live app and resets table. */
	__atomic_store_n(&hook_orig[HK_SET_ITEMS], (IMP)orig_set_spy,
	                 __ATOMIC_RELEASE);
	mkd_status_menus_stop();
	__atomic_store_n(&hook_orig[HK_SET_ITEMS], NULL, __ATOMIC_RELEASE);
	CHECK(orig_sets == 1 && !active && mkd_status_menus_count() == 0);
	/* Stop while inactive is a no-op. */
	mkd_status_menus_stop();
	[peer release];
}

static void
test_commit_active_removal_and_width_clamp(void)
{
	static const struct {
		double x, y, w, h;
		unsigned ctx;
		double fx, fw, lx, ly;
	} slots[] = {
		{ 100, 8, 50, 48, 7, 110, 30, 125, 32 },
		{ 100, 8, 20, 48, 7, 110, 0, 110, 32 },
		{ 100, 8, 19.5, 48, 0, 110, 0, 109.75, 32 },
		{ 40, 10, 1, 24, 0, 50, 0, 40.5, 22 },
	};
	MenuPeer *peer = [MenuPeer new];
	MenuPeer *other = [MenuPeer new];
	char buf[128];
	size_t i;

	reset_counters();
	allow_publish = 1;
	active = 1;
	peer->pid = 42;
	peer->connection = peer;
	other->pid = 99;
	other->connection = other;

	apply_mb_items(42, 1, peer, @[
		make_item(0, @"a", @"File", 1),
		make_item(0, @"b", @"Edit", 1),
		make_item(0, @"c", @"View", 1)
	]);

	/* Verify width >= 20 and width < 20 inset clamp + contextIDs. */
	for (i = 0; i < TEST_LEN(slots); i++) {
		snprintf(buf, sizeof(buf),
		         "42 0 %.2f %.2f %.2f %.2f %u 0 %zu",
		         slots[i].x, slots[i].y, slots[i].w, slots[i].h,
		         slots[i].ctx, i + 1);
		CHECK(request(buf));
		drain();
		CHECK(CGRectEqualToRect(
			last_frame,
			CGRectMake(slots[i].fx, slots[i].y, slots[i].fw,
			           slots[i].h)));
		CHECK(CGPointEqualToPoint(
			last_loc, CGPointMake(slots[i].lx, slots[i].ly)));
		if (slots[i].ctx)
			CHECK(last_ctx_count == 1 &&
			      last_ctx0 == slots[i].ctx);
		else
			CHECK(last_ctx_count == 0);
	}
	mkd_status_menus_close();
	reset_counters();

	/* Open item @"c" (index 2). */
	CHECK(request("42 2 100 8 50 48 7 0 10"));
	drain();
	CHECK(current.pid == 42 && [current.item isEqual:@"c"]);

	/* Reordering that keeps @"c" (now index 0) preserves session. */
	apply_mb_items(42, 1, peer, @[
		make_item(0, @"c", @"View", 1),
		make_item(0, @"d", @"Window", 1)
	]);
	CHECK(current.pid == 42 && [current.item isEqual:@"c"]);
	CHECK(!closes && !ends && !last_closed);

	/* Hovering same item @"c" at new index 0 is a no-op PASS. */
	CHECK(!strcmp(mkd_status_menus_open("42 0 100 8 50 48 7 2 10"),
	              "PASS: current menu item.\n"));
	CHECK(triggers == 1);

	/* Updating a different PID does not disturb active session. */
	apply_mb_items(99, 2, other, @[ make_item(0, @"x", @"Help", 1) ]);
	CHECK(current.pid == 42 && [current.item isEqual:@"c"] && !closes);

	/* Removing active item @"c" from PID 42 dismisses session. */
	apply_mb_items(42, 1, peer, @[ make_item(0, @"a", @"File", 1) ]);
	CHECK(current.pid == 0 && closes == 1 && ends == 1);
	CHECK(last_closed == 10 && closed_notices == 1);

	/* Committing empty list while active also dismisses and withdraws. */
	CHECK(request("42 0 100 8 50 48 7 0 11"));
	drain();
	apply_mb_items(42, 1, peer, @[]);
	CHECK(current.pid == 0 && closes == 2 && ends == 2);
	CHECK(last_closed == 11 && last_pub_end == -1.0);

	mkd_status_menus_stop();
	[peer release];
	[other release];
}

static void
test_session_fsm(void)
{
	static const char *const bad_args[] = {
		"42 0",
		"0 0 100 8 50 48 7 0 1",
		"-1 0 100 8 50 48 7 0 1",
		"42 -1 100 8 50 48 7 0 1",
		"42 0 100 8 50 48 7 0 0",
		"42 0 100 8 0 48 7 0 1",
		"42 0 100 8 50 0 7 0 1",
		"42 0 nan 8 50 48 7 0 1",
		"42 0 100 inf 50 48 7 0 1",
		"42 0 100 8 50 48 7 1 1",
		"42 0 100 8 50 48 7 4 1",
		"42 0 100 8 50 48 7 -1 1",
	};
	MenuPeer *peer = [MenuPeer new];
	MenuPeer *other = [MenuPeer new];
	MenuFence *fence = [MenuFence new];
	struct mb_app *app;
	const char *hover = "42 1 100 8 50 48 7 2 1";
	const char *kbnav = "42 0 100 8 50 48 7 3 1";
	__block id sid = nil, other_sid = nil;
	__block int hi_done = 0, stop_done = 0;
	size_t i;

	reset_counters();
	allow_publish = 0; /* Hover/tracking must never republish titles. */
	active = 0;
	CHECK(!strcmp(mkd_status_menus_open("42 0 100 8 50 48 7 0 1"),
	              "ERROR: Global Menu inactive.\n"));

	peer->pid = 42;
	peer->connection = peer;
	other->pid = 77;
	other->connection = other;
	app = find_app_pid(42, 1);
	objc_storeWeak(&app->cc_weak, peer);
	app->items = calloc(2, sizeof(*app->items));
	app->nitems = 2;
	app->items[0].item_id = @"a";
	app->items[1].item_id = @"b";
	active = 1;

	/* NULL and malformed arguments. */
	CHECK(!request(NULL));
	for (i = 0; i < TEST_LEN(bad_args); i++)
		CHECK(!strcmp(mkd_status_menus_open(bad_args[i]),
		              "ERROR: malformed remote-open.\n"));

	/* Hover / keyboard nav before click rejected. */
	CHECK(!request(hover) && !request(kbnav) && !triggers);

	/* Unavailable item on click sends close notice. */
	CHECK(!request("42 9 100 8 50 48 7 0 50"));
	CHECK(last_popup_pid == 42 && last_closed == 50 && !current.pid);
	CHECK(!request("999 0 100 8 50 48 7 0 51"));
	CHECK(last_popup_pid == 999 && last_closed == 51);
	last_closed = 0;

	/* Open session (click, source 0), bind session, set highlight. */
	CHECK(request("42 0 100 8 50 48 7 0 1"));
	hk_start_trk(peer, NULL, @"native", ^(id token, id err) {
		CHECK(token && !err);
		sid = [token retain];
	});
	/* Wrong-PID start_trk returns token without clobbering current. */
	hk_start_trk(other, NULL, @"other", ^(id token, id err) {
		CHECK(token && !err);
		other_sid = [token retain];
	});
	hk_set_hi(peer, NULL, @"a", @NO, fence, ^(id err) {
		CHECK(!err);
		hi_done = 1;
	});
	drain();
	CHECK(fence->invalidated == 1 && hi_done == 1);
	CHECK([current.session isEqual:sid]);

	/* Hover switch to item 1, repeat hover (no-op), keyboard switch. */
	CHECK(request(hover) && request(hover));
	CHECK(begins == 1 && triggers == 2 && last_source == 2);
	CHECK(request(kbnav));
	CHECK(begins == 1 && triggers == 3 && last_source == 3);
	CHECK(!closes && !ends);

	/* Wrong PID/serial hover rejected without dropping live session. */
	CHECK(!request("77 0 100 8 50 48 7 2 1"));
	CHECK(!request("42 1 100 8 50 48 7 2 999"));
	CHECK(current.pid == 42 && current.serial == 1);

	/* Navigation notices: dir 1 -> 1, dir 0 -> 0, wrong pid ignored. */
	hk_nav(peer, NULL, @1, nil);
	drain();
	CHECK(notices == 1 && last_nav_dir == 1 && last_nav_serial == 1);
	hk_nav(peer, NULL, @0, nil);
	drain();
	CHECK(notices == 2 && last_nav_dir == 0);
	hk_nav(other, NULL, @1, nil);
	drain();
	CHECK(notices == 2);

	/* Stale/nil/wrong-PID stop_trk must not end session. */
	hk_stop_trk(peer, NULL, @"obsolete", nil);
	hk_stop_trk(peer, NULL, nil, nil);
	hk_stop_trk(other, NULL, sid, nil);
	drain();
	CHECK(current.pid == 42 && !last_closed);

	/* Matching stop_trk ends session without closeMenuForItemID. */
	hk_stop_trk(peer, NULL, sid, ^(id err) {
		CHECK(!err);
		stop_done = 1;
	});
	drain();
	CHECK(stop_done == 1 && !current.pid && last_closed == 1);
	CHECK(!closes && !ends && !request(hover));

	/* Hover on out-of-range index ends session via end_menu(0). */
	CHECK(request("42 0 100 8 50 48 7 0 2"));
	drain();
	CHECK(!request("42 5 100 8 50 48 7 2 2"));
	CHECK(!current.pid && last_closed == 2 && !closes && !ends);

	/* New click while open closes prior session via end_menu(1). */
	CHECK(request("42 0 100 8 50 48 7 0 3"));
	CHECK(request("42 1 100 8 50 48 7 0 4"));
	drain();
	CHECK(closes == 1 && ends == 1 && last_closed == 3);
	CHECK(current.serial == 4 && [current.item isEqual:@"b"]);

	/* Explicit close dismisses active session. */
	mkd_status_menus_close();
	CHECK(closes == 2 && ends == 2 && last_closed == 4 && !current.pid);

	/* Stale trigger completion error must not kill a newer session. */
	defer_trigger = 1;
	CHECK(request("42 0 100 8 50 48 7 0 5"));
	CHECK(deferred_done != NULL);
	{
		void (^stale)(id, id) = deferred_done;
		deferred_done = NULL;
		defer_trigger = 0;
		CHECK(request("42 1 100 8 50 48 7 0 6"));
		stale(nil, @"stale-error");
		Block_release(stale);
	}
	drain();
	CHECK(current.pid == 42 && current.serial == 6);
	mkd_status_menus_close();

	/* Current trigger completion error dismisses active session. */
	fail_trigger = 1;
	CHECK(request("42 0 100 8 50 48 7 0 7"));
	drain();
	CHECK(!current.pid && last_closed == 7);

	mkd_status_menus_stop();
	[sid release];
	[other_sid release];
	[fence release];
	[peer release];
	[other release];
}

static void
test_max_apps_weak_reclamation(void)
{
	MenuPeer *peers[MAX_APPS];
	struct mb_app *a, *reclaimed;
	size_t i;

	reset_counters();
	allow_publish = 1;
	active = 1;
	CHECK(!find_app_pid(0, 1) && !find_app_pid(-7, 1));

	for (i = 0; i < MAX_APPS; i++) {
		peers[i] = [MenuPeer new];
		peers[i]->pid = (int)(1000 + i);
		peers[i]->connection = peers[i];
		a = find_app_pid((pid_t)(1000 + i), 1);
		CHECK(a == &apps[i] && a->pid == (pid_t)(1000 + i));
		objc_storeWeak(&a->cc_weak, peers[i]);
	}
	CHECK(mkd_status_menus_count() == MAX_APPS);
	/* All slots have live peers: creating a new app must fail. */
	@autoreleasepool {
		CHECK(!find_app_pid(2000, 1));
	}

	/* Give slot 37 items so reclamation exercises app_reset_slot. */
	@autoreleasepool {
		apply_mb_items(1037, 0x37ULL, peers[37],
		               @[ make_item(0, @"old", @"Old", 1) ]);
	}
	CHECK(apps[37].nitems == 1 && apps[37].published == 1);

	/* Drop peer 37 so its weak reference zeroes out. */
	@autoreleasepool {
		[peers[37] release];
		peers[37] = nil;
		CHECK(!objc_loadWeak(&apps[37].cc_weak));
	}

	/* Next creation must reclaim slot 37 cleanly. */
	@autoreleasepool {
		reclaimed = find_app_pid(2000, 1);
	}
	CHECK(reclaimed == &apps[37]);
	CHECK(reclaimed->pid == 2000 && !reclaimed->nitems && !reclaimed->psn);
	CHECK(!reclaimed->published && !find_app_pid(1037, 0));
	CHECK(mkd_status_menus_count() == MAX_APPS);

	/* Reclaim fails again once slot 37 holds a live peer. */
	peers[37] = [MenuPeer new];
	objc_storeWeak(&reclaimed->cc_weak, peers[37]);
	@autoreleasepool {
		CHECK(!find_app_pid(2001, 1));
	}

	mkd_status_menus_stop();
	for (i = 0; i < MAX_APPS; i++)
		[peers[i] release];
}

static id
fake_to_nsstring(uint64_t w0, uint64_t w1)
{
	(void)w1;
	switch (w0) {
	case 1: return [[NSString alloc] initWithUTF8String:"\xef\xa3\xbf"];
	case 2: return [[NSString alloc] initWithUTF8String:"Apple"];
	case 3: return [[NSString alloc] initWithUTF8String:""];
	case 4: return [[NSString alloc] initWithUTF8String:"s-ok"];
	case 5: return [[NSString alloc] initWithUTF8String:"Window"];
	case 6: return [[NSString alloc] initWithUTF8String:"s-skip"];
	default: return nil;
	}
}

static void
put_u64(char *p, size_t off, uint64_t v)
{
	memcpy(p + off, &v, sizeof(v));
}

static void
put_i64(char *p, size_t off, int64_t v)
{
	memcpy(p + off, &v, sizeof(v));
}

static void
put_ptr(char *p, size_t off, const void *v)
{
	memcpy(p + off, &v, sizeof(v));
}

static void
test_swift_memory_boundaries(void)
{
	struct swift_dict sd;
	char *tiny, *dbuf, *isa_buf, *meta_buf, *vwt_buf, *abuf, *trunc;
	uint64_t *keys;
	void *vals;
	struct mb_app *a;
	MenuPeer *peer = [MenuPeer new];
	size_t stride_val = 0x38;

	reset_counters();
	allow_publish = 1;
	active = 1;

	/* swift_dict_open boundary & malformed checks. */
	tiny = calloc(1, 16);
	dbuf = calloc(1, 0x50);
	keys = calloc(4, sizeof(uint64_t));
	vals = calloc(4, sizeof(void *));
	CHECK(tiny && dbuf && keys && vals);

	CHECK(!swift_dict_open(NULL, &sd));
	CHECK(!swift_dict_open(dbuf + 1, &sd));
	CHECK(!swift_dict_open(tiny, &sd));

	/* count <= 0 and count > 1024 rejected. */
	put_i64(dbuf, 0x10, 0);
	dbuf[0x20] = 2;
	put_ptr(dbuf, 0x30, keys);
	put_ptr(dbuf, 0x38, vals);
	CHECK(!swift_dict_open(dbuf, &sd));
	put_i64(dbuf, 0x10, -1);
	CHECK(!swift_dict_open(dbuf, &sd));
	put_i64(dbuf, 0x10, 1025);
	CHECK(!swift_dict_open(dbuf, &sd));

	/* scale > 14 rejected. */
	put_i64(dbuf, 0x10, 1);
	dbuf[0x20] = 15;
	CHECK(!swift_dict_open(dbuf, &sd));

	/* NULL / unaligned keys or vals rejected. */
	dbuf[0x20] = 0;
	put_ptr(dbuf, 0x30, NULL);
	CHECK(!swift_dict_open(dbuf, &sd));
	put_ptr(dbuf, 0x30, (const char *)keys + 1);
	CHECK(!swift_dict_open(dbuf, &sd));
	put_ptr(dbuf, 0x30, keys);
	put_ptr(dbuf, 0x38, NULL);
	CHECK(!swift_dict_open(dbuf, &sd));
	put_ptr(dbuf, 0x38, (const char *)vals + 4);
	CHECK(!swift_dict_open(dbuf, &sd));

	/* Valid min (count=1, scale=0) and max (count=1024, scale=14). */
	put_ptr(dbuf, 0x38, vals);
	CHECK(swift_dict_open(dbuf, &sd));
	CHECK(sd.count == 1 && sd.nbuck == 1 && sd.keys == keys &&
	      sd.vals == vals && sd.bmap == (const uint64_t *)(dbuf + 0x40));
	put_i64(dbuf, 0x10, 1024);
	dbuf[0x20] = 14;
	CHECK(swift_dict_open(dbuf, &sd));
	CHECK(sd.count == 1024 && sd.nbuck == 16384);

	/* dict_value_stride boundary checks. */
	isa_buf = calloc(1, 0xc8);
	meta_buf = calloc(1, 0x20);
	vwt_buf = calloc(1, 0x60);
	CHECK(isa_buf && meta_buf && vwt_buf);
	CHECK(dict_value_stride(NULL) == 0);
	CHECK(dict_value_stride(dbuf + 1) == 0);
	CHECK(dict_value_stride(tiny) == 0);
	put_ptr(dbuf, 0x00, NULL);
	CHECK(dict_value_stride(dbuf) == 0);
	put_ptr(dbuf, 0x00, isa_buf + 1);
	CHECK(dict_value_stride(dbuf) == 0);
	put_ptr(dbuf, 0x00, isa_buf);
	put_ptr(isa_buf, 0xb8, NULL);
	CHECK(dict_value_stride(dbuf) == 0);
	put_ptr(isa_buf, 0xb8, meta_buf + 9);
	CHECK(dict_value_stride(dbuf) == 0);
	put_ptr(isa_buf, 0xb8, meta_buf + 8);
	put_ptr(meta_buf, 0x00, NULL);
	CHECK(dict_value_stride(dbuf) == 0);
	put_ptr(meta_buf, 0x00, vwt_buf + 1);
	CHECK(dict_value_stride(dbuf) == 0);
	put_ptr(meta_buf, 0x00, vwt_buf);
	memcpy(vwt_buf + 0x48, &stride_val, sizeof(stride_val));
	CHECK(dict_value_stride(dbuf) == stride_val);

	/* snapshot_app_items boundary & filtering checks. */
	peer->pid = 55;
	peer->connection = peer;
	a = find_app_pid(55, 1);
	objc_storeWeak(&a->cc_weak, peer);

	abuf = calloc(1, 0x20 + 7 * 56);
	trunc = calloc(1, 0x20 + 2 * 56);
	CHECK(abuf && trunc);

	/* Rejected calls must not publish. */
	snapshot_app_items(NULL, abuf, fake_to_nsstring);
	snapshot_app_items(a, NULL, fake_to_nsstring);
	snapshot_app_items(a, abuf + 1, fake_to_nsstring);
	snapshot_app_items(a, abuf, NULL);
	snapshot_app_items(a, tiny, fake_to_nsstring);
	put_i64(abuf, 0x10, 0);
	snapshot_app_items(a, abuf, fake_to_nsstring);
	put_i64(abuf, 0x10, -1);
	snapshot_app_items(a, abuf, fake_to_nsstring);
	put_i64(abuf, 0x10, MAX_ITEMS + 1);
	snapshot_app_items(a, abuf, fake_to_nsstring);
	put_i64(trunc, 0x10, 10);
	snapshot_app_items(a, trunc, fake_to_nsstring);
	CHECK(publishes == 0 && a->nitems == 0);

	/* Valid 7-entry buffer exercising every filter branch. */
	put_i64(abuf, 0x10, 7);
	/* 0: tags & 1 -> skipped */
	put_u64(abuf, 0x20 + 0 * 56 + 0x00, 4);
	put_u64(abuf, 0x20 + 0 * 56 + 0x10, 5);
	put_u64(abuf, 0x20 + 0 * 56 + 0x28, 1);
	/* 1: ctag != 0 (image) -> skipped */
	put_u64(abuf, 0x20 + 1 * 56 + 0x00, 4);
	put_u64(abuf, 0x20 + 1 * 56 + 0x10, 5);
	abuf[0x20 + 1 * 56 + 0x20] = 1;
	/* 2: U+F8FF Apple title -> skipped */
	put_u64(abuf, 0x20 + 2 * 56 + 0x00, 6);
	put_u64(abuf, 0x20 + 2 * 56 + 0x10, 1);
	/* 3: "Apple" title -> skipped */
	put_u64(abuf, 0x20 + 3 * 56 + 0x00, 6);
	put_u64(abuf, 0x20 + 3 * 56 + 0x10, 2);
	/* 4: empty title -> skipped */
	put_u64(abuf, 0x20 + 4 * 56 + 0x00, 6);
	put_u64(abuf, 0x20 + 4 * 56 + 0x10, 3);
	/* 5: nil itemID -> skipped */
	put_u64(abuf, 0x20 + 5 * 56 + 0x00, 0);
	put_u64(abuf, 0x20 + 5 * 56 + 0x10, 5);
	/* 6: tags=2, valid id/title -> kept */
	put_u64(abuf, 0x20 + 6 * 56 + 0x00, 4);
	put_u64(abuf, 0x20 + 6 * 56 + 0x10, 5);
	put_u64(abuf, 0x20 + 6 * 56 + 0x28, 2);

	snapshot_app_items(a, abuf, fake_to_nsstring);
	CHECK(publishes == 1 && a->nitems == 1);
	CHECK([a->items[0].item_id isEqual:@"s-ok"]);
	CHECK([a->items[0].title isEqual:@"Window"]);
	CHECK([last_pub_titles isEqual:@[@"Window"]]);

	mkd_status_menus_stop();
	free(tiny);
	free(dbuf);
	free(keys);
	free(vals);
	free(isa_buf);
	free(meta_buf);
	free(vwt_buf);
	free(abuf);
	free(trunc);
	[peer release];
}

static void
pump_main_fence(void)
{
	__block int done = 0;

	dispatch_async(dispatch_get_main_queue(), ^{
	  done = 1;
	});
	CHECK(test_pump_runloop_until(^BOOL{
		return done != 0;
	}, 1));
}

static void
test_hover_switch_guards(void)
{
	MenuPeer *peer = [MenuPeer new];
	__block id sid1 = nil, sid2 = nil, cur_sid = nil;
	char buf[128];
	unsigned i;

	reset_counters();
	allow_publish = 1;
	active = 1;
	peer->pid = 42;
	peer->psn = 0x42ULL;
	peer->connection = peer;

	/* T6: initial publish, then same-titles setItems: suppressed. */
	apply_mb_items(42, 0x42ULL, peer, @[
		make_item(0, @"a", @"File", 1),
		make_item(0, @"b", @"Edit", 1),
		make_item(0, @"c", @"View", 1)
	]);
	CHECK(publishes == 1 && last_pub_open == -1);
	apply_mb_items(42, 0x42ULL, peer, @[
		make_item(0, @"a", @"File", 1),
		make_item(0, @"b", @"Edit", 1),
		make_item(0, @"c", @"View", 1)
	]);
	CHECK(publishes == 1);

	/* T1: stop_trk before start_trk during switch keeps session alive. */
	CHECK(request("42 0 100 8 50 48 7 0 100 1"));
	hk_start_trk(peer, NULL, @"a", ^(id tok, id err) {
		CHECK(tok && !err);
		sid1 = [tok retain];
	});
	drain();
	CHECK(acks == 1 && last_ack_serial == 100 && last_ack_gen == 1 &&
	      last_ack_ok == 1 && [current.session isEqual:sid1] &&
	      [current.confirmed_item isEqual:@"a"]);

	defer_trigger = 1;
	CHECK(request("42 1 160 8 50 48 7 2 100 2"));
	CHECK(current.switching == 1 && deferred_done != NULL);
	hk_stop_trk(peer, NULL, sid1, nil);
	pump_main_fence();
	CHECK(current.pid == 42 && !closed_notices && !current.session &&
	      current.stopped_during_sw == 1);
	{
		void (^d)(id, id) = deferred_done;
		deferred_done = NULL;
		d(nil, nil);
		Block_release(d);
	}
	pump_main_fence();
	CHECK(current.pid == 42 && !closed_notices && acks == 2 &&
	      last_ack_gen == 2 && last_ack_ok == 1 &&
	      current.switching == 0 && current.stop_grace_tmr != NULL);
	hk_start_trk(peer, NULL, @"b", ^(id tok, id err) {
		CHECK(tok && !err);
		sid2 = [tok retain];
	});
	drain();
	CHECK(current.pid == 42 && !closed_notices &&
	      current.stop_grace_tmr == NULL && !current.stopped_during_sw &&
	      [current.session isEqual:sid2] &&
	      [current.confirmed_item isEqual:@"b"]);
	cur_sid = [sid2 retain];

	/* T2: 24 rapid alternating switches with mixed stop/start/reuse. */
	for (i = 0; i < 24; i++) {
		unsigned idx = (i % 2 == 0) ? 2 : (i % 4 == 1 ? 0 : 1);
		uint64_t gen = 3ULL + i;
		void (^d)(id, id);

		snprintf(buf, sizeof(buf),
		         "42 %u 100 8 50 48 7 2 100 %llu", idx,
		         (unsigned long long)gen);
		defer_trigger = 1;
		CHECK(request(buf));
		CHECK(current.switching == 1 && deferred_done != NULL);
		d = deferred_done;
		deferred_done = NULL;
		if (i % 3 == 0) {
			/* stop_trk mid-switch, start_trk after done. */
			hk_stop_trk(peer, NULL, cur_sid, nil);
			pump_main_fence();
			CHECK(current.pid == 42 && !closed_notices);
			d(nil, nil);
			Block_release(d);
			pump_main_fence();
			[cur_sid release];
			cur_sid = nil;
			hk_start_trk(peer, NULL, @"sw", ^(id tok, id err) {
				CHECK(tok && !err);
				cur_sid = [tok retain];
			});
			drain();
		} else if (i % 3 == 1) {
			/* start_trk arrives before old stop_trk, then done. */
			id old_sid = cur_sid;

			cur_sid = nil;
			hk_start_trk(peer, NULL, @"sw", ^(id tok, id err) {
				CHECK(tok && !err);
				cur_sid = [tok retain];
			});
			hk_stop_trk(peer, NULL, old_sid, nil);
			[old_sid release];
			d(nil, nil);
			Block_release(d);
			drain();
		} else {
			/* Reused session: neither stop nor start. */
			d(nil, nil);
			Block_release(d);
			drain();
		}
		CHECK(current.pid == 42 && current.serial == 100 &&
		      !closed_notices && current.switching == 0 &&
		      acks == 3 + i && last_ack_gen == gen &&
		      last_ack_ok == 1);
	}
	defer_trigger = 0;

	/* T3: out-of-order hk_start_trk token cannot clobber newer session. */
	{
		uint64_t cur_seq = current.session_seq;
		uint64_t saved_trk = __atomic_load_n(&trk_seq,
		                                     __ATOMIC_RELAXED);
		__block id stale_sid = nil, fresh_sid = nil;

		CHECK(cur_seq >= 2 && [current.session isEqual:cur_sid]);
		__atomic_store_n(&trk_seq, cur_seq - 2, __ATOMIC_RELAXED);
		hk_start_trk(peer, NULL, @"stale", ^(id tok, id err) {
			CHECK(tok && !err);
			stale_sid = [tok retain];
		});
		drain();
		CHECK([current.session isEqual:cur_sid] &&
		      current.session_seq == cur_seq);
		__atomic_store_n(&trk_seq, saved_trk, __ATOMIC_RELAXED);
		hk_start_trk(peer, NULL, @"fresh", ^(id tok, id err) {
			CHECK(tok && !err);
			fresh_sid = [tok retain];
		});
		drain();
		CHECK([current.session isEqual:fresh_sid] &&
		      current.session_seq == saved_trk + 1);
		[cur_sid release];
		cur_sid = fresh_sid;
		[stale_sid release];
	}

	/* T4: transient switch error keeps live session, restores & nacks. */
	{
		id prev_confirmed = [current.confirmed_item retain];
		unsigned next_idx = [prev_confirmed isEqual:@"a"] ? 1 : 0;

		fail_trigger = 1;
		snprintf(buf, sizeof(buf), "42 %u 100 8 50 48 7 2 100 50",
		         next_idx);
		CHECK(request(buf));
		drain();
		CHECK(current.pid == 42 && !closed_notices && !closes &&
		      current.switching == 0 &&
		      [current.item isEqual:prev_confirmed] &&
		      last_ack_gen == 50 && last_ack_ok == 0);
		fail_trigger = 0;
		[prev_confirmed release];
	}

	/* T6b: dynamic setItems: publishes updated open index (not -1). */
	CHECK(request("42 2 220 8 50 48 7 2 100 51"));
	drain();
	CHECK([current.item isEqual:@"c"]);
	apply_mb_items(42, 0x42ULL, peer, @[
		make_item(0, @"a", @"File", 1),
		make_item(0, @"x", @"Format", 1),
		make_item(0, @"b", @"Edit", 1),
		make_item(0, @"c", @"View", 1)
	]);
	CHECK(publishes == 2 && last_pub_open == 3);
	apply_mb_items(42, 0x42ULL, peer, @[
		make_item(0, @"a", @"File", 1),
		make_item(0, @"x", @"Format", 1),
		make_item(0, @"b", @"Edit", 1),
		make_item(0, @"c", @"View", 1)
	]);
	CHECK(publishes == 2);

	/* T5: genuine dismissal mid-switch fires after 120ms grace timer. */
	defer_trigger = 1;
	CHECK(request("42 0 100 8 50 48 7 2 100 52"));
	CHECK(current.switching == 1 && deferred_done != NULL);
	hk_stop_trk(peer, NULL, cur_sid, nil);
	pump_main_fence();
	{
		void (^d)(id, id) = deferred_done;
		deferred_done = NULL;
		d(nil, nil);
		Block_release(d);
	}
	pump_main_fence();
	CHECK(current.pid == 42 && !closed_notices &&
	      current.stop_grace_tmr != NULL);
	drain();
	CHECK(!current.pid && closed_notices == 1 && last_closed == 100 &&
	      !closes && current.stop_grace_tmr == NULL);

	mkd_status_menus_stop();
	[sid1 release];
	[sid2 release];
	[cur_sid release];
	[peer release];
}

int
test_status_menus(void)
{
	@autoreleasepool {
		init_peer_offsets();
		test_apple_filtering_and_items();
		test_commit_active_removal_and_width_clamp();
		test_session_fsm();
		test_hover_switch_guards();
		test_max_apps_weak_reclamation();
		test_swift_memory_boundaries();
		reset_counters();
	}
	puts("PASS: status-menus filtering, reclamation, clamp, FSM "
	     "and Swift ABI");
	return 0;
}

#ifndef MKD_STATUS_UNIT_SUITE
int
main(void)
{
	return test_status_menus();
}
#endif
