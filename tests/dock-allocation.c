#include "helpers.h"
#include "../src/dock/lifecycle.c"

extern id objc_alloc(Class class);
static unsigned initialized, destroyed, raw_destroyed;
static Ivar initialized_field;

static id initialize_fixture(id self, SEL selector) {
	(void)selector; *((char *)self + ivar_getOffset(initialized_field)) = 1; initialized++; return self;
}
static void destroy_fixture(id self, SEL selector) {
	struct objc_super super = {self, objc_getClass("NSObject")};
	if (!*((char *)self + ivar_getOffset(initialized_field))) raw_destroyed++;
	destroyed++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
}

int main(void) {
	id pool = MSG(id, CLS("NSAutoreleasePool"), "new"), object, unrelated;
	Class cls = objc_allocateClassPair(objc_getClass("NSObject"), "MAK4DockAllocationFixture", 0), child;
	struct hook hook = {0};

	CHECK(cls && class_addIvar(cls, "initialized", 1, 0, "c") &&
	    class_addMethod(cls, sel_registerName("init"), (IMP)initialize_fixture, "@16@0:8") &&
	    class_addMethod(cls, sel_registerName("dealloc"), (IMP)destroy_fixture, "v16@0:8"));
	objc_registerClassPair(cls);
	initialized_field = class_getInstanceVariable(cls, "initialized");
	child = objc_allocateClassPair(cls, "MAK4DockAllocationChild", 0); CHECK(child);
	objc_registerClassPair(child);
	hook.metaclass = object_getClass((id)cls);
	hook.method = class_getClassMethod(cls, sel_registerName("allocWithZone:"));
	CHECK(hook.method && !strcmp(method_getTypeEncoding(hook.method), "@24@0:8^{_NSZone=}16"));
	hook.original = method_getImplementation(hook.method);
	hook.replacement = (IMP)refuseallocation;
	for (unsigned i = 0; i < 4; i++) {
		installallocation(&hook);
		CHECK(!objc_alloc(cls) && !MSG(id, (id)cls, "alloc") && !MSG1(id, (id)cls, "allocWithZone:", void *, NULL) &&
		    !objc_alloc(child) && !MSG(id, (id)cls, "new") && !initialized && !destroyed && !raw_destroyed);
		unrelated = MSG(id, CLS("NSObject"), "new"); CHECK(unrelated);
		MSG(void, unrelated, "release");
		method_setImplementation(hook.method, hook.original);
	}
	CHECK(dock_lifecycle_tiles() == 20);
	object = MSG(id, objc_alloc(cls), "init"); CHECK(object && initialized == 1);
	MSG(void, object, "release");
	CHECK(destroyed == 1 && !raw_destroyed && !dispatch_group_wait(mak4_calls(), DISPATCH_TIME_NOW));
	MSG(void, pool, "drain");
	puts("PASS: Dock allocation gates create no raw objects, preserve unrelated allocators and restore native construction");
	return 0;
}
