// Validate the Metal dual-Kawase port (KWin plugins/blur shaders) against the
// kawase.hpp CPU model on identical input. KWin blurs into GL_RGBA8 textures, so the
// 8-bit Metal result matching the double-precision model to a couple of levels proves
// the GPU passes reproduce KWin's blur. Own process, no QuartzCore hook, no window.
#import <Metal/Metal.h>
#import <simd/simd.h>
#include <cstdio>
#include <cmath>
#include <vector>
#include "kawase.hpp"

// KWin plugins/blur/shaders/{downsample,upsample}.frag, as Metal. halfpixel is the
// read texture's 0.5/size; the sampler is GL_LINEAR + GL_CLAMP_TO_EDGE.
static const char *shaders = R"(
#include <metal_stdlib>
using namespace metal;
struct V { float4 position [[position]]; float2 uv; };
vertex V fullscreen(uint id [[vertex_id]], constant float4 &part [[buffer(1)]]) {
	float2 p = float2((id << 1) & 2, id & 2);
	return { float4(p * 2 - 1, 0, 1), part.xy + float2(p.x, 1 - p.y) * part.zw };
}
struct U { float2 halfpixel; float offset; };
fragment half4 down(V in [[stage_in]], texture2d<half> t [[texture(0)]], constant U &u [[buffer(0)]]) {
	constexpr sampler s(filter::linear, address::clamp_to_edge);
	float2 h = u.halfpixel * u.offset;
	half4 sum = t.sample(s, in.uv) * 4;
	sum += t.sample(s, in.uv - h) + t.sample(s, in.uv + h);
	sum += t.sample(s, in.uv + float2(h.x, -h.y)) + t.sample(s, in.uv - float2(h.x, -h.y));
	return sum / 8;
}
fragment half4 up(V in [[stage_in]], texture2d<half> t [[texture(0)]], constant U &u [[buffer(0)]]) {
	constexpr sampler s(filter::linear, address::clamp_to_edge);
	float2 h = u.halfpixel * u.offset;
	half4 sum = t.sample(s, in.uv + float2(-h.x * 2, 0));
	sum += t.sample(s, in.uv + float2(-h.x, h.y)) * 2;
	sum += t.sample(s, in.uv + float2(0, h.y * 2));
	sum += t.sample(s, in.uv + float2(h.x, h.y)) * 2;
	sum += t.sample(s, in.uv + float2(h.x * 2, 0));
	sum += t.sample(s, in.uv + float2(h.x, -h.y)) * 2;
	sum += t.sample(s, in.uv + float2(0, -h.y * 2));
	sum += t.sample(s, in.uv + float2(-h.x, -h.y)) * 2;
	return sum / 12;
}
)";

static id<MTLTexture> tex(id<MTLDevice> dev, int w, int h, MTLTextureUsage usage)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
	d.usage = usage;
	d.storageMode = MTLStorageModeShared;
	return [dev newTextureWithDescriptor:d];
}

int main(int argc, char **argv)
{
	@autoreleasepool {
		const int W = argc > 1 ? atoi(argv[1]) : 384, H = argc > 2 ? atoi(argv[2]) : 96;
		for (int strength : {5, 10, 15}) {
			auto [iterations, offset] = kawase::strengths()[strength - 1];
			// Deterministic input: colour bands with a sharp black/white edge in the middle.
			std::vector<uint8_t> in(W * H * 4);
			std::vector<kawase::Image> cin(3, kawase::Image(W, H));
			for (int y = 0; y < H; y++)
				for (int x = 0; x < W; x++) {
					uint8_t r = x < W / 2 ? 20 : 230, g = (uint8_t)(x * 37 % 256), b = (uint8_t)(255 - x * 53 % 256);
					uint8_t *p = &in[(y * W + x) * 4];
					p[0] = b; p[1] = g; p[2] = r; p[3] = 255; // BGRA
					cin[0].p[y * W + x] = r; cin[1].p[y * W + x] = g; cin[2].p[y * W + x] = b;
				}
			id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
			id<MTLCommandQueue> q = [dev newCommandQueue];
			NSError *err = nil;
			id<MTLLibrary> lib = [dev newLibraryWithSource:@(shaders) options:nil error:&err];
			if (!dev) {
				fprintf(stderr, "no Metal device\n");
				return 1;
			}
			if (!lib) {
				fprintf(stderr, "%s\n", err.description.UTF8String);
				return 1;
			}
			auto pipe = [&](NSString *f) {
				MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
				d.vertexFunction = [lib newFunctionWithName:@"fullscreen"];
				d.fragmentFunction = [lib newFunctionWithName:f];
				d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
				return [dev newRenderPipelineStateWithDescriptor:d error:nil];
			};
			id<MTLRenderPipelineState> downS = pipe(@"down"), upS = pipe(@"up");
			std::vector<id<MTLTexture>> lv;
			for (int i = 0; i <= iterations; i++)
				lv.push_back(tex(dev, std::max(1, W >> i), std::max(1, H >> i), MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget));
			id<MTLTexture> out = tex(dev, W, H, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
			[lv[0] replaceRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0 withBytes:in.data() bytesPerRow:W * 4];
			auto pass = [&](id<MTLCommandBuffer> cb, id<MTLRenderPipelineState> st, id<MTLTexture> from, id<MTLTexture> to) {
				MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
				rp.colorAttachments[0].texture = to;
				rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
				rp.colorAttachments[0].storeAction = MTLStoreActionStore;
				id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
				[e setRenderPipelineState:st];
				struct { float hx, hy, off; } u = {0.5f / from.width, 0.5f / from.height, (float)offset};
				simd_float4 whole = {0, 0, 1, 1};
				[e setFragmentBytes:&u length:sizeof u atIndex:0];
				[e setVertexBytes:&whole length:sizeof whole atIndex:1];
				[e setFragmentTexture:from atIndex:0];
				[e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
				[e endEncoding];
			};
			id<MTLCommandBuffer> cb = [q commandBuffer];
			for (int i = 0; i < iterations; i++)
				pass(cb, downS, lv[i], lv[i + 1]);
			for (int i = iterations; i > 1; i--)
				pass(cb, upS, lv[i], lv[i - 1]);
			pass(cb, upS, lv[1], out);
			[cb commit];
			[cb waitUntilCompleted];
			std::vector<uint8_t> got(W * H * 4);
			[out getBytes:got.data() bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
			std::vector<kawase::Image> cpu;
			for (int k = 0; k < 3; k++)
				cpu.push_back(kawase::blur(cin[k], iterations, offset));
			const int bgra[3] = {2, 1, 0};
			double worst[3] = {}, sq[3] = {};
			int n = W * H;
			for (int i = 0; i < n; i++)
				for (int k = 0; k < 3; k++) {
					double d = std::fabs((double)got[i * 4 + bgra[k]] - cpu[k].p[i]);
					worst[k] = std::max(worst[k], d);
					sq[k] += d * d;
				}
			printf("strength %2d (iter %d, offset %.2f): Metal vs CPU model, levels of 255  R %.1f/%.1f  G %.1f/%.1f  B %.1f/%.1f (max/rms)\n",
			    strength, iterations, offset, worst[0], std::sqrt(sq[0] / n), worst[1], std::sqrt(sq[1] / n), worst[2], std::sqrt(sq[2] / n));
		}
	}
	return 0;
}
