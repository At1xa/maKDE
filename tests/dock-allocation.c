#include "../src/dock/lifecycle.c"

extern id objc_alloc(Class class);

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    return 1; \
} } while (0)

static unsigned initialized, destroyed, raw_destroyed;
static Ivar initialized_field;

static id
initialize_fixture(id self, SEL selector)
{
	(void)selector;
	*((char *)self + ivar_getOffset(initialized_field)) = 1;
	initialized++;
	return self;
}

static void
destroy_fixture(id self, SEL selector)
{
	struct objc_super super = {self, objc_getClass("NSObject")};

	if (!*((char *)self + ivar_getOffset(initialized_field)))
		raw_destroyed++;
	destroyed++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	    selector);
}

int
main(void)
{
	Class class, child;
	struct hook hook = {0};
	id object, unrelated, pool;
	SEL allocate = sel_registerName("allocWithZone:");
	unsigned i;

	pool = MSG(id, CLS("NSAutoreleasePool"), "new");
	class = objc_allocateClassPair(objc_getClass("NSObject"),
	    "MAK4DockAllocationFixture", 0);
	CHECK(class);
	CHECK(class_addIvar(class, "initialized", 1, 0, "c"));
	CHECK(class_addMethod(class, sel_registerName("init"),
	    (IMP)initialize_fixture, "@16@0:8"));
	CHECK(class_addMethod(class, sel_registerName("dealloc"),
	    (IMP)destroy_fixture, "v16@0:8"));
	objc_registerClassPair(class);
	initialized_field = class_getInstanceVariable(class, "initialized");
	child = objc_allocateClassPair(class, "MAK4DockAllocationChild", 0);
	CHECK(child);
	objc_registerClassPair(child);
	hook.metaclass = object_getClass((id)class);
	hook.method = class_getClassMethod(class, allocate);
	CHECK(hook.method && !strcmp(method_getTypeEncoding(hook.method),
	    "@24@0:8^{_NSZone=}16"));
	hook.original = method_getImplementation(hook.method);
	hook.replacement = (IMP)refuseallocation;
	for (i = 0; i < 4; i++) {
		installallocation(&hook);
		CHECK(!objc_alloc(class));
		CHECK(!MSG(id, (id)class, "alloc"));
		CHECK(!MSG1(id, (id)class, "allocWithZone:", void *, NULL));
		CHECK(!objc_alloc(child));
		CHECK(!MSG(id, (id)class, "new"));
		CHECK(!initialized && !destroyed && !raw_destroyed);
		unrelated = MSG(id, CLS("NSObject"), "new");
		CHECK(unrelated);
		MSG(void, unrelated, "release");
		method_setImplementation(hook.method, hook.original);
	}
	CHECK(dock_lifecycle_tiles() == 20);
	object = MSG(id, objc_alloc(class), "init");
	CHECK(object && initialized == 1);
	MSG(void, object, "release");
	CHECK(destroyed == 1 && !raw_destroyed);
	CHECK(!dispatch_group_wait(mak4_calls(), DISPATCH_TIME_NOW));
	MSG(void, pool, "drain");
	puts("PASS: Dock allocation gates create no raw objects, preserve "
	    "unrelated allocators and restore native construction");
	return 0;
}
