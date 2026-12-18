#define TEST_APPKIT
#include "helpers.h"
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>

#include "../src/objc.h"
#include "../src/menubar/status-model.h"
#include "../src/menubar/status-lifecycle.h"

@interface NSWindow (BackingFixture)
- (instancetype)initForStatusItem:(NSStatusItem *)item;
@end
@interface NSStatusItem (LifecycleFixture)
- (NSScreen *)screen;
- (NSRect)_approximatedWindowFrame;
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar length:(double)length
    priority:(NSInteger)priority systemInsertOrder:(NSInteger)order
    activeItem:(NSStatusItem *)activeItem;
@end

@interface LifecycleSubclass : NSStatusItem @end
@implementation LifecycleSubclass @end
@interface LifecycleOwnedView : NSView @end
@implementation LifecycleOwnedView @end

@interface LifecycleWindowAwareView : NSView
@property unsigned movedToWindow, backingChanges, appearanceChanges;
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
@property unsigned windowObservations, frameObservations;
@end
@implementation LifecycleKVOView {
	BOOL _observing;
}
- (instancetype)initWithFrame:(NSRect)frame
{
	if ((self = [super initWithFrame:frame])) {
		[self addObserver:self forKeyPath:@"window"
		    options:0 context:NULL];
		[self addObserver:self forKeyPath:@"frame"
		    options:0 context:NULL];
		_observing = YES;
	}
	return self;
}
- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)o
    change:(NSDictionary *)c context:(void *)ctx
{
	(void)o;
	(void)c;
	(void)ctx;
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
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar length:(double)length
    priority:(NSInteger)priority systemInsertOrder:(NSInteger)order
    activeItem:(NSStatusItem *)activeItem
{
	self = [super _initWithStatusBar:bar length:length priority:priority
	    systemInsertOrder:order activeItem:activeItem];
	if (self)
		_initializedWithWindow = object_getIvar(
		    self, class_getInstanceVariable(
		    NSStatusItem.class, "_fWindow")) != nil;
	return self;
}
@end

static unsigned changes, attachments, workerallocations, unexpecteddispose;
static IMP allocation, attachment;
static int failallocation, failattachment, constructiondepth;
static int constructionthrows;
static NSStatusItem *disposalitem;
static long retired_wins[8];
static size_t nretired_wins;

static void
record_retired_window(NSInteger num)
{
	if (num <= 0)
		return;
	CHECK(nretired_wins < TEST_LEN(retired_wins));
	retired_wins[nretired_wins++] = (long)num;
}

static void
check_retired_windows_gone(void)
{
	CFArrayRef windows;
	CFIndex i, n;
	size_t k;
	pid_t me = getpid();

	if (!nretired_wins)
		return;
	MV(CLS("CATransaction"), "flush");
	while (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true) ==
	       kCFRunLoopRunHandledSource)
		;
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	                                     kCGNullWindowID);
	CHECK(windows != NULL);
	n = CFArrayGetCount(windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(windows, i);
		CFNumberRef num = CFDictionaryGetValue(w, kCGWindowNumber);
		CFNumberRef pidn = CFDictionaryGetValue(w, kCGWindowOwnerPID);
		long val = 0, pid = 0;

		if (!num || !pidn ||
		    !CFNumberGetValue(num, kCFNumberLongType, &val) ||
		    !CFNumberGetValue(pidn, kCFNumberLongType, &pid) ||
		    pid != (long)me)
			continue;
		for (k = 0; k < nretired_wins; k++)
			CHECKF(val != retired_wins[k],
			       "retired window[%zu]=%ld still present", k,
			       val);
	}
	CFRelease(windows);
	nretired_wins = 0;
}

static Ivar
status_fwindow(void)
{
	return class_getInstanceVariable(NSStatusItem.class, "_fWindow");
}

static id
init_item(Class cls, id bar, double len, NSInteger pri, NSInteger ord)
{
	return [[cls alloc] _initWithStatusBar:bar length:len priority:pri
	    systemInsertOrder:ord activeItem:nil];
}

static Method
backing_alloc_method(void)
{
	return class_getInstanceMethod(
	    objc_getClass("NSStatusBarWindow"), @selector(initForStatusItem:));
}

static Method
backing_attach_method(void)
{
	return class_getInstanceMethod(
	    objc_getClass("NSStatusBarWindow"),
	    sel_registerName("setStatusBarView:"));
}

static void
changed(void)
{
	++changes;
}

static id allocate(id __attribute__((ns_consumed)) self, SEL selector, id item)
    __attribute__((ns_returns_retained));
static id
allocate(id __attribute__((ns_consumed)) self, SEL selector, id item)
{
	typedef id (*Alloc)(id __attribute__((ns_consumed)), SEL, id)
	    __attribute__((ns_returns_retained));

	return failallocation ? nil :
	    ((Alloc)allocation)(self, selector, item);
}

static void
attach(id self, SEL selector, id view)
{
	((void (*)(id, SEL, id))attachment)(self, selector, view);
	if (view && failattachment && ++attachments == 2)
		@throw [NSException exceptionWithName:@"FixtureAttachment"
		    reason:@"Second attachment failed" userInfo:nil];
}

static id backingfixture(id __attribute__((ns_consumed)) self, SEL selector,
    id item) __attribute__((ns_returns_retained));
static id
backingfixture(id __attribute__((ns_consumed)) self, SEL selector, id item)
{
	(void)selector;
	(void)item;
	return self;
}

static void *
constructworker(void *context)
{
	(void)context;
	@autoreleasepool {
		CHECK([[objc_getClass("NSStatusBarWindow") alloc]
		    initForStatusItem:nil]);
		workerallocations++;
		CHECK(!init_item(NSStatusItem.class, nil, 22, 0, 0));
	}
	return NULL;
}

static id constructfixture(id __attribute__((ns_consumed)) self, SEL selector,
    id bar, double length, NSInteger priority, NSInteger order, id activeitem)
    __attribute__((ns_returns_retained));
static id
constructfixture(id __attribute__((ns_consumed)) self, SEL selector, id bar,
    double length, NSInteger priority, NSInteger order, id activeitem)
{
	pthread_t worker;

	(void)self;
	(void)selector;
	(void)bar;
	(void)length;
	(void)priority;
	(void)order;
	(void)activeitem;
	if (!NSThread.isMainThread)
		return nil;
	if (constructiondepth) {
		CHECK([[objc_getClass("NSStatusBarWindow") alloc]
		    initForStatusItem:nil]);
		return nil;
	}
	constructiondepth++;
	@try {
		CHECK(![[objc_getClass("NSStatusBarWindow") alloc]
		    initForStatusItem:nil] &&
		    !pthread_create(&worker, NULL, constructworker, NULL) &&
		    !pthread_join(worker, NULL) &&
		    ![[objc_getClass("NSStatusBarWindow") alloc]
		    initForStatusItem:nil] &&
		    !init_item(LifecycleWindowSubclass.class, nil, 22, 0, 0) &&
		    ![[objc_getClass("NSStatusBarWindow") alloc]
		    initForStatusItem:nil]);
		if (constructionthrows)
			[NSException raise:@"ConstructionFixture"
			    format:@"init failed"];
	} @finally {
		constructiondepth--;
	}
	return nil;
}

static void
constructionthreads(void)
{
	Method allocm = backing_alloc_method();
	Method initm = class_getInstanceMethod(
	    NSStatusItem.class,
	    @selector(_initWithStatusBar:length:priority:systemInsertOrder:
	    activeItem:));
	IMP oldalloc, oldinit;
	int caught = 0;

	CHECK(allocm && initm);
	oldalloc = method_setImplementation(allocm, (IMP)backingfixture);
	oldinit = method_setImplementation(initm, (IMP)constructfixture);
	CHECK(mkd_status_lifecycle_hook(changed, 1) &&
	    !init_item(NSStatusItem.class, nil, 22, 0, 0) &&
	    workerallocations == 1);
	constructionthrows = 1;
	@try {
		(void)init_item(NSStatusItem.class, nil, 22, 0, 0);
	} @catch (NSException *exception) {
		CHECK([exception.name isEqual:@"ConstructionFixture"]);
		caught = 1;
	}
	CHECK(caught && workerallocations == 2 &&
	    [[objc_getClass("NSStatusBarWindow") alloc]
	    initForStatusItem:nil] &&
	    mkd_status_lifecycle_unhook() &&
	    method_getImplementation(allocm) == (IMP)backingfixture &&
	    method_getImplementation(initm) == (IMP)constructfixture);
	method_setImplementation(allocm, oldalloc);
	method_setImplementation(initm, oldinit);
}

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
	CHECK(number == -1 &&
	    mkd_status_lifecycle_state(disposalitem)[@"retiredWindow"]);
	@throw [NSException exceptionWithName:@"FixtureDisposal"
	    reason:@"Backing disposal failed" userInfo:nil];
}

static void
retainedmodels(void)
{
	NSStatusItem *item;
	NSWindow *original, *orphan;
	NSButton *button;
	Class base, unsupported, rejecting;
	NSInteger originalid, orphanid;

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
	CHECK(originalid > 0 && orphanid > 0 && originalid != orphanid &&
	    !mkd_status_dispose_backings(
	    (__bridge void *)item, (__bridge void *)original) &&
	    original.windowNumber == originalid);
	base = object_getClass(original);
	unsupported = objc_allocateClassPair(
	    base, "LifecycleUnsupportedBacking", 0);
	rejecting = objc_allocateClassPair(
	    base, "LifecycleRejectBacking", 0);
	CHECK(unsupported && rejecting &&
	    class_addMethod(unsupported,
	    sel_registerName("_termWindowIfOwner"),
	    (IMP)unsupporteddispose, "v16@0:8") &&
	    class_addMethod(rejecting, sel_registerName("_setWindowNumber:"),
	    (IMP)rejectnumber, "v24@0:8q16"));
	objc_registerClassPair(unsupported);
	objc_registerClassPair(rejecting);
	object_setClass(original, unsupported);
	CHECK(mkd_status_lifecycle_hook(changed, 1));
	@autoreleasepool {
		CHECK(mkd_status_lifecycle_retire(item) &&
		    mkd_status_lifecycle_state(item)[@"retiredWindow"] ==
		    original);
	}
	CHECK(!unexpecteddispose && original.windowNumber == originalid);
	object_setClass(original, rejecting);
	disposalitem = item;
	@autoreleasepool {
		CHECK(mkd_status_lifecycle_state(item)[@"retiredWindow"] ==
		    original);
	}
	CHECK(original.windowNumber == originalid);
	disposalitem = nil;
	object_setClass(original, base);
	@autoreleasepool {
		CHECK(!mkd_status_lifecycle_state(item)[@"retiredWindow"]);
	}
	CHECK(original.windowNumber == -1 && orphan.windowNumber == -1 &&
	    mkd_status_dispose_backings(
	    (__bridge void *)item, (__bridge void *)original) &&
	    mkd_status_lifecycle_unhook() &&
	    object_getIvar(item, status_fwindow()) == button.window &&
	    item.button == button && button.window != original &&
	    button.window.windowNumber > 0);
	record_retired_window(originalid);
	record_retired_window(orphanid);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
}

static void
localitem(void)
{
	Class local = objc_getClass("NSLocalStatusItem");
	Ivar registration = class_getInstanceVariable(local, "_cgsItem");
	NSStatusItem *item;
	NSStatusBarButton *button;

	CHECK(local && registration && mkd_status_lifecycle_hook(changed, 1));
	item = init_item(local, NSStatusBar.systemStatusBar, 24, 1000, 0);
	button = item.button;
	CHECK(button && !button.window &&
	    !object_getIvar(item, registration) &&
	    mkd_status_lifecycle_state(item) &&
	    mkd_status_lifecycle_unhook() && item.button == button &&
	    button.window && object_getIvar(item, registration));
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	puts("PASS: local item suppresses window and registration "
	    "until restore");
}

/* 12 equivalence classes: visible(2) x removed(2) x length_mode(3). */
static void
creationclasses(void)
{
	static const double lengths[3] = {
		24.0, NSVariableStatusItemLength, NSSquareStatusItemLength
	};
	NSMutableArray *items = [NSMutableArray new];
	NSMutableArray *views = [NSMutableArray new];
	Ivar window = status_fwindow();
	uint64_t previous = 0;
	unsigned i;

	CHECK(mkd_status_lifecycle_hook(changed, 1));
	for (i = 0; i < 12; i++) {
		@autoreleasepool {
			BOOL visible = (i & 1) != 0;
			NSStatusItem *item = [NSStatusBar.systemStatusBar
			    statusItemWithLength:lengths[i / 4]];
			NSView *view = [[LifecycleOwnedView alloc]
			    initWithFrame:NSMakeRect(0, 0, 24, 22)];
			uint64_t identity;

			test_status_set_view(item, view);
			item.visible = visible;
			identity =
			    [mkd_status_lifecycle_state(item)[@"identity"]
			    unsignedLongLongValue];
			CHECK(identity > previous &&
			    !object_getIvar(item, window) && !view.window);
			previous = identity;
			[items addObject:item];
			[views addObject:view];
		}
	}
	for (i = 0; i < 12; i++)
		if ((i >> 1) & 1)
			[NSStatusBar.systemStatusBar
			    removeStatusItem:items[i]];
	CHECK([mkd_status_lifecycle_items() count] == 6 &&
	    mkd_status_lifecycle_unhook());
	for (i = 0; i < 12; i++) {
		NSStatusItem *item = items[i];
		NSView *view = views[i];
		BOOL visible = (i & 1) != 0;
		BOOL removed = ((i >> 1) & 1) != 0;

		if (removed) {
			CHECK(!object_getIvar(item, window) && !view.window);
			continue;
		}
		CHECK(test_status_get_view(item) == view &&
		    object_getIvar(item, window) && item.visible == visible);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	mkd_status_lifecycle_clear();
}

static void
replacecustom(BOOL translates)
{
	NSStatusItem *item =
	    [NSStatusBar.systemStatusBar statusItemWithLength:24];
	NSView *first =
	    [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
	NSView *second =
	    [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 32, 22)];
	NSLayoutConstraint *firstwidth =
	    [first.widthAnchor constraintEqualToConstant:24];
	NSLayoutConstraint *secondwidth =
	    [second.widthAnchor constraintEqualToConstant:32];
	Method method;

	firstwidth.active = secondwidth.active = YES;
	test_status_set_view(item, first);
	first.translatesAutoresizingMaskIntoConstraints = NO;
	second.translatesAutoresizingMaskIntoConstraints = translates;
	CHECK(mkd_status_lifecycle_hook(changed, 1) &&
	    mkd_status_lifecycle_retire(item) && !firstwidth.active &&
	    !first.window);
	test_status_set_view(item, second);
	CHECK(mkd_status_lifecycle_state(item)[@"root"] == second &&
	    firstwidth.active &&
	    !first.translatesAutoresizingMaskIntoConstraints &&
	    !secondwidth.active && !second.window);
	test_status_set_view(item, first);
	CHECK(secondwidth.active && !firstwidth.active &&
	    second.translatesAutoresizingMaskIntoConstraints == translates &&
	    !first.window && !second.window);
	test_status_set_view(item, second);
	CHECK(firstwidth.active && !secondwidth.active);
	test_status_set_view(item, nil);
	CHECK(item.button && !item.button.window && firstwidth.active &&
	    secondwidth.active &&
	    second.translatesAutoresizingMaskIntoConstraints == translates);
	test_status_set_view(item, second);
	CHECK(!secondwidth.active && !second.window);
	method = backing_attach_method();
	attachment = method_setImplementation(method, (IMP)attach);
	attachments = 1;
	failattachment = 1;
	CHECK(!mkd_status_lifecycle_unhook() && !secondwidth.active &&
	    !second.window &&
	    second.translatesAutoresizingMaskIntoConstraints);
	failattachment = 0;
	method_setImplementation(method, attachment);
	CHECK(mkd_status_lifecycle_unhook() &&
	    test_status_get_view(item) == second && second.window &&
	    firstwidth.active && secondwidth.active &&
	    !first.translatesAutoresizingMaskIntoConstraints &&
	    second.translatesAutoresizingMaskIntoConstraints == translates);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	mkd_status_lifecycle_clear();
	puts("PASS: custom-view replacement and restoration retry preserve "
	    "constraints and autoresizing translation");
}

/* 12 classes: view(aware/kvo/plain) x class(base/sub) x fate(2). */
static void
arbitrarycustomclasses(void)
{
	NSMutableArray *items = [NSMutableArray new];
	NSMutableArray *views = [NSMutableArray new];
	NSMutableArray *models = [NSMutableArray new];
	NSStatusItem *item;
	NSStatusItem *preexisting = init_item(
	    LifecycleSubclass.class, NSStatusBar.systemStatusBar, 26, 1000, 0);
	LifecycleWindowAwareView *aware;
	LifecycleKVOView *kvo;
	NSView *plain;
	NSWindow *model;
	Ivar window = status_fwindow();
	unsigned i;

	CHECK(object_getIvar(preexisting, window) &&
	    mkd_status_lifecycle_hook(changed, 1) &&
	    mkd_status_lifecycle_retire(preexisting) &&
	    !object_getIvar(preexisting, window));
	for (i = 0; i < 12; i++) {
		@autoreleasepool {
			unsigned vkind = i % 3;
			int is_sub = (i / 3) % 2;

			item = is_sub ?
			    init_item(LifecycleSubclass.class,
			    NSStatusBar.systemStatusBar, 28, 1000, 0) :
			    [NSStatusBar.systemStatusBar
			    statusItemWithLength:28];
			CHECK(!object_getIvar(item, window));
			if (vkind == 0) {
				NSRect r = NSMakeRect(100 + i * 2, 500, 28,
				    48);

				aware = [[LifecycleWindowAwareView alloc]
				    initWithFrame:NSMakeRect(0, 0, 28, 22)];
				test_status_set_view(item, aware);
				CHECK(aware.window &&
				    aware.window.windowNumber == -1 &&
				    aware.movedToWindow > 0 &&
				    aware.lastWindowNumber == -1 &&
				    !object_getIvar(item, window));
				mkd_status_lifecycle_place(item, r);
				CHECK(NSEqualRects(aware.window.frame, r));
				[views addObject:aware];
				[models addObject:aware.window];
			} else if (vkind == 1) {
				kvo = [[LifecycleKVOView alloc]
				    initWithFrame:NSMakeRect(0, 0, 28, 22)];
				test_status_set_view(item, kvo);
				CHECK(kvo.window &&
				    kvo.window.windowNumber == -1 &&
				    kvo.windowObservations > 0 &&
				    !object_getIvar(item, window));
				[views addObject:kvo];
				[models addObject:kvo.window];
			} else {
				plain = [[LifecycleOwnedView alloc]
				    initWithFrame:NSMakeRect(0, 0, 28, 22)];
				test_status_set_view(item, plain);
				CHECK(!plain.window &&
				    !object_getIvar(item, window));
				[views addObject:plain];
				[models addObject:NSNull.null];
			}
			[items addObject:item];
		}
	}
	item = items[0];
	aware = views[0];
	model = models[0];
	plain = [[LifecycleOwnedView alloc]
	    initWithFrame:NSMakeRect(0, 0, 24, 22)];
	test_status_set_view(item, plain);
	CHECK(!plain.window && !object_getIvar(item, window));
	test_status_set_view(item, aware);
	CHECK(aware.window == model && model.windowNumber == -1 &&
	    !object_getIvar(item, window));
	for (i = 6; i < 12; i++) {
		[NSStatusBar.systemStatusBar removeStatusItem:items[i]];
		if (mkd_status_lifecycle_state(items[i]))
			((void (*)(id, SEL))objc_msgSend)(
			    items[i], sel_registerName("_uninstall"));
	}
	CHECK([mkd_status_lifecycle_items() count] == 7 &&
	    mkd_status_lifecycle_unhook() &&
	    object_getIvar(preexisting, window));
	[NSStatusBar.systemStatusBar removeStatusItem:preexisting];
	for (i = 0; i < 12; i++) {
		item = items[i];
		if (i >= 6) {
			CHECK(!object_getIvar(item, window));
			continue;
		}
		CHECK(object_getIvar(item, window) &&
		    test_status_get_view(item) == views[i] &&
		    [views[i] window] == object_getIvar(item, window) &&
		    [views[i] window].windowNumber > 0);
		if (models[i] != NSNull.null)
			CHECK([views[i] window] == models[i]);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	mkd_status_lifecycle_clear();
	puts("PASS: arbitrary window-aware/KVO/subclass custom classes stay "
	    "unbacked and restore cleanly");
}

static void *
retire_off_main(void *ctx)
{
	id item = (__bridge id)ctx;

	CHECK(!mkd_status_lifecycle_retire(item));
	CHECK(!strcmp(mkd_status_lifecycle_error(),
	    "retirement outside main thread"));
	return NULL;
}

/* Exhaustive FSM: NATIVE / RETIRED / INERT / RESTORE_FAIL_* / REMOVED. */
static void
lifecycle_fsm(void)
{
	NSStatusItem *a, *b, *cust, *rem_ret, *rem_inr, *fb;
	NSView *cv;
	NSWindow *fw;
	Ivar window = status_fwindow();
	Method allocm = backing_alloc_method();
	Method attachm = backing_attach_method();
	id root = nil, view = nil;
	uint64_t idv = 0, seq = 0, fb1 = 0, fb2 = 0;
	pthread_t thr;

	a = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	b = [NSStatusBar.systemStatusBar statusItemWithLength:28];
	cust = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	cv = [[LifecycleOwnedView alloc]
	    initWithFrame:NSMakeRect(0, 0, 24, 22)];
	test_status_set_view(cust, cv);

	/* NATIVE (unhooked): retire/inert rejected, no state/info. */
	CHECK(object_getIvar(a, window) && object_getIvar(b, window));
	CHECK(!mkd_status_lifecycle_retire(a));
	CHECK(!mkd_status_lifecycle_inert(a));
	CHECK(!mkd_status_lifecycle_state(a));
	CHECK(!mkd_status_lifecycle_info(a, &root, &view, &idv, &seq));

	/* custom=0 rejects custom view; off-main-thread retire rejected. */
	CHECK(mkd_status_lifecycle_hook(changed, 0));
	CHECK(!mkd_status_lifecycle_retire(cust));
	CHECK(!strcmp(mkd_status_lifecycle_error(),
	    "custom view retirement disabled"));
	CHECK(object_getIvar(cust, window) != nil);
	CHECK(!pthread_create(&thr, NULL, retire_off_main,
	    (__bridge void *)a));
	CHECK(!pthread_join(thr, NULL));
	CHECK(object_getIvar(a, window) != nil);

	/* NATIVE -> RETIRED (a, b) + duplicate retire rejected. */
	CHECK(mkd_status_lifecycle_retire(a) &&
	    mkd_status_lifecycle_retire(b));
	CHECK(!mkd_status_lifecycle_retire(a));
	CHECK(!strcmp(mkd_status_lifecycle_error(), "item already retired"));
	CHECK(!object_getIvar(a, window) && !object_getIvar(b, window));
	CHECK(mkd_status_lifecycle_info(a, &root, &view, &idv, &seq));
	CHECK(root && view == a.button && idv > UINT32_MAX && seq > 0);
	CHECK([mkd_status_lifecycle_items() count] == 2);

	/* RETIRED -> RESTORE_FAIL_ALLOC -> RETIRED. */
	allocation = method_setImplementation(allocm, (IMP)allocate);
	failallocation = 1;
	CHECK(!mkd_status_lifecycle_unhook());
	CHECK(!object_getIvar(a, window) && !object_getIvar(b, window));
	CHECK(mkd_status_lifecycle_state(a) && mkd_status_lifecycle_state(b));
	CHECK([mkd_status_lifecycle_items() count] == 2);
	failallocation = 0;
	method_setImplementation(allocm, allocation);

	/* RETIRED -> RESTORE_FAIL_ATTACH -> RETIRED (rolls back a & b). */
	attachment = method_setImplementation(attachm, (IMP)attach);
	attachments = 0;
	failattachment = 1;
	@autoreleasepool {
		CHECK(!mkd_status_lifecycle_unhook());
	}
	CHECK(attachments == 2);
	CHECK(!object_getIvar(a, window) && !object_getIvar(b, window));
	CHECK(a.button.translatesAutoresizingMaskIntoConstraints &&
	    b.button.translatesAutoresizingMaskIntoConstraints);
	CHECK(mkd_status_lifecycle_state(a) && mkd_status_lifecycle_state(b));
	CHECK([mkd_status_lifecycle_items() count] == 2);
	failattachment = 0;
	method_setImplementation(attachm, attachment);

	/* RETIRED -> NATIVE. */
	CHECK(mkd_status_lifecycle_unhook());
	CHECK(object_getIvar(a, window) && object_getIvar(b, window));
	CHECK(!mkd_status_lifecycle_state(a) &&
	    !mkd_status_lifecycle_state(b));
	CHECK(!mkd_status_lifecycle_info(a, &root, &view, &idv, &seq));

	/* NATIVE -> INERT -> RESTORE_FAIL_INERT_ALLOC -> INERT -> NATIVE
	 * and RETIRED -> REMOVED / INERT -> REMOVED. */
	rem_ret = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	rem_inr = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	CHECK(mkd_status_lifecycle_hook(changed, 1));
	CHECK(mkd_status_lifecycle_retire(rem_ret));
	CHECK(mkd_status_lifecycle_inert(a) && mkd_status_lifecycle_inert(a));
	CHECK(mkd_status_lifecycle_inert(rem_inr));
	CHECK(!object_getIvar(a, window) && !a.button.window &&
	    !mkd_status_lifecycle_state(a));
	{
		Ivar scene = class_getInstanceVariable(
		    object_getClass(a), "_sceneIdentifier");

		CHECK(scene != NULL);
		a.visible = YES;
		CHECK(!object_getIvar(a, scene) &&
		    !object_getIvar(rem_inr, window));
	}
	CHECK([mkd_status_lifecycle_items() count] == 1);

	[NSStatusBar.systemStatusBar removeStatusItem:rem_ret];
	[NSStatusBar.systemStatusBar removeStatusItem:rem_inr];
	CHECK([mkd_status_lifecycle_items() count] == 0);

	allocation = method_setImplementation(allocm, (IMP)allocate);
	failallocation = 1;
	CHECK(!mkd_status_lifecycle_active(a));
	CHECK(!mkd_status_lifecycle_unhook());
	CHECK(!object_getIvar(a, window));
	failallocation = 0;
	method_setImplementation(allocm, allocation);

	CHECK(mkd_status_lifecycle_active(a) &&
	    mkd_status_lifecycle_active(a));
	CHECK(object_getIvar(a, window) != nil && a.button.window != nil);
	CHECK(mkd_status_lifecycle_unhook());
	CHECK(!object_getIvar(rem_ret, window) &&
	    !object_getIvar(rem_inr, window));

	/* Fallback FSM: NATIVE -> FALLBACK_RETIRED -> NATIVE -> REMOVED. */
	fb = [NSStatusBar.systemStatusBar statusItemWithLength:26];
	fw = object_getIvar(fb, window);
	CHECK(fw != nil);
	CHECK(mkd_status_lifecycle_retire_fallback(fb, fw, fb.button, 0,
	    &fb1));
	CHECK(fb1 > UINT32_MAX && fw.windowNumber == -1 &&
	    !object_getIvar(fb, window) &&
	    !mkd_status_lifecycle_fallback_removed(fb));
	CHECK(mkd_status_lifecycle_retire_fallback(fb, fw, fb.button, 0,
	    &fb2));
	CHECK(fb2 == fb1);
	CHECK(mkd_status_lifecycle_restore_fallback(fb, fw, 0));
	CHECK(object_getIvar(fb, window) == fw);

	CHECK(mkd_status_lifecycle_hook(changed, 1));
	CHECK(mkd_status_lifecycle_retire_fallback(fb, fw, fb.button, 0,
	    &fb2));
	CHECK(fb2 > fb1 && !mkd_status_lifecycle_fallback_removed(fb));
	[NSStatusBar.systemStatusBar removeStatusItem:fb];
	CHECK(mkd_status_lifecycle_fallback_removed(fb));
	CHECK(!mkd_status_lifecycle_restore_fallback(fb, fw, 0));
	CHECK(mkd_status_lifecycle_unhook());

	[NSStatusBar.systemStatusBar removeStatusItem:a];
	[NSStatusBar.systemStatusBar removeStatusItem:b];
	[NSStatusBar.systemStatusBar removeStatusItem:cust];
	mkd_status_lifecycle_clear();
	puts("PASS: full lifecycle FSM (NATIVE/RETIRED/INERT/"
	    "RESTORE_FAIL_*/REMOVED/FALLBACK)");
}

static void
existingbuttonsubclass(void)
{
	LifecycleWindowSubclass *item;
	NSStatusBarButton *button;
	NSWindow *window;
	Ivar field = status_fwindow();
	NSInteger number;

	@autoreleasepool {
		item = init_item(LifecycleWindowSubclass.class,
		    NSStatusBar.systemStatusBar, 26, 1000, 0);
		CHECK(item.initializedWithWindow);
		button = item.button;
		button.target = item;
		button.action = @selector(activate:);
		button.title = @"Fixture";
		window = button.window;
		number = window.windowNumber;
	}
	CHECK(number > 0 && mkd_status_lifecycle_hook(changed, 1));
	@autoreleasepool {
		CHECK(mkd_status_lifecycle_retire(item));
	}
	CHECK(!object_getIvar(item, field) && !button.window);
	CHECK(window.windowNumber == -1 &&
	    item.button == button && button.target == item &&
	    button.action == @selector(activate:) &&
	    [button sendAction:button.action to:button.target] &&
	    item.activations == 1 && item.initializedWithWindow &&
	    mkd_status_lifecycle_unhook() && item.button == button &&
	    button.window != window && button.window.windowNumber > 0 &&
	    object_getIvar(item, field) == button.window &&
	    [button sendAction:button.action to:button.target] &&
	    item.activations == 2 && item.initializedWithWindow);
	record_retired_window(number);
	[NSStatusBar.systemStatusBar removeStatusItem:item];
	mkd_status_lifecycle_clear();
	puts("PASS: initialized button subclasses dispose native backing, "
	    "keep actions and restore without rerunning their initializer");
}

static int foreign_calls;

static id
foreign_getter(id owner, SEL selector)
{
	(void)owner;
	(void)selector;
	foreign_calls++;
	return nil;
}

static void
check_native_getter(Method getter)
{
	IMP original;
	void *items;

	CHECK(getter && mkd_status_native_items());
	original = method_setImplementation(getter, (IMP)foreign_getter);
	items = mkd_status_native_items();
	method_setImplementation(getter, original);
	CHECK(!items && !foreign_calls && mkd_status_native_items());
}

#ifdef MKD_STATUS_UNIT_SUITE
int test_status_bitmap(void);
int test_status_menus(void);
#endif

int
main(void)
{
	@autoreleasepool {
		NSStatusItem *existing, *item, *next, *owned;
		NSStatusBarButton *button;
		NSView *ownedview;
		NSLayoutConstraint *fixed;
		__weak NSWindow *ownedwindow;
		NSWindow *original;
		NSRect ownedframe, viewframe;
		NSSet *windows;
		NSMenu *menu;
		NSDictionary *record;
		NSString *key;
		Method method;
		Ivar window = status_fwindow();
		uint64_t identity;

		test_app_init(0);
		constructionthreads();
		existing =
		    [NSStatusBar.systemStatusBar statusItemWithLength:30];
		original = object_getIvar(existing, window);
		CHECK(original);
		check_native_getter(class_getClassMethod(
		    NSStatusBar.class, @selector(systemStatusBar)));
		check_native_getter(class_getInstanceMethod(
		    NSStatusBar.class, sel_registerName("_statusItems")));
		@autoreleasepool {
			owned = init_item(LifecycleWindowSubclass.class,
			    NSStatusBar.systemStatusBar,
			    NSVariableStatusItemLength, 1000, 0);
			ownedview = [[LifecycleOwnedView alloc]
			    initWithFrame:NSMakeRect(0, 0, 22, 22)];
			test_status_set_view(owned, ownedview);
			ownedwindow = ownedview.window;
			CHECK(ownedwindow);
			fixed = [ownedview.heightAnchor
			    constraintEqualToConstant:22];
			fixed.active = YES;
			ownedframe = ownedwindow.frame;
			viewframe = ownedview.frame;
		}
		CHECK(mkd_status_lifecycle_hook(changed, 1) &&
		    !*mkd_status_lifecycle_error());
		@autoreleasepool {
			CHECK(mkd_status_lifecycle_retire(owned) &&
			    !*mkd_status_lifecycle_error());
		}
		CHECK(ownedwindow && ownedwindow.windowNumber == -1 &&
		    !ownedview.window && !object_getIvar(owned, window) &&
		    !fixed.active &&
		    mkd_status_lifecycle_state(owned)[@"root"] == ownedview &&
		    mkd_status_lifecycle_unhook() &&
		    ownedview.window == ownedwindow && fixed.active);
		[ownedview.window layoutIfNeeded];
		CHECK(NSWidth(ownedview.window.frame) == NSWidth(ownedframe) &&
		    NSHeight(ownedview.window.frame) ==
		    NSHeight(original.frame) &&
		    NSEqualRects(ownedview.frame, viewframe) &&
		    object_getIvar(owned, window) == ownedview.window);
		[NSStatusBar.systemStatusBar removeStatusItem:owned];
		CHECK(mkd_status_lifecycle_hook(changed, 1) &&
		    [existing screen] == original.screen);
		@autoreleasepool {
			LifecycleWindowSubclass *subclass = init_item(
			    LifecycleWindowSubclass.class,
			    NSStatusBar.systemStatusBar, 22, 1000, 0);

			CHECK(subclass.initializedWithWindow &&
			    object_getIvar(subclass, window) &&
			    !mkd_status_lifecycle_state(subclass));
			[NSStatusBar.systemStatusBar
			    removeStatusItem:subclass];
		}
		windows = [NSSet setWithArray:NSApp.windows];
		item = [NSStatusBar.systemStatusBar statusItemWithLength:48];
		CHECK(item && !object_getIvar(item, window));
		button = item.button;
		button.title = @"Windowless";
		record = mkd_status_lifecycle_state(item);
		CHECK(record && [record[@"root"] frame].size.width == 48);
		identity = [record[@"identity"] unsignedLongLongValue];
		CHECK(identity > UINT32_MAX && !button.window &&
		    [item screen] == nil &&
		    NSEqualRects([item _approximatedWindowFrame], NSZeroRect));
		mkd_status_lifecycle_place(item, NSMakeRect(800, 600, 48, 48));
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSMakeRect(800, 600, 48, 48)));
		mkd_status_lifecycle_place(item, NSZeroRect);
		mkd_status_lifecycle_place(item, NSMakeRect(NAN, 0, 1, 1));
		CHECK(NSEqualRects([item _approximatedWindowFrame],
		    NSMakeRect(800, 600, 48, 48)));
		for (NSScreen *screen in NSScreen.screens) {
			mkd_status_lifecycle_place(
			    item, NSMakeRect(NSMidX(screen.frame) - 24,
			    NSMidY(screen.frame) - 24, 48, 48));
			CHECK([item screen] == screen);
		}
		CHECK(item.button == button &&
		    object_getIvar(existing, window) == original);
		item.length = 90;
		CHECK([record[@"root"] frame].size.width == 90);
		item.length = NSVariableStatusItemLength;
		button.title = @"Longer variable status item";
		CHECK([record[@"root"] frame].size.width > 90);
		item.visible = NO;
		CHECK(!item.visible);
		item.visible = YES;
		CHECK(item.visible && changes > 0);
		key = [@"NSStatusItem Preferred Position "
		    stringByAppendingString:item.autosaveName];
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mkd_status_preferred_position(
		    (__bridge void *)item)));
		[NSUserDefaults.standardUserDefaults setFloat:123 forKey:key];
		CHECK(mkd_status_preferred_position((__bridge void *)item) ==
		    123);
		[NSUserDefaults.standardUserDefaults removeObjectForKey:key];
		CHECK(isinf(mkd_status_preferred_position(
		    (__bridge void *)item)) &&
		    isinf(mkd_status_preferred_position(NULL)));
		menu = [NSMenu new];
		[menu addItemWithTitle:@"Fixture" action:nil
		    keyEquivalent:@""];
		item.menu = menu;
		CHECK([mkd_status_lifecycle_items() count] == 1 &&
		    [[NSSet setWithArray:NSApp.windows] isEqual:windows]);
		item.length = 60;
		CHECK(NSWidth(button.frame) == 60);
		method = backing_alloc_method();
		allocation = method_setImplementation(method, (IMP)allocate);
		CHECK(mkd_status_lifecycle_unhook() &&
		    object_getIvar(item, window) && button.window &&
		    item.button == button &&
		    [item screen] == button.window.screen &&
		    item.menu == menu && item.visible);
		[button.window layoutIfNeeded];
		CHECK(NSWidth(button.window.frame) >= 60 &&
		    NSHeight(button.window.frame) ==
		    NSHeight(original.frame) &&
		    NSWidth(button.frame) == 60);
		CHECK(mkd_status_lifecycle_hook(changed, 1) &&
		    method_getImplementation(method) == (IMP)allocate);
		next = [NSStatusBar.systemStatusBar statusItemWithLength:22];
		CHECK(!object_getIvar(next, window) &&
		    [mkd_status_lifecycle_state(next)[@"identity"]
		    unsignedLongLongValue] > identity);
		[NSStatusBar.systemStatusBar removeStatusItem:next];
		CHECK(mkd_status_lifecycle_unhook());
		method_setImplementation(method, allocation);
		CHECK(mkd_status_lifecycle_unhook());
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[NSStatusBar.systemStatusBar removeStatusItem:existing];
		puts("PASS: windowless creation, content/length/visibility, "
		    "placement, preferred position and chained rehook");
	}
	@autoreleasepool {
		retainedmodels();
		existingbuttonsubclass();
		puts("PASS: retained model backing, orphan cleanup, contract "
		    "rejection and reentrant disposal recovery");
	}
	@autoreleasepool {
		localitem();
		creationclasses();
		arbitrarycustomclasses();
		replacecustom(NO);
		replacecustom(YES);
		lifecycle_fsm();
		puts("PASS: 12-class equivalence coverage keeps unique "
		    "identities, no backings and exact FSM restoration");
	}
	check_retired_windows_gone();
#ifdef MKD_STATUS_UNIT_SUITE
	if (test_status_bitmap() != 0)
		return 1;
	if (test_status_menus() != 0)
		return 1;
#endif
	return 0;
}
