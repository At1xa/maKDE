#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/status-ax-target.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "line %d: %s\n", __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

static id
children(id self, SEL selector)
{
	return objc_getAssociatedObject(self, selector);
}

static void
setchildren(id group, id *values, CFIndex count)
{
	CFArrayRef array;

	array = CFArrayCreate(NULL, (const void **)values, count,
	    &kCFTypeArrayCallBacks);
	CHECK(array);
	objc_setAssociatedObject(group,
	    sel_registerName("accessibilityChildren"), (id)array,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	CFRelease(array);
}

int
main(void)
{
	Class groupclass;
	id group, first, second, values[2];
	void *targets[2] = {NULL, NULL};

	object((id)objc_getClass("NSApplication"), "sharedApplication");
	groupclass = objc_allocateClassPair(objc_getClass("NSView"),
	    "AXTargetGroup", 0);
	CHECK(groupclass && class_addMethod(groupclass,
	    sel_registerName("accessibilityChildren"), (IMP)children,
	    "@16@0:8"));
	objc_registerClassPair(groupclass);
	group = object((id)groupclass, "new");
	first = object((id)objc_getClass("NSButton"), "new");
	second = object((id)objc_getClass("NSButton"), "new");
	CHECK(!mak4_status_ax_target(first));
	((void (*)(id, SEL, SEL))objc_msgSend)(first,
	    sel_registerName("setAction:"),
	    sel_registerName("fixtureAction:"));
	((void (*)(id, SEL, SEL))objc_msgSend)(second,
	    sel_registerName("setAction:"),
	    sel_registerName("fixtureAction:"));
	values[0] = first;
	values[1] = second;
	setchildren(group, values, 1);
	CHECK(mak4_status_ax_target(group) == first);
	CHECK(mak4_status_ax_enabled(first));
	((void (*)(id, SEL, signed char))objc_msgSend)(first,
	    sel_registerName("setEnabled:"), 0);
	CHECK(mak4_status_ax_target(group) == first);
	CHECK(!mak4_status_ax_enabled(first));
	setchildren(group, values, 2);
	CHECK(!mak4_status_ax_target(group));
	CHECK(mak4_status_ax_targets(group, targets, 2) == 2);
	CHECK(targets[0] == first && targets[1] == second);
	CHECK(mak4_status_ax_targets(group, targets, 1) < 0);
	values[0] = group;
	setchildren(group, values, 1);
	CHECK(!mak4_status_ax_target(group));
	CHECK(mak4_status_ax_targets(group, targets, 2) < 0);
	setchildren(group, NULL, 0);
	CHECK(!mak4_status_ax_target(group));
	CHECK(!mak4_status_ax_target(NULL) &&
	    !mak4_status_ax_enabled(NULL));
	object(group, "release");
	object(first, "release");
	object(second, "release");
	puts("PASS: unique AX descendant, disabled action, ambiguity "
	    "and cycle");
	return 0;
}
