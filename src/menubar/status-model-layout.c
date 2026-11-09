#include <CommonCrypto/CommonDigest.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <string.h>

#include "status-model.h"
#include "status-model-layout.h"

static Method layout;
static IMP original;

static void
resize(id self, SEL selector)
{
	if (!mak4_status_model_context(self))
		((void (*)(id, SEL))original)(self, selector);
}

int
mak4_status_model_layout_hook(void)
{
	static const unsigned char expected[CC_SHA256_DIGEST_LENGTH] = {
		0x41, 0x91, 0x78, 0x6a, 0x6f, 0x3a, 0x18, 0x23,
		0x8d, 0x27, 0x5e, 0x24, 0x8d, 0xca, 0x32, 0xfc,
		0xd0, 0xb5, 0xa4, 0x7d, 0x43, 0x37, 0xf5, 0x8e,
		0x47, 0xb2, 0xd9, 0x9e, 0x12, 0x26, 0xf2, 0xee
	};
	unsigned char hash[CC_SHA256_DIGEST_LENGTH];
	Method method;
	IMP implementation;
	const void *code;

	if (!pthread_main_np())
		return 0;
	if (layout)
		return method_getImplementation(layout) == (IMP)resize;
	method = class_getInstanceMethod(objc_getClass("NSWindow"),
	    sel_registerName("_changeWindowFrameFromConstraintsIfNecessary"));
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return 0;
	implementation = method_getImplementation(method);
	code = ptrauth_strip((void *)implementation,
	    ptrauth_key_function_pointer);
	CC_SHA256(code, 0x1a8, hash);
	if (memcmp(hash, expected, sizeof(hash)))
		return 0;
	layout = method;
	original = method_setImplementation(layout, (IMP)resize);
	return 1;
}

void
mak4_status_model_layout_unhook(void)
{
	if (layout && method_getImplementation(layout) == (IMP)resize) {
		method_setImplementation(layout, original);
		layout = NULL;
	}
}
