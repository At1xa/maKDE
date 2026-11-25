/*
 * GPU cost of the two blurs at equal width for the panel: each reads the
 * panel plus a 150 pt expansion (KWin reads only the panel) and writes only
 * the panel, at 2x. Core Animation's gaussianBlur is rendered by CARenderer.
 * Each frame waits for the GPU; no window is shown.
 */
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#import <simd/simd.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static const char *shaders =
"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct V { float4 position [[position]]; float2 uv; };\n"
"// A triangle covering the target; uv spans the given part of the source.\n"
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

struct Stats {
	double gpu, wall, spread;
};

static int
cmp_double(const void *a, const void *b)
{
	double da = *(const double *)a;
	double db = *(const double *)b;

	return da < db ? -1 : da > db ? 1 : 0;
}

static double
median(double *v, size_t n)
{
	qsort(v, n, sizeof(double), cmp_double);
	return v[n / 2];
}

static id<MTLTexture>
texture(id<MTLDevice> device, int w, int h, MTLTextureUsage usage)
{
	MTLTextureDescriptor *d = [MTLTextureDescriptor
	    texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
	    width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];

	d.usage = usage;
	d.storageMode = MTLStorageModePrivate;
	return [device newTextureWithDescriptor:d];
}

static double
spread(id<MTLDevice> device, id<MTLCommandQueue> queue, id<MTLTexture> t)
{
	size_t w = t.width, h = t.height, n = 0, x, y;
	id<MTLBuffer> buffer = [device newBufferWithLength:w * h * 4
	    options:MTLResourceStorageModeShared];
	id<MTLCommandBuffer> cb = [queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	const uint8_t *px;
	double sum = 0, squares = 0, mean;

	[blit copyFromTexture:t sourceSlice:0 sourceLevel:0
	    sourceOrigin:MTLOriginMake(0, 0, 0)
	    sourceSize:MTLSizeMake(w, h, 1) toBuffer:buffer destinationOffset:0
	    destinationBytesPerRow:w * 4 destinationBytesPerImage:w * h * 4];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	px = (const uint8_t *)buffer.contents;
	for (y = h / 4; y < h * 3 / 4; y++)
		for (x = w / 4; x < w * 3 / 4; x++) {
			double v = px[(y * w + x) * 4 + 1];

			sum += v;
			squares += v * v;
			n++;
		}
	mean = sum / n;
	return sqrt(squares / n - mean * mean);
}

static CGImageRef
noise(int w, int h, unsigned seed)
{
	size_t count = (size_t)w * (size_t)h, i;
	uint32_t *px = malloc(count * sizeof(uint32_t));
	CGColorSpaceRef cs;
	CGContextRef c;
	CGImageRef image;

	if (!px)
		abort();
	for (i = 0; i < count; i++) {
		seed = seed * 1664525 + 1013904223;
		px[i] = seed | 0xff000000;
	}
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	c = CGBitmapContextCreate(px, (size_t)w, (size_t)h, 8, (size_t)w * 4,
	    cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	image = CGBitmapContextCreateImage(c);
	CGContextRelease(c);
	CGColorSpaceRelease(cs);
	free(px);
	return image;
}

static id<MTLRenderPipelineState>
make_pipeline(id<MTLDevice> device, id<MTLLibrary> library, NSString *fragment)
{
	MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];

	d.vertexFunction = [library newFunctionWithName:@"fullscreen"];
	d.fragmentFunction = [library newFunctionWithName:fragment];
	d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
	return [device newRenderPipelineStateWithDescriptor:d error:nil];
}

static void
encode_pass(id<MTLCommandBuffer> cb, id<MTLRenderPipelineState> state,
    id<MTLTexture> from, id<MTLTexture> to, simd_float4 part, float offset)
{
	MTLRenderPassDescriptor *rp =
	    [MTLRenderPassDescriptor renderPassDescriptor];
	id<MTLRenderCommandEncoder> e;
	struct {
		float hx, hy, offset;
	} u = {0.5f / from.width, 0.5f / from.height, offset};

	rp.colorAttachments[0].texture = to;
	rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	rp.colorAttachments[0].storeAction = MTLStoreActionStore;
	e = [cb renderCommandEncoderWithDescriptor:rp];
	[e setRenderPipelineState:state];
	[e setFragmentBytes:&u length:sizeof(u) atIndex:0];
	[e setVertexBytes:&part length:sizeof(part) atIndex:1];
	[e setFragmentTexture:from atIndex:0];
	[e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0
	    vertexCount:3];
	[e endEncoding];
}

static struct Stats
kawaseCost(id<MTLDevice> device, id<MTLCommandQueue> queue, int w, int h,
    int mx, int my, int iterations, float offset, int frames)
{
	NSError *error = nil;
	id<MTLLibrary> library = [device newLibraryWithSource:@(shaders)
	    options:nil error:&error];
	id<MTLRenderPipelineState> downState, upState;
	id<MTLTexture> levels[8] = {nil};
	id<MTLTexture> background, output;
	int i, f;
	simd_float4 whole = {0, 0, 1, 1};
	simd_float4 panel = {
		(float)mx / w, (float)my / h,
		(float)(w - 2 * mx) / w, (float)(h - 2 * my) / h
	};
	double *gpu, *wall;
	struct Stats result;

	if (!library) {
		fprintf(stderr, "%s\n", error.description.UTF8String);
		exit(1);
	}
	downState = make_pipeline(device, library, @"down");
	upState = make_pipeline(device, library, @"up");
	for (i = 0; i <= iterations; i++) {
		int lw = w >> i > 1 ? w >> i : 1;
		int lh = h >> i > 1 ? h >> i : 1;

		levels[i] = texture(device, lw, lh,
		    MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
	}
	background = texture(device, w, h, MTLTextureUsageShaderRead);
	output = texture(device, w - 2 * mx, h - 2 * my,
	    MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
	@autoreleasepool {
		CGImageRef image = noise(w, h, 1);
		CFDataRef data = CGDataProviderCopyData(
		    CGImageGetDataProvider(image));
		id<MTLBuffer> staging = [device
		    newBufferWithBytes:CFDataGetBytePtr(data)
		    length:(NSUInteger)CFDataGetLength(data)
		    options:MTLResourceStorageModeShared];
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];

		[blit copyFromBuffer:staging sourceOffset:0
		    sourceBytesPerRow:CGImageGetBytesPerRow(image)
		    sourceBytesPerImage:(NSUInteger)CFDataGetLength(data)
		    sourceSize:MTLSizeMake((NSUInteger)w, (NSUInteger)h, 1)
		    toTexture:background destinationSlice:0 destinationLevel:0
		    destinationOrigin:MTLOriginMake(0, 0, 0)];
		[blit endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
		CFRelease(data);
		CGImageRelease(image);
	}
	gpu = malloc((size_t)frames * sizeof(double));
	wall = malloc((size_t)frames * sizeof(double));
	if (!gpu || !wall)
		abort();
	for (f = 0; f < frames; f++) {
		double start = CACurrentMediaTime();
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		id<MTLBlitCommandEncoder> copy = [cb blitCommandEncoder];

		[copy copyFromTexture:background toTexture:levels[0]];
		[copy endEncoding];
		for (i = 0; i < iterations; i++)
			encode_pass(cb, downState, levels[i], levels[i + 1],
			    whole, offset);
		for (i = iterations; i > 1; i--)
			encode_pass(cb, upState, levels[i], levels[i - 1],
			    whole, offset);
		encode_pass(cb, upState, levels[1], output, panel, offset);
		[cb commit];
		[cb waitUntilCompleted];
		wall[f] = CACurrentMediaTime() - start;
		gpu[f] = cb.GPUEndTime - cb.GPUStartTime;
	}
	result.gpu = median(gpu, (size_t)frames) * 1000;
	result.wall = median(wall, (size_t)frames) * 1000;
	result.spread = spread(device, queue, output);
	free(gpu);
	free(wall);
	return result;
}

static struct Stats
coreAnimationCost(id<MTLDevice> device, id<MTLCommandQueue> queue, int w,
    int h, int mx, int my, double radius, int frames)
{
	id<MTLTexture> target = texture(device, w - 2 * mx, h - 2 * my,
	    MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
	CARenderer *renderer = [CARenderer rendererWithMTLTexture:target
	    options:@{kCARendererMetalCommandQueue: queue}];
	CALayer *root = [CALayer layer], *content = [CALayer layer];
	CGImageRef images[2] = {noise(w, h, 1), noise(w, h, 2)};
	Class filterClass = NSClassFromString(@"CAFilter");
	id blur = ((id (*)(Class, SEL, NSString *))objc_msgSend)(filterClass,
	    sel_registerName("filterWithType:"), @"gaussianBlur");
	double *wall = malloc((size_t)frames * sizeof(double));
	int f;
	struct Stats result;

	if (!wall)
		abort();
	root.frame = CGRectMake(0, 0, w - 2 * mx, h - 2 * my);
	content.frame = CGRectMake(-mx, -my, w, h);
	content.contents = (__bridge id)images[0];
	[blur setValue:@(radius) forKey:@"inputRadius"];
	content.filters = @[blur];
	[root addSublayer:content];
	renderer.layer = root;
	renderer.bounds = root.frame;
	for (f = 0; f < frames + 2; f++) {
		double start;
		id<MTLCommandBuffer> marker;

		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		content.contents = (__bridge id)images[f & 1];
		[CATransaction commit];
		[CATransaction flush];
		start = CACurrentMediaTime();
		[renderer beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL];
		[renderer addUpdateRect:renderer.bounds];
		[renderer render];
		[renderer endFrame];
		marker = [queue commandBuffer];
		[marker commit];
		[marker waitUntilCompleted];
		if (f >= 2)
			wall[f - 2] = CACurrentMediaTime() - start;
	}
	CGImageRelease(images[0]);
	CGImageRelease(images[1]);
	result.gpu = NAN;
	result.wall = median(wall, (size_t)frames) * 1000;
	result.spread = spread(device, queue, target);
	free(wall);
	return result;
}

int
main(void)
{
	@autoreleasepool {
		static const struct {
			int strength, iterations;
			float offset;
			double sigma;
		} cases[] = {
			{5, 3, 2.6f, 14.79},
			{10, 4, 3.833f, 43.65},
			{15, 4, 8.0f, 89.54}
		};
		id<MTLDevice> device = MTLCreateSystemDefaultDevice();
		id<MTLCommandQueue> queue = [device newCommandQueue];
		const int mx = 300, my = 300;
		const int w = 1424 * 2 + 2 * mx, h = 48 * 2 + 2 * my;
		const int frames = 200;
		size_t i;

		printf("%s, reads %d x %d px, writes %d x %d px, median of "
		    "%d frames\n", device.name.UTF8String, w, h, w - 2 * mx,
		    h - 2 * my, frames);
		for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
			struct Stats k = kawaseCost(device, queue, w, h, mx, my,
			    cases[i].iterations, cases[i].offset, frames);
			struct Stats a = coreAnimationCost(device, queue, w, h,
			    mx, my, cases[i].sigma, frames);

			printf("strength %2d sigma %5.2f px: Kawase gpu %6.3f "
			    "wall %6.3f ms spread %5.2f | Core Animation wall "
			    "%6.3f ms spread %5.2f\n", cases[i].strength,
			    cases[i].sigma, k.gpu, k.wall, k.spread, a.wall,
			    a.spread);
		}
	}
	return 0;
}
