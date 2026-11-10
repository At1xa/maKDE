/*
 * KWin's blur (plugins/blur, 6.8.2) for every blurred backdrop, inside
 * QuartzCore's own renderer. Runs inside WindowServer (runtime.cpp). A
 * backdrop whose filters hold a gaussianBlur becomes KWin's blur-behind: dual
 * Kawase, the Saturation matrix and noise, with KWin's Effect-blur settings,
 * captured at device scale; Apple's other filters in that backdrop are dropped
 * only after replacement succeeds. Blurs of a layer's own content and chains
 * with colour filters before the Gaussian keep QuartzCore's filters.
 *
 * C, with Metal called through the Objective-C runtime and per-thread state
 * behind a pthread key: the image holds no Objective-C metadata or
 * thread-local variables, so dyld can unload a retired runtime.
 *
 * On 26B131 emit_filter and GaussianBlurFilter::render take Surface **
 * and an in/out scale pointer. Context::blur_surface still takes the
 * source directly, but delegates allocation and composition to BlurState.
 *
 * Each hooked function starts with four position-independent instructions,
 * which become "ldr x16,#8; br x16; .quad entry" in a private copy of its code
 * page; the entry saves the argument registers, calls the handler, restores
 * them and continues at the four saved instructions followed by a branch to
 * the fifth (or, for emit_filter, may return at once). Every entry runs inside
 * the image's call group (calls.h), so an unload waits for calls under way.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>

#include "../inject/calls.h"
#include "code-page.h"
#include "filter-chain.h"
#include "kawase.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *);
extern id MTLCommonCounterSetTimestamp;

/* Metal's types and constants (Metal.h). */
typedef unsigned long NSUInteger;
typedef struct {
	NSUInteger x, y, z;
} MTLOrigin;
typedef struct {
	NSUInteger width, height, depth;
} MTLSize;
typedef struct {
	MTLOrigin origin;
	MTLSize size;
} MTLRegion;
typedef struct {
	double x, y, width, height, near, far;
} MTLViewport;
typedef struct {
	NSUInteger location, length;
} NSRange;
typedef struct {
	uint64_t timestamp;
} MTLCounterResultTimestamp;
enum {
	MTLPixelFormatR8Unorm = 10,
	MTLPixelFormatRG11B10Float = 92,
	MTLPixelFormatRGB9E5Float = 93,
	MTLPixelFormatRGBA16Float = 115,
	MTLPixelFormatRGBA32Float = 125,
	MTLTextureUsageShaderRead = 1,
	MTLTextureUsageRenderTarget = 4,
	MTLStorageModeShared = 0,
	MTLStorageModePrivate = 2,
	MTLLoadActionDontCare = 0,
	MTLLoadActionLoad = 1,
	MTLStoreActionStore = 1,
	MTLPrimitiveTypeTriangle = 3,
	MTLCounterSamplingPointAtStageBoundary = 0,
	MTLGPUFamilyApple3 = 1003
};
#define MTLCounterDontSample (~(NSUInteger)0)
#define MTLCounterErrorValue (~(uint64_t)0)

struct Routine {
	uintptr_t address;
	uint32_t words[4];
};

static struct Routine render = {
    0, {0xd503237f, 0xd104c3ff, 0x6d0c2beb, 0x6d0d23e9}};
static struct Routine blursurface = {
    0, {0xd503237f, 0x6dbd23e9, 0xa9014ff4, 0xa9027bfd}};
static struct Routine emitfilter = {
    0, {0xd503237f, 0xd105c3ff, 0x6d1023e9, 0xa9116ffc}};
static struct Routine dod = {
    0, {0xd503237f, 0xd10203ff, 0x6d0323e9, 0xa9045ff8}};

static uintptr_t arrayflush, stopencoders, floatkey, createsurface;
static uintptr_t releasesurface, shapebounds, metalcontextvtable;
static uintptr_t gaussianvtable, backdropreturn, applyreturn, groupreturn;
static uintptr_t renderreturn, damagereturn, capturescale;
static uint32_t capturescaleword, devicescaleword;
static int resolved;

enum {
	CONTEXT_GSTATE = 0x2d8,
	CONTEXT_DESTINATION = 0x2e8,
	CONTEXT_COMMAND_BUFFER = 0xf58,
	METAL_CREATE_SURFACE = 0x2e0,
	METAL_BLUR_SURFACE = 0x3d0,
	GAUSSIAN_DOD = 0x30,
	GAUSSIAN_RENDER = 0x68,
	SURFACE_BOUNDS = 0x38,
	SURFACE_TEXTURE = 0xb0,
	SURFACE_FLAGS = 0x64,
	BLUR_FLAGS = 0x58,
	BLUR_SURFACE_FLAGS = 0x34,
	INPUT_RADIUS = 0x1aa
};
#define PARAMS_SIZE 0x60

typedef void (*Flush)(void *);
typedef double (*FloatKey)(void *, unsigned, double);
typedef void *(*CreateSurface)(void *, int, const int *, uint32_t, CFStringRef);
typedef void (*ReleaseSurface)(void *, void *);
typedef void (*ShapeBounds)(uint64_t, int *);

static int mode;
static unsigned renders, surfaces, marked, blurred, fallbacks, gpublurs;
static unsigned levelsets, grown, dropped;
static uint64_t gpunanos;
static uint64_t copiedtexels, fulltexels;
static unsigned partialcopies;
#ifdef MAK4_KAWASE_PROBE
static const int *probedirty;

void
mak4_kawase_probe_dirty(const int *rect)
{
	probedirty = rect;
}

unsigned
mak4_kawase_probe_partial(void)
{
	return __atomic_load_n(&partialcopies, __ATOMIC_RELAXED);
}
#endif
static int settingstrength = 15, settingsaturation = 150, settingnoise = 5;
static Flush flush, stop;
static FloatKey floatvalue;
static CreateSurface newsurface;
static ReleaseSurface releasesurfaceto;
static ShapeBounds boundsof;

/* While passive, emit_filter's callers with a blur in their chain (at most
 * eight). */
struct Caller {
	uint64_t site;
	unsigned calls, blurs, colourfirst;
	int surface[2], bounds[4], dest[4];
	double scale;
	float s0, s1;
};
static pthread_mutex_t callerslock = PTHREAD_MUTEX_INITIALIZER;
static struct Caller callers[8];
static size_t ncallers;

struct Last {
	int strength, width, height, logicalwidth, logicalheight;
	double ratio;
	unsigned long format, blurformat;
	int matrixed, noise;
};
static struct Last last;

/* The last marked blur_surface calls, oldest first, for kawase-trace. */
struct Call {
	const char *result;
	int texture[2], bounds[4], dest[4], desttexture[2];
	double ratio, device;
	float radius[2];
	uint32_t flags;
	int out[3], clip[4];
	const char *leading;
	float offset[2], s0, s1;
};
static pthread_mutex_t callslock = PTHREAD_MUTEX_INITIALIZER;
static struct Call calls[128];
static size_t ncalls;

/* The last distinct backdrop blurs (by surface size, at most eight). */
struct Recent {
	int width, height;
	double ratio, device;
	int kwin;
	unsigned count;
};
static pthread_mutex_t recentlock = PTHREAD_MUTEX_INITIALIZER;
static struct Recent recent[8];
static size_t nrecent;

/*
 * The Render::Filters of the backdrop Gaussians KWin's passes take, the last
 * 32: the render tree keeps a layer's filter across frames, so its next damage
 * is grown by KWin's reach.
 */
static uint64_t backdropfilters[32];
static unsigned backdropnext;

struct Mark {
	void *surface;
	double radius;
	uint64_t head;
	uint64_t layer;
};
struct Result {
	void *context, *surface;
};
struct Grow {
	double *rect;
	double from[4];
};
/* What one render thread carries from one hook to the next. */
struct Local {
	struct Local *next;
	/* Why the last blur() on this thread left a backdrop to QuartzCore. */
	const char *refused;
	/* The device rect blur()'s last pass drew over: x, y, width, height.
	 */
	int composed[4];
	/*
	 * Set by emit_filter for a blurred backdrop's gaussianBlur node,
	 * cleared on every other call: the GaussianBlurFilter::render that
	 * emit_filter then calls takes it.
	 */
	int backdropblur;
	uint64_t backdrophead;
	uint64_t backdroplayer;
	/* What emit_filter did with the chain's leading colour node. */
	const char *leading;
	/* Decided once per chain, at its head. */
	int colourled;
	struct Mak4FilterChain filterchain;
	struct Mark pending;
	unsigned char params[PARAMS_SIZE];
	/* The pool surface the original composes, released once blur_surface
	 * returns. */
	struct Result result;
	struct Grow growing;
};

static unsigned
bump(unsigned *counter)
{
	return __atomic_add_fetch(counter, 1, __ATOMIC_RELAXED);
}

static unsigned
load(const unsigned *counter)
{
	return __atomic_load_n(counter, __ATOMIC_RELAXED);
}

static int
setting(const int *value)
{
	return __atomic_load_n(value, __ATOMIC_RELAXED);
}

/* No destructor: a thread's record outlives the image, which never reads it
 * again. */
static pthread_key_t localkey;
static dispatch_once_t localonce;
static struct Local *locals;
static pthread_mutex_t locallock = PTHREAD_MUTEX_INITIALIZER;

static void
makekey(void *context)
{
	(void)context;
	if (pthread_key_create(&localkey, NULL))
		abort();
}

static struct Local *
local(void)
{
	struct Local *l;

	dispatch_once_f(&localonce, NULL, makekey);
	if ((l = pthread_getspecific(localkey)))
		return l;
	if (!(l = calloc(1, sizeof(*l))))
		abort();
	l->leading = "none";
	if (pthread_setspecific(localkey, l))
		abort();
	pthread_mutex_lock(&locallock);
	l->next = locals;
	locals = l;
	pthread_mutex_unlock(&locallock);
	return l;
}

/* Selectors, registered once. */
static struct {
	SEL alloc, init, retain, release, width, height, pixelformat, device;
	SEL commandqueue, count, objectatindex, name, isequal;
	SEL newlibrary, newfunction, vertexfunction, fragmentfunction;
	SEL colorattachments, subscript, setpixelformat, newpipeline;
	SEL supportscounters, countersets, setcounterset, setsamplecount;
	SEL setstoragemode, newsamplebuffer, sampletimestamps;
	SEL texturedescriptor, setusage, newtexture, replaceregion;
	SEL addcompleted, passdescriptor, sampleattachments, setsamplebuffer;
	SEL startvertex, endvertex, startfragment, endfragment;
	SEL settexture, setloadaction, setstoreaction, encoder;
	SEL setpipeline, setviewport, setvertexbytes, setfragmentbytes;
	SEL setfragmenttexture, draw, endencoding, supportsfamily;
	SEL resolve, bytes, length;
} sel;
static dispatch_once_t selonce;

static void
registerselectors(void *context)
{
	(void)context;
	sel.alloc = sel_registerName("alloc");
	sel.init = sel_registerName("init");
	sel.retain = sel_registerName("retain");
	sel.release = sel_registerName("release");
	sel.width = sel_registerName("width");
	sel.height = sel_registerName("height");
	sel.pixelformat = sel_registerName("pixelFormat");
	sel.device = sel_registerName("device");
	sel.commandqueue = sel_registerName("commandQueue");
	sel.count = sel_registerName("count");
	sel.objectatindex = sel_registerName("objectAtIndex:");
	sel.name = sel_registerName("name");
	sel.isequal = sel_registerName("isEqualToString:");
	sel.newlibrary =
	    sel_registerName("newLibraryWithSource:options:error:");
	sel.newfunction = sel_registerName("newFunctionWithName:");
	sel.vertexfunction = sel_registerName("setVertexFunction:");
	sel.fragmentfunction = sel_registerName("setFragmentFunction:");
	sel.colorattachments = sel_registerName("colorAttachments");
	sel.subscript = sel_registerName("objectAtIndexedSubscript:");
	sel.setpixelformat = sel_registerName("setPixelFormat:");
	sel.newpipeline =
	    sel_registerName("newRenderPipelineStateWithDescriptor:error:");
	sel.supportscounters = sel_registerName("supportsCounterSampling:");
	sel.countersets = sel_registerName("counterSets");
	sel.setcounterset = sel_registerName("setCounterSet:");
	sel.setsamplecount = sel_registerName("setSampleCount:");
	sel.setstoragemode = sel_registerName("setStorageMode:");
	sel.newsamplebuffer =
	    sel_registerName("newCounterSampleBufferWithDescriptor:error:");
	sel.sampletimestamps =
	    sel_registerName("sampleTimestamps:gpuTimestamp:");
	sel.texturedescriptor = sel_registerName(
	    "texture2DDescriptorWithPixelFormat:width:height:mipmapped:");
	sel.setusage = sel_registerName("setUsage:");
	sel.newtexture = sel_registerName("newTextureWithDescriptor:");
	sel.replaceregion = sel_registerName(
	    "replaceRegion:mipmapLevel:withBytes:bytesPerRow:");
	sel.addcompleted = sel_registerName("addCompletedHandler:");
	sel.passdescriptor = sel_registerName("renderPassDescriptor");
	sel.sampleattachments = sel_registerName("sampleBufferAttachments");
	sel.setsamplebuffer = sel_registerName("setSampleBuffer:");
	sel.startvertex = sel_registerName("setStartOfVertexSampleIndex:");
	sel.endvertex = sel_registerName("setEndOfVertexSampleIndex:");
	sel.startfragment = sel_registerName("setStartOfFragmentSampleIndex:");
	sel.endfragment = sel_registerName("setEndOfFragmentSampleIndex:");
	sel.settexture = sel_registerName("setTexture:");
	sel.setloadaction = sel_registerName("setLoadAction:");
	sel.setstoreaction = sel_registerName("setStoreAction:");
	sel.encoder = sel_registerName("renderCommandEncoderWithDescriptor:");
	sel.setpipeline = sel_registerName("setRenderPipelineState:");
	sel.setviewport = sel_registerName("setViewport:");
	sel.setvertexbytes =
	    sel_registerName("setVertexBytes:length:atIndex:");
	sel.setfragmentbytes =
	    sel_registerName("setFragmentBytes:length:atIndex:");
	sel.setfragmenttexture =
	    sel_registerName("setFragmentTexture:atIndex:");
	sel.draw = sel_registerName("drawPrimitives:vertexStart:vertexCount:");
	sel.endencoding = sel_registerName("endEncoding");
	sel.supportsfamily = sel_registerName("supportsFamily:");
	sel.resolve = sel_registerName("resolveCounterRange:");
	sel.bytes = sel_registerName("bytes");
	sel.length = sel_registerName("length");
}

/* Messages by shape; each casts objc_msgSend to the method's exact type. */
static id
get(id object, SEL selector)
{
	return ((id (*)(id, SEL))objc_msgSend)(object, selector);
}

static NSUInteger
number(id object, SEL selector)
{
	return ((NSUInteger (*)(id, SEL))objc_msgSend)(object, selector);
}

static id
with(id object, SEL selector, id value)
{
	return ((id (*)(id, SEL, id))objc_msgSend)(object, selector, value);
}

static void
put(id object, SEL selector, id value)
{
	((void (*)(id, SEL, id))objc_msgSend)(object, selector, value);
}

static void
putnumber(id object, SEL selector, NSUInteger value)
{
	((void (*)(id, SEL, NSUInteger))objc_msgSend)(object, selector, value);
}

static id
item(id object, SEL selector, NSUInteger index)
{
	return ((id (*)(id, SEL, NSUInteger))objc_msgSend)(object, selector,
	                                                   index);
}

static void
release(id object)
{
	if (object)
		((void (*)(id, SEL))objc_msgSend)(object, sel.release);
}

static id
fresh(const char *class)
{
	return get(get((id)objc_getClass(class), sel.alloc), sel.init);
}

/* An NSString, +1. */
static id
string(const char *text)
{
	return (id)CFStringCreateWithCString(NULL, text,
	                                     kCFStringEncodingUTF8);
}

struct QuartzSymbol {
	const char *name;
	uintptr_t start, end;
};

enum {
	Q_RENDER, Q_BLUR, Q_EMIT, Q_DOD, Q_FLUSH, Q_STOP, Q_FLOAT, Q_CREATE,
	Q_RELEASE, Q_BOUNDS, Q_METAL, Q_GAUSSIAN, Q_VISIT, Q_APPLY, Q_GROUP,
	Q_DAMAGE, Q_APPLY_DOD, Q_CAPTURE
};

static uint32_t *
at(uintptr_t address)
{
	return (uint32_t *)address;
}

static uintptr_t
callreturn(const struct QuartzSymbol *s, uintptr_t target)
{
	uintptr_t p, result = 0;
	uint32_t word;
	int32_t displacement;

	for (p = s->start; p < s->end; p += 4) {
		word = *at(p);
		if ((word & 0xfc000000) != 0x94000000)
			continue;
		displacement = (int32_t)(word << 6) >> 4;
		if (p + displacement != target)
			continue;
		if (result)
			return 0;
		result = p + 4;
	}
	return result;
}

static uintptr_t
rendercall(const struct QuartzSymbol *s)
{
	uintptr_t p, result = 0;

	/* The authenticated call through Filter's vtable slot +0x68. */
	for (p = s->start + 4; p < s->end; p += 4) {
		if (at(p)[-1] != 0xf2e67f10 || *at(p) != 0xd73f0910)
			continue;
		if (result)
			return 0;
		result = p + 4;
	}
	return result;
}

static uintptr_t
scaleload(const struct QuartzSymbol *s)
{
	const uint32_t *p;
	uintptr_t result = 0;
	uint32_t dst, one;

	for (p = at(s->start); p + 2 < at(s->end); p++) {
		if ((p[0] & 0xffc00000) != 0xbd400000 ||
		    (p[1] & 0xffffffe0) != 0x1e2e1000)
			continue;
		dst = p[0] & 31;
		one = p[1] & 31;
		if (p[2] != (0x1e207800 | (one << 16) | (dst << 5) | dst))
			continue;
		if (result)
			return 0;
		result = (uintptr_t)p;
	}
	return result;
}

static int
filecontains(const struct segment_command_64 *s, uint32_t offset, uint64_t size)
{
	return offset >= s->fileoff && size <= s->filesize &&
	       offset - s->fileoff <= s->filesize - size;
}

static int
vtableentry(const struct QuartzSymbol *table, size_t slot, uintptr_t target)
{
	const void *const *entry;
	size_t offset = 0x10 + slot;

	if (table->end - table->start < offset + sizeof(*entry) ||
	    table->start % sizeof(*entry))
		return 0;
	entry = (const void *const *)(table->start + offset);
	return (uintptr_t)ptrauth_strip(*entry, ptrauth_key_function_pointer)
	       == target;
}

static void
resolvequartz(void *unused)
{
	struct QuartzSymbol q[] = {
	    [Q_RENDER] = {.name = "__ZNK2CA3OGL18GaussianBlurFilter6renderEPKNS_6Render6FilterEPKNS0_5LayerERNS0_7ContextEfPPNS0_7SurfaceEPfS8_bPKNS_11ColorMatrixEPKNS_5ShapeESK_SE_SD_"},
	    [Q_BLUR] = {.name = "__ZN2CA3OGL7Context12blur_surfaceEfPNS0_7SurfaceEfRKNS1_10BlurParamsEPfPK10__CFString"},
	    [Q_EMIT] = {.name = "__ZN2CA3OGL11emit_filterERNS0_8RendererERKNS0_6FilterERKNS0_5LayerEfPPNS0_7SurfaceEPfPS7_bPKNS_5ShapeESG_SC_SB_"},
	    [Q_DOD] = {.name = "__ZNK2CA3OGL10BlurFilter3DODEPKNS_6Render6FilterEPKNS2_5LayerERNS_4RectE"},
	    [Q_FLUSH] = {.name = "__ZN2CA3OGL7Context11array_flushEv"},
	    [Q_STOP] = {.name = "__ZN2CA3OGL12MetalContext13stop_encodersEv"},
	    [Q_FLOAT] = {.name = "__ZNK2CA6Render13KeyValueArray13get_float_keyEjd"},
	    [Q_CREATE] = {.name = "__ZN2CA3OGL7Context14create_surfaceEiRKNS_6BoundsEjPK10__CFString"},
	    [Q_RELEASE] = {.name = "__ZN2CA3OGL7Context15release_surfaceEPNS0_7SurfaceE"},
	    [Q_BOUNDS] = {.name = "__ZNK2CA5Shape10get_boundsERNS_6BoundsE"},
	    [Q_METAL] = {.name = "__ZTVN2CA3OGL12MetalContextE"},
	    [Q_GAUSSIAN] = {.name = "__ZTVN2CA3OGL18GaussianBlurFilterE"},
	    [Q_VISIT] = {.name = "__ZZN2CA3OGL15render_subclassERNS0_8RendererEPKNS0_5LayerEENK7visitor14visit_subclassEPKNS_6Render13BackdropLayerE"},
	    [Q_APPLY] = {.name = "__ZN2CA3OGL10FilterNode5applyEfPPNS0_7SurfaceEPf"},
	    [Q_GROUP] = {.name = "__ZN2CA3OGL12_GLOBAL__N_115filter_backdropERNS0_8RendererEPKNS0_5LayerEPKNS_6Render13BackdropLayerEPNS7_13BackdropGroupEPNS0_14BackdropBufferEPKNS_5ShapeESH_SH_RKNS_6BoundsEb"},
	    [Q_DAMAGE] = {.name = "__ZN2CA6Render7Updater8FilterOp12apply_filterERNS_4RectEb"},
	    [Q_APPLY_DOD] = {.name = "__ZNK2CA6Render6Filter9apply_dodEPKNS0_5LayerERNS_4RectE"},
	    [Q_CAPTURE] = {.name = "__ZN2CA3OGL16capture_backdropERNS0_8RendererEPKNS0_5LayerE"}
	};
	struct Routine *hooks[] = {&render, &blursurface, &emitfilter, &dod};
	const struct mach_header_64 *h;
	const struct load_command *lc;
	const struct segment_command_64 *seg, *link = NULL;
	const struct symtab_command *sym = NULL;
	const struct section_64 *sec, *text = NULL, *auth = NULL;
	const struct nlist_64 *n;
	const char *name, *strings, *end;
	uintptr_t base, slide, p;
	uint32_t i, j, off;
	size_t k;
	Dl_info info;
	void *anchor;

	(void)unused;
	anchor = dlsym(RTLD_DEFAULT, "CACurrentMediaTime");
	anchor = ptrauth_strip(anchor, ptrauth_key_function_pointer);
	if (!anchor || !dladdr(anchor, &info) || !info.dli_fname ||
	    !strstr(info.dli_fname, "/QuartzCore.framework/") ||
	    strcmp(strrchr(info.dli_fname, '/'), "/QuartzCore"))
		return;
	h = info.dli_fbase;
	if (!h || h->magic != MH_MAGIC_64 || h->cputype != CPU_TYPE_ARM64)
		return;
	lc = (const void *)(h + 1);
	end = (const char *)lc + h->sizeofcmds;
	slide = 0;
	for (i = 0; i < h->ncmds; i++) {
		if (end - (const char *)lc < (ptrdiff_t)sizeof(*lc) ||
		    lc->cmdsize < sizeof(*lc) ||
		    lc->cmdsize > end - (const char *)lc)
			return;
		if (lc->cmd == LC_SYMTAB && lc->cmdsize >= sizeof(*sym))
			sym = (const void *)lc;
		if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(*seg)) {
			seg = (const void *)lc;
			sec = (const void *)(seg + 1);
			if (seg->nsects > (lc->cmdsize - sizeof(*seg)) / sizeof(*sec))
				return;
			if (!strcmp(seg->segname, "__LINKEDIT"))
				link = seg;
			if (!strcmp(seg->segname, "__TEXT"))
				slide = (uintptr_t)h - seg->vmaddr;
			for (j = 0; j < seg->nsects; j++) {
				if (!strcmp(seg->segname, "__TEXT") &&
				    !strcmp(sec[j].sectname, "__text"))
					text = &sec[j];
				if (!strcmp(seg->segname, "__AUTH_CONST") &&
				    !strcmp(sec[j].sectname, "__const"))
					auth = &sec[j];
			}
		}
		lc = (const void *)((const char *)lc + lc->cmdsize);
	}
	if (!text || !auth || !link || !sym ||
	    !filecontains(link, sym->symoff, (uint64_t)sym->nsyms * sizeof(*n)) ||
	    !filecontains(link, sym->stroff, sym->strsize))
		return;
	base = slide + link->vmaddr - link->fileoff;
	n = (const void *)(base + sym->symoff);
	strings = (const void *)(base + sym->stroff);
	for (i = 0; i < sym->nsyms; i++) {
		if ((n[i].n_type & (N_STAB | N_TYPE)) != N_SECT)
			continue;
		off = n[i].n_un.n_strx;
		if (off >= sym->strsize)
			continue;
		name = strings + off;
		for (k = 0; k < LEN(q); k++) {
			if (strlen(q[k].name) >= sym->strsize - off ||
			    strcmp(name, q[k].name))
				continue;
			sec = k == Q_METAL || k == Q_GAUSSIAN ? auth : text;
			p = n[i].n_value;
			if (q[k].start || p < sec->addr ||
			    p - sec->addr >= sec->size || (p & 3))
				return;
			q[k].start = p + slide;
			q[k].end = sec->addr + sec->size + slide;
		}
	}
	for (k = 0; k < LEN(q); k++)
		if (!q[k].start)
			return;
	/* N_SECT symbols delimit the local QuartzCore routines in this cache. */
	for (i = 0; i < sym->nsyms; i++) {
		if ((n[i].n_type & (N_STAB | N_TYPE)) != N_SECT)
			continue;
		p = n[i].n_value + slide;
		for (k = 0; k < LEN(q); k++)
			if (p > q[k].start && p < q[k].end)
				q[k].end = p;
	}
	for (k = 0; k < LEN(hooks); k++)
		if (q[k].end - q[k].start < sizeof(hooks[k]->words) ||
		    memcmp(at(q[k].start), hooks[k]->words, sizeof(hooks[k]->words)))
			return;
	if (!vtableentry(&q[Q_METAL], METAL_CREATE_SURFACE, q[Q_CREATE].start) ||
	    !vtableentry(&q[Q_METAL], METAL_BLUR_SURFACE, q[Q_BLUR].start) ||
	    !vtableentry(&q[Q_GAUSSIAN], GAUSSIAN_DOD, q[Q_DOD].start) ||
	    !vtableentry(&q[Q_GAUSSIAN], GAUSSIAN_RENDER, q[Q_RENDER].start))
		return;
	backdropreturn = callreturn(&q[Q_VISIT], q[Q_EMIT].start);
	applyreturn = callreturn(&q[Q_APPLY], q[Q_EMIT].start);
	groupreturn = callreturn(&q[Q_GROUP], q[Q_EMIT].start);
	damagereturn = callreturn(&q[Q_DAMAGE], q[Q_APPLY_DOD].start);
	renderreturn = rendercall(&q[Q_EMIT]);
	capturescale = scaleload(&q[Q_CAPTURE]);
	if (!backdropreturn || !applyreturn || !groupreturn || !damagereturn ||
	    !renderreturn || !capturescale)
		return;
	for (k = 0; k < LEN(hooks); k++)
		hooks[k]->address = q[k].start;
	arrayflush = q[Q_FLUSH].start;
	stopencoders = q[Q_STOP].start;
	floatkey = q[Q_FLOAT].start;
	createsurface = q[Q_CREATE].start;
	releasesurface = q[Q_RELEASE].start;
	shapebounds = q[Q_BOUNDS].start;
	metalcontextvtable = q[Q_METAL].start + 0x10;
	gaussianvtable = q[Q_GAUSSIAN].start + 0x10;
	capturescaleword = *at(capturescale);
	devicescaleword = 0x1e2e1000 | (capturescaleword & 31);
	resolved = 1;
}

static int
quartzready(void)
{
	static dispatch_once_t once;

	dispatch_once_f(&once, NULL, resolvequartz);
	return resolved;
}

static void *
quartzfunction(uintptr_t address)
{
	return ptrauth_sign_unauthenticated((void *)address,
	                                    ptrauth_key_function_pointer, 0);
}

/* initBlurStrengthValues: 15 strengths spread over four downsample levels. */
static int
strength(int value, double *offset)
{
	static const double offsets[4][2] = {{1, 2}, {2, 3}, {2, 5}, {3, 8}};
	double total = 0, a, b;
	int remaining = 15, index = 0, i, j, n;

	for (i = 0; i < 4; i++)
		total += offsets[i][1] - offsets[i][0];
	for (i = 0; i < 4; i++) {
		a = offsets[i][0];
		b = offsets[i][1];
		n = (int)ceil((b - a) / total * 15);
		remaining -= n;
		if (remaining < 0)
			n += remaining;
		for (j = 1; j <= n; j++)
			if (++index == value) {
				if (offset)
					*offset = a + (b - a) / n * j;
				return i + 1;
			}
	}
	if (offset)
		*offset = 0;
	return 0;
}

/*
 * KWin blurs its render target in the output's blending encoding, whatever
 * the colour description; WindowServer's is the display's, so
 * the passes run on the capture's values as they are. "copy" is the
 * GL_LINEAR blit, clamped to the source region. The last pass is
 * onscreen.frag: the upsample times the blur's colour matrix (the colorMatrix
 * filter QuartzCore fused into the blur); the noise pass then adds its texture
 * (GL_ONE, GL_ONE). On a normalized target both are stored in its range, so
 * the sum is taken from the clamped blur. downsample.frag and upsample.frag
 * are KWin's.
 */
static const char shaders[] =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "struct V { float4 position [[position]]; float2 uv; };\n"
    "struct R { float2 origin; float2 size; };\n"
    "vertex V fill(uint id [[vertex_id]], constant R &r [[buffer(0)]]) {\n"
    "    float2 p = float2((id << 1) & 2, id & 2);\n"
    "    return { float4(p * 2 - 1, 0, 1), r.origin + float2(p.x, 1 - p.y) * "
    "r.size };\n"
    "}\n"
    "struct U { float2 halfpixel; float offset; float2 lo; float2 hi; };\n"
    "struct C { float4x4 matrix; float4 bias; float2 lo; float2 hi; int2 "
    "origin; uint matrixed; uint noise; uint normalized; };\n"
    "// A level fills the corner of its texture; a tap clamped to the "
    "corner's texel centres reads\n"
    "// what GL_CLAMP_TO_EDGE reads on a texture of the level's size.\n"
    "float4 at(texture2d<float> t, float2 uv, constant U &u) {\n"
    "    constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
    "    return t.sample(s, clamp(uv, u.lo, u.hi));\n"
    "}\n"
    "fragment float4 down(V in [[stage_in]], texture2d<float> t "
    "[[texture(0)]], constant U &u [[buffer(0)]]) {\n"
    "    float2 h = u.halfpixel * u.offset;\n"
    "    float4 sum = at(t, in.uv, u) * 4;\n"
    "    sum += at(t, in.uv - h, u) + at(t, in.uv + h, u);\n"
    "    sum += at(t, in.uv + float2(h.x, -h.y), u) + at(t, in.uv - "
    "float2(h.x, -h.y), u);\n"
    "    return sum / 8;\n"
    "}\n"
    "float4 upsample(float2 uv, texture2d<float> t, constant U &u) {\n"
    "    float2 h = u.halfpixel * u.offset;\n"
    "    float4 sum = at(t, uv + float2(-h.x * 2, 0), u);\n"
    "    sum += at(t, uv + float2(-h.x, h.y), u) * 2;\n"
    "    sum += at(t, uv + float2(0, h.y * 2), u);\n"
    "    sum += at(t, uv + float2(h.x, h.y), u) * 2;\n"
    "    sum += at(t, uv + float2(h.x * 2, 0), u);\n"
    "    sum += at(t, uv + float2(h.x, -h.y), u) * 2;\n"
    "    sum += at(t, uv + float2(0, -h.y * 2), u);\n"
    "    sum += at(t, uv + float2(-h.x, -h.y), u) * 2;\n"
    "    return sum / 12;\n"
    "}\n"
    "fragment float4 up(V in [[stage_in]], texture2d<float> t [[texture(0)]], "
    "constant U &u [[buffer(0)]]) {\n"
    "    return upsample(in.uv, t, u);\n"
    "}\n"
    "fragment float4 last(V in [[stage_in]], texture2d<float> t "
    "[[texture(0)]], texture2d<float> noise [[texture(1)]], constant U &u "
    "[[buffer(0)]], constant C &c [[buffer(1)]]) {\n"
    "    float4 p = upsample(in.uv, t, u);\n"
    "    if (c.matrixed)\n"
    "        p = c.matrix * p + c.bias;\n"
    "    if (c.noise) {\n"
    "        if (c.normalized)\n"
    "            p = saturate(p);\n"
    "        int2 f = int2(floor(in.position.xy)) + c.origin;\n"
    "        p.rgb += noise.read(uint2(f & 255)).r;\n"
    "    }\n"
    "    return p;\n"
    "}\n"
    "fragment float4 copy(V in [[stage_in]], texture2d<float> t "
    "[[texture(0)]], constant C &c [[buffer(1)]]) {\n"
    "    constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
    "    return t.sample(s, clamp(in.uv, c.lo, c.hi));\n"
    "}\n";

/* struct C above, padded to its 16-byte alignment. */
struct Colour {
	float matrix[16], bias[4], lo[2], hi[2];
	int32_t origin[2];
	uint32_t matrixed, noise, normalized, pad[3];
};
typedef char colourlayout[sizeof(struct Colour) == 128 ? 1 : -1];

/* Compiled once per GPU and pixel format, on the first marked frame. */
struct Pipelines {
	id device;
	NSUInteger format;
	id down, up, last, copy;
	int failed;
};
static pthread_mutex_t pipelinelock = PTHREAD_MUTEX_INITIALIZER;
static struct Pipelines pipelines[8];
static size_t npipelines;

static id
pipeline(id device, id library, NSUInteger format, const char *fragment)
{
	id descriptor, vertex, shading, name, attachment, state;

	descriptor = fresh("MTLRenderPipelineDescriptor");
	name = string("fill");
	vertex = with(library, sel.newfunction, name);
	if (name)
		CFRelease((CFTypeRef)name);
	name = string(fragment);
	shading = with(library, sel.newfunction, name);
	if (name)
		CFRelease((CFTypeRef)name);
	put(descriptor, sel.vertexfunction, vertex);
	put(descriptor, sel.fragmentfunction, shading);
	release(vertex);
	release(shading);
	attachment =
	    item(get(descriptor, sel.colorattachments), sel.subscript, 0);
	putnumber(attachment, sel.setpixelformat, format);
	state = ((id (*)(id, SEL, id, id *))objc_msgSend)(
	    device, sel.newpipeline, descriptor, NULL);
	release(descriptor);
	return state;
}

static const struct Pipelines *
pipelinesfor(id device, NSUInteger format)
{
	struct Pipelines *p = NULL;
	id source, library;
	size_t i;

	pthread_mutex_lock(&pipelinelock);
	for (i = 0; i < npipelines; i++)
		if (pipelines[i].device == device &&
		    pipelines[i].format == format)
			p = &pipelines[i];
	if (p || npipelines == LEN(pipelines)) {
		pthread_mutex_unlock(&pipelinelock);
		return p && !p->failed ? p : NULL;
	}
	p = &pipelines[npipelines++];
	memset(p, 0, sizeof(*p));
	p->device = device;
	p->format = format;
	p->failed = 1;
	source = string(shaders);
	library = ((id (*)(id, SEL, id, id, id *))objc_msgSend)(
	    device, sel.newlibrary, source, nil, NULL);
	if (source)
		CFRelease((CFTypeRef)source);
	if (library) {
		p->down = pipeline(device, library, format, "down");
		p->up = pipeline(device, library, format, "up");
		p->last = pipeline(device, library, format, "last");
		p->copy = pipeline(device, library, format, "copy");
		release(library);
		p->failed = !p->down || !p->up || !p->last || !p->copy;
	}
	pthread_mutex_unlock(&pipelinelock);
	return p->failed ? NULL : p;
}

/*
 * GPU time of each blur, from the first pass's start to the last pass's end:
 * stage-boundary timestamps in a ring of sample pairs per GPU, scaled to
 * nanoseconds by sampleTimestamps.
 */
#define TIMER_SLOTS 64
struct Timer {
	id device, samples;
	int tried;
	NSUInteger next;
	uint64_t cpu, gpu;
};
static struct Timer timers[4];
static size_t ntimers;

static struct Timer *
timerfor(id device)
{
	struct Timer *t = NULL;
	id sets, set, descriptor;
	NSUInteger i, n;
	size_t k;

	pthread_mutex_lock(&pipelinelock);
	for (k = 0; k < ntimers; k++)
		if (timers[k].device == device)
			t = &timers[k];
	if (!t && ntimers < LEN(timers)) {
		t = &timers[ntimers++];
		memset(t, 0, sizeof(*t));
		t->device = device;
	}
	if (!t || t->tried) {
		pthread_mutex_unlock(&pipelinelock);
		return t && t->samples ? t : NULL;
	}
	t->tried = 1;
	if (!((int (*)(id, SEL, NSUInteger))objc_msgSend)(
	        device, sel.supportscounters,
	        MTLCounterSamplingPointAtStageBoundary)) {
		pthread_mutex_unlock(&pipelinelock);
		return NULL;
	}
	sets = get(device, sel.countersets);
	for (i = 0, n = number(sets, sel.count); i < n; i++) {
		set = item(sets, sel.objectatindex, i);
		if (!((int (*)(id, SEL, id))objc_msgSend)(
		        get(set, sel.name), sel.isequal,
		        MTLCommonCounterSetTimestamp))
			continue;
		descriptor = fresh("MTLCounterSampleBufferDescriptor");
		put(descriptor, sel.setcounterset, set);
		putnumber(descriptor, sel.setsamplecount, TIMER_SLOTS * 2);
		putnumber(descriptor, sel.setstoragemode,
		          MTLStorageModeShared);
		release(t->samples);
		t->samples = ((id (*)(id, SEL, id, id *))objc_msgSend)(
		    device, sel.newsamplebuffer, descriptor, NULL);
		release(descriptor);
	}
	((void (*)(id, SEL, uint64_t *, uint64_t *))objc_msgSend)(
	    device, sel.sampletimestamps, &t->cpu, &t->gpu);
	pthread_mutex_unlock(&pipelinelock);
	return t->samples ? t : NULL;
}

/*
 * glibc's rand() after srand(seed): x[i] = x[i-3] + x[i-31] from the
 * Park-Miller seeding, the first 310 values discarded, each result x >> 1.
 */
struct Rand {
	uint32_t x[34];
	unsigned n;
};

static void
seed(struct Rand *r, unsigned value)
{
	uint32_t all[344];
	int32_t word = (int32_t)(value ? value : 1), hi, lo;
	int i;

	all[0] = (uint32_t)word;
	for (i = 1; i < 31; i++) {
		hi = word / 127773;
		lo = word % 127773;
		word = 16807 * lo - 2836 * hi;
		if (word < 0)
			word += 2147483647;
		all[i] = (uint32_t)word;
	}
	for (i = 31; i < 34; i++)
		all[i] = all[i - 31];
	for (i = 34; i < 344; i++)
		all[i] = all[i - 31] + all[i - 3];
	memcpy(r->x, all + 344 - 34, sizeof(r->x));
	r->n = 344;
}

/* x[n] from the ring of the last 34 values. */
static int
next(struct Rand *r)
{
	uint32_t v;

	v = r->x[(r->n - 31) % 34] + r->x[(r->n - 3) % 34];
	r->x[r->n % 34] = v;
	r->n++;
	return (int)(v >> 1);
}

/*
 * BlurEffect::ensureNoiseTexture: 256 x 256 of rand() % NoiseStrength after
 * srand(QTime::currentTime().msec()), one per GPU and strength. KWin's QPA
 * screen reports 96 dpi, so the texture is not scaled.
 */
struct Noise {
	id device, texture;
	int strength;
};
static struct Noise noises[16];
static size_t nnoises;

static id
noisefor(id device, int value)
{
	static uint8_t values[256 * 256];
	struct Noise *found = NULL;
	struct timeval now;
	struct Rand r;
	id descriptor;
	size_t i;

	pthread_mutex_lock(&pipelinelock);
	for (i = 0; i < nnoises; i++)
		if (noises[i].device == device && noises[i].strength == value)
			found = &noises[i];
	if (found || nnoises == LEN(noises)) {
		pthread_mutex_unlock(&pipelinelock);
		return found ? found->texture : nil;
	}
	found = &noises[nnoises++];
	found->device = device;
	found->strength = value;
	memset(values, 0, sizeof(values));
	if (value > 0) {
		gettimeofday(&now, NULL);
		seed(&r, (unsigned)(now.tv_usec / 1000));
		for (i = 0; i < sizeof(values); i++)
			values[i] = (uint8_t)(next(&r) % value);
	}
	descriptor = ((id (*)(id, SEL, NSUInteger, NSUInteger, NSUInteger,
	                      int))objc_msgSend)(
	    (id)objc_getClass("MTLTextureDescriptor"), sel.texturedescriptor,
	    MTLPixelFormatR8Unorm, 256, 256, 0);
	putnumber(descriptor, sel.setusage, MTLTextureUsageShaderRead);
	found->texture = with(device, sel.newtexture, descriptor);
	if (found->texture)
		((void (*)(id, SEL, MTLRegion, NSUInteger, const void *,
		           NSUInteger))objc_msgSend)(
		    found->texture, sel.replaceregion,
		    (MTLRegion){{0, 0, 0}, {256, 256, 1}}, 0, values, 256);
	pthread_mutex_unlock(&pipelinelock);
	return found->texture;
}

/*
 * blur.cpp's level i of a region n texels wide: qRound(n / 2^i), and at least
 * one texel, so a region thinner than 2^iterations, as Mission Control's
 * Spaces strip is when it starts and ends its animation, is blurred as at its
 * next size instead of left sharp.
 */
static int
levelsize(int n, int i)
{
	int v;

	if (!i)
		return n;
	v = (int)lround(n / (double)(1 << i));
	return v < 1 ? 1 : v;
}

/*
 * Textures for levels 0 to iterations of any region up to width x height,
 * which must be multiples of 64: level i is (width >> i) x (height >> i), and
 * a region's level fills its corner. Kept across frames, at most four per
 * command queue, so the panel and Mission Control's resizing materials reuse
 * them rather than allocating each frame; Metal orders a queue's use of them.
 * An evicted set lives until the buffer that evicts it completes, as
 * QuartzCore's earlier buffers on that queue may not retain it.
 */
#define MAX_LEVELS 8
/* A retained texture and its Render::Layer, coordinate system and sample grid.
 */
struct Capture {
	uint64_t source, layer;
	int bounds[4], clip[4], logical[2];
	double ratio;
};
struct Levels {
	void *queue;
	NSUInteger format;
	int width, height, iterations;
	id textures[MAX_LEVELS + 1];
	struct Capture capture;
};
static pthread_mutex_t levelslock = PTHREAD_MUTEX_INITIALIZER;
static struct Levels levelcache[32];
static size_t nlevels;

static void
dropset(struct Levels *set)
{
	int i;

	for (i = 0; i <= set->iterations; i++)
		release(set->textures[i]);
	release((id)(void *)set->capture.source);
	free(set);
}

/* The level textures in out, which the cache keeps; 0 when none could be made.
 */
static int
levelsfor(id buffer, NSUInteger format, int width, int height, int iterations,
          id out[MAX_LEVELS + 1], const struct Capture *capture, int *kept)
{
	struct Levels set, *evicted;
	size_t i, oldest = (size_t)-1, onqueue = 0;
	void *queue;
	id descriptor;
	id previous;
	int k;

	if (iterations > MAX_LEVELS)
		return 0;
	queue = (void *)get(buffer, sel.commandqueue);
	pthread_mutex_lock(&levelslock);
	for (i = 0; i < nlevels; i++) {
		struct Levels *l = &levelcache[i];

		if (l->queue == queue && l->format == format &&
		    l->width == width && l->height == height &&
		    l->iterations == iterations) {
			set = *l;
			*kept =
			    capture->layer &&
			    !memcmp(&set.capture, capture, sizeof(*capture));
			if (!*kept) {
				previous = (id)(void *)set.capture.source;
				get((id)(void *)capture->source, sel.retain);
				set.capture = *capture;
				dispatch_group_enter(mak4_calls());
				put(
				    buffer, sel.addcompleted,
				    (id) ^ (id done) {
					    (void)done;
					    release(previous);
					    dispatch_group_leave(mak4_calls());
				    });
			}
			memmove(l, l + 1, (nlevels - i - 1) * sizeof(*l));
			levelcache[nlevels - 1] = set;
			memcpy(out, set.textures, sizeof(set.textures));
			pthread_mutex_unlock(&levelslock);
			return 1;
		}
		if (l->queue == queue)
			onqueue++;
	}
	if (nlevels == LEN(levelcache) && !onqueue) {
		pthread_mutex_unlock(&levelslock);
		return 0;
	}
	onqueue = 0;
	__atomic_add_fetch(&levelsets, 1, __ATOMIC_RELAXED);
	memset(&set, 0, sizeof(set));
	set.queue = queue;
	set.format = format;
	set.width = width;
	set.height = height;
	set.iterations = iterations;
	for (k = 0; k <= iterations; k++) {
		descriptor = ((id (*)(id, SEL, NSUInteger, NSUInteger,
		                      NSUInteger, int))objc_msgSend)(
		    (id)objc_getClass("MTLTextureDescriptor"),
		    sel.texturedescriptor, format, (NSUInteger)(width >> k),
		    (NSUInteger)(height >> k), 0);
		putnumber(descriptor, sel.setusage,
		          MTLTextureUsageShaderRead |
		              MTLTextureUsageRenderTarget);
		putnumber(descriptor, sel.setstoragemode,
		          MTLStorageModePrivate);
		set.textures[k] =
		    with(get(buffer, sel.device), sel.newtexture, descriptor);
		if (!set.textures[k]) {
			while (k-- > 0)
				release(set.textures[k]);
			pthread_mutex_unlock(&levelslock);
			return 0;
		}
	}
	set.capture = *capture;
	get((id)(void *)capture->source, sel.retain);
	*kept = 0;
	for (i = 0; i < nlevels; i++)
		if (levelcache[i].queue == queue) {
			if (oldest == (size_t)-1)
				oldest = i;
			onqueue++;
		}
	if ((onqueue >= 4 || nlevels == LEN(levelcache)) &&
	    oldest != (size_t)-1) {
		if (!(evicted = malloc(sizeof(*evicted)))) {
			for (k = 0; k <= iterations; k++)
				release(set.textures[k]);
			release((id)(void *)set.capture.source);
			pthread_mutex_unlock(&levelslock);
			return 0;
		} else {
			*evicted = levelcache[oldest];
			dispatch_group_enter(mak4_calls());
			put(
			    buffer, sel.addcompleted, (id) ^ (id done) {
				    (void)done;
				    dropset(evicted);
				    dispatch_group_leave(mak4_calls());
			    });
		}
		memmove(&levelcache[oldest], &levelcache[oldest + 1],
		        (nlevels - oldest - 1) * sizeof(*levelcache));
		nlevels--;
	}
	if (nlevels < LEN(levelcache))
		levelcache[nlevels++] = set;
	memcpy(out, set.textures, sizeof(set.textures));
	pthread_mutex_unlock(&levelslock);
	return 1;
}

/*
 * One pass over the target rect, whose previous texels are not read. uv spans
 * the source rect {x, y, width, height} in normalized coordinates; taps stay
 * within the used x used corner of the texture being read; halfpixel is
 * 0.5 / that texture's size, as in blur.cpp.
 */
static void
pass(id buffer, id state, id from, const float uv[4], MTLSize used, id to,
     MTLRegion torect, double offset, const struct Colour *colour, id samples,
     NSUInteger start, NSUInteger end, id noise, int preserve)
{
	struct {
		float x, y, offset, pad, lo[2], hi[2];
	} u;
	id rp, a, attachment, e;
	float fw, fh;

	rp = get((id)objc_getClass("MTLRenderPassDescriptor"),
	         sel.passdescriptor);
	if (samples) {
		a = item(get(rp, sel.sampleattachments), sel.subscript, 0);
		put(a, sel.setsamplebuffer, samples);
		putnumber(a, sel.startvertex, start);
		putnumber(a, sel.endvertex, MTLCounterDontSample);
		putnumber(a, sel.startfragment, MTLCounterDontSample);
		putnumber(a, sel.endfragment, end);
	}
	attachment = item(get(rp, sel.colorattachments), sel.subscript, 0);
	put(attachment, sel.settexture, to);
	putnumber(attachment, sel.setloadaction,
	          preserve ? MTLLoadActionLoad : MTLLoadActionDontCare);
	putnumber(attachment, sel.setstoreaction, MTLStoreActionStore);
	e = with(buffer, sel.encoder, rp);
	put(e, sel.setpipeline, state);
	((void (*)(id, SEL, MTLViewport))objc_msgSend)(
	    e, sel.setviewport,
	    (MTLViewport){(double)torect.origin.x, (double)torect.origin.y,
	                  (double)torect.size.width,
	                  (double)torect.size.height, 0, 1});
	((void (*)(id, SEL, const void *, NSUInteger,
	           NSUInteger))objc_msgSend)(e, sel.setvertexbytes, uv,
	                                     4 * sizeof(*uv), 0);
	fw = (float)number(from, sel.width);
	fh = (float)number(from, sel.height);
	u.x = 0.5f / fw;
	u.y = 0.5f / fh;
	u.offset = (float)offset;
	u.pad = 0;
	u.lo[0] = 0.5f / fw;
	u.lo[1] = 0.5f / fh;
	u.hi[0] = (used.width - 0.5f) / fw;
	u.hi[1] = (used.height - 0.5f) / fh;
	((void (*)(id, SEL, const void *, NSUInteger,
	           NSUInteger))objc_msgSend)(e, sel.setfragmentbytes, &u,
	                                     sizeof(u), 0);
	if (colour)
		((void (*)(id, SEL, const void *, NSUInteger,
		           NSUInteger))objc_msgSend)(
		    e, sel.setfragmentbytes, colour, sizeof(*colour), 1);
	((void (*)(id, SEL, id, NSUInteger))objc_msgSend)(
	    e, sel.setfragmenttexture, from, 0);
	if (noise)
		((void (*)(id, SEL, id, NSUInteger))objc_msgSend)(
		    e, sel.setfragmenttexture, noise, 1);
	((void (*)(id, SEL, NSUInteger, NSUInteger, NSUInteger))objc_msgSend)(
	    e, sel.draw, MTLPrimitiveTypeTriangle, 0, 3);
	((void (*)(id, SEL))objc_msgSend)(e, sel.endencoding);
}

static uint64_t
field(const void *base, size_t offset)
{
	uint64_t v;

	memcpy(&v, (const char *)base + offset, sizeof(v));
	return v;
}

static void
record(const struct Call *c)
{
	pthread_mutex_lock(&callslock);
	if (ncalls == LEN(calls)) {
		memmove(calls, calls + 1, (LEN(calls) - 1) * sizeof(*calls));
		ncalls--;
	}
	calls[ncalls++] = *c;
	pthread_mutex_unlock(&callslock);
}

static int
imin(int a, int b)
{
	return a < b ? a : b;
}

static int
imax(int a, int b)
{
	return a > b ? a : b;
}

/*
 * The source region of SURFACE in DEST, the capture clipped to the destination
 * in device pixels (x0, y0, x1, y1), and its logical size. Null when the
 * region is empty or past the texture limit: Mission Control draws windows
 * scaled down, so a capture's logical size can pass it, and Metal's
 * descriptor validation aborts WindowServer on such a level.
 */
static const char *
region(const int *b, const int *d, id source, double ratio, int clip[4],
       int logical[2])
{
	int width = (int)number(source, sel.width);
	int height = (int)number(source, sel.height);
	int limit;

	clip[0] = imax(b[0], d[0]);
	clip[1] = imax(b[1], d[1]);
	clip[2] = imin(imin(b[0] + b[2], d[0] + d[2]), b[0] + width);
	clip[3] = imin(imin(b[1] + b[3], d[1] + d[3]), b[1] + height);
	if (clip[2] <= clip[0] || clip[3] <= clip[1])
		return "outside destination";
	logical[0] = imax(1, (int)lround((clip[2] - clip[0]) / ratio));
	logical[1] = imax(1, (int)lround((clip[3] - clip[1]) / ratio));
	limit = ((int (*)(id, SEL, long))objc_msgSend)(get(source, sel.device),
	                                               sel.supportsfamily,
	                                               MTLGPUFamilyApple3)
	            ? 16384
	            : 8192;
	return logical[0] + 63 > limit || logical[1] + 63 > limit
	           ? "past texture limit"
		   : NULL;
}

/* GPU time of the passes, once the buffer completes. */
static void
timed(id buffer, struct Timer *timer, id samples, NSUInteger slot)
{
	dispatch_group_enter(mak4_calls());
	put(
	    buffer, sel.addcompleted, (id) ^ (id done) {
		    const MTLCounterResultTimestamp *ts;
		    uint64_t cpu = 0, gpu = 0;
		    void *pool;
		    id data;

		    (void)done;
		    pool = objc_autoreleasePoolPush();
		    data = ((id (*)(id, SEL, NSRange))objc_msgSend)(
		        samples, sel.resolve, (NSRange){slot, 2});
		    ts = (const MTLCounterResultTimestamp
		              *)(data ? (const void *)get(data, sel.bytes)
		                      : NULL);
		    ((void (*)(id, SEL, uint64_t *, uint64_t *))objc_msgSend)(
		        get(samples, sel.device), sel.sampletimestamps, &cpu,
		        &gpu);
		    if (ts && number(data, sel.length) >= 2 * sizeof(*ts) &&
		        ts[0].timestamp != MTLCounterErrorValue &&
		        ts[1].timestamp != MTLCounterErrorValue &&
		        ts[1].timestamp > ts[0].timestamp &&
		        gpu > timer->gpu) {
			    __atomic_add_fetch(
			        &gpunanos,
			        (uint64_t)((double)(ts[1].timestamp -
				                    ts[0].timestamp) *
				           (double)(cpu - timer->cpu) /
				           (double)(gpu - timer->gpu)),
			        __ATOMIC_RELAXED);
			    bump(&gpublurs);
		    }
		    objc_autoreleasePoolPop(pool);
		    dispatch_group_leave(mak4_calls());
	    });
}

static int
ismetal(void *context)
{
	return context &&
	       (uintptr_t)ptrauth_strip((void *)field(context, 0),
	                                 ptrauth_key_asda) == metalcontextvtable;
}

/*
 * blur.cpp on the source region: textures[0] is the region at logical size,
 * each level levelsize(), and the last upsample draws at device size. matrix
 * is in CAColorMatrix order, or null. Returns the pool surface holding the
 * result over the region, or null.
 */
static void *
blur(struct Local *l, void *context, void *surface, int value,
     int noisestrength, double ratio, const float *matrix, uint32_t flags,
     uint64_t layer)
{
	id source = (id)(void *)field(surface, SURFACE_TEXTURE);
	id buffer, target, samples;
	id levels[MAX_LEVELS + 1];
	void *dest = (void *)field(context, CONTEXT_DESTINATION), *out;
	const int *b, *d;
	const struct Pipelines *p;
	struct Timer *timer;
	struct Colour colour;
	struct Capture capture = {0};
	MTLSize sizes[MAX_LEVELS + 1];
	NSUInteger slot;
	double offset;
	float r[4], part[4], copyrect[4], sw, sh;
	int iterations, clip[4], logical[2], x0, y0, x1, y1, w, h, lw, lh;
	int bounds[4], c[4], s[4], q[4], kept, partial, i, k, j, cx0, cy0, cx1, cy1;
	uint64_t gstate, shape;

	if (!source || !dest || !(ratio > 0) || !isfinite(ratio)) {
		l->refused = "no source";
		return NULL;
	}
	b = (const int *)((char *)surface + SURFACE_BOUNDS);
	d = (const int *)((char *)dest + SURFACE_BOUNDS);
	if (!(iterations = strength(value, &offset))) {
		l->refused = "no strength";
		return NULL;
	}
	if ((l->refused = region(b, d, source, ratio, clip, logical)))
		return NULL;
	x0 = clip[0];
	y0 = clip[1];
	x1 = clip[2];
	y1 = clip[3];
	w = x1 - x0;
	h = y1 - y0;
	lw = logical[0];
	lh = logical[1];
	if (!(buffer = (id)(void *)field(context, CONTEXT_COMMAND_BUFFER))) {
		l->refused = "no command buffer";
		return NULL;
	}
	bounds[0] = x0;
	bounds[1] = y0;
	bounds[2] = w;
	bounds[3] = h;
	out = newsurface(context, 1, bounds, flags, NULL);
	target = out ? (id)(void *)field(out, SURFACE_TEXTURE) : nil;
	p = target ? pipelinesfor(get(source, sel.device),
	                          number(target, sel.pixelformat))
	           : NULL;
	capture.source = (uint64_t)source;
	capture.layer = layer;
	memcpy(capture.bounds, b, sizeof(capture.bounds));
	memcpy(capture.clip, clip, sizeof(capture.clip));
	memcpy(capture.logical, logical, sizeof(capture.logical));
	capture.ratio = ratio;
	if (!p || number(target, sel.width) < (NSUInteger)w ||
	    number(target, sel.height) < (NSUInteger)h ||
	    !levelsfor(buffer, number(target, sel.pixelformat),
	               (lw + 63) & ~63, (lh + 63) & ~63, iterations, levels,
	               &capture, &kept)) {
		if (out)
			releasesurfaceto(context, out);
		l->refused = "no blur surface";
		return NULL;
	}
	memset(&colour, 0, sizeof(colour));
	colour.matrixed = matrix != NULL;
	colour.noise = noisestrength > 0;
	/* A float target keeps values past 1, as a float framebuffer does in
	 * KWin. */
	switch (number(target, sel.pixelformat)) {
	case MTLPixelFormatRGBA16Float:
	case MTLPixelFormatRGBA32Float:
	case MTLPixelFormatRG11B10Float:
	case MTLPixelFormatRGB9E5Float:
		break;
	default:
		colour.normalized = 1;
	}
	colour.origin[0] = x0;
	colour.origin[1] = y0;
	if (matrix)
		for (k = 0; k < 4; k++) {
			for (j = 0; j < 4; j++)
				colour.matrix[j * 4 + k] = matrix[k * 5 + j];
			colour.bias[k] = matrix[k * 5 + 4];
		}
	sw = (float)number(source, sel.width);
	sh = (float)number(source, sel.height);
	colour.lo[0] = (float)(x0 - b[0] + 0.5) / sw;
	colour.lo[1] = (float)(y0 - b[1] + 0.5) / sh;
	colour.hi[0] = (float)(x1 - b[0] - 0.5) / sw;
	colour.hi[1] = (float)(y1 - b[1] - 0.5) / sh;
	c[0] = x0;
	c[1] = y0;
	c[2] = w;
	c[3] = h;
	if ((gstate = field(context, CONTEXT_GSTATE)) &&
	    (shape = field((void *)gstate, 8))) {
		boundsof(shape, s);
		cx0 = imax(x0, s[0]);
		cy0 = imax(y0, s[1]);
		cx1 = imin(x1, s[0] + s[2]);
		cy1 = imin(y1, s[1] + s[3]);
		c[0] = cx0;
		c[1] = cy0;
		c[2] = imax(1, cx1 - cx0);
		c[3] = imax(1, cy1 - cy0);
		if (cx1 <= cx0 || cy1 <= cy0) {
			c[0] = x0;
			c[1] = y0;
		}
	}
	flush(context);
	stop(context);
	for (i = 0; i <= iterations; i++)
		sizes[i] = (MTLSize){(NSUInteger)levelsize(lw, i),
		                     (NSUInteger)levelsize(lh, i), 1};
	q[0] = 0;
	q[1] = 0;
	q[2] = lw;
	q[3] = lh;
	if (kept) {
		/* QuartzCore's destination damage includes the replacement's
		 * DOD. One logical texel beyond its edges covers bilinear
		 * sample support. */
		memcpy(s, c, sizeof(s));
#ifdef MAK4_KAWASE_PROBE
		if (probedirty)
			memcpy(s, probedirty, sizeof(s));
#endif
		q[0] = imax(0, (int)floor((s[0] - x0) * (double)lw / w) - 1);
		q[1] = imax(0, (int)floor((s[1] - y0) * (double)lh / h) - 1);
		q[2] = imin(
		    lw, (int)ceil((s[0] + s[2] - x0) * (double)lw / w) + 1);
		q[3] = imin(
		    lh, (int)ceil((s[1] + s[3] - y0) * (double)lh / h) + 1);
	}
	copyrect[0] = (float)(x0 - b[0] + q[0] * (double)w / lw) / sw;
	copyrect[1] = (float)(y0 - b[1] + q[1] * (double)h / lh) / sh;
	copyrect[2] = (float)((q[2] - q[0]) * (double)w / lw) / sw;
	copyrect[3] = (float)((q[3] - q[1]) * (double)h / lh) / sh;
	__atomic_add_fetch(&copiedtexels,
	                   (uint64_t)(q[2] - q[0]) * (q[3] - q[1]),
	                   __ATOMIC_RELAXED);
	__atomic_add_fetch(&fulltexels, (uint64_t)lw * lh, __ATOMIC_RELAXED);
	partial = q[2] - q[0] < lw || q[3] - q[1] < lh;
	if (partial)
		bump(&partialcopies);
	timer = timerfor(get(source, sel.device));
	samples = timer ? timer->samples : nil;
	slot = timer ? __atomic_fetch_add(&timer->next, 1, __ATOMIC_RELAXED) %
	                   TIMER_SLOTS * 2
	             : 0;
#define CORNER(i) ((MTLRegion){{0, 0, 0}, sizes[i]})
#define UV(i, r)                                                              \
    ((r)[0] = (r)[1] = 0,                                                 \
     (r)[2] = (float)sizes[i].width / number(levels[i], sel.width),       \
     (r)[3] = (float)sizes[i].height / number(levels[i], sel.height),     \
     (r))
	pass(buffer, p->copy, source, copyrect,
	     (MTLSize){(NSUInteger)sw, (NSUInteger)sh, 1}, levels[0],
	     (MTLRegion){
	         {(NSUInteger)q[0], (NSUInteger)q[1], 0},
	         {(NSUInteger)(q[2] - q[0]), (NSUInteger)(q[3] - q[1]), 1}},
	     0, &colour, samples, slot, MTLCounterDontSample, nil, partial);
	for (i = 0; i < iterations; i++)
		pass(buffer, p->down, levels[i], UV(i, r), sizes[i],
		     levels[i + 1], CORNER(i + 1), offset, NULL, nil,
		     MTLCounterDontSample, MTLCounterDontSample, nil, 0);
	for (i = iterations; i > 1; i--)
		pass(buffer, p->up, levels[i], UV(i, r), sizes[i],
		     levels[i - 1], CORNER(i - 1), offset, NULL, nil,
		     MTLCounterDontSample, MTLCounterDontSample, nil, 0);
	/*
	 * The original composes the result only inside the gstate's clip
	 * (Context+0x2d8, Shape at +8), so the last pass, at device size,
	 * draws only there; at least one texel keeps its timestamp. As KWin,
	 * every level still covers the whole region.
	 */
	memcpy(l->composed, c, sizeof(l->composed));
	UV(1, r);
	part[0] = r[0] + r[2] * (c[0] - x0) / w;
	part[1] = r[1] + r[3] * (c[1] - y0) / h;
	part[2] = r[2] * c[2] / w;
	part[3] = r[3] * c[3] / h;
	pass(buffer, p->last, levels[1], part, sizes[1], target,
	     (MTLRegion){{(NSUInteger)(c[0] - x0), (NSUInteger)(c[1] - y0), 0},
	                 {(NSUInteger)c[2], (NSUInteger)c[3], 1}},
	     offset, &colour, samples, MTLCounterDontSample, slot + 1,
	     noisefor(get(source, sel.device), noisestrength), 0);
#undef CORNER
#undef UV
	if (samples)
		timed(buffer, timer, samples, slot);
	last.width = w;
	last.height = h;
	last.logicalwidth = lw;
	last.logicalheight = lh;
	last.blurformat = number(target, sel.pixelformat);
	last.matrixed = matrix != NULL;
	last.noise = noisestrength;
	return out;
}

static void
remember(int width, int height, double ratio, double device, int kwin)
{
	struct Recent *r = NULL;
	size_t i;

	pthread_mutex_lock(&recentlock);
	for (i = 0; i < nrecent; i++)
		if (recent[i].width == width && recent[i].height == height)
			r = &recent[i];
	if (!r) {
		if (nrecent == LEN(recent)) {
			memmove(recent, recent + 1,
			        (LEN(recent) - 1) * sizeof(*recent));
			nrecent--;
		}
		r = &recent[nrecent++];
		memset(r, 0, sizeof(*r));
		r->width = width;
		r->height = height;
	}
	r->ratio = ratio;
	r->device = device;
	r->kwin = kwin;
	r->count++;
	pthread_mutex_unlock(&recentlock);
}

static int
backdropfilter(uint64_t filter)
{
	size_t i;

	for (i = 0; i < LEN(backdropfilters); i++)
		if (__atomic_load_n(&backdropfilters[i], __ATOMIC_RELAXED) ==
		    filter)
			return 1;
	return 0;
}

static int
gaussian(uint64_t node)
{
	uint64_t filter, impl;

	filter = node ? field((void *)node, 0x10) : 0;
	impl = filter ? field((void *)filter, 0x40) : 0;
	return impl && (uint64_t)ptrauth_strip((void *)field((void *)impl, 0),
	                                       ptrauth_key_asda) ==
	                   gaussianvtable;
}

/*
 * Texels per point of the context's current transform (Context+0x2d8 gstate,
 * +0x18 transform: the uniform scale at +0x80 unless flag bit 4 at +0x90
 * marks a general matrix).
 */
static double
gstatescale(void *context)
{
	uint64_t gstate, transform;

	gstate = context ? field(context, CONTEXT_GSTATE) : 0;
	transform = gstate ? field((void *)gstate, 0x18) : 0;
	if (!transform || ((*(uint8_t *)(transform + 0x90) >> 4) & 1))
		return 0;
	return *(double *)(transform + 0x80);
}

/*
 * Whether blur() will run KWin's passes on SURFACE in CONTEXT, judged before
 * the chain runs with blur()'s own size checks: a colour node leading the
 * Gaussian goes only then. The context's transform supplies the texels per
 * point blur() takes from the radius.
 */
static int
fits(void *context, void *surface)
{
	id source;
	void *dest;
	double ratio;
	int clip[4], logical[2];

	if (!surface || !ismetal(context))
		return 0;
	source = (id)(void *)field(surface, SURFACE_TEXTURE);
	dest = (void *)field(context, CONTEXT_DESTINATION);
	ratio = gstatescale(context);

	if (!source || !dest || !(ratio > 0) || !isfinite(ratio))
		return 0;
	return strength(setting(&settingstrength), NULL) &&
	       !region((const int *)((char *)surface + SURFACE_BOUNDS),
	               (const int *)((char *)dest + SURFACE_BOUNDS), source, ratio, clip,
	               logical);
}

/* colorTransformMatrix(Saturation / 100, 1.0) in CAColorMatrix order, or null
 * at 100. */
static const float *
saturationmatrix(float out[20])
{
	static const double l[3] = {.2126, .7152, .0722};
	int value = setting(&settingsaturation), row, col;
	double s;

	if (value == 100)
		return NULL;
	s = value / 100.0;
	memset(out, 0, 20 * sizeof(*out));
	for (row = 0; row < 3; row++)
		for (col = 0; col < 3; col++)
			out[row * 5 + col] =
			    (float)((1 - s) * l[col] + (row == col ? s : 0));
	out[18] = 1;
	return out;
}

/* Called from the entries below with the saved x0-x7 at regs[0..7], the
 * caller's lr at regs[27]. */
__attribute__((used, visibility("hidden"))) void
mak4_kawase_render(uint64_t *regs)
{
	struct Local *l;
	void *filter, *keys, *surface;
	int backdrop;

	dispatch_group_enter(mak4_calls());
	l = local();
	memset(&l->pending, 0, sizeof(l->pending));
	backdrop = l->backdropblur && regs[27] == renderreturn;
	l->backdropblur = 0;
	surface = regs[4] ? (void *)field((void *)regs[4], 0) : NULL;
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) != MAK4_KAWASE_OFF &&
	    surface) {
		bump(&renders);
		filter = (void *)regs[1];
		if (backdrop && filter) {
			keys = (void *)field(filter, 0x38);
			l->pending.surface = surface;
			l->pending.radius =
			    keys ? floatvalue(keys, INPUT_RADIUS, 0) : 0;
			l->pending.head = l->backdrophead;
			l->pending.layer = l->backdroplayer;
		}
	}
	dispatch_group_leave(mak4_calls());
}

/* Before blur_surface; left by mak4_kawase_blur_done, after the original
 * returns. */
__attribute__((used, visibility("hidden"))) void
mak4_kawase_blur(uint64_t *regs)
{
	struct Local *l;
	struct Mark mark;
	struct Call call;
	const float *radius;
	void *context, *out, *dest;
	id source, t;
	double ratio, device;
	float matrix[20], zero[2] = {0, 0};
	uint32_t extra, format, flags;
	int m;

	dispatch_group_enter(mak4_calls());
	l = local();
	mark = l->pending;
	memset(&l->pending, 0, sizeof(l->pending));
	m = __atomic_load_n(&mode, __ATOMIC_RELAXED);
	if (m != MAK4_KAWASE_OFF)
		bump(&surfaces);
	if (!mark.surface || mark.surface != (void *)regs[1] || !regs[2])
		return;
	bump(&marked);
	if (m != MAK4_KAWASE_ACTIVE)
		return;
	context = (void *)regs[0];
	if (!ismetal(context))
		return;
	radius = (const float *)regs[2];
	ratio = radius[0] / mark.radius;
	device = gstatescale(context);
	source = (id)(void *)field(mark.surface, SURFACE_TEXTURE);
	memset(&last, 0, sizeof(last));
	last.strength = setting(&settingstrength);
	last.width = (int)number(source, sel.width);
	last.height = (int)number(source, sel.height);
	last.ratio = ratio;
	last.format = number(source, sel.pixelformat);
	/* KWin copies the screen at device resolution; a capture below it is
	 * left to QuartzCore. */
	memset(&call, 0, sizeof(call));
	call.leading = "none";
	call.texture[0] = last.width;
	call.texture[1] = last.height;
	call.ratio = ratio;
	call.device = device;
	call.radius[0] = radius[0];
	call.radius[1] = radius[1];
	memcpy(call.bounds, (char *)mark.surface + SURFACE_BOUNDS, 16);
	if ((dest = (void *)field(context, CONTEXT_DESTINATION))) {
		memcpy(call.dest, (char *)dest + SURFACE_BOUNDS, 16);
		if ((t = (id)(void *)field(dest, SURFACE_TEXTURE))) {
			call.desttexture[0] = (int)number(t, sel.width);
			call.desttexture[1] = (int)number(t, sel.height);
		}
	}
	l->refused = radius[0] != radius[1] ? "anisotropic radius"
	             : !(device > 0)        ? "no uniform scale"
	             : fabs(ratio - device) > 1e-3 * device
	                 ? "capture below device scale"
	                 : NULL;
	memcpy(l->params, (const void *)regs[2], PARAMS_SIZE);
	memcpy(&extra, l->params + BLUR_SURFACE_FLAGS, 4);
	memcpy(&format, (char *)mark.surface + SURFACE_FLAGS, 4);
	flags = ((uint32_t)(l->params[BLUR_FLAGS] & 4) << 15 ^ 0x20000) | extra |
	        (format & 0x30);
	out = NULL;
	if (!l->refused) {
		void *pool = objc_autoreleasePoolPush();

		out = blur(l, context, mark.surface, setting(&settingstrength),
		           setting(&settingnoise), ratio,
		           saturationmatrix(matrix), flags, mark.layer);
		objc_autoreleasePoolPop(pool);
	}
	call.leading = l->leading;
	if (out)
		memcpy(call.clip, l->composed, sizeof(call.clip));
	call.flags = flags;
	memcpy(call.offset, l->params + 8, 8);
	memcpy(&call.s0, &regs[10], 4);
	memcpy(&call.s1, &regs[12], 4);
	if (out && (t = (id)(void *)field(out, SURFACE_TEXTURE))) {
		call.out[0] = (int)number(t, sel.width);
		call.out[1] = (int)number(t, sel.height);
		call.out[2] = (int)number(t, sel.pixelformat);
	}
	if (!out) {
		call.result = l->refused;
		record(&call);
		bump(&fallbacks);
		remember(call.texture[0], call.texture[1], ratio, device, 0);
		return;
	}
	call.result = "KWin";
	record(&call);
	remember(call.texture[0], call.texture[1], ratio, device, 1);
	bump(&blurred);
	l->result.context = context;
	l->result.surface = out;
	regs[1] = (uint64_t)out;
	mak4_filter_chain_replaced(&l->filterchain, mark.head);
	memcpy(l->params, zero, sizeof(zero));
	memset(l->params + 0x10, 0, 16);
	memset(l->params + 0x30, 0, 4);
	l->params[BLUR_FLAGS] &= ~8;
	regs[2] = (uint64_t)l->params;
}

__attribute__((used, visibility("hidden"))) void
mak4_kawase_blur_done(uint64_t *regs)
{
	struct Local *l = local();

	(void)regs;
	if (l->result.surface) {
		releasesurfaceto(l->result.context, l->result.surface);
		memset(&l->result, 0, sizeof(l->result));
	}
	dispatch_group_leave(mak4_calls());
}

/*
 * KWin grows the repaint below a blur by its expandSize (blur.cpp,
 * setPixelsToExpandRepaintsBelowOpaqueRegions); QuartzCore grows the damage
 * under a backdrop by Apple's Gaussian reach, which for Mission Control's
 * materials falls short of KWin's, so a change under them left the blur past
 * that reach a frame behind. The damage path's DOD of a Gaussian KWin's
 * passes replace also covers the rect grown by expandSize.
 */
__attribute__((used, visibility("hidden"))) void
mak4_kawase_dod(uint64_t *regs)
{
	struct Local *l;
	double *rect;

	dispatch_group_enter(mak4_calls());
	l = local();
	memset(&l->growing, 0, sizeof(l->growing));
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) != MAK4_KAWASE_ACTIVE ||
	    regs[27] != damagereturn || !backdropfilter(regs[1]) ||
	    !regs[3])
		return;
	rect = (double *)regs[3];
	if (!(rect[2] > 0 && rect[3] > 0 && rect[2] < 1e300 &&
	      rect[3] < 1e300))
		return;
	l->growing.rect = rect;
	memcpy(l->growing.from, rect, sizeof(l->growing.from));
}

__attribute__((used, visibility("hidden"))) void
mak4_kawase_dod_done(uint64_t *regs)
{
	static const double expandsize[4] = {10, 20, 50, 150};
	struct Local *l = local();
	double *r = l->growing.rect, e, x0, y0, x1, y1;

	(void)regs;
	if (r) {
		e = expandsize[strength(setting(&settingstrength), NULL) - 1];
		x0 = fmin(r[0], l->growing.from[0] - e);
		y0 = fmin(r[1], l->growing.from[1] - e);
		x1 = fmax(r[0] + r[2],
		          l->growing.from[0] + l->growing.from[2] + e);
		y1 = fmax(r[1] + r[3],
		          l->growing.from[1] + l->growing.from[3] + e);
		if (r[2] > 0 && r[3] > 0) {
			r[0] = x0;
			r[1] = y0;
			r[2] = x1 - x0;
			r[3] = y1 - y0;
			bump(&grown);
		}
		memset(&l->growing, 0, sizeof(l->growing));
	}
	dispatch_group_leave(mak4_calls());
}

/* Passive: counts a blur chain's emit_filter call by caller. */
static void
count(uint64_t *regs, uint64_t site, uint64_t head, void *surface, float s1)
{
	struct Caller *c = NULL;
	void *context;
	id t;
	int width = 0;
	size_t i;
	uint64_t dest;

	context = regs[0] ? (void *)field((void *)regs[0], 0) : NULL;
	if (!ismetal(context))
		return;
	pthread_mutex_lock(&callerslock);
	if (surface && (t = (id)(void *)field(surface, SURFACE_TEXTURE)))
		width = (int)number(t, sel.width);
	for (i = 0; i < ncallers; i++)
		if (callers[i].site == site && callers[i].surface[0] == width)
			c = &callers[i];
	if (!c) {
		if (ncallers == LEN(callers)) {
			pthread_mutex_unlock(&callerslock);
			return;
		}
		c = &callers[ncallers++];
		memset(c, 0, sizeof(*c));
		c->site = site;
	}
	c->calls++;
	if (gaussian(regs[1])) {
		c->blurs++;
		if (!gaussian(head))
			c->colourfirst++;
	}
	if (surface && (t = (id)(void *)field(surface, SURFACE_TEXTURE))) {
		c->surface[0] = (int)number(t, sel.width);
		c->surface[1] = (int)number(t, sel.height);
		memcpy(c->bounds, (char *)surface + SURFACE_BOUNDS, 16);
	}
	if ((dest = field(context, CONTEXT_DESTINATION)))
		memcpy(c->dest, (char *)dest + SURFACE_BOUNDS, 16);
	c->scale = gstatescale(context);
	memcpy(&c->s0, &regs[12], 4);
	c->s1 = s1;
	pthread_mutex_unlock(&callerslock);
}

/*
 * regs: x0-x8 at [0..8], the caller's sp at [10], x26 at [11], q0
 * at [12], and the caller's lr at [29]. Returns non-zero to skip the
 * original. In a backdrop whose chain starts with gaussianBlur, later colour
 * nodes are skipped only after blur_surface replaces it. A colour node
 * directly before the Gaussian (Mission Control's materials) is skipped when
 * KWin's passes will fit. Refused replacements keep QuartzCore's chain.
 */
static int
emit(uint64_t *regs)
{
	struct Local *l = local();
	uint64_t site, head, node, next, filter;
	void *surface, *context;
	float s1;
	int found = 0, action, n, m;

	l->backdropblur = 0;
	m = __atomic_load_n(&mode, __ATOMIC_RELAXED);
	if (m == MAK4_KAWASE_OFF)
		return 0;
	site = regs[29];
	if (site != backdropreturn && site != groupreturn &&
	    !(site == applyreturn && regs[2] && field((void *)regs[2], 0x38)))
		return 0;
	/* The visitor keeps the list head in x26, filter_backdrop at sp+0x18. */
	head = site == backdropreturn ? regs[11]
	     : site == groupreturn ? field((void *)regs[10], 0x18) : regs[1];
	for (node = head, n = 0; node && n < 16 && !found;
	     node = field((void *)node, 0), n++)
		found = gaussian(node);
	if (!found)
		return 0;
	s1 = regs[4] ? *(const float *)regs[4] : 0;
	surface = regs[3] ? (void *)field((void *)regs[3], 0) : NULL;
	if (m == MAK4_KAWASE_PASSIVE) {
		count(regs, site, head, surface, s1);
		l->backdropblur = gaussian(regs[1]);
		l->backdrophead = head;
		return 0;
	}
	/* Decided once per chain, at its head: a colour node directly before
	 * the Gaussian. */
	if (regs[1] == head) {
		context = regs[0] ? (void *)field((void *)regs[0], 0) : NULL;
		next = head ? field((void *)head, 0) : 0;
		l->colourled = !gaussian(head) && gaussian(next) &&
		               fits(context, surface);
		l->leading = gaussian(head) ? "none"
		             : l->colourled ? "dropped"
		                            : "kept";
	}
	action = mak4_filter_chain_emit(&l->filterchain, head, regs[1],
	                                gaussian(head), l->colourled,
	                                gaussian(regs[1]), s1);
	if (action == MAK4_FILTER_MARK) {
		l->backdrophead = head;
		l->backdroplayer = regs[2] ? field((void *)regs[2], 0x10) : 0;
		l->backdropblur = 1;
		filter = field((void *)regs[1], 0x10);
		if (!backdropfilter(filter))
			__atomic_store_n(
			    &backdropfilters[__atomic_fetch_add(
			                         &backdropnext, 1,
			                         __ATOMIC_RELAXED) %
			                     LEN(backdropfilters)],
			    filter, __ATOMIC_RELAXED);
	}
	if (action != MAK4_FILTER_SKIP)
		return 0;
	bump(&dropped);
	return 1;
}

__attribute__((used, visibility("hidden"))) int
mak4_kawase_emit(uint64_t *regs)
{
	int skip;

	dispatch_group_enter(mak4_calls());
	skip = emit(regs);
	dispatch_group_leave(mak4_calls());
	return skip;
}

__attribute__((used, visibility("hidden"))) void *mak4_kawase_render_resume;
__attribute__((used, visibility("hidden"))) void *mak4_kawase_blur_resume;
__attribute__((used, visibility("hidden"))) void *mak4_kawase_emit_resume;
__attribute__((used, visibility("hidden"))) void *mak4_kawase_dod_resume;

/* x29/x30 frame for backtraces; x0-x8 and q0-q7 (arguments, indirect result)
 * saved. */
__asm__(" .macro MAK4_KAWASE_ENTRY name, handler, resume\n"
        " .text\n"
        " .p2align 2\n"
        " .private_extern \\name\n"
        "\\name:\n"
        " stp x29,x30,[sp,#-16]!\n"
        " mov x29,sp\n"
        " sub sp,sp,#208\n"
        " stp x0,x1,[sp]\n"
        " stp x2,x3,[sp,#16]\n"
        " stp x4,x5,[sp,#32]\n"
        " stp x6,x7,[sp,#48]\n"
        " str x8,[sp,#64]\n"
        " stp q0,q1,[sp,#80]\n"
        " stp q2,q3,[sp,#112]\n"
        " stp q4,q5,[sp,#144]\n"
        " stp q6,q7,[sp,#176]\n"
        " mov x0,sp\n"
        " bl \\handler\n"
        " ldp x0,x1,[sp]\n"
        " ldp x2,x3,[sp,#16]\n"
        " ldp x4,x5,[sp,#32]\n"
        " ldp x6,x7,[sp,#48]\n"
        " ldr x8,[sp,#64]\n"
        " ldp q0,q1,[sp,#80]\n"
        " ldp q2,q3,[sp,#112]\n"
        " ldp q4,q5,[sp,#144]\n"
        " ldp q6,q7,[sp,#176]\n"
        " add sp,sp,#208\n"
        " ldp x29,x30,[sp],#16\n"
        " adrp x16,\\resume@PAGE\n"
        " ldr x16,[x16,\\resume@PAGEOFF]\n"
        " br x16\n"
        " .endm\n"
        /* As above, also passing the caller's x26 and sp; a non-zero result
           returns to the caller. */
        " .macro MAK4_KAWASE_SKIP_ENTRY name, handler, resume\n"
        " .text\n"
        " .p2align 2\n"
        " .private_extern \\name\n"
        "\\name:\n"
        " stp x29,x30,[sp,#-16]!\n"
        " mov x29,sp\n"
        " sub sp,sp,#224\n"
        " stp x0,x1,[sp]\n"
        " stp x2,x3,[sp,#16]\n"
        " stp x4,x5,[sp,#32]\n"
        " stp x6,x7,[sp,#48]\n"
        " str x8,[sp,#64]\n"
        " add x16,sp,#240\n"
        " stp x16,x26,[sp,#80]\n"
        " stp q0,q1,[sp,#96]\n"
        " stp q2,q3,[sp,#128]\n"
        " stp q4,q5,[sp,#160]\n"
        " stp q6,q7,[sp,#192]\n"
        " mov x0,sp\n"
        " bl \\handler\n"
        " mov w16,w0\n"
        " ldp x0,x1,[sp]\n"
        " ldp x2,x3,[sp,#16]\n"
        " ldp x4,x5,[sp,#32]\n"
        " ldp x6,x7,[sp,#48]\n"
        " ldr x8,[sp,#64]\n"
        " ldp q0,q1,[sp,#96]\n"
        " ldp q2,q3,[sp,#128]\n"
        " ldp q4,q5,[sp,#160]\n"
        " ldp q6,q7,[sp,#192]\n"
        " add sp,sp,#224\n"
        " ldp x29,x30,[sp],#16\n"
        " cbz w16,1f\n"
        " ret\n"
        "1:\n"
        " adrp x16,\\resume@PAGE\n"
        " ldr x16,[x16,\\resume@PAGEOFF]\n"
        " br x16\n"
        " .endm\n"
        /*
         * As MAK4_KAWASE_ENTRY, but calls the original and then \done, with
         * the saved registers (x0, x1, q0 and q1 holding the original's
         * results), before returning to the caller. The continuation starts
         * with the original's pacibsp, which signs this entry's return.
         */
        " .macro MAK4_KAWASE_WRAP_ENTRY name, handler, done, resume\n"
        " .text\n"
        " .p2align 2\n"
        " .private_extern \\name\n"
        "\\name:\n"
        " stp x29,x30,[sp,#-16]!\n"
        " mov x29,sp\n"
        " sub sp,sp,#208\n"
        " stp x0,x1,[sp]\n"
        " stp x2,x3,[sp,#16]\n"
        " stp x4,x5,[sp,#32]\n"
        " stp x6,x7,[sp,#48]\n"
        " str x8,[sp,#64]\n"
        " stp q0,q1,[sp,#80]\n"
        " stp q2,q3,[sp,#112]\n"
        " stp q4,q5,[sp,#144]\n"
        " stp q6,q7,[sp,#176]\n"
        " mov x0,sp\n"
        " bl \\handler\n"
        " ldp x0,x1,[sp]\n"
        " ldp x2,x3,[sp,#16]\n"
        " ldp x4,x5,[sp,#32]\n"
        " ldp x6,x7,[sp,#48]\n"
        " ldr x8,[sp,#64]\n"
        " ldp q0,q1,[sp,#80]\n"
        " ldp q2,q3,[sp,#112]\n"
        " ldp q4,q5,[sp,#144]\n"
        " ldp q6,q7,[sp,#176]\n"
        " adrp x16,\\resume@PAGE\n"
        " ldr x16,[x16,\\resume@PAGEOFF]\n"
        " blr x16\n"
        " stp x0,x1,[sp]\n"
        " stp q0,q1,[sp,#80]\n"
        " mov x0,sp\n"
        " bl \\done\n"
        " ldp x0,x1,[sp]\n"
        " ldp q0,q1,[sp,#80]\n"
        " add sp,sp,#208\n"
        " ldp x29,x30,[sp],#16\n"
        " ret\n"
        " .endm\n"
        " MAK4_KAWASE_ENTRY _mak4_kawase_render_entry, _mak4_kawase_render, "
        "_mak4_kawase_render_resume\n"
        " MAK4_KAWASE_WRAP_ENTRY _mak4_kawase_blur_entry, _mak4_kawase_blur, "
        "_mak4_kawase_blur_done, _mak4_kawase_blur_resume\n"
        " MAK4_KAWASE_SKIP_ENTRY _mak4_kawase_emit_entry, _mak4_kawase_emit, "
        "_mak4_kawase_emit_resume\n"
        " MAK4_KAWASE_WRAP_ENTRY _mak4_kawase_dod_entry, _mak4_kawase_dod, "
        "_mak4_kawase_dod_done, _mak4_kawase_dod_resume\n");
void mak4_kawase_render_entry(void);
void mak4_kawase_blur_entry(void);
void mak4_kawase_emit_entry(void);
void mak4_kawase_dod_entry(void);

struct Site {
	const struct Routine *routine;
	void (*entry)(void);
	void **resume;
};
static const struct Site sites[] = {
    {&render, mak4_kawase_render_entry, &mak4_kawase_render_resume},
    {&blursurface, mak4_kawase_blur_entry, &mak4_kawase_blur_resume},
    {&emitfilter, mak4_kawase_emit_entry, &mak4_kawase_emit_resume},
    {&dod, mak4_kawase_dod_entry, &mak4_kawase_dod_resume}};

static void
stub(const struct Site *s, uint32_t words[4])
{
	uint64_t entry = (uint64_t)ptrauth_strip((void *)s->entry,
	                                         ptrauth_key_function_pointer);

	words[0] = mak4_code_jump[0];
	words[1] = mak4_code_jump[1];
	words[2] = (uint32_t)entry;
	words[3] = (uint32_t)(entry >> 32);
}

static int
hooked(const struct Site *s)
{
	uint32_t words[4];

	stub(s, words);
	return !memcmp(at(s->routine->address), words, sizeof(words));
}

/*
 * The four original instructions, then "ldr x16,#8; br x16; .quad" the fifth.
 * Its own page, outside the image: a thread may still be inside it after the
 * hook is removed.
 */
static const char *
continuation(const struct Site *s)
{
	uintptr_t following;
	void *page;

	if (*s->resume)
		return NULL;
	following = (uintptr_t)at(s->routine->address) + 16;
	switch (mak4_code_page_continuation(s->routine->words, following,
	            &page)) {
	case MAK4_CONTINUATION_ALLOC:
		return "Cannot allocate a QuartzCore continuation";
	case MAK4_CONTINUATION_EXEC:
		return "QuartzCore continuation cannot be executable";
	}
	*s->resume = page;
	return NULL;
}

static int
captured(void)
{
	return *at(capturescale) == devicescaleword;
}

static const char *
modename(void)
{
	int m = __atomic_load_n(&mode, __ATOMIC_RELAXED);

	return m == MAK4_KAWASE_ACTIVE    ? "active"
	       : m == MAK4_KAWASE_PASSIVE ? "passive (counting only)"
	                                  : "off";
}

int
mak4_kawase_hooked(void)
{
	size_t i;

	if (!quartzready())
		return 0;
	for (i = 0; i < LEN(sites); i++)
		if (hooked(&sites[i]))
			return 1;
	return captured();
}

void
mak4_kawase_report(FILE *out)
{
	unsigned n;
	size_t i;
	int original = 1;

	if (!quartzready()) {
		fputs("PASS: Kawase blur off; QuartzCore symbols or instructions "
		      "did not match.\n",
		      out);
		return;
	}
	for (i = 0; i < LEN(sites); i++)
		original &= !memcmp(at(sites[i].routine->address),
		                    sites[i].routine->words,
		                    sizeof(sites[i].routine->words));
	original &= *at(capturescale) == capturescaleword;
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) == MAK4_KAWASE_OFF &&
	    !original) {
		fputs("ERROR: Kawase blur off, but QuartzCore's blur entry "
		      "points are not its original instructions.\n",
		      out);
		return;
	}
	fprintf(
	    out,
	    "PASS: Kawase blur %s%s; %u gaussianBlur render(s), %u "
	    "blur_surface call(s), %u marked, %u with KWin's passes, %u left "
	    "to QuartzCore",
	    modename(),
	    original ? " (QuartzCore's original instructions)" : "",
	    load(&renders), load(&surfaces), load(&marked), load(&blurred),
	    load(&fallbacks));
	fprintf(out,
	        ", %u blur pyramid(s) allocated, %u damage rect(s) grown "
	        "to KWin's reach",
	        load(&levelsets), load(&grown));
	if ((n = load(&gpublurs)))
		fprintf(out, "; GPU %g ms per blur (mean of %u)",
		        (double)(__atomic_load_n(&gpunanos, __ATOMIC_RELAXED) /
		                 n) /
		            1e6,
		        n);
	if (last.strength) {
		fprintf(out,
		        "; last marked: strength %d, %dx%d px at %g px/pt "
		        "(%dx%d logical), pixel format %lu",
		        last.strength, last.width, last.height, last.ratio,
		        last.logicalwidth, last.logicalheight, last.format);
		if (last.width)
			fprintf(out, ", blurred in format %lu",
			        last.blurformat);
		if (last.matrixed)
			fputs(", colour matrix applied", out);
		if (last.width)
			fprintf(out, ", noise %d", last.noise);
	}
	fprintf(out,
	        "; %u Apple backdrop filter(s) dropped, %s; settings: "
	        "BlurStrength %d, Saturation %d, NoiseStrength %d.\n",
	        load(&dropped),
	        captured() ? "captures at device scale"
	                   : "captures at Apple's scales",
	        setting(&settingstrength), setting(&settingsaturation),
	        setting(&settingnoise));
	fprintf(
	    out,
	    "Capture copy: %llu of %llu logical texels, %u partial copies.\n",
	    (unsigned long long)__atomic_load_n(&copiedtexels,
	                                        __ATOMIC_RELAXED),
	    (unsigned long long)__atomic_load_n(&fulltexels, __ATOMIC_RELAXED),
	    load(&partialcopies));
	pthread_mutex_lock(&recentlock);
	for (i = 0; i < nrecent; i++)
		fprintf(out,
		        "  backdrop blur %dx%d: %u frame(s), %g px/pt at "
		        "device %g, %s\n",
		        recent[i].width, recent[i].height, recent[i].count,
		        recent[i].ratio, recent[i].device,
		        recent[i].kwin ? "KWin's passes"
		                       : "left to QuartzCore");
	pthread_mutex_unlock(&recentlock);
	pthread_mutex_lock(&callerslock);
	for (i = 0; i < ncallers; i++) {
		struct Caller *c = &callers[i];

		fprintf(
		    out,
		    "  emit_filter from 0x%llx: %u call(s) in blur "
		    "chains, %u blur(s), %u after a colour node; surface "
		    "%dx%d "
		    "bounds %d,%d %dx%d, dest %d,%d %dx%d, scale %g, s0 %g s1 "
		    "%g\n",
		    (unsigned long long)c->site, c->calls, c->blurs,
		    c->colourfirst, c->surface[0], c->surface[1], c->bounds[0],
		    c->bounds[1], c->bounds[2], c->bounds[3], c->dest[0],
		    c->dest[1], c->dest[2], c->dest[3], c->scale, c->s0,
		    c->s1);
	}
	pthread_mutex_unlock(&callerslock);
}

void
mak4_kawase_trace(FILE *out)
{
	size_t i;

	pthread_mutex_lock(&callslock);
	fprintf(out, "%zu marked backdrop(s), oldest first:\n", ncalls);
	for (i = 0; i < ncalls; i++) {
		struct Call *c = &calls[i];

		fprintf(
		    out,
		    "  %s: texture %dx%d bounds %d,%d %dx%d, dest "
		    "%d,%d %dx%d texture %dx%d, radius %g,%g, %g px/pt, "
		    "device "
		    "%g, flags 0x%x, out %dx%d format %d, drawn %d,%d %dx%d, "
		    "leading colour %s, offset %g,%g, s0 %g s1 %g\n",
		    c->result ? c->result : "failed", c->texture[0],
		    c->texture[1], c->bounds[0], c->bounds[1], c->bounds[2],
		    c->bounds[3], c->dest[0], c->dest[1], c->dest[2],
		    c->dest[3], c->desttexture[0], c->desttexture[1],
		    c->radius[0], c->radius[1], c->ratio, c->device, c->flags,
		    c->out[0], c->out[1], c->out[2], c->clip[0], c->clip[1],
		    c->clip[2], c->clip[3], c->leading ? c->leading : "none",
		    c->offset[0], c->offset[1], c->s0, c->s1);
	}
	pthread_mutex_unlock(&callslock);
}

/* Admits the image and every function (original or hooked by this image), then
 * hooks them. */
const char *
mak4_kawase_install(Mak4KawasePatch patch, int m,
                    const struct Mak4KawaseSettings *settings, FILE *out)
{
	const char *error = NULL;
	uint32_t words[4];
	size_t i;

	if (settings->strength < 1 || settings->strength > 15 ||
	    settings->saturation < 100 || settings->saturation > 500 ||
	    settings->noise < 0 || settings->noise > 14)
		return "Blur settings are KWin's: BlurStrength 1-15, "
		       "Saturation 100-500, NoiseStrength 0-14";
	dispatch_once_f(&selonce, NULL, registerselectors);
	__atomic_store_n(&settingstrength, settings->strength,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&settingsaturation, settings->saturation,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&settingnoise, settings->noise, __ATOMIC_RELAXED);
	if (!quartzready())
		return "QuartzCore symbols or instructions did not match";
	for (i = 0; i < LEN(sites); i++)
		if (!hooked(&sites[i]) &&
		    memcmp(at(sites[i].routine->address), sites[i].routine->words,
		           sizeof(sites[i].routine->words)))
			return "QuartzCore hook instructions changed after resolution";
	if (*at(capturescale) != capturescaleword && !captured())
		return "QuartzCore capture scale changed after resolution";
	flush = (Flush)quartzfunction(arrayflush);
	stop = (Flush)quartzfunction(stopencoders);
	floatvalue = (FloatKey)quartzfunction(floatkey);
	newsurface = (CreateSurface)quartzfunction(createsurface);
	releasesurfaceto = (ReleaseSurface)quartzfunction(releasesurface);
	boundsof = (ShapeBounds)quartzfunction(shapebounds);
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) == MAK4_KAWASE_OFF) {
		renders = surfaces = marked = blurred = fallbacks = 0;
		gpublurs = levelsets = grown = dropped = 0;
		gpunanos = 0;
		copiedtexels = fulltexels = 0;
		partialcopies = 0;
		memset(&last, 0, sizeof(last));
		pthread_mutex_lock(&callerslock);
		ncallers = 0;
		pthread_mutex_unlock(&callerslock);
		pthread_mutex_lock(&recentlock);
		nrecent = 0;
		pthread_mutex_unlock(&recentlock);
		pthread_mutex_lock(&callslock);
		ncalls = 0;
		pthread_mutex_unlock(&callslock);
	}
	for (i = 0; i < LEN(sites); i++)
		if ((error = continuation(&sites[i])))
			return error;
	__atomic_store_n(&mode, m, __ATOMIC_RELAXED);
	for (i = 0; i < LEN(sites); i++)
		if (!hooked(&sites[i])) {
			stub(&sites[i], words);
			patch(at(sites[i].routine->address), words, 4);
		}
	/* Passive leaves rendering as it is: Apple's capture scales included.
	 */
	if (m == MAK4_KAWASE_ACTIVE && !captured())
		patch(at(capturescale), &devicescaleword, 1);
	if (m != MAK4_KAWASE_ACTIVE && captured())
		patch(at(capturescale), &capturescaleword, 1);
	mak4_kawase_report(out);
	return NULL;
}

const char *
mak4_kawase_remove(Mak4KawasePatch patch, FILE *out)
{
	size_t i;

	if (quartzready()) {
		if (captured())
			patch(at(capturescale), &capturescaleword, 1);
		for (i = 0; i < LEN(sites); i++)
			if (hooked(&sites[i]))
				patch(at(sites[i].routine->address),
				      sites[i].routine->words, 4);
	}
	__atomic_store_n(&mode, MAK4_KAWASE_OFF, __ATOMIC_RELAXED);
	mak4_kawase_report(out);
	return NULL;
}

void
mak4_kawase_destroy(void)
{
	struct Local *next;
	size_t i;
	int k;

	for (i = 0; i < nlevels; i++) {
		for (k = 0; k <= levelcache[i].iterations; k++)
			release(levelcache[i].textures[k]);
		release((id)(void *)levelcache[i].capture.source);
	}
	nlevels = 0;
	for (i = 0; i < npipelines; i++) {
		release(pipelines[i].down);
		release(pipelines[i].up);
		release(pipelines[i].last);
		release(pipelines[i].copy);
	}
	npipelines = 0;
	for (i = 0; i < ntimers; i++)
		release(timers[i].samples);
	ntimers = 0;
	for (i = 0; i < nnoises; i++)
		release(noises[i].texture);
	nnoises = 0;
	if (localonce)
		pthread_key_delete(localkey);
	while (locals) {
		next = locals->next;
		free(locals);
		locals = next;
	}
}
