/*
 * Logs Dock window-ordering and transaction import calls that change whether
 * the Dock strip window (DockBar.window) is ordered in, and every ordering
 * call naming the strip: the call, its integer arguments and the
 * Dock-relative return address. Inject while Dock production is restored:
 * the slots are found then. The slots retirement also hooks are wrapped only
 * once it has taken and returned them, so retirement still finds its imports;
 * the others are wrapped at once.
 */
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/dock/import-page.h"

typedef uint64_t (*Call)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                         uint64_t, uint64_t, uint64_t);

/* The first four name the window in their second argument. */
static const char *names[] = {
	"CGSOrderWindow",
	"CGSOrderWindowWithGroup",
	"SLSTransactionOrderWindow",
	"SLSTransactionOrderWindowGroup",
	"SLSTransactionCommit",
	"SLSTransactionCommitUsingMethod",
	"CGSSpaceAddWindowsAndRemoveFromSpaces",
	"SLSTransactionAddWindowToSpace",
	"SLSTransactionAddWindowToSpaceAndRemoveFromSpaces",
	"SLSTransactionMoveWindowsToManagedSpace",
	"CGSAddWindowToWindowOrderingGroup",
	"CGSMoveManagedSpaceToDisplayIndex",
	"SLSTransactionSetManagedDisplayCurrentSpace"
};
#define NHOOKS (sizeof(names) / sizeof(*names))
#define NORDERS 4

static Call originals[NHOOKS];
static void **slots[NHOOKS];
/* CGSOrderWindow and SLSTransactionOrderWindowGroup are retirement's too. */
static int armed[NHOOKS] = { 0, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
static intptr_t slide;
static uint32_t (*connection)(void);
static int (*orderedin)(uint32_t, uint32_t, unsigned char *);
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *out;
static dispatch_source_t timer;

static uint32_t
strip(void)
{
	id bar = *(id *)(0x100329ba8ULL + slide);
	id window = bar ? ((id (*)(id, SEL))objc_msgSend)(
				  bar, sel_registerName("window")) :
	                  nil;

	if (!window)
		return 0;
	return ((uint32_t (*)(id, SEL))objc_msgSend)(window,
	                                             sel_registerName("wid"));
}

static int
shown(void)
{
	unsigned char in = 0;
	uint32_t sw = strip();

	if (!sw)
		return 0;
	orderedin(connection(), sw, &in);
	return in;
}

static uint64_t
forward(unsigned int n, void *caller, uint64_t a, uint64_t b, uint64_t c,
        uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h)
{
	uint64_t result;
	uint32_t sw;
	int before, after, named;

	sw = strip();
	named = n < NORDERS && sw && (uint32_t)b == sw;
	before = shown();
	result = originals[n](a, b, c, d, e, f, g, h);
	after = shown();
	if (before == after && !named)
		return result;
	pthread_mutex_lock(&lock);
	fprintf(out, "%s %s(%#llx, %#llx, %#llx, %#llx) from %#lx in=%d\n",
	        before != after ? "FLIP" : "call", names[n],
	        (unsigned long long)a, (unsigned long long)b,
	        (unsigned long long)c, (unsigned long long)d,
	        (unsigned long)ptrauth_strip(caller, ptrauth_key_asia) - slide,
	        after);
	fflush(out);
	pthread_mutex_unlock(&lock);
	return result;
}

#define HOOK(n)                                                              \
        static uint64_t hook##n(uint64_t a, uint64_t b, uint64_t c,          \
                                uint64_t d, uint64_t e, uint64_t f,          \
                                uint64_t g, uint64_t h)                      \
        {                                                                    \
                return forward((n), __builtin_return_address(0), a, b, c, d, \
                               e, f, g, h);                                  \
        }
HOOK(0)
HOOK(1)
HOOK(2)
HOOK(3)
HOOK(4)
HOOK(5)
HOOK(6)
HOOK(7)
HOOK(8)
HOOK(9)
HOOK(10)
HOOK(11)
HOOK(12)

static Call hooks[NHOOKS] = { hook0,  hook1,  hook2, hook3, hook4,
                              hook5,  hook6,  hook7, hook8, hook9,
                              hook10, hook11, hook12 };

static void **
findslot(void *target)
{
	const struct mach_header_64 *header;
	unsigned long size = 0, i;
	void **section;

	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	section = (void **)getsectiondata(header, "__DATA_CONST", "__auth_got",
	                                  &size);
	if (!section)
		return NULL;
	target = ptrauth_strip(target, ptrauth_key_asia);
	for (i = 0; i < size / sizeof(*section); i++)
		if (ptrauth_strip(section[i], ptrauth_key_asia) == target)
			return &section[i];
	return NULL;
}

/* Wraps each armed slot that holds its native import again. */
static void
wrap(void *unused)
{
	unsigned int i;
	void *value;

	(void)unused;
	for (i = 0; i < NHOOKS; i++) {
		if (!slots[i])
			continue;
		if (ptrauth_strip(*slots[i], ptrauth_key_asia) !=
		    ptrauth_strip((void *)originals[i], ptrauth_key_asia)) {
			if (ptrauth_strip(*slots[i], ptrauth_key_asia) !=
			    ptrauth_strip((void *)hooks[i], ptrauth_key_asia))
				armed[i] = 1;
			continue;
		}
		if (!armed[i])
			continue;
		value = ptrauth_sign_unauthenticated(
			ptrauth_strip((void *)hooks[i], ptrauth_key_asia),
			ptrauth_key_asia, slots[i]);
		if (import_page_write(slots[i], value) == KERN_SUCCESS) {
			pthread_mutex_lock(&lock);
			fprintf(out, "wrap %s in=%d\n", names[i], shown());
			fflush(out);
			pthread_mutex_unlock(&lock);
		}
	}
}

__attribute__((constructor)) static void
start(void)
{
	unsigned int i;

	slide = _dyld_get_image_vmaddr_slide(0);
	connection = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	orderedin = dlsym(RTLD_DEFAULT, "CGSWindowIsOrderedIn");
	if (!connection || !orderedin ||
	    !(out = fopen(MAK4_DOCK_PROBE_OUTPUT, "w")))
		return;
	fprintf(out, "start strip=%u in=%d\n", strip(), shown());
	for (i = 0; i < NHOOKS; i++) {
		originals[i] = (Call)dlsym(RTLD_DEFAULT, names[i]);
		if (!originals[i] ||
		    !(slots[i] = findslot((void *)originals[i])))
			fprintf(out, "skip %s\n", names[i]);
	}
	fflush(out);
	timer = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
		dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0));
	dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, NSEC_PER_MSEC,
	                          NSEC_PER_MSEC / 2);
	dispatch_source_set_event_handler_f(timer, wrap);
	dispatch_resume(timer);
}
