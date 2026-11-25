/*
 * Validate the Metal dual-Kawase port (KWin plugins/blur shaders) against the
 * kawase.h CPU model on identical input. KWin blurs into GL_RGBA8 textures,
 * so the 8-bit Metal result matching the double-precision model to a couple
 * of levels proves the GPU passes reproduce KWin's blur. Own process, no
 * QuartzCore hook, no window.
 */
#import <Metal/Metal.h>
#import <simd/simd.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "kawase.h"

/*
 * KWin plugins/blur/shaders/{downsample,upsample}.frag, as Metal. halfpixel is
 * the read texture's 0.5/size; the sampler is GL_LINEAR + GL_CLAMP_TO_EDGE.
 */
static const char *shaders =
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct V { float4 position [[position]]; float2 uv; };\n"
"vertex V fullscreen(uint id [[vertex_id]], constant float4 &part [[buffer(1)]]) {\n"
"\tfloat2 p = float2((id << 1) & 2, id & 2);\n"
"\treturn { float4(p * 2 - 1, 0, 1), part.xy + float2(p.x, 1 - p.y) * part.zw };\n"
"}\n"
"struct U { float2 halfpixel; float offset; };\n"
"fragment half4 down(V in [[stage_in]], texture2d<half> t [[texture(0)]], constant U &u [[buffer(0)]]) {\n"
"\tconstexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"\tfloat2 h = u.halfpixel * u.offset;\n"
"\thalf4 sum = t.sample(s, in.uv) * 4;\n"
"\tsum += t.sample(s, in.uv - h) + t.sample(s, in.uv + h);\n"
"\tsum += t.sample(s, in.uv + float2(h.x, -h.y)) + t.sample(s, in.uv - float2(h.x, -h.y));\n"
"\treturn sum / 8;\n"
"}\n"
"fragment half4 up(V in [[stage_in]], texture2d<half> t [[texture(0)]], constant U &u [[buffer(0)]]) {\n"
"\tconstexpr sampler s(filter::linear, address::clamp_to_edge);\n"
"\tfloat2 h = u.halfpixel * u.offset;\n"
"\thalf4 sum = t.sample(s, in.uv + float2(-h.x * 2, 0));\n"
"\tsum += t.sample(s, in.uv + float2(-h.x, h.y)) * 2;\n"
"\tsum += t.sample(s, in.uv + float2(0, h.y * 2));\n"
"\tsum += t.sample(s, in.uv + float2(h.x, h.y)) * 2;\n"
"\tsum += t.sample(s, in.uv + float2(h.x * 2, 0));\n"
"\tsum += t.sample(s, in.uv + float2(h.x, -h.y)) * 2;\n"
"\tsum += t.sample(s, in.uv + float2(0, -h.y * 2));\n"
"\tsum += t.sample(s, in.uv + float2(-h.x, -h.y)) * 2;\n"
"\treturn sum / 12;\n"
"}\n";

static id<MTLTexture>
tex(id<MTLDevice> dev, int w, int h, MTLTextureUsage usage)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor
	    texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
	    width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];

	d.usage = usage;
	d.storageMode = MTLStorageModeShared;
	return [dev newTextureWithDescriptor:d];
}

static id<MTLRenderPipelineState>
make_pipeline(id<MTLDevice> dev, id<MTLLibrary> lib, NSString *f)
{
	MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];

	d.vertexFunction = [lib newFunctionWithName:@"fullscreen"];
	d.fragmentFunction = [lib newFunctionWithName:f];
	d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
	return [dev newRenderPipelineStateWithDescriptor:d error:nil];
}

static void
encode_pass(id<MTLCommandBuffer> cb, id<MTLRenderPipelineState> st,
    id<MTLTexture> from, id<MTLTexture> to, float offset)
{
	MTLRenderPassDescriptor *rp =
	    [MTLRenderPassDescriptor renderPassDescriptor];
	id<MTLRenderCommandEncoder> e;
	struct {
		float hx, hy, off;
	} u = {0.5f / from.width, 0.5f / from.height, offset};
	simd_float4 whole = {0, 0, 1, 1};

	rp.colorAttachments[0].texture = to;
	rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	rp.colorAttachments[0].storeAction = MTLStoreActionStore;
	e = [cb renderCommandEncoderWithDescriptor:rp];
	[e setRenderPipelineState:st];
	[e setFragmentBytes:&u length:sizeof(u) atIndex:0];
	[e setVertexBytes:&whole length:sizeof(whole) atIndex:1];
	[e setFragmentTexture:from atIndex:0];
	[e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0
	    vertexCount:3];
	[e endEncoding];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		static const int cases[] = {5, 10, 15};
		const int W = argc > 1 ? atoi(argv[1]) : 384;
		const int H = argc > 2 ? atoi(argv[2]) : 96;
		size_t is;

		for (is = 0; is < sizeof(cases) / sizeof(cases[0]); is++) {
			int strength = cases[is];
			struct kawase_strength st = kawase_strength(strength);
			int iterations = st.iterations;
			double offset = st.offset;
			uint8_t *in = calloc((size_t)W * H * 4, 1);
			uint8_t *got = calloc((size_t)W * H * 4, 1);
			struct kawase_image cin[3], cpu[3];
			int x, y, i, k;
			id<MTLDevice> dev;
			id<MTLCommandQueue> q;
			NSError *err = nil;
			id<MTLLibrary> lib;
			id<MTLRenderPipelineState> downS, upS;
			id<MTLTexture> lv[8] = {nil};
			id<MTLTexture> out;
			id<MTLCommandBuffer> cb;
			static const int bgra[3] = {2, 1, 0};
			double worst[3] = {0}, sq[3] = {0};
			int n = W * H;

			for (k = 0; k < 3; k++)
				cin[k] = kawase_image_new(W, H);
			for (y = 0; y < H; y++)
				for (x = 0; x < W; x++) {
					uint8_t r = x < W / 2 ? 20 : 230;
					uint8_t g = (uint8_t)(x * 37 % 256);
					uint8_t b = (uint8_t)(255 -
					    x * 53 % 256);
					uint8_t *p = &in[(y * W + x) * 4];

					p[0] = b;
					p[1] = g;
					p[2] = r;
					p[3] = 255;
					cin[0].p[y * W + x] = r;
					cin[1].p[y * W + x] = g;
					cin[2].p[y * W + x] = b;
				}
			dev = MTLCreateSystemDefaultDevice();
			if (!dev) {
				fprintf(stderr, "no Metal device\n");
				free(in);
				free(got);
				for (k = 0; k < 3; k++)
					kawase_image_free(&cin[k]);
				return 1;
			}
			q = [dev newCommandQueue];
			lib = [dev newLibraryWithSource:@(shaders) options:nil
			    error:&err];
			if (!lib) {
				fprintf(stderr, "%s\n",
				    err.description.UTF8String);
				free(in);
				free(got);
				for (k = 0; k < 3; k++)
					kawase_image_free(&cin[k]);
				return 1;
			}
			downS = make_pipeline(dev, lib, @"down");
			upS = make_pipeline(dev, lib, @"up");
			for (i = 0; i <= iterations; i++)
				lv[i] = tex(dev, kawase_maxi(1, W >> i),
				    kawase_maxi(1, H >> i),
				    MTLTextureUsageShaderRead |
				    MTLTextureUsageRenderTarget);
			out = tex(dev, W, H, MTLTextureUsageShaderRead |
			    MTLTextureUsageRenderTarget);
			[lv[0] replaceRegion:MTLRegionMake2D(0, 0,
			    (NSUInteger)W, (NSUInteger)H) mipmapLevel:0
			    withBytes:in bytesPerRow:(NSUInteger)W * 4];
			cb = [q commandBuffer];
			for (i = 0; i < iterations; i++)
				encode_pass(cb, downS, lv[i], lv[i + 1],
				    (float)offset);
			for (i = iterations; i > 1; i--)
				encode_pass(cb, upS, lv[i], lv[i - 1],
				    (float)offset);
			encode_pass(cb, upS, lv[1], out, (float)offset);
			[cb commit];
			[cb waitUntilCompleted];
			[out getBytes:got bytesPerRow:(NSUInteger)W * 4
			    fromRegion:MTLRegionMake2D(0, 0, (NSUInteger)W,
			    (NSUInteger)H) mipmapLevel:0];
			for (k = 0; k < 3; k++)
				cpu[k] = kawase_blur(&cin[k], iterations,
				    offset);
			for (i = 0; i < n; i++)
				for (k = 0; k < 3; k++) {
					double d = fabs((double)got[i * 4 +
					    bgra[k]] - cpu[k].p[i]);

					if (d > worst[k])
						worst[k] = d;
					sq[k] += d * d;
				}
			printf("strength %2d (iter %d, offset %.2f): Metal vs "
			    "CPU model, levels of 255  R %.1f/%.1f  "
			    "G %.1f/%.1f  B %.1f/%.1f (max/rms)\n",
			    strength, iterations, offset, worst[0],
			    sqrt(sq[0] / n), worst[1], sqrt(sq[1] / n),
			    worst[2], sqrt(sq[2] / n));
			free(in);
			free(got);
			for (k = 0; k < 3; k++) {
				kawase_image_free(&cin[k]);
				kawase_image_free(&cpu[k]);
			}
		}
	}
	return 0;
}
