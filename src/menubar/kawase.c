/*
 * KWin's blur (plugins/blur, 6.8.2) for every blurred backdrop, inside
 * QuartzCore's own renderer (WindowServer / runtime.cpp).
 * C + pthread TLS + objc_msgSend only: zero Objective-C metadata or TLS
 * sections so dyld can unload a retired runtime.
 *
 * On 26B131 emit_filter and GaussianBlurFilter::render take Surface **
 * and an in/out scale pointer; Context::blur_surface delegates to BlurState.
 * Hooked entries run inside mak4_calls() so unload drains active calls.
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
enum {
	MTLPixelFormatR8Unorm = 10,
	MTLPixelFormatRG11B10Float = 92,
	MTLPixelFormatRGB9E5Float = 93,
	MTLPixelFormatRGBA16Float = 115,
	MTLPixelFormatRGBA32Float = 125,
	MTLTextureUsageShaderRead = 1,
	MTLTextureUsageRenderTarget = 4,
	MTLStorageModePrivate = 2,
	MTLLoadActionDontCare = 0,
	MTLLoadActionLoad = 1,
	MTLStoreActionStore = 1,
	MTLPrimitiveTypeTriangle = 3,
	MTLGPUFamilyApple3 = 1003
};

struct Routine {
	uintptr_t address;
	uint32_t words[4];
};
static struct Routine render = {
	0, { 0xd503237f, 0xd104c3ff, 0x6d0c2beb, 0x6d0d23e9 }
};
static struct Routine blursurface = {
	0, { 0xd503237f, 0x6dbd23e9, 0xa9014ff4, 0xa9027bfd }
};
static struct Routine emitfilter = {
	0, { 0xd503237f, 0xd105c3ff, 0x6d1023e9, 0xa9116ffc }
};
static struct Routine dod = {
	0, { 0xd503237f, 0xd10203ff, 0x6d0323e9, 0xa9045ff8 }
};

static uintptr_t arrayflush, stopencoders, floatkey, createsurface;
static uintptr_t releasesurface, shapebounds, metalcontextvtable,
	gaussianvtable;
static uintptr_t backdropreturn, applyreturn, groupreturn, renderreturn,
	damagereturn, capturescale;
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
#define MAX_LEVELS 8

typedef void (*Flush)(void *);
typedef double (*FloatKey)(void *, unsigned, double);
typedef void *(*CreateSurface)(void *, int, const int *, uint32_t,
                               CFStringRef);
typedef void (*ReleaseSurface)(void *, void *);
typedef void (*ShapeBounds)(uint64_t, int *);

static int mode, settingstrength = 15, settingsaturation = 1000;
static int settingnoise = 5, settingcontrast = 1000, settingintensity = 1000;
static unsigned renders, surfaces, marked, blurred, fallbacks, levelsets,
	grown, dropped, partialcopies;
static uint64_t copiedtexels, fulltexels;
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
static Flush flush, stop;
static FloatKey floatvalue;
static CreateSurface newsurface;
static ReleaseSurface releasesurfaceto;
static ShapeBounds boundsof;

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
	int strength, width, height, logicalwidth, logicalheight, matrixed,
		noise;
	double ratio;
	unsigned long format, blurformat;
};
static struct Last last;

struct Call {
	const char *result, *leading;
	int texture[2], bounds[4], dest[4], desttexture[2], out[3], clip[4];
	double ratio, device;
	float radius[2], offset[2], s0, s1;
	uint32_t flags;
};
static pthread_mutex_t callslock = PTHREAD_MUTEX_INITIALIZER;
static struct Call calls[128];
static size_t ncalls, nextcall;

struct Recent {
	int width, height, kwin;
	double ratio, device;
	unsigned count;
};
static pthread_mutex_t recentlock = PTHREAD_MUTEX_INITIALIZER;
static struct Recent recent[8];
static size_t nrecent;

static uint64_t backdropfilters[32];
static unsigned backdropnext;

struct Mark {
	void *surface;
	double radius;
	uint64_t head, layer;
};
struct Result {
	void *context, *surface;
};
struct Grow {
	double *rect, from[4];
};
struct Local {
	struct Local *next;
	const char *refused, *leading;
	int composed[4], backdropblur, colourled;
	uint64_t backdrophead, backdroplayer;
	struct Mak4FilterChain filterchain;
	struct Mark pending;
	unsigned char params[PARAMS_SIZE];
	struct Result result;
	struct Grow growing;
};

static unsigned
bump(unsigned *c)
{
	return __atomic_add_fetch(c, 1, __ATOMIC_RELAXED);
}
static unsigned
load(const unsigned *c)
{
	return __atomic_load_n(c, __ATOMIC_RELAXED);
}
static int
setting(const int *v)
{
	return __atomic_load_n(v, __ATOMIC_RELAXED);
}

static pthread_key_t localkey;
static dispatch_once_t localonce;
static struct Local *locals;
static pthread_mutex_t locallock = PTHREAD_MUTEX_INITIALIZER;

static void
makekey(void *ctx)
{
	(void)ctx;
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

static struct {
	SEL alloc, init, retain, release, width, height, pixelformat, device;
	SEL commandqueue, newlibrary, newfunction, vertexfunction,
		fragmentfunction;
	SEL colorattachments, subscript, setpixelformat, newpipeline,
		setstoragemode;
	SEL texturedescriptor, setusage, newtexture, replaceregion,
		addcompleted;
	SEL passdescriptor, settexture, setloadaction, setstoreaction, encoder;
	SEL setpipeline, setviewport, setvertexbytes, setfragmentbytes;
	SEL setfragmenttexture, draw, endencoding, supportsfamily, status;
} sel;
static dispatch_once_t selonce;

static void
registerselectors(void *unused)
{
	static const struct {
		SEL *dst;
		const char *name;
	} map[] = {
		{ &sel.alloc, "alloc" },
		{ &sel.init, "init" },
		{ &sel.retain, "retain" },
		{ &sel.release, "release" },
		{ &sel.width, "width" },
		{ &sel.height, "height" },
		{ &sel.pixelformat, "pixelFormat" },
		{ &sel.device, "device" },
		{ &sel.commandqueue, "commandQueue" },
		{ &sel.newlibrary, "newLibraryWithSource:options:error:" },
		{ &sel.newfunction, "newFunctionWithName:" },
		{ &sel.vertexfunction, "setVertexFunction:" },
		{ &sel.fragmentfunction, "setFragmentFunction:" },
		{ &sel.colorattachments, "colorAttachments" },
		{ &sel.subscript, "objectAtIndexedSubscript:" },
		{ &sel.setpixelformat, "setPixelFormat:" },
		{ &sel.newpipeline,
		  "newRenderPipelineStateWithDescriptor:error:" },
		{ &sel.setstoragemode, "setStorageMode:" },
		{ &sel.texturedescriptor, "texture2DDescriptorWithPixelFormat:"
		                          "width:height:mipmapped:" },
		{ &sel.setusage, "setUsage:" },
		{ &sel.newtexture, "newTextureWithDescriptor:" },
		{ &sel.replaceregion,
		  "replaceRegion:mipmapLevel:withBytes:bytesPerRow:" },
		{ &sel.addcompleted, "addCompletedHandler:" },
		{ &sel.passdescriptor, "renderPassDescriptor" },
		{ &sel.settexture, "setTexture:" },
		{ &sel.setloadaction, "setLoadAction:" },
		{ &sel.setstoreaction, "setStoreAction:" },
		{ &sel.encoder, "renderCommandEncoderWithDescriptor:" },
		{ &sel.setpipeline, "setRenderPipelineState:" },
		{ &sel.setviewport, "setViewport:" },
		{ &sel.setvertexbytes, "setVertexBytes:length:atIndex:" },
		{ &sel.setfragmentbytes, "setFragmentBytes:length:atIndex:" },
		{ &sel.setfragmenttexture, "setFragmentTexture:atIndex:" },
		{ &sel.draw, "drawPrimitives:vertexStart:vertexCount:" },
		{ &sel.endencoding, "endEncoding" },
		{ &sel.supportsfamily, "supportsFamily:" },
		{ &sel.status, "status" },
	};
	(void)unused;
	for (size_t i = 0; i < LEN(map); i++)
		*map[i].dst = sel_registerName(map[i].name);
}

static id
get(id o, SEL s)
{
	return ((id (*)(id, SEL))objc_msgSend)(o, s);
}
static NSUInteger
number(id o, SEL s)
{
	return ((NSUInteger (*)(id, SEL))objc_msgSend)(o, s);
}
static id
with(id o, SEL s, id v)
{
	return ((id (*)(id, SEL, id))objc_msgSend)(o, s, v);
}
static void
put(id o, SEL s, id v)
{
	((void (*)(id, SEL, id))objc_msgSend)(o, s, v);
}
static void
putnumber(id o, SEL s, NSUInteger v)
{
	((void (*)(id, SEL, NSUInteger))objc_msgSend)(o, s, v);
}
static id
item(id o, SEL s, NSUInteger idx)
{
	return ((id (*)(id, SEL, NSUInteger))objc_msgSend)(o, s, idx);
}
static void
release(id o)
{
	if (o)
		((void (*)(id, SEL))objc_msgSend)(o, sel.release);
}
static id
fresh(const char *cls)
{
	return get(get((id)objc_getClass(cls), sel.alloc), sel.init);
}
static id
string(const char *t)
{
	return (id)CFStringCreateWithCString(NULL, t, kCFStringEncodingUTF8);
}
static uint64_t
field(const void *base, size_t off)
{
	uint64_t v;
	memcpy(&v, (const char *)base + off, sizeof(v));
	return v;
}
static void *
fptr(const void *base, size_t off)
{
	return (void *)field(base, off);
}
static id
fobj(const void *base, size_t off)
{
	return (id)fptr(base, off);
}
static void
texdims(id t, int out[2])
{
	out[0] = (int)number(t, sel.width);
	out[1] = (int)number(t, sel.height);
}

struct QuartzSymbol {
	const char *name;
	uintptr_t start, end;
};
enum {
	Q_RENDER,
	Q_BLUR,
	Q_EMIT,
	Q_DOD,
	Q_FLUSH,
	Q_STOP,
	Q_FLOAT,
	Q_CREATE,
	Q_RELEASE,
	Q_BOUNDS,
	Q_METAL,
	Q_GAUSSIAN,
	Q_VISIT,
	Q_APPLY,
	Q_GROUP,
	Q_DAMAGE,
	Q_APPLY_DOD,
	Q_CAPTURE
};

static uint32_t *
at(uintptr_t addr)
{
	return (uint32_t *)addr;
}

static uintptr_t
callreturn(const struct QuartzSymbol *s, uintptr_t target)
{
	uintptr_t p, result = 0;
	for (p = s->start; p < s->end; p += 4) {
		uint32_t word = *at(p);
		if ((word & 0xfc000000u) == 0x94000000u) {
			uint64_t imm = word & 0x03ffffffu;
			uint64_t sign = 1ULL << 25;
			int64_t disp = (int64_t)((imm ^ sign) - sign) * 4;
			if ((uintptr_t)((int64_t)p + disp) == target) {
				if (result)
					return 0;
				result = p + 4;
			}
		}
	}
	return result;
}

static uintptr_t
rendercall(const struct QuartzSymbol *s)
{
	uintptr_t p, result = 0;
	/* Authenticated call through Filter's vtable slot +0x68. */
	for (p = s->start + 4; p < s->end; p += 4)
		if (at(p)[-1] == 0xf2e67f10 && *at(p) == 0xd73f0910) {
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
	for (p = at(s->start); p + 2 < at(s->end); p++) {
		if ((p[0] & 0xffc00000) != 0xbd400000 ||
		    (p[1] & 0xffffffe0) != 0x1e2e1000)
			continue;
		if (p[2] == (0x1e207800 | ((p[1] & 31) << 16) |
		             ((p[0] & 31) << 5) | (p[0] & 31))) {
			if (result)
				return 0;
			result = (uintptr_t)p;
		}
	}
	return result;
}

static int
filecontains(const struct segment_command_64 *s, uint32_t offset,
             uint64_t size)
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
	return (uintptr_t)ptrauth_strip(
		       *entry, ptrauth_key_function_pointer) == target;
}

static void
resolvequartz(void *unused)
{
	struct QuartzSymbol q[] = {
		[Q_RENDER] = { .name = "__"
		                       "ZNK2CA3OGL18GaussianBlurFilter6renderE"
		                       "PKNS_6Render6FilterEPKNS0_5LayerERNS0_"
		                       "7ContextEfPPNS0_7SurfaceEPfS8_bPKNS_"
		                       "11ColorMatrixEPKNS_5ShapeESK_SE_SD_" },
		[Q_BLUR] = { .name = "__ZN2CA3OGL7Context12blur_surfaceEfPNS0_"
		                     "7SurfaceEfRKNS1_10BlurParamsEPfPK10__"
		                     "CFString" },
		[Q_EMIT] = { .name = "__ZN2CA3OGL11emit_filterERNS0_"
		                     "8RendererERKNS0_6FilterERKNS0_"
		                     "5LayerEfPPNS0_7SurfaceEPfPS7_bPKNS_"
		                     "5ShapeESG_SC_SB_" },
		[Q_DOD] = { .name = "__ZNK2CA3OGL10BlurFilter3DODEPKNS_"
		                    "6Render6FilterEPKNS2_5LayerERNS_4RectE" },
		[Q_FLUSH] = { .name = "__ZN2CA3OGL7Context11array_flushEv" },
		[Q_STOP] = { .name = "__ZN2CA3OGL12MetalContext13stop_"
		                     "encodersEv" },
		[Q_FLOAT] = { .name = "__ZNK2CA6Render13KeyValueArray13get_"
		                      "float_keyEjd" },
		[Q_CREATE] = { .name = "__ZN2CA3OGL7Context14create_"
		                       "surfaceEiRKNS_6BoundsEjPK10__"
		                       "CFString" },
		[Q_RELEASE] = { .name = "__ZN2CA3OGL7Context15release_"
		                        "surfaceEPNS0_7SurfaceE" },
		[Q_BOUNDS] = { .name = "__ZNK2CA5Shape10get_boundsERNS_"
		                       "6BoundsE" },
		[Q_METAL] = { .name = "__ZTVN2CA3OGL12MetalContextE" },
		[Q_GAUSSIAN] = { .name = "__"
		                         "ZTVN2CA3OGL18GaussianBlurFilterE" },
		[Q_VISIT] = { .name = "__ZZN2CA3OGL15render_subclassERNS0_"
		                      "8RendererEPKNS0_"
		                      "5LayerEENK7visitor14visit_"
		                      "subclassEPKNS_"
		                      "6Render13BackdropLayerE" },
		[Q_APPLY] = { .name = "__ZN2CA3OGL10FilterNode5applyEfPPNS0_"
		                      "7SurfaceEPf" },
		[Q_GROUP] = { .name = "__ZN2CA3OGL12_GLOBAL__N_115filter_"
		                      "backdropERNS0_8RendererEPKNS0_"
		                      "5LayerEPKNS_"
		                      "6Render13BackdropLayerEPNS7_"
		                      "13BackdropGroupEPNS0_"
		                      "14BackdropBufferEPKNS_5ShapeESH_SH_"
		                      "RKNS_6BoundsEb" },
		[Q_DAMAGE] = { .name = "__"
		                       "ZN2CA6Render7Updater8FilterOp12apply_"
		                       "filterERNS_4RectEb" },
		[Q_APPLY_DOD] = { .name = "__ZNK2CA6Render6Filter9apply_"
		                          "dodEPKNS0_5LayerERNS_4RectE" },
		[Q_CAPTURE] = { .name = "__ZN2CA3OGL16capture_backdropERNS0_"
		                        "8RendererEPKNS0_5LayerE" }
	};
	struct Routine *hooks[] = { &render, &blursurface, &emitfilter, &dod };
	const struct mach_header_64 *h;
	const struct load_command *lc;
	const struct segment_command_64 *seg, *link = NULL;
	const struct symtab_command *sym = NULL;
	const struct section_64 *sec, *text = NULL, *auth = NULL;
	const struct nlist_64 *n;
	const char *name, *strings, *end;
	uintptr_t base, slide = 0, p;
	uint32_t i, j, off;
	size_t k;
	Dl_info info;
	void *anchor;

	(void)unused;
	anchor = ptrauth_strip(dlsym(RTLD_DEFAULT, "CACurrentMediaTime"),
	                       ptrauth_key_function_pointer);
	if (!anchor || !dladdr(anchor, &info) || !info.dli_fname ||
	    !strstr(info.dli_fname, "/QuartzCore.framework/") ||
	    strcmp(strrchr(info.dli_fname, '/'), "/QuartzCore"))
		return;
	h = info.dli_fbase;
	if (!h || h->magic != MH_MAGIC_64 || h->cputype != CPU_TYPE_ARM64)
		return;
	lc = (const void *)(h + 1);
	end = (const char *)lc + h->sizeofcmds;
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
			if (seg->nsects >
			    (lc->cmdsize - sizeof(*seg)) / sizeof(*sec))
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
	    !filecontains(link, sym->symoff,
	                  (uint64_t)sym->nsyms * sizeof(*n)) ||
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
	for (i = 0; i < sym->nsyms; i++) {
		if ((n[i].n_type & (N_STAB | N_TYPE)) != N_SECT)
			continue;
		p = n[i].n_value + slide;
		for (k = 0; k < LEN(q); k++)
			if (p > q[k].start && p < q[k].end)
				q[k].end = p;
	}
	static const struct {
		size_t qv, slot, qt;
	} vchecks[] = {
		{ Q_METAL, METAL_CREATE_SURFACE, Q_CREATE },
		{ Q_METAL, METAL_BLUR_SURFACE, Q_BLUR },
		{ Q_GAUSSIAN, GAUSSIAN_DOD, Q_DOD },
		{ Q_GAUSSIAN, GAUSSIAN_RENDER, Q_RENDER },
	};
	static const struct {
		uintptr_t *dst;
		size_t from, to;
	} rchecks[] = {
		{ &backdropreturn, Q_VISIT, Q_EMIT },
		{ &applyreturn, Q_APPLY, Q_EMIT },
		{ &groupreturn, Q_GROUP, Q_EMIT },
		{ &damagereturn, Q_DAMAGE, Q_APPLY_DOD },
	};
	for (k = 0; k < LEN(hooks); k++)
		if (q[k].end - q[k].start < sizeof(hooks[k]->words) ||
		    memcmp(at(q[k].start), hooks[k]->words,
		           sizeof(hooks[k]->words)))
			return;
	for (k = 0; k < LEN(vchecks); k++)
		if (!vtableentry(&q[vchecks[k].qv], vchecks[k].slot,
		                 q[vchecks[k].qt].start))
			return;
	for (k = 0; k < LEN(rchecks); k++)
		if (!(*rchecks[k].dst = callreturn(&q[rchecks[k].from],
		                                   q[rchecks[k].to].start)))
			return;
	if (!(renderreturn = rendercall(&q[Q_EMIT])) ||
	    !(capturescale = scaleload(&q[Q_CAPTURE])))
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
quartzfunction(uintptr_t addr)
{
	return ptrauth_sign_unauthenticated((void *)addr,
	                                    ptrauth_key_function_pointer, 0);
}

/* initBlurStrengthValues: 15 strengths spread over four downsample levels. */
static int
strength(int value, double *offset)
{
	static const double offsets[4][2] = {
		{ 1, 2 }, { 2, 3 }, { 2, 5 }, { 3, 8 }
	};
	double total = 0;
	int remaining = 15, index = 0, i, j, n;

	for (i = 0; i < 4; i++)
		total += offsets[i][1] - offsets[i][0];
	for (i = 0; i < 4; i++) {
		n = (int)ceil((offsets[i][1] - offsets[i][0]) / total * 15);
		remaining -= n;
		if (remaining < 0)
			n += remaining;
		for (j = 1; j <= n; j++)
			if (++index == value) {
				if (offset)
					*offset = offsets[i][0] +
					          (offsets[i][1] -
					           offsets[i][0]) /
					                  n * j;
				return i + 1;
			}
	}
	if (offset)
		*offset = 0;
	return 0;
}

static const char shaders[] =
	"#include <metal_stdlib>\nusing namespace metal;\n"
	"struct V { float4 position [[position]]; float2 uv; };\n"
	"struct R { float2 origin; float2 size; };\n"
	"vertex V fill(uint id [[vertex_id]], constant R &r [[buffer(0)]]) {\n"
	" float2 p = float2((id << 1) & 2, id & 2);\n"
	" return { float4(p * 2 - 1, 0, 1), r.origin + float2(p.x, 1 - p.y) * "
	"r.size };\n}\n"
	"struct U { float2 halfpixel; float offset; float2 lo; float2 hi; };\n"
	"struct C { float4x4 matrix; float4 bias; float2 lo; float2 hi; int2 "
	"origin; uint matrixed; uint noise; uint normalized; };\n"
	"float4 at(texture2d<float> t, float2 uv, constant U &u) {\n"
	" constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
	" return t.sample(s, clamp(uv, u.lo, u.hi));\n}\n"
	"fragment float4 down(V in [[stage_in]], texture2d<float> t "
	"[[texture(0)]], constant U &u [[buffer(0)]]) {\n"
	" float2 h = u.halfpixel * u.offset;\n"
	" float4 sum = at(t, in.uv, u) * 4;\n"
	" sum += at(t, in.uv - h, u) + at(t, in.uv + h, u);\n"
	" sum += at(t, in.uv + float2(h.x, -h.y), u) + at(t, in.uv - "
	"float2(h.x, -h.y), u);\n"
	" return sum / 8;\n}\n"
	"float4 upsample(float2 uv, texture2d<float> t, constant U &u) {\n"
	" float2 h = u.halfpixel * u.offset;\n"
	" float4 sum = at(t, uv + float2(-h.x * 2, 0), u);\n"
	" sum += at(t, uv + float2(-h.x, h.y), u) * 2;\n"
	" sum += at(t, uv + float2(0, h.y * 2), u);\n"
	" sum += at(t, uv + float2(h.x, h.y), u) * 2;\n"
	" sum += at(t, uv + float2(h.x * 2, 0), u);\n"
	" sum += at(t, uv + float2(h.x, -h.y), u) * 2;\n"
	" sum += at(t, uv + float2(0, -h.y * 2), u);\n"
	" sum += at(t, uv + float2(-h.x, -h.y), u) * 2;\n"
	" return sum / 12;\n}\n"
	"fragment float4 up(V in [[stage_in]], texture2d<float> t "
	"[[texture(0)]], constant U &u [[buffer(0)]]) { return "
	"upsample(in.uv, t, u); }\n"
	"fragment float4 last(V in [[stage_in]], texture2d<float> t "
	"[[texture(0)]], texture2d<float> noise [[texture(1)]], constant U &u "
	"[[buffer(0)]], constant C &c [[buffer(1)]]) {\n"
	" float4 p = upsample(in.uv, t, u);\n"
	" if (c.matrixed) p = c.matrix * p + c.bias;\n"
	" if (c.noise) {\n  if (c.normalized) p = saturate(p);\n"
	"  int2 f = int2(floor(in.position.xy)) + c.origin;\n"
	"  p.rgb += noise.read(uint2(f & 255)).r;\n }\n return p;\n}\n"
	"fragment float4 copy(V in [[stage_in]], texture2d<float> t "
	"[[texture(0)]], constant C &c [[buffer(1)]]) {\n"
	" constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
	" return t.sample(s, clamp(in.uv, c.lo, c.hi));\n}\n";

struct Colour {
	float matrix[16], bias[4], lo[2], hi[2];
	int32_t origin[2];
	uint32_t matrixed, noise, normalized, pad[3];
};
typedef char colourlayout[sizeof(struct Colour) == 128 ? 1 : -1];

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
newtex(id device, NSUInteger fmt, NSUInteger w, NSUInteger h, NSUInteger usage,
       int priv)
{
	id d = ((id (*)(id, SEL, NSUInteger, NSUInteger, NSUInteger,
	                int))objc_msgSend)(
		(id)objc_getClass("MTLTextureDescriptor"),
		sel.texturedescriptor, fmt, w, h, 0);
	putnumber(d, sel.setusage, usage);
	if (priv)
		putnumber(d, sel.setstoragemode, MTLStorageModePrivate);
	return with(device, sel.newtexture, d);
}

static id
pipeline(id device, id library, NSUInteger format, const char *fragment)
{
	id d = fresh("MTLRenderPipelineDescriptor"), n1 = string("fill"),
	   n2 = string(fragment), v, f, s;
	v = with(library, sel.newfunction, n1);
	f = with(library, sel.newfunction, n2);
	if (n1)
		CFRelease((CFTypeRef)n1);
	if (n2)
		CFRelease((CFTypeRef)n2);
	put(d, sel.vertexfunction, v);
	put(d, sel.fragmentfunction, f);
	release(v);
	release(f);
	putnumber(item(get(d, sel.colorattachments), sel.subscript, 0),
	          sel.setpixelformat, format);
	s = ((id (*)(id, SEL, id, id *))objc_msgSend)(device, sel.newpipeline,
	                                              d, NULL);
	release(d);
	return s;
}

static const struct Pipelines *
pipelinesfor(id device, NSUInteger format)
{
	struct Pipelines *p = NULL;
	id source, library;
	pthread_mutex_lock(&pipelinelock);
	for (size_t i = 0; i < npipelines; i++)
		if (pipelines[i].device == device &&
		    pipelines[i].format == format)
			p = &pipelines[i];
	if (p || npipelines == LEN(pipelines)) {
		pthread_mutex_unlock(&pipelinelock);
		return p && !p->failed ? p : NULL;
	}
	p = &pipelines[npipelines++];
	*p = (struct Pipelines){ .device = device,
	                         .format = format,
	                         .failed = 1 };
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

struct Rand {
	uint32_t x[34];
	unsigned n;
};

static void
seed(struct Rand *r, unsigned value)
{
	uint32_t all[344];
	int32_t word = (int32_t)(value ? value : 1);
	all[0] = (uint32_t)word;
	for (int i = 1; i < 31; i++) {
		if ((word = 16807 * (word % 127773) - 2836 * (word / 127773)) <
		    0)
			word += 2147483647;
		all[i] = (uint32_t)word;
	}
	for (int i = 31; i < 34; i++)
		all[i] = all[i - 31];
	for (int i = 34; i < 344; i++)
		all[i] = all[i - 31] + all[i - 3];
	memcpy(r->x, all + 344 - 34, sizeof(r->x));
	r->n = 344;
}

static int
next(struct Rand *r)
{
	uint32_t v = r->x[(r->n - 31) % 34] + r->x[(r->n - 3) % 34];
	r->x[r->n++ % 34] = v;
	return (int)(v >> 1);
}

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
	pthread_mutex_lock(&pipelinelock);
	for (size_t i = 0; i < nnoises; i++)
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
		for (size_t i = 0; i < sizeof(values); i++)
			values[i] = (uint8_t)(next(&r) % value);
	}
	if ((found->texture = newtex(device, MTLPixelFormatR8Unorm, 256, 256,
	                             MTLTextureUsageShaderRead, 0)))
		((void (*)(id, SEL, MTLRegion, NSUInteger, const void *,
		           NSUInteger))objc_msgSend)(
			found->texture, sel.replaceregion,
			(MTLRegion){ { 0, 0, 0 }, { 256, 256, 1 } }, 0, values,
			256);
	pthread_mutex_unlock(&pipelinelock);
	return found->texture;
}

static int
levelsize(int n, int i)
{
	int v = i ? (int)lround(n / (double)(1 << i)) : n;
	return v < 1 ? 1 : v;
}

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
cleantexset(struct Levels *set, int count)
{
	int i;

	for (i = 0; i <= count; i++)
		release(set->textures[i]);
	release((id)(void *)set->capture.source);
}

static void
dropset(struct Levels *set)
{
	cleantexset(set, set->iterations);
	free(set);
}

static int
levelsfor(id buffer, NSUInteger format, int width, int height, int iterations,
          id out[MAX_LEVELS + 1], const struct Capture *capture, int *kept)
{
	struct Levels set, *evicted;
	size_t i, oldest = (size_t)-1, onqueue = 0;
	void *queue = (void *)get(buffer, sel.commandqueue);
	id dev = get(buffer, sel.device), previous;
	int k;

	if (iterations > MAX_LEVELS)
		return 0;
	pthread_mutex_lock(&levelslock);
	for (i = 0; i < nlevels; i++) {
		struct Levels *l = &levelcache[i];
		if (l->queue == queue && l->format == format &&
		    l->width == width && l->height == height &&
		    l->iterations == iterations) {
			set = *l;
			*kept = capture->layer &&
			        !memcmp(&set.capture, capture,
			                sizeof(*capture));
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
						dispatch_group_leave(
							mak4_calls());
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
	for (k = 0; k <= iterations; k++)
		if (!(set.textures[k] =
		              newtex(dev, format, (NSUInteger)(width >> k),
		                     (NSUInteger)(height >> k),
		                     MTLTextureUsageShaderRead |
		                             MTLTextureUsageRenderTarget,
		                     1))) {
			cleantexset(&set, k - 1);
			pthread_mutex_unlock(&levelslock);
			return 0;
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
	if ((onqueue >= 16 || nlevels == LEN(levelcache)) &&
	    oldest != (size_t)-1) {
		if (!(evicted = malloc(sizeof(*evicted)))) {
			cleantexset(&set, iterations);
			pthread_mutex_unlock(&levelslock);
			return 0;
		}
		*evicted = levelcache[oldest];
		dispatch_group_enter(mak4_calls());
		put(
			buffer, sel.addcompleted, (id) ^ (id done) {
				(void)done;
				dropset(evicted);
				dispatch_group_leave(mak4_calls());
			});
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

static void
setbytes(id e, SEL s, const void *p, NSUInteger n, NSUInteger idx)
{
	((void (*)(id, SEL, const void *, NSUInteger,
	           NSUInteger))objc_msgSend)(e, s, p, n, idx);
}

static int
bufferready(id buffer)
{
	Ivar iv;

	if (!buffer || number(buffer, sel.status) > 1)
		return 0;
	iv = class_getInstanceVariable(object_getClass(buffer),
	                               "_currentCommandEncoder");
	return !iv || !object_getIvar(buffer, iv);
}

static void
pass(id buffer, id state, id from, const float uv[4], MTLSize used, id to,
     MTLRegion torect, double offset, const struct Colour *colour, id noise,
     int preserve)
{
	struct {
		float x, y, offset, pad, lo[2], hi[2];
	} u;
	id rp = get((id)objc_getClass("MTLRenderPassDescriptor"),
	            sel.passdescriptor);
	id attachment = item(get(rp, sel.colorattachments), sel.subscript, 0),
	   e;
	float fw = (float)number(from, sel.width),
	      fh = (float)number(from, sel.height);

	put(attachment, sel.settexture, to);
	putnumber(attachment, sel.setloadaction,
	          preserve ? MTLLoadActionLoad : MTLLoadActionDontCare);
	putnumber(attachment, sel.setstoreaction, MTLStoreActionStore);
	e = with(buffer, sel.encoder, rp);
	put(e, sel.setpipeline, state);
	((void (*)(id, SEL, MTLViewport))objc_msgSend)(
		e, sel.setviewport,
		(MTLViewport){ (double)torect.origin.x,
		               (double)torect.origin.y,
		               (double)torect.size.width,
		               (double)torect.size.height, 0, 1 });
	setbytes(e, sel.setvertexbytes, uv, 4 * sizeof(*uv), 0);
	u.x = 0.5f / fw;
	u.y = 0.5f / fh;
	u.offset = (float)offset;
	u.pad = 0;
	u.lo[0] = u.x;
	u.lo[1] = u.y;
	u.hi[0] = (used.width - 0.5f) / fw;
	u.hi[1] = (used.height - 0.5f) / fh;
	setbytes(e, sel.setfragmentbytes, &u, sizeof(u), 0);
	if (colour)
		setbytes(e, sel.setfragmentbytes, colour, sizeof(*colour), 1);
	((void (*)(id, SEL, id, NSUInteger))objc_msgSend)(
		e, sel.setfragmenttexture, from, 0);
	if (noise)
		((void (*)(id, SEL, id, NSUInteger))objc_msgSend)(
			e, sel.setfragmenttexture, noise, 1);
	((void (*)(id, SEL, NSUInteger, NSUInteger, NSUInteger))objc_msgSend)(
		e, sel.draw, MTLPrimitiveTypeTriangle, 0, 3);
	((void (*)(id, SEL))objc_msgSend)(e, sel.endencoding);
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

static const char *
region(const int *b, const int *d, id source, double ratio, int clip[4],
       int logical[2])
{
	int dim[2], limit;

	texdims(source, dim);
	clip[0] = imax(b[0], d[0]);
	clip[1] = imax(b[1], d[1]);
	clip[2] = imin(imin(b[0] + b[2], d[0] + d[2]), b[0] + dim[0]);
	clip[3] = imin(imin(b[1] + b[3], d[1] + d[3]), b[1] + dim[1]);
	if (clip[2] <= clip[0] || clip[3] <= clip[1])
		return "outside destination";
	logical[0] = imax(1, (int)lround((clip[2] - clip[0]) / ratio));
	logical[1] = imax(1, (int)lround((clip[3] - clip[1]) / ratio));
	limit = ((int (*)(id, SEL, long))objc_msgSend)(get(source, sel.device),
	                                               sel.supportsfamily,
	                                               MTLGPUFamilyApple3) ?
	                16384 :
	                8192;
	return logical[0] + 63 > limit || logical[1] + 63 > limit ?
	               "past texture limit" :
	               NULL;
}

static int
ismetal(void *context)
{
	return context &&
	       (uintptr_t)ptrauth_strip(fptr(context, 0), ptrauth_key_asda) ==
	               metalcontextvtable;
}

static void *
blur(struct Local *l, void *context, void *surface, int value,
     int noisestrength, double ratio, const float *matrix, uint32_t flags,
     uint64_t layer)
{
	id source = fobj(surface, SURFACE_TEXTURE), buffer, target,
	   levels[MAX_LEVELS + 1];
	void *dest = fptr(context, CONTEXT_DESTINATION), *out;
	const int *b, *d;
	const struct Pipelines *p;
	struct Colour colour = { 0 };
	struct Capture capture;
	MTLSize sizes[MAX_LEVELS + 1];
	NSUInteger fmt;
	double offset;
	float r[4], part[4], copyrect[4], sw, sh;
	int iterations, clip[4], logical[2], x0, y0, x1, y1, w, h, lw, lh,
		sdim[2], tdim[2];
	int bounds[4], c[4], s[4], q[4], kept, partial, i, k, j, cx0, cy0, cx1,
		cy1;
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
	if (!(buffer = fobj(context, CONTEXT_COMMAND_BUFFER))) {
		l->refused = "no command buffer";
		return NULL;
	}
	bounds[0] = c[0] = x0;
	bounds[1] = c[1] = y0;
	bounds[2] = c[2] = w;
	bounds[3] = c[3] = h;
	out = newsurface(context, 1, bounds, flags, NULL);
	target = out ? fobj(out, SURFACE_TEXTURE) : nil;
	fmt = target ? number(target, sel.pixelformat) : 0;
	p = target ? pipelinesfor(get(source, sel.device), fmt) : NULL;
	capture = (struct Capture){ (uint64_t)source,
	                            layer,
	                            { b[0], b[1], b[2], b[3] },
	                            { clip[0], clip[1], clip[2], clip[3] },
	                            { lw, lh },
	                            ratio };
	if (target)
		texdims(target, tdim);
	if (!p || tdim[0] < w || tdim[1] < h ||
	    !levelsfor(buffer, fmt, (lw + 63) & ~63, (lh + 63) & ~63,
	               iterations, levels, &capture, &kept)) {
		if (out)
			releasesurfaceto(context, out);
		l->refused = "no blur surface";
		return NULL;
	}
	colour.matrixed = matrix != NULL;
	colour.noise = noisestrength > 0;
	colour.normalized = fmt != MTLPixelFormatRGBA16Float &&
	                    fmt != MTLPixelFormatRGBA32Float &&
	                    fmt != MTLPixelFormatRG11B10Float &&
	                    fmt != MTLPixelFormatRGB9E5Float;
	colour.origin[0] = x0;
	colour.origin[1] = y0;
	if (matrix)
		for (k = 0; k < 4; k++) {
			for (j = 0; j < 4; j++)
				colour.matrix[j * 4 + k] = matrix[k * 5 + j];
			colour.bias[k] = matrix[k * 5 + 4];
		}
	texdims(source, sdim);
	sw = (float)sdim[0];
	sh = (float)sdim[1];
	colour.lo[0] = (float)(x0 - b[0] + 0.5) / sw;
	colour.lo[1] = (float)(y0 - b[1] + 0.5) / sh;
	colour.hi[0] = (float)(x1 - b[0] - 0.5) / sw;
	colour.hi[1] = (float)(y1 - b[1] - 0.5) / sh;
	if ((gstate = field(context, CONTEXT_GSTATE)) &&
	    (shape = field((void *)gstate, 8))) {
		boundsof(shape, s);
		cx0 = imax(x0, s[0]);
		cy0 = imax(y0, s[1]);
		cx1 = imin(x1, s[0] + s[2]);
		cy1 = imin(y1, s[1] + s[3]);
		c[0] = cx1 <= cx0 || cy1 <= cy0 ? x0 : cx0;
		c[1] = cx1 <= cx0 || cy1 <= cy0 ? y0 : cy0;
		c[2] = imax(1, cx1 - cx0);
		c[3] = imax(1, cy1 - cy0);
	}
	flush(context);
	stop(context);
	buffer = fobj(context, CONTEXT_COMMAND_BUFFER);
	if (!bufferready(buffer)) {
		releasesurfaceto(context, out);
		l->refused = "busy command buffer";
		return NULL;
	}
	for (i = 0; i <= iterations; i++)
		sizes[i] = (MTLSize){ (NSUInteger)levelsize(lw, i),
		                      (NSUInteger)levelsize(lh, i), 1 };
	q[0] = q[1] = 0;
	q[2] = lw;
	q[3] = lh;
	if (kept) {
		memcpy(s, c, sizeof(s));
#ifdef MAK4_KAWASE_PROBE
		if (probedirty)
			memcpy(s, probedirty, sizeof(s));
#endif
		q[0] = imax(0, (int)floor((s[0] - x0) * (double)lw / w) - 1);
		q[1] = imax(0, (int)floor((s[1] - y0) * (double)lh / h) - 1);
		q[2] = imin(lw,
		            (int)ceil((s[0] + s[2] - x0) * (double)lw / w) +
		                    1);
		q[3] = imin(lh,
		            (int)ceil((s[1] + s[3] - y0) * (double)lh / h) +
		                    1);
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
#define CORNER(i) ((MTLRegion){ { 0, 0, 0 }, sizes[i] })
#define UV(i, r)                                                          \
        ((r)[0] = (r)[1] = 0,                                             \
         (r)[2] = (float)sizes[i].width / number(levels[i], sel.width),   \
         (r)[3] = (float)sizes[i].height / number(levels[i], sel.height), \
         (r))
	pass(buffer, p->copy, source, copyrect,
	     (MTLSize){ (NSUInteger)sw, (NSUInteger)sh, 1 }, levels[0],
	     (MTLRegion){ { (NSUInteger)q[0], (NSUInteger)q[1], 0 },
	                  { (NSUInteger)(q[2] - q[0]),
	                    (NSUInteger)(q[3] - q[1]), 1 } },
	     0, &colour, nil, partial);
	for (i = 0; i < iterations; i++)
		pass(buffer, p->down, levels[i], UV(i, r), sizes[i],
		     levels[i + 1], CORNER(i + 1), offset, NULL, nil, 0);
	for (i = iterations; i > 1; i--)
		pass(buffer, p->up, levels[i], UV(i, r), sizes[i],
		     levels[i - 1], CORNER(i - 1), offset, NULL, nil, 0);
	memcpy(l->composed, c, sizeof(l->composed));
	UV(1, r);
	part[0] = r[0] + r[2] * (c[0] - x0) / w;
	part[1] = r[1] + r[3] * (c[1] - y0) / h;
	part[2] = r[2] * c[2] / w;
	part[3] = r[3] * c[3] / h;
	pass(buffer, p->last, levels[1], part, sizes[1], target,
	     (MTLRegion){
		     { (NSUInteger)(c[0] - x0), (NSUInteger)(c[1] - y0), 0 },
		     { (NSUInteger)c[2], (NSUInteger)c[3], 1 } },
	     offset, &colour, noisefor(get(source, sel.device), noisestrength),
	     0);
#undef CORNER
#undef UV
	pthread_mutex_lock(&recentlock);
	last.width = w;
	last.height = h;
	last.logicalwidth = lw;
	last.logicalheight = lh;
	last.blurformat = fmt;
	last.matrixed = matrix != NULL;
	last.noise = noisestrength;
	pthread_mutex_unlock(&recentlock);
	return out;
}

static void
remember(int width, int height, double ratio, double device, int kwin)
{
	struct Recent *r = NULL;
	pthread_mutex_lock(&recentlock);
	for (size_t i = 0; i < nrecent; i++)
		if (recent[i].width == width && recent[i].height == height)
			r = &recent[i];
	if (!r) {
		if (nrecent == LEN(recent)) {
			memmove(recent, recent + 1,
			        (LEN(recent) - 1) * sizeof(*recent));
			nrecent--;
		}
		r = &recent[nrecent++];
		*r = (struct Recent){ .width = width, .height = height };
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
	for (size_t i = 0; i < LEN(backdropfilters); i++)
		if (__atomic_load_n(&backdropfilters[i], __ATOMIC_RELAXED) ==
		    filter)
			return 1;
	return 0;
}

static int
gaussian(uint64_t node)
{
	uint64_t filter = node ? field((void *)node, 0x10) : 0,
		 impl = filter ? field((void *)filter, 0x40) : 0;
	return impl &&
	       (uint64_t)ptrauth_strip((void *)field((void *)impl, 0),
	                               ptrauth_key_asda) == gaussianvtable;
}

static double
gstatescale(void *context)
{
	uint64_t gstate = context ? field(context, CONTEXT_GSTATE) : 0,
		 t = gstate ? field((void *)gstate, 0x18) : 0;
	return !t || ((*(uint8_t *)(t + 0x90) >> 4) & 1) ?
	               0 :
	               *(double *)(t + 0x80);
}

static int
fits(void *context, void *surface)
{
	id source;
	void *dest;
	double ratio;
	int clip[4], logical[2];
	if (!surface || !ismetal(context))
		return 0;
	source = fobj(surface, SURFACE_TEXTURE);
	dest = fptr(context, CONTEXT_DESTINATION);
	ratio = gstatescale(context);
	return source && dest && ratio > 0 && isfinite(ratio) &&
	       strength(setting(&settingstrength), NULL) &&
	       !region((const int *)((char *)surface + SURFACE_BOUNDS),
	               (const int *)((char *)dest + SURFACE_BOUNDS), source,
	               ratio, clip, logical);
}

static const float *
colourmatrix(float out[20])
{
	static const double l[3] = { 0.2126, 0.7152, 0.0722 };
	int c = setting(&settingcontrast), i = setting(&settingintensity);
	int s = setting(&settingsaturation);
	double cd, id, sd;
	int row, col;

	if (c == 1000 && i == 1000 && s == 1000)
		return NULL;
	cd = c / 1000.0;
	id = i / 1000.0;
	sd = s / 1000.0;
	memset(out, 0, 20 * sizeof(*out));
	for (row = 0; row < 3; row++) {
		for (col = 0; col < 3; col++)
			out[row * 5 + col] =
				(float)(id * cd *
				        ((1.0 - sd) * l[col] +
				         (row == col ? sd : 0.0)));
		out[row * 5 + 3] = (float)(id * (1.0 - cd) * 0.5);
	}
	out[18] = 1.0f;
	return out;
}

static void
record(const struct Call *c)
{
	pthread_mutex_lock(&callslock);
	calls[nextcall] = *c;
	nextcall = (nextcall + 1) % LEN(calls);
	if (ncalls < LEN(calls))
		ncalls++;
	pthread_mutex_unlock(&callslock);
}

__attribute__((used, visibility("hidden"))) void
mak4_kawase_render(uint64_t *regs)
{
	struct Local *l = local();
	void *filter, *keys,
		*surface = regs[4] ? fptr((void *)regs[4], 0) : NULL;
	int backdrop = l->backdropblur && regs[27] == renderreturn;

	dispatch_group_enter(mak4_calls());
	memset(&l->pending, 0, sizeof(l->pending));
	l->backdropblur = 0;
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) != MAK4_KAWASE_OFF &&
	    surface) {
		bump(&renders);
		if (backdrop && (filter = (void *)regs[1])) {
			keys = fptr(filter, 0x38);
			l->pending = (struct Mark){
				surface,
				keys ? floatvalue(keys, INPUT_RADIUS, 0) : 0,
				l->backdrophead, l->backdroplayer
			};
		}
	}
	dispatch_group_leave(mak4_calls());
}

__attribute__((used, visibility("hidden"))) void
mak4_kawase_blur(uint64_t *regs)
{
	struct Local *l = local();
	struct Mark mark = l->pending;
	struct Call call = { .leading = "none" };
	const float *radius;
	void *context, *out = NULL, *dest;
	id source, t;
	double ratio, device;
	float matrix[20], zero[2] = { 0, 0 };
	uint32_t extra, format, flags;
	int m = __atomic_load_n(&mode, __ATOMIC_RELAXED);

	dispatch_group_enter(mak4_calls());
	memset(&l->pending, 0, sizeof(l->pending));
	if (m != MAK4_KAWASE_OFF)
		bump(&surfaces);
	if (!mark.surface || mark.surface != (void *)regs[1] || !regs[2])
		return;
	bump(&marked);
	if (m != MAK4_KAWASE_ACTIVE || !ismetal(context = (void *)regs[0]))
		return;
	radius = (const float *)regs[2];
	ratio = radius[0] / mark.radius;
	device = gstatescale(context);
	source = fobj(mark.surface, SURFACE_TEXTURE);
	texdims(source, call.texture);
	call.ratio = ratio;
	pthread_mutex_lock(&recentlock);
	memset(&last, 0, sizeof(last));
	last.strength = setting(&settingstrength);
	last.width = call.texture[0];
	last.height = call.texture[1];
	last.ratio = ratio;
	last.format = number(source, sel.pixelformat);
	pthread_mutex_unlock(&recentlock);
	call.device = device;
	call.radius[0] = radius[0];
	call.radius[1] = radius[1];
	memcpy(call.bounds, (char *)mark.surface + SURFACE_BOUNDS, 16);
	if ((dest = fptr(context, CONTEXT_DESTINATION))) {
		memcpy(call.dest, (char *)dest + SURFACE_BOUNDS, 16);
		if ((t = fobj(dest, SURFACE_TEXTURE)))
			texdims(t, call.desttexture);
	}
	l->refused = radius[0] != radius[1] ? "anisotropic radius" :
	             !(device > 0)          ? "no uniform scale" :
	             fabs(ratio - device) > 1e-3 * device ?
	                             "capture below device scale" :
	                             NULL;
	memcpy(l->params, (const void *)regs[2], PARAMS_SIZE);
	memcpy(&extra, l->params + BLUR_SURFACE_FLAGS, 4);
	memcpy(&format, (char *)mark.surface + SURFACE_FLAGS, 4);
	flags = ((uint32_t)(l->params[BLUR_FLAGS] & 4) << 15 ^ 0x20000) |
	        extra | (format & 0x30);
	if (!l->refused) {
		void *pool = objc_autoreleasePoolPush();
		out = blur(l, context, mark.surface, last.strength,
		           setting(&settingnoise), ratio, colourmatrix(matrix),
		           flags, mark.layer);
		objc_autoreleasePoolPop(pool);
	}
	call.leading = l->leading;
	call.flags = flags;
	memcpy(call.offset, l->params + 8, 8);
	memcpy(&call.s0, &regs[10], 4);
	memcpy(&call.s1, &regs[12], 4);
	if (out) {
		memcpy(call.clip, l->composed, sizeof(call.clip));
		if ((t = fobj(out, SURFACE_TEXTURE))) {
			texdims(t, call.out);
			call.out[2] = (int)number(t, sel.pixelformat);
		}
	}
	call.result = out ? "KWin" : l->refused;
	record(&call);
	remember(call.texture[0], call.texture[1], ratio, device, out != NULL);
	bump(out ? &blurred : &fallbacks);
	if (!out)
		return;
	l->result = (struct Result){ context, out };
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

__attribute__((used, visibility("hidden"))) void
mak4_kawase_dod(uint64_t *regs)
{
	struct Local *l = local();
	double *rect;
	dispatch_group_enter(mak4_calls());
	memset(&l->growing, 0, sizeof(l->growing));
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) != MAK4_KAWASE_ACTIVE ||
	    regs[27] != damagereturn || !backdropfilter(regs[1]) || !regs[3])
		return;
	rect = (double *)regs[3];
	if (rect[2] > 0 && rect[3] > 0 && rect[2] < 1e300 && rect[3] < 1e300) {
		l->growing.rect = rect;
		memcpy(l->growing.from, rect, sizeof(l->growing.from));
	}
}

__attribute__((used, visibility("hidden"))) void
mak4_kawase_dod_done(uint64_t *regs)
{
	static const double expandsize[4] = { 10, 20, 50, 150 };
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

static void
count(uint64_t *regs, uint64_t site, uint64_t head, void *surface, float s1)
{
	struct Caller *c = NULL;
	void *context = regs[0] ? fptr((void *)regs[0], 0) : NULL;
	id t;
	int width = 0;
	size_t i;
	uint64_t dest;

	if (!ismetal(context))
		return;
	pthread_mutex_lock(&callerslock);
	if (surface && (t = fobj(surface, SURFACE_TEXTURE)))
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
	if (surface && (t = fobj(surface, SURFACE_TEXTURE))) {
		texdims(t, c->surface);
		memcpy(c->bounds, (char *)surface + SURFACE_BOUNDS, 16);
	}
	if ((dest = field(context, CONTEXT_DESTINATION)))
		memcpy(c->dest, (char *)dest + SURFACE_BOUNDS, 16);
	c->scale = gstatescale(context);
	memcpy(&c->s0, &regs[12], 4);
	c->s1 = s1;
	pthread_mutex_unlock(&callerslock);
}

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
	head = site == backdropreturn ? regs[11] :
	       site == groupreturn    ? field((void *)regs[10], 0x18) :
	                                regs[1];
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
	if (regs[1] == head) {
		context = regs[0] ? (void *)field((void *)regs[0], 0) : NULL;
		next = head ? field((void *)head, 0) : 0;
		l->colourled = !gaussian(head) && gaussian(next) &&
		               fits(context, surface);
		l->leading = gaussian(head) ? "none" :
		             l->colourled   ? "dropped" :
		                              "kept";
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

__asm__(" .macro MAK4_KAWASE_SAVE op, opx\n"
        " \\op x0,x1,[sp]\n \\op x2,x3,[sp,#16]\n \\op x4,x5,[sp,#32]\n"
        " \\op x6,x7,[sp,#48]\n \\opx x8,[sp,#64]\n"
        " \\op q0,q1,[sp,#80]\n \\op q2,q3,[sp,#112]\n \\op q4,q5,[sp,#144]\n "
        "\\op q6,q7,[sp,#176]\n"
        " .endm\n"
        " .macro MAK4_KAWASE_ENTRY name, handler, resume\n"
        " .text\n .p2align 2\n .private_extern \\name\n\\name:\n"
        " stp x29,x30,[sp,#-16]!\n mov x29,sp\n sub sp,sp,#208\n"
        " MAK4_KAWASE_SAVE stp, str\n mov x0,sp\n bl \\handler\n"
        " MAK4_KAWASE_SAVE ldp, ldr\n add sp,sp,#208\n ldp x29,x30,[sp],#16\n"
        " adrp x16,\\resume@PAGE\n ldr x16,[x16,\\resume@PAGEOFF]\n br x16\n "
        ".endm\n"
        " .macro MAK4_KAWASE_SKIP_ENTRY name, handler, resume\n"
        " .text\n .p2align 2\n .private_extern \\name\n\\name:\n"
        " stp x29,x30,[sp,#-16]!\n mov x29,sp\n sub sp,sp,#224\n"
        " stp x0,x1,[sp]\n stp x2,x3,[sp,#16]\n stp x4,x5,[sp,#32]\n"
        " stp x6,x7,[sp,#48]\n str x8,[sp,#64]\n add x16,sp,#240\n stp "
        "x16,x26,[sp,#80]\n"
        " stp q0,q1,[sp,#96]\n stp q2,q3,[sp,#128]\n stp q4,q5,[sp,#160]\n "
        "stp q6,q7,[sp,#192]\n"
        " mov x0,sp\n bl \\handler\n mov w16,w0\n"
        " ldp x0,x1,[sp]\n ldp x2,x3,[sp,#16]\n ldp x4,x5,[sp,#32]\n"
        " ldp x6,x7,[sp,#48]\n ldr x8,[sp,#64]\n"
        " ldp q0,q1,[sp,#96]\n ldp q2,q3,[sp,#128]\n ldp q4,q5,[sp,#160]\n "
        "ldp q6,q7,[sp,#192]\n"
        " add sp,sp,#224\n ldp x29,x30,[sp],#16\n cbz w16,1f\n ret\n"
        "1:\n adrp x16,\\resume@PAGE\n ldr x16,[x16,\\resume@PAGEOFF]\n br "
        "x16\n .endm\n"
        " .macro MAK4_KAWASE_WRAP_ENTRY name, handler, done, resume\n"
        " .text\n .p2align 2\n .private_extern \\name\n\\name:\n"
        " stp x29,x30,[sp,#-16]!\n mov x29,sp\n sub sp,sp,#208\n"
        " MAK4_KAWASE_SAVE stp, str\n mov x0,sp\n bl \\handler\n"
        " MAK4_KAWASE_SAVE ldp, ldr\n adrp x16,\\resume@PAGE\n ldr "
        "x16,[x16,\\resume@PAGEOFF]\n blr x16\n"
        " stp x0,x1,[sp]\n stp q0,q1,[sp,#80]\n mov x0,sp\n bl \\done\n"
        " ldp x0,x1,[sp]\n ldp q0,q1,[sp,#80]\n add sp,sp,#208\n ldp "
        "x29,x30,[sp],#16\n ret\n .endm\n"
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
	{ &render, mak4_kawase_render_entry, &mak4_kawase_render_resume },
	{ &blursurface, mak4_kawase_blur_entry, &mak4_kawase_blur_resume },
	{ &emitfilter, mak4_kawase_emit_entry, &mak4_kawase_emit_resume },
	{ &dod, mak4_kawase_dod_entry, &mak4_kawase_dod_resume }
};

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

static const char *
continuation(const struct Site *s)
{
	void *page;

	if (*s->resume)
		return NULL;
	switch (mak4_code_page_continuation(
		s->routine->words, (uintptr_t)at(s->routine->address) + 16,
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
	return m == MAK4_KAWASE_ACTIVE  ? "active" :
	       m == MAK4_KAWASE_PASSIVE ? "passive (counting only)" :
	                                  "off";
}

int
mak4_kawase_hooked(void)
{
	if (!quartzready())
		return 0;
	for (size_t i = 0; i < LEN(sites); i++)
		if (hooked(&sites[i]))
			return 1;
	return captured();
}

static int
siteorig(const struct Site *s)
{
	return !memcmp(at(s->routine->address), s->routine->words,
	               sizeof(s->routine->words));
}

void
mak4_kawase_report(FILE *out)
{
	size_t i;
	int original = 1;

	if (!quartzready()) {
		fputs("PASS: Kawase blur off; QuartzCore symbols or "
		      "instructions did not match.\n",
		      out);
		return;
	}
	for (i = 0; i < LEN(sites); i++)
		original &= siteorig(&sites[i]);
	original &= *at(capturescale) == capturescaleword;
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) == MAK4_KAWASE_OFF &&
	    !original) {
		fputs("ERROR: Kawase blur off, but QuartzCore's blur entry "
		      "points are not its original instructions.\n",
		      out);
		return;
	}
	fprintf(out,
	        "PASS: Kawase blur %s%s; %u gaussianBlur render(s), %u "
	        "blur_surface call(s), %u marked, %u with KWin's passes, %u "
	        "left to QuartzCore, %u blur pyramid(s) allocated, %u damage "
	        "rect(s) grown to KWin's reach",
	        modename(),
	        original ? " (QuartzCore's original instructions)" : "",
	        load(&renders), load(&surfaces), load(&marked), load(&blurred),
	        load(&fallbacks), load(&levelsets), load(&grown));
	pthread_mutex_lock(&recentlock);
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
	pthread_mutex_unlock(&recentlock);
	fprintf(out,
	        "; %u Apple backdrop filter(s) dropped, %s; settings: "
	        "BlurStrength %d, Saturation %d, NoiseStrength %d, "
	        "Contrast %d, Intensity %d.\n",
	        load(&dropped),
	        captured() ? "captures at device scale" :
	                     "captures at Apple's scales",
	        setting(&settingstrength), setting(&settingsaturation),
	        setting(&settingnoise), setting(&settingcontrast),
	        setting(&settingintensity));
	fprintf(out,
	        "Capture copy: %llu of %llu logical texels, %u partial "
	        "copies.\n",
	        (unsigned long long)__atomic_load_n(&copiedtexels,
	                                            __ATOMIC_RELAXED),
	        (unsigned long long)__atomic_load_n(&fulltexels,
	                                            __ATOMIC_RELAXED),
	        load(&partialcopies));
	pthread_mutex_lock(&recentlock);
	for (i = 0; i < nrecent; i++)
		fprintf(out,
		        "  backdrop blur %dx%d: %u frame(s), %g px/pt at "
		        "device %g, %s\n",
		        recent[i].width, recent[i].height, recent[i].count,
		        recent[i].ratio, recent[i].device,
		        recent[i].kwin ? "KWin's passes" :
		                         "left to QuartzCore");
	pthread_mutex_unlock(&recentlock);
	pthread_mutex_lock(&callerslock);
	for (i = 0; i < ncallers; i++) {
		struct Caller *c = &callers[i];
		fprintf(out,
		        "  emit_filter from 0x%llx: %u call(s) in blur "
		        "chains, %u blur(s), %u after a colour node; surface "
		        "%dx%d bounds %d,%d %dx%d, dest %d,%d %dx%d, scale "
		        "%g, s0 %g s1 %g\n",
		        (unsigned long long)c->site, c->calls, c->blurs,
		        c->colourfirst, c->surface[0], c->surface[1],
		        c->bounds[0], c->bounds[1], c->bounds[2], c->bounds[3],
		        c->dest[0], c->dest[1], c->dest[2], c->dest[3],
		        c->scale, c->s0, c->s1);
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
		struct Call *c = &calls[(nextcall + LEN(calls) - ncalls + i) %
		                        LEN(calls)];
		fprintf(out,
		        "  %s: texture %dx%d bounds %d,%d %dx%d, dest %d,%d "
		        "%dx%d texture %dx%d, radius %g,%g, %g px/pt, device "
		        "%g, flags 0x%x, out %dx%d format %d, drawn %d,%d "
		        "%dx%d, leading colour %s, offset %g,%g, s0 %g s1 "
		        "%g\n",
		        c->result ? c->result : "failed", c->texture[0],
		        c->texture[1], c->bounds[0], c->bounds[1],
		        c->bounds[2], c->bounds[3], c->dest[0], c->dest[1],
		        c->dest[2], c->dest[3], c->desttexture[0],
		        c->desttexture[1], c->radius[0], c->radius[1],
		        c->ratio, c->device, c->flags, c->out[0], c->out[1],
		        c->out[2], c->clip[0], c->clip[1], c->clip[2],
		        c->clip[3], c->leading ? c->leading : "none",
		        c->offset[0], c->offset[1], c->s0, c->s1);
	}
	pthread_mutex_unlock(&callslock);
}

const char *
mak4_kawase_install(Mak4KawasePatch patch, int m,
                    const struct Mak4KawaseSettings *settings, FILE *out)
{
	const char *error = NULL;
	uint32_t words[4];
	size_t i;

	if (settings->strength < 1 || settings->strength > 15 ||
	    settings->saturation < 0 || settings->saturation > 10000 ||
	    settings->noise < 0 || settings->noise > 14 ||
	    settings->contrast < 0 || settings->contrast > 10000 ||
	    settings->intensity < 0 || settings->intensity > 10000)
		return "Blur settings are KWin's: BlurStrength 1-15, "
		       "Saturation 0-10000, NoiseStrength 0-14, "
		       "Contrast 0-10000, Intensity 0-10000";
	dispatch_once_f(&selonce, NULL, registerselectors);
	__atomic_store_n(&settingstrength, settings->strength,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&settingsaturation, settings->saturation,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&settingnoise, settings->noise, __ATOMIC_RELAXED);
	__atomic_store_n(&settingcontrast, settings->contrast,
	                 __ATOMIC_RELAXED);
	__atomic_store_n(&settingintensity, settings->intensity,
	                 __ATOMIC_RELAXED);
	if (!quartzready())
		return "QuartzCore symbols or instructions did not match";
	for (i = 0; i < LEN(sites); i++)
		if (!hooked(&sites[i]) && !siteorig(&sites[i]))
			return "QuartzCore hook instructions changed after "
			       "resolution";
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
		levelsets = grown = dropped = partialcopies = 0;
		copiedtexels = fulltexels = 0;
		memset(&last, 0, sizeof(last));
		pthread_mutex_lock(&callerslock);
		ncallers = 0;
		pthread_mutex_unlock(&callerslock);
		pthread_mutex_lock(&recentlock);
		nrecent = 0;
		pthread_mutex_unlock(&recentlock);
		pthread_mutex_lock(&callslock);
		ncalls = nextcall = 0;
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
	if (quartzready()) {
		if (captured())
			patch(at(capturescale), &capturescaleword, 1);
		for (size_t i = 0; i < LEN(sites); i++)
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

	for (i = 0; i < nlevels; i++)
		cleantexset(&levelcache[i], levelcache[i].iterations);
	for (i = 0; i < npipelines; i++) {
		release(pipelines[i].down);
		release(pipelines[i].up);
		release(pipelines[i].last);
		release(pipelines[i].copy);
	}
	for (i = 0; i < nnoises; i++)
		release(noises[i].texture);
	nlevels = npipelines = nnoises = 0;
	if (localonce)
		pthread_key_delete(localkey);
	for (; locals; locals = next) {
		next = locals->next;
		free(locals);
	}
}
