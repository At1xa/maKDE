#define TEST_APPKIT
#include "helpers.h"
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>

#include "../src/objc.h"
#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-lifecycle.h"

@interface NSWindow (BackingFixture)
- (instancetype)initForStatusItem:(NSStatusItem *)item;
@end

@interface NSStatusItem (LifecycleFixture)
- (NSScreen *)screen;
- (NSRect)_approximatedWindowFrame;
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar length:(double)length
    priority:(NSInteger)priority systemInsertOrder:(NSInteger)order activeItem:(NSStatusItem *)activeItem;
@end

@interface LifecycleSubclass : NSStatusItem
@end
@implementation LifecycleSubclass
@end

@interface LifecycleOwnedView : NSView
@end
@implementation LifecycleOwnedView
@end

@interface LifecycleWindowAwareView : NSView
@property unsigned movedToWindow, backingChanges, appearanceChanges;
@property NSInteger lastWindowNumber;
@end
@implementation LifecycleWindowAwareView
- (void)viewDidMoveToWindow {
	[super viewDidMoveToWindow];
	if (self.window) { self.movedToWindow++; self.lastWindowNumber = self.window.windowNumber; }
}
- (void)viewDidChangeBackingProperties { [super viewDidChangeBackingProperties]; self.backingChanges++; }
- (void)viewDidChangeEffectiveAppearance { [super viewDidChangeEffectiveAppearance]; self.appearanceChanges++; }
@end

@interface LifecycleKVOView : NSView
@property unsigned windowObservations, frameObservations;
@end
@implementation LifecycleKVOView { BOOL _observing; }
- (instancetype)initWithFrame:(NSRect)frame {
	if ((self = [super initWithFrame:frame])) {
		[self addObserver:self forKeyPath:@"window" options:0 context:NULL];
		[self addObserver:self forKeyPath:@"frame" options:0 context:NULL];
		_observing = YES;
	}
	return self;
}
- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
	(void)object; (void)change; (void)context;
	if ([key isEqual:@"window"]) self.windowObservations++;
	else if ([key isEqual:@"frame"]) self.frameObservations++;
}
- (void)viewDidMoveToWindow { [super viewDidMoveToWindow]; }
- (void)dealloc {
	if (_observing) {
		[self removeObserver:self forKeyPath:@"window"];
		[self removeObserver:self forKeyPath:@"frame"];
	}
}
@end

@interface LifecycleWindowSubclass : NSStatusItem
@property BOOL initializedWithWindow;
@property unsigned activations;
- (void)activate:(id)sender;
@end
@implementation LifecycleWindowSubclass
- (void)activate:(id)sender { (void)sender; self.activations++; }
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar length:(double)length priority:(NSInteger)priority
    systemInsertOrder:(NSInteger)order activeItem:(NSStatusItem *)activeItem {
	Ivar window;
	self = [super _initWithStatusBar:bar length:length priority:priority systemInsertOrder:order activeItem:activeItem];
	window = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	if (self) _initializedWithWindow = object_getIvar(self, window) != nil;
	return self;
}
@end

static unsigned changes, attachments, workerallocations, unexpecteddispose;
static IMP allocation, attachment;
static int failallocation, failattachment, constructiondepth, constructionthrows;
static NSStatusItem *disposalitem;

static Ivar status_fwindow(void) { return class_getInstanceVariable(NSStatusItem.class, "_fWindow"); }
static id init_item(Class cls, id bar, double len, NSInteger pri, NSInteger ord) {
	return [[cls alloc] _initWithStatusBar:bar length:len priority:pri systemInsertOrder:ord activeItem:nil];
}
static Method backing_alloc_method(void) {
	return class_getInstanceMethod(objc_getClass("NSStatusBarWindow"), @selector(initForStatusItem:));
}
static void wait_window_gone(NSInteger a, NSInteger b) {
	for (unsigned i = 0; i < 10 && (test_server_has_window(a) || (b > 0 && test_server_has_window(b))); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, NO);
}

static void changed(void) { ++changes; }
static id allocate(id __attribute__((ns_consumed)) self, SEL selector, id item) __attribute__((ns_returns_retained));
static id allocate(id __attribute__((ns_consumed)) self, SEL selector, id item) {
	typedef id (*Alloc)(id __attribute__((ns_consumed)), SEL, id) __attribute__((ns_returns_retained));
	return failallocation ? nil : ((Alloc)allocation)(self, selector, item);
}
static void attach(id self, SEL selector, id view) {
	((void (*)(id, SEL, id))attachment)(self, selector, view);
	if (view && failattachment && ++attachments == 2)
		@throw [NSException exceptionWithName:@"FixtureAttachment" reason:@"Second attachment failed" userInfo:nil];
}
static id backingfixture(id __attribute__((ns_consumed)) self, SEL selector, id item) __attribute__((ns_returns_retained));
static id backingfixture(id __attribute__((ns_consumed)) self, SEL selector, id item) {
	(void)selector; (void)item; return self;
}

static void *constructworker(void *context) {
	id backing, item;
	(void)context;
	@autoreleasepool {
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(backing); workerallocations++;
		item = init_item(NSStatusItem.class, nil, 22, 0, 0);
		CHECK(!item);
	}
	return NULL;
}

static id constructfixture(id __attribute__((ns_consumed)) self, SEL selector, id bar, double length,
    NSInteger priority, NSInteger order, id activeitem) __attribute__((ns_returns_retained));
static id constructfixture(id __attribute__((ns_consumed)) self, SEL selector, id bar, double length,
    NSInteger priority, NSInteger order, id activeitem) {
	pthread_t worker;
	id backing, nested;
	(void)self; (void)selector; (void)bar; (void)length; (void)priority; (void)order; (void)activeitem;
	if (!NSThread.isMainThread) return nil;
	if (constructiondepth) {
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(backing); return nil;
	}
	constructiondepth++;
	@try {
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(!backing && !pthread_create(&worker, NULL, constructworker, NULL) && !pthread_join(worker, NULL));
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(!backing);
		nested = init_item(LifecycleWindowSubclass.class, nil, 22, 0, 0);
		CHECK(!nested);
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(!backing);
		if (constructionthrows)
			[NSException raise:@"ConstructionFixture" format:@"init failed"];
	} @finally {
		constructiondepth--;
	}
	return nil;
}

static void constructionthreads(void) {
	Method allocm = backing_alloc_method(),
	    initm = class_getInstanceMethod(NSStatusItem.class, @selector(_initWithStatusBar:length:priority:systemInsertOrder:activeItem:));
	IMP oldalloc, oldinit;
	id item, backing;
	int caught = 0;

	CHECK(allocm && initm);
	oldalloc = method_setImplementation(allocm, (IMP)backingfixture);
	oldinit = method_setImplementation(initm, (IMP)constructfixture);
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	item = init_item(NSStatusItem.class, nil, 22, 0, 0);
	CHECK(!item && workerallocations == 1);
	constructionthrows = 1;
	@try { item = init_item(NSStatusItem.class, nil, 22, 0, 0); }
	@catch (NSException *exception) { CHECK([exception.name isEqual:@"ConstructionFixture"]); caught = 1; }
	CHECK(caught && workerallocations == 2);
	backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
	CHECK(backing && mak4_status_lifecycle_unhook());
	CHECK(method_getImplementation(allocm) == (IMP)backingfixture && method_getImplementation(initm) == (IMP)constructfixture);
	method_setImplementation(allocm, oldalloc);
	method_setImplementation(initm, oldinit);
}

static void unsupporteddispose(id self, SEL selector) { (void)self; (void)selector; ++unexpecteddispose; }
static void rejectnumber(id self, SEL selector, NSInteger number) {
	(void)self; (void)selector;
	CHECK(number == -1 && mak4_status_lifecycle_state(disposalitem)[@"retiredWindow"]);
	@throw [NSException exceptionWithName:@"FixtureDisposal" reason:@"Backing disposal failed" userInfo:nil];
}

static void retainedmodels(void) {
	NSStatusItem *item;
	NSWindow *original, *orphan;
	NSButton *button;
	Class base, unsupported, rejecting;
	NSInteger originalid, orphanid;

	@autoreleasepool {
		item = [NSStatusBar.systemStatusBar statusItemWithLength:32];
		button = item.button; original = button.window; CHECK(original);
		originalid = original.windowNumber;
		orphan = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:item];
		orphanid = orphan.windowNumber;
	}
	CHECK(originalid > 0 && orphanid > 0 && originalid != orphanid);
	CHECK(!mak4_status_dispose_backings((__bridge void *)item, (__bridge void *)original) && original.windowNumber == originalid);
	base = object_getClass(original);
	unsupported = objc_allocateClassPair(base, "LifecycleUnsupportedBacking", 0);
	rejecting = objc_allocateClassPair(base, "LifecycleRejectBacking", 0);
	CHECK(unsupported && rejecting);
	CHECK(class_addMethod(unsupported, sel_registerName("_termWindowIfOwner"), (IMP)unsupporteddispose, "v16@0:8"));
	CHECK(class_addMethod(rejecting, sel_registerName("_setWindowNumber:"), (IMP)rejectnumber, "v24@0:8q16"));
	objc_registerClassPair(unsupported); objc_registerClassPair(rejecting);
	object_setClass(original, unsupported);
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	@autoreleasepool { CHECK(mak4_status_lifecycle_retire(item) && mak4_status_lifecycle_state(item)[@"retiredWindow"] == original); }
	CHECK(!unexpecteddispose && original.windowNumber == originalid);
	object_setClass(original, rejecting);
	disposalitem = item;
	@autoreleasepool { CHECK(mak4_status_lifecycle_state(item)[@"retiredWindow"] == original); }
	CHECK(original.windowNumber == originalid);
	disposalitem = nil; object_setClass(original, base);
	@autoreleasepool { CHECK(!mak4_status_lifecycle_state(item)[@"retiredWindow"]); }
	wait_window_gone(originalid, orphanid);
	CHECK(original.windowNumber == -1 && orphan.windowNumber == -1 &&
	    !test_server_has_window(originalid) && !test_server_has_window(orphanid));
	CHECK(mak4_status_dispose_backings((__bridge void *)item, (__bridge void *)original) && mak4_status_lifecycle_unhook());
	CHECK(object_getIvar(item, status_fwindow()) == button.window && item.button == button &&
	    button.window != original && button.window.windowNumber > 0);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
}

static void inertitems(void) {
	NSStatusItem *item = [NSStatusBar.systemStatusBar statusItemWithLength:24],
	    *removed = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	NSStatusBarButton *button = item.button;
	Method method;
	Ivar window = status_fwindow(), scene = class_getInstanceVariable(object_getClass(item), "_sceneIdentifier");

	CHECK(scene && mak4_status_lifecycle_hook(changed, 1));
	mak4_status_lifecycle_inert(item); mak4_status_lifecycle_inert(removed);
	CHECK(!object_getIvar(item, window) && !button.window);
	item.visible = YES;
	CHECK(!object_getIvar(item, scene) && !object_getIvar(removed, window));
	[NSStatusBar.systemStatusBar removeStatusItem:removed];
	method = backing_alloc_method();
	allocation = method_setImplementation(method, (IMP)allocate);
	failallocation = 1;
	CHECK(!mak4_status_lifecycle_unhook() && !mak4_status_lifecycle_active(item) &&
	    !object_getIvar(item, window) && !button.window);
	failallocation = 0; method_setImplementation(method, allocation);
	CHECK(mak4_status_lifecycle_unhook() && object_getIvar(item, window) &&
	    button.window == object_getIvar(item, window) && !object_getIvar(removed, window));
	[NSStatusBar.systemStatusBar removeStatusItem:item];
}

static void localitem(void) {
	Class local = objc_getClass("NSLocalStatusItem");
	Ivar registration = class_getInstanceVariable(local, "_cgsItem");
	NSStatusItem *item;
	NSStatusBarButton *button;

	CHECK(local && registration && mak4_status_lifecycle_hook(changed, 1));
	item = init_item(local, NSStatusBar.systemStatusBar, 24, 1000, 0);
	button = item.button;
	CHECK(button && !button.window && !object_getIvar(item, registration) && mak4_status_lifecycle_state(item));
	CHECK(mak4_status_lifecycle_unhook() && item.button == button && button.window && object_getIvar(item, registration));
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	puts("PASS: local item suppresses window and registration until restore");
}

static void creationpressure(void) {
	NSMutableArray *items = [NSMutableArray new], *views = [NSMutableArray new];
	NSStatusItem *item;
	NSView *view;
	Ivar window = status_fwindow();
	uint64_t previous = 0, identity;
	unsigned i;

	CHECK(mak4_status_lifecycle_hook(changed, 1));
	for (i = 0; i < 128; i++) {
		@autoreleasepool {
			item = [NSStatusBar.systemStatusBar statusItemWithLength:24];
			view = [[LifecycleOwnedView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
			test_status_set_view(item, view);
			item.visible = i % 2 == 0;
			identity = [mak4_status_lifecycle_state(item)[@"identity"] unsignedLongLongValue];
			CHECK(identity > previous && !object_getIvar(item, window) && !view.window);
			previous = identity;
			[items addObject:item]; [views addObject:view];
		}
	}
	for (i = 0; i < 128; i += 2)
		[NSStatusBar.systemStatusBar removeStatusItem:items[i]];
	CHECK([mak4_status_lifecycle_items() count] == 64 && mak4_status_lifecycle_unhook());
	for (i = 0; i < 128; i++) {
		item = items[i]; view = views[i];
		if (i % 2 == 0) { CHECK(!object_getIvar(item, window) && !view.window); continue; }
		CHECK(test_status_get_view(item) == view && object_getIvar(item, window) && !item.visible);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	mak4_status_lifecycle_clear();
}

static void replacecustom(BOOL translates) {
	NSStatusItem *item = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	NSView *first = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)],
	    *second = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 32, 22)];
	NSLayoutConstraint *firstwidth = [first.widthAnchor constraintEqualToConstant:24],
	    *secondwidth = [second.widthAnchor constraintEqualToConstant:32];
	Method method;

	firstwidth.active = secondwidth.active = YES;
	test_status_set_view(item, first);
	first.translatesAutoresizingMaskIntoConstraints = NO;
	second.translatesAutoresizingMaskIntoConstraints = translates;
	CHECK(mak4_status_lifecycle_hook(changed, 1) && mak4_status_lifecycle_retire(item));
	CHECK(!firstwidth.active && !first.window);
	test_status_set_view(item, second);
	CHECK(mak4_status_lifecycle_state(item)[@"root"] == second && firstwidth.active &&
	    !first.translatesAutoresizingMaskIntoConstraints && !secondwidth.active && !second.window);
	test_status_set_view(item, first);
	CHECK(secondwidth.active && !firstwidth.active && second.translatesAutoresizingMaskIntoConstraints == translates &&
	    !first.window && !second.window);
	test_status_set_view(item, second);
	CHECK(firstwidth.active && !secondwidth.active);
	test_status_set_view(item, nil);
	CHECK(item.button && !item.button.window && firstwidth.active && secondwidth.active &&
	    second.translatesAutoresizingMaskIntoConstraints == translates);
	test_status_set_view(item, second);
	CHECK(!secondwidth.active && !second.window);
	method = class_getInstanceMethod(objc_getClass("NSStatusBarWindow"), sel_registerName("setStatusBarView:"));
	attachment = method_setImplementation(method, (IMP)attach);
	attachments = 1; failattachment = 1;
	CHECK(!mak4_status_lifecycle_unhook() && !secondwidth.active && !second.window &&
	    second.translatesAutoresizingMaskIntoConstraints);
	failattachment = 0; method_setImplementation(method, attachment);
	CHECK(mak4_status_lifecycle_unhook() && test_status_get_view(item) == second && second.window &&
	    firstwidth.active && secondwidth.active && !first.translatesAutoresizingMaskIntoConstraints &&
	    second.translatesAutoresizingMaskIntoConstraints == translates);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	mak4_status_lifecycle_clear();
	puts("PASS: custom-view replacement and restoration retry preserve constraints and autoresizing translation");
}

static void arbitrarycustompressure(void) {
	NSMutableArray *items = [NSMutableArray new], *views = [NSMutableArray new], *models = [NSMutableArray new];
	NSStatusItem *item, *preexisting;
	LifecycleWindowAwareView *aware;
	LifecycleKVOView *kvo;
	NSView *plain;
	NSWindow *model;
	Ivar window = status_fwindow();
	unsigned i;

	/* Pre-existing benign NSStatusItem subclass retires cleanly. */
	preexisting = init_item(LifecycleSubclass.class, NSStatusBar.systemStatusBar, 26, 1000, 0);
	CHECK(object_getIvar(preexisting, window) && mak4_status_lifecycle_hook(changed, 1) &&
	    mak4_status_lifecycle_retire(preexisting) && !object_getIvar(preexisting, window));
	/* Windowless creation with arbitrary window-aware & KVO custom views. */
	for (i = 0; i < 64; i++) {
		@autoreleasepool {
			item = i % 4 == 3 ? init_item(LifecycleSubclass.class, NSStatusBar.systemStatusBar, 28, 1000, 0)
			    : [NSStatusBar.systemStatusBar statusItemWithLength:28];
			CHECK(!object_getIvar(item, window));
			if (i % 3 == 0) {
				aware = [[LifecycleWindowAwareView alloc] initWithFrame:NSMakeRect(0, 0, 28, 22)];
				test_status_set_view(item, aware);
				CHECK(aware.window && aware.window.windowNumber == -1 && aware.movedToWindow > 0 &&
				    aware.lastWindowNumber == -1 && !object_getIvar(item, window));
				mak4_status_lifecycle_place(item, NSMakeRect(100 + i * 2, 500, 28, 48));
				CHECK(NSEqualRects(aware.window.frame, NSMakeRect(100 + i * 2, 500, 28, 48)));
				[views addObject:aware]; [models addObject:aware.window];
			} else if (i % 3 == 1) {
				kvo = [[LifecycleKVOView alloc] initWithFrame:NSMakeRect(0, 0, 28, 22)];
				test_status_set_view(item, kvo);
				CHECK(kvo.window && kvo.window.windowNumber == -1 && kvo.windowObservations > 0 && !object_getIvar(item, window));
				[views addObject:kvo]; [models addObject:kvo.window];
			} else {
				plain = [[LifecycleOwnedView alloc] initWithFrame:NSMakeRect(0, 0, 28, 22)];
				test_status_set_view(item, plain);
				CHECK(!plain.window && !object_getIvar(item, window));
				[views addObject:plain]; [models addObject:NSNull.null];
			}
			[items addObject:item];
		}
	}
	/* Swap window-aware -> plain -> window-aware without native backing. */
	item = items[0]; aware = views[0]; model = models[0];
	plain = [[LifecycleOwnedView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
	test_status_set_view(item, plain);
	CHECK(!plain.window && !object_getIvar(item, window));
	test_status_set_view(item, aware);
	CHECK(aware.window == model && model.windowNumber == -1 && !object_getIvar(item, window));
	for (i = 1; i < 64; i += 2) {
		[NSStatusBar.systemStatusBar removeStatusItem:items[i]];
		if (mak4_status_lifecycle_state(items[i]))
			((void (*)(id, SEL))objc_msgSend)(items[i], sel_registerName("_uninstall"));
	}
	CHECK([mak4_status_lifecycle_items() count] == 33 && mak4_status_lifecycle_unhook() && object_getIvar(preexisting, window));
	[NSStatusBar.systemStatusBar removeStatusItem:preexisting];
	for (i = 0; i < 64; i++) {
		item = items[i];
		if (i % 2 == 1) { CHECK(!object_getIvar(item, window)); continue; }
		CHECK(object_getIvar(item, window) && test_status_get_view(item) == views[i] &&
		    [views[i] window] == object_getIvar(item, window) && [views[i] window].windowNumber > 0);
		if (models[i] != NSNull.null) CHECK([views[i] window] == models[i]);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	mak4_status_lifecycle_clear();
	puts("PASS: arbitrary window-aware/KVO/subclass custom views stay unbacked under creation pressure and restore cleanly");
}

static void existingbuttonsubclass(void) {
	LifecycleWindowSubclass *item;
	NSStatusBarButton *button;
	NSWindow *window;
	Ivar field = status_fwindow();
	NSInteger number;

	@autoreleasepool {
		item = init_item(LifecycleWindowSubclass.class, NSStatusBar.systemStatusBar, 26, 1000, 0);
		CHECK(item.initializedWithWindow);
		button = item.button; button.target = item; button.action = @selector(activate:);
		button.title = @"Fixture"; window = button.window; number = window.windowNumber;
	}
	CHECK(number > 0 && mak4_status_lifecycle_hook(changed, 1));
	@autoreleasepool { CHECK(mak4_status_lifecycle_retire(item)); }
	CHECK(!object_getIvar(item, field) && !button.window);
	wait_window_gone(number, -1);
	CHECK(window.windowNumber == -1 && !test_server_has_window(number) &&
	    item.button == button && button.target == item && button.action == @selector(activate:));
	CHECK([button sendAction:button.action to:button.target] && item.activations == 1 && item.initializedWithWindow);
	CHECK(mak4_status_lifecycle_unhook() && item.button == button && button.window != window &&
	    button.window.windowNumber > 0 && object_getIvar(item, field) == button.window);
	CHECK([button sendAction:button.action to:button.target] && item.activations == 2 && item.initializedWithWindow);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	mak4_status_lifecycle_clear();
	puts("PASS: initialized button subclasses dispose native backing, keep actions and restore without rerunning their initializer");
}

int main(void) {
	@autoreleasepool {
		NSStatusItem *existing, *item, *custom, *next, *owned;
		NSStatusBarButton *button, *nextbutton;
		NSView *view, *ownedview;
		NSLayoutConstraint *fixed;
		__weak NSWindow *ownedwindow;
		NSWindow *original;
		NSRect ownedframe, viewframe;
		NSSet *windows;
		NSMenu *menu;
		NSDictionary *record;
		NSString *key;
		Method method, attachmethod;
		Ivar window;
		uint64_t identity;

		test_app_init(0);
		constructionthreads();
		window = status_fwindow();
		existing = [NSStatusBar.systemStatusBar statusItemWithLength:30];
		original = object_getIvar(existing, window);
		CHECK(original);
		@autoreleasepool {
			owned = init_item(LifecycleWindowSubclass.class, NSStatusBar.systemStatusBar,
			    NSVariableStatusItemLength, 1000, 0);
			ownedview = [[LifecycleOwnedView alloc] initWithFrame:NSMakeRect(0, 0, 22, 22)];
			test_status_set_view(owned, ownedview);
			ownedwindow = ownedview.window;
			CHECK(ownedwindow);
			fixed = [ownedview.heightAnchor constraintEqualToConstant:22];
			fixed.active = YES;
			ownedframe = ownedwindow.frame;
			viewframe = ownedview.frame;
		}
		CHECK(mak4_status_lifecycle_hook(changed, 1) && !*mak4_status_lifecycle_error());
		@autoreleasepool {
			CHECK(mak4_status_lifecycle_retire(owned) && !*mak4_status_lifecycle_error() &&
			    !mak4_status_lifecycle_retire(owned) &&
			    !strcmp(mak4_status_lifecycle_error(), "item already retired"));
		}
		CHECK(ownedwindow && ownedwindow.windowNumber == -1 && !ownedview.window &&
		    !object_getIvar(owned, window) && !fixed.active &&
		    mak4_status_lifecycle_state(owned)[@"root"] == ownedview);
		CHECK(mak4_status_lifecycle_unhook() && ownedview.window == ownedwindow && fixed.active);
		[ownedview.window layoutIfNeeded];
		/*
		 * A direct _initWithStatusBar: window has no height until its
		 * length is adjusted; the bar's height is the public item's.
		 */
		CHECK(NSWidth(ownedview.window.frame) == NSWidth(ownedframe) &&
		    NSHeight(ownedview.window.frame) == NSHeight(original.frame) &&
		    NSEqualRects(ownedview.frame, viewframe) && object_getIvar(owned, window) == ownedview.window);
		[NSStatusBar.systemStatusBar removeStatusItem:owned];
		CHECK(mak4_status_lifecycle_hook(changed, 1) && [existing screen] == original.screen);
		@autoreleasepool {
			NSStatusItem *subclass = init_item(LifecycleSubclass.class, NSStatusBar.systemStatusBar, 22, 1000, 0);
			CHECK(!object_getIvar(subclass, window) && mak4_status_lifecycle_state(subclass));
			[NSStatusBar.systemStatusBar removeStatusItem:subclass];
		}
		@autoreleasepool {
			LifecycleWindowSubclass *subclass = init_item(LifecycleWindowSubclass.class, NSStatusBar.systemStatusBar, 22, 1000, 0);
			CHECK(subclass.initializedWithWindow && object_getIvar(subclass, window) && !mak4_status_lifecycle_state(subclass));
			[NSStatusBar.systemStatusBar removeStatusItem:subclass];
		}
		windows = [NSSet setWithArray:NSApp.windows];
		item = [NSStatusBar.systemStatusBar statusItemWithLength:48];
		CHECK(item && !object_getIvar(item, window));
		button = item.button; button.title = @"Windowless";
		record = mak4_status_lifecycle_state(item);
		CHECK(record && [record[@"root"] frame].size.width == 48);
		identity = [record[@"identity"] unsignedLongLongValue];
		CHECK(identity > UINT32_MAX && !button.window && [item screen] == nil &&
		    NSEqualRects([item _approximatedWindowFrame], NSZeroRect));
		mak4_status_lifecycle_place(item, NSMakeRect(800, 600, 48, 48));
		CHECK(NSEqualRects([item _approximatedWindowFrame], NSMakeRect(800, 600, 48, 48)));
		mak4_status_lifecycle_place(item, NSZeroRect);
		mak4_status_lifecycle_place(item, NSMakeRect(NAN, 0, 1, 1));
		CHECK(NSEqualRects([item _approximatedWindowFrame], NSMakeRect(800, 600, 48, 48)));
		for (NSScreen *screen in NSScreen.screens) {
			mak4_status_lifecycle_place(item, NSMakeRect(NSMidX(screen.frame) - 24, NSMidY(screen.frame) - 24, 48, 48));
			CHECK([item screen] == screen);
		}
		CHECK(item.button == button && object_getIvar(existing, window) == original);
		item.length = 90; CHECK([record[@"root"] frame].size.width == 90);
		item.length = NSVariableStatusItemLength; button.title = @"Longer variable status item";
		CHECK([record[@"root"] frame].size.width > 90);
		item.visible = NO; CHECK(!item.visible);
		item.visible = YES; CHECK(item.visible && changes > 0);
		/* The saved position, read through the admitted contract. */
		key = [@"NSStatusItem Preferred Position " stringByAppendingString:item.autosaveName];
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mak4_status_preferred_position((__bridge void *)item)));
		[NSUserDefaults.standardUserDefaults setFloat:123 forKey:key];
		CHECK(mak4_status_preferred_position((__bridge void *)item) == 123);
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mak4_status_preferred_position((__bridge void *)item)) && isinf(mak4_status_preferred_position(NULL)));
		menu = [NSMenu new]; [menu addItemWithTitle:@"Fixture" action:nil keyEquivalent:@""];
		item.menu = menu;
		custom = [NSStatusBar.systemStatusBar statusItemWithLength:24];
		view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
		test_status_set_view(custom, view);
		CHECK(mak4_status_lifecycle_state(custom)[@"root"] == view && !custom.button && !view.window);
		[NSStatusBar.systemStatusBar removeStatusItem:custom];
		CHECK([mak4_status_lifecycle_items() count] == 1 && [[NSSet setWithArray:NSApp.windows] isEqual:windows]);
		method = backing_alloc_method();
		allocation = method_setImplementation(method, (IMP)allocate);
		failallocation = 1;
		CHECK(!mak4_status_lifecycle_unhook() && mak4_status_lifecycle_state(item) == record &&
		    !object_getIvar(item, window) && item.button == button);
		failallocation = 0;
		next = [NSStatusBar.systemStatusBar statusItemWithLength:30];
		nextbutton = next.button; nextbutton.title = @"Second item";
		CHECK(mak4_status_lifecycle_state(next));
		attachmethod = class_getInstanceMethod(objc_getClass("NSStatusBarWindow"), sel_registerName("setStatusBarView:"));
		attachment = method_setImplementation(attachmethod, (IMP)attach);
		failattachment = 1;
		@autoreleasepool { CHECK(!mak4_status_lifecycle_unhook()); }
		CHECK(attachments == 2 && !object_getIvar(item, window) && !object_getIvar(next, window) &&
		    button.superview == record[@"root"] && nextbutton.superview == mak4_status_lifecycle_state(next)[@"root"] &&
		    button.translatesAutoresizingMaskIntoConstraints && nextbutton.translatesAutoresizingMaskIntoConstraints &&
		    [[NSSet setWithArray:NSApp.windows] isEqual:windows]);
		next.length = 60; CHECK(NSWidth(nextbutton.frame) == 60);
		failattachment = 0; method_setImplementation(attachmethod, attachment);
		CHECK(mak4_status_lifecycle_unhook() && object_getIvar(item, window) && button.window && item.button == button &&
		    [item screen] == button.window.screen && item.menu == menu && item.visible &&
		    !object_getIvar(custom, window) && next.button == nextbutton && nextbutton.window);
		[nextbutton.window layoutIfNeeded];
		CHECK(NSWidth(nextbutton.window.frame) >= 60 &&
		    NSHeight(nextbutton.window.frame) == NSHeight(original.frame) && NSWidth(nextbutton.frame) == 60);
		[NSStatusBar.systemStatusBar removeStatusItem:next];
		CHECK(mak4_status_lifecycle_hook(changed, 1) && method_getImplementation(method) == (IMP)allocate);
		next = [NSStatusBar.systemStatusBar statusItemWithLength:22];
		CHECK(!object_getIvar(next, window) && [mak4_status_lifecycle_state(next)[@"identity"] unsignedLongLongValue] > identity);
		[NSStatusBar.systemStatusBar removeStatusItem:next];
		CHECK(mak4_status_lifecycle_unhook());
		method_setImplementation(method, allocation);
		CHECK(mak4_status_lifecycle_unhook());
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[NSStatusBar.systemStatusBar removeStatusItem:existing];
		puts("PASS: windowless creation, content/length/visibility, removal, failed restoration recovery and chained rehook");
	}
	@autoreleasepool {
		retainedmodels();
		existingbuttonsubclass();
		puts("PASS: retained model backing, orphan cleanup, contract rejection and reentrant disposal recovery");
	}
	@autoreleasepool {
		inertitems();
		localitem();
		puts("PASS: inert restoration retry and removed inert items");
	}
	@autoreleasepool {
		creationpressure();
		arbitrarycustompressure();
		replacecustom(NO);
		replacecustom(YES);
		puts("PASS: 128 custom items keep unique identities, no native backings and exact removal/restoration under creation pressure");
	}
	return 0;
}
