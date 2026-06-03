// Folder-preview picking, rendering and thumbnail cache (src/preview.hpp), on a temporary
// tree with HOME redirected so the user's cache is untouched.
#include "../src/preview.hpp"
#include "check.hpp"
#include <cstdlib>

using namespace preview;

static void copyArtwork(const fs::path &to) {
    fs::copy_file("assets/oxygen/places/folder/256.png", to);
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
    auto folder = loadImage("assets/oxygen/places/folder/256.png");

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

    CGImageRelease(folder);
    msg<void>((id)pool, "drain");
    fs::remove_all(tmp);
    return check::finish("Folder preview");
}
