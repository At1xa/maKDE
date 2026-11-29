#define TEST_APPKIT
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
#include "../src/dock/minimize-target.h"
#include "../src/panel/minimize-targets.h"

@interface TargetButton : NSObject @property NSRect iconRect; @end
@implementation TargetButton - (NSRect)convertRect:(NSRect)r toView:(NSView *)v { (void)v; return r; } @end
@interface TargetApplet : NSObject @property NSArray *items, *taskButtons; @property unsigned layouts; @end
@implementation TargetApplet - (void)layoutSubtreeIfNeeded { ++_layouts; } @end
@interface TargetView : NSObject @property TargetApplet *taskApplet; @end
@implementation TargetView @end
@interface TargetScreen : NSObject @property NSRect frame; @end
@implementation TargetScreen @end
@interface TargetBackground : NSObject @property NSRect baseFrame; @end
@implementation TargetBackground - (NSRect)baseFrameAtIndex:(NSUInteger)i { (void)i; return _baseFrame; } @end
@interface TargetWindow : NSObject
@property NSRect frame; @property id screen; @property TargetView *view; @property BOOL active, visible;
@end
@implementation TargetWindow
- (instancetype)init { if ((self = [super init])) _visible = YES; return self; }
- (BOOL)isOnActiveSpace { return _active; }
- (BOOL)isVisible { return _visible; }
- (NSRect)convertRectToScreen:(NSRect)r { r.origin.x += _frame.origin.x; r.origin.y += _frame.origin.y; return r; }
@end
@interface TargetHost : NSObject { TargetBackground *_background; } @property NSArray *windows; @end
@implementation TargetHost
- (void)setBackground:(TargetBackground *)bg { _background = bg; }
- (TargetView *)viewIn:(TargetWindow *)w { return w.view; }
@end

static TargetWindow *mk_win(id scr, NSRect f, TargetButton *b, NSRect icon, NSArray *items) {
	TargetWindow *w = [TargetWindow new]; TargetApplet *a = [TargetApplet new]; TargetView *v = [TargetView new];
	b.iconRect = icon; a.items = items; a.taskButtons = @[b]; v.taskApplet = a;
	w.screen = scr; w.frame = f; w.active = YES; w.view = v;
	return w;
}

static void check_q(TargetHost *h, const void *buf, size_t len, size_t exp, struct Mak4MinimizeTarget *out) {
	CFDataRef req = buf ? CFDataCreate(NULL, buf, (CFIndex)len) : NULL;
	CFDataRef data = mak4_minimize_targets_query((__bridge void *)h, req);
	if (req) CFRelease(req);
	CHECK(data && (size_t)CFDataGetLength(data) == exp * sizeof(*out));
	if (out && exp) memcpy(out, CFDataGetBytePtr(data), sizeof(*out));
	CFRelease(data);
}

int main(void) {
	@autoreleasepool {
		TargetHost *host = [TargetHost new];
		TargetButton *b1 = [TargetButton new], *b2 = [TargetButton new];
		TargetScreen *scr2 = [TargetScreen new];
		TargetBackground *bg = [TargetBackground new];
		struct Mak4MinimizeTarget t;
		struct Mak4MinimizeQuery q;
		ProcessSerialNumber psn;
		int (*resolve)(int, void *) = dlsym(RTLD_DEFAULT, "GetProcessForPID");
		NSScreen *mainScr;
		TargetWindow *w1, *w2;
		unsigned layouts;
		double top;

		[NSApplication sharedApplication];
		CHECK(resolve && !resolve(getpid(), &psn) && (mainScr = NSScreen.screens.firstObject));
		top = NSMaxY(mainScr.frame);
		w1 = mk_win(mainScr, NSMakeRect(100, 200, 400, 48), b1, NSMakeRect(3, 4, 20, 20), @[@{@"pids": @[@(getpid()), @2147483647]}]);
		host.windows = @[w1]; check_q(host, NULL, 0, 1, &t);
		CHECK(t.icon.origin.x == 103 && t.icon.origin.y == top - 224 && t.icon.size.width == 20 && t.icon.size.height == 20 &&
		    t.screen.origin.x == mainScr.frame.origin.x && t.screen.origin.y == top - NSMaxY(mainScr.frame) &&
		    t.psn[0] == psn.highLongOfPSN && t.psn[1] == psn.lowLongOfPSN && w1.view.taskApplet.layouts == 1);

		scr2.frame = NSMakeRect(mainScr.frame.origin.x - 1200, mainScr.frame.origin.y, 1200, 800);
		w2 = mk_win(scr2, NSMakeRect(mainScr.frame.origin.x - 500, mainScr.frame.origin.y + 300, 400, 48),
		    b2, NSMakeRect(8, 6, 22, 22), @[@{@"role": @"spacer"}, @{@"pids": @[@(getpid())]}]);
		host.windows = @[w1, w2]; check_q(host, NULL, 0, 2, NULL);

		q = (struct Mak4MinimizeQuery){ { psn.highLongOfPSN, psn.lowLongOfPSN },
		    NSMakeRect(scr2.frame.origin.x + 100, top - NSMaxY(scr2.frame) + 100, 300, 200) };
		check_q(host, &q, sizeof(q), 1, &t); CHECK(t.icon.origin.x == scr2.frame.origin.x + 708);
		q.bounds = mainScr.frame; q.bounds.origin.y = top - NSMaxY(mainScr.frame);
		check_q(host, &q, sizeof(q), 1, &t); CHECK(t.icon.origin.x == 103);
		q.psn[0] ^= 1; check_q(host, &q, sizeof(q), 0, NULL); check_q(host, "bad", 3, 0, NULL);

		host.windows = @[w1]; layouts = w1.view.taskApplet.layouts; w1.active = NO;
		check_q(host, NULL, 0, 0, NULL); CHECK(w1.view.taskApplet.layouts == layouts);
		w1.active = YES; b1.iconRect = NSZeroRect;
		check_q(host, NULL, 0, 0, NULL); CHECK(w1.view.taskApplet.layouts == layouts + 1);

		bg.baseFrame = NSMakeRect(0, top - 56, 400, 56); [host setBackground:bg];
		w1.visible = NO; w1.frame = NSMakeRect(0, top - 8, 400, 56); b1.iconRect = NSMakeRect(20, 17, 32, 32);
		check_q(host, NULL, 0, 1, &t);
		CHECK(t.icon.origin.x == 20 && t.icon.origin.y >= t.screen.origin.y &&
		    CGRectGetMaxY(t.icon) <= CGRectGetMaxY(t.screen) && fabs(t.icon.origin.y - 7.0) < 0.01);

		[host setBackground:nil]; w1.frame = NSMakeRect(-100, top + 20, 400, 56); check_q(host, NULL, 0, 1, &t);
		CHECK(t.icon.origin.x >= t.screen.origin.x && t.icon.origin.y >= t.screen.origin.y && CGRectGetMaxY(t.icon) <= CGRectGetMaxY(t.screen));
	}
	puts("PASS: minimize target coordinates, query filtering, inactive windows and empty icons");
	return 0;
}
