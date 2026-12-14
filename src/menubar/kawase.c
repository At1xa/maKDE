/* KWin dual Kawase blur + WindowServer runtime request channel (C only). */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc.h"
#include "arm64-match.h"
#include "code-page.h"
#include "kawase.h"
#include "server-sky.h"
#include "server-style.h"
#define MN(a, b) ((a) < (b) ? (a) : (b))
#define MX(a, b) ((a) > (b) ? (a) : (b))
#define AT(a) ((uint32_t *)(a))
#define FLD(b, o) (*(const uint64_t *)((uintptr_t)(b) + (o)))
#define FP(b, o) ((void *)FLD((b), (o)))
#define FO(b, o) ((id)FP((b), (o)))
#define H0(R, o, s) ((R (*)(id, SEL))objc_msgSend)((o), hs[s])
#define H1(R, o, s, A, a) ((R (*)(id, SEL, A))objc_msgSend)((o), hs[s], (a))
#define H2(R, o, s, A, a, B, b) \
        ((R (*)(id, SEL, A, B))objc_msgSend)((o), hs[s], a, b)
#define H3(R, o, s, A, a, B, b, C, c) \
        ((R (*)(id, SEL, A, B, C))objc_msgSend)((o), hs[s], (a), (b), (c))
#define TD(t, o) ((o)[0] = (int)H0(U, (t), 3), (o)[1] = (int)H0(U, (t), 4))
#define QRDY (dispatch_once_f(&qonce, 0, qinit), resolved)
#define HKD(i)                                         \
        (mkd_code_jump_words(w, (const void *)se[i]), \
         !memcmp(AT(qa[i]), w, 16))
#define GAUSS(n)                                             \
        ((n) && FLD(n, 16) && FLD(FLD(n, 16), 64) &&         \
         (uint64_t)ptrauth_strip(FP(FLD(FLD(n, 16), 64), 0), \
                                 ptrauth_key_asda) == qa[11])
#define FAIL(o, e) (fprintf((o), "ERROR: %s\n", (e)), 1)
#define FP_(o, e) (((e) || ((e) = mkd_server_patch_error())) ? FAIL(o, e) : 0)
#define RL(f, s) (fgets((s), (int)sizeof(s), (f)) && strchr((s), '\n'))
#define EQ(a, b) (!strcmp((a), (b)))
typedef unsigned long U;
typedef struct {
	U x, y, z, w, h, d;
} MReg;
typedef struct {
	double x, y, w, h, n, f;
} MVp;
typedef struct {
	double r, g, b, a;
} MClr;
static const char hnames[] =
	"renderPassDescriptor\0colorAttachments\0objectAtIndexedSubscript:\0"
	"width\0height\0setTexture:\0setLoadAction:\0setStoreAction:\0"
	"renderCommandEncoderWithDescriptor:\0setRenderPipelineState:\0"
	"setViewport:\0setVertexBytes:length:atIndex:\0"
	"setFragmentBytes:length:atIndex:\0setFragmentTexture:atIndex:\0"
	"drawPrimitives:vertexStart:vertexCount:\0endEncoding\0device\0"
	"pixelFormat\0commandQueue\0status\0";
static const char qnames[] =
	"__ZNK2CA3OGL18GaussianBlurFilter6renderEPKNS_6Render6FilterEPKNS0_"
	"5LayerERNS0_7ContextEfPPNS0_7SurfaceEPfS8_bPKNS_11ColorMatrixEPKNS"
	"_5ShapeESK_SE_SD_\0__ZN2CA3OGL7Context12blur_surfaceEfPNS0_7Surfac"
	"eEfRKNS1_10BlurParamsEPfPK10__CFString\0__ZN2CA3OGL11emit_filterER"
	"NS0_8RendererERKNS0_6FilterERKNS0_5LayerEfPPNS0_7SurfaceEPfPS7_bPK"
	"NS_5ShapeESG_SC_SB_\0__ZNK2CA3OGL10BlurFilter3DODEPKNS_6Render6Fil"
	"terEPKNS2_5LayerERNS_4RectE\0__ZN2CA3OGL7Context11array_flushEv\0_"
	"_ZN2CA3OGL12MetalContext13stop_encodersEv\0__ZNK2CA6Render13KeyVal"
	"ueArray13get_float_keyEjd\0__ZN2CA3OGL7Context14create_surfaceEiRK"
	"NS_6BoundsEjPK10__CFString\0__ZN2CA3OGL7Context15release_surfaceEP"
	"NS0_7SurfaceE\0__ZNK2CA5Shape10get_boundsERNS_6BoundsE\0__ZTVN2CA3"
	"OGL12MetalContextE\0__ZTVN2CA3OGL18GaussianBlurFilterE\0__ZZN2CA3O"
	"GL15render_subclassERNS0_8RendererEPKNS0_5LayerEENK7visitor14visit"
	"_subclassEPKNS_6Render13BackdropLayerE\0__ZN2CA3OGL10FilterNode5ap"
	"plyEfPPNS0_7SurfaceEPf\0__ZN2CA3OGL12_GLOBAL__N_115filter_backdrop"
	"ERNS0_8RendererEPKNS0_5LayerEPKNS_6Render13BackdropLayerEPNS7_13Ba"
	"ckdropGroupEPNS0_14BackdropBufferEPKNS_5ShapeESH_SH_RKNS_6BoundsEb"
	"\0__ZN2CA6Render7Updater8FilterOp12apply_filterERNS_4RectEb\0__ZNK"
	"2CA6Render6Filter9apply_dodEPKNS0_5LayerERNS_4RectE\0";
static const char shaders[] =
	"#include <metal_stdlib>\nusing namespace metal;\n#define F4 float4"
	"\n#define H4 half4\n#define F2 float2\n#define T2 texture2d<half>\n"
	"#define X constant\n#define A V i[[stage_in]],T2 t[[texture(0)]]\n"
	"#define B X U&u[[buffer(0)]]\n#define C X K&c[[buffer(1)]]\nstruct "
	"V{F4 p[[position]];F2 u;};struct R{F2 o,s;};struct U{F2 h;float f;F2"
	" a,b;};struct K{float4x4 m;F4 k;F2 a,b;int2 o;uint x,n,z;};\nvertex "
	"V fill(uint i[[vertex_id]],X R&r[[buffer(0)]]){F2 q=F2((i<<1)&2,i&2)"
	";return{F4(q*2-1,0,1),r.o+F2(q.x,1-q.y)*r.s};}\nH4 at(T2 t,F2 u,F2 a"
	",F2 b){constexpr sampler s(filter::linear,address::clamp_to_edge);re"
	"turn t.sample(s,clamp(u,a,b));}\n#define S(v) at(t,(v),u.a,u.b)\n"
	"fragment H4 down(A,B){F2 h=u.h*u.f,g=F2(h.x,-h.y);return(S(i.u)*4.0h"
	"+S(i.u-h)+S(i.u+h)+S(i.u+g)+S(i.u-g))/8.0h;}\nH4 upf(F2 v,T2 t,X U&u"
	"){F2 h=u.h*u.f;return(S(v+F2(-h.x*2,0))+S(v+F2(-h.x,h.y))*2.0h+S(v+F"
	"2(0,h.y*2))+S(v+F2(h.x,h.y))*2.0h+S(v+F2(h.x*2,0))+S(v+F2(h.x,-h.y))"
	"*2.0h+S(v+F2(0,-h.y*2))+S(v+F2(-h.x,-h.y))*2.0h)/12.0h;}\nfragment H"
	"4 up(A,B){return upf(i.u,t,u);}\nfragment H4 last(A,T2 n[[texture(1)"
	"]],B,C){H4 p=upf(i.u,t,u);if(c.x)p=H4(c.m*F4(p)+c.k);if(c.n){if(c.z)"
	"p=saturate(p);p.rgb+=n.read(uint2((int2(floor(i.p.xy))+c.o)&255)).r;"
	"}return p;}\n";
static const uint32_t pro[16] = {
	0xd503237f, 0xd104c3ff, 0x6d0c2beb, 0x6d0d23e9, 0xd503237f, 0x6dbd23e9,
	0xa9014ff4, 0xa9027bfd, 0xd503237f, 0xd105c3ff, 0x6d1023e9, 0xa9116ffc,
	0xd503237f, 0xd10203ff, 0x6d0323e9, 0xa9045ff8
};
static const uint8_t sit[15] = { 1, 1, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4 };
static const float soff[15] = { 1.5f,     2,    2.5f,     3,        2.6f,
                                3.2f,     3.8f, 4.4f,     5,        23 / 6.f,
                                28 / 6.f, 5.5f, 38 / 6.f, 43 / 6.f, 8 };
struct Local {
	struct Local *next;
	const char *rf;
	int cm[4], bb, cr;
	uint64_t bh, ch, ph;
	void *ps, *rc, *rs;
	double pr, *gr, gf[4];
	unsigned char pm[0x60];
};
struct Colour {
	float m[16], b[4], lo[2], hi[2];
	int32_t o[2];
	uint32_t mx, ns, nm, pad[3];
};
typedef char colourlayout[sizeof(struct Colour) == 128 ? 1 : -1];
struct Lvl {
	void *q;
	U fmt;
	int w, h, it;
	id tex[4], rp[4], rp_att[4], drp, drp_att;
};
static struct {
	id dev, pso[3];
	U fmt;
	int fail, lim;
} pl[8];
static struct {
	id dev, tex;
	int str;
} ns[16];
static struct Lvl lc[4];
static SEL hs[20];
static dispatch_once_t qonce;
static uintptr_t qa[17], rsite[5];
static int resolved, mode, keyok, dfd = -1, rstop, pend, trace_enabled;
static struct MkdKawaseSettings cfg = { 15, 1000, 5, 1000, 1000 };
static struct {
	unsigned rn, sf, mk, bl, drd, fb, lv, gr, dr, dir_rej[9];
} st;
static void (*flush_fn)(void *), (*stop_fn)(void *);
static double (*float_fn)(void *, unsigned, double);
static void *(*create_fn)(void *, int, const int *, uint32_t, CFStringRef);
static void (*rel_fn)(void *, void *), (*bnds_fn)(uint64_t, int *);
static pthread_mutex_t slk = PTHREAD_MUTEX_INITIALIZER,
		       glk = PTHREAD_MUTEX_INITIALIZER,
		       llk = PTHREAD_MUTEX_INITIALIZER;
static char calls[64][160], reqp[PATH_MAX], assets[PATH_MAX], lastid[128];
static size_t cn, nc, npl, nns, nlc, nenc;
static uint64_t bdf[32];
static unsigned bdn;
static pthread_key_t lockey;
static struct {
	Class cls;
	ptrdiff_t off;
	int has;
} enc_iv[4];
static struct Local *locs;
static dispatch_source_t rsrc;
static dispatch_queue_t rque;
int menubar_run(const char *, const char *, const char *);
static int
env_flag(const char *nm)
{
	const char *v = getenv(nm);
	return v && *v && strcmp(v, "0");
}
static struct Local *
local(void)
{
	struct Local *l = pthread_getspecific(lockey);
	if (l)
		return l;
	if (!(l = calloc(1, sizeof(*l))) || pthread_setspecific(lockey, l))
		abort();
	pthread_mutex_lock(&slk);
	l->next = locs;
	locs = l;
	pthread_mutex_unlock(&slk);
	return l;
}
static void
qinit(void *u)
{
	static const uint16_t vc[12] = { 10, 0x2e0, 7, 10, 0x3d0, 1,
	                                 11, 0x30,  3, 11, 0x68,  0 };
	static const uint8_t rc[10] = { 12, 2, 13, 2, 14, 2, 15, 16, 2, 0 };
	uintptr_t qs[17] = { 0 }, qe[17] = { 0 }, sl = 0, p, t, r;
	const struct mach_header_64 *h;
	const struct load_command *c;
	const struct segment_command_64 *g, *lk = 0;
	const struct symtab_command *sy = 0;
	const struct section_64 *sc, *tx = 0, *au = 0;
	const struct nlist_64 *n;
	const char *ss, *qp, *cp, *en;
	uint32_t i, j, k, off, fd = 0, it, ia, v0, v1;
	Dl_info di;
	void *a;
	if ((void)u,
	    !(a = ptrauth_strip(dlsym(RTLD_DEFAULT, "CACurrentMediaTime"),
	                        ptrauth_key_function_pointer)) ||
	            !dladdr(a, &di) || !di.dli_fname ||
	            !strstr(di.dli_fname, "/QuartzCore.framework/") ||
	            !EQ(strrchr(di.dli_fname, '/'), "/QuartzCore") ||
	            !(h = di.dli_fbase) || h->magic != MH_MAGIC_64 ||
	            h->cputype != CPU_TYPE_ARM64)
		return;
	for (cp = (const char *)(h + 1), en = cp + h->sizeofcmds, i = 0;
	     i < h->ncmds; i++, cp += c->cmdsize) {
		size_t rem = (size_t)(en - cp);
		c = (const void *)cp;
		if (rem < sizeof(*c) || c->cmdsize < sizeof(*c) ||
		    c->cmdsize > rem)
			return;
		if (c->cmd == LC_SYMTAB && c->cmdsize >= sizeof(*sy))
			sy = (const void *)c;
		if (c->cmd != LC_SEGMENT_64 || c->cmdsize < sizeof(*g))
			continue;
		g = (const void *)c;
		sc = (const void *)(g + 1);
		if (g->nsects > (c->cmdsize - sizeof(*g)) / sizeof(*sc))
			return;
		it = EQ(g->segname, "__TEXT");
		ia = EQ(g->segname, "__AUTH_CONST");
		sl = it ? (uintptr_t)h - g->vmaddr : sl;
		lk = EQ(g->segname, "__LINKEDIT") ? g : lk;
		for (j = 0; (it || ia) && j < g->nsects; j++)
			if (EQ(sc[j].sectname, it ? "__text" : "__const"))
				*(it ? &tx : &au) = &sc[j];
	}
	if (!tx || !au || !lk || !sy ||
	    (p = (uint64_t)sy->nsyms * sizeof(*n)) > lk->filesize ||
	    sy->symoff < lk->fileoff ||
	    sy->symoff - lk->fileoff > lk->filesize - p ||
	    sy->stroff < lk->fileoff || sy->strsize > lk->filesize ||
	    sy->stroff - lk->fileoff > lk->filesize - sy->strsize)
		return;
	p = sl + lk->vmaddr - lk->fileoff;
	n = (const void *)(p + sy->symoff);
	for (ss = (const void *)(p + sy->stroff), i = 0; i < sy->nsyms; i++) {
		if ((n[i].n_type & (N_STAB | N_TYPE)) != N_SECT ||
		    (off = n[i].n_un.n_strx) >= sy->strsize ||
		    sy->strsize - off < 3 || memcmp(ss + off, "__Z", 3))
			continue;
		for (k = 0, qp = qnames; k < 17; k++, qp += strlen(qp) + 1)
			if (EQ(ss + off, qp)) {
				sc = k == 10 || k == 11 ? au : tx,
				p = n[i].n_value;
				if (qs[k] || p < sc->addr ||
				    p - sc->addr >= sc->size || (p & 3))
					return;
				qs[k] = p + sl;
				qe[k] = sc->addr + sc->size + sl;
				fd++;
				break;
			}
	}
	if (fd != 17)
		return;
	for (i = 0; i < sy->nsyms; i++)
		if ((n[i].n_type & (N_STAB | N_TYPE)) == N_SECT)
			for (p = n[i].n_value + sl, k = 0; k < 17; k++)
				qe[k] = p > qs[k] && p < qe[k] ? p : qe[k];
	for (k = 0; k < 5; k++) {
		if (k < 4 &&
		    (v0 = vc[k * 3], v1 = vc[k * 3 + 1],
		     qe[k] - qs[k] < 16 ||
		             memcmp(AT(qs[k]), pro + k * 4, 16) ||
		             qe[v0] - qs[v0] < 0x18u + v1 || (qs[v0] & 7) ||
		             (uintptr_t)ptrauth_strip(
				     FP(qs[v0], 0x10 + v1),
				     ptrauth_key_function_pointer) !=
		                     qs[vc[k * 3 + 2]]))
			return;
		t = rc[k * 2 + 1] ? qs[rc[k * 2 + 1]] : 0;
		for (r = 0, p = qs[rc[k * 2]] + (t ? 0 : 4); p < qe[rc[k * 2]];
		     p += 4)
			if (t ? (uintptr_t)mkd_arm64_bl(AT(p)) == t :
			        AT(p)[-1] == 0xf2e67f10u &&
			                    *AT(p) == 0xd73f0910u)
				r = r ? (uintptr_t)-1 : p + 4;
		if (!(rsite[k] = r) || r == (uintptr_t)-1)
			return;
	}
	if (pthread_key_create(&lockey, 0))
		abort();
	for (k = 0, qp = hnames; k < 20; k++, qp += strlen(qp) + 1)
		hs[k] = sel_registerName(qp);
	memcpy(qa, qs, sizeof(qa));
	qa[10] += 16;
	qa[11] += 16;
	keyok = resolved = 1;
}
static id
newtex(id dev, U fmt, U w, U h, U u, int p)
{
	id d = MSG4(id, CLS("MTLTextureDescriptor"),
	            "texture2DDescriptorWithPixelFormat:width:height:"
	            "mipmapped:",
	            U, fmt, U, w, U, h, int, 0);
	return MV1(d, "setUsage:", U, u),
	       p ? MV1(d, "setStorageMode:", U, 2) : (void)0,
	       MSG1(id, dev, "newTextureWithDescriptor:", id, d);
}
static id
mk_rp(id *att, id tex)
{
	id rp = MC("MTLRenderPassDescriptor", "new"), a0;
	if (!rp)
		return 0;
	a0 = H1(id, H0(id, rp, 1), 2, U, 0), *att = a0 ? (id)CFRetain(a0) : 0;
	H1(void, a0, 7, U, 1);
	if (tex) {
		H1(void, a0, 5, id, tex);
		H1(void, a0, 6, U, 0);
	} else
		MV1(a0, "setClearColor:", MClr, ((MClr){ 0, 0, 0, 0 }));
	return rp;
}
static void
cleantex(struct Lvl *s, int n)
{
	while (n-- > 0) {
		mkd_rel(s->tex[n]);
		mkd_rel(s->rp_att[n]);
		mkd_rel(s->rp[n]);
	}
	mkd_rel(s->drp_att);
	mkd_rel(s->drp);
}
static void
purge_lc(void)
{
	struct Lvl *ev = 0;
	size_t n;
	pthread_mutex_lock(&llk);
	pthread_mutex_lock(&glk);
	if ((n = nlc) && (ev = malloc(n * sizeof(*ev)))) {
		memcpy(ev, lc, n * sizeof(*ev));
		nlc = 0;
	}
	pthread_mutex_unlock(&glk);
	pthread_mutex_unlock(&llk);
	if (!ev)
		return;
	dispatch_group_enter(mkd_calls()),
		dispatch_after(
			dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC),
			dispatch_get_main_queue(), ^{
			  size_t i;
			  for (i = 0; i < n; i++)
				  cleantex(&ev[i], ev[i].it);
			  free(ev), dispatch_group_leave(mkd_calls());
			});
}
static int
buf_busy(id bf)
{
	Class c = object_getClass(bf);
	size_t i, n = __atomic_load_n(&nenc, __ATOMIC_ACQUIRE);
	ptrdiff_t off = 0;
	int has = 0;
	Ivar iv;
	const char *te;
	for (i = 0; i < n; i++)
		if (enc_iv[i].cls == c)
			return enc_iv[i].has &&
			       *(id const *)((const char *)bf +
			                     enc_iv[i].off) != nil;
	pthread_mutex_lock(&glk);
	for (i = 0; i < nenc; i++)
		if (enc_iv[i].cls == c) {
			has = enc_iv[i].has;
			off = enc_iv[i].off;
			goto ul;
		}
	iv = class_getInstanceVariable(c, "_currentCommandEncoder"),
	te = iv ? ivar_getTypeEncoding(iv) : 0,
	has = iv && (!te || te[0] == '@' || te[0] == '^'),
	off = has ? ivar_getOffset(iv) : 0;
	if (nenc < 4) {
		enc_iv[nenc].cls = c;
		enc_iv[nenc].off = off;
		enc_iv[nenc].has = has;
		__atomic_store_n(&nenc, nenc + 1, __ATOMIC_RELEASE);
	}
ul:
	return pthread_mutex_unlock(&glk),
	       has && *(id const *)((const char *)bf + off) != nil;
}
static void
scale_dilate(const int in[4], const int is[2], const int os[2], double pad,
             int out[4])
{
	double sx = (double)os[0] / is[0], sy = (double)os[1] / is[1];
	int x0 = MN(MX(0, (int)floor(in[0] * sx - pad)), os[0] - 1),
	    y0 = MN(MX(0, (int)floor(in[1] * sy - pad)), os[1] - 1),
	    x1 = MN(os[0], (int)ceil((in[0] + in[2]) * sx + pad)),
	    y1 = MN(os[1], (int)ceil((in[1] + in[3]) * sy + pad));
	out[0] = x0;
	out[1] = y0;
	out[2] = MX(1, x1 - x0);
	out[3] = MX(1, y1 - y0);
}
static void
defer_free(id buf, struct Lvl *ev)
{
	id blk = (id) ^ (id d) {
		(void)d, cleantex(ev, ev->it), free(ev),
			dispatch_group_leave(mkd_calls());
	};
	dispatch_group_enter(mkd_calls());
	MV1(buf, "addCompletedHandler:", id, blk);
}
static id *
get_pso(id dv, U fmt, int lim)
{
	static const char *const pn[3] = { "down", "up", "last" };
	static const char np[] = "newRenderPipelineStateWithDescriptor:error:";
	id lib, pd, vf, ff;
	size_t ix;
	int k;
	for (ix = 0; ix < npl; ix++)
		if (pl[ix].dev == dv && pl[ix].fmt == fmt)
			return pl[ix].fail ? 0 : pl[ix].pso;
	if (npl >= 8)
		return 0;
	ix = npl++;
	pl[ix].dev = dv;
	pl[ix].fmt = fmt;
	pl[ix].fail = 1;
	pl[ix].lim = lim;
	if (!(lib = MSG3(id, dv, "newLibraryWithSource:options:error:", id,
	                 STR(shaders), id, 0, id *, 0)))
		return 0;
	for (vf = MSG1(id, lib, "newFunctionWithName:", id, STR("fill")),
	    pl[ix].fail = 0, k = 0;
	     k < 3; k++) {
		pd = MC("MTLRenderPipelineDescriptor", "new");
		ff = MSG1(id, lib, "newFunctionWithName:", id, STR(pn[k]));
		MV1(pd, "setVertexFunction:", id, vf);
		MV1(pd, "setFragmentFunction:", id, ff);
		MV1(H1(id, H0(id, pd, 1), 2, U, 0), "setPixelFormat:", U, fmt);
		pl[ix].pso[k] = MSG2_SEL(id, dv, sel_registerName(np), id, pd,
		                         id *, 0);
		mkd_rel(ff);
		mkd_rel(pd);
		pl[ix].fail |= !pl[ix].pso[k];
	}
	return mkd_rel(vf), mkd_rel(lib), pl[ix].fail ? 0 : pl[ix].pso;
}
static void
pass(id buf, id pso, id fr, int fw, int fh, const float *uv, const int *us,
     const float *uo, id rp, id a, id to, int tx, int ty, const int *ts,
     float off, const struct Colour *col, id nt, U la)
{
	float ub[8], hx, hy;
	const float *u = uo;
	id e;
	if (!u) {
		hx = .5f / fw;
		hy = .5f / fh;
		ub[0] = hx;
		ub[1] = hy;
		ub[2] = off;
		ub[3] = 0;
		ub[4] = hx;
		ub[5] = hy;
		ub[6] = (us[0] - .5f) / fw;
		ub[7] = (us[1] - .5f) / fh;
		u = ub;
	}
	if (to) {
		H1(void, a, 5, id, to);
		H1(void, a, 6, U, la);
	}
	e = H1(id, buf, 8, id, rp);
	if (to)
		H1(void, a, 5, id, 0);
	H1(void, e, 9, id, pso);
	H2(void, e, 13, id, fr, U, 0);
	H1(void, e, 10, MVp, ((MVp){ tx, ty, ts[0], ts[1], 0, 1 }));
	H3(void, e, 11, const void *, uv, U, 16, U, 0);
	H3(void, e, 12, const void *, u, U, 32, U, 0);
	if (col)
		H3(void, e, 12, const void *, col, U, 128, U, 1);
	if (nt)
		H2(void, e, 13, id, nt, U, 1);
	H3(void, e, 14, U, 3, U, 0, U, 3);
	H0(void, e, 15);
}
static void *
blur(struct Local *l, void *cx, void *sf, const int td[2], double rat,
     uint32_t fl, int half_res, int can_dir, int *did_dir)
{
	static const double lm[3] = { .2126, .7152, .0722 };
	static const char rr[] =
		"replaceRegion:mipmapLevel:withBytes:bytesPerRow:";
	static uint8_t vals[65536];
	id sr = FO(sf, 0xb0), dv, bf, tg = 0, dtex, *pso = 0, *lpso = 0,
	   nt = 0;
	void *ds = FP(cx, 0x2e8), *out = 0, *cq;
	const int *b = (const int *)((char *)sf + 0x38),
		  *d = ds ? (const int *)((char *)ds + 0x38) : 0, *bx;
	struct Colour cl;
	struct Lvl lv0, *ev, *lp;
	struct timeval tv;
	U fmt = 0, dfmt = 0, la = 0;
	float r[4], u0[8], sw = td[0], sh = td[1], off, sw0, sh0;
	double cd, vv, sv;
	uint32_t x[34], v, *df = 0, f;
	int32_t wd;
	uint16_t m0;
	size_t ix, old = (size_t)-1, onq = 0;
	int val = __atomic_load_n(&cfg.strength, __ATOMIC_RELAXED),
	    ns0 = half_res ? 0 : __atomic_load_n(&cfg.noise, __ATOMIC_RELAXED),
	    sz[5][2], uq[5][4], dq[5][4], it, lim = 0, x0, y0, x1, y1, w, h,
	    lw, lh, d2[2], dtd[2], rw, rh, oc[4], c[4], q[4], bx0[4], i, k, j,
	    fw, fh, tx = 0, ty = 0, direct = 0, use_last, rj;
	uint64_t gs, shp;
	*did_dir = 0;
	if ((l->rf = !sr || !ds || !(rat > 0) || !isfinite(rat) ? "no source" :
	             val < 1 || val > 15 ? "no strength" :
	                                   0))
		return 0;
	it = sit[val - 1];
	off = soff[val - 1];
	x0 = MX(b[0], d[0]);
	y0 = MX(b[1], d[1]);
	x1 = MN(MN(b[0] + b[2], d[0] + d[2]), b[0] + td[0]);
	y1 = MN(MN(b[1] + b[3], d[1] + d[3]), b[1] + td[1]);
	lw = MX(1, (int)lround((w = x1 - x0) / rat));
	lh = MX(1, (int)lround((h = y1 - y0) / rat));
	dv = H0(id, sr, 16);
	if ((l->rf = x1 <= x0 || y1 <= y0  ? "outside destination" :
	             !(bf = FO(cx, 0xf58)) ? "no command buffer" :
	             lw + 63 > 16384 || lh + 63 > 16384 ?
	                                     "past texture limit" :
	                                     0))
		return 0;
	oc[0] = c[0] = x0;
	oc[1] = c[1] = y0;
	oc[2] = c[2] = w;
	oc[3] = c[3] = h;
	if ((gs = FLD(cx, 0x2d8)) && (shp = FLD(gs, 8)))
		bnds_fn(shp, q), q[2] += q[0], q[3] += q[1],
			q[0] = MX(x0, q[0]), q[1] = MX(y0, q[1]),
			q[2] = MN(x1, q[2]) - q[0], q[3] = MN(y1, q[3]) - q[1],
			q[2] > 0 && q[3] > 0 ? (memcpy(c, q, 16), 0) :
					       (c[2] = c[3] = 1);
	dtex = can_dir ? FO(ds, 0xb0) : 0;
	if (can_dir) {
		uint16_t dflags =
			*(const uint16_t *)((const char *)ds + 0x12c);
		rj = !dtex ? 4 :
		     (*(const uint32_t *)((const char *)ds + 0x98) & 0x3eu) ?
		             5 :
		     (dflags & 0x300u) || (dflags & 0xfu) != 1 ?
		             6 :
		             (TD(dtex, dtd), tx = c[0] - d[0],
		              ty = c[1] - d[1],
		              tx >= 0 && ty >= 0 && tx + c[2] <= dtd[0] &&
		                              ty + c[3] <= dtd[1] ?
		                      -1 :
		                      7);
		if (rj >= 0)
			__atomic_add_fetch(&st.dir_rej[rj], 1,
			                   __ATOMIC_RELAXED);
		else
			direct = 1;
	}
	pthread_mutex_lock(&llk);
	pthread_mutex_lock(&glk);
	for (ix = 0; ix < npl && !(pl[ix].dev == dv && pl[ix].lim); ix++)
		;
	lim = ix < npl ?
	              pl[ix].lim :
	              (MSG1(BOOL, dv, "supportsFamily:", long, 1003) ? 16384 :
	                                                               8192);
	if (lw + 63 > lim || lh + 63 > lim)
		goto fail_lim;
	if (direct) {
		fmt = H0(U, sr, 17);
		dfmt = H0(U, dtex, 17);
		pso = get_pso(dv, fmt, lim);
		lpso = pso ? (dfmt == fmt ? pso : get_pso(dv, dfmt, lim)) : 0;
		if (!pso || !lpso) {
			__atomic_add_fetch(&st.dir_rej[8], 1,
			                   __ATOMIC_RELAXED);
			direct = 0;
		} else
			tg = dtex;
	}
	if (!direct) {
		pthread_mutex_unlock(&glk), out = create_fn(cx, 1, oc, fl, 0),
					    tg = out ? FO(out, 0xb0) : 0;
		fmt = dfmt = tg ? H0(U, tg, 17) : 0;
		if (tg)
			TD(tg, d2);
		pthread_mutex_lock(&glk);
		pso = lpso = tg ? get_pso(dv, fmt, lim) : 0;
		if (!pso || d2[0] < w || d2[1] < h)
			goto fail_ul;
	}
	cq = (void *)H0(id, bf, 18);
	rw = (lw + 63) & ~63;
	rh = (lh + 63) & ~63;
	for (ix = 0; ix < nlc; ix++)
		if (lp = &lc[ix], lp->q == cq && lp->fmt == fmt &&
		                          lp->w == rw && lp->h == rh &&
		                          lp->it == it) {
			lv0 = *lp;
			memmove(lp, lp + 1, (nlc - ix - 1) * sizeof(*lp));
			lc[nlc - 1] = lv0;
			goto got_lv;
		} else if (lp->q == cq)
			old = old == (size_t)-1 ? ix : old, onq++;
	if (nlc == 4 && !onq)
		goto fail_ul;
	__atomic_add_fetch(&st.lv, 1, __ATOMIC_RELAXED),
		lv0 = (struct Lvl){ cq,    fmt,   rw,    rh, it,
		                    { 0 }, { 0 }, { 0 }, 0,  0 };
	for (k = 1; k <= it; k++)
		if (!(lv0.tex[k - 1] = newtex(dv, fmt, (U)(rw >> k),
		                              (U)(rh >> k), 5, 1)) ||
		    !(lv0.rp[k - 1] =
		              mk_rp(&lv0.rp_att[k - 1], lv0.tex[k - 1])))
			goto fail_tx;
	if (!(lv0.drp = mk_rp(&lv0.drp_att, 0)))
		goto fail_tx;
	if ((onq >= 2 || nlc == 4) && old != (size_t)-1) {
		if (!(ev = malloc(sizeof(*ev))))
			goto fail_tx;
		*ev = lc[old];
		defer_free(bf, ev);
		memmove(&lc[old], &lc[old + 1], (--nlc - old) * sizeof(*lc));
	}
	if (nlc < 4)
		lc[nlc++] = lv0;
got_lv:
	if (ns0 > 0) {
		for (ix = 0;
		     ix < nns && !(ns[ix].dev == dv && ns[ix].str == ns0);
		     ix++)
			;
		if (ix < nns)
			nt = ns[ix].tex;
		else if (nns < 16) {
			ix = nns++, ns[ix].dev = dv, ns[ix].str = ns0;
			gettimeofday(&tv, 0),
				wd = (int32_t)(tv.tv_usec / 1000);
			for (x[0] = (uint32_t)(wd ? wd : (wd = 1)), i = 1;
			     i < 31; i++)
				wd = 16807 * (wd % 127773) -
				     2836 * (wd / 127773),
				x[i] = (uint32_t)(wd < 0 ? (wd += 2147483647) :
				                           wd);
			for (; i < 34; i++)
				x[i] = x[i - 31];
			for (; i < 344 + 65536; i++) {
				v = x[(i - 31) % 34] + x[(i - 3) % 34],
				x[i % 34] = v;
				if (i >= 344)
					vals[i - 344] =
						(uint8_t)((v >> 1) % ns0);
			}
			if ((nt = ns[ix].tex = newtex(dv, 10, 256, 256, 1, 0)))
				MSG4_SEL(void, nt, sel_registerName(rr), MReg,
				         ((MReg){ 0, 0, 0, 256, 256, 1 }), U,
				         0, const void *, vals, U, 256);
		}
	}
	pthread_mutex_unlock(&glk), memset(&cl, 0, sizeof(cl)),
		cd = __atomic_load_n(&cfg.contrast, __ATOMIC_RELAXED) / 1e3;
	vv = __atomic_load_n(&cfg.intensity, __ATOMIC_RELAXED) / 1e3;
	sv = __atomic_load_n(&cfg.saturation, __ATOMIC_RELAXED) / 1e3;
	cl.lo[0] = (x0 - b[0] + .5f) / sw;
	cl.lo[1] = (y0 - b[1] + .5f) / sh;
	cl.hi[0] = (x1 - b[0] - .5f) / sw;
	cl.hi[1] = (y1 - b[1] - .5f) / sh;
	cl.o[0] = direct ? d[0] : x0, cl.o[1] = direct ? d[1] : y0,
	cl.ns = ns0 > 0 && nt != 0, cl.mx = cd != 1 || vv != 1 || sv != 1;
	cl.nm = dfmt != 115 && dfmt != 125 && dfmt != 92 && dfmt != 93;
	for (k = 0; cl.mx && k < 3; cl.m[12 + k] = vv * (1 - cd) * .5, k++)
		for (cl.m[15] = 1, j = 0; j < 3; j++)
			cl.m[j * 4 + k] =
				vv * cd * ((1 - sv) * lm[j] + (k == j) * sv);
	flush_fn(cx);
	stop_fn(cx);
	bf = FO(cx, 0xf58);
	if (!bf || H0(U, bf, 19) > 1 || buf_busy(bf))
		return pthread_mutex_unlock(&llk),
		       out ? rel_fn(cx, out) : (void)0,
		       l->rf = "busy command buffer", (void *)0;
	for (i = 0; i <= it; i++) {
		sz[i][0] = MX(1, i ? (int)lround(lw / (double)(1 << i)) : lw);
		sz[i][1] = MX(1, i ? (int)lround(lh / (double)(1 << i)) : lh);
	}
	bx0[0] = c[0] - x0;
	bx0[1] = c[1] - y0;
	bx0[2] = c[2];
	bx0[3] = c[3];
	scale_dilate(bx0, (int[]){ w, h }, sz[1], off + 2.0, uq[1]);
	for (k = 2; k <= it; k++)
		scale_dilate(uq[k - 1], sz[k - 1], sz[k], off + 2.0, uq[k]);
	memcpy(dq[it], uq[it], sizeof(dq[it]));
	for (k = it - 1; k >= 1; k--)
		scale_dilate(dq[k + 1], sz[k + 1], sz[k], 0.5 * off + 2.0,
		             dq[k]);
	bx = dq[1];
	sw0 = (float)w / ((float)sz[1][0] * sw);
	sh0 = (float)h / ((float)sz[1][1] * sh);
	r[0] = (x0 - b[0]) / sw + bx[0] * sw0;
	r[1] = (y0 - b[1]) / sh + bx[1] * sh0;
	r[2] = bx[2] * sw0;
	r[3] = bx[3] * sh0;
	u0[0] = .5f * w / ((float)lw * sw);
	u0[1] = .5f * h / ((float)lh * sh);
	u0[2] = off;
	u0[3] = 0;
	memcpy(u0 + 4, cl.lo, 16);
	pass(bf, pso[0], sr, td[0], td[1], r, 0, u0, lv0.rp[0], lv0.rp_att[0],
	     0, bx[0], bx[1], bx + 2, off, 0, 0, 0);
	for (i = 1; i < 2 * it - 1; i++)
		k = i < it ? i : 2 * it - i, j = i < it ? k + 1 : k - 1,
		bx = i < it ? dq[j] : uq[j], fw = rw >> k, fh = rh >> k,
		sw0 = (float)sz[k][0] / ((float)fw * sz[j][0]),
		sh0 = (float)sz[k][1] / ((float)fh * sz[j][1]),
		r[0] = bx[0] * sw0, r[1] = bx[1] * sh0, r[2] = bx[2] * sw0,
		r[3] = bx[3] * sh0,
		pass(bf, pso[i >= it], lv0.tex[k - 1], fw, fh, r, sz[k], 0,
		     lv0.rp[j - 1], lv0.rp_att[j - 1], 0, bx[0], bx[1], bx + 2,
		     off, 0, 0, 0);
	if (direct)
		df = (uint32_t *)((char *)ds + 0x98), f = *df,
		la = tx || ty || c[2] != dtd[0] || c[3] != dtd[1] ?
		             (f & 0x20000000u ? 2 :
		              f & 0x80000000u ? 1 :
		                                0) :
		             0;
	memcpy(l->cm, c, 16);
	fw = rw >> 1;
	fh = rh >> 1;
	sw0 = (float)sz[1][0] / ((float)fw * w);
	sh0 = (float)sz[1][1] / ((float)fh * h);
	r[0] = (c[0] - x0) * sw0;
	r[1] = (c[1] - y0) * sh0;
	r[2] = c[2] * sw0;
	r[3] = c[3] * sh0;
	use_last = cl.mx || cl.ns;
	pass(bf, lpso[use_last ? 2 : 1], lv0.tex[0], fw, fh, r, sz[1], 0,
	     lv0.drp, lv0.drp_att, tg, direct ? tx : c[0] - x0,
	     direct ? ty : c[1] - y0, c + 2, off, use_last ? &cl : 0,
	     use_last ? nt : 0, la);
	if (direct) {
		*df = (*df & ~0x20000000u) | 0xc0000000u;
		memcpy(&m0, (char *)cx + 0x631, 2);
		m0 |= 0x0880u;
		memcpy((char *)cx + 0x631, &m0, 2);
		*did_dir = 1;
	}
	pthread_mutex_unlock(&llk);
	return out;
fail_tx:
	cleantex(&lv0, MN(k, it));
fail_ul:
	l->rf = "no blur surface";
	goto out_err;
fail_lim:
	l->rf = "past texture limit";
out_err:
	return pthread_mutex_unlock(&glk), pthread_mutex_unlock(&llk),
	       out ? rel_fn(cx, out) : (void)0, (void *)0;
}
__attribute__((used, visibility("hidden"))) void
mkd_kawase_render(uint64_t *r)
{
	struct Local *l = local();
	void *f, *k, *s = r[4] ? FP(r[4], 0) : 0;
	int bd = l->bb && r[27] == rsite[4];
	dispatch_group_enter(mkd_calls());
	l->ps = 0;
	l->bb = 0;
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) && s &&
	    (__atomic_add_fetch(&st.rn, 1, __ATOMIC_RELAXED), bd) &&
	    (f = (void *)r[1]))
		k = FP(f, 0x38), l->ps = s,
		l->pr = k ? float_fn(k, 0x1aa, 0) : 0, l->ph = l->bh;
	dispatch_group_leave(mkd_calls());
}
__attribute__((used, visibility("hidden"))) int
mkd_kawase_blur(uint64_t *r)
{
	static const char bf[] =
		"  %s: texture %dx%d, radius %g,%g, %g px/pt, device %g, "
		"flags 0x%x, drawn %d,%d %dx%d\n";
	struct Local *l = local();
	const float *rad;
	void *cx, *out = 0, *ps = l->ps, *pool, *st0;
	double rat, dev, pr = l->pr;
	int td[2] = { 0 }, m = __atomic_load_n(&mode, __ATOMIC_RELAXED),
	    half_res, can_dir = 0, did_dir = 0, ok, rj;
	uint32_t ex, fmt, fl;
	uint64_t ph = l->ph, gs, gt;
	dispatch_group_enter(mkd_calls()),
		l->ps = 0,
		m ? __atomic_add_fetch(&st.sf, 1, __ATOMIC_RELAXED) : 0;
	if (!ps || ps != (void *)r[1] || !r[2] ||
	    (__atomic_add_fetch(&st.mk, 1, __ATOMIC_RELAXED),
	     m != 2 || !(cx = (void *)r[0]) ||
	             (uintptr_t)ptrauth_strip(FP(cx, 0), ptrauth_key_asda) !=
	                     qa[10]))
		return 0;
	rad = (const float *)r[2], rat = rad[0] / pr, gs = FLD(cx, 0x2d8),
	gt = gs ? FLD(gs, 0x18) : 0,
	dev = gt && !(*(uint8_t *)(gt + 0x90) & 16) ? *(double *)(gt + 0x80) :
	                                              0,
	TD(FO(ps, 0xb0), td),
	half_res = dev > 1.0 && fabs(rat - 0.5 * dev) <= 1e-3 * dev,
	l->rf = rad[0] != rad[1] ? "anisotropic radius" :
	        !(dev > 0)       ? "no uniform scale" :
	        !(fabs(rat - dev) <= 1e-3 * dev || half_res) ?
	                     "capture below device scale" :
	                     0;
	memcpy(l->pm, (const void *)r[2], 0x60);
	memcpy(&ex, l->pm + 0x34, 4);
	memcpy(&fmt, (char *)ps + 0x64, 4);
	fl = ((uint32_t)(l->pm[0x58] & 4) << 15 ^ 0x20000) | ex | (fmt & 0x30);
	memset(l->cm, 0, sizeof(l->cm));
	st0 = FP(cx, 0x10);
	if (!l->rf) {
		rj = *(const float *)((const char *)r + 80) !=
		                     *(const float *)((const char *)r + 96) ?
		             0 :
		     !st0 || FLD(st0, 8) != 0x3c003c003c003c00ULL ? 1 :
		     FLD(r[2], 0x10)                              ? 2 :
		     FLD(r[2], 0x20)                              ? 3 :
		                                                    -1;
		if (rj >= 0)
			__atomic_add_fetch(&st.dir_rej[rj], 1,
			                   __ATOMIC_RELAXED);
		else
			can_dir = 1;
		pool = objc_autoreleasePoolPush();
		out = blur(l, cx, ps, td, rat, fl, half_res, can_dir,
		           &did_dir);
		objc_autoreleasePoolPop(pool);
	}
	ok = did_dir || out != 0;
	if (__atomic_load_n(&trace_enabled, __ATOMIC_RELAXED)) {
		pthread_mutex_lock(&slk);
		snprintf(calls[nc], 160, bf,
		         did_dir ? "KWin-direct" :
		         out     ? "KWin" :
		                   (l->rf ? l->rf : "failed"),
		         td[0], td[1], rad[0], rad[1], rat, dev, fl, l->cm[0],
		         l->cm[1], l->cm[2], l->cm[3]);
		nc = (nc + 1) % 64;
		cn += cn < 64;
		pthread_mutex_unlock(&slk);
	}
	__atomic_add_fetch(&(*(ok ? &st.bl : &st.fb)), 1, __ATOMIC_RELAXED);
	if (!ok)
		return 0;
	l->cr |= l->ch == ph;
	if (did_dir) {
		__atomic_add_fetch(&st.drd, 1, __ATOMIC_RELAXED);
		dispatch_group_leave(mkd_calls());
		return 1;
	}
	l->rc = cx;
	l->rs = out;
	r[1] = (uint64_t)out;
	memset(l->pm, 0, 8);
	memset(l->pm + 0x10, 0, 16);
	memset(l->pm + 0x30, 0, 4);
	l->pm[0x58] &= ~8;
	r[2] = (uint64_t)l->pm;
	return 0;
}
__attribute__((used, visibility("hidden"))) void
mkd_kawase_blur_done(uint64_t *r)
{
	struct Local *l = local();
	(void)r, l->rs ? (rel_fn(l->rc, l->rs), l->rc = l->rs = 0) : 0,
		dispatch_group_leave(mkd_calls());
}
__attribute__((used, visibility("hidden"))) void
mkd_kawase_dod(uint64_t *r)
{
	struct Local *l = local();
	double *d = (double *)r[3];
	size_t i;
	dispatch_group_enter(mkd_calls());
	l->gr = 0;
	for (i = 0;
	     i < 32 && __atomic_load_n(&bdf[i], __ATOMIC_RELAXED) != r[1]; i++)
		;
	if (__atomic_load_n(&mode, __ATOMIC_RELAXED) == 2 &&
	    r[27] == rsite[3] && i < 32 && d && d[2] > 0 && d[3] > 0 &&
	    d[2] < 1e300 && d[3] < 1e300) {
		l->gr = d;
		memcpy(l->gf, d, 32);
	}
}
__attribute__((used, visibility("hidden"))) void
mkd_kawase_dod_done(uint64_t *r)
{
	static const double ex[4] = { 10, 20, 50, 150 };
	struct Local *l = local();
	double *d = l->gr, e, x1, y1;
	if ((void)r, d && d[2] > 0 && d[3] > 0) {
		e = ex[sit[__atomic_load_n(&cfg.strength, __ATOMIC_RELAXED) -
		           1] -
		       1];
		x1 = fmax(d[0] + d[2], l->gf[0] + l->gf[2] + e);
		y1 = fmax(d[1] + d[3], l->gf[1] + l->gf[3] + e);
		d[0] = fmin(d[0], l->gf[0] - e);
		d[1] = fmin(d[1], l->gf[1] - e);
		d[2] = x1 - d[0];
		d[3] = y1 - d[1];
		__atomic_add_fetch(&st.gr, 1, __ATOMIC_RELAXED);
	}
	l->gr = 0;
	dispatch_group_leave(mkd_calls());
}
__attribute__((used, visibility("hidden"))) int
mkd_kawase_emit(uint64_t *r)
{
	struct Local *l = local();
	uint64_t site = r[29], h, f, s;
	const unsigned char *ps;
	uint32_t plen;
	int m = __atomic_load_n(&mode, __ATOMIC_RELAXED), skip = 0;
	dispatch_group_enter(mkd_calls());
	l->bb = 0;
	if (!m || (site != rsite[0] && site != rsite[2] &&
	           !(site == rsite[1] && r[2] && FLD(r[2], 0x38)))) {
		dispatch_group_leave(mkd_calls());
		return 0;
	}
	h = site == rsite[0] ? r[11] :
	    site == rsite[2] ? FLD(r[10], 0x18) :
	                       r[1];
	f = h ? FLD(h, 0x10) : 0, s = f ? FLD(f, 0x30) : 0;
	ps = (const unsigned char *)(uintptr_t)s;
	if (!GAUSS(h) || !ps || ps[12] != 0x37 ||
	    (memcpy(&plen, ps + 24, 4),
	     plen != sizeof("makde.panel.kawase") - 1) ||
	    memcmp(ps + 28, "makde.panel.kawase",
	           sizeof("makde.panel.kawase") - 1)) {
		dispatch_group_leave(mkd_calls());
		return 0;
	}
	if (m == 1) {
		l->bb = GAUSS(r[1]);
		l->bh = h;
		dispatch_group_leave(mkd_calls());
		return 0;
	}
	if (r[1] == h) {
		l->ch = h;
		l->cr = 0;
	}
	if (h && r[4] && *(const float *)r[4] == 1) {
		if (GAUSS(r[1])) {
			size_t i;
			for (l->cr = 0, l->bh = h, l->bb = 1,
			    f = FLD(r[1], 0x10), i = 0;
			     i < 32 &&
			     __atomic_load_n(&bdf[i], __ATOMIC_RELAXED) != f;
			     i++)
				;
			if (i == 32)
				__atomic_store_n(
					&bdf[__atomic_add_fetch(
						     &bdn, 1,
						     __ATOMIC_RELAXED) &
					     31],
					f, __ATOMIC_RELAXED);
		} else if (l->ch == h && l->cr) {
			__atomic_add_fetch(&st.dr, 1, __ATOMIC_RELAXED);
			skip = 1;
		}
	}
	dispatch_group_leave(mkd_calls());
	return skip;
}
__attribute__((used, visibility("hidden"))) void *krr, *kbr, *ker, *kdr;
__asm__(".macro M o,x,q\n\\o x0,x1,[sp]\n\\o x2,x3,[sp,#16]\n\\o x4,x5,[sp,"
        "#32]\n\\o x6,x7,[sp,#48]\n\\x x8,[sp,#64]\n\\o q0,q1,[sp,#\\q]\n\\o"
        " q2,q3,[sp,#\\q+32]\n\\o q4,q5,[sp,#\\q+64]\n\\o q6,q7,[sp,#\\q+96]"
        "\n.endm\n.macro P n,k\n.text\n.p2align 2\n.private_extern _\\n\n_\\"
        "n:\nstp x29,x30,[sp,#-16]!\nmov x29,sp\nsub sp,sp,#\\k\n.endm\n.mac"
        "ro J r\nadrp x16,_\\r@PAGE\nldr x16,[x16,_\\r@PAGEOFF]\n.endm\n.mac"
        "ro W n,f\nP \\n\\()e,208\nM stp,str,80\nmov x0,sp\nbl _mkd_kawase_"
        "\\f\nM ldp,ldr,80\nJ \\n\\()r\nblr x16\nstp x0,x1,[sp]\nstp q0,q1,["
        "sp,#80]\nmov x0,sp\nbl _mkd_kawase_\\f\\()_done\nldp x0,x1,[sp]\nl"
        "dp q0,q1,[sp,#80]\nadd sp,sp,#208\nldp x29,x30,[sp],#16\nret\n.endm"
        "\nP kre,208\nM stp,str,80\nmov x0,sp\nbl _mkd_kawase_render\nM ldp"
        ",ldr,80\nadd sp,sp,#208\nldp x29,x30,[sp],#16\nJ krr\nbr x16\nP kee"
        ",224\nM stp,str,96\nadd x16,sp,#240\nstp x16,x26,[sp,#80]\nmov x0,s"
        "p\nbl _mkd_kawase_emit\nmov w16,w0\nM ldp,ldr,96\nadd sp,sp,#224\n"
        "ldp x29,x30,[sp],#16\ncbz w16,1f\nret\n1:\nJ ker\nbr x16\nP kbe,208"
        "\nM stp,str,80\nmov x0,sp\nbl _mkd_kawase_blur\ncbnz w0,1f\nM ldp,"
        "ldr,80\nJ kbr\nblr x16\nstp x0,x1,[sp]\nstp q0,q1,[sp,#80]\nmov x0,"
        "sp\nbl _mkd_kawase_blur_done\nldp x0,x1,[sp]\nldp q0,q1,[sp,#80]\n"
        "1:\nadd sp,sp,#208\nldp x29,x30,[sp],#16\nret\nW kd,dod\n");
void kre(void), kbe(void), kee(void), kde(void);
static void (*const se[4])(void) = { kre, kbe, kee, kde };
static void **const sr[4] = { &krr, &kbr, &ker, &kdr };
static void
mkd_kawase_report(FILE *out)
{
	static const char *ms[3] = { "off", "passive (counting only)",
	                             "active" };
	size_t i;
	int orig = 1, m, q = QRDY;
	for (i = 0; q && i < 4; i++)
		orig &= !memcmp(AT(qa[i]), pro + i * 4, 16);
	if (!q || (!(m = __atomic_load_n(&mode, __ATOMIC_RELAXED)) && !orig)) {
		fputs(q ? "ERROR: Kawase blur off, but QuartzCore's blur "
		          "entry points are not its original instructions."
		          "\n" :
		          "PASS: Kawase blur off; QuartzCore symbols or "
		          "instructions did not match.\n",
		      out);
		return;
	}
	fprintf(out,
	        "PASS: Kawase blur %s%s; %u gaussianBlur render(s), %u "
	        "blur_surface call(s), %u marked, %u with KWin's passes (%u "
	        "direct), %u left to QuartzCore, %u blur pyramid(s) "
	        "allocated, %u damage rect(s) grown to KWin's reach; %u panel "
	        "backdrop filter(s) dropped; dir_rej=",
	        ms[m], orig ? " (QuartzCore's original instructions)" : "",
	        __atomic_load_n(&st.rn, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.sf, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.mk, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.bl, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.drd, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.fb, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.lv, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.gr, __ATOMIC_RELAXED),
	        __atomic_load_n(&st.dr, __ATOMIC_RELAXED));
	for (i = 0; i < 9; i++)
		fprintf(out, "%s%u", i ? "," : "",
		        __atomic_load_n(&st.dir_rej[i], __ATOMIC_RELAXED));
	fprintf(out,
	        "; settings: BlurStrength %d, Saturation %d, NoiseStrength "
	        "%d, Contrast %d, Intensity %d.\n",
	        __atomic_load_n(&cfg.strength, __ATOMIC_RELAXED),
	        __atomic_load_n(&cfg.saturation, __ATOMIC_RELAXED),
	        __atomic_load_n(&cfg.noise, __ATOMIC_RELAXED),
	        __atomic_load_n(&cfg.contrast, __ATOMIC_RELAXED),
	        __atomic_load_n(&cfg.intensity, __ATOMIC_RELAXED));
}
static void
krem(FILE *out)
{
	uint32_t w[4];
	size_t i;
	for (i = 0; QRDY && i < 4; i++)
		if (HKD(i))
			mkd_server_patch(AT(qa[i]), pro + i * 4, 4);
	__atomic_store_n(&mode, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&trace_enabled, env_flag("MKD_KAWASE_TRACE"),
	                 __ATOMIC_RELAXED);
	purge_lc();
	mkd_kawase_report(out);
}
static void
serve_req(void *ctx)
{
	char id[128], cmd[1024], rep[PATH_MAX], ack[PATH_MAX + 4], *rc, *rr;
	FILE *f;
	if ((void)ctx, __atomic_load_n(&rstop, __ATOMIC_RELAXED) ||
	                       !(f = fopen(reqp, "r")))
		return;
	if (!RL(f, id) || !RL(f, cmd) || !RL(f, rep)) {
		fclose(f);
		return;
	}
	fclose(f);
	*strchr(id, '\n') = *strchr(cmd, '\n') = *strchr(rep, '\n') = 0;
	if (EQ(id, lastid))
		return;
	if (!(rc = strdup(cmd)) || !(rr = strdup(rep)))
		abort();
	strlcpy(lastid, id, 128);
	snprintf(ack, sizeof(ack), "%s.ack", rep);
	if ((f = fopen(ack, "w")))
		fclose(f);
	dispatch_group_enter(mkd_calls()),
		dispatch_async(dispatch_get_main_queue(), ^{
		  menubar_run(rc, assets, rr), free(rc), free(rr),
			  dispatch_group_leave(mkd_calls());
		});
}
__attribute__((constructor)) static void
chan_listen(void)
{
	Dl_info di;
	char p[PATH_MAX], *s;
	FILE *f;
	__atomic_store_n(&trace_enabled, env_flag("MKD_KAWASE_TRACE"),
	                 __ATOMIC_RELAXED);
	if (!dladdr((void *)chan_listen, &di) || !di.dli_fname ||
	    (strlcpy(p, di.dli_fname, PATH_MAX), !(s = strrchr(p, '.'))))
		return;
	*s = 0;
	snprintf(reqp, PATH_MAX, "%s.request", p);
	if ((f = fopen(reqp, "r")))
		RL(f, lastid) ? (*strchr(lastid, '\n') = 0) : 0, fclose(f);
	if (!(s = strrchr(p, '/')) ||
	    (*s = 0, snprintf(assets, PATH_MAX, "%s/panel", p),
	     (dfd = open(p, O_EVTONLY)) < 0))
		return;
	rque = dispatch_queue_create("org.makde.menubar", 0);
	if (!(rsrc = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, dfd,
	                                    DISPATCH_VNODE_WRITE, rque)))
		abort();
	dispatch_source_set_event_handler_f(rsrc, serve_req);
	dispatch_source_set_cancel_handler(rsrc, ^{
	  close(dfd), dfd = -1, dispatch_release(rsrc), dispatch_release(rque),
		      rsrc = 0, rque = 0, dispatch_group_leave(mkd_calls());
	});
	dispatch_group_enter(mkd_calls());
	dispatch_resume(rsrc);
}
static int
rearm(void)
{
	__block int cl;
	void (^b)(void) = ^{
	  if ((pend && mkd_unload_rearm(&pend)) || (!pend && !rsrc))
		  __atomic_store_n(&rstop, 0, __ATOMIC_RELAXED), chan_listen();
	  cl = pend;
	};
	return pthread_main_np() ? b() :
	                           dispatch_sync(dispatch_get_main_queue(), b),
	       cl;
}
static int
retired(void)
{
	struct Local *nx;
	uint32_t w[4];
	size_t i;
	if (mkd_window_drag_installed() || mkd_style_installed())
		return 0;
	for (i = 0; QRDY && i < 4; i++)
		if (HKD(i))
			return 0;
	for (i = 0; i < nlc; i++)
		cleantex(&lc[i], lc[i].it);
	for (i = 0; i < npl * 3; i++)
		mkd_rel(pl[i / 3].pso[i % 3]);
	for (i = 0; i < nns; i++)
		mkd_rel(ns[i].tex);
	if (nlc = npl = nns = 0, memset(pl, 0, sizeof(pl)), keyok)
		pthread_key_delete(lockey);
	for (; locs; nx = locs->next, free(locs), locs = nx)
		;
	mkd_style_destroy();
	return 1;
}
static int
execute(const char *cmd, FILE *out)
{
	static const char bset[] =
		"Blur settings are KWin's: BlurStrength 1-15, Saturation "
		"0-10000, NoiseStrength 0-14, Contrast 0-10000, Intensity "
		"0-10000";
	static const int hi[5] = { 15, 10000, 14, 10000, 10000 };
	const char *e = 0;
	uint32_t w[4];
	int a[5], sv[5] = { 15, 1000, 5, 1000, 1000 }, n, m, old_it;
	char vb[32], tl;
	size_t i;
	if (rearm())
		return FAIL(out, "WindowServer runtime is retiring");
	if (EQ(cmd, "retire")) {
		if ((mkd_server_cmd(cmd, out, &e), e) ||
		    (mkd_style_retire(&e), e) ||
		    (mkd_server_patch_clear(), krem(out), FP_(out, e)))
			return e ? FAIL(out, e) : 1;
		if (!pend && rsrc) {
			__atomic_store_n(&rstop, 1, __ATOMIC_RELAXED);
			dispatch_source_cancel(rsrc);
		}
		return mkd_unload_later((void *)chan_listen, 0, mkd_calls(),
		                         retired, &pend) ?
		               (fputs("PASS: WindowServer runtime retiring "
		                      "after outstanding calls.\n",
		                      out),
		                0) :
		               FAIL(out, "Cannot schedule WindowServer "
		                         "runtime retirement");
	}
	if (!strncmp(cmd, "outputs-retire ", 15) && mkd_style_installed() &&
	    mkd_style_retire(&e))
		return FAIL(out,
		            e ? e : "Cannot restore native menu-bar style");
	if (mkd_server_cmd(cmd, out, &e))
		return e ? FAIL(out, e) : 0;
	if (mkd_style_cmd(cmd, out, &e))
		return e ? FAIL(out, e) : 0;
	if (EQ(cmd, "kawase-off")) {
		mkd_server_patch_clear();
		krem(out);
		return FP_(out, e);
	}
	if (EQ(cmd, "kawase-status")) {
		mkd_kawase_report(out);
		return 0;
	}
	if (EQ(cmd, "kawase-trace")) {
		__atomic_store_n(&trace_enabled, 1, __ATOMIC_RELAXED);
		pthread_mutex_lock(&slk);
		fprintf(out, "%zu marked backdrop(s), oldest first:\n", cn);
		for (i = 0; i < cn; i++)
			fputs(calls[(nc + 64 - cn + i) % 64], out);
		pthread_mutex_unlock(&slk);
		return 0;
	}
	if (sscanf(cmd, "%31s", vb) != 1 ||
	    !(EQ(vb, "kawase-on") || EQ(vb, "kawase-passive"))) {
		fprintf(out, "ERROR: Unknown command: %s\n", cmd);
		return 1;
	}
	old_it = sit[__atomic_load_n(&cfg.strength, __ATOMIC_RELAXED) - 1];
	n = sscanf(cmd + strlen(vb), "%d %d %d %d %d %c", a, a + 1, a + 2,
	           a + 3, a + 4, &tl);
	if (n == 5 || n == 3)
		sv[0] = a[0], sv[1] = n == 5 ? a[1] : a[1] * 10, sv[2] = a[2],
		n == 5 ? (sv[3] = a[3], sv[4] = a[4]) : 0;
	else if (n > 0)
		return FAIL(out, "kawase takes 0, 3 or 5 integers");
	for (i = 0; i < 5; i++)
		if (sv[i] < !i || sv[i] > hi[i])
			return FAIL(out, bset);
	__atomic_store_n(&cfg.strength, sv[0], __ATOMIC_RELAXED);
	__atomic_store_n(&cfg.saturation, sv[1], __ATOMIC_RELAXED);
	__atomic_store_n(&cfg.noise, sv[2], __ATOMIC_RELAXED);
	__atomic_store_n(&cfg.contrast, sv[3], __ATOMIC_RELAXED);
	__atomic_store_n(&cfg.intensity, sv[4], __ATOMIC_RELAXED);
	if (sit[sv[0] - 1] != old_it)
		purge_lc();
	if (!QRDY)
		return FAIL(
			out,
			"QuartzCore symbols or instructions did not match");
	for (i = 0; i < 4; i++)
		if (!HKD(i) && memcmp(AT(qa[i]), pro + i * 4, 16))
			return FAIL(out, "QuartzCore hook instructions "
			                 "changed after resolution");
		else if (!*sr[i] && (e = mkd_code_continuation_err(
					     pro + i * 4, qa[i] + 16, sr[i],
					     "QuartzCore")))
			return FAIL(out, e);
	flush_fn = ptrauth_sign_unauthenticated(
		(void *)qa[4], ptrauth_key_function_pointer, 0);
	stop_fn = ptrauth_sign_unauthenticated(
		(void *)qa[5], ptrauth_key_function_pointer, 0);
	float_fn = ptrauth_sign_unauthenticated(
		(void *)qa[6], ptrauth_key_function_pointer, 0);
	create_fn = ptrauth_sign_unauthenticated(
		(void *)qa[7], ptrauth_key_function_pointer, 0);
	rel_fn = ptrauth_sign_unauthenticated((void *)qa[8],
	                                      ptrauth_key_function_pointer, 0);
	bnds_fn = ptrauth_sign_unauthenticated(
		(void *)qa[9], ptrauth_key_function_pointer, 0);
	__atomic_store_n(&trace_enabled, env_flag("MKD_KAWASE_TRACE"),
	                 __ATOMIC_RELAXED);
	if (!__atomic_load_n(&mode, __ATOMIC_RELAXED)) {
		memset(&st, 0, sizeof(st));
		bdn = 0;
		memset(bdf, 0, sizeof(bdf));
		pthread_mutex_lock(&slk);
		cn = nc = 0;
		pthread_mutex_unlock(&slk);
	}
	m = vb[7] == 'o' ? MKD_KAWASE_ACTIVE : MKD_KAWASE_PASSIVE;
	for (mkd_server_patch_clear(),
	     __atomic_store_n(&mode, m, __ATOMIC_RELAXED), i = 0;
	     i < 4; i++)
		if (!HKD(i))
			mkd_server_patch(AT(qa[i]), w, 4);
	return FP_(out, e) ? 1 : (mkd_kawase_report(out), 0);
}
int
menubar_run(const char *cmd, const char *path, const char *rep)
{
	char part[PATH_MAX];
	FILE *out;
	void *pool;
	int rc;
	if ((void)path, snprintf(part, PATH_MAX, "%s.part", rep) >= PATH_MAX ||
	                        !(out = fopen(part, "w")))
		return 1;
	pool = objc_autoreleasePoolPush();
	rc = execute(cmd, out);
	objc_autoreleasePoolPop(pool);
	fclose(out);
	rename(part, rep);
	return rc;
}
const char *
mkd_menubar_rearm(const char *cmd, const char *arg)
{
	return (void)cmd, (void)arg,
	       rearm() ? "ERROR: WindowServer runtime is retiring\n" :
	                 "PASS\n";
}
