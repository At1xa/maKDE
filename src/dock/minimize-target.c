/*
 * Dock 14.5, 485b9145-9ff0-3738-b6fd-dc9d9eb50e6c.
 * Parent lookup/retain: grouped minimize 0x1000511a4 (x24), with title
 * 0x100063454 (x22), restore 0x100063cbc (x20). Minimize uses the
 * animation at 0x10006369c, which reads
 * only Tile::fGlobalBounds from the parent, at +0x138, then insets 4 pt.
 * A retained NSObject with indexed storage supplies that rectangle without
 * creating a native tile. Native minimized-list and completion work remain.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "../inject/calls.h"
#include "minimize-target.h"

#define BOUNDS 0x138
static const uint32_t lookup[] = {0x97fff1bf, 0xaa1d03fd, 0x940a16fd,
                                  0xaa0003f6};
static const uint32_t grouped[] = {0x94003a6b, 0xaa1d03fd, 0x940a5fa9,
                                   0xaa0003f8};
static const uint32_t restore[] = {0x97ffefa5, 0xaa1d03fd, 0x940a14e3,
                                   0xaa0003f4};
static CFMessagePortRef registry;
static struct Mak4MinimizeTarget *targets;
static size_t ntargets;
static intptr_t image_slide;
static int active;
static Class descriptorclass;
static id (*original)(id, uint64_t, uint32_t);
static id (*retainreturn)(id);
static int (*windowbounds)(uint32_t, uint32_t, CGRect *);
static uint32_t *connection;
static unsigned long routed, fallbacks;
static uint32_t lastwindow;
static CGRect lasticon;
__attribute__((visibility("hidden"))) uintptr_t mak4_minimize_resume;
__attribute__((visibility("hidden"))) uintptr_t mak4_minimize_group_resume;
__attribute__((visibility("hidden"))) uintptr_t mak4_minimize_restore_resume;

static int
patch(uint32_t *target, const uint32_t *words, size_t count)
{
	uintptr_t base = (uintptr_t)target & ~(uintptr_t)(vm_page_size - 1);
	mach_vm_address_t page = base;
	vm_prot_t current, maximum;
	void *copy;
	kern_return_t result = KERN_PROTECTION_FAILURE;

	if ((uintptr_t)(target + count) > base + vm_page_size)
		return 0;
	if (!memcmp(target, words, count * 4))
		return 1;
	copy = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE | MAP_ANON, -1, 0);
	if (copy == MAP_FAILED)
		return 0;
	memcpy(copy, (void *)base, vm_page_size);
	memcpy((char *)copy + (uintptr_t)target - base, words, count * 4);
	if (!mprotect(copy, vm_page_size, PROT_READ | PROT_EXEC)) {
		sys_icache_invalidate(copy, vm_page_size);
		result =
		    mach_vm_remap(mach_task_self(), &page, vm_page_size, 0,
		                  VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
		                  mach_task_self(), (mach_vm_address_t)copy, 0,
		                  &current, &maximum, VM_INHERIT_NONE);
		if (result == KERN_SUCCESS)
			sys_icache_invalidate((void *)base, vm_page_size);
	}
	munmap(copy, vm_page_size);
	return result == KERN_SUCCESS;
}

static int
validrect(CGRect rect)
{
	return isfinite(rect.origin.x) && isfinite(rect.origin.y) &&
	       isfinite(rect.size.width) && isfinite(rect.size.height) &&
	       rect.size.width > 0 && rect.size.height > 0;
}

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	struct Mak4MinimizeTarget *copy;
	CFIndex size;
	size_t i, count;

	(void)port, (void)message, (void)context;
	if (!data || (size = CFDataGetLength(data)) < 0 ||
	    size % sizeof(*copy) || (size_t)size > 1024 * sizeof(*copy))
		return NULL;
	count = (size_t)size / sizeof(*copy);
	copy = size ? malloc((size_t)size) : NULL;
	if (size && !copy)
		return NULL;
	if (size)
		memcpy(copy, CFDataGetBytePtr(data), (size_t)size);
	for (i = 0; i < count; i++)
		if (!validrect(copy[i].icon) || !validrect(copy[i].screen)) {
			free(copy);
			return NULL;
		}
	free(targets);
	targets = copy;
	ntargets = count;
	return NULL;
}

static void *
descriptorpsn(id object, SEL selector)
{
	(void)selector;
	return (char *)object + BOUNDS + sizeof(CGRect);
}

void *
mak4_minimize_descriptor(CGRect icon)
{
	Class class = descriptorclass;
	size_t size;
	id object;

	if (!class) {
		class = objc_allocateClassPair(objc_getClass("NSObject"),
		                              "MAK4PanelMinimizeTarget", 0);
		if (!class)
			return NULL;
		if (!class_addMethod(class, sel_registerName("psn"),
		                     (IMP)descriptorpsn, "^v@:")) {
			objc_disposeClassPair(class);
			return NULL;
		}
		objc_registerClassPair(class);
		descriptorclass = class;
	}
	size = class_getInstanceSize(class);
	if (size > BOUNDS || !validrect(icon))
		return NULL;
	object = class_createInstance(class,
	    BOUNDS + sizeof(icon) + sizeof(uint64_t) - size);
	if (object) {
		icon = CGRectInset(icon, -4, -4);
		memcpy((char *)object + BOUNDS, &icon, sizeof(icon));
	}
	return object;
}

__attribute__((used, visibility("hidden"))) id
mak4_minimize_parent(id contents, uint64_t psn, uint32_t window)
{
	CGRect bounds = CGRectZero, overlap;
	double best = -1, area;
	size_t i, selected = (size_t)-1;
	id parent;

	dispatch_group_enter(mak4_calls());
	windowbounds(*connection, window, &bounds);
	for (i = 0; i < ntargets; i++) {
		if (memcmp(targets[i].psn, &psn, sizeof(psn)))
			continue;
		overlap = CGRectIntersection(bounds, targets[i].screen);
		area = CGRectIsNull(overlap)
		           ? 0
		           : overlap.size.width * overlap.size.height;
		if (area > best) {
			best = area;
			selected = i;
		}
	}
	parent = selected != (size_t)-1
	             ? mak4_minimize_descriptor(targets[selected].icon)
	             : nil;
	if (!parent) {
		fallbacks++;
		parent = retainreturn(original(contents, psn, window));
	} else {
		memcpy((char *)parent + BOUNDS + sizeof(CGRect), &psn,
		       sizeof(psn));
		routed++;
		lastwindow = window;
		lasticon = targets[selected].icon;
	}
	dispatch_group_leave(mak4_calls());
	return parent;
}

const char *
mak4_minimize_status(void)
{
	static char text[256];

	snprintf(text, sizeof(text),
	         "minimize targets=%zu routed=%lu fallback=%lu last=%u "
	         "icon=%g,%g %gx%g",
	         ntargets, routed, fallbacks, lastwindow, lasticon.origin.x,
	         lasticon.origin.y, lasticon.size.width, lasticon.size.height);
	return text;
}

void mak4_minimize_entry(void);
void mak4_minimize_group_entry(void);
void mak4_minimize_restore_entry(void);
__asm__(".text\n.p2align 2\n.private_extern _mak4_minimize_entry\n"
        "_mak4_minimize_entry:\n"
        " stp x29,x30,[sp,#-16]!\n"
        " bl _mak4_minimize_parent\n"
        " mov x22,x0\n"
        " ldp x29,x30,[sp],#16\n"
        " adrp x16,_mak4_minimize_resume@PAGE\n"
        " ldr x16,[x16,_mak4_minimize_resume@PAGEOFF]\n"
        " br x16\n"
        ".p2align 2\n.private_extern _mak4_minimize_group_entry\n"
        "_mak4_minimize_group_entry:\n"
        " stp x29,x30,[sp,#-16]!\n"
        " bl _mak4_minimize_parent\n"
        " mov x24,x0\n"
        " ldp x29,x30,[sp],#16\n"
        " adrp x16,_mak4_minimize_group_resume@PAGE\n"
        " ldr x16,[x16,_mak4_minimize_group_resume@PAGEOFF]\n"
        " br x16\n"
        ".p2align 2\n.private_extern _mak4_minimize_restore_entry\n"
        "_mak4_minimize_restore_entry:\n"
        " stp x29,x30,[sp,#-16]!\n"
        " bl _mak4_minimize_parent\n"
        " mov x20,x0\n"
        " ldp x29,x30,[sp],#16\n"
        " adrp x16,_mak4_minimize_restore_resume@PAGE\n"
        " ldr x16,[x16,_mak4_minimize_restore_resume@PAGEOFF]\n"
        " br x16\n");

int
mak4_minimize_start(intptr_t slide, const char **error)
{
	uint32_t *site = (uint32_t *)(0x100063454ULL + slide);
	uint32_t jump[4] = {0x58000050, 0xd61f0200, 0, 0};
	uint32_t animate = 0x1400001d;
	uint32_t animate_group = 0x1400005a;
	static const uint32_t effect[] = {0xd503237f, 0xd10443ff, 0x6d0933ed,
	                                  0x6d0a2beb};
	static const uint32_t findparent[] = {0xd503237f, 0xd10103ff,
	                                      0xa90157f6, 0xa9024ff4};
	uintptr_t entry;
	CFRunLoopSourceRef source;
	CFMessagePortRef host;
	CFDataRef snapshot = NULL;

	if (active)
		return 0;
	if (memcmp(site, lookup, sizeof(lookup)) ||
	    memcmp((void *)(0x1000511a4ULL + slide), grouped,
	           sizeof(grouped)) ||
	    memcmp((void *)(0x100063cbcULL + slide), restore,
	           sizeof(restore)) ||
	    *(uint32_t *)(0x1000511e0ULL + slide) != 0x37080b49 ||
	    memcmp((void *)(0x10006369cULL + slide), effect, sizeof(effect)) ||
	    memcmp((void *)(0x10005fb50ULL + slide), findparent,
	           sizeof(findparent)) ||
	    *(uint32_t *)(0x100063494ULL + slide) != 0x370803a8 ||
	    *(uint32_t *)(0x1003ca078ULL + slide) != BOUNDS) {
		*error = "Dock minimize target contract differs from admitted "
		         "build";
		return -1;
	}
	windowbounds = dlsym(RTLD_DEFAULT, "CGSGetWindowBounds");
	retainreturn =
	    dlsym(RTLD_DEFAULT, "objc_retainAutoreleasedReturnValue");
	if (!windowbounds || !retainreturn) {
		*error = "Dock minimize target symbols unavailable";
		return -1;
	}
	registry = CFMessagePortCreateLocal(
	    NULL, CFSTR("org.mak4.panel.minimize"), receive, NULL, NULL);
	if (!registry) {
		*error = "Panel minimize target registry already owned";
		return -1;
	}
	image_slide = slide;
	connection = (uint32_t *)(0x1003ebee0ULL + slide);
	original = ptrauth_sign_unauthenticated(
	    (void *)(0x10005fb50ULL + slide), ptrauth_key_function_pointer, 0);
	mak4_minimize_resume = (uintptr_t)(site + 4);
	mak4_minimize_group_resume = 0x1000511b4ULL + slide;
	mak4_minimize_restore_resume = 0x100063cccULL + slide;
	source = CFMessagePortCreateRunLoopSource(NULL, registry, 0);
	if (!source) {
		CFMessagePortInvalidate(registry);
		CFRelease(registry);
		registry = NULL;
		*error = "Cannot create minimize target source";
		return -1;
	}
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	if (host) {
		if (CFMessagePortSendRequest(
		        host, 8, NULL, .01, .05, kCFRunLoopDefaultMode,
		        &snapshot) == kCFMessagePortSuccess &&
		    snapshot)
			receive(NULL, 0, snapshot, NULL);
		if (snapshot)
			CFRelease(snapshot);
		CFRelease(host);
	}
	entry = (uintptr_t)ptrauth_strip((void *)mak4_minimize_entry,
	                                 ptrauth_key_function_pointer);
	memcpy(jump + 2, &entry, sizeof(entry));
	active = 1;
	if (!patch(site, jump, 4) ||
	    !patch((uint32_t *)(0x100063494ULL + slide), &animate, 1))
		goto rollback;
	entry = (uintptr_t)ptrauth_strip((void *)mak4_minimize_group_entry,
	                                 ptrauth_key_function_pointer);
	memcpy(jump + 2, &entry, sizeof(entry));
	if (!patch((uint32_t *)(0x1000511a4ULL + slide), jump, 4) ||
	    !patch((uint32_t *)(0x1000511e0ULL + slide), &animate_group, 1))
		goto rollback;
	entry = (uintptr_t)ptrauth_strip((void *)mak4_minimize_restore_entry,
	                                 ptrauth_key_function_pointer);
	memcpy(jump + 2, &entry, sizeof(entry));
	if (!patch((uint32_t *)(0x100063cbcULL + slide), jump, 4))
		goto rollback;
	return 0;

rollback:
	mak4_minimize_stop();
	*error = "Cannot install Dock minimize target entry";
	return -1;
}

int
mak4_minimize_active(void)
{
	return active;
}

int
mak4_minimize_stop(void)
{
	uint32_t preference = 0x370803a8;
	uint32_t group_preference = 0x37080b49;

	if (!active)
		return 0;
	if (!patch((uint32_t *)(0x100063454ULL + image_slide), lookup, 4) ||
	    !patch((uint32_t *)(0x100063494ULL + image_slide), &preference,
	           1) ||
	    !patch((uint32_t *)(0x1000511a4ULL + image_slide), grouped, 4) ||
	    !patch((uint32_t *)(0x1000511e0ULL + image_slide),
	           &group_preference, 1) ||
	    !patch((uint32_t *)(0x100063cbcULL + image_slide), restore, 4))
		return -1;
	CFMessagePortInvalidate(registry);
	CFRelease(registry);
	registry = NULL;
	free(targets);
	targets = NULL;
	ntargets = 0;
	if (descriptorclass)
		objc_disposeClassPair(descriptorclass);
	descriptorclass = Nil;
	active = 0;
	return 0;
}

#ifdef MAK4_MINIMIZE_PROBE
static int
probebounds(uint32_t cid, uint32_t window, CGRect *rect)
{
	(void)cid, (void)window;
	*rect = CGRectMake(-1300, 180, 400, 300);
	return 0;
}

void
mak4_minimize_probe(uintptr_t single, uintptr_t group, uintptr_t restoring)
{
	static uint32_t cid;
	struct Mak4MinimizeTarget target = {
	    {1, 2}, {{-1200, 12}, {32, 32}}, {{-1440, 0}, {1440, 900}}};
	CFDataRef data;

	data = CFDataCreate(NULL, (const UInt8 *)&target, sizeof(target));
	receive(NULL, 0, data, NULL);
	CFRelease(data);
	target.icon.origin.x = NAN;
	data = CFDataCreate(NULL, (const UInt8 *)&target, sizeof(target));
	receive(NULL, 0, data, NULL);
	CFRelease(data);
	connection = &cid;
	windowbounds = probebounds;
	mak4_minimize_resume = single;
	mak4_minimize_group_resume = group;
	mak4_minimize_restore_resume = restoring;
}
#endif
