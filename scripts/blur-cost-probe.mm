// GPU cost of the two blurs at equal width for the panel: each reads the panel plus
// a 150 pt expansion (KWin reads only the panel) and writes only the panel, at 2x. Core Animation's
// gaussianBlur is rendered by CARenderer (the QuartzCore Metal code WindowServer
// composites with). KWin's dual Kawase follows plugins/blur/blur.cpp (6.4.6 and 6.8.2
// alike): copy the background into the first texture, downsample, upsample into the
// textures, and draw the last upsample only over the panel; halfpixel comes from the
// texture read. Each frame waits for the GPU; no window is shown.
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <simd/simd.h>
#include <algorithm>
#include <cstdio>
#include <vector>

static const char *shaders = R"(
#include <metal_stdlib>
using namespace metal;
struct V { float4 position [[position]]; float2 uv; };
// A triangle covering the target; uv spans the given part of the source.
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

struct Stats {
	double gpu = 0, wall = 0, spread = 0;
};

static double median(std::vector<double> v)
{
	std::sort(v.begin(), v.end());
	return v[v.size() / 2];
}

static id<MTLTexture> texture(id<MTLDevice> device, int w, int h, MTLTextureUsage usage)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
	d.usage = usage;
	d.storageMode = MTLStorageModePrivate;
	return [device newTextureWithDescriptor:d];
}

// Standard deviation of the green channel over the central half of a texture, in
// levels: about 74 for the noise input, near 0 once it is blurred.
static double spread(id<MTLDevice> device, id<MTLCommandQueue> queue, id<MTLTexture> t)
{
	size_t w = t.width, h = t.height;
	id<MTLBuffer> buffer = [device newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
	id<MTLCommandBuffer> cb = [queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
	    toBuffer:buffer destinationOffset:0 destinationBytesPerRow:w * 4 destinationBytesPerImage:w * h * 4];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	const uint8_t *px = (const uint8_t *)buffer.contents;
	double sum = 0, squares = 0;
	size_t n = 0;
	for (size_t y = h / 4; y < h * 3 / 4; y++)
		for (size_t x = w / 4; x < w * 3 / 4; x++) {
			double v = px[(y * w + x) * 4 + 1];
			sum += v;
			squares += v * v;
			n++;
		}
	double mean = sum / n;
	return std::sqrt(squares / n - mean * mean);
}

static CGImageRef noise(int w, int h, unsigned seed)
{
	std::vector<uint32_t> px((size_t)w * h);
	for (auto &p : px) {
		seed = seed * 1664525 + 1013904223;
		p = seed | 0xff000000;
	}
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef c = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedLast);
	CGImageRef image = CGBitmapContextCreateImage(c);
	CGContextRelease(c);
	CGColorSpaceRelease(cs);
	return image;
}

// w x h is read; the central (w - 2mx) x (h - 2my) is written.
static Stats kawaseCost(id<MTLDevice> device, id<MTLCommandQueue> queue, int w, int h, int mx, int my, int iterations, float offset, int frames)
{
	NSError *error = nil;
	id<MTLLibrary> library = [device newLibraryWithSource:@(shaders) options:nil error:&error];
	if (!library) {
		fprintf(stderr, "%s\n", error.description.UTF8String);
		exit(1);
	}
	auto pipeline = [&](NSString *fragment) {
		MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
		d.vertexFunction = [library newFunctionWithName:@"fullscreen"];
		d.fragmentFunction = [library newFunctionWithName:fragment];
		d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
		return [device newRenderPipelineStateWithDescriptor:d error:nil];
	};
	id<MTLRenderPipelineState> downState = pipeline(@"down"), upState = pipeline(@"up");
	std::vector<id<MTLTexture>> levels;
	for (int i = 0; i <= iterations; i++)
		levels.push_back(texture(device, std::max(1, w >> i), std::max(1, h >> i), MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget));
	id<MTLTexture> background = texture(device, w, h, MTLTextureUsageShaderRead);
	id<MTLTexture> output = texture(device, w - 2 * mx, h - 2 * my, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
	// The noise Core Animation blurs stands in for the screen behind the panel.
	{
		CGImageRef image = noise(w, h, 1);
		CFDataRef data = CGDataProviderCopyData(CGImageGetDataProvider(image));
		id<MTLBuffer> staging = [device newBufferWithBytes:CFDataGetBytePtr(data) length:CFDataGetLength(data) options:MTLResourceStorageModeShared];
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
		[blit copyFromBuffer:staging sourceOffset:0 sourceBytesPerRow:CGImageGetBytesPerRow(image) sourceBytesPerImage:CFDataGetLength(data)
		    sourceSize:MTLSizeMake(w, h, 1) toTexture:background destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
		[blit endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
		CFRelease(data);
		CGImageRelease(image);
	}
	auto pass = [&](id<MTLCommandBuffer> cb, id<MTLRenderPipelineState> state, id<MTLTexture> from, id<MTLTexture> to, simd_float4 part) {
		MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
		rp.colorAttachments[0].texture = to;
		rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		rp.colorAttachments[0].storeAction = MTLStoreActionStore;
		id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
		[e setRenderPipelineState:state];
		struct { float hx, hy, offset; } u = {0.5f / from.width, 0.5f / from.height, offset};
		[e setFragmentBytes:&u length:sizeof u atIndex:0];
		[e setVertexBytes:&part length:sizeof part atIndex:1];
		[e setFragmentTexture:from atIndex:0];
		[e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[e endEncoding];
	};
	const simd_float4 whole = {0, 0, 1, 1};
	const simd_float4 panel = {(float)mx / w, (float)my / h, (float)(w - 2 * mx) / w, (float)(h - 2 * my) / h};
	std::vector<double> gpu, wall;
	for (int f = 0; f < frames; f++) {
		double start = CACurrentMediaTime();
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		id<MTLBlitCommandEncoder> copy = [cb blitCommandEncoder];
		[copy copyFromTexture:background toTexture:levels[0]];
		[copy endEncoding];
		for (int i = 0; i < iterations; i++)
			pass(cb, downState, levels[i], levels[i + 1], whole);
		for (int i = iterations; i > 1; i--)
			pass(cb, upState, levels[i], levels[i - 1], whole);
		pass(cb, upState, levels[1], output, panel);
		[cb commit];
		[cb waitUntilCompleted];
		wall.push_back(CACurrentMediaTime() - start);
		gpu.push_back(cb.GPUEndTime - cb.GPUStartTime);
	}
	return {median(gpu) * 1000, median(wall) * 1000, spread(device, queue, output)};
}

// Core Animation's blur of a w x h layer, rendered only over the central panel.
static Stats coreAnimationCost(id<MTLDevice> device, id<MTLCommandQueue> queue, int w, int h, int mx, int my, double radius, int frames)
{
	id<MTLTexture> target = texture(device, w - 2 * mx, h - 2 * my, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
	CARenderer *renderer = [CARenderer rendererWithMTLTexture:target options:@{kCARendererMetalCommandQueue: queue}];
	CALayer *root = [CALayer layer], *content = [CALayer layer];
	root.frame = CGRectMake(0, 0, w - 2 * mx, h - 2 * my);
	content.frame = CGRectMake(-mx, -my, w, h);
	CGImageRef images[2] = {noise(w, h, 1), noise(w, h, 2)};
	content.contents = (__bridge id)images[0];
	Class filterClass = NSClassFromString(@"CAFilter");
	id blur = ((id(*)(Class, SEL, NSString *))objc_msgSend)(filterClass, sel_registerName("filterWithType:"), @"gaussianBlur");
	[blur setValue:@(radius) forKey:@"inputRadius"];
	content.filters = @[blur];
	[root addSublayer:content];
	renderer.layer = root;
	renderer.bounds = root.frame;
	std::vector<double> wall;
	for (int f = 0; f < frames + 2; f++) {
		// New contents each frame, so nothing is reused from the previous blur.
		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		content.contents = (__bridge id)images[f & 1];
		[CATransaction commit];
		[CATransaction flush];
		double start = CACurrentMediaTime();
		[renderer beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL];
		[renderer addUpdateRect:renderer.bounds];
		[renderer render];
		[renderer endFrame];
		id<MTLCommandBuffer> marker = [queue commandBuffer];
		[marker commit];
		[marker waitUntilCompleted];
		if (f >= 2)  // the first frames upload both images
			wall.push_back(CACurrentMediaTime() - start);
	}
	CGImageRelease(images[0]);
	CGImageRelease(images[1]);
	return {NAN, median(wall) * 1000, spread(device, queue, target)};
}

int main()
{
	@autoreleasepool {
		id<MTLDevice> device = MTLCreateSystemDefaultDevice();
		id<MTLCommandQueue> queue = [device newCommandQueue];
		// The 1424 x 48 pt panel with a 150 pt expansion on each side, at 2x.
		const int mx = 300, my = 300, w = 1424 * 2 + 2 * mx, h = 48 * 2 + 2 * my, frames = 200;
		printf("%s, reads %d x %d px, writes %d x %d px, median of %d frames\n", device.name.UTF8String, w, h, w - 2 * mx, h - 2 * my, frames);
		struct { int strength, iterations; float offset; double sigma; } cases[] = {{5, 3, 2.6f, 14.79}, {10, 4, 3.833f, 43.65}, {15, 4, 8.0f, 89.54}};
		for (auto c : cases) {
			Stats k = kawaseCost(device, queue, w, h, mx, my, c.iterations, c.offset, frames);
			Stats a = coreAnimationCost(device, queue, w, h, mx, my, c.sigma, frames);
			printf("strength %2d sigma %5.2f px: Kawase gpu %6.3f wall %6.3f ms spread %5.2f | Core Animation wall %6.3f ms spread %5.2f\n",
			    c.strength, c.sigma, k.gpu, k.wall, k.spread, a.wall, a.spread);
		}
	}
	return 0;
}
