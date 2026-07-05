// KWin's dual Kawase blur (plugins/blur, 6.4.6) for the panel's backdrop, inside
// QuartzCore's own renderer. Runs inside WindowServer (runtime.cpp); every other blur
// in the system keeps QuartzCore's Gaussian.
//
// REA (QuartzCore UUID 5b8ceda1-6957-3595-9775-333dde684699):
// GaussianBlurFilter::render (0x188891124; x1 Render::Filter, x3 Context, x4 Surface)
// calls Context vtable +0x330, CA::OGL::Context::blur_surface (0x18882e7b0), exactly
// when x4 is set, with x1 = that surface and x2 = BlurParams {radius x, y at +0;
// ColorMatrix* +0x10; bounds Rect* +0x18; Shape* +0x20; edge mode +0x28; 0x38 bytes}.
// The radius is inputRadius (filter key 0x127, KeyValueArray::get_float_key
// 0x18879e594 on Filter+0x38) times the render scale and the layer transform's, so
// radius / inputRadius is the source surface's texels per point. Filter+0x30 is the
// CAFilter name, a Render::String (type byte 0x31 at +0xc, text at +0x1c).
// At blur_surface entry the source (Surface+0x60 MTLTexture; logical bounds at +0x20,
// texel 0,0 at their origin) is rendered but still pending in the frame's command
// buffer (Context+0xba0). Context::array_flush (0x18876b3c0) and
// MetalContext::stop_encoders (0x18876c168) close QuartzCore's batch and encoders;
// KWin's passes are then encoded on that buffer, over the source region clipped to
// the destination surface (Context+0x118), and written back in place with the colour
// matrix applied. The original runs on with radius 0 and no matrix, bounds or edge
// mode, so its compose (shape, opacity) applies to the Kawase result.
//
// Both functions start "pacibsp" and three position-independent instructions. Each
// becomes "ldr x16,#8; br x16; .quad entry" in a private copy of its code page; the
// entry saves the argument registers, calls the handler, restores them and continues
// at the four saved instructions followed by a branch to the fifth.
#import <Metal/Metal.h>
#include "server-kawase.hpp"
#include "server-height.hpp"
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <sys/mman.h>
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
constexpr uint32_t jump[]={0x58000050,0xd61f0200}; // ldr x16,#8; br x16
constexpr char prefix[]="mak4-kawase-";
constexpr size_t paramsSize=0x38;
inline std::atomic<int> mode{Off};
inline std::atomic<unsigned> renders{0},surfaces{0},marked{0},blurred{0},fallbacks{0};
inline std::atomic<uint64_t> gpuNanos{0};inline std::atomic<unsigned> gpuBlurs{0};
// While passive, the distinct filter names seen (at most eight), to confirm what is marked.
inline std::mutex namesLock;
inline std::vector<std::string> names;
struct Last {int strength=0,width=0,height=0,logicalWidth=0,logicalHeight=0;double ratio=0;unsigned long format=0;bool converted=false,contrast=false;};
inline Last last;
using Flush=void (*)(void *);using FloatKey=double (*)(void *,unsigned,double);
inline Flush flush=nullptr,stop=nullptr;inline FloatKey floatValue=nullptr;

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

// KWin blends in its output's colour description, sRGB (BT.709, gamma 2.2) on a display
// without a profile: apps' sRGB pixels reach the blur unchanged. WindowServer composites in
// the display's space (Context+0x98), so the passes run on the sRGB encoding of the
// surface. Each texel the GL_LINEAR blit ("copy") averages is converted first; the last
// upsample applies backgroundcontrast's matrix there, clamps to the 8-bit framebuffer's
// range and converts back. downsample.frag and upsample.frag are KWin's.
constexpr const char *shaders=R"(
#include <metal_stdlib>
using namespace metal;
struct V { float4 position [[position]]; float2 uv; };
struct R { float2 origin; float2 size; };
vertex V fill(uint id [[vertex_id]], constant R &r [[buffer(0)]]) {
	float2 p = float2((id << 1) & 2, id & 2);
	return { float4(p * 2 - 1, 0, 1), r.origin + float2(p.x, 1 - p.y) * r.size };
}
struct U { float2 halfpixel; float offset; };
struct C { float3x3 toSRGB; float3x3 toDisplay; float4x4 matrix; float4 bias; uint convert; uint contrast; uint2 lo; uint2 hi; };
float3 decode(float3 v) { float3 a = abs(v); return sign(v) * select(pow((a + 0.055) / 1.055, 2.4), a / 12.92, a <= 0.04045); }
float3 encode(float3 v) { float3 a = abs(v); return sign(v) * select(1.055 * pow(a, 1 / 2.4) - 0.055, a * 12.92, a <= 0.0031308); }
float4 convert(float4 p, float3x3 m) { return p.a > 0 ? float4(encode(m * decode(p.rgb / p.a)) * p.a, p.a) : p; }
fragment half4 down(V in [[stage_in]], texture2d<half> t [[texture(0)]], constant U &u [[buffer(0)]]) {
	constexpr sampler s(filter::linear, address::clamp_to_edge);
	float2 h = u.halfpixel * u.offset;
	half4 sum = t.sample(s, in.uv) * 4;
	sum += t.sample(s, in.uv - h) + t.sample(s, in.uv + h);
	sum += t.sample(s, in.uv + float2(h.x, -h.y)) + t.sample(s, in.uv - float2(h.x, -h.y));
	return sum / 8;
}
half4 upsample(float2 uv, texture2d<half> t, constant U &u) {
	constexpr sampler s(filter::linear, address::clamp_to_edge);
	float2 h = u.halfpixel * u.offset;
	half4 sum = t.sample(s, uv + float2(-h.x * 2, 0));
	sum += t.sample(s, uv + float2(-h.x, h.y)) * 2;
	sum += t.sample(s, uv + float2(0, h.y * 2));
	sum += t.sample(s, uv + float2(h.x, h.y)) * 2;
	sum += t.sample(s, uv + float2(h.x * 2, 0));
	sum += t.sample(s, uv + float2(h.x, -h.y)) * 2;
	sum += t.sample(s, uv + float2(0, -h.y * 2));
	sum += t.sample(s, uv + float2(-h.x, -h.y)) * 2;
	return sum / 12;
}
fragment half4 up(V in [[stage_in]], texture2d<half> t [[texture(0)]], constant U &u [[buffer(0)]]) {
	return upsample(in.uv, t, u);
}
fragment half4 last(V in [[stage_in]], texture2d<half> t [[texture(0)]], constant U &u [[buffer(0)]], constant C &c [[buffer(1)]]) {
	float4 p = float4(upsample(in.uv, t, u));
	if (c.contrast)
		p = c.matrix * p + c.bias;
	p = clamp(p, 0.0, 1.0);
	return half4(c.convert ? convert(p, c.toDisplay) : p);
}
fragment half4 copy(V in [[stage_in]], texture2d<float> t [[texture(0)]], constant C &c [[buffer(1)]]) {
	float2 p = in.uv * float2(t.get_width(), t.get_height()) - 0.5, f = p - floor(p);
	int2 i = int2(floor(p)), lo = int2(c.lo), hi = int2(c.hi);
	float4 a = t.read(uint2(clamp(i, lo, hi))), b = t.read(uint2(clamp(i + int2(1, 0), lo, hi)));
	float4 d = t.read(uint2(clamp(i + int2(0, 1), lo, hi))), e = t.read(uint2(clamp(i + int2(1, 1), lo, hi)));
	if (c.convert) {
		a = convert(a, c.toSRGB); b = convert(b, c.toSRGB);
		d = convert(d, c.toSRGB); e = convert(e, c.toSRGB);
	}
	return half4(mix(mix(a, b, f.x), mix(d, e, f.x), f.y));
}
)";
// struct C above: float3x3 is three float4 columns, float4x4 four.
struct Colour {float toSRGB[12],toDisplay[12],matrix[16],bias[4];uint32_t convert,contrast,lo[2],hi[2],pad[2];};
static_assert(sizeof(Colour)==208);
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

// The display space's encoding as sRGB: its transfer function must be sRGB's (Display P3
// and Apple's built-in panels), leaving one linear 3x3 matrix, read from CoreGraphics'
// own colour matching. Any other space is blurred in its own encoding.
struct Transform {bool convert=false;float toSRGB[9]{},toDisplay[9]{};};
inline std::mutex transformLock;
inline std::map<CGColorSpaceRef,Transform> transforms;
inline bool match(CGColorSpaceRef from,CGColorSpaceRef to,const CGFloat in[3],CGFloat out[3]){
 const CGFloat components[4]={in[0],in[1],in[2],1};
 CGColorRef a=CGColorCreate(from,components),b=a?CGColorCreateCopyByMatchingToColorSpace(to,kCGRenderingIntentDefault,a,nullptr):nullptr;
 bool ok=b&&CGColorGetNumberOfComponents(b)==4;
 if(ok)memcpy(out,CGColorGetComponents(b),3*sizeof *out);
 if(b)CGColorRelease(b);if(a)CGColorRelease(a);
 return ok;
}
inline Transform transformFor(CGColorSpaceRef space){
 std::lock_guard<std::mutex> hold(transformLock);
 if(auto found=transforms.find(space);found!=transforms.end())return found->second;
 Transform t;
 CGColorSpaceRef srgb=CGColorSpaceCreateWithName(kCGColorSpaceSRGB),linearSRGB=CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
 CGColorSpaceRef linear=space&&CGColorSpaceGetModel(space)==kCGColorSpaceModelRGB?CGColorSpaceCreateLinearized(space):nullptr;
 if(linear&&!CFEqual(space,srgb)){
  bool curve=true;double m[9];
  for(double v:{0.02,0.2,0.5,0.8,1.0})for(int k=0;k<3;k++){
   CGFloat in[3]={0,0,0},out[3];in[k]=v;
   double want=v<=0.04045?v/12.92:std::pow((v+0.055)/1.055,2.4);
   curve&=match(space,linear,in,out)&&std::fabs(out[k]-want)<1e-3;
  }
  for(int j=0;j<3&&curve;j++){
   CGFloat in[3]={0,0,0},out[3];in[j]=1;
   curve&=match(linear,linearSRGB,in,out);
   for(int k=0;k<3;k++)m[k*3+j]=out[k];
  }
  double det=m[0]*(m[4]*m[8]-m[5]*m[7])-m[1]*(m[3]*m[8]-m[5]*m[6])+m[2]*(m[3]*m[7]-m[4]*m[6]);
  if(curve&&std::fabs(det)>1e-6){
   double inv[9]={m[4]*m[8]-m[5]*m[7],m[2]*m[7]-m[1]*m[8],m[1]*m[5]-m[2]*m[4],
    m[5]*m[6]-m[3]*m[8],m[0]*m[8]-m[2]*m[6],m[2]*m[3]-m[0]*m[5],
    m[3]*m[7]-m[4]*m[6],m[1]*m[6]-m[0]*m[7],m[0]*m[4]-m[1]*m[3]};
   for(int i=0;i<9;i++){t.toSRGB[i]=float(m[i]);t.toDisplay[i]=float(inv[i]/det);}
   t.convert=true;
  }
 }
 if(linear)CGColorSpaceRelease(linear);
 CGColorSpaceRelease(linearSRGB);CGColorSpaceRelease(srgb);
 if(space)CGColorSpaceRetain(space);
 return transforms[space]=t;
}

// One pass over the target rect; uv spans the source rect, halfpixel is 0.5 / the
// size of the texture being read, as in blur.cpp.
inline void pass(id<MTLCommandBuffer> buffer,id<MTLRenderPipelineState> state,id<MTLTexture> from,MTLRegion fromRect,id<MTLTexture> to,MTLRegion toRect,double offset,
 const Colour *colour=nullptr,id<MTLCounterSampleBuffer> samples=nil,NSUInteger start=MTLCounterDontSample,NSUInteger end=MTLCounterDontSample){
 MTLRenderPassDescriptor *rp=[MTLRenderPassDescriptor renderPassDescriptor];
 if(samples){
  auto a=rp.sampleBufferAttachments[0];a.sampleBuffer=samples;
  a.startOfVertexSampleIndex=start;a.endOfVertexSampleIndex=MTLCounterDontSample;
  a.startOfFragmentSampleIndex=MTLCounterDontSample;a.endOfFragmentSampleIndex=end;
 }
 rp.colorAttachments[0].texture=to;
 bool whole=toRect.origin.x==0&&toRect.origin.y==0&&toRect.size.width==to.width&&toRect.size.height==to.height;
 rp.colorAttachments[0].loadAction=whole?MTLLoadActionDontCare:MTLLoadActionLoad;
 rp.colorAttachments[0].storeAction=MTLStoreActionStore;
 id<MTLRenderCommandEncoder> e=[buffer renderCommandEncoderWithDescriptor:rp];
 [e setRenderPipelineState:state];
 [e setViewport:(MTLViewport){double(toRect.origin.x),double(toRect.origin.y),double(toRect.size.width),double(toRect.size.height),0,1}];
 float r[4]={float(fromRect.origin.x)/from.width,float(fromRect.origin.y)/from.height,float(fromRect.size.width)/from.width,float(fromRect.size.height)/from.height};
 [e setVertexBytes:r length:sizeof r atIndex:0];
 struct {float x,y,offset,pad;} u={0.5f/from.width,0.5f/from.height,float(offset),0};
 [e setFragmentBytes:&u length:sizeof u atIndex:0];
 if(colour)[e setFragmentBytes:colour length:sizeof *colour atIndex:1];
 [e setFragmentTexture:from atIndex:0];
 [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
 [e endEncoding];
}
inline uint64_t field(const void *base,size_t offset){uint64_t v;memcpy(&v,static_cast<const char *>(base)+offset,sizeof v);return v;}

// blur.cpp on the source region: textures[0] is the region at logical size, each level
// qRound(size / 2^i), and the last upsample draws at device size. matrix is the colorMatrix
// QuartzCore fused into the blur (BlurParams+0x10, CAColorMatrix order), or null.
inline bool blur(void *context,void *surface,int value,double ratio,const float *matrix){
 id<MTLTexture> source=(__bridge id<MTLTexture>)(void *)field(surface,0x60);
 auto dest=(void *)field(context,0x118);
 if(!source||!dest||!(ratio>0)||!std::isfinite(ratio))return false;
 auto b=reinterpret_cast<const int *>(static_cast<char *>(surface)+0x20),d=reinterpret_cast<const int *>(static_cast<char *>(dest)+0x20);
 int x0=std::max(b[0],d[0]),y0=std::max(b[1],d[1]);
 int x1=std::min({b[0]+b[2],d[0]+d[2],b[0]+int(source.width)}),y1=std::min({b[1]+b[3],d[1]+d[3],b[1]+int(source.height)});
 int w=x1-x0,h=y1-y0;
 if(w<=0||h<=0)return false;
 auto [iterations,offset]=strength(value);
 int lw=int(std::lround(w/ratio)),lh=int(std::lround(h/ratio));
 if(!iterations||std::lround(lw/double(1<<iterations))<1||std::lround(lh/double(1<<iterations))<1)return false;
 auto p=pipelinesFor(source.device,source.pixelFormat);if(!p)return false;
 Transform t=transformFor(reinterpret_cast<CGColorSpaceRef>(field(context,0x98)));
 Colour colour{};
 colour.convert=t.convert;colour.contrast=matrix!=nullptr;
 for(int j=0;j<3;j++)for(int k=0;k<3;k++){colour.toSRGB[j*4+k]=t.toSRGB[k*3+j];colour.toDisplay[j*4+k]=t.toDisplay[k*3+j];}
 if(matrix)for(int k=0;k<4;k++){for(int j=0;j<4;j++)colour.matrix[j*4+k]=matrix[k*5+j];colour.bias[k]=matrix[k*5+4];}
 colour.lo[0]=uint32_t(x0-b[0]);colour.lo[1]=uint32_t(y0-b[1]);colour.hi[0]=uint32_t(x1-b[0]-1);colour.hi[1]=uint32_t(y1-b[1]-1);
 flush(context);stop(context);
 id<MTLCommandBuffer> buffer=(__bridge id<MTLCommandBuffer>)(void *)field(context,0xba0);
 if(!buffer)return false;
 NSMutableArray<id<MTLTexture>> *levels=[NSMutableArray new];
 for(int i=0;i<=iterations;i++){
  MTLTextureDescriptor *t=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:source.pixelFormat
   width:NSUInteger(std::lround(lw/double(1<<i))) height:NSUInteger(std::lround(lh/double(1<<i))) mipmapped:NO];
  t.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;t.storageMode=MTLStorageModePrivate;
  id<MTLTexture> level=[source.device newTextureWithDescriptor:t];if(!level)return false;
  [levels addObject:level];
 }
 auto whole=[](id<MTLTexture> t){return MTLRegionMake2D(0,0,t.width,t.height);};
 MTLRegion region=MTLRegionMake2D(x0-b[0],y0-b[1],w,h);
 Timer *timer=timerFor(source.device);
 id<MTLCounterSampleBuffer> samples=timer?timer->samples:nil;
 NSUInteger slot=timer?timer->next++%timerSlots*2:0;
 pass(buffer,p->copy,source,region,levels[0],whole(levels[0]),0,&colour,samples,slot);
 for(int i=0;i<iterations;i++)pass(buffer,p->down,levels[i],whole(levels[i]),levels[i+1],whole(levels[i+1]),offset);
 for(int i=iterations;i>1;i--)pass(buffer,p->up,levels[i],whole(levels[i]),levels[i-1],whole(levels[i-1]),offset);
 pass(buffer,p->last,levels[1],whole(levels[1]),source,region,offset,&colour,samples,MTLCounterDontSample,slot+1);
 [buffer addCompletedHandler:^(id<MTLCommandBuffer>){
  (void)levels;
  if(!samples)return;
  NSData *data=[samples resolveCounterRange:NSMakeRange(slot,2)];
  auto ts=static_cast<const MTLCounterResultTimestamp *>(data.bytes);
  MTLTimestamp cpu=0,gpu=0;[samples.device sampleTimestamps:&cpu gpuTimestamp:&gpu];
  if(!ts||data.length<2*sizeof *ts||ts[0].timestamp==MTLCounterErrorValue||ts[1].timestamp==MTLCounterErrorValue||ts[1].timestamp<=ts[0].timestamp||gpu<=timer->gpu)return;
  gpuNanos+=uint64_t(double(ts[1].timestamp-ts[0].timestamp)*double(cpu-timer->cpu)/double(gpu-timer->gpu));++gpuBlurs;
 }];
 last.width=w;last.height=h;last.logicalWidth=lw;last.logicalHeight=lh;last.converted=t.convert;last.contrast=matrix!=nullptr;
 return true;
}

// The marked filter of the GaussianBlurFilter::render running on this thread.
struct Mark {void *surface=nullptr;int strength=0;double radius=0;};
inline thread_local Mark pending;
inline thread_local unsigned char params[paramsSize];
inline const char *filterName(const void *filter){
 auto name=reinterpret_cast<const char *>(field(filter,0x30));
 return name&&name[0xc]==0x31?name+0x1c:nullptr;
}
inline int markedStrength(const void *filter){
 auto name=filterName(filter);
 if(!name||strncmp(name,prefix,sizeof prefix-1))return 0;
 int value=atoi(name+sizeof prefix-1);
 return value>=1&&value<=15?value:0;
}
}

// Called from the entries below with the saved x0-x7 at regs[0..7].
extern "C" __attribute__((used,visibility("hidden"))) void mak4_kawase_render(uint64_t *regs) noexcept {
 using namespace serverKawase;
 pending={};
 if(mode==Off||!regs[4])return;
 ++renders;
 auto filter=reinterpret_cast<void *>(regs[1]);
 if(mode==Passive&&filter){
  auto n=filterName(filter);std::string seen=n?std::string(n,strnlen(n,40)):"(unnamed)";
  std::lock_guard<std::mutex> hold(namesLock);
  if(names.size()<8&&std::find(names.begin(),names.end(),seen)==names.end())names.push_back(seen);
 }
 int value=filter?markedStrength(filter):0;
 if(!value)return;
 auto keys=reinterpret_cast<void *>(field(filter,0x38));
 double radius=keys?floatValue(keys,0x127,0):0;
 pending={reinterpret_cast<void *>(regs[4]),value,radius};
}
extern "C" __attribute__((used,visibility("hidden"))) void mak4_kawase_blur(uint64_t *regs) noexcept {
 using namespace serverKawase;
 Mark mark=pending;pending={};
 if(mode!=Off)++surfaces;
 if(!mark.surface||mark.surface!=reinterpret_cast<void *>(regs[1])||!regs[2])return;
 ++marked;
 auto radius=reinterpret_cast<const float *>(regs[2]);
 id<MTLTexture> source=(__bridge id<MTLTexture>)(void *)field(mark.surface,0x60);
 last={mark.strength,int(source.width),int(source.height),0,0,radius[0]/mark.radius,(unsigned long)source.pixelFormat};
 if(mode!=Active)return;
 auto matrix=reinterpret_cast<const float *>(field(radius,0x10));
 if(radius[0]!=radius[1]||!blur(reinterpret_cast<void *>(regs[0]),mark.surface,mark.strength,radius[0]/mark.radius,matrix)){++fallbacks;return;}
 ++blurred;
 memcpy(params,reinterpret_cast<const void *>(regs[2]),paramsSize);
 float zero[2]={0,0};memcpy(params,zero,sizeof zero);
 memset(params+0x10,0,16);memset(params+0x28,0,4);
 regs[2]=uint64_t(params);
}
extern "C" void *mak4_kawase_render_resume,*mak4_kawase_blur_resume;
__attribute__((used,visibility("hidden"))) void *mak4_kawase_render_resume,*mak4_kawase_blur_resume;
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
 MAK4_KAWASE_ENTRY _mak4_kawase_render_entry, _mak4_kawase_render, _mak4_kawase_render_resume
 MAK4_KAWASE_ENTRY _mak4_kawase_blur_entry, _mak4_kawase_blur, _mak4_kawase_blur_resume
)");
extern "C" void mak4_kawase_render_entry(),mak4_kawase_blur_entry();

namespace serverKawase {
struct Site {const Routine &routine;void (*entry)();void **resume;};
inline const Site sites[]={{render,mak4_kawase_render_entry,&mak4_kawase_render_resume},{blurSurface,mak4_kawase_blur_entry,&mak4_kawase_blur_resume}};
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
inline const char *name(){int m=mode;return m==Active?"active":m==Passive?"passive (counting only)":"off";}
void report(std::ostream &out){
 if(!slide()){out<<"PASS: Kawase blur off; QuartzCore is not the reverse-engineered build.\n";return;}
 bool original=true;
 for(auto &s:sites)original&=!memcmp(at(s.routine.address),s.routine.words,sizeof s.routine.words);
 if(mode==Off&&!original){out<<"ERROR: Kawase blur off, but QuartzCore's blur entry points are not its original instructions.\n";return;}
 out<<"PASS: Kawase blur "<<name()<<(original?" (QuartzCore's original instructions)":"")<<"; "<<renders<<" gaussianBlur render(s), "<<surfaces<<" blur_surface call(s), "<<marked<<" marked, "<<blurred<<" with KWin's passes, "<<fallbacks<<" left to QuartzCore";
 if(unsigned n=gpuBlurs)out<<"; GPU "<<gpuNanos/n/1e6<<" ms per blur (mean of "<<n<<")";
 if(last.strength)out<<"; last marked: strength "<<last.strength<<", "<<last.width<<"x"<<last.height<<" px at "<<last.ratio<<" px/pt ("<<last.logicalWidth<<"x"<<last.logicalHeight<<" logical), pixel format "<<last.format<<(last.width?last.converted?", blurred as sRGB":", blurred in the display encoding":"")<<(last.contrast?", contrast matrix applied":"");
 {std::lock_guard<std::mutex> hold(namesLock);if(!names.empty()){out<<"; filter names seen:";for(auto &n:names)out<<" "<<n;}}
 out<<".\n";
}
// Admits the image and both functions (original or hooked by this image), then hooks them.
void install(Patch patch,Mode m,std::ostream &out){
 for(auto &s:sites)if(!hooked(s))admit(s.routine);
 flush=(Flush)admit(arrayFlush);stop=(Flush)admit(stopEncoders);floatValue=(FloatKey)admit(floatKey);
 if(mode==Off){renders=surfaces=marked=blurred=fallbacks=gpuBlurs=0;gpuNanos=0;last={};std::lock_guard<std::mutex> hold(namesLock);names.clear();}
 for(auto &s:sites)continuation(s);
 mode=m;
 for(auto &s:sites)if(!hooked(s)){uint32_t words[4];stub(s,words);patch(at(s.routine.address),words,4);}
 report(out);
}
void remove(Patch patch,std::ostream &out){
 if(slide())
  for(auto &s:sites)if(hooked(s))patch(at(s.routine.address),s.routine.words,4);
 mode=Off;report(out);
}
}
