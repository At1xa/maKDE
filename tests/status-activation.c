#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/status-activation.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static void *expected_module, *expected_coordinator, *loaded;
static unsigned initialized, destroyed, released, activated;

static void *
weak_init(void *storage, void *value)
{
	CHECK(value == expected_coordinator);
	CHECK((uintptr_t)storage % 16 == 0);
	++initialized;
	return storage;
}

static void
weak_destroy(void *storage)
{
	(void)storage;
	++destroyed;
}

void *
swift_weakLoadStrong(void *storage)
{
	(void)storage;
	return loaded;
}

void
swift_release(void *value)
{
	CHECK(value == loaded);
	++released;
}

static void
activate(void *box, void *module)
{
	CHECK((uintptr_t)box % 16 == 0 && module == expected_module);
	CHECK(initialized == destroyed + 1);
	++activated;
}

int
main(void)
{
	struct mak4_status_activation bridge = {0};
	Class root, child;
	id item, subclass, unrelated;
	void *image;
	int module, coordinator, other;

	CHECK(!mak4_status_activation_ready(&bridge, nil));
	root = objc_allocateClassPair(Nil, "MAK4ActivationFixture", 0);
	CHECK(root && class_addIvar(root, "module", sizeof(void *), 3, "^v"));
	objc_registerClassPair(root);
	child = objc_allocateClassPair(root, "MAK4ActivationChild", 0);
	CHECK(child);
	objc_registerClassPair(child);
	item = class_createInstance(root, 0);
	subclass = class_createInstance(child, 0);
	unrelated = class_createInstance(objc_getClass("NSObject"), 0);
	image = calloc(1, 0x6dcaf0);
	CHECK(item && subclass && unrelated && image);
	bridge.base = (uintptr_t)image;
	bridge.item_class = root;
	bridge.module_offset = ivar_getOffset(class_getInstanceVariable(root,
	    "module"));
	bridge.weak_init = weak_init;
	bridge.weak_destroy = weak_destroy;
	bridge.activate = activate;
	expected_module = &module;
	expected_coordinator = &coordinator;
	memcpy((char *)item + bridge.module_offset, &expected_module,
	    sizeof(void *));
	memcpy((char *)subclass + bridge.module_offset, &expected_module,
	    sizeof(void *));
	CHECK(!mak4_status_activation_ready(&bridge, item));
	memcpy((char *)image + 0x6dcae8, &expected_coordinator,
	    sizeof(void *));
	CHECK(mak4_status_activation_ready(&bridge, item));
	CHECK(mak4_status_activation_ready(&bridge, subclass));
	CHECK(!mak4_status_activation_ready(&bridge, unrelated));
	loaded = expected_coordinator;
	CHECK(mak4_status_activation_press(&bridge, item));
	CHECK(initialized == 1 && destroyed == 1 && released == 1 &&
	    activated == 1);
	loaded = NULL;
	CHECK(!mak4_status_activation_press(&bridge, item));
	CHECK(initialized == 2 && destroyed == 2 && released == 1 &&
	    activated == 1);
	loaded = &other;
	CHECK(!mak4_status_activation_press(&bridge, item));
	CHECK(initialized == 3 && destroyed == 3 && released == 2 &&
	    activated == 1);
	object_dispose(item);
	object_dispose(subclass);
	object_dispose(unrelated);
	free(image);
	puts("PASS: activation class ownership, module readiness "
	    "and weak lifetime");
	return 0;
}
