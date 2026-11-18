// Folder-preview picking, rendering and thumbnail cache (src/preview.hpp), on a temporary
// tree with HOME redirected so the user's cache is untouched.
#include "../src/preview.hpp"
#include "check.hpp"
#include <cstdlib>

using namespace preview;

static void copyArtwork(const fs::path &to) {
    fs::copy_file("assets/icons/places/folder/256.png", to);
}
// A valid PNG followed by 6 MiB of padding: decodable, and over any 5 MiB cap.
static void makeBig(const fs::path &p) {
    copyArtwork(p);
    std::ofstream out(p, std::ios::binary | std::ios::app);
    std::string zeros(6 << 20, '\0');
    out.write(zeros.data(), zeros.size());
}
static bool has(const Pick &pick, const char *name) {
    for (auto &f : pick.files)
        if (f.filename() == name) return true;
    return false;
}

int main() {
    void *pool = msg(cls("NSAutoreleasePool"), "new");
    need(dlopen("/System/Library/PrivateFrameworks/IconServices.framework/IconServices", RTLD_NOW), "IconServices");
    need(dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW), "AppKit");
    char pattern[] = "/tmp/mak4-preview.XXXXXX";
    auto tmp = fs::path(mkdtemp(pattern));
    setenv("HOME", tmp.c_str(), 1);
    auto tree = tmp / "tree", outside = tmp / "outside";
    fs::create_directories(tree);
    fs::create_directories(outside);
    copyArtwork(tree / "pic.png");
    makeBig(tree / "big.png");
    copyArtwork(outside / "real.png");
    fs::create_symlink(outside / "real.png", tree / "link.png");
    std::ofstream(tree / "note.txt") << "not a picture\n";
    auto folder = loadImage("assets/icons/places/folder/256.png");

    check::section("Picking (pic.png, big.png > 5 MiB, link.png -> outside, note.txt)");
    auto pick = choose(tree);
    check::that(has(pick, "pic.png") && has(pick, "big.png"), "both pictures are picked; there is no size cap");
    check::that(!has(pick, "link.png"), "symlinks are skipped");
    check::that(pick.real == 2 && has(pick, "note.txt") && pick.files.size() == 3, "two thumbnails; note.txt fills a tile with its icon");

    check::section("Rendering");
    Thumbs thumbs;
    auto image = renderPreview(pick, folder, 256, thumbs);
    check::that(image && CGImageGetWidth(image) == 256 && CGImageGetHeight(image) == 256, "a 256 px preview is 256 x 256");
    check::that(thumbs.size() > 0, "thumbnails are kept for reuse across tiles");
    release(thumbs);
    if (image) CGImageRelease(image);

    check::section("Thumbnail disk cache under HOME/Library/Caches/mak4/thumbnails");
    auto first = thumbnail(tree / "pic.png", 128);
    auto cacheDir = tmp / "Library/Caches/mak4/thumbnails";
    size_t files = 0;
    if (fs::exists(cacheDir))
        for (auto &e : fs::recursive_directory_iterator(cacheDir)) files += e.is_regular_file();
    check::that(first && files > 0, "the first thumbnail() writes a cache file");
    auto second = thumbnail(tree / "pic.png", 128);
    check::that(second != nullptr, "the second thumbnail() is served");
    if (first) CGImageRelease(first);
    if (second) CGImageRelease(second);

    check::section("Previewable types");
    UtiCache types;
    types.get(".mak4-cold-extension");
    auto png = types.get(".png");
    bool reused = png != nullptr;
    for (unsigned i = 0; i < 256; ++i) {
        types.get(".mak4-extension-" + std::to_string(i));
        reused &= types.get(".png") == png;
    }
    check::that(reused && types.entries.count(".png"), "frequently used file types stay cached under extension pressure");
    check::that(types.entries.size() == UtiCache::limit && !types.entries.count(".mak4-cold-extension"), "distinct extensions cannot grow the type cache beyond its bound");
    check::that(previewable(tree / "pic.png") && !previewable(tree / "note.txt"), "pictures yes, text no");
    check::that(previewable("clip.mkv") && isVideo("clip.mkv"), "videos without a registered type are previewable");

    if (access("/opt/homebrew/bin/ffmpeg", X_OK) == 0) {
        check::section("Media helper (mak4-thumbnail) on ffmpeg-made fixtures");
        auto made = [&](const char *name, const std::string &args) {
            auto path = tmp / name;
            std::string cmd = "/opt/homebrew/bin/ffmpeg -v error -y " + args + " '" + path.string() + "'";
            return system(cmd.c_str()) == 0 ? path : fs::path();
        };
        auto webm = made("clip.webm", "-f lavfi -i testsrc2=size=640x360:rate=25:duration=2 -c:v libvpx-vp9");
        auto art = made("art.png", "-f lavfi -i testsrc2=size=300x300 -frames:v 1");
        auto cover = made("cover.mka", "-f lavfi -i sine=duration=1 -i '" + art.string() +
                          "' -map 0 -map 1 -c:a libopus -c:v png -disposition:v attached_pic");
        auto bare = made("bare.opus", "-f lavfi -i sine=duration=1 -c:a libopus");
        std::ofstream(tmp / "junk.mkv") << std::string(4096, 'x');
        auto frame = mediaThumbnail(webm, 128, false);
        check::that(frame && CGImageGetWidth(frame) == 128 && CGImageGetHeight(frame) == 72,
                    "a WebM frame fits 128 px with its aspect ratio");
        auto picture = mediaThumbnail(cover, 128, true);
        check::that(picture && CGImageGetWidth(picture) == 128 && CGImageGetHeight(picture) == 128,
                    "an attached cover is read and shrunk to 128 px");
        auto small = mediaThumbnail(cover, 512, true);
        check::that(small && CGImageGetWidth(small) == 300, "a cover is never enlarged");
        check::that(!mediaThumbnail(bare, 128, true), "audio without a cover has no thumbnail");
        check::that(!mediaThumbnail(tmp / "junk.mkv", 128, false), "an unreadable file has no thumbnail");
        for (auto format : {"mp3", "m4a", "flac"}) {
            auto input = "-f lavfi -i sine=duration=0.1 -i '" + art.string() +
                "' -map 0:a -map 1:v -c:v png -disposition:v attached_pic ";
            auto audio = made((std::string("cover.") + format).c_str(), input);
            auto image = audioCover(audio, 128);
            check::that(image && CGImageGetWidth(image) == 128 &&
                CGImageGetHeight(image) == 128, (std::string(format) +
                " artwork uses the shared C decoder").c_str());
            if (image) CGImageRelease(image);
            auto empty = made((std::string("bare.") + format).c_str(),
                "-f lavfi -i sine=duration=0.1");
            check::that(!audioCover(empty, 128), (std::string(format) +
                " without artwork has no generic-note thumbnail").c_str());
        }
        auto back = made("back.png", "-f lavfi -i color=c=red:s=32x16 -frames:v 1");
        auto front = made("front.png", "-f lavfi -i color=c=blue:s=64x24 -frames:v 1");
        auto multiple = made("multiple.flac", "-f lavfi -i sine=duration=0.1 -i '" +
            back.string() + "' -i '" + front.string() +
            "' -map 0:a -map 1:v -map 2:v -c:a flac -c:v png "
            "-disposition:v attached_pic -metadata:s:v:0 'comment=Cover (back)' "
            "-metadata:s:v:1 'comment=Cover (front)'");
        auto chosen = audioCover(multiple, 128);
        check::that(chosen && CGImageGetWidth(chosen) == 64 &&
            CGImageGetHeight(chosen) == 24, "FLAC prefers the front cover over an earlier back cover");
        if (chosen) CGImageRelease(chosen);
        auto oriented = tmp / "oriented.jpg";
        auto jpeg = CGImageDestinationCreateWithURL((CFURLRef)url(oriented), CFSTR("public.jpeg"), 1, nullptr);
        int orientation = 6;
        auto value = CFNumberCreate(nullptr, kCFNumberIntType, &orientation);
        const void *orientationKey = kCGImagePropertyOrientation;
        const void *orientationValue = value;
        auto metadata = CFDictionaryCreate(nullptr, &orientationKey, &orientationValue, 1,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        auto rectangular = loadImage(front);
        CGImageDestinationAddImage(jpeg, rectangular, metadata);
        check::that(CGImageDestinationFinalize(jpeg), "create oriented cover fixture");
        CGImageRelease(rectangular); CFRelease(metadata); CFRelease(value); CFRelease(jpeg);
        auto rotated = made("oriented.flac", "-f lavfi -i sine=duration=0.1 -i '" +
            oriented.string() + "' -map 0:a -map 1:v -c:a flac -c:v copy "
            "-disposition:v attached_pic");
        auto upright = audioCover(rotated, 128);
        check::that(upright && CGImageGetWidth(upright) == 24 &&
            CGImageGetHeight(upright) == 64, "embedded JPEG orientation survives the shared decoder");
        if (upright) CGImageRelease(upright);
        for (auto image : {frame, picture, small})
            if (image) CGImageRelease(image);
    }

    CGImageRelease(folder);
    msg<void>((id)pool, "drain");
    fs::remove_all(tmp);
    return check::finish("Folder preview");
}
