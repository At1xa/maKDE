#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../lru.h"
#include "../objc.h"
#include "dock-items.h"
#include "dock-menu-icons.h"

extern id NSFileTypeForHFSTypeCode(uint32_t);
extern const double NSFontWeightBold;

#define MENU_ICON_PT 16
#define ICON_CACHE_CAP 64

struct icon_entry {
	int kind;
	uint32_t hfs;
	uint64_t hash;
	size_t len;
	id path, img;
};

static struct icon_entry menu_icon_lru[ICON_CACHE_CAP];
static size_t menu_icon_lru_count;

static size_t
menu_source_best_index(CGImageSourceRef src, size_t want)
{
	size_t n = CGImageSourceGetCount(src), i, best = 0;
	size_t best_ge = SIZE_MAX, best_lt = 0, best_ge_i = 0, best_lt_i = 0;

	if (n <= 1)
		return 0;
	for (i = 0; i < n; i++) {
		CFDictionaryRef p =
			CGImageSourceCopyPropertiesAtIndex(src, i, 0);
		CFNumberRef nw, nh;
		int iw = 0, ih = 0;
		size_t side;

		if (!p)
			continue;
		nw = CFDictionaryGetValue(p, kCGImagePropertyPixelWidth);
		nh = CFDictionaryGetValue(p, kCGImagePropertyPixelHeight);
		if (nw)
			CFNumberGetValue(nw, kCFNumberIntType, &iw);
		if (nh)
			CFNumberGetValue(nh, kCFNumberIntType, &ih);
		CFRelease(p);
		if (iw <= 0 || ih <= 0)
			continue;
		side = (size_t)(iw > ih ? iw : ih);
		if (side >= want && side < best_ge) {
			best_ge = side;
			best_ge_i = i;
		} else if (side < want && side > best_lt) {
			best_lt = side;
			best_lt_i = i;
		}
	}
	if (best_ge != SIZE_MAX)
		best = best_ge_i;
	else if (best_lt > 0)
		best = best_lt_i;
	return best;
}

/* The smallest representation covering a 16 pt icon at 2x, decoded whole
 * rather than through ImageIO's subsampling thumbnail path. */
static CGImageRef
menu_source_image(CGImageSourceRef src)
{
	CGImageRef cg;

	if (!src)
		return 0;
	cg = CGImageSourceCreateImageAtIndex(
		src, menu_source_best_index(src, MENU_ICON_PT * 2), 0);
	CFRelease(src);
	return cg;
}

static CGContextRef
menu_bitmap_context(size_t w, size_t h)
{
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx;

	if (!cs)
		return 0;
	ctx = CGBitmapContextCreate(
		0, w, h, 8, w * 4, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	return ctx;
}

static Class
is_desc_class(void)
{
	static Class cls;
	static int loaded;

	if (!loaded) {
		cls = objc_getClass("ISImageDescriptor");
		loaded = 1;
	}
	return cls;
}

static Class
is_icon_class(void)
{
	static Class cls;
	static int loaded;

	if (!loaded) {
		cls = objc_getClass("ISIcon");
		loaded = 1;
	}
	return cls;
}

/* Dock sub_10003dfc8: set size and scale on a descriptor, prepare it,
 * take imageForImageDescriptor:'s CGImage, and skip placeholders. */
CGImageRef
mkd_isicon_image(id icon, double pt, double sc)
{
	Class dc = is_desc_class();
	id desc, img;
	CGImageRef raw, cg = 0;

	if (!icon || !dc || !(desc = MID(MID((id)dc, "alloc"), "init")))
		return 0;
	MV1(desc, "setSize:", CGSize, CGSizeMake(pt, pt));
	MV1(desc, "setScale:", CGFloat, sc);
	MV1(icon, "prepareImagesForImageDescriptors:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, desc));
	img = MSG1(id, icon, "imageForImageDescriptor:", id, desc);
	if (img && !MB(img, "placeholder") &&
	    (raw = MSG(CGImageRef, img, "CGImage")))
		cg = CGImageRetain(raw);
	CFRelease(desc);
	return cg;
}

/* Dock block 0x10000da48 on a (pt * sc)-pixel square bitmap: copy
 * compositing, CTM scaled by sc, the image drawn into {0, 0, pt, pt}.
 * Images that are not square keep their aspect centred in that square. */
static CGImageRef
menu_render(CGImageRef cg, id ns, double pt, double sc)
{
	size_t px = (size_t)(pt * sc);
	CGRect r = CGRectMake(0, 0, pt, pt);
	CGContextRef ctx;
	CGImageRef out;
	CGSize sz;
	double f;
	id gc;

	if ((!cg && !ns) || !px || !(ctx = menu_bitmap_context(px, px)))
		return 0;
	sz = cg ? CGSizeMake(CGImageGetWidth(cg), CGImageGetHeight(cg)) :
	          MSG(CGSize, ns, "size");
	if (sz.width > 0 && sz.height > 0 && sz.width != sz.height) {
		f = pt / fmax(sz.width, sz.height);
		r = CGRectMake((pt - sz.width * f) / 2,
		               (pt - sz.height * f) / 2, sz.width * f,
		               sz.height * f);
	}
	CGContextSetBlendMode(ctx, kCGBlendModeCopy);
	CGContextScaleCTM(ctx, sc, sc);
	if (cg) {
		CGContextDrawImage(ctx, r, cg);
	} else {
		gc = CLS("NSGraphicsContext");
		MV(gc, "saveGraphicsState");
		MV1(gc, "setCurrentContext:", id,
		    MSG2(id, gc, "graphicsContextWithCGContext:flipped:",
		         CGContextRef, ctx, BOOL, NO));
		MSG4(void, ns,
		     "drawInRect:fromRect:operation:fraction:", CGRect, r,
		     CGRect, CGRectZero, size_t, 1, CGFloat, 1.0);
		MV(gc, "restoreGraphicsState");
	}
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return out;
}

/* A 16 pt NSImage holding one exact bitmap per scale, 1x and 2x, the way
 * ECSizedIconImageCache keeps one render per size and scale factor. */
static id
menu_image(id icon, CGImageRef cg, id ns)
{
	static const double scs[2] = { 1, 2 };
	CGSize sz = CGSizeMake(MENU_ICON_PT, MENU_ICON_PT);
	CGImageRef src, out;
	id img = 0, rep;
	size_t i;

	for (i = 0; i < 2; i++) {
		if (icon)
			src = mkd_isicon_image(icon, MENU_ICON_PT, scs[i]);
		else if (cg)
			src = CGImageRetain(cg);
		else
			src = 0;
		out = menu_render(src, src ? 0 : ns, MENU_ICON_PT, scs[i]);
		if (src)
			CGImageRelease(src);
		if (!out)
			continue;
		if (!img)
			img = MSG1(id, MID(CLS("NSImage"), "alloc"),
			           "initWithSize:", CGSize, sz);
		rep = MSG1(id, MID(CLS("NSBitmapImageRep"), "alloc"),
		           "initWithCGImage:", CGImageRef, out);
		CGImageRelease(out);
		MV1(rep, "setSize:", CGSize, sz);
		MV1(img, "addRepresentation:", id, rep);
		CFRelease(rep);
	}
	return img;
}

static id
menu_file_image(id path)
{
	Class ic = is_icon_class();
	id u = path ? MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, path) : 0;
	id icon = ic && u ? MSG1(id, MID((id)ic, "alloc"), "initWithURL:", id,
	                         u) :
	                    0;
	id img = menu_image(
		icon, 0,
		icon || !path ? 0 :
				MSG1(id, mkd_ws(), "iconForFile:", id, path));

	if (icon)
		CFRelease(icon);
	return img;
}

static id
menu_hfs_image(uint32_t hfs)
{
	Class ic = is_icon_class();
	char tag[5];
	id ut, tid, icon = 0, type, fallback, img;
	int k;

	for (k = 0; k < 4; k++)
		tag[k] = (char)((hfs >> (24 - 8 * k)) & 0xff);
	tag[4] = 0;
	for (k = 0; k < 4; k++) {
		if ((unsigned char)tag[k] < 0x20 ||
		    (unsigned char)tag[k] >= 0x7f)
			break;
	}
	if (ic && k == 4 && CLS("UTType")) {
		ut = MSG3(id, CLS("UTType"),
		          "typeWithTag:tagClass:conformingToType:", id,
		          STR(tag), id, STR("com.apple.ostype"), id, 0);
		if (ut && !MB(ut, "isDynamic") &&
		    (tid = MID(ut, "identifier")))
			icon = MSG1(id, MID((id)ic, "alloc"),
			            "initWithType:", id, tid);
	}
	fallback = 0;
	if (!icon && (type = NSFileTypeForHFSTypeCode(hfs)))
		fallback = MSG1(id, mkd_ws(), "iconForFileType:", id, type);
	img = menu_image(icon, 0, fallback);
	if (icon)
		CFRelease(icon);
	return img;
}

static id
menu_data_image(id data)
{
	CGImageSourceRef src = CGImageSourceCreateWithData((CFDataRef)data, 0);
	CGImageRef cg = menu_source_image(src);
	id img, ns;

	if (cg) {
		img = menu_image(0, cg, 0);
		CGImageRelease(cg);
		return img;
	}
	ns = MSG1(id, MID(CLS("NSImage"), "alloc"), "initWithData:", id, data);
	if (!ns)
		return 0;
	img = menu_image(0, 0, ns);
	CFRelease(ns);
	return img;
}

static id
menu_path_image(id path)
{
	const char *p = mkd_fsrep(path);
	CFURLRef url =
		p && *p ? CFURLCreateFromFileSystemRepresentation(
				  0, (const UInt8 *)p, (CFIndex)strlen(p), 0) :
			  0;
	CGImageSourceRef src = url ? CGImageSourceCreateWithURL(url, 0) : 0;
	CGImageRef cg = menu_source_image(src);
	id img, ns;

	if (url)
		CFRelease(url);
	if (cg) {
		img = menu_image(0, cg, 0);
		CGImageRelease(cg);
		return img;
	}
	ns = MSG1(id, MID(CLS("NSImage"), "alloc"),
	          "initWithContentsOfFile:", id, path);
	if (ns) {
		img = menu_image(0, 0, ns);
		CFRelease(ns);
		if (img)
			return img;
	}
	return MSG1(BOOL, MC("NSFileManager", "defaultManager"),
	            "fileExistsAtPath:", id, path) ?
	               menu_file_image(path) :
	               0;
}

static int
icon_entry_matches(const struct icon_entry *e, int kind, uint32_t hfs,
                   uint64_t hash, size_t len, id obj)
{
	if (e->kind != kind)
		return 0;
	if (kind == MKD_DOCK_ICON_HFS_TYPE)
		return e->hfs == hfs;
	if (kind == MKD_DOCK_ICON_DATA)
		return e->hash == hash && e->len == len;
	return mkd_eq(e->path, obj);
}

static id
render_icon(int kind, uint32_t hfs, id obj)
{
	if (kind == MKD_DOCK_ICON_HFS_TYPE)
		return menu_hfs_image(hfs);
	if (kind == MKD_DOCK_ICON_DATA)
		return menu_data_image(obj);
	if (kind == MKD_DOCK_ICON_PATH)
		return menu_path_image(obj);
	return menu_file_image(obj);
}

/* A menu image for a path, a file's icon, an HFS type or image data, kept
 * in a small LRU keyed by path, type code or an FNV-1a hash of the data. */
id
mkd_dock_menu_icon(int kind, uint32_t hfs, id obj)
{
	struct icon_entry tmp;
	uint64_t hash = 14695981039346656037ULL;
	size_t len = 0, i;
	const unsigned char *bytes;
	id img = 0, path;
	void *pool;

	if (kind == MKD_DOCK_ICON_DATA) {
		bytes = MSG(const unsigned char *, obj, "bytes");
		if (!bytes || !(len = mkd_length(obj)))
			return 0;
		for (i = 0; i < len; i++)
			hash = (hash ^ bytes[i]) * 1099511628211ULL;
	} else if (kind < MKD_DOCK_ICON_HFS_TYPE && !obj) {
		return 0;
	}
	for (i = menu_icon_lru_count; i-- > 0;) {
		if (!icon_entry_matches(&menu_icon_lru[i], kind, hfs, hash,
		                        len, obj))
			continue;
		img = menu_icon_lru[i].img;
		mkd_lru_promote(menu_icon_lru, sizeof(tmp),
		                menu_icon_lru_count, i, &tmp);
		return img;
	}
	pool = objc_autoreleasePoolPush();
	img = render_icon(kind, hfs, obj);
	objc_autoreleasePoolPop(pool);
	if (!img)
		return 0;
	if (menu_icon_lru_count == ICON_CACHE_CAP) {
		mkd_rel(menu_icon_lru[0].path);
		mkd_rel(menu_icon_lru[0].img);
		mkd_lru_shift(menu_icon_lru, sizeof(*menu_icon_lru),
		              ICON_CACHE_CAP);
		menu_icon_lru_count--;
	}
	path = 0;
	if (kind < MKD_DOCK_ICON_HFS_TYPE)
		path = mkd_copy(obj);
	tmp = (struct icon_entry){ kind, hfs, hash, len, path, img };
	menu_icon_lru[menu_icon_lru_count++] = tmp;
	return img;
}

void
mkd_dock_set_item_image(id item, id img)
{
	static int checked, has_visibility;

	if (!img)
		return;
	MV1(item, "setImage:", id, img);
	if (!checked) {
		checked = 1;
		has_visibility =
			mkd_responds(item, "setPreferredImageVisibility:");
	}
	if (has_visibility)
		MV1(item, "setPreferredImageVisibility:", long, 1);
}

/* The mixed-state mark of a window item: a diamond for minimized, a small
 * bold dot for edited. */
id
mkd_dock_mark_image(int edited)
{
	static id cache[2];
	id img, cfg, sized;

	if (cache[edited])
		return cache[edited];
	img = MSG2(id, CLS("NSImage"),
	           "imageWithSystemSymbolName:accessibilityDescription:", id,
	           STR(edited ? "circle.fill" : "diamond.fill"), id,
	           STR(edited ? "Edited" : "Minimized"));
	if (img && edited && CLS("NSImageSymbolConfiguration") &&
	    (cfg = MSG2(id, CLS("NSImageSymbolConfiguration"),
	                "configurationWithPointSize:weight:", double, 6.0,
	                double, NSFontWeightBold)) &&
	    (sized = MSG1(id, img, "imageWithSymbolConfiguration:", id, cfg)))
		img = sized;
	if (!img)
		return 0;
	mkd_assign(&cache[edited], img);
	return cache[edited];
}

void
mkd_dock_menu_icons_trim(void)
{
	size_t i;

	for (i = 0; i < menu_icon_lru_count; i++) {
		mkd_rel(menu_icon_lru[i].path);
		mkd_rel(menu_icon_lru[i].img);
	}
	menu_icon_lru_count = 0;
}
