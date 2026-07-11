// buttons-catalog patch IN.car OUT.car ASSETDIR FOCUSED UNFOCUSED
// Writes OUT.car: IN.car with every window control button rendition (titled and HUD
// windows, each size and scale) replaced by the Oxygen image for its button and state
// from ASSETDIR, in the light or dark colour set given for focused and unfocused windows (export.cpp names). CoreUI's own writer stores the image as a
// standalone fixed-size rendition under the original key; nothing else changes.
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <objc/message.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

struct Token { uint16_t identifier, value; };
struct KeyFormat { uint32_t tag, version, count, tokens[]; };
@interface CUICommonAssetStorage : NSObject
- (id)initWithPath:(NSString *)path;
- (id)initWithPath:(NSString *)path forWriting:(BOOL)writing;
- (const KeyFormat *)keyFormat;
- (void)enumerateKeysAndObjectsUsingBlock:(void (^)(const Token *, NSData *))block;
- (BOOL)assetExistsForKeyData:(const void *)data length:(unsigned long)length;
- (void)setAsset:(NSData *)asset forKey:(NSData *)key;
- (BOOL)writeToDiskAndCompact:(BOOL)compact;
@end
@interface CSIBitmapWrapper : NSObject
- (id)initWithPixelWidth:(unsigned)width pixelHeight:(unsigned)height;
- (CGContextRef)bitmapContext;
@end
struct Metrics { CGSize edge1, edge2, image; }; // CSIGenerator addMetrics: (edge margins, image size)
@interface CSIGenerator : NSObject
- (id)initWithCanvasSize:(CGSize)size sliceCount:(unsigned)slices layout:(short)layout;
- (void)addBitmap:(CSIBitmapWrapper *)bitmap;
- (void)addSliceRect:(CGRect)rect;
- (void)addMetrics:(struct Metrics)metrics;
- (void)setName:(NSString *)name;
- (void)setScaleFactor:(unsigned)scale;
- (void)setOpacity:(double)opacity;
- (void)setExifOrientation:(int)orientation;
- (void)setColorSpaceID:(short)space;
- (NSData *)CSIRepresentationWithCompression:(BOOL)compress;
@end

enum { Element = 1, Part = 2, Value = 6, Dimension1 = 8, State = 10, Scale = 12, Presentation = 14 };
// CoreUI kCoreThemeOnePartFixedSize: drawn at its own size, never stretched.
enum { FixedSize = 10 };

static void need(bool ok, const std::string &message) {
	if (!ok)
		throw std::runtime_error(message);
}
static uint16_t token(const Token *list, uint16_t identifier) {
	for (; list->identifier; ++list)
		if (list->identifier == identifier)
			return list->value;
	return 0;
}
// AppKit's Dimension1 for the button: close, minimize, zoom, close with unsaved
// changes, enter full screen, exit full screen.
static const char *kind(uint16_t dimension) {
	static const char *kinds[] = {"close", "minimize", "maximize", "close", "maximize", "restore"};
	return dimension < 6 ? kinds[dimension] : nullptr;
}
// AppKit's state (0 normal, 1 rollover, 2 pressed, 4 disabled) and presentation
// (0 key, 1 inactive, 2 main). Rollover lights all three buttons together; Oxygen
// highlights only the hovered one, so the group keeps its resting look.
static const char *state(uint16_t value, uint16_t presentation) {
	if (value == 2)
		return "pressed";
	if (value == 4)
		return "disabled";
	return presentation == 1 ? "inactive" : "active";
}
static CGImageRef load(const std::string &path) {
	CGImageSourceRef source;
	CGImageRef image;
	NSURL *url = [NSURL fileURLWithPath:@(path.c_str())];

	source = CGImageSourceCreateWithURL((__bridge CFURLRef)url, nullptr);
	need(source, "cannot read " + path);
	image = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
	CFRelease(source);
	need(image, "cannot decode " + path);
	return image;
}
static NSData *rendition(CGImageRef image, NSString *name, unsigned scale) {
	size_t width = CGImageGetWidth(image), height = CGImageGetHeight(image);
	CSIGenerator *generator = [[NSClassFromString(@"CSIGenerator") alloc]
		initWithCanvasSize:CGSizeMake(width, height) sliceCount:1 layout:FixedSize];
	CSIBitmapWrapper *bitmap = [[NSClassFromString(@"CSIBitmapWrapper") alloc]
		initWithPixelWidth:(unsigned)width pixelHeight:(unsigned)height];

	CGContextDrawImage(bitmap.bitmapContext, CGRectMake(0, 0, width, height), image);
	[generator addBitmap:bitmap];
	[generator addSliceRect:CGRectMake(0, 0, width, height)];
	// Without metrics CoreUI draws nothing; without margins it centres the whole image in
	// AppKit's button frame at its own size.
	[generator addMetrics:(struct Metrics){CGSizeZero, CGSizeZero, CGSizeMake(width, height)}];
	generator.name = name;
	generator.scaleFactor = scale;
	generator.opacity = 1;
	generator.exifOrientation = 1;
	generator.colorSpaceID = 1; // sRGB, as the exported PNGs
	return [generator CSIRepresentationWithCompression:YES];
}
static void patch(const char *in, const char *out, const std::string &assets, bool focusedDark,
    bool unfocusedDark) {
	NSError *error = nil;
	NSString *target = @(out);
	CUICommonAssetStorage *source, *storage;
	const KeyFormat *format;
	__block std::map<std::string, CGImageRef> images;
	__block NSMutableDictionary<NSData *, NSData *> *replacements = [NSMutableDictionary new];
	__block std::string failure;

	need(dlopen("/System/Library/PrivateFrameworks/CoreUI.framework/CoreUI", RTLD_NOW), "CoreUI unavailable");
	[NSFileManager.defaultManager removeItemAtPath:target error:nil];
	need([NSFileManager.defaultManager copyItemAtPath:@(in) toPath:target error:&error], "cannot copy " + std::string(in));
	// The writer opened with plain initWithPath: starts empty and would truncate the copy.
	source = [[NSClassFromString(@"CUICommonAssetStorage") alloc] initWithPath:@(in)];
	storage = [[NSClassFromString(@"CUIMutableCommonAssetStorage") alloc] initWithPath:target forWriting:YES];
	need(source && storage, "not an asset catalog: " + std::string(in));
	format = source.keyFormat;
	[source enumerateKeysAndObjectsUsingBlock:^(const Token *list, NSData *) {
		uint16_t element = token(list, Element), scale = token(list, Scale);
		bool dark = token(list, Presentation) == 1 ? unfocusedDark : focusedDark;
		const char *button = kind(token(list, Dimension1));
		std::vector<uint16_t> key(format->count);
		std::string name;
		NSString *rendition_name;

		// WindowFrame_WindowControlButtons_* (24) and HUDWindowFrame_WindowControlButtons (120).
		if ((element != 24 && element != 120) || token(list, Part) != 1 || token(list, Value) || !button || !failure.empty())
			return;
		name = assets + "/" + button + "_" + state(token(list, State), token(list, Presentation)) +
		       (dark ? "_dark" : "") + "@" + std::to_string(scale > 1 ? 2 : 1) + "x.png";
		try {
			if (!images.count(name))
				images[name] = load(name);
		} catch (const std::exception &e) {
			failure = e.what();
			return;
		}
		for (uint32_t i = 0; i < format->count; ++i)
			key[i] = token(list, (uint16_t)format->tokens[i]);
		rendition_name = [NSString stringWithFormat:@"mak4_oxygen_%s", button];
		replacements[[NSData dataWithBytes:key.data() length:key.size() * 2]] =
			rendition(images[name], rendition_name, scale > 1 ? 2 : 1);
	}];
	for (auto &image : images)
		CGImageRelease(image.second);
	need(failure.empty(), failure);
	need(replacements.count, "no window control button renditions in " + std::string(in));
	for (NSData *key in replacements) {
		need([storage assetExistsForKeyData:key.bytes length:key.length], "rendition key does not match the catalog's key format");
		[storage setAsset:replacements[key] forKey:key];
	}
	need([storage writeToDiskAndCompact:YES], "cannot write " + std::string(out));
	printf("%s: %lu button renditions, %s set focused, %s unfocused\n", out,
	    (unsigned long)replacements.count, focusedDark ? "dark" : "light",
	    unfocusedDark ? "dark" : "light");
}

static bool set(const char *name) { return !strcmp(name, "light") || !strcmp(name, "dark"); }

int main(int argc, char **argv) {
	@autoreleasepool {
		if (argc != 7 || strcmp(argv[1], "patch") || !set(argv[5]) || !set(argv[6])) {
			fprintf(stderr, "usage: buttons-catalog patch IN.car OUT.car ASSETDIR "
			    "light|dark light|dark\n");
			return 2;
		}
		try {
			patch(argv[2], argv[3], argv[4], !strcmp(argv[5], "dark"),
			    !strcmp(argv[6], "dark"));
		} catch (const std::exception &e) {
			fprintf(stderr, "buttons-catalog: %s\n", e.what());
			return 1;
		}
	}
	return 0;
}
