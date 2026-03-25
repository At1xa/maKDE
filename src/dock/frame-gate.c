/*
 * The Dock draws itself from one thread, AnimationThreadProc (DockAnimation.c,
 * 0x100018364), which sleeps on a condition variable (0x1003d3668) until
 * StartAnimation (0x100030608) sets its flag and signals it. Each frame runs
 * the Dock's update (0x100030660: pointer, magnification, tiles, window
 * order) in a SkyLight and Core Animation transaction. StartAnimation holds
 * the binary's only pthread_cond_signal call and is the only signaller of
 * that variable, so the Dock's import slot for it is wrapped: the animation
 * wake is held back and every other call passes through. Spaces, Mission
 * Control and wallpaper run on their own paths.
 *
 * A minimize (DSMinimizeWindowWithTitle, 0x1000633c0) into the application's
 * tile completes on a timer. Otherwise it makes a DOCKWindowTile and animates
 * it on that thread, and the app waits for completion (0x17aec on its Dock
 * client port) until a timeout. When the tile cannot be made, the Dock sends
 * that completion at once without animating, so window tiles are refused.
 * Their windows are ordered out here; restore requests retain native handling
 * and explicitly order the window back in without an animation frame.
 *
 * Admitted: Dock arm64e 485B9145-9FF0-3738-B6FD-DC9D9EB50E6C, StartAnimation
 * instructions 0x100030608..0x100030660.
 */
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mig.h>
#include <mach/ndr.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "frame-gate.h"
#include "../inject/calls.h"
#include "import-page.h"
#include "lifecycle.h"
#include "minimize-target.h"

#define BASE 0x100000000ULL
#define START 0x100030608ULL
#define COND 0x1003d3668ULL
#define STOP 0x10005a2fcULL
#define RUNNING 0x1003d3698ULL

typedef int (*Signal)(pthread_cond_t *);
typedef int (*Lock)(pthread_mutex_t *);
typedef struct {
	unsigned int high, low;
} Psn;
typedef struct {
	mach_msg_header_t header;
	NDR_record_t ndr;
	Psn psn;
	uint32_t window, relative;
	int32_t order;
	uint32_t transaction;
} RestoreRequest;

static const uint8_t uuid[16] = {
	0x48, 0x5b, 0x91, 0x45, 0x9f, 0xf0, 0x37, 0x38,
	0xb6, 0xfd, 0xdc, 0x9d, 0x9e, 0xb5, 0x0e, 0x6c
};
/* StartAnimation: lock, flag = 1, signal COND, unlock. */
static const uint32_t start[] = {
	0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd, 0xf0001d13,
	0x9118a273, 0xaa1303e0, 0x940ae30b, 0x52800028, 0xd0001d89,
	0x3931e128, 0xf0001d00, 0x9119a000, 0x940ae2e9, 0xaa1303e0,
	0xa9417bfd, 0xa8c24ff4, 0xd50323ff, 0xca1e07d0, 0xb6f00050,
	0xd4388e20, 0x140ae301
};
static const uint32_t threadstart[] = {
	0xd503237f, 0xd10543ff, 0x6d0b3bef, 0x6d0c33ed
};
static const uint32_t updatestart[] = {
	0xd503237f, 0xa9bd57f6, 0xa9014ff4, 0xa9027bfd
};
/* StopAnimation: running = 0, StartAnimation, join the thread. */
static const uint32_t stop[] = {
	0xd503237f, 0xd10083ff, 0xa9017bfd, 0x910043fd, 0xb0001bc8,
	0x911a6108, 0x089ffd1f, 0x97ff58bc
};
static volatile uint8_t *running;

static void **slot;
static void *saved;
static Signal original;
static pthread_cond_t *cond;
static volatile unsigned long held;
static Method tileinit;
static IMP tileoriginal;
static unsigned long refused;
static pthread_mutex_t *animationmutex;
static void (*startanimation)(void);
static void **lockslot;
static void *locksaved;
static Lock originallock;
static pthread_t mainthread, animationthread;
static int animationknown, blocking;
static pthread_cond_t parked = PTHREAD_COND_INITIALIZER;
static pthread_cond_t settled = PTHREAD_COND_INITIALIZER;
static int quiescent;
static void **restoreslot, *restoresaved;
static void (*restorenative)(const RestoreRequest *, mig_reply_error_t *);
static int (*orderwindow)(uint32_t, uint32_t, int, uint32_t);
static int (*releasewindow)(uint32_t, uint32_t);
static uint32_t *connection;

static void
order(uint32_t window, int place, uint32_t relative)
{
	int result;

	result = orderwindow(*connection, window, place, relative);
	if (result)
		fprintf(stderr, "mak4: window %u ordering failed: %d\n",
		    window, result);
}

/* Keep native validation, minimized-list removal and client completion. */
static void
restorewindowcall(const RestoreRequest *request, mig_reply_error_t *reply)
{
	restorenative(request, reply);
	if (request->header.msgh_size != sizeof(*request) ||
	    (request->header.msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    reply->RetCode != KERN_SUCCESS)
		return;
	order(request->window, request->relative ? request->order : 1,
	    request->relative);
	/* Native endMinMax releases the window after its ordering frame. */
	releasewindow(*connection, request->window);
}

static void
restorewindow(const RestoreRequest *request, mig_reply_error_t *reply)
{
	dispatch_group_enter(mak4_calls());
	restorewindowcall(request, reply);
	dispatch_group_leave(mak4_calls());
}

static int
animation(void)
{
	pthread_t self;
	char name[64];

	self = pthread_self();
	if (pthread_equal(self, mainthread))
		return 0;
	if (__atomic_load_n(&animationknown, __ATOMIC_ACQUIRE))
		return pthread_equal(self, animationthread);
	if (pthread_getname_np(self, name, sizeof(name)) ||
	    strcmp(name, "com.apple.dock.animation"))
		return 0;
	animationthread = self;
	__atomic_store_n(&animationknown, 1, __ATOMIC_RELEASE);
	return 1;
}

static int
lockgatecall(pthread_mutex_t *mutex)
{
	int result;

	result = originallock(mutex);
	if (result || mutex != animationmutex || !animation())
		return result;
	while (__atomic_load_n(&blocking, __ATOMIC_ACQUIRE)) {
		quiescent = 1;
		pthread_cond_signal(&settled);
		pthread_cond_wait(&parked, mutex);
	}
	quiescent = 0;
	return 0;
}

static int
lockgate(pthread_mutex_t *mutex)
{
	int result;

	dispatch_group_enter(mak4_calls());
	result = lockgatecall(mutex);
	dispatch_group_leave(mak4_calls());
	return result;
}

static int
admitted(const struct mach_header_64 *header)
{
	const struct load_command *lc;
	uint32_t i;

	if (header->magic != MH_MAGIC_64)
		return 0;
	lc = (const struct load_command *)(header + 1);
	for (i = 0; i < header->ncmds; i++) {
		if (lc->cmd == LC_UUID)
			return !memcmp(((const struct uuid_command *)lc)->uuid,
			    uuid, sizeof(uuid));
		lc = (const struct load_command *)((const char *)lc +
		    lc->cmdsize);
	}
	return 0;
}

/*
 * A quitting Dock clears its running flag, wakes the animation thread and
 * joins it (StopAnimation); the parked thread is released so it can exit.
 */
static int
gatecall(pthread_cond_t *c)
{
	if (c != cond)
		return original(c);
	if (__atomic_load_n(running, __ATOMIC_ACQUIRE)) {
		held++;
		return 0;
	}
	pthread_mutex_lock(animationmutex);
	__atomic_store_n(&blocking, 0, __ATOMIC_RELEASE);
	pthread_cond_broadcast(&parked);
	pthread_mutex_unlock(animationmutex);
	return original(c);
}

static int
gate(pthread_cond_t *c)
{
	int result;

	dispatch_group_enter(mak4_calls());
	result = gatecall(c);
	dispatch_group_leave(mak4_calls());
	return result;
}

/* -[DOCKWindowTile initWithWindow:psn:tid:parentTile:] */
static id
refusetilecall(id self, SEL selector, unsigned int window, Psn psn,
    unsigned int tid, id parent)
{
	(void)selector, (void)psn, (void)tid, (void)parent;
	/* A nil tile completes without running the ordering frame. */
	order(window, 0, 0);
	refused++;
	((void (*)(id, SEL))objc_msgSend)(self, sel_registerName("release"));
	return nil;
}

static id
refusetile(id self, SEL selector, unsigned int window, Psn psn,
    unsigned int tid, id parent)
{
	id result;

	dispatch_group_enter(mak4_calls());
	result = refusetilecall(self, selector, window, psn, tid, parent);
	dispatch_group_leave(mak4_calls());
	return result;
}

static void **
findslot(const struct mach_header_64 *header, void *target)
{
	unsigned long size = 0, i;
	void **section;

	section = (void **)getsectiondata(header, "__DATA_CONST",
	    "__auth_got", &size);
	if (!section)
		return NULL;
	target = ptrauth_strip(target, ptrauth_key_asia);
	for (i = 0; i < size / sizeof(void *); i++)
		if (ptrauth_strip(section[i], ptrauth_key_asia) == target)
			return &section[i];
	return NULL;
}

int
dock_frames_retire(const char **error)
{
	const struct mach_header_64 *header;
	intptr_t slide;
	void *value;
	struct timespec deadline;
	int result;
	static const uint32_t restorestart[] = {
		0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd,
		0xaa0103f3, 0xb9400008, 0x37f80188, 0xb9400408,
		0x7100e11f, 0x54000121
	};

	if (slot)
		return 0;
	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	if (!header || !admitted(header)) {
		*error = "unsupported Dock image";
		return -1;
	}
	slide = _dyld_get_image_vmaddr_slide(0);
	restoreslot = (void **)(0x10037c548ULL + slide);
	if ((uintptr_t)ptrauth_strip(*restoreslot, ptrauth_key_asia) !=
	    0x1001191dcULL + slide ||
	    memcmp((const void *)(0x1001191dcULL + slide), restorestart,
	    sizeof(restorestart)) || sizeof(RestoreRequest) != 56) {
		*error = "Dock restore request differs from admitted build";
		return -1;
	}
	orderwindow = dlsym(RTLD_DEFAULT, "CGSOrderWindow");
	releasewindow = dlsym(RTLD_DEFAULT, "CGSReleaseWindow");
	if (!orderwindow || !releasewindow) {
		*error = "Dock window ordering is unavailable";
		return -1;
	}
	connection = (uint32_t *)(0x1003ebee0ULL + slide);
	if ((uintptr_t)header != BASE + slide ||
	    memcmp((const void *)(START + slide), start, sizeof(start)) ||
	    memcmp((const void *)(0x100018364ULL + slide), threadstart,
	    sizeof(threadstart)) ||
	    memcmp((const void *)(0x10005a33cULL + slide), updatestart,
	    sizeof(updatestart)) ||
	    memcmp((const void *)(STOP + slide), stop, sizeof(stop))) {
		*error = "Dock StartAnimation differs from the admitted build";
		return -1;
	}
	tileinit = class_getInstanceMethod(objc_getClass("DOCKWindowTile"),
	    sel_registerName("initWithWindow:psn:tid:parentTile:"));
	if (!tileinit || strcmp(method_getTypeEncoding(tileinit),
	    "@40@0:8I16{CPSProcessSerNum=II}20I28@32")) {
		tileinit = NULL;
		*error = "DOCKWindowTile differs from the admitted build";
		return -1;
	}
	if (!(original = (Signal)dlsym(RTLD_DEFAULT, "pthread_cond_signal")) ||
	    !(slot = findslot(header, (void *)original))) {
		*error = "Dock does not import pthread_cond_signal";
		return -1;
	}
	originallock = (Lock)dlsym(RTLD_DEFAULT, "pthread_mutex_lock");
	if (!originallock || !(lockslot = findslot(header,
	    (void *)originallock))) {
		slot = NULL;
		*error = "Dock does not import pthread_mutex_lock";
		return -1;
	}
	animationmutex = (pthread_mutex_t *)(0x1003d35c0ULL + slide);
	startanimation = ptrauth_sign_unauthenticated((void *)(START + slide),
	    ptrauth_key_function_pointer, 0);
	mainthread = pthread_self();
	animationknown = 0;
	__atomic_store_n(&blocking, 1, __ATOMIC_RELEASE);
	cond = (pthread_cond_t *)(COND + slide);
	running = (volatile uint8_t *)(RUNNING + slide);
	saved = *slot;
	locksaved = *lockslot;
	held = refused = 0;
	value = ptrauth_sign_unauthenticated(ptrauth_strip((void *)gate,
	    ptrauth_key_asia), ptrauth_key_asia, slot);
	if (import_page_write(slot, value) != KERN_SUCCESS) {
		slot = NULL;
		*error = "cannot write the Dock import page";
		return -1;
	}
	value = ptrauth_sign_unauthenticated(ptrauth_strip((void *)lockgate,
	    ptrauth_key_asia), ptrauth_key_asia, lockslot);
	if (import_page_write(lockslot, value) != KERN_SUCCESS) {
		import_page_write(slot, saved);
		slot = NULL;
		startanimation();
		*error = "cannot write the Dock mutex import page";
		return -1;
	}
	tileoriginal = method_setImplementation(tileinit, (IMP)refusetile);
	if (mak4_minimize_start(slide, error)) {
		dock_frames_restore();
		return -1;
	}
	/* An idle thread must acknowledge retirement too. */
	startanimation();
	original(cond);
	pthread_mutex_lock(animationmutex);
	clock_gettime(CLOCK_REALTIME, &deadline);
	deadline.tv_sec += 2;
	while (!quiescent) {
		result = pthread_cond_timedwait(&settled, animationmutex,
		    &deadline);
		if (result) {
			pthread_mutex_unlock(animationmutex);
			dock_frames_restore();
			*error = "Dock animation thread did not reach "
			    "its gate";
			return -1;
		}
	}
	if (dock_lifecycle_retire(slide, error)) {
		pthread_mutex_unlock(animationmutex);
		dock_frames_restore();
		return -1;
	}
	restoresaved = *restoreslot;
	restorenative = ptrauth_sign_unauthenticated(
	    ptrauth_strip(restoresaved, ptrauth_key_asia),
	    ptrauth_key_function_pointer, 0);
	if (import_page_write(restoreslot, (void *)restorewindow) !=
	    KERN_SUCCESS) {
		restoresaved = NULL;
		pthread_mutex_unlock(animationmutex);
		dock_frames_restore();
		*error = "cannot write the Dock restore request slot";
		return -1;
	}
	pthread_mutex_unlock(animationmutex);
	return 0;
}

void
dock_frames_restore(void)
{
	if (!slot)
		return;
	pthread_mutex_lock(animationmutex);
	if (mak4_minimize_stop()) {
		pthread_mutex_unlock(animationmutex);
		fprintf(stderr, "mak4: cannot restore minimize animation hooks\n");
		return;
	}
	if (restoresaved) {
		import_page_write(restoreslot, restoresaved);
		restoresaved = NULL;
	}
	dock_lifecycle_restore();
	method_setImplementation(tileinit, tileoriginal);
	__atomic_store_n(&blocking, 0, __ATOMIC_RELEASE);
	pthread_cond_broadcast(&parked);
	import_page_write(lockslot, locksaved);
	import_page_write(slot, saved);
	slot = NULL;
	pthread_mutex_unlock(animationmutex);
	/* The reconstructed strip needs a frame even without a held wake. */
	startanimation();
}

int
dock_frames_retired(void)
{
	return slot != NULL && dock_lifecycle_retired();
}

unsigned long
dock_frames_held(void)
{
	return held;
}

unsigned long
dock_frames_refused(void)
{
	return refused;
}

unsigned long
dock_frames_tiles(void)
{
	return dock_lifecycle_tiles();
}

unsigned long
dock_frames_regions(void)
{
	return dock_lifecycle_regions();
}

unsigned long
dock_frames_rectangles(void)
{
	return dock_lifecycle_rectangles();
}
