/* Shared C image decoding, RGBA measurement, PNG writing and icon fitting.
 * Requires CoreFoundation/CoreFoundation.h, CoreGraphics/CoreGraphics.h,
 * ImageIO/ImageIO.h, math.h, stdlib.h and string.h. */

static inline CGContextRef
mkd_bitmap_ctx(size_t w, size_t h, int gray, unsigned char *buf)
{
	CGColorSpaceRef cs =
		gray ? CGColorSpaceCreateDeviceGray() :
		       CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx = CGBitmapContextCreate(
		buf, w, h, 8, gray ? w : w * 4, cs,
		(CGBitmapInfo)(gray ? kCGImageAlphaNone :
		                      kCGImageAlphaPremultipliedLast));

	CGColorSpaceRelease(cs);
	return ctx;
}

static inline CGContextRef
mkd_image_rgba_ctx(void *pixels, size_t w, size_t h)
{
	return mkd_bitmap_ctx(w, h, 0, (unsigned char *)pixels);
}

static inline unsigned char *
mkd_image_pixels_limit(CGImageRef image, size_t *out_w, size_t *out_h,
                        size_t maximum)
{
	size_t w, h;
	unsigned char *buf;
	CGContextRef ctx;

	if (!image)
		return NULL;
	w = CGImageGetWidth(image);
	h = CGImageGetHeight(image);
	if (!w || !h || w > maximum || h > maximum ||
	    !(buf = calloc(w * h, 4)))
		return NULL;
	if (!(ctx = mkd_image_rgba_ctx(buf, w, h))) {
		free(buf);
		return NULL;
	}
	CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h),
	                   image);
	CGContextRelease(ctx);
	if (out_w)
		*out_w = w;
	if (out_h)
		*out_h = h;
	return buf;
}

static inline unsigned char *
mkd_image_pixels(CGImageRef image, size_t *out_w, size_t *out_h)
{
	return mkd_image_pixels_limit(image, out_w, out_h, 4096);
}

static inline CGRect
mkd_image_alpha_bounds(const unsigned char *rgba, int w, int h, int threshold)
{
	int minx = w, miny = h, maxx = -1, maxy = -1, x, y;

	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			if (rgba[((size_t)y * (size_t)w + (size_t)x) * 4 + 3] <
			    threshold)
				continue;
			if (x < minx)
				minx = x;
			if (y < miny)
				miny = y;
			if (x > maxx)
				maxx = x;
			if (y > maxy)
				maxy = y;
		}
	}
	return maxx < minx ? CGRectNull :
	                     CGRectMake(minx, miny, maxx - minx + 1,
	                                maxy - miny + 1);
}

static inline int
mkd_image_equal(CGImageRef a, CGImageRef b)
{
	size_t wa, ha, wb, hb;
	unsigned char *pa, *pb;
	int same;

	if (!a || !b)
		return 0;
	if (a == b)
		return 1;
	if (CGImageGetWidth(a) != CGImageGetWidth(b) ||
	    CGImageGetHeight(a) != CGImageGetHeight(b))
		return 0;
	pa = mkd_image_pixels(a, &wa, &ha);
	pb = mkd_image_pixels(b, &wb, &hb);
	same = pa && pb && wa == wb && ha == hb &&
	       !memcmp(pa, pb, wa * ha * 4);
	free(pa);
	free(pb);
	return same;
}

static inline CGImageRef
mkd_image_load(const char *path)
{
	const void *k = kCGImageSourceShouldCache;
	const void *v = kCFBooleanFalse;
	CFURLRef url;
	CGImageSourceRef src;
	CFDictionaryRef opts;
	CGImageRef img;

	if (!path || !*path ||
	    !(url = CFURLCreateFromFileSystemRepresentation(
		      NULL, (const UInt8 *)path, (CFIndex)strlen(path), 0)))
		return NULL;
	src = CGImageSourceCreateWithURL(url, NULL);
	CFRelease(url);
	if (!src)
		return NULL;
	opts = CFDictionaryCreate(NULL, &k, &v, 1,
	                          &kCFTypeDictionaryKeyCallBacks,
	                          &kCFTypeDictionaryValueCallBacks);
	img = CGImageSourceCreateImageAtIndex(src, 0, opts);
	if (opts)
		CFRelease(opts);
	CFRelease(src);
	return img;
}

static inline int
mkd_image_write_png(CGImageRef image, const char *path)
{
	CFURLRef url;
	CGImageDestinationRef dst;
	int rc;

	if (!image || !path || !*path ||
	    !(url = CFURLCreateFromFileSystemRepresentation(
		      NULL, (const UInt8 *)path, (CFIndex)strlen(path), 0)))
		return -1;
	dst = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1,
	                                      NULL);
	CFRelease(url);
	if (!dst)
		return -1;
	CGImageDestinationAddImage(dst, image, NULL);
	rc = CGImageDestinationFinalize(dst) ? 0 : -1;
	CFRelease(dst);
	return rc;
}

static inline CGImageRef
mkd_image_fitted(CGImageRef input, CGImageRef original, const char **err)
{
	size_t sw, sh, w, h;
	unsigned char *src = mkd_image_pixels(input, &sw, &sh);
	unsigned char *ref = mkd_image_pixels(original, &w, &h);
	CGRect sb, rb;
	double sx, sy, scale, x, top;
	CGContextRef ctx;
	CGImageRef out;

	if (!src || !ref) {
		free(src);
		free(ref);
		if (err)
			*err = "Unsupported image dimensions";
		return NULL;
	}
	sb = mkd_image_alpha_bounds(src, (int)sw, (int)sh, 128);
	rb = mkd_image_alpha_bounds(ref, (int)w, (int)h, 128);
	free(src);
	free(ref);
	if (CGRectIsNull(sb) || CGRectIsNull(rb)) {
		if (err)
			*err = "Image must have a visible body (alpha >= 128)";
		return NULL;
	}
	sx = rb.size.width / sb.size.width;
	sy = rb.size.height / sb.size.height;
	scale = sx < sy ? sx : sy;
	x = round(rb.origin.x +
	          (rb.size.width - sb.size.width * scale) / 2.0) -
	    sb.origin.x * scale;
	top = round(rb.origin.y +
	            (rb.size.height - sb.size.height * scale) / 2.0) -
	      sb.origin.y * scale;
	if (!(ctx = mkd_image_rgba_ctx(NULL, w, h))) {
		if (err)
			*err = "Cannot fit image";
		return NULL;
	}
	CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
	CGContextDrawImage(ctx,
	                   CGRectMake(x, (double)h - top - (double)sh * scale,
	                              (double)sw * scale, (double)sh * scale),
	                   input);
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (!out && err)
		*err = "Cannot fit image";
	return out;
}
