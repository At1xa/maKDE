#import <AppKit/AppKit.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-lifecycle.h"

@interface NSWindow (BackingFixture)
- (instancetype)initForStatusItem:(NSStatusItem *)item;
@end

@interface NSStatusItem (LifecycleFixture)
- (NSScreen *)screen;
- (NSRect)_approximatedWindowFrame;
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar
                            length:(double)length
                          priority:(NSInteger)priority
                 systemInsertOrder:(NSInteger)order
                        activeItem:(NSStatusItem *)activeItem;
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
@property unsigned movedToWindow;
@property unsigned backingChanges;
@property unsigned appearanceChanges;
@property NSInteger lastWindowNumber;
@end
@implementation LifecycleWindowAwareView
- (void)viewDidMoveToWindow
{
	[super viewDidMoveToWindow];
	if (self.window) {
		self.movedToWindow++;
		self.lastWindowNumber = self.window.windowNumber;
	}
}
- (void)viewDidChangeBackingProperties
{
	[super viewDidChangeBackingProperties];
	self.backingChanges++;
}
- (void)viewDidChangeEffectiveAppearance
{
	[super viewDidChangeEffectiveAppearance];
	self.appearanceChanges++;
}
@end

@interface LifecycleKVOView : NSView
@property unsigned windowObservations;
@property unsigned frameObservations;
@end
@implementation LifecycleKVOView {
	BOOL _observing;
}
- (instancetype)initWithFrame:(NSRect)frame
{
	if ((self = [super initWithFrame:frame])) {
		[self addObserver:self forKeyPath:@"window" options:0
		    context:NULL];
		[self addObserver:self forKeyPath:@"frame" options:0
		    context:NULL];
		_observing = YES;
	}
	return self;
}
- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)object
                        change:(NSDictionary *)change context:(void *)context
{
	(void)object;
	(void)change;
	(void)context;
	if ([key isEqual:@"window"])
		self.windowObservations++;
	else if ([key isEqual:@"frame"])
		self.frameObservations++;
}
- (void)viewDidMoveToWindow
{
	[super viewDidMoveToWindow];
}
- (void)dealloc
{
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
- (void)activate:(id)sender
{
	(void)sender;
	self.activations++;
}
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar
                            length:(double)length
                          priority:(NSInteger)priority
                 systemInsertOrder:(NSInteger)order
                        activeItem:(NSStatusItem *)activeItem
{
	Ivar window;

	self = [super _initWithStatusBar:bar length:length priority:priority
	    systemInsertOrder:order activeItem:activeItem];
	window = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	if (self)
		_initializedWithWindow = object_getIvar(self, window) != nil;
	return self;
}
@end

#define CHECK(x) check(!!(x), __LINE__, #x)

static void
check(int value, int line, const char *expression)
{
	if (value)
		return;
	fprintf(stderr, "%s:%d: %s\n", __FILE__, line, expression);
	exit(1);
}

static unsigned changes;
static IMP allocation;
static int failallocation;
static IMP attachment;
static unsigned attachments;
static int failattachment;
static id allocate(id __attribute__((ns_consumed)) self, SEL selector, id item)
    __attribute__((ns_returns_retained));

static void
changed(void)
{
	++changes;
}

static id
allocate(id __attribute__((ns_consumed)) self, SEL selector, id item)
{
	typedef id (*Alloc)(id __attribute__((ns_consumed)), SEL, id)
	    __attribute__((ns_returns_retained));

	if (failallocation)
		return nil;
	return ((Alloc)allocation)(self, selector, item);
}

static void
attach(id self, SEL selector, id view)
{
	((void (*)(id, SEL, id))attachment)(self, selector, view);
	if (view && failattachment && ++attachments == 2)
		@throw [NSException exceptionWithName:@"FixtureAttachment"
		    reason:@"Second attachment failed" userInfo:nil];
}

static unsigned workerallocations;
static int constructiondepth, constructionthrows;
static id constructfixture(id __attribute__((ns_consumed)) self, SEL selector,
    id bar, double length, NSInteger priority, NSInteger order, id activeitem)
    __attribute__((ns_returns_retained));

static id
backingfixture(id __attribute__((ns_consumed)) self, SEL selector, id item)
    __attribute__((ns_returns_retained));

static id
backingfixture(id __attribute__((ns_consumed)) self, SEL selector, id item)
{
	(void)selector; (void)item;
	return self;
}

static void *
constructworker(void *context)
{
	id backing, item;

	(void)context;
	@autoreleasepool {
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(backing);
		workerallocations++;
		item = [[NSStatusItem alloc] _initWithStatusBar:nil length:22
		    priority:0 systemInsertOrder:0 activeItem:nil];
		CHECK(!item);
	}
	return NULL;
}

static id
constructfixture(id __attribute__((ns_consumed)) self, SEL selector,
    id bar, double length, NSInteger priority, NSInteger order, id activeitem)
{
	pthread_t worker;
	id backing, nested;

	(void)self; (void)selector; (void)bar; (void)length;
	(void)priority; (void)order; (void)activeitem;
	if (!NSThread.isMainThread)
		return nil;
	if (constructiondepth) {
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(backing);
		return nil;
	}
	constructiondepth++;
	@try {
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(!backing);
		CHECK(!pthread_create(&worker, NULL, constructworker, NULL));
		CHECK(!pthread_join(worker, NULL));
		backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
		CHECK(!backing);
		nested = [[LifecycleWindowSubclass alloc] _initWithStatusBar:nil
		    length:22 priority:0 systemInsertOrder:0 activeItem:nil];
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

static void
constructionthreads(void)
{
	Method allocate, initialize;
	IMP oldallocate, oldinitialize;
	id item, backing;
	int caught = 0;

	allocate = class_getInstanceMethod(objc_getClass("NSStatusBarWindow"),
	    @selector(initForStatusItem:));
	initialize = class_getInstanceMethod(NSStatusItem.class,
	    @selector(_initWithStatusBar:length:priority:systemInsertOrder:activeItem:));
	CHECK(allocate && initialize);
	oldallocate = method_setImplementation(allocate, (IMP)backingfixture);
	oldinitialize = method_setImplementation(initialize, (IMP)constructfixture);
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	item = [[NSStatusItem alloc] _initWithStatusBar:nil length:22
	    priority:0 systemInsertOrder:0 activeItem:nil];
	CHECK(!item && workerallocations == 1);
	constructionthrows = 1;
	@try {
		item = [[NSStatusItem alloc] _initWithStatusBar:nil length:22
		    priority:0 systemInsertOrder:0 activeItem:nil];
	} @catch (NSException *exception) {
		CHECK([exception.name isEqual:@"ConstructionFixture"]);
		caught = 1;
	}
	CHECK(caught && workerallocations == 2);
	backing = [[objc_getClass("NSStatusBarWindow") alloc] initForStatusItem:nil];
	CHECK(backing);
	CHECK(mak4_status_lifecycle_unhook());
	CHECK(method_getImplementation(allocate) == (IMP)backingfixture);
	CHECK(method_getImplementation(initialize) == (IMP)constructfixture);
	method_setImplementation(allocate, oldallocate);
	method_setImplementation(initialize, oldinitialize);
}

static unsigned unexpecteddispose;
static NSStatusItem *disposalitem;

static void
unsupporteddispose(id self, SEL selector)
{
	(void)self;
	(void)selector;
	++unexpecteddispose;
}

static void
rejectnumber(id self, SEL selector, NSInteger number)
{
	(void)self;
	(void)selector;
	CHECK(number == -1);
	CHECK(mak4_status_lifecycle_state(disposalitem)[@"retiredWindow"]);
	@throw [NSException exceptionWithName:@"FixtureDisposal"
	    reason:@"Backing disposal failed" userInfo:nil];
}

static int
serverwindow(NSInteger number)
{
	NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll, kCGNullWindowID));

	CHECK(windows);
	for (NSDictionary *window in windows)
		if ([window[(id)kCGWindowNumber] integerValue] == number)
			return 1;
	return 0;
}

static void
retainedmodels(void)
{
	NSStatusItem *item;
	NSWindow *original, *orphan;
	NSButton *button;
	Class base, unsupported, rejecting;
	Ivar window;
	NSInteger originalid, orphanid;
	unsigned i;

	@autoreleasepool {
		item = [NSStatusBar.systemStatusBar statusItemWithLength:32];
		button = item.button;
		original = button.window;
		CHECK(original);
		originalid = original.windowNumber;
		orphan = [[objc_getClass("NSStatusBarWindow") alloc]
		    initForStatusItem:item];
		orphanid = orphan.windowNumber;
	}
	CHECK(originalid > 0 && orphanid > 0 && originalid != orphanid);
	CHECK(!mak4_status_dispose_backings((__bridge void *)item,
	    (__bridge void *)original));
	CHECK(original.windowNumber == originalid);
	base = object_getClass(original);
	unsupported = objc_allocateClassPair(base,
	    "LifecycleUnsupportedBacking", 0);
	rejecting = objc_allocateClassPair(base,
	    "LifecycleRejectBacking", 0);
	CHECK(unsupported && rejecting);
	CHECK(class_addMethod(unsupported,
	    sel_registerName("_termWindowIfOwner"),
	    (IMP)unsupporteddispose, "v16@0:8"));
	CHECK(class_addMethod(rejecting,
	    sel_registerName("_setWindowNumber:"),
	    (IMP)rejectnumber, "v24@0:8q16"));
	objc_registerClassPair(unsupported);
	objc_registerClassPair(rejecting);
	object_setClass(original, unsupported);
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	@autoreleasepool {
		CHECK(mak4_status_lifecycle_retire(item));
		CHECK(mak4_status_lifecycle_state(item)[@"retiredWindow"] ==
		    original);
	}
	CHECK(!unexpecteddispose && original.windowNumber == originalid);
	object_setClass(original, rejecting);
	disposalitem = item;
	@autoreleasepool {
		CHECK(mak4_status_lifecycle_state(item)[@"retiredWindow"] ==
		    original);
	}
	CHECK(original.windowNumber == originalid);
	disposalitem = nil;
	object_setClass(original, base);
	@autoreleasepool {
		CHECK(!mak4_status_lifecycle_state(item)[@"retiredWindow"]);
	}
	for (i = 0; i < 10 &&
	    (serverwindow(originalid) || serverwindow(orphanid)); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, NO);
	CHECK(original.windowNumber == -1 && orphan.windowNumber == -1);
	CHECK(!serverwindow(originalid) && !serverwindow(orphanid));
	CHECK(mak4_status_dispose_backings((__bridge void *)item,
	    (__bridge void *)original));
	CHECK(mak4_status_lifecycle_unhook());
	window = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	CHECK(object_getIvar(item, window) == button.window);
	CHECK(item.button == button && button.window != original);
	CHECK(button.window.windowNumber > 0);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
}

static void
inertitems(void)
{
	NSStatusItem *item, *removed;
	NSStatusBarButton *button;
	Method method;
	Ivar window, scene;

	window = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	item = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	removed = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	scene = class_getInstanceVariable(object_getClass(item),
	    "_sceneIdentifier");
	CHECK(scene);
	button = item.button;
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	mak4_status_lifecycle_inert(item);
	mak4_status_lifecycle_inert(removed);
	CHECK(!object_getIvar(item, window) && !button.window);
	item.visible = YES;
	CHECK(!object_getIvar(item, scene));
	CHECK(!object_getIvar(removed, window));
	[NSStatusBar.systemStatusBar removeStatusItem:removed];
	method = class_getInstanceMethod(objc_getClass("NSStatusBarWindow"),
	    @selector(initForStatusItem:));
	allocation = method_setImplementation(method, (IMP)allocate);
	failallocation = 1;
	CHECK(!mak4_status_lifecycle_unhook());
	CHECK(!mak4_status_lifecycle_active(item));
	CHECK(!object_getIvar(item, window));
	CHECK(!button.window);
	failallocation = 0;
	method_setImplementation(method, allocation);
	CHECK(mak4_status_lifecycle_unhook());
	CHECK(object_getIvar(item, window));
	CHECK(button.window == object_getIvar(item, window));
	CHECK(!object_getIvar(removed, window));
	[NSStatusBar.systemStatusBar removeStatusItem:item];
}

static void
localitem(void)
{
	Class local = objc_getClass("NSLocalStatusItem");
	Ivar registration = class_getInstanceVariable(local, "_cgsItem");
	NSStatusItem *item;
	NSStatusBarButton *button;

	CHECK(local && registration);
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	item = [[local alloc] _initWithStatusBar:NSStatusBar.systemStatusBar
	    length:24 priority:1000 systemInsertOrder:0 activeItem:nil];
	button = item.button;
	CHECK(button && !button.window && !object_getIvar(item, registration));
	CHECK(mak4_status_lifecycle_state(item));
	CHECK(mak4_status_lifecycle_unhook());
	CHECK(item.button == button && button.window &&
	    object_getIvar(item, registration));
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	puts("PASS: local item suppresses window and registration until restore");
}

static void
creationpressure(void)
{
	NSMutableArray *items = [NSMutableArray new];
	NSMutableArray *views = [NSMutableArray new];
	NSStatusItem *item;
	NSView *view;
	Ivar window;
	uint64_t previous = 0, identity;
	unsigned i;

	window = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	for (i = 0; i < 128; i++) {
		@autoreleasepool {
			item = [NSStatusBar.systemStatusBar statusItemWithLength:24];
			view = [[LifecycleOwnedView alloc]
			    initWithFrame:NSMakeRect(0, 0, 24, 22)];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			item.view = view;
#pragma clang diagnostic pop
			item.visible = i % 2 == 0;
			identity = [mak4_status_lifecycle_state(item)[@"identity"]
			    unsignedLongLongValue];
			CHECK(identity > previous);
			previous = identity;
			CHECK(!object_getIvar(item, window));
			CHECK(!view.window);
			[items addObject:item];
			[views addObject:view];
		}
	}
	for (i = 0; i < 128; i += 2)
		[NSStatusBar.systemStatusBar removeStatusItem:items[i]];
	CHECK([mak4_status_lifecycle_items() count] == 64);
	CHECK(mak4_status_lifecycle_unhook());
	for (i = 0; i < 128; i++) {
		item = items[i];
		view = views[i];
		if (i % 2 == 0) {
			CHECK(!object_getIvar(item, window) && !view.window);
			continue;
		}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		CHECK(item.view == view);
#pragma clang diagnostic pop
		CHECK(object_getIvar(item, window));
		CHECK(!item.visible);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	mak4_status_lifecycle_clear();
}

static void
replacecustom(BOOL translates)
{
	NSStatusItem *item;
	NSView *first, *second;
	NSLayoutConstraint *firstwidth, *secondwidth;
	Method method;

	item = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	first = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
	second = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 32, 22)];
	firstwidth = [first.widthAnchor constraintEqualToConstant:24];
	secondwidth = [second.widthAnchor constraintEqualToConstant:32];
	firstwidth.active = secondwidth.active = YES;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	item.view = first;
	first.translatesAutoresizingMaskIntoConstraints = NO;
	second.translatesAutoresizingMaskIntoConstraints = translates;
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	CHECK(mak4_status_lifecycle_retire(item));
	CHECK(!firstwidth.active && !first.window);
	item.view = second;
	CHECK(mak4_status_lifecycle_state(item)[@"root"] == second);
	CHECK(firstwidth.active);
	CHECK(!first.translatesAutoresizingMaskIntoConstraints);
	CHECK(!secondwidth.active && !second.window);
	item.view = first;
	CHECK(secondwidth.active && !firstwidth.active);
	CHECK(second.translatesAutoresizingMaskIntoConstraints == translates);
	CHECK(!first.window && !second.window);
	item.view = second;
	CHECK(firstwidth.active && !secondwidth.active);
	item.view = nil;
	CHECK(item.button && !item.button.window);
	CHECK(firstwidth.active && secondwidth.active);
	CHECK(second.translatesAutoresizingMaskIntoConstraints == translates);
	item.view = second;
	CHECK(!secondwidth.active && !second.window);
	method = class_getInstanceMethod(objc_getClass("NSStatusBarWindow"),
	    sel_registerName("setStatusBarView:"));
	attachment = method_setImplementation(method, (IMP)attach);
	attachments = 1;
	failattachment = 1;
	CHECK(!mak4_status_lifecycle_unhook());
	CHECK(!secondwidth.active && !second.window);
	CHECK(second.translatesAutoresizingMaskIntoConstraints);
	failattachment = 0;
	method_setImplementation(method, attachment);
	CHECK(mak4_status_lifecycle_unhook());
	CHECK(item.view == second && second.window);
	CHECK(firstwidth.active && secondwidth.active);
	CHECK(!first.translatesAutoresizingMaskIntoConstraints &&
	    second.translatesAutoresizingMaskIntoConstraints == translates);
#pragma clang diagnostic pop
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	mak4_status_lifecycle_clear();
	puts("PASS: custom-view replacement and restoration retry preserve "
	    "constraints and autoresizing translation");
}

static void
arbitrarycustompressure(void)
{
	NSMutableArray *items = [NSMutableArray new];
	NSMutableArray *views = [NSMutableArray new];
	NSMutableArray *models = [NSMutableArray new];
	NSStatusItem *item, *preexisting;
	LifecycleWindowAwareView *aware;
	LifecycleKVOView *kvo;
	NSView *plain;
	NSWindow *model;
	Ivar window;
	unsigned i;

	window = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	/* Pre-existing benign NSStatusItem subclass retires cleanly. */
	preexisting = [[LifecycleSubclass alloc]
	    _initWithStatusBar:NSStatusBar.systemStatusBar length:26
	    priority:1000 systemInsertOrder:0 activeItem:nil];
	CHECK(object_getIvar(preexisting, window));
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	CHECK(mak4_status_lifecycle_retire(preexisting));
	CHECK(!object_getIvar(preexisting, window));
	/* Windowless creation with arbitrary window-aware & KVO custom views. */
	for (i = 0; i < 64; i++) {
		@autoreleasepool {
			if (i % 4 == 3)
				item = [[LifecycleSubclass alloc]
				    _initWithStatusBar:NSStatusBar.systemStatusBar
				    length:28 priority:1000
				    systemInsertOrder:0 activeItem:nil];
			else
				item = [NSStatusBar.systemStatusBar
				    statusItemWithLength:28];
			CHECK(!object_getIvar(item, window));
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			if (i % 3 == 0) {
				aware = [[LifecycleWindowAwareView alloc]
				    initWithFrame:NSMakeRect(0, 0, 28, 22)];
				item.view = aware;
				CHECK(aware.window != nil);
				CHECK(aware.window.windowNumber == -1);
				CHECK(aware.movedToWindow > 0 &&
				    aware.lastWindowNumber == -1);
				CHECK(!object_getIvar(item, window));
				mak4_status_lifecycle_place(item,
				    NSMakeRect(100 + i * 2, 500, 28, 48));
				CHECK(NSEqualRects(aware.window.frame,
				    NSMakeRect(100 + i * 2, 500, 28, 48)));
				[views addObject:aware];
				[models addObject:aware.window];
			} else if (i % 3 == 1) {
				kvo = [[LifecycleKVOView alloc]
				    initWithFrame:NSMakeRect(0, 0, 28, 22)];
				item.view = kvo;
				CHECK(kvo.window != nil &&
				    kvo.window.windowNumber == -1);
				CHECK(kvo.windowObservations > 0);
				CHECK(!object_getIvar(item, window));
				[views addObject:kvo];
				[models addObject:kvo.window];
			} else {
				plain = [[LifecycleOwnedView alloc]
				    initWithFrame:NSMakeRect(0, 0, 28, 22)];
				item.view = plain;
				CHECK(!plain.window);
				CHECK(!object_getIvar(item, window));
				[views addObject:plain];
				[models addObject:NSNull.null];
			}
#pragma clang diagnostic pop
			[items addObject:item];
		}
	}
	/* Swap window-aware -> plain -> window-aware without native backing. */
	item = items[0];
	aware = views[0];
	model = models[0];
	plain = [[LifecycleOwnedView alloc]
	    initWithFrame:NSMakeRect(0, 0, 24, 22)];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	item.view = plain;
	CHECK(!plain.window && !object_getIvar(item, window));
	item.view = aware;
	CHECK(aware.window == model && model.windowNumber == -1);
	CHECK(!object_getIvar(item, window));
#pragma clang diagnostic pop
	for (i = 1; i < 64; i += 2) {
		[NSStatusBar.systemStatusBar removeStatusItem:items[i]];
		if (mak4_status_lifecycle_state(items[i]))
			((void (*)(id, SEL))objc_msgSend)(items[i],
			    sel_registerName("_uninstall"));
	}
	CHECK([mak4_status_lifecycle_items() count] == 33);
	CHECK(mak4_status_lifecycle_unhook());
	CHECK(object_getIvar(preexisting, window));
	[NSStatusBar.systemStatusBar removeStatusItem:preexisting];
	for (i = 0; i < 64; i++) {
		item = items[i];
		if (i % 2 == 1) {
			CHECK(!object_getIvar(item, window));
			continue;
		}
		CHECK(object_getIvar(item, window));
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		CHECK(item.view == views[i]);
		CHECK([views[i] window] == object_getIvar(item, window));
		CHECK([views[i] window].windowNumber > 0);
		if (models[i] != NSNull.null)
			CHECK([views[i] window] == models[i]);
#pragma clang diagnostic pop
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	mak4_status_lifecycle_clear();
	puts("PASS: arbitrary window-aware/KVO/subclass custom views stay "
	    "unbacked under creation pressure and restore cleanly");
}

static void
existingbuttonsubclass(void)
{
	LifecycleWindowSubclass *item;
	NSStatusBarButton *button;
	NSWindow *window;
	Ivar field;
	NSInteger number;
	unsigned i;

	field = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
	@autoreleasepool {
		item = [[LifecycleWindowSubclass alloc]
		    _initWithStatusBar:NSStatusBar.systemStatusBar length:26
		    priority:1000 systemInsertOrder:0 activeItem:nil];
		CHECK(item.initializedWithWindow);
		button = item.button;
		button.target = item;
		button.action = @selector(activate:);
		button.title = @"Fixture";
		window = button.window;
		number = window.windowNumber;
	}
	CHECK(number > 0);
	CHECK(mak4_status_lifecycle_hook(changed, 1));
	@autoreleasepool {
		CHECK(mak4_status_lifecycle_retire(item));
	}
	CHECK(!object_getIvar(item, field) && !button.window);
	for (i = 0; i < 10 && serverwindow(number); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, NO);
	CHECK(window.windowNumber == -1 && !serverwindow(number));
	CHECK(item.button == button && button.target == item);
	CHECK(button.action == @selector(activate:));
	CHECK([button sendAction:button.action to:button.target]);
	CHECK(item.activations == 1 && item.initializedWithWindow);
	CHECK(mak4_status_lifecycle_unhook());
	CHECK(item.button == button && button.window != window);
	CHECK(button.window.windowNumber > 0);
	CHECK(object_getIvar(item, field) == button.window);
	CHECK([button sendAction:button.action to:button.target]);
	CHECK(item.activations == 2 && item.initializedWithWindow);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	mak4_status_lifecycle_clear();
	puts("PASS: initialized button subclasses dispose native backing, "
	    "keep actions and restore without rerunning their initializer");
}

int
main(void)
{
	@autoreleasepool {
		NSStatusItem *existing, *item, *custom, *next, *owned;
		NSStatusBarButton *button, *nextbutton;
		NSView *view;
		NSView *ownedview;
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

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		           NSApplicationActivationPolicyProhibited];
		constructionthreads();
		window =
		    class_getInstanceVariable(NSStatusItem.class, "_fWindow");
		existing =
		    [NSStatusBar.systemStatusBar statusItemWithLength:30];
		original = object_getIvar(existing, window);
		CHECK(original);
		@autoreleasepool {
			owned = [[LifecycleWindowSubclass alloc]
			    _initWithStatusBar:NSStatusBar.systemStatusBar
			    length:NSVariableStatusItemLength
			    priority:1000 systemInsertOrder:0 activeItem:nil];
			ownedview = [[LifecycleOwnedView alloc]
			    initWithFrame:NSMakeRect(0, 0, 22, 22)];
			((void (*)(id, SEL, id))objc_msgSend)(owned,
			    sel_registerName("setView:"), ownedview);
			ownedwindow = ownedview.window;
			CHECK(ownedwindow);
			fixed = [ownedview.heightAnchor
			    constraintEqualToConstant:22];
			fixed.active = YES;
			ownedframe = ownedwindow.frame;
			viewframe = ownedview.frame;
		}
		CHECK(mak4_status_lifecycle_hook(changed, 1));
		CHECK(!*mak4_status_lifecycle_error());
		@autoreleasepool {
			CHECK(mak4_status_lifecycle_retire(owned));
			CHECK(!*mak4_status_lifecycle_error());
			CHECK(!mak4_status_lifecycle_retire(owned));
			CHECK(!strcmp(mak4_status_lifecycle_error(),
			    "item already retired"));
		}
		CHECK(ownedwindow && ownedwindow.windowNumber == -1 &&
		    !ownedview.window);
		CHECK(!object_getIvar(owned, window) && !fixed.active);
		CHECK(mak4_status_lifecycle_state(owned)[@"root"] ==
		    ownedview);
		CHECK(mak4_status_lifecycle_unhook());
		CHECK(ownedview.window && fixed.active);
		CHECK(ownedview.window == ownedwindow);
		[ownedview.window layoutIfNeeded];
		/*
		 * A direct _initWithStatusBar: window has no height until its
		 * length is adjusted; the bar's height is the public item's.
		 */
		CHECK(NSWidth(ownedview.window.frame) == NSWidth(ownedframe));
		CHECK(NSHeight(ownedview.window.frame) == NSHeight(original.frame));
		CHECK(NSEqualRects(ownedview.frame, viewframe));
		CHECK(object_getIvar(owned, window) == ownedview.window);
		[NSStatusBar.systemStatusBar removeStatusItem:owned];
		CHECK(mak4_status_lifecycle_hook(changed, 1));
		CHECK([existing screen] == original.screen);
		@autoreleasepool {
			NSStatusItem *subclass = [[LifecycleSubclass alloc]
			    _initWithStatusBar:NSStatusBar.systemStatusBar
			                length:22
			              priority:1000
			     systemInsertOrder:0 activeItem:nil];
			CHECK(!object_getIvar(subclass, window));
			CHECK(mak4_status_lifecycle_state(subclass));
			[NSStatusBar.systemStatusBar
			    removeStatusItem:subclass];
		}
		@autoreleasepool {
			LifecycleWindowSubclass *subclass =
			    [[LifecycleWindowSubclass alloc]
			        _initWithStatusBar:NSStatusBar.systemStatusBar
			                    length:22 priority:1000
			           systemInsertOrder:0 activeItem:nil];

			CHECK(subclass.initializedWithWindow);
			CHECK(object_getIvar(subclass, window));
			CHECK(!mak4_status_lifecycle_state(subclass));
			[NSStatusBar.systemStatusBar
			    removeStatusItem:subclass];
		}
		windows = [NSSet setWithArray:NSApp.windows];
		item = [NSStatusBar.systemStatusBar statusItemWithLength:48];
		CHECK(item && !object_getIvar(item, window));
		button = item.button;
		button.title = @"Windowless";
		record = mak4_status_lifecycle_state(item);
		CHECK(record && [record[@"root"] frame].size.width == 48);
		identity = [record[@"identity"] unsignedLongLongValue];
		CHECK(identity > UINT32_MAX && !button.window);
		CHECK([item screen] == nil);
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSZeroRect));
		mak4_status_lifecycle_place(item,
		    NSMakeRect(800, 600, 48, 48));
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSMakeRect(800, 600, 48, 48)));
		mak4_status_lifecycle_place(item, NSZeroRect);
		mak4_status_lifecycle_place(item, NSMakeRect(NAN, 0, 1, 1));
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSMakeRect(800, 600, 48, 48)));
		for (NSScreen *screen in NSScreen.screens) {
			mak4_status_lifecycle_place(item,
			    NSMakeRect(NSMidX(screen.frame) - 24,
			    NSMidY(screen.frame) - 24, 48, 48));
			CHECK([item screen] == screen);
		}
		CHECK(item.button == button);
		CHECK(object_getIvar(existing, window) == original);
		item.length = 90;
		CHECK([record[@"root"] frame].size.width == 90);
		item.length = NSVariableStatusItemLength;
		button.title = @"Longer variable status item";
		CHECK([record[@"root"] frame].size.width > 90);
		item.visible = NO;
		CHECK(!item.visible);
		item.visible = YES;
		CHECK(item.visible && changes > 0);
		/* The saved position, read through the admitted contract. */
		key = [@"NSStatusItem Preferred Position "
		    stringByAppendingString:item.autosaveName];
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mak4_status_preferred_position(
		    (__bridge void *)item)));
		[NSUserDefaults.standardUserDefaults setFloat:123 forKey:key];
		CHECK(mak4_status_preferred_position((__bridge void *)item) ==
		    123);
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mak4_status_preferred_position(
		    (__bridge void *)item)));
		CHECK(isinf(mak4_status_preferred_position(NULL)));
		menu = [NSMenu new];
		[menu addItemWithTitle:@"Fixture"
		                action:nil
		         keyEquivalent:@""];
		item.menu = menu;
		custom = [NSStatusBar.systemStatusBar statusItemWithLength:24];
		view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
		((void (*)(id, SEL, id))objc_msgSend)(
		    custom, sel_registerName("setView:"), view);
		CHECK(mak4_status_lifecycle_state(custom)[@"root"] == view);
		CHECK(!custom.button && !view.window);
		[NSStatusBar.systemStatusBar removeStatusItem:custom];
		CHECK([mak4_status_lifecycle_items() count] == 1);
		CHECK([[NSSet setWithArray:NSApp.windows] isEqual:windows]);
		method =
		    class_getInstanceMethod(objc_getClass("NSStatusBarWindow"),
		                         @selector(initForStatusItem:));
		allocation = method_setImplementation(method, (IMP)allocate);
		failallocation = 1;
		CHECK(!mak4_status_lifecycle_unhook());
		CHECK(mak4_status_lifecycle_state(item) == record);
		CHECK(!object_getIvar(item, window) && item.button == button);
		failallocation = 0;
		next = [NSStatusBar.systemStatusBar statusItemWithLength:30];
		nextbutton = next.button;
		nextbutton.title = @"Second item";
		CHECK(mak4_status_lifecycle_state(next));
		attachmethod = class_getInstanceMethod(
		    objc_getClass("NSStatusBarWindow"),
		    sel_registerName("setStatusBarView:"));
		attachment =
		    method_setImplementation(attachmethod, (IMP)attach);
		failattachment = 1;
		@autoreleasepool {
			CHECK(!mak4_status_lifecycle_unhook());
		}
		CHECK(attachments == 2);
		CHECK(!object_getIvar(item, window) &&
		    !object_getIvar(next, window));
		CHECK(button.superview == record[@"root"]);
		CHECK(nextbutton.superview ==
		    mak4_status_lifecycle_state(next)[@"root"]);
		CHECK(button.translatesAutoresizingMaskIntoConstraints &&
		    nextbutton.translatesAutoresizingMaskIntoConstraints);
		CHECK([[NSSet setWithArray:NSApp.windows] isEqual:windows]);
		next.length = 60;
		CHECK(NSWidth(nextbutton.frame) == 60);
		failattachment = 0;
		method_setImplementation(attachmethod, attachment);
		CHECK(mak4_status_lifecycle_unhook());
		CHECK(object_getIvar(item, window) && button.window &&
		      item.button == button);
		CHECK([item screen] == button.window.screen);
		CHECK(item.menu == menu &&
		      item.visible);
		CHECK(!object_getIvar(custom, window));
		CHECK(next.button == nextbutton && nextbutton.window);
		[nextbutton.window layoutIfNeeded];
		CHECK(NSWidth(nextbutton.window.frame) >= 60 &&
		    NSHeight(nextbutton.window.frame) == NSHeight(original.frame));
		CHECK(NSWidth(nextbutton.frame) == 60);
		[NSStatusBar.systemStatusBar removeStatusItem:next];
		CHECK(mak4_status_lifecycle_hook(changed, 1));
		CHECK(method_getImplementation(method) == (IMP)allocate);
		next = [NSStatusBar.systemStatusBar statusItemWithLength:22];
		CHECK(!object_getIvar(next, window));
		CHECK([mak4_status_lifecycle_state(next)[@"identity"]
		          unsignedLongLongValue] > identity);
		[NSStatusBar.systemStatusBar removeStatusItem:next];
		CHECK(mak4_status_lifecycle_unhook());
		method_setImplementation(method, allocation);
		CHECK(mak4_status_lifecycle_unhook());
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[NSStatusBar.systemStatusBar removeStatusItem:existing];
		puts(
		    "PASS: windowless creation, content/length/visibility, "
		    "removal, failed restoration recovery and chained rehook");
	}
	@autoreleasepool {
		retainedmodels();
		existingbuttonsubclass();
		puts("PASS: retained model backing, orphan cleanup, "
		    "contract rejection and reentrant disposal recovery");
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
		puts("PASS: 128 custom items keep unique identities, no native "
		    "backings and exact removal/restoration under creation pressure");
	}
	return 0;
}
