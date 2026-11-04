#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/dock/minimize-target.h"
#ifdef MAK4_MINIMIZE_PROBE
static int entries(void);
#endif

int
main(void)
{
	CGRect icon = CGRectMake(-1200, 12, 32, 32), bounds;
	id descriptor;
	int ok;

	descriptor = mak4_minimize_descriptor(icon);
	if (!descriptor)
		return 1;
	memcpy(&bounds, (const char *)descriptor + 0x138, sizeof(bounds));
	ok = CGRectEqualToRect(CGRectInset(bounds, 4, 4), icon);
	ok &= class_getSuperclass(object_getClass(descriptor)) ==
	      objc_getClass("NSObject");
#ifdef MAK4_MINIMIZE_PROBE
	ok &= entries();
#endif
	((id (*)(id, SEL))objc_msgSend)(descriptor,
	                                sel_registerName("retain"));
	((void (*)(id, SEL))objc_msgSend)(descriptor,
	                                  sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(descriptor,
	                                  sel_registerName("release"));
	printf("%s: native target layout, negative origin, icon inset and "
	       "ordinary object lifetime\n",
	       ok ? "PASS" : "FAIL");
	return !ok;
}

#ifdef MAK4_MINIMIZE_PROBE
void mak4_minimize_probe(uintptr_t single, uintptr_t group, uintptr_t restoring);
void *singlecall(void *contents, uint64_t psn, uint32_t window);
void *groupcall(void *contents, uint64_t psn, uint32_t window);
void singleresume(void);
void groupresume(void);
void *restorecall(void *contents, uint64_t psn, uint32_t window);
void restoreresume(void);
__asm__(".text\n.p2align 2\n"
        "_singlecall:\n"
        " stp x22,x24,[sp,#-32]!\n str x30,[sp,#16]\n"
        " b _mak4_minimize_entry\n"
        "_singleresume:\n"
        " mov x0,x22\n ldr x30,[sp,#16]\n ldp x22,x24,[sp],#32\n ret\n"
        "_groupcall:\n"
        " stp x22,x24,[sp,#-32]!\n str x30,[sp,#16]\n"
        " b _mak4_minimize_group_entry\n"
        "_groupresume:\n"
        " mov x0,x24\n ldr x30,[sp,#16]\n ldp x22,x24,[sp],#32\n ret\n"
        "_restorecall:\n"
        " stp x20,x30,[sp,#-16]!\n"
        " b _mak4_minimize_restore_entry\n"
        "_restoreresume:\n"
        " mov x0,x20\n ldp x20,x30,[sp],#16\n ret\n");

static int
entries(void)
{
	uint32_t psnwords[2] = {1, 2};
	uint64_t psn;
	id object;
	CGRect bounds;
	int ok = 1, i;

	memcpy(&psn, psnwords, sizeof(psn));
	mak4_minimize_probe(
	    (uintptr_t)ptrauth_strip((void *)singleresume,
	                             ptrauth_key_function_pointer),
	    (uintptr_t)ptrauth_strip((void *)groupresume,
	                             ptrauth_key_function_pointer),
	    (uintptr_t)ptrauth_strip((void *)restoreresume,
	                             ptrauth_key_function_pointer));
	for (i = 0; i < 3; i++) {
		object =
		    i == 2 ? restorecall(NULL, psn, 1) :
		    i ? groupcall(NULL, psn, 1) : singlecall(NULL, psn, 1);
		if (!object)
			return 0;
		memcpy(&bounds, (const char *)object + 0x138, sizeof(bounds));
		ok &= CGRectEqualToRect(CGRectInset(bounds, 4, 4),
		                        CGRectMake(-1200, 12, 32, 32));
		ok &= !memcmp(((void *(*)(id, SEL))objc_msgSend)(
		    object, sel_registerName("psn")), &psn, sizeof(psn));
		((void (*)(id, SEL))objc_msgSend)(object,
		                                  sel_registerName("release"));
	}
	return ok;
}
#endif
