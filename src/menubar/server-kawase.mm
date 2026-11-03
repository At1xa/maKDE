// KWin's blur (plugins/blur, 6.8.2) for every blurred backdrop, inside QuartzCore's own
// renderer. Runs inside WindowServer (runtime.cpp). A backdrop whose filters hold a
// gaussianBlur becomes KWin's blur-behind: dual Kawase, the Saturation matrix and noise,
// with KWin's Effect-blur settings, captured at device scale; Apple's other filters in that
// backdrop are dropped only after replacement succeeds. Blurs of a layer's own content
// and chains with colour filters before the Gaussian keep QuartzCore's filters.
//
// REA (QuartzCore UUID 5b8ceda1-6957-3595-9775-333dde684699):
// A backdrop's prepared filters reach CA::OGL::emit_filter (0x188893a24) one node at a
// time from filter_backdrop or the render visitor (see emitFilter below); every node but a
// GaussianBlurFilter works in place on the surface. GaussianBlurFilter::render (0x188891124;
// x1 Render::Filter, x3 Context, x4 Surface) then calls Context vtable +0x330,
// CA::OGL::Context::blur_surface (0x18882e7b0), with x1 = that surface and x2 = BlurParams
// {radius x, y at +0; ColorMatrix* +0x10; bounds Rect* +0x18; Shape* +0x20; edge mode +0x28;
// 0x38 bytes}. The radius is inputRadius (filter key 0x127, KeyValueArray::get_float_key
// 0x18879e594 on Filter+0x38) times the render scale and the layer transform's, so
// radius / inputRadius is the source surface's texels per point.
// At blur_surface entry the source (Surface+0x60 MTLTexture; logical bounds at +0x20,
// texel 0,0 at their origin) is rendered but still pending in the frame's command
// buffer (Context+0xba0). Context::array_flush (0x18876b3c0) and
// MetalContext::stop_encoders (0x18876c168) close QuartzCore's batch and encoders;
// KWin's passes are then encoded on that buffer, from the source region clipped to the
// destination surface (Context+0x118). The source is the BackdropBuffer's capture
// (buffer+0x20, capture_backdrop 0x1887b42a8): it outlives the frame and only the damage
// dilated by Apple's radius is captured again, so the passes only read it.
// The last pass draws into a surface from QuartzCore's pool, MetalContext::create_surface
// (0x1887814d8, Context vtable +0x278; x1 1, x2 Bounds {x, y, w, h}, w3 flags) with the
// flags PingPongState gives Apple's own blur surfaces (PingPongState+0x24: BlurParams
// +0x2c, 0x20000 unless +0x30 bit 2, the source's Surface+0x44 & 0x30), so its texture
// has the format and usage of Apple's blur result. The original then runs on that surface
// with radius 0 and no matrix, bounds, edge mode or in-place flag (+0x30 bit 3): its
// compose iterates the gstate clip (Context+0x108, +8 Shape), draws with the current
// blend and colour, and flushes each rect before it returns. Context::release_surface
// (0x188771aec) then returns the surface to the pool (Context+0x50), which keeps it from
// reuse for frames in flight as it does for PingPongState's.
//
// Each hooked function starts with four position-independent instructions, which become
// "ldr x16,#8; br x16; .quad entry" in a private copy of its code page; the entry saves the
// argument registers, calls the handler, restores them and continues at the four saved
// instructions followed by a branch to the fifth (or, for emit_filter, may return at once).
#import <Metal/Metal.h>
#include "server-kawase.hpp"
#include "filter-chain.h"
#include "server-height.hpp"
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <sys/mman.h>
#include <sys/time.h>
#include <libkern/OSCacheControl.h>

namespace serverKawase {
using serverHeight::Routine;
constexpr uint8_t uuid[16]={0x5b,0x8c,0xed,0xa1,0x69,0x57,0x35,0x95,0x97,0x75,0x33,0x3d,0xde,0x68,0x46,0x99};
constexpr uint64_t anchor=0x1887261b0; // CACurrentMediaTime, exported
constexpr Routine render{0x188891124,{0xd503237f,0xd10483ff,0x6d0a2beb,0x6d0b23e9}};
constexpr Routine blurSurface{0x18882e7b0,{0xd503237f,0x6db63bef,0x6d0133ed,0x6d022beb}};
constexpr Routine arrayFlush{0x18876b3c0,{0xf9403402,0xb4000262,0xb9405c01,0xf9403003}};
constexpr Routine stopEncoders{0x18876c168,{0xd503237f,0xd10283ff,0xa9046ffc,0xa90567fa}};
constexpr Routine floatKey{0x18879e594,{0xd503237f,0x6dbd23e9,0xa9014ff4,0xa9027bfd}};
constexpr Routine createSurface{0x1887814d8,{0xd503237f,0xd102c3ff,0x6d0423e9,0xa9056ffc}};
constexpr Routine releaseSurface{0x188771aec,{0xd503237f,0xd101c3ff,0xa9035ff8,0xa90457f6}};
// CA::Shape::get_bounds(Bounds&) (0x188756670): a shape's bounding {x, y, w, h}, a tagged pointer
// holding one rect inline.
constexpr Routine shapeBounds{0x188756670,{0x37000100,0xb9400408,0x7100311f,0x54000180}};
// MetalContext's vtable address point: create_surface is called directly only on one.
constexpr uint64_t metalContextVtable=0x1ed67cc20;
// CA::OGL::emit_filter(Renderer&, Filter const&, Layer const&, float, Surface*, float, bool,
// Shape const*, float*): one prepared filter, in place on the surface. A Filter node links to
// the next at +0 and holds its Render::Filter at +0x10, whose implementation (+0x40) is a
// GaussianBlurFilter when its vtable is that class's (0x1ed67ae00, address point +0x10).
// Backdrops reach it from render_subclass's BackdropLayer visitor (return 0x1887b8a5c, list
// head in the caller's x25) and from filter_backdrop (return 0x1889ce500, head at sp+0x10).
constexpr Routine emitFilter{0x188893a24,{0xd503237f,0xd10643ff,0x6d112beb,0x6d1223e9}};
// emit_filter calls the node's implementation through vtable +0x68, returning to 0x188893b2c.
constexpr uint64_t gaussianVtable=0x1ed67ae10,backdropReturn=0x1887b8a5c,groupReturn=0x1889ce500,renderReturn=0x188893b2c;
// CA::OGL::BlurFilter::DOD(Render::Filter const*, Render::Layer const*, Rect&) (x0 the
// subclass, x1 the filter, x3 the rect in the layer's units) grows the rect by inputRadius
// times the subclass's reach, about 2.8 for a Gaussian. Render::Filter::apply_dod tail-calls
// it; from Updater::FilterOp::apply_filter it returns to 0x188897680, where the change under a
// filtered layer becomes the region QuartzCore redraws.
constexpr Routine dod{0x1888917f8,{0xd503237f,0xd101c3ff,0x6d0323e9,0xa90457f6}};
constexpr uint64_t damageReturn=0x188897680;
// capture_backdrop sizes each capture by its group's scale, read at 0x1887b4ed0 as
// "ldr s0,[x21,#0x3c]" (x21 the Render::BackdropGroup) and clamped to at most 1 into the
// OGL group (+0x18) that the capture and filter_backdrop use; Apple's materials ask for 1/8.
// KWin copies the screen behind a blur at device resolution: "fmov s0,#1.0".
constexpr uint64_t captureScale=0x1887b4ed0;
constexpr uint32_t captureScaleWord=0xbd403ea0,deviceScaleWord=0x1e2e1000;
constexpr uint32_t jump[]={0x58000050,0xd61f0200}; // ldr x16,#8; br x16
constexpr size_t paramsSize=0x38;
inline std::atomic<int> mode{Off};
inline std::atomic<unsigned> renders{0},surfaces{0},marked{0},blurred{0},fallbacks{0};
inline std::atomic<uint64_t> gpuNanos{0};inline std::atomic<unsigned> gpuBlurs{0};
// While passive, emit_filter's callers with a blur in their chain (at most eight).
struct Caller {uint64_t site=0;unsigned calls=0,blurs=0,colourFirst=0;int surface[2]{},bounds[4]{},dest[4]{};double scale=0;float s0=0,s1=0;};
inline std::mutex callersLock;
inline std::vector<Caller> callers;
struct Last {int strength=0,width=0,height=0,logicalWidth=0,logicalHeight=0;double ratio=0;unsigned long format=0,blurFormat=0;bool matrixed=false;int noise=0;};
inline Last last;
using Flush=void (*)(void *);using FloatKey=double (*)(void *,unsigned,double);
using CreateSurface=void *(*)(void *,int,const int *,uint32_t);using ReleaseSurface=void (*)(void *,void *);using ShapeBounds=void (*)(uint64_t,int *);
inline Flush flush=nullptr,stop=nullptr;inline FloatKey floatValue=nullptr;
inline CreateSurface newSurface=nullptr;inline ReleaseSurface releaseSurfaceTo=nullptr;inline ShapeBounds boundsOf=nullptr;

inline intptr_t slide(){
 static intptr_t value=[]()->intptr_t{
  void *symbol=dlsym(RTLD_DEFAULT,"CACurrentMediaTime");
  if(!symbol||!serverHeight::admittedImage(symbol,uuid))return 0;
  return intptr_t(ptrauth_strip(symbol,ptrauth_key_function_pointer))-intptr_t(anchor);
 }();
 return value;
}
inline uint32_t *at(uint64_t address){return reinterpret_cast<uint32_t *>(address+slide());}
inline void *admit(const Routine &routine){
 if(!slide())throw std::runtime_error("QuartzCore is not the reverse-engineered build; blur left to QuartzCore");
 if(memcmp(at(routine.address),routine.words,sizeof routine.words))throw std::runtime_error("QuartzCore routine does not match its recovered instructions");
 return ptrauth_sign_unauthenticated((void *)at(routine.address),ptrauth_key_function_pointer,0);
}

// initBlurStrengthValues: 15 strengths spread over four downsample levels.
struct Strength {int iterations;double offset;};
inline Strength strength(int value){
 const double offsets[4][2]={{1,2},{2,3},{2,5},{3,8}};double total=0;
 for(auto &o:offsets)total+=o[1]-o[0];
 int remaining=15,index=0;
 for(int i=0;i<4;i++){
  double a=offsets[i][0],b=offsets[i][1];int n=int(std::ceil((b-a)/total*15));
  remaining-=n;if(remaining<0)n+=remaining;
  for(int j=1;j<=n;j++)if(++index==value)return {i+1,a+(b-a)/n*j};
 }
 return {0,0};
}

// KWin blurs its render target in the output's blending encoding, whatever the colour
// description; WindowServer's is the display's (Context+0x98), so the passes run on the
// capture's values as they are. "copy" is the GL_LINEAR blit, clamped to the source region.
// The last pass is onscreen.frag: the upsample times the blur's colour matrix (the
// colorMatrix filter QuartzCore fused into the blur); the noise pass then adds its texture
// (GL_ONE, GL_ONE). On a normalized target both are stored in its range, so the sum is
// taken from the clamped blur. downsample.frag and upsample.frag are KWin's.
constexpr const char *shaders=R"(
#include <metal_stdlib>
using namespace metal;
struct V { float4 position [[position]]; float2 uv; };
struct R { float2 origin; float2 size; };
vertex V fill(uint id [[vertex_id]], constant R &r [[buffer(0)]]) {
	float2 p = float2((id << 1) & 2, id & 2);
	return { float4(p * 2 - 1, 0, 1), r.origin + float2(p.x, 1 - p.y) * r.size };
}
struct U { float2 halfpixel; float offset; float2 lo; float2 hi; };
struct C { float4x4 matrix; float4 bias; float2 lo; float2 hi; int2 origin; uint matrixed; uint noise; uint normalized; };
// A level fills the corner of its texture; a tap clamped to the corner's texel centres reads
// what GL_CLAMP_TO_EDGE reads on a texture of the level's size.
float4 at(texture2d<float> t, float2 uv, constant U &u) {
	constexpr sampler s(filter::linear, address::clamp_to_edge);
	return t.sample(s, clamp(uv, u.lo, u.hi));
}
fragment float4 down(V in [[stage_in]], texture2d<float> t [[texture(0)]], constant U &u [[buffer(0)]]) {
	float2 h = u.halfpixel * u.offset;
	float4 sum = at(t, in.uv, u) * 4;
	sum += at(t, in.uv - h, u) + at(t, in.uv + h, u);
	sum += at(t, in.uv + float2(h.x, -h.y), u) + at(t, in.uv - float2(h.x, -h.y), u);
	return sum / 8;
}
float4 upsample(float2 uv, texture2d<float> t, constant U &u) {
	float2 h = u.halfpixel * u.offset;
	float4 sum = at(t, uv + float2(-h.x * 2, 0), u);
	sum += at(t, uv + float2(-h.x, h.y), u) * 2;
	sum += at(t, uv + float2(0, h.y * 2), u);
	sum += at(t, uv + float2(h.x, h.y), u) * 2;
	sum += at(t, uv + float2(h.x * 2, 0), u);
	sum += at(t, uv + float2(h.x, -h.y), u) * 2;
	sum += at(t, uv + float2(0, -h.y * 2), u);
	sum += at(t, uv + float2(-h.x, -h.y), u) * 2;
	return sum / 12;
}
fragment float4 up(V in [[stage_in]], texture2d<float> t [[texture(0)]], constant U &u [[buffer(0)]]) {
	return upsample(in.uv, t, u);
}
fragment float4 last(V in [[stage_in]], texture2d<float> t [[texture(0)]], texture2d<float> noise [[texture(1)]], constant U &u [[buffer(0)]], constant C &c [[buffer(1)]]) {
	float4 p = upsample(in.uv, t, u);
	if (c.matrixed)
		p = c.matrix * p + c.bias;
	if (c.noise) {
		if (c.normalized)
			p = saturate(p);
		int2 f = int2(floor(in.position.xy)) + c.origin;
		p.rgb += noise.read(uint2(f & 255)).r;
	}
	return p;
}
fragment float4 copy(V in [[stage_in]], texture2d<float> t [[texture(0)]], constant C &c [[buffer(1)]]) {
	constexpr sampler s(filter::linear, address::clamp_to_edge);
	return t.sample(s, clamp(in.uv, c.lo, c.hi));
}
)";
// struct C above, padded to its 16-byte alignment.
struct Colour {float matrix[16],bias[4],lo[2],hi[2];int32_t origin[2];uint32_t matrixed,noise,normalized,pad[3];};
static_assert(sizeof(Colour)==128);
struct Pipelines {id<MTLRenderPipelineState> down=nil,up=nil,last=nil,copy=nil;};
inline std::mutex pipelineLock;
inline std::map<std::pair<void *,unsigned long>,Pipelines> pipelines;
// Compiled once per GPU and pixel format, on the first marked frame.
inline const Pipelines *pipelinesFor(id<MTLDevice> device,MTLPixelFormat format){
 std::lock_guard<std::mutex> hold(pipelineLock);
 auto key=std::make_pair((__bridge void *)device,(unsigned long)format);
 if(auto found=pipelines.find(key);found!=pipelines.end())return found->second.copy?&found->second:nullptr;
 Pipelines &p=pipelines[key];
 id<MTLLibrary> library=[device newLibraryWithSource:@(shaders) options:nil error:nil];
 if(!library)return nullptr;
 auto make=[&](NSString *fragment)->id<MTLRenderPipelineState>{
  MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
  d.vertexFunction=[library newFunctionWithName:@"fill"];d.fragmentFunction=[library newFunctionWithName:fragment];
  d.colorAttachments[0].pixelFormat=format;
  return [device newRenderPipelineStateWithDescriptor:d error:nil];
 };
 p.down=make(@"down");p.up=make(@"up");p.last=make(@"last");p.copy=make(@"copy");
 if(!p.down||!p.up||!p.last||!p.copy){p={};return nullptr;}
 return &p;
}

// GPU time of each blur, from the first pass's start to the last pass's end: stage-boundary
// timestamps in a ring of sample pairs per GPU, scaled to nanoseconds by sampleTimestamps.
constexpr NSUInteger timerSlots=64;
struct Timer {bool tried=false;id<MTLCounterSampleBuffer> samples=nil;std::atomic<NSUInteger> next{0};MTLTimestamp cpu=0,gpu=0;};
inline std::map<void *,Timer> timers;
inline Timer *timerFor(id<MTLDevice> device){
 std::lock_guard<std::mutex> hold(pipelineLock);
 Timer &t=timers[(__bridge void *)device];
 if(t.tried)return t.samples?&t:nullptr;
 t.tried=true;
 if(![device supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary])return nullptr;
 for(id<MTLCounterSet> set in device.counterSets)if([set.name isEqualToString:MTLCommonCounterSetTimestamp]){
  MTLCounterSampleBufferDescriptor *d=[MTLCounterSampleBufferDescriptor new];
  d.counterSet=set;d.sampleCount=timerSlots*2;d.storageMode=MTLStorageModeShared;
  t.samples=[device newCounterSampleBufferWithDescriptor:d error:nil];
 }
 [device sampleTimestamps:&t.cpu gpuTimestamp:&t.gpu];
 return t.samples?&t:nullptr;
}

// glibc's rand() after srand(seed): x[i] = x[i-3] + x[i-31] from the Park-Miller seeding,
// the first 310 values discarded, each result x >> 1.
struct Rand {
 std::vector<uint32_t> x;
 explicit Rand(unsigned seed){
  int32_t word=int32_t(seed?seed:1);x.push_back(uint32_t(word));
  for(int i=1;i<31;i++){int32_t hi=word/127773,lo=word%127773;word=16807*lo-2836*hi;if(word<0)word+=2147483647;x.push_back(uint32_t(word));}
  for(int i=31;i<34;i++)x.push_back(x[i-31]);
  for(int i=34;i<344;i++)x.push_back(x[i-31]+x[i-3]);
 }
 int next(){uint32_t v=x[x.size()-31]+x[x.size()-3];x.push_back(v);return int(v>>1);}
};
// BlurEffect::ensureNoiseTexture: 256 x 256 of rand() % NoiseStrength after
// srand(QTime::currentTime().msec()), one per GPU and strength. KWin's QPA screen reports
// 96 dpi, so the texture is not scaled.
inline std::map<std::pair<void *,int>,id<MTLTexture>> noiseTextures;
inline id<MTLTexture> noiseFor(id<MTLDevice> device,int strength){
 std::lock_guard<std::mutex> hold(pipelineLock);
 auto &t=noiseTextures[{(__bridge void *)device,strength}];
 if(t)return t;
 std::vector<uint8_t> values(256*256,0);
 if(strength>0){
  timeval now{};gettimeofday(&now,nullptr);
  Rand rand(unsigned(now.tv_usec/1000));
  for(auto &v:values)v=uint8_t(rand.next()%strength);
 }
 MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:256 height:256 mipmapped:NO];
 d.usage=MTLTextureUsageShaderRead;
 t=[device newTextureWithDescriptor:d];
 [t replaceRegion:MTLRegionMake2D(0,0,256,256) mipmapLevel:0 withBytes:values.data() bytesPerRow:256];
 return t;
}

// blur.cpp's level i of a region n texels wide: qRound(n / 2^i), and at least one texel, so
// a region thinner than 2^iterations, as Mission Control's Spaces strip is when it starts
// and ends its animation, is blurred as at its next size instead of left sharp.
inline int levelSize(int n,int i){return i?std::max(1,int(std::lround(n/double(1<<i)))):n;}
// Textures for levels 0 to iterations of any region up to width x height, which must be
// multiples of 64: level i is (width >> i) x (height >> i), and a region's level fills its
// corner. Kept across frames, at most four per command queue, so the panel and Mission
// Control's resizing materials reuse them rather than allocating each frame; Metal orders a
// queue's use of them. An evicted set lives until the buffer that evicts it completes, as
// QuartzCore's earlier buffers on that queue may not retain it.
struct Levels {void *queue;MTLPixelFormat format;int width,height,iterations;NSArray<id<MTLTexture>> *textures;};
inline std::mutex levelsLock;
inline std::vector<Levels> levelCache;
inline std::atomic<unsigned> levelSets{0};
inline NSArray<id<MTLTexture>> *levelsFor(id<MTLCommandBuffer> buffer,MTLPixelFormat format,int width,int height,int iterations){
 std::lock_guard<std::mutex> hold(levelsLock);
 void *queue=(__bridge void *)buffer.commandQueue;
 auto same=[&](const Levels &l){return l.queue==queue&&l.format==format&&l.width==width&&l.height==height&&l.iterations==iterations;};
 if(auto found=std::find_if(levelCache.begin(),levelCache.end(),same);found!=levelCache.end()){
  Levels l=*found;levelCache.erase(found);levelCache.push_back(l);
  return l.textures;
 }
 ++levelSets;
 NSMutableArray<id<MTLTexture>> *textures=[NSMutableArray new];
 for(int i=0;i<=iterations;i++){
  MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:NSUInteger(width>>i) height:NSUInteger(height>>i) mipmapped:NO];
  d.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;d.storageMode=MTLStorageModePrivate;
  id<MTLTexture> level=[buffer.device newTextureWithDescriptor:d];if(!level)return nil;
  [textures addObject:level];
 }
 if(std::count_if(levelCache.begin(),levelCache.end(),[&](const Levels &l){return l.queue==queue;})>=4){
  auto oldest=std::find_if(levelCache.begin(),levelCache.end(),[&](const Levels &l){return l.queue==queue;});
  NSArray<id<MTLTexture>> *evicted=oldest->textures;levelCache.erase(oldest);
  [buffer addCompletedHandler:^(id<MTLCommandBuffer>){(void)evicted;}];
 }
 levelCache.push_back({queue,format,width,height,iterations,textures});
 return textures;
}

// One pass over the target rect, whose previous texels are not read. uv spans the source
// rect {x, y, width, height} in normalized coordinates; taps stay within the used x used
// corner of the texture being read; halfpixel is 0.5 / that texture's size, as in blur.cpp.
inline void pass(id<MTLCommandBuffer> buffer,id<MTLRenderPipelineState> state,id<MTLTexture> from,const float uv[4],MTLSize used,id<MTLTexture> to,MTLRegion toRect,double offset,
 const Colour *colour=nullptr,id<MTLCounterSampleBuffer> samples=nil,NSUInteger start=MTLCounterDontSample,NSUInteger end=MTLCounterDontSample,id<MTLTexture> noise=nil){
 MTLRenderPassDescriptor *rp=[MTLRenderPassDescriptor renderPassDescriptor];
 if(samples){
  auto a=rp.sampleBufferAttachments[0];a.sampleBuffer=samples;
  a.startOfVertexSampleIndex=start;a.endOfVertexSampleIndex=MTLCounterDontSample;
  a.startOfFragmentSampleIndex=MTLCounterDontSample;a.endOfFragmentSampleIndex=end;
 }
 rp.colorAttachments[0].texture=to;
 rp.colorAttachments[0].loadAction=MTLLoadActionDontCare;
 rp.colorAttachments[0].storeAction=MTLStoreActionStore;
 id<MTLRenderCommandEncoder> e=[buffer renderCommandEncoderWithDescriptor:rp];
 [e setRenderPipelineState:state];
 [e setViewport:(MTLViewport){double(toRect.origin.x),double(toRect.origin.y),double(toRect.size.width),double(toRect.size.height),0,1}];
 [e setVertexBytes:uv length:4*sizeof *uv atIndex:0];
 struct {float x,y,offset,pad,lo[2],hi[2];} u={0.5f/from.width,0.5f/from.height,float(offset),0,{0.5f/from.width,0.5f/from.height},
  {(used.width-0.5f)/from.width,(used.height-0.5f)/from.height}};
 [e setFragmentBytes:&u length:sizeof u atIndex:0];
 if(colour)[e setFragmentBytes:colour length:sizeof *colour atIndex:1];
 [e setFragmentTexture:from atIndex:0];
 if(noise)[e setFragmentTexture:noise atIndex:1];
 [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
 [e endEncoding];
}
inline uint64_t field(const void *base,size_t offset){uint64_t v;memcpy(&v,static_cast<const char *>(base)+offset,sizeof v);return v;}
// Why the last blur() call on this thread left a backdrop to QuartzCore.
inline thread_local const char *refused=nullptr;
// The device rect the last blur() on this thread drew its last pass over: x, y, width, height.
inline thread_local int composed[4];
// The last marked blur_surface calls, oldest first, for kawase-trace.
struct Call {const char *result;int texture[2],bounds[4],dest[4],destTexture[2];double ratio,device;float radius[2];uint32_t flags=0;int out[3]{},clip[4]{};const char *leading="none";float offset[2]{},s0=0,s1=0;};
inline std::mutex callsLock;
inline std::vector<Call> calls;
inline void record(const Call &c){
 std::lock_guard<std::mutex> hold(callsLock);
 if(calls.size()>=128)calls.erase(calls.begin());
 calls.push_back(c);
}

// The source region of SURFACE in DEST, the capture clipped to the destination in device
// pixels (x0, y0, x1, y1), and its logical size. Null when the region is empty or past the
// texture limit: Mission Control draws windows scaled down, so a capture's logical size can
// pass it, and Metal's descriptor validation aborts WindowServer on such a level.
inline const char *region(const int *b,const int *d,id<MTLTexture> source,double ratio,int clip[4],int logical[2]){
 clip[0]=std::max(b[0],d[0]);clip[1]=std::max(b[1],d[1]);
 clip[2]=std::min({b[0]+b[2],d[0]+d[2],b[0]+int(source.width)});clip[3]=std::min({b[1]+b[3],d[1]+d[3],b[1]+int(source.height)});
 if(clip[2]<=clip[0]||clip[3]<=clip[1])return "outside destination";
 logical[0]=std::max(1,int(std::lround((clip[2]-clip[0])/ratio)));logical[1]=std::max(1,int(std::lround((clip[3]-clip[1])/ratio)));
 int limit=[source.device supportsFamily:MTLGPUFamilyApple3]?16384:8192;
 return logical[0]+63>limit||logical[1]+63>limit?"past texture limit":nullptr;
}

// blur.cpp on the source region: textures[0] is the region at logical size, each level
// levelSize(), and the last upsample draws at device size. matrix is the colorMatrix
// QuartzCore fused into the blur (BlurParams+0x10, CAColorMatrix order), or null. flags are
// create_surface's. Returns the pool surface holding the result over the region, or null.
inline void *blur(void *context,void *surface,int value,int noiseStrength,double ratio,const float *matrix,uint32_t flags){
 id<MTLTexture> source=(__bridge id<MTLTexture>)(void *)field(surface,0x60);
 auto dest=(void *)field(context,0x118);
 if(!source||!dest||!(ratio>0)||!std::isfinite(ratio)){refused="no source";return nullptr;}
 if(uint64_t(ptrauth_strip(reinterpret_cast<void *>(field(context,0)),ptrauth_key_asda))!=metalContextVtable+slide()){refused="not a Metal context";return nullptr;}
 auto b=reinterpret_cast<const int *>(static_cast<char *>(surface)+0x20),d=reinterpret_cast<const int *>(static_cast<char *>(dest)+0x20);
 auto [iterations,offset]=strength(value);
 if(!iterations){refused="no strength";return nullptr;}
 int clip[4],logical[2];
 if((refused=region(b,d,source,ratio,clip,logical)))return nullptr;
 int x0=clip[0],y0=clip[1],x1=clip[2],y1=clip[3],w=x1-x0,h=y1-y0,lw=logical[0],lh=logical[1];
 id<MTLCommandBuffer> buffer=(__bridge id<MTLCommandBuffer>)(void *)field(context,0xba0);
 if(!buffer){refused="no command buffer";return nullptr;}
 const int bounds[4]={x0,y0,w,h};
 void *out=newSurface(context,1,bounds,flags);
 id<MTLTexture> target=out?(__bridge id<MTLTexture>)(void *)field(out,0x60):nil;
 const Pipelines *p=target?pipelinesFor(source.device,target.pixelFormat):nullptr;
 NSArray<id<MTLTexture>> *levels=p?levelsFor(buffer,target.pixelFormat,(lw+63)&~63,(lh+63)&~63,iterations):nil;
 if(!levels||target.width<NSUInteger(w)||target.height<NSUInteger(h)){
  if(out)releaseSurfaceTo(context,out);
  refused="no blur surface";return nullptr;
 }
 Colour colour{};
 colour.matrixed=matrix!=nullptr;colour.noise=noiseStrength>0;
 // A float target keeps values past 1, as a float framebuffer does in KWin.
 switch(target.pixelFormat){case MTLPixelFormatRGBA16Float:case MTLPixelFormatRGBA32Float:case MTLPixelFormatRG11B10Float:case MTLPixelFormatRGB9E5Float:break;default:colour.normalized=1;}
 colour.origin[0]=x0;colour.origin[1]=y0;
 if(matrix)for(int k=0;k<4;k++){for(int j=0;j<4;j++)colour.matrix[j*4+k]=matrix[k*5+j];colour.bias[k]=matrix[k*5+4];}
 colour.lo[0]=float(x0-b[0]+0.5)/source.width;colour.lo[1]=float(y0-b[1]+0.5)/source.height;
 colour.hi[0]=float(x1-b[0]-0.5)/source.width;colour.hi[1]=float(y1-b[1]-0.5)/source.height;
 flush(context);stop(context);
 auto size=[&](int i){return MTLSizeMake(NSUInteger(levelSize(lw,i)),NSUInteger(levelSize(lh,i)),1);};
 auto corner=[&](int i){MTLSize s=size(i);return MTLRegionMake2D(0,0,s.width,s.height);};
 auto uv=[&](int i,float r[4]){MTLSize s=size(i);r[0]=r[1]=0;r[2]=float(s.width)/levels[i].width;r[3]=float(s.height)/levels[i].height;return r;};
 const float copyRect[4]={float(x0-b[0])/source.width,float(y0-b[1])/source.height,float(w)/source.width,float(h)/source.height};
 float r[4];
 Timer *timer=timerFor(source.device);
 id<MTLCounterSampleBuffer> samples=timer?timer->samples:nil;
 NSUInteger slot=timer?timer->next++%timerSlots*2:0;
 pass(buffer,p->copy,source,copyRect,MTLSizeMake(source.width,source.height,1),levels[0],corner(0),0,&colour,samples,slot);
 for(int i=0;i<iterations;i++)pass(buffer,p->down,levels[i],uv(i,r),size(i),levels[i+1],corner(i+1),offset);
 for(int i=iterations;i>1;i--)pass(buffer,p->up,levels[i],uv(i,r),size(i),levels[i-1],corner(i-1),offset);
 // The original composes the result only inside the gstate's clip (Context+0x108, Shape at
 // +8), so the last pass, at device size, draws only there; at least one texel keeps its
 // timestamp. As KWin, every level still covers the whole region.
 int c[4]={x0,y0,w,h};
 if(uint64_t gstate=field(context,0x108))if(uint64_t shape=field(reinterpret_cast<void *>(gstate),8)){
  int s[4];boundsOf(shape,s);
  int cx0=std::max(x0,s[0]),cy0=std::max(y0,s[1]),cx1=std::min(x1,s[0]+s[2]),cy1=std::min(y1,s[1]+s[3]);
  c[0]=cx0;c[1]=cy0;c[2]=std::max(1,cx1-cx0);c[3]=std::max(1,cy1-cy0);
  if(cx1<=cx0||cy1<=cy0){c[0]=x0;c[1]=y0;}
 }
 memcpy(composed,c,sizeof composed);
 uv(1,r);
 const float part[4]={r[0]+r[2]*(c[0]-x0)/w,r[1]+r[3]*(c[1]-y0)/h,r[2]*c[2]/w,r[3]*c[3]/h};
 pass(buffer,p->last,levels[1],part,size(1),target,MTLRegionMake2D(c[0]-x0,c[1]-y0,c[2],c[3]),offset,&colour,samples,MTLCounterDontSample,slot+1,noiseFor(source.device,noiseStrength));
 if(samples)[buffer addCompletedHandler:^(id<MTLCommandBuffer>){
  NSData *data=[samples resolveCounterRange:NSMakeRange(slot,2)];
  auto ts=static_cast<const MTLCounterResultTimestamp *>(data.bytes);
  MTLTimestamp cpu=0,gpu=0;[samples.device sampleTimestamps:&cpu gpuTimestamp:&gpu];
  if(!ts||data.length<2*sizeof *ts||ts[0].timestamp==MTLCounterErrorValue||ts[1].timestamp==MTLCounterErrorValue||ts[1].timestamp<=ts[0].timestamp||gpu<=timer->gpu)return;
  gpuNanos+=uint64_t(double(ts[1].timestamp-ts[0].timestamp)*double(cpu-timer->cpu)/double(gpu-timer->gpu));++gpuBlurs;
 }];
 last.width=w;last.height=h;last.logicalWidth=lw;last.logicalHeight=lh;last.blurFormat=(unsigned long)target.pixelFormat;last.matrixed=matrix!=nullptr;last.noise=noiseStrength;
 return out;
}

// KWin's Effect-blur settings, one for every backdrop as in KWin (kawase-on).
inline std::atomic<int> settingStrength{15},settingSaturation{150},settingNoise{5};
inline std::atomic<unsigned> dropped{0};
// The last distinct backdrop blurs (by surface size, at most eight): texels per point, the
// device scale, and whether KWin's passes ran.
struct Recent {int width=0,height=0;double ratio=0,device=0;bool kwin=false;unsigned count=0;};
inline std::mutex recentLock;
inline std::vector<Recent> recent;
inline void remember(int width,int height,double ratio,double device,bool kwin){
 std::lock_guard<std::mutex> hold(recentLock);
 auto r=std::find_if(recent.begin(),recent.end(),[&](const Recent &x){return x.width==width&&x.height==height;});
 if(r==recent.end()){if(recent.size()>=8)recent.erase(recent.begin());recent.push_back({width,height});r=recent.end()-1;}
 r->ratio=ratio;r->device=device;r->kwin=kwin;r->count++;
}
// Set by emit_filter for a blurred backdrop's gaussianBlur node, cleared on every other call:
// the GaussianBlurFilter::render that emit_filter then calls takes it.
inline thread_local bool backdropBlur=false;
inline thread_local uint64_t backdropHead=0;
// What emit_filter did with the current chain's leading colour node, for kawase-trace.
inline thread_local const char *leading="none";
// The Render::Filters of the backdrop Gaussians KWin's passes take, the last 32: the render
// tree keeps a layer's filter across frames, so its next damage is grown by KWin's reach.
constexpr size_t backdropSlots=32;
inline std::atomic<uint64_t> backdropFilters[backdropSlots];
inline std::atomic<unsigned> backdropNext{0};
inline bool backdropFilter(uint64_t filter){
 for(auto &f:backdropFilters)if(f==filter)return true;
 return false;
}
inline std::atomic<unsigned> grown{0};
inline thread_local Mak4FilterChain filterChain{};
struct Mark {void *surface=nullptr;double radius=0;uint64_t head=0;};
inline thread_local Mark pending;
inline thread_local unsigned char params[paramsSize];
// The pool surface the original composes, released once blur_surface returns.
struct Result {void *context=nullptr,*surface=nullptr;};
inline thread_local Result result;
inline bool gaussian(uint64_t node){
 auto filter=node?field(reinterpret_cast<void *>(node),0x10):0,impl=filter?field(reinterpret_cast<void *>(filter),0x40):0;
 return impl&&uint64_t(ptrauth_strip(reinterpret_cast<void *>(field(reinterpret_cast<void *>(impl),0)),ptrauth_key_asda))==gaussianVtable+slide();
}
// Texels per point of the context's current transform (Context+0x108 gstate, +0x18
// transform: the uniform scale at +0x80 unless flag bit 4 at +0x90 marks a general matrix).
inline double gstateScale(void *context){
 auto gstate=context?field(context,0x108):0,transform=gstate?field(reinterpret_cast<void *>(gstate),0x18):0;
 if(!transform||((*reinterpret_cast<uint8_t *>(transform+0x90)>>4)&1))return 0;
 return *reinterpret_cast<double *>(transform+0x80);
}
// Whether blur() will run KWin's passes on SURFACE in CONTEXT, judged before the chain
// runs with blur()'s own size checks: a colour node leading the Gaussian goes only then.
// The context's transform supplies the texels per point blur() takes from the radius.
inline bool fits(void *context,void *surface){
 id<MTLTexture> source=surface?(__bridge id<MTLTexture>)(void *)field(surface,0x60):nil;
 auto dest=context?(void *)field(context,0x118):nullptr;
 double ratio=gstateScale(context);
 if(!source||!dest||!(ratio>0)||!std::isfinite(ratio))return false;
 auto b=reinterpret_cast<const int *>(static_cast<char *>(surface)+0x20),d=reinterpret_cast<const int *>(static_cast<char *>(dest)+0x20);
 int clip[4],logical[2];
 return strength(settingStrength).iterations&&!region(b,d,source,ratio,clip,logical);
}
// colorTransformMatrix(Saturation / 100, 1.0) in CAColorMatrix order, or null at 100.
inline const float *saturationMatrix(float out[20]){
 int value=settingSaturation;if(value==100)return nullptr;
 double s=value/100.0;const double l[3]={.2126,.7152,.0722};
 memset(out,0,20*sizeof *out);
 for(int row=0;row<3;row++)for(int col=0;col<3;col++)out[row*5+col]=float((1-s)*l[col]+(row==col?s:0));
 out[18]=1;
 return out;
}
}

// Called from the entries below with the saved x0-x7 at regs[0..7], the caller's lr at regs[27].
extern "C" __attribute__((used,visibility("hidden"))) void mak4_kawase_render(uint64_t *regs) noexcept {
 using namespace serverKawase;
 pending={};
 bool backdrop=backdropBlur&&regs[27]-slide()==renderReturn;backdropBlur=false;
 if(mode==Off||!regs[4])return;
 ++renders;
 auto filter=reinterpret_cast<void *>(regs[1]);
 if(!backdrop||!filter)return;
 void *surface=reinterpret_cast<void *>(regs[4]);
 auto keys=reinterpret_cast<void *>(field(filter,0x38));
 pending={surface,keys?floatValue(keys,0x127,0):0,backdropHead};
}
extern "C" __attribute__((used,visibility("hidden"))) void mak4_kawase_blur(uint64_t *regs) noexcept {
 using namespace serverKawase;
 Mark mark=pending;pending={};
 if(mode!=Off)++surfaces;
 if(!mark.surface||mark.surface!=reinterpret_cast<void *>(regs[1])||!regs[2])return;
 ++marked;
 auto context=reinterpret_cast<void *>(regs[0]);
 auto radius=reinterpret_cast<const float *>(regs[2]);
 double ratio=radius[0]/mark.radius,device=gstateScale(context);
 id<MTLTexture> source=(__bridge id<MTLTexture>)(void *)field(mark.surface,0x60);
 last={settingStrength,int(source.width),int(source.height),0,0,ratio,(unsigned long)source.pixelFormat};
 if(mode!=Active)return;
 // KWin copies the screen at device resolution; a capture below it is left to QuartzCore.
 float matrix[20];
 Call call{nullptr,{int(source.width),int(source.height)},{},{},{},ratio,device,{radius[0],radius[1]}};
 memcpy(call.bounds,static_cast<char *>(mark.surface)+0x20,16);
 if(auto dest=reinterpret_cast<void *>(field(context,0x118))){
  memcpy(call.dest,static_cast<char *>(dest)+0x20,16);
  if(id<MTLTexture> t=(__bridge id<MTLTexture>)(void *)field(dest,0x60)){call.destTexture[0]=int(t.width);call.destTexture[1]=int(t.height);}
 }
 refused=radius[0]!=radius[1]?"anisotropic radius":!(device>0)?"no uniform scale":std::fabs(ratio-device)>1e-3*device?"capture below device scale":nullptr;
 memcpy(params,reinterpret_cast<const void *>(regs[2]),paramsSize);
 uint32_t extra;memcpy(&extra,params+0x2c,4);
 uint32_t format;memcpy(&format,static_cast<char *>(mark.surface)+0x44,4);
 uint32_t flags=(uint32_t(params[0x30]&4)<<15^0x20000)|extra|(format&0x30);
 void *out=refused?nullptr:blur(context,mark.surface,settingStrength,settingNoise,ratio,saturationMatrix(matrix),flags);
 call.leading=leading;if(out)memcpy(call.clip,composed,sizeof composed);
 call.flags=flags;memcpy(call.offset,params+8,8);memcpy(&call.s0,&regs[10],4);memcpy(&call.s1,&regs[12],4);
 if(out)if(id<MTLTexture> t=(__bridge id<MTLTexture>)(void *)field(out,0x60)){call.out[0]=int(t.width);call.out[1]=int(t.height);call.out[2]=int(t.pixelFormat);}
 if(!out){
  call.result=refused;record(call);
  ++fallbacks;remember(int(source.width),int(source.height),ratio,device,false);return;
 }
 call.result="KWin";record(call);
 remember(int(source.width),int(source.height),ratio,device,true);
 ++blurred;
 result={context,out};
 regs[1]=uint64_t(out);
 mak4_filter_chain_replaced(&filterChain,mark.head);
 float zero[2]={0,0};memcpy(params,zero,sizeof zero);
 memset(params+0x10,0,16);memset(params+0x28,0,4);params[0x30]&=~8;
 regs[2]=uint64_t(params);
}
extern "C" __attribute__((used,visibility("hidden"))) void mak4_kawase_blur_done(uint64_t *) noexcept {
 using namespace serverKawase;
 if(!result.surface)return;
 releaseSurfaceTo(result.context,result.surface);
 result={};
}
// KWin grows the repaint below a blur by its expandSize (blur.cpp,
// setPixelsToExpandRepaintsBelowOpaqueRegions); QuartzCore grows the damage under a backdrop
// by Apple's Gaussian reach, which for Mission Control's materials falls short of KWin's, so
// a change under them left the blur past that reach a frame behind. The damage path's DOD
// of a Gaussian KWin's passes replace also covers the rect grown by expandSize.
struct Grow {double *rect=nullptr;double from[4]{};};
static thread_local Grow growing;
extern "C" __attribute__((used,visibility("hidden"))) void mak4_kawase_dod(uint64_t *regs) noexcept {
 using namespace serverKawase;
 growing={};
 if(mode!=Active||regs[27]-slide()!=damageReturn||!backdropFilter(regs[1])||!regs[3])return;
 auto rect=reinterpret_cast<double *>(regs[3]);
 if(!(rect[2]>0&&rect[3]>0&&rect[2]<1e300&&rect[3]<1e300))return;
 growing.rect=rect;memcpy(growing.from,rect,sizeof growing.from);
}
extern "C" __attribute__((used,visibility("hidden"))) void mak4_kawase_dod_done(uint64_t *) noexcept {
 using namespace serverKawase;
 static const double expandSize[4]={10,20,50,150};
 if(!growing.rect)return;
 double *r=growing.rect,e=expandSize[strength(settingStrength).iterations-1];
 double x0=std::min(r[0],growing.from[0]-e),y0=std::min(r[1],growing.from[1]-e);
 double x1=std::max(r[0]+r[2],growing.from[0]+growing.from[2]+e),y1=std::max(r[1]+r[3],growing.from[1]+growing.from[3]+e);
 if(r[2]>0&&r[3]>0){r[0]=x0;r[1]=y0;r[2]=x1-x0;r[3]=y1-y0;++grown;}
 growing={};
}
// regs: x0-x8 at [0..8], the caller's x25 at [9], the caller's sp at [10], q0 at [12], q1 at
// [14], the caller's lr at [29]. Returns non-zero to skip the original. In a backdrop whose
// chain starts with gaussianBlur, later colour nodes are skipped only after blur_surface
// replaces it. A colour node directly before the Gaussian (Mission Control's materials)
// is skipped when KWin's passes will fit. Refused replacements keep QuartzCore's chain.
extern "C" __attribute__((used,visibility("hidden"))) int mak4_kawase_emit(uint64_t *regs) noexcept {
 using namespace serverKawase;
 backdropBlur=false;
 if(mode==Off)return 0;
 uint64_t site=regs[29]-slide();
 if(site!=backdropReturn&&site!=groupReturn)return 0;
 uint64_t head=site==backdropReturn?regs[9]:field(reinterpret_cast<void *>(regs[10]),0x10);
 bool blur=false;
 for(uint64_t node=head,n=0;node&&n<16&&!blur;node=field(reinterpret_cast<void *>(node),0),n++)blur=gaussian(node);
 if(!blur)return 0;
 float s1;memcpy(&s1,&regs[14],4);
 auto surface=reinterpret_cast<void *>(regs[3]);
 if(mode==Passive){
  std::lock_guard<std::mutex> hold(callersLock);
  int width=0;if(surface){id<MTLTexture> t=(__bridge id<MTLTexture>)(void *)field(surface,0x60);width=int(t.width);}
  auto c=std::find_if(callers.begin(),callers.end(),[&](const Caller &x){return x.site==site&&x.surface[0]==width;});
  if(c==callers.end()){if(callers.size()>=8)return 0;callers.push_back({});c=callers.end()-1;c->site=site;}
  c->calls++;if(gaussian(regs[1])){c->blurs++;if(!gaussian(head))c->colourFirst++;}
  auto context=regs[0]?reinterpret_cast<void *>(field(reinterpret_cast<void *>(regs[0]),0)):nullptr;
  if(surface){id<MTLTexture> t=(__bridge id<MTLTexture>)(void *)field(surface,0x60);c->surface[0]=int(t.width);c->surface[1]=int(t.height);memcpy(c->bounds,static_cast<char *>(surface)+0x20,16);}
  if(context){if(auto dest=field(context,0x118))memcpy(c->dest,reinterpret_cast<char *>(dest)+0x20,16);c->scale=gstateScale(context);}
  memcpy(&c->s0,&regs[12],4);c->s1=s1;
  return 0;
 }
 // Decided once per chain, at its head: a colour node directly before the Gaussian.
 static thread_local bool colourLed=false;
 if(regs[1]==head){
  auto context=regs[0]?reinterpret_cast<void *>(field(reinterpret_cast<void *>(regs[0]),0)):nullptr;
  uint64_t next=head?field(reinterpret_cast<void *>(head),0):0;
  colourLed=!gaussian(head)&&gaussian(next)&&fits(context,surface);
  leading=gaussian(head)?"none":colourLed?"dropped":"kept";
 }
 int action=mak4_filter_chain_emit(&filterChain,head,regs[1],gaussian(head),colourLed,gaussian(regs[1]),s1);
 if(action==MAK4_FILTER_MARK){
  backdropHead=head;backdropBlur=true;
  if(uint64_t filter=field(reinterpret_cast<void *>(regs[1]),0x10);!backdropFilter(filter))backdropFilters[backdropNext++%backdropSlots]=filter;
 }
 if(action!=MAK4_FILTER_SKIP)return 0;
 ++dropped;
 return 1;
}
extern "C" void *mak4_kawase_render_resume,*mak4_kawase_blur_resume,*mak4_kawase_emit_resume,*mak4_kawase_dod_resume;
__attribute__((used,visibility("hidden"))) void *mak4_kawase_render_resume,*mak4_kawase_blur_resume,*mak4_kawase_emit_resume,*mak4_kawase_dod_resume;
// x29/x30 frame for backtraces; x0-x8 and q0-q7 (arguments, indirect result) saved.
asm(R"(
 .macro MAK4_KAWASE_ENTRY name, handler, resume
 .text
 .p2align 2
 .private_extern \name
\name:
 stp x29,x30,[sp,#-16]!
 mov x29,sp
 sub sp,sp,#208
 stp x0,x1,[sp]
 stp x2,x3,[sp,#16]
 stp x4,x5,[sp,#32]
 stp x6,x7,[sp,#48]
 str x8,[sp,#64]
 stp q0,q1,[sp,#80]
 stp q2,q3,[sp,#112]
 stp q4,q5,[sp,#144]
 stp q6,q7,[sp,#176]
 mov x0,sp
 bl \handler
 ldp x0,x1,[sp]
 ldp x2,x3,[sp,#16]
 ldp x4,x5,[sp,#32]
 ldp x6,x7,[sp,#48]
 ldr x8,[sp,#64]
 ldp q0,q1,[sp,#80]
 ldp q2,q3,[sp,#112]
 ldp q4,q5,[sp,#144]
 ldp q6,q7,[sp,#176]
 add sp,sp,#208
 ldp x29,x30,[sp],#16
 adrp x16,\resume@PAGE
 ldr x16,[x16,\resume@PAGEOFF]
 br x16
 .endm
 // As above, also passing the caller's x25 and sp; a non-zero result returns to the caller.
 .macro MAK4_KAWASE_SKIP_ENTRY name, handler, resume
 .text
 .p2align 2
 .private_extern \name
\name:
 stp x29,x30,[sp,#-16]!
 mov x29,sp
 sub sp,sp,#224
 stp x0,x1,[sp]
 stp x2,x3,[sp,#16]
 stp x4,x5,[sp,#32]
 stp x6,x7,[sp,#48]
 stp x8,x25,[sp,#64]
 add x16,sp,#240
 str x16,[sp,#80]
 stp q0,q1,[sp,#96]
 stp q2,q3,[sp,#128]
 stp q4,q5,[sp,#160]
 stp q6,q7,[sp,#192]
 mov x0,sp
 bl \handler
 mov w16,w0
 ldp x0,x1,[sp]
 ldp x2,x3,[sp,#16]
 ldp x4,x5,[sp,#32]
 ldp x6,x7,[sp,#48]
 ldr x8,[sp,#64]
 ldp q0,q1,[sp,#96]
 ldp q2,q3,[sp,#128]
 ldp q4,q5,[sp,#160]
 ldp q6,q7,[sp,#192]
 add sp,sp,#224
 ldp x29,x30,[sp],#16
 cbz w16,1f
 ret
1:
 adrp x16,\resume@PAGE
 ldr x16,[x16,\resume@PAGEOFF]
 br x16
 .endm
 // As MAK4_KAWASE_ENTRY, but calls the original and then \done, with the saved registers (x0,
 // x1, q0 and q1 holding the original's results), before returning to the caller.
 // The continuation starts with the original's pacibsp, which signs this entry's return.
 .macro MAK4_KAWASE_WRAP_ENTRY name, handler, done, resume
 .text
 .p2align 2
 .private_extern \name
\name:
 stp x29,x30,[sp,#-16]!
 mov x29,sp
 sub sp,sp,#208
 stp x0,x1,[sp]
 stp x2,x3,[sp,#16]
 stp x4,x5,[sp,#32]
 stp x6,x7,[sp,#48]
 str x8,[sp,#64]
 stp q0,q1,[sp,#80]
 stp q2,q3,[sp,#112]
 stp q4,q5,[sp,#144]
 stp q6,q7,[sp,#176]
 mov x0,sp
 bl \handler
 ldp x0,x1,[sp]
 ldp x2,x3,[sp,#16]
 ldp x4,x5,[sp,#32]
 ldp x6,x7,[sp,#48]
 ldr x8,[sp,#64]
 ldp q0,q1,[sp,#80]
 ldp q2,q3,[sp,#112]
 ldp q4,q5,[sp,#144]
 ldp q6,q7,[sp,#176]
 adrp x16,\resume@PAGE
 ldr x16,[x16,\resume@PAGEOFF]
 blr x16
 stp x0,x1,[sp]
 stp q0,q1,[sp,#80]
 mov x0,sp
 bl \done
 ldp x0,x1,[sp]
 ldp q0,q1,[sp,#80]
 add sp,sp,#208
 ldp x29,x30,[sp],#16
 ret
 .endm
 MAK4_KAWASE_ENTRY _mak4_kawase_render_entry, _mak4_kawase_render, _mak4_kawase_render_resume
 MAK4_KAWASE_WRAP_ENTRY _mak4_kawase_blur_entry, _mak4_kawase_blur, _mak4_kawase_blur_done, _mak4_kawase_blur_resume
 MAK4_KAWASE_SKIP_ENTRY _mak4_kawase_emit_entry, _mak4_kawase_emit, _mak4_kawase_emit_resume
 MAK4_KAWASE_WRAP_ENTRY _mak4_kawase_dod_entry, _mak4_kawase_dod, _mak4_kawase_dod_done, _mak4_kawase_dod_resume
)");
extern "C" void mak4_kawase_render_entry(),mak4_kawase_blur_entry(),mak4_kawase_emit_entry(),mak4_kawase_dod_entry();

namespace serverKawase {
struct Site {const Routine &routine;void (*entry)();void **resume;};
inline const Site sites[]={{render,mak4_kawase_render_entry,&mak4_kawase_render_resume},{blurSurface,mak4_kawase_blur_entry,&mak4_kawase_blur_resume},{emitFilter,mak4_kawase_emit_entry,&mak4_kawase_emit_resume},{dod,mak4_kawase_dod_entry,&mak4_kawase_dod_resume}};
inline void stub(const Site &s,uint32_t words[4]){
 auto entry=uint64_t(ptrauth_strip((void *)s.entry,ptrauth_key_function_pointer));
 words[0]=jump[0];words[1]=jump[1];words[2]=uint32_t(entry);words[3]=uint32_t(entry>>32);
}
inline bool hooked(const Site &s){uint32_t words[4];stub(s,words);return !memcmp(at(s.routine.address),words,sizeof words);}
// The four original instructions, then "ldr x16,#8; br x16; .quad" the fifth. Kept for the
// life of the image: a thread may still be inside it after the hook is removed.
inline void *continuation(const Site &s){
 if(*s.resume)return *s.resume;
 void *page=mmap(nullptr,vm_page_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);
 if(page==MAP_FAILED)throw std::runtime_error("Cannot allocate a QuartzCore continuation");
 auto words=static_cast<uint32_t *>(page);uint64_t next=uint64_t(at(s.routine.address))+16;
 memcpy(words,s.routine.words,16);words[4]=jump[0];words[5]=jump[1];memcpy(words+6,&next,8);
 if(mprotect(page,vm_page_size,PROT_READ|PROT_EXEC)){munmap(page,vm_page_size);throw std::runtime_error("QuartzCore continuation cannot be executable");}
 sys_icache_invalidate(page,vm_page_size);
 return *s.resume=page;
}
inline bool captured(){return *at(captureScale)==deviceScaleWord;}
inline const char *name(){int m=mode;return m==Active?"active":m==Passive?"passive (counting only)":"off";}
void report(std::ostream &out){
 if(!slide()){out<<"PASS: Kawase blur off; QuartzCore is not the reverse-engineered build.\n";return;}
 bool original=true;
 for(auto &s:sites)original&=!memcmp(at(s.routine.address),s.routine.words,sizeof s.routine.words);
 original&=*at(captureScale)==captureScaleWord;
 if(mode==Off&&!original){out<<"ERROR: Kawase blur off, but QuartzCore's blur entry points are not its original instructions.\n";return;}
 out<<"PASS: Kawase blur "<<name()<<(original?" (QuartzCore's original instructions)":"")<<"; "<<renders<<" gaussianBlur render(s), "<<surfaces<<" blur_surface call(s), "<<marked<<" marked, "<<blurred<<" with KWin's passes, "<<fallbacks<<" left to QuartzCore";
 out<<", "<<levelSets<<" blur pyramid(s) allocated, "<<grown<<" damage rect(s) grown to KWin's reach";
 if(unsigned n=gpuBlurs)out<<"; GPU "<<gpuNanos/n/1e6<<" ms per blur (mean of "<<n<<")";
 if(last.strength)out<<"; last marked: strength "<<last.strength<<", "<<last.width<<"x"<<last.height<<" px at "<<last.ratio<<" px/pt ("<<last.logicalWidth<<"x"<<last.logicalHeight<<" logical), pixel format "<<last.format<<(last.width?", blurred in format "+std::to_string(last.blurFormat):std::string())<<(last.matrixed?", colour matrix applied":"")<<(last.width?", noise "+std::to_string(last.noise):std::string());
 out<<"; "<<dropped<<" Apple backdrop filter(s) dropped, "<<(captured()?"captures at device scale":"captures at Apple's scales")<<"; settings: BlurStrength "<<settingStrength<<", Saturation "<<settingSaturation<<", NoiseStrength "<<settingNoise;
 out<<".\n";
 {std::lock_guard<std::mutex> hold(recentLock);
  for(auto &r:recent)out<<"  backdrop blur "<<r.width<<"x"<<r.height<<": "<<r.count<<" frame(s), "<<r.ratio<<" px/pt at device "<<r.device<<", "<<(r.kwin?"KWin's passes":"left to QuartzCore")<<"\n";}
 {std::lock_guard<std::mutex> hold(callersLock);
  for(auto &c:callers)out<<"  emit_filter from 0x"<<std::hex<<c.site<<std::dec<<": "<<c.calls<<" call(s) in blur chains, "<<c.blurs<<" blur(s), "<<c.colourFirst<<" after a colour node; surface "<<c.surface[0]<<"x"<<c.surface[1]<<" bounds "<<c.bounds[0]<<","<<c.bounds[1]<<" "<<c.bounds[2]<<"x"<<c.bounds[3]<<", dest "<<c.dest[0]<<","<<c.dest[1]<<" "<<c.dest[2]<<"x"<<c.dest[3]<<", scale "<<c.scale<<", s0 "<<c.s0<<" s1 "<<c.s1<<"\n";}
}
void trace(std::ostream &out){
 std::lock_guard<std::mutex> hold(callsLock);
 out<<calls.size()<<" marked backdrop(s), oldest first:\n";
 for(auto &c:calls)out<<"  "<<(c.result?c.result:"failed")<<": texture "<<c.texture[0]<<"x"<<c.texture[1]<<" bounds "<<c.bounds[0]<<","<<c.bounds[1]<<" "<<c.bounds[2]<<"x"<<c.bounds[3]
  <<", dest "<<c.dest[0]<<","<<c.dest[1]<<" "<<c.dest[2]<<"x"<<c.dest[3]<<" texture "<<c.destTexture[0]<<"x"<<c.destTexture[1]
  <<", radius "<<c.radius[0]<<","<<c.radius[1]<<", "<<c.ratio<<" px/pt, device "<<c.device<<", flags 0x"<<std::hex<<c.flags<<std::dec<<", out "<<c.out[0]<<"x"<<c.out[1]<<" format "<<c.out[2]<<", drawn "<<c.clip[0]<<","<<c.clip[1]<<" "<<c.clip[2]<<"x"<<c.clip[3]<<", leading colour "<<c.leading<<", offset "<<c.offset[0]<<","<<c.offset[1]<<", s0 "<<c.s0<<" s1 "<<c.s1<<"\n";
}
// Admits the image and both functions (original or hooked by this image), then hooks them.
void install(Patch patch,Mode m,Settings settings,std::ostream &out){
 if(settings.strength<1||settings.strength>15||settings.saturation<100||settings.saturation>500||settings.noise<0||settings.noise>14)
  throw std::runtime_error("Blur settings are KWin's: BlurStrength 1-15, Saturation 100-500, NoiseStrength 0-14");
 settingStrength=settings.strength;settingSaturation=settings.saturation;settingNoise=settings.noise;
 for(auto &s:sites)if(!hooked(s))admit(s.routine);
 if(*at(captureScale)!=captureScaleWord&&!captured())throw std::runtime_error("QuartzCore's backdrop capture scale does not match its recovered instruction");
 flush=(Flush)admit(arrayFlush);stop=(Flush)admit(stopEncoders);floatValue=(FloatKey)admit(floatKey);
 newSurface=(CreateSurface)admit(createSurface);releaseSurfaceTo=(ReleaseSurface)admit(releaseSurface);boundsOf=(ShapeBounds)admit(shapeBounds);
 if(mode==Off){renders=surfaces=marked=blurred=fallbacks=gpuBlurs=levelSets=grown=0;gpuNanos=0;last={};dropped=0;std::lock_guard<std::mutex> held(callersLock);callers.clear();std::lock_guard<std::mutex> kept(recentLock);recent.clear();std::lock_guard<std::mutex> traced(callsLock);calls.clear();}
 for(auto &s:sites)continuation(s);
 mode=m;
 for(auto &s:sites)if(!hooked(s)){uint32_t words[4];stub(s,words);patch(at(s.routine.address),words,4);}
 // Passive leaves rendering as it is: Apple's capture scales included.
 if(m==Active&&!captured())patch(at(captureScale),&deviceScaleWord,1);
 if(m!=Active&&captured())patch(at(captureScale),&captureScaleWord,1);
 report(out);
}
void remove(Patch patch,std::ostream &out){
 if(slide())
 {
  if(captured())patch(at(captureScale),&captureScaleWord,1);
  for(auto &s:sites)if(hooked(s))patch(at(s.routine.address),s.routine.words,4);
 }
 mode=Off;report(out);
}
}
