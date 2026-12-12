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
#define ADD(c, x) __atomic_add_fetch(&(c), (x), __ATOMIC_RELAXED)
#define L(v) __atomic_load_n(&(v), __ATOMIC_RELAXED)
#define ST(v, x) __atomic_store_n(&(v), (x), __ATOMIC_RELAXED)
#define MN(a, b) ((a) < (b) ? (a) : (b))
#define MX(a, b) ((a) > (b) ? (a) : (b))
#define AT(a) ((uint32_t *)(a))
#define FLD(b, o) (*(const uint64_t *)((uintptr_t)(b) + (o)))
#define FP(b, o) ((void *)FLD((b), (o)))
#define FO(b, o) ((id)FP((b), (o)))
#define PAF ptrauth_key_function_pointer
#define QFN(i) ptrauth_sign_unauthenticated((void *)qa[i], PAF, 0)
#define LSZ(n, i) MX(1, (i) ? (int)lround((n) / (double)(1 << (i))) : (n))
#define H0(R, o, s) ((R (*)(id, SEL))objc_msgSend)((o), hs[s])
#define H1(R, o, s, A, a) ((R (*)(id, SEL, A))objc_msgSend)((o), hs[s], (a))
#define H2(R, o, s, A, a, B, b) \
        ((R (*)(id, SEL, A, B))objc_msgSend)((o), hs[s], a, b)
#define H3(R, o, s, A, a, B, b, C, c) \
        ((R (*)(id, SEL, A, B, C))objc_msgSend)((o), hs[s], (a), (b), (c))
#define TD(t, o) ((o)[0] = (int)H0(U, (t), 3), (o)[1] = (int)H0(U, (t), 4))
#define LK(m) pthread_mutex_lock(&(m))
#define UL(m) pthread_mutex_unlock(&(m))
#define ENT dispatch_group_enter(mak4_calls())
#define LV dispatch_group_leave(mak4_calls())
#define VIS __attribute__((used, visibility("hidden")))
#define QRDY (dispatch_once_f(&qonce, 0, qinit), resolved)
#define HKD(i)                                         \
        (mak4_code_jump_words(w, (const void *)se[i]), \
         !memcmp(AT(qa[i]), w, 16))
#define GAUSS(n)                                             \
        ((n) && FLD(n, 16) && FLD(FLD(n, 16), 64) &&         \
         (uint64_t)ptrauth_strip(FP(FLD(FLD(n, 16), 64), 0), \
                                 ptrauth_key_asda) == qa[11])
#define NF(s) MSG1(id, lib, "newFunctionWithName:", id, STR(s))
#define FAIL(o, e) (fprintf((o), "ERROR: %s\n", (e)), 1)
#define FP_(o, e) (((e) || ((e) = mak4_server_patch_error())) ? FAIL(o, e) : 0)
#define RL(f, s) (fgets((s), (int)sizeof(s), (f)) && strchr((s), '\n'))
#define EQ(a, b) (!strcmp((a), (b)))
#define PCLR mak4_server_patch_clear
#define MQ dispatch_get_main_queue()
typedef unsigned long U;
typedef struct {
	U x, y, z, w, h, d;
} MReg;
typedef struct {
	double x, y, w, h, n, f;
} MVp;
static const char hnames[] =
	"renderPassDescriptor\0colorAttachments\0objectAtIndexedSubscript:\0"
	"width\0height\0setTexture:\0setLoadAction:\0setStoreAction:\0"
	"renderCommandEncoderWithDescriptor:\0setRenderPipelineState:\0"
	"setViewport:\0setVertexBytes:length:atIndex:\0"
	"setFragmentBytes:length:atIndex:\0setFragmentTexture:atIndex:\0"
	"drawPrimitives:vertexStart:vertexCount:\0endEncoding\0";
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
	"\n#define F2 float2\n#define T2 texture2d<float>\n#define X consta"
	"nt\n#define A V i[[stage_in]],T2 t[[texture(0)]]\n#define B X U&u["
	"[buffer(0)]]\n#define C X K&c[[buffer(1)]]\nstruct V{F4 p[[positio"
	"n]];F2 u;};struct R{F2 o,s;};struct U{F2 h;float f;F2 a,b;};struct"
	" K{float4x4 m;F4 k;F2 a,b;int2 o;uint x,n,z;};\nvertex V fill(uint"
	" i[[vertex_id]],X R&r[[buffer(0)]]){F2 q=F2((i<<1)&2,i&2);return{F"
	"4(q*2-1,0,1),r.o+F2(q.x,1-q.y)*r.s};}\nF4 at(T2 t,F2 u,F2 a,F2 b){"
	"constexpr sampler s(filter::linear,address::clamp_to_edge);return "
	"t.sample(s,clamp(u,a,b));}\n#define S(v) at(t,(v),u.a,u.b)\nfragme"
	"nt F4 down(A,B){F2 h=u.h*u.f,g=F2(h.x,-h.y);return(S(i.u)*4+S(i.u-"
	"h)+S(i.u+h)+S(i.u+g)+S(i.u-g))/8;}\nF4 upf(F2 v,T2 t,X U&u){F2 h="
	"u.h*u"
	".f;return(S(v+F2(-h.x*2,0))+S(v+F2(-h.x,h.y))*2+S(v+F2(0,h.y*2))+S"
	"(v+F2(h.x,h.y))*2+S(v+F2(h.x*2,0))+S(v+F2(h.x,-h.y))*2+S(v+F2(0,-h"
	".y*2))+S(v+F2(-h.x,-h.y))*2)/12;}\nfragment F4 up(A,B){return upf("
	"i.u,t,u);}\nfragment F4 last(A,T2 n[[texture(1)]],B,C){F4 p=upf(i."
	"u,t,u);if(c.x)p=c.m*p+c.k;if(c.n){if(c.z)p=saturate(p);p.rgb+=n.re"
	"ad(uint2((int2(floor(i.p.xy))+c.o)&255)).r;}return p;}\nfragment F"
	"4 copy(A,C){return at(t,i.u,c.a,c.b);}\n";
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
	uint64_t bh, bl, ch, ph, pl;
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
struct Cap {
	uint64_t src, lay;
	int b[4], c[4], l[2];
	double r;
};
struct Lvl {
	void *q;
	U fmt;
	int w, h, it;
	id tex[9], rp[9], drp;
	struct Cap cap;
};
static struct {
	id dev, pso[4];
	U fmt;
	int fail, lim;
} pl[8];
static struct {
	id dev, tex;
	int str;
} ns[16];
static struct Lvl lc[32];
const int *mak4_kd;
unsigned mak4_kpc;
static SEL hs[16];
static dispatch_once_t qonce;
static uintptr_t qa[17], rsite[5];
static int resolved, mode, keyok, dfd = -1, rstop, pend, trace_enabled,
				  capture_enabled;
static struct Mak4KawaseSettings cfg = { 15, 1000, 5, 1000, 1000 };
static struct {
	unsigned rn, sf, mk, bl, fb, lv, gr, dr;
	uint64_t ct, ft;
} st;
static void (*flush_fn)(void *), (*stop_fn)(void *);
static double (*float_fn)(void *, unsigned, double);
static void *(*create_fn)(void *, int, const int *, uint32_t, CFStringRef);
static void (*rel_fn)(void *, void *), (*bnds_fn)(uint64_t, int *);
static pthread_mutex_t slk = PTHREAD_MUTEX_INITIALIZER,
		       glk = PTHREAD_MUTEX_INITIALIZER;
static char calls[64][160], reqp[PATH_MAX], assets[PATH_MAX], lastid[128];
static size_t cn, nc, npl, nns, nlc;
static uint64_t bdf[32];
static unsigned bdn;
static pthread_key_t lockey;
static struct {
	Class cls;
	ptrdiff_t off;
	int has;
} enc_iv[4];
static size_t nenc;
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
	return LK(slk), l->next = locs, locs = l, UL(slk), l;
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
	                        PAF)) ||
	            !dladdr(a, &di) || !di.dli_fname ||
	            !strstr(di.dli_fname, "/QuartzCore.framework/") ||
	            !EQ(strrchr(di.dli_fname, '/'), "/QuartzCore") ||
	            !(h = di.dli_fbase) || h->magic != MH_MAGIC_64 ||
	            h->cputype != CPU_TYPE_ARM64)
		return;
	for (cp = (const char *)(h + 1), en = cp + h->sizeofcmds, i = 0;
	     i < h->ncmds; i++, cp += c->cmdsize) {
		c = (const void *)cp;
		if ((size_t)(en - cp) < sizeof(*c) ||
		    c->cmdsize < sizeof(*c) || c->cmdsize > (size_t)(en - cp))
			return;
		if (c->cmd == LC_SYMTAB && c->cmdsize >= sizeof(*sy))
			sy = (const void *)c;
		if (c->cmd != LC_SEGMENT_64 || c->cmdsize < sizeof(*g))
			continue;
		g = (const void *)c, sc = (const void *)(g + 1);
		if (g->nsects > (c->cmdsize - sizeof(*g)) / sizeof(*sc))
			return;
		it = EQ(g->segname, "__TEXT"),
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
	p = sl + lk->vmaddr - lk->fileoff, n = (const void *)(p + sy->symoff);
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
				qs[k] = p + sl,
				qe[k] = sc->addr + sc->size + sl, fd++;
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
		             (uintptr_t)ptrauth_strip(FP(qs[v0], 0x10 + v1),
		                                      PAF) !=
		                     qs[vc[k * 3 + 2]]))
			return;
		t = rc[k * 2 + 1] ? qs[rc[k * 2 + 1]] : 0;
		for (r = 0, p = qs[rc[k * 2]] + (t ? 0 : 4); p < qe[rc[k * 2]];
		     p += 4)
			if (t ? (uintptr_t)mak4_arm64_bl(AT(p)) == t :
			        AT(p)[-1] == 0xf2e67f10u &&
			                    *AT(p) == 0xd73f0910u)
				r = r ? (uintptr_t)-1 : p + 4;
		if (!(rsite[k] = r) || r == (uintptr_t)-1)
			return;
	}
	pthread_key_create(&lockey, 0) ? abort() : (void)0;
	for (k = 0, qp = hnames; k < 16; k++, qp += strlen(qp) + 1)
		hs[k] = sel_registerName(qp);
	memcpy(qa, qs, sizeof(qa)), qa[10] += 16, qa[11] += 16,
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
static void
cleantex(struct Lvl *s, int n)
{
	while (n >= 0)
		mak4_rel(s->tex[n]), mak4_rel(s->rp[n]), n--;
	mak4_rel(s->drp), mak4_rel((id)(void *)s->cap.src);
}
static int
buf_busy(id bf)
{
	Class c = object_getClass(bf);
	size_t i;
	ptrdiff_t off = 0;
	int has = 0;
	Ivar iv;
	const char *te;
	LK(glk);
	for (i = 0; i < nenc; i++)
		if (enc_iv[i].cls == c)
			return has = enc_iv[i].has, off = enc_iv[i].off,
			       UL(glk),
			       has && *(id const *)((const char *)bf + off) !=
			                       nil;
	iv = class_getInstanceVariable(c, "_currentCommandEncoder");
	te = iv ? ivar_getTypeEncoding(iv) : 0;
	has = iv && (!te || te[0] == '@' || te[0] == '^');
	off = has ? ivar_getOffset(iv) : 0;
	if (nenc < 4)
		enc_iv[nenc].cls = c, enc_iv[nenc].off = off,
		enc_iv[nenc].has = has, nenc++;
	return UL(glk), has && *(id const *)((const char *)bf + off) != nil;
}
static void
scale_dilate(const int in[4], int iw, int ih, int ow, int oh, double pad,
             int out[4])
{
	double sx = (double)ow / iw, sy = (double)oh / ih;
	int x0 = MX(0, (int)floor(in[0] * sx - pad)),
	    y0 = MX(0, (int)floor(in[1] * sy - pad)),
	    x1 = MN(ow, (int)ceil((in[0] + in[2]) * sx + pad)),
	    y1 = MN(oh, (int)ceil((in[1] + in[3]) * sy + pad));
	x0 = MN(x0, ow - 1), y0 = MN(y0, oh - 1);
	out[0] = x0, out[1] = y0;
	out[2] = MX(1, x1 - x0), out[3] = MX(1, y1 - y0);
}
static void
defer_free(id buf, id obj, struct Lvl *ev)
{
	id blk = (id) ^ (id d) {
		(void)d, ev ? (cleantex(ev, ev->it), free(ev)) : mak4_rel(obj),
			LV;
	};
	ENT, MV1(buf, "addCompletedHandler:", id, blk);
}
static void
pass(id buf, id pso, id fr, const float *uv, const int *us, id rp, id to,
     int tx, int ty, const int *ts, float off, const struct Colour *col, id nt,
     int pr)
{
	float fw = H0(U, fr, 3), fh = H0(U, fr, 4), hx = .5f / fw,
	      hy = .5f / fh;
	float u[8] = {
		hx, hy, off, 0, hx, hy, (us[0] - .5f) / fw, (us[1] - .5f) / fh
	};
	id a = H1(id, H0(id, rp, 1), 2, U, 0), e;
	if (to)
		H1(void, a, 5, id, to);
	H1(void, a, 6, U, pr ? 1 : 0);
	e = H1(id, buf, 8, id, rp);
	if (to)
		H1(void, a, 5, id, 0);
	H1(void, e, 9, id, pso), H2(void, e, 13, id, fr, U, 0);
	H1(void, e, 10, MVp, ((MVp){ tx, ty, ts[0], ts[1], 0, 1 }));
	H3(void, e, 11, const void *, uv, U, 16, U, 0);
	H3(void, e, 12, const void *, u, U, 32, U, 0);
	col ? H3(void, e, 12, const void *, col, U, 128, U, 1) : (void)0;
	nt ? H2(void, e, 13, id, nt, U, 1) : (void)0;
	H3(void, e, 14, U, 3, U, 0, U, 3), H0(void, e, 15);
}
static void *
blur(struct Local *l, void *cx, void *sf, const int td[2], double rat,
     uint32_t fl, uint64_t lay)
{
	static const double lm[3] = { .2126, .7152, .0722 };
	static const char *const pn[4] = { "down", "up", "last", "copy" };
	static const char np[] = "newRenderPipelineStateWithDescriptor:error:";
	static const char rr[] =
		"replaceRegion:mipmapLevel:withBytes:bytesPerRow:";
	static uint8_t vals[65536];
	id sr = FO(sf, 0xb0), dv, bf, tg, *pso = 0, lib, pd, vf, ff, nt = 0;
	void *ds = FP(cx, 0x2e8), *out, *cq;
	const int *b = (const int *)((char *)sf + 0x38),
		  *d = ds ? (const int *)((char *)ds + 0x38) : 0, *dr, *bx;
	struct Colour cl;
	struct Cap cap;
	struct Lvl lv0, *ev, *lp;
	struct timeval tv;
	U fmt;
	float r[4], sw = td[0], sh = td[1], off, kw, kh;
	double rx, ry, cd, vv, sv;
	uint32_t a[344], x[34], v, rn = 344;
	int32_t wd;
	size_t ix, exact = (size_t)-1, compat = (size_t)-1, old = (size_t)-1,
		   onq = 0;
	int val = L(cfg.strength), ns0 = L(cfg.noise), sz[9][2], uq[9][4],
	    dq[9][4], it, lim, x0, y0, x1, y1, w, h, lw, lh, d2[2], kp = 0, pt,
	    rw, rh, c[4], q[4], bx0[4], i, k, j,
	    snap = L(capture_enabled) || mak4_kd != NULL;
	uint64_t gs, shp;
	if ((l->rf = !sr || !ds || !(rat > 0) || !isfinite(rat) ? "no source" :
	             val < 1 || val > 15 ? "no strength" :
	                                   0))
		return 0;
	it = sit[val - 1], off = soff[val - 1], x0 = MX(b[0], d[0]),
	y0 = MX(b[1], d[1]);
	x1 = MN(MN(b[0] + b[2], d[0] + d[2]), b[0] + td[0]);
	y1 = MN(MN(b[1] + b[3], d[1] + d[3]), b[1] + td[1]);
	lw = MX(1, (int)lround((w = x1 - x0) / rat));
	lh = MX(1, (int)lround((h = y1 - y0) / rat)), dv = MID(sr, "device");
	if ((l->rf = x1 <= x0 || y1 <= y0  ? "outside destination" :
	             !(bf = FO(cx, 0xf58)) ? "no command buffer" :
	                                     0))
		return 0;
	LK(glk);
	for (lim = 0, ix = 0; ix < npl; ix++)
		if (pl[ix].dev == dv && pl[ix].lim) {
			lim = pl[ix].lim;
			break;
		}
	UL(glk);
	if (!lim)
		lim = MSG1(BOOL, dv, "supportsFamily:", long, 1003) ? 16384 :
		                                                      8192;
	if (lw + 63 > lim || lh + 63 > lim)
		return l->rf = "past texture limit", (void *)0;
	c[0] = x0, c[1] = y0, c[2] = w, c[3] = h;
	out = create_fn(cx, 1, c, fl, 0), tg = out ? FO(out, 0xb0) : 0;
	fmt = tg ? MSG(U, tg, "pixelFormat") : 0, tg ? TD(tg, d2) : 0;
	cap = (struct Cap){
		snap ? (uint64_t)sr : 0, lay, { 0 }, { 0 }, { lw, lh }, rat
	};
	memcpy(cap.b, b, 16), memcpy(cap.c, c, 16), LK(glk);
	for (ix = 0; tg && !pso && ix < npl; ix++)
		pl[ix].dev == dv &&pl[ix].fmt == fmt ?
			(pso = pl[ix].fail ? 0 : pl[ix].pso, ix = 9) :
			0;
	if (tg && ix <= npl && npl < 8) {
		ix = npl++, pl[ix].dev = dv, pl[ix].fmt = fmt, pl[ix].fail = 1,
		pl[ix].lim = lim;
		if ((lib = MSG3(id, dv, "newLibraryWithSource:options:error:",
		                id, STR(shaders), id, 0, id *, 0))) {
			for (vf = NF("fill"), pl[ix].fail = 0, k = 0; k < 4;
			     k++)
				pd = MC("MTLRenderPipelineDescriptor", "new"),
				ff = NF(pn[k]),
				MV1(pd, "setVertexFunction:", id, vf),
				MV1(pd, "setFragmentFunction:", id, ff),
				MV1(H1(id, H0(id, pd, 1), 2, U, 0),
				    "setPixelFormat:", U, fmt),
				pl[ix].pso[k] =
					MSG2(id, dv, np, id, pd, id *, 0),
				mak4_rel(ff), mak4_rel(pd),
				pl[ix].fail |= !pl[ix].pso[k];
			mak4_rel(vf), mak4_rel(lib);
		}
		pso = pl[ix].fail ? 0 : pl[ix].pso;
	}
	if (!pso || d2[0] < w || d2[1] < h || it > 8)
		goto fail_ul;
	cq = (void *)MID(bf, "commandQueue"), rw = (lw + 63) & ~63,
	rh = (lh + 63) & ~63;
	for (ix = 0; ix < nlc; ix++)
		if (lp = &lc[ix], lp->q == cq && lp->fmt == fmt &&
		                          lp->w == rw && lp->h == rh &&
		                          lp->it == it) {
			compat = ix;
			if (cap.lay && lp->cap.lay == cap.lay) {
				exact = ix;
				break;
			}
		} else if (lp->q == cq)
			old = old == (size_t)-1 ? ix : old, onq++;
	if ((ix = exact != (size_t)-1 ? exact : compat) != (size_t)-1) {
		lp = &lc[ix], lv0 = *lp;
		kp = snap && cap.lay && !memcmp(&lv0.cap, &cap, sizeof(cap));
		if (!kp) {
			if (snap)
				CFRetain(sr);
			if (lv0.cap.src)
				defer_free(bf, (id)(void *)lv0.cap.src, 0);
			lv0.cap = cap;
		}
		memmove(lp, lp + 1, (nlc - ix - 1) * sizeof(*lp)),
			lc[nlc - 1] = lv0;
		goto got_lv;
	}
	if (nlc == 32 && !onq)
		goto fail_ul;
	ADD(st.lv, 1), lv0 = (struct Lvl){ cq,    fmt,   rw, rh, it,
	                                   { 0 }, { 0 }, 0,  cap };
	for (snap ? (void)CFRetain(sr) : (void)0, k = 0; k <= it; k++) {
		id a0;
		if (!(lv0.tex[k] = newtex(dv, fmt, (U)(rw >> k), (U)(rh >> k),
		                          5, 1)) ||
		    !(lv0.rp[k] = MC("MTLRenderPassDescriptor", "new")))
			goto fail_tx;
		a0 = H1(id, H0(id, lv0.rp[k], 1), 2, U, 0);
		H1(void, a0, 5, id, lv0.tex[k]), H1(void, a0, 7, U, 1);
	}
	if (!(lv0.drp = MC("MTLRenderPassDescriptor", "new"))) {
		k = it + 1;
		goto fail_tx;
	}
	H1(void, H1(id, H0(id, lv0.drp, 1), 2, U, 0), 7, U, 1);
	if ((onq >= 16 || nlc == 32) && old != (size_t)-1) {
		if (!(ev = malloc(sizeof(*ev))))
			goto fail_tx;
		*ev = lc[old], defer_free(bf, 0, ev),
		memmove(&lc[old], &lc[old + 1], (--nlc - old) * sizeof(*lc));
	}
	nlc < 32 ? (void)(lc[nlc++] = lv0) : (void)0;
got_lv:
	for (ix = 0; ix < nns && !(ns[ix].dev == dv && ns[ix].str == ns0);
	     ix++)
		;
	if (ix < nns)
		nt = ns[ix].tex;
	else if (nns < 16) {
		ix = nns++, ns[ix].dev = dv, ns[ix].str = ns0,
		memset(vals, 0, 65536);
		if (ns0 > 0) {
			gettimeofday(&tv, 0),
				wd = (int32_t)(tv.tv_usec / 1000);
			for (a[0] = (uint32_t)(wd ? wd : (wd = 1)), i = 1;
			     i < 31; i++)
				wd = 16807 * (wd % 127773) -
				     2836 * (wd / 127773),
				a[i] = (uint32_t)(wd < 0 ? (wd += 2147483647) :
				                           wd);
			for (; i < 344; i++)
				a[i] = i < 34 ? a[i - 31] :
				                a[i - 31] + a[i - 3];
			for (memcpy(x, a + 310, 136), i = 0; i < 65536; i++)
				v = x[(rn - 31) % 34] + x[(rn - 3) % 34],
				x[rn++ % 34] = v,
				vals[i] = (uint8_t)((v >> 1) % ns0);
		}
		if ((nt = ns[ix].tex = newtex(dv, 10, 256, 256, 1, 0)))
			MSG4(void, nt, rr, MReg,
			     ((MReg){ 0, 0, 0, 256, 256, 1 }), U, 0,
			     const void *, vals, U, 256);
	}
	UL(glk), memset(&cl, 0, sizeof(cl)), cd = L(cfg.contrast) / 1e3;
	vv = L(cfg.intensity) / 1e3, sv = L(cfg.saturation) / 1e3;
	cl.lo[0] = (x0 - b[0] + .5f) / sw, cl.lo[1] = (y0 - b[1] + .5f) / sh;
	cl.hi[0] = (x1 - b[0] - .5f) / sw, cl.hi[1] = (y1 - b[1] - .5f) / sh;
	cl.o[0] = x0, cl.o[1] = y0, cl.ns = ns0 > 0,
	cl.mx = cd != 1 || vv != 1 || sv != 1;
	cl.nm = fmt != 115 && fmt != 125 && fmt != 92 && fmt != 93;
	for (k = 0; cl.mx && k < 3; cl.m[12 + k] = vv * (1 - cd) * .5, k++)
		for (cl.m[15] = 1, j = 0; j < 3; j++)
			cl.m[j * 4 + k] =
				vv * cd * ((1 - sv) * lm[j] + (k == j) * sv);
	if ((gs = FLD(cx, 0x2d8)) && (shp = FLD(gs, 8)))
		bnds_fn(shp, q), q[2] += q[0], q[3] += q[1],
			q[0] = MX(x0, q[0]), q[1] = MX(y0, q[1]),
			q[2] = MN(x1, q[2]) - q[0], q[3] = MN(y1, q[3]) - q[1],
			q[2] > 0 && q[3] > 0 ? (memcpy(c, q, 16), 0) :
					       (c[2] = c[3] = 1);
	flush_fn(cx), stop_fn(cx), bf = FO(cx, 0xf58);
	if (!bf || MSG(U, bf, "status") > 1 || buf_busy(bf))
		return rel_fn(cx, out), l->rf = "busy command buffer",
		                        (void *)0;
	for (i = 0; i <= it; i++)
		sz[i][0] = LSZ(lw, i), sz[i][1] = LSZ(lh, i);
	q[0] = q[1] = 0, q[2] = lw, q[3] = lh, rx = (double)lw / w,
	ry = (double)lh / h;
	if (kp)
		dr = mak4_kd ? mak4_kd : c,
		q[0] = MX(0, (int)floor((dr[0] - x0) * rx) - 1),
		q[1] = MX(0, (int)floor((dr[1] - y0) * ry) - 1),
		q[2] = MN(lw, (int)ceil((dr[0] + dr[2] - x0) * rx) + 1) - q[0],
		q[3] = MN(lh, (int)ceil((dr[1] + dr[3] - y0) * ry) + 1) - q[1];
	bx0[0] = c[0] - x0, bx0[1] = c[1] - y0, bx0[2] = c[2], bx0[3] = c[3];
	scale_dilate(bx0, w, h, sz[1][0], sz[1][1], off + 2.0, uq[1]);
	for (k = 2; k <= it; k++)
		scale_dilate(uq[k - 1], sz[k - 1][0], sz[k - 1][1], sz[k][0],
		             sz[k][1], off + 2.0, uq[k]);
	memcpy(dq[it], uq[it], sizeof(dq[it]));
	for (k = it - 1; k >= 1; k--)
		scale_dilate(dq[k + 1], sz[k + 1][0], sz[k + 1][1], sz[k][0],
		             sz[k][1], 0.5 * off + 2.0, dq[k]);
	ADD(st.ct, (uint64_t)q[2] * q[3]), ADD(st.ft, (uint64_t)lw * lh);
	(pt = q[2] < lw || q[3] < lh) ? ADD(mak4_kpc, 1) : 0;
	r[0] = (float)(x0 - b[0] + q[0] / rx) / sw,
	r[1] = (float)(y0 - b[1] + q[1] / ry) / sh;
	r[2] = (float)(q[2] / rx) / sw, r[3] = (float)(q[3] / ry) / sh;
	pass(bf, pso[3], sr, r, td, lv0.rp[0], 0, q[0], q[1], q + 2, 0, &cl, 0,
	     pt);
	for (i = 0; i < 2 * it - 1; i++)
		k = i < it ? i : 2 * it - i, j = i < it ? k + 1 : k - 1,
		bx = i < it ? dq[j] : uq[j], kw = (float)H0(U, lv0.tex[k], 3),
		kh = (float)H0(U, lv0.tex[k], 4), sw = (float)sz[k][0] / kw,
		sh = (float)sz[k][1] / kh,
		r[0] = sw * ((float)bx[0] / sz[j][0]),
		r[1] = sh * ((float)bx[1] / sz[j][1]),
		r[2] = sw * ((float)bx[2] / sz[j][0]),
		r[3] = sh * ((float)bx[3] / sz[j][1]),
		pass(bf, pso[i >= it], lv0.tex[k], r, sz[k], lv0.rp[j], 0,
		     bx[0], bx[1], bx + 2, off, 0, 0, 0);
	memcpy(l->cm, c, 16), sw = (float)sz[1][0] / H0(U, lv0.tex[1], 3),
			      sh = (float)sz[1][1] / H0(U, lv0.tex[1], 4);
	r[0] = sw * (c[0] - x0) / w, r[1] = sh * (c[1] - y0) / h;
	r[2] = sw * c[2] / w, r[3] = sh * c[3] / h;
	pass(bf, pso[2], lv0.tex[1], r, sz[1], lv0.drp, tg, c[0] - x0,
	     c[1] - y0, c + 2, off, &cl, nt, 0);
	return out;
fail_tx:
	cleantex(&lv0, MN(k, it));
fail_ul:
	return UL(glk), out ? rel_fn(cx, out) : (void)0,
	       l->rf = "no blur surface", (void *)0;
}
VIS void
mak4_kawase_render(uint64_t *r)
{
	struct Local *l = local();
	void *f, *k, *s = r[4] ? FP(r[4], 0) : 0;
	int bd = l->bb && r[27] == rsite[4];
	ENT, l->ps = 0, l->bb = 0;
	if (L(mode) && s && (ADD(st.rn, 1), bd) && (f = (void *)r[1]))
		k = FP(f, 0x38), l->ps = s,
		l->pr = k ? float_fn(k, 0x1aa, 0) : 0, l->ph = l->bh,
		l->pl = l->bl;
	LV;
}
VIS void
mak4_kawase_blur(uint64_t *r)
{
	static const char bf[] =
		"  %s: texture %dx%d, radius %g,%g, %g px/pt, device %g, "
		"flags 0x%x, drawn %d,%d %dx%d\n";
	struct Local *l = local();
	const float *rad;
	void *cx, *out = 0, *ps = l->ps, *pool;
	double rat, dev, pr = l->pr;
	int td[2] = { 0 }, m = L(mode);
	uint32_t ex, fmt, fl;
	uint64_t ph = l->ph, pl0 = l->pl, gs, gt;
	ENT, l->ps = 0, m ? ADD(st.sf, 1) : 0;
	if (!ps || ps != (void *)r[1] || !r[2] ||
	    (ADD(st.mk, 1),
	     m != 2 || !(cx = (void *)r[0]) ||
	             (uintptr_t)ptrauth_strip(FP(cx, 0), ptrauth_key_asda) !=
	                     qa[10]))
		return;
	rad = (const float *)r[2], rat = rad[0] / pr, gs = FLD(cx, 0x2d8);
	gt = gs ? FLD(gs, 0x18) : 0;
	dev = gt && !(*(uint8_t *)(gt + 0x90) & 16) ? *(double *)(gt + 0x80) :
	                                              0;
	TD(FO(ps, 0xb0), td);
	l->rf = rad[0] != rad[1] ? "anisotropic radius" :
	        !(dev > 0)       ? "no uniform scale" :
	        !(fabs(rat - dev) <= 1e-3 * dev ||
	          (L(cfg.noise) == 0 && dev > 1.0 &&
	           fabs(rat - 0.5 * dev) <= 1e-3 * dev)) ?
	                     "capture below device scale" :
	                     0;
	memcpy(l->pm, (const void *)r[2], 0x60), memcpy(&ex, l->pm + 0x34, 4);
	memcpy(&fmt, (char *)ps + 0x64, 4);
	fl = ((uint32_t)(l->pm[0x58] & 4) << 15 ^ 0x20000) | ex | (fmt & 0x30);
	memset(l->cm, 0, sizeof(l->cm));
	if (!l->rf)
		pool = objc_autoreleasePoolPush(),
		out = blur(l, cx, ps, td, rat, fl, pl0),
		objc_autoreleasePoolPop(pool);
	if (L(trace_enabled)) {
		LK(slk), snprintf(calls[nc], 160, bf,
		                  out ? "KWin" : (l->rf ? l->rf : "failed"),
		                  td[0], td[1], rad[0], rad[1], rat, dev, fl,
		                  l->cm[0], l->cm[1], l->cm[2], l->cm[3]);
		nc = (nc + 1) % 64, cn += cn < 64, UL(slk);
	}
	ADD(*(out ? &st.bl : &st.fb), 1);
	if (!out)
		return;
	l->rc = cx, l->rs = out, r[1] = (uint64_t)out, l->cr |= l->ch == ph;
	memset(l->pm, 0, 8), memset(l->pm + 0x10, 0, 16);
	memset(l->pm + 0x30, 0, 4), l->pm[0x58] &= ~8, r[2] = (uint64_t)l->pm;
}
VIS void
mak4_kawase_blur_done(uint64_t *r)
{
	struct Local *l = local();
	(void)r, l->rs ? (rel_fn(l->rc, l->rs), l->rc = l->rs = 0) : 0, LV;
}
VIS void
mak4_kawase_dod(uint64_t *r)
{
	struct Local *l = local();
	double *d = (double *)r[3];
	size_t i;
	ENT, l->gr = 0;
	for (i = 0; i < 32 && L(bdf[i]) != r[1]; i++)
		;
	if (L(mode) == 2 && r[27] == rsite[3] && i < 32 && d && d[2] > 0 &&
	    d[3] > 0 && d[2] < 1e300 && d[3] < 1e300)
		l->gr = d, memcpy(l->gf, d, 32);
}
VIS void
mak4_kawase_dod_done(uint64_t *r)
{
	static const double ex[4] = { 10, 20, 50, 150 };
	struct Local *l = local();
	double *d = l->gr, e, x1, y1;
	if ((void)r, d && d[2] > 0 && d[3] > 0)
		e = ex[sit[L(cfg.strength) - 1] - 1],
		x1 = fmax(d[0] + d[2], l->gf[0] + l->gf[2] + e),
		y1 = fmax(d[1] + d[3], l->gf[1] + l->gf[3] + e),
		d[0] = fmin(d[0], l->gf[0] - e),
		d[1] = fmin(d[1], l->gf[1] - e), d[2] = x1 - d[0],
		d[3] = y1 - d[1], ADD(st.gr, 1);
	l->gr = 0, LV;
}
VIS int
mak4_kawase_emit(uint64_t *r)
{
	struct Local *l = local();
	uint64_t site = r[29], h, f, s;
	const unsigned char *ps;
	uint32_t plen;
	int m = L(mode), skip = 0;
	ENT, l->bb = 0;
	if (!m || (site != rsite[0] && site != rsite[2] &&
	           !(site == rsite[1] && r[2] && FLD(r[2], 0x38))))
		return LV, 0;
	h = site == rsite[0] ? r[11] :
	    site == rsite[2] ? FLD(r[10], 0x18) :
	                       r[1];
	f = h ? FLD(h, 0x10) : 0, s = f ? FLD(f, 0x30) : 0;
	ps = (const unsigned char *)(uintptr_t)s;
	if (!GAUSS(h) || !ps || ps[12] != 0x37 ||
	    (memcpy(&plen, ps + 24, 4), plen != 17) ||
	    memcmp(ps + 28, "mak4.panel.kawase", 17))
		return LV, 0;
	if (m == 1)
		return l->bb = GAUSS(r[1]), l->bh = h, LV, 0;
	r[1] == h ? (l->ch = h, l->cr = 0) : 0;
	if (h && r[4] && *(const float *)r[4] == 1) {
		if (GAUSS(r[1])) {
			size_t i;
			for (l->cr = 0, l->bh = h, l->bb = 1,
			    l->bl = r[2] ? FLD(r[2], 0x10) : 0,
			    f = FLD(r[1], 0x10), i = 0;
			     i < 32 && L(bdf[i]) != f; i++)
				;
			i == 32 ? ST(bdf[ADD(bdn, 1) & 31], f) : (void)0;
		} else if (l->ch == h && l->cr)
			ADD(st.dr, 1), skip = 1;
	}
	return LV, skip;
}
VIS void *krr, *kbr, *ker, *kdr;
__asm__(".macro M o,x,q\n\\o x0,x1,[sp]\n\\o x2,x3,[sp,#16]\n\\o x4,x5,[sp,"
        "#32]\n\\o x6,x7,[sp,#48]\n\\x x8,[sp,#64]\n\\o q0,q1,[sp,#\\q]\n\\o"
        " q2,q3,[sp,#\\q+32]\n\\o q4,q5,[sp,#\\q+64]\n\\o q6,q7,[sp,#\\q+96]"
        "\n.endm\n.macro P n,k\n.text\n.p2align 2\n.private_extern _\\n\n_\\"
        "n:\nstp x29,x30,[sp,#-16]!\nmov x29,sp\nsub sp,sp,#\\k\n.endm\n.mac"
        "ro J r\nadrp x16,_\\r@PAGE\nldr x16,[x16,_\\r@PAGEOFF]\n.endm\n.mac"
        "ro W n,f\nP \\n\\()e,208\nM stp,str,80\nmov x0,sp\nbl _mak4_kawase_"
        "\\f\nM ldp,ldr,80\nJ \\n\\()r\nblr x16\nstp x0,x1,[sp]\nstp q0,q1,["
        "sp,#80]\nmov x0,sp\nbl _mak4_kawase_\\f\\()_done\nldp x0,x1,[sp]\nl"
        "dp q0,q1,[sp,#80]\nadd sp,sp,#208\nldp x29,x30,[sp],#16\nret\n.endm"
        "\nP kre,208\nM stp,str,80\nmov x0,sp\nbl _mak4_kawase_render\nM ldp"
        ",ldr,80\nadd sp,sp,#208\nldp x29,x30,[sp],#16\nJ krr\nbr x16\nP kee"
        ",224\nM stp,str,96\nadd x16,sp,#240\nstp x16,x26,[sp,#80]\nmov x0,s"
        "p\nbl _mak4_kawase_emit\nmov w16,w0\nM ldp,ldr,96\nadd sp,sp,#224\n"
        "ldp x29,x30,[sp],#16\ncbz w16,1f\nret\n1:\nJ ker\nbr x16\nW kb,blur"
        "\nW kd,dod\n");
void kre(void), kbe(void), kee(void), kde(void);
static void (*const se[4])(void) = { kre, kbe, kee, kde };
static void **const sr[4] = { &krr, &kbr, &ker, &kdr };
static void
mak4_kawase_report(FILE *out)
{
	static const char *ms[3] = { "off", "passive (counting only)",
	                             "active" };
	static const char fmt[] =
		"PASS: Kawase blur %s%s; %u gaussianBlur render(s), %u "
		"blur_surface call(s), %u marked, %u with KWin's passes, %u "
		"left to QuartzCore, %u blur pyramid(s) allocated, %u damage "
		"rect(s) grown to KWin's reach; %u panel backdrop filter(s) "
		"dropped; settings: BlurStrength %d, Saturation %d, "
		"NoiseStrength %d, Contrast %d, Intensity %d.\nCapture copy: "
		"%lu of %lu logical texels, %u partial copies.\n";
	static const char *em[2] = {
		"PASS: Kawase blur off; QuartzCore symbols or instructions "
		"did not match.\n",
		"ERROR: Kawase blur off, but QuartzCore's blur entry points "
		"are not its original instructions.\n"
	};
	size_t i;
	int orig = 1, m, q = QRDY;
	for (i = 0; q && i < 4; i++)
		orig &= !memcmp(AT(qa[i]), pro + i * 4, 16);
	if (!q || (!(m = L(mode)) && !orig))
		return (void)fputs(em[q != 0], out);
	fprintf(out, fmt, ms[m],
	        orig ? " (QuartzCore's original instructions)" : "", L(st.rn),
	        L(st.sf), L(st.mk), L(st.bl), L(st.fb), L(st.lv), L(st.gr),
	        L(st.dr), L(cfg.strength), L(cfg.saturation), L(cfg.noise),
	        L(cfg.contrast), L(cfg.intensity), (U)L(st.ct), (U)L(st.ft),
	        L(mak4_kpc));
}
static void
krem(FILE *out)
{
	uint32_t w[4];
	size_t i;
	for (i = 0; QRDY && i < 4; i++)
		HKD(i) ? mak4_server_patch(AT(qa[i]), pro + i * 4, 4) :
			 (void)0;
	ST(mode, 0), ST(trace_enabled, env_flag("MAK4_KAWASE_TRACE")),
		ST(capture_enabled, env_flag("MAK4_KAWASE_CAPTURE")),
		mak4_kawase_report(out);
}
static void
serve_req(void *ctx)
{
	char id[128], cmd[1024], rep[PATH_MAX], ack[PATH_MAX + 4], *rc, *rr;
	FILE *f;
	if ((void)ctx, L(rstop) || !(f = fopen(reqp, "r")))
		return;
	if (!RL(f, id) || !RL(f, cmd) || !RL(f, rep))
		return (void)fclose(f);
	fclose(f), *strchr(id, '\n') = *strchr(cmd, '\n') =
			   *strchr(rep, '\n') = 0;
	if (EQ(id, lastid))
		return;
	if (!(rc = strdup(cmd)) || !(rr = strdup(rep)))
		abort();
	strlcpy(lastid, id, 128), snprintf(ack, sizeof(ack), "%s.ack", rep);
	(f = fopen(ack, "w")) ? (void)fclose(f) : (void)0;
	ENT, dispatch_async(MQ, ^{
	  menubar_run(rc, assets, rr), free(rc), free(rr), LV;
	});
}
__attribute__((constructor)) static void
chan_listen(void)
{
	Dl_info di;
	char p[PATH_MAX], *s;
	FILE *f;
	ST(trace_enabled, env_flag("MAK4_KAWASE_TRACE"));
	ST(capture_enabled, env_flag("MAK4_KAWASE_CAPTURE"));
	if (!dladdr((void *)chan_listen, &di) || !di.dli_fname ||
	    (strlcpy(p, di.dli_fname, PATH_MAX), !(s = strrchr(p, '.'))))
		return;
	*s = 0, snprintf(reqp, PATH_MAX, "%s.request", p);
	if ((f = fopen(reqp, "r")))
		RL(f, lastid) ? (*strchr(lastid, '\n') = 0) : 0, fclose(f);
	if (!(s = strrchr(p, '/')) ||
	    (*s = 0, snprintf(assets, PATH_MAX, "%s/panel", p),
	     (dfd = open(p, O_EVTONLY)) < 0))
		return;
	rque = dispatch_queue_create("org.mak4.menubar", 0);
	if (!(rsrc = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, dfd,
	                                    DISPATCH_VNODE_WRITE, rque)))
		abort();
	dispatch_source_set_event_handler_f(rsrc, serve_req);
	dispatch_source_set_cancel_handler(rsrc, ^{
	  close(dfd), dfd = -1, dispatch_release(rsrc), dispatch_release(rque),
		      rsrc = 0, rque = 0, LV;
	});
	ENT, dispatch_resume(rsrc);
}
static int
rearm(void)
{
	__block int cl;
	void (^b)(void) = ^{
	  if ((pend && mak4_unload_rearm(&pend)) || (!pend && !rsrc))
		  ST(rstop, 0), chan_listen();
	  cl = pend;
	};
	return pthread_main_np() ? b() : dispatch_sync(MQ, b), cl;
}
static int
retired(void)
{
	struct Local *nx;
	uint32_t w[4];
	size_t i;
	if (mak4_window_drag_installed())
		return 0;
	for (i = 0; QRDY && i < 4; i++)
		if (HKD(i))
			return 0;
	for (i = 0; i < nlc; i++)
		cleantex(&lc[i], lc[i].it);
	for (i = 0; i < npl * 4; i++)
		mak4_rel(pl[i / 4].pso[i & 3]);
	for (i = 0; i < nns; i++)
		mak4_rel(ns[i].tex);
	if (nlc = npl = nns = 0, memset(pl, 0, sizeof(pl)), keyok)
		pthread_key_delete(lockey);
	for (; locs; locs = nx)
		nx = locs->next, free(locs);
	return 1;
}
static int
execute(const char *cmd, FILE *out)
{
	static const char bset[] =
		"Blur settings are KWin's: BlurStrength 1-15, Saturation "
		"0-10000, NoiseStrength 0-14, Contrast 0-10000, Intensity "
		"0-10000";
	const char *e = 0;
	int a[5], n, m;
	char vb[32], tl;
	size_t i;
	if (rearm())
		return FAIL(out, "WindowServer runtime is retiring");
	if (EQ(cmd, "retire")) {
		if (mak4_server_cmd(cmd, out, &e), e)
			return FAIL(out, e);
		if (PCLR(), krem(out), FP_(out, e))
			return 1;
		!pend &&rsrc ? (ST(rstop, 1), dispatch_source_cancel(rsrc)) :
			       (void)0;
		if (!mak4_unload_later((void *)chan_listen, 0, mak4_calls(),
		                       retired, &pend))
			return FAIL(out,
			            "Cannot schedule WindowServer runtime "
			            "retirement");
		return fputs("PASS: WindowServer runtime retiring after "
		             "outstanding calls.\n",
		             out),
		       0;
	}
	if (mak4_server_cmd(cmd, out, &e))
		return e ? FAIL(out, e) : 0;
	if (sscanf(cmd, "%31s", vb) == 1 &&
	    (EQ(vb, "kawase-on") || EQ(vb, "kawase-passive"))) {
		static const int hi[5] = { 15, 10000, 14, 10000, 10000 };
		uint32_t w[4];
		int sv[5] = { 15, 1000, 5, 1000, 1000 };
		n = sscanf(cmd + strlen(vb), "%d %d %d %d %d %c", a, a + 1,
		           a + 2, a + 3, a + 4, &tl);
		if (n == 5 || n == 3)
			sv[0] = a[0], sv[1] = n == 5 ? a[1] : a[1] * 10,
			sv[2] = a[2],
			n == 5 ? (sv[3] = a[3], sv[4] = a[4]) : 0;
		else if (n > 0)
			return FAIL(out, "kawase takes 0, 3 or 5 integers");
		for (i = 0; i < 5; i++)
			if (sv[i] < !i || sv[i] > hi[i])
				return FAIL(out, bset);
		ST(cfg.strength, sv[0]), ST(cfg.saturation, sv[1]),
			ST(cfg.noise, sv[2]), ST(cfg.contrast, sv[3]),
			ST(cfg.intensity, sv[4]);
		if (!QRDY)
			return FAIL(out, "QuartzCore symbols or instructions "
			                 "did not match");
		for (i = 0; i < 4; i++)
			if (!HKD(i) && memcmp(AT(qa[i]), pro + i * 4, 16))
				return FAIL(out, "QuartzCore hook instructions"
				                 " changed after resolution");
			else if (!*sr[i] && (e = mak4_code_continuation_err(
						     pro + i * 4, qa[i] + 16,
						     sr[i], "QuartzCore")))
				return FAIL(out, e);
		flush_fn = QFN(4), stop_fn = QFN(5), float_fn = QFN(6),
		create_fn = QFN(7), rel_fn = QFN(8), bnds_fn = QFN(9);
		ST(trace_enabled, env_flag("MAK4_KAWASE_TRACE"));
		ST(capture_enabled, env_flag("MAK4_KAWASE_CAPTURE"));
		if (!L(mode))
			memset(&st, 0, sizeof(st)),
				mak4_kpc = bdn = 0,
				memset(bdf, 0, sizeof(bdf)), LK(slk),
				cn = nc = 0, UL(slk);
		m = vb[7] == 'o' ? MAK4_KAWASE_ACTIVE : MAK4_KAWASE_PASSIVE;
		for (PCLR(), ST(mode, m), i = 0; i < 4; i++)
			!HKD(i) ? mak4_server_patch(AT(qa[i]), w, 4) : (void)0;
		return FP_(out, e) ? 1 : (mak4_kawase_report(out), 0);
	}
	if (EQ(cmd, "kawase-off"))
		return PCLR(), krem(out), FP_(out, e);
	if (EQ(cmd, "kawase-status"))
		return mak4_kawase_report(out), 0;
	if (EQ(cmd, "kawase-trace")) {
		ST(trace_enabled, 1);
		LK(slk), fprintf(out,
		                 "%zu marked backdrop(s), oldest first:"
		                 "\n",
		                 cn);
		for (i = 0; i < cn; i++)
			fputs(calls[(nc + 64 - cn + i) % 64], out);
		return UL(slk), 0;
	}
	return fprintf(out, "ERROR: Unknown command: %s\n", cmd), 1;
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
	pool = objc_autoreleasePoolPush(), rc = execute(cmd, out);
	return objc_autoreleasePoolPop(pool), fclose(out), rename(part, rep),
	       rc;
}
const char *
mak4_menubar_rearm(const char *cmd, const char *arg)
{
	return (void)cmd, (void)arg,
	       rearm() ? "ERROR: WindowServer runtime is retiring\n" :
	                 "PASS\n";
}
