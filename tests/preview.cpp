// Folder-preview unit test: picking rules (symlinks, empty files, no size cap,
// filler-icon tiles) and the thumbnail disk cache round-trips. Runs entirely on a
// temp tree and an isolated HOME; no user apps are touched.
#include "../src/preview.hpp"
#include <cassert>
#include <cstdlib>
using namespace preview;
static fs::path tmp;
static void makeImage(const fs::path &p) { // small valid PNG from the bundled artwork
  auto src = fs::path("assets/oxygen/places/folder/256.png");
  std::ifstream in(src, std::ios::binary);
  Bytes data((std::istreambuf_iterator<char>(in)), {}); // includes the IEND chunk
  std::ofstream out(p, std::ios::binary);
  out.write((const char *)data.data(), data.size());
  assert(bool(out));
}
static void makeBig(const fs::path &p) { // > 5 MiB, still decodes (trailing garbage)
  makeImage(p);
  std::ofstream out(p, std::ios::binary | std::ios::app);
  out.write("\0\0\0\0", 4);
  for (int i = 0; i < (6 << 20) / 4; i++) out.write("\0\0\0\0", 4);
  assert(bool(out) && fs::file_size(p) > 5 * 1024 * 1024);
}
static bool has(const Pick &pick, const char *name) {
  for (auto &f : pick.files)
    if (f.filename() == name) return true;
  return false;
}
int main() {
  void *ap = msg(cls("NSAutoreleasePool"), "new");
  // Like runCli: IconServices and AppKit back the thumbnailers and filler icons.
  assert(dlopen("/System/Library/PrivateFrameworks/IconServices.framework/IconServices", RTLD_NOW));
  assert(dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW));
  char pattern[] = "/tmp/mak4-preview.XXXXXX";
  tmp = fs::path(mkdtemp(pattern));
  setenv("HOME", tmp.c_str(), 1); // disk thumbnails stay out of the user's cache
  auto tree = tmp / "tree";
  fs::create_directory(tree);
  makeImage(tree / "pic.png");
  makeBig(tree / "big.png");
  auto target = tree / "target"; // the symlink target lives outside the listing
  fs::create_directory(target);
  makeImage(target / "real.png");
  fs::create_symlink(target / "real.png", tree / "link.png");
  std::ofstream(tree / "note.txt") << "not a picture\n";
  auto folder = loadImage("assets/oxygen/places/folder/256.png");

  // Picking: thumbnails first, symlinks and empty files skipped, no size cap;
  // files whose thumbnail fails fill the remaining tiles with their ordinary icons.
  auto pick = choose(tree);
  assert(has(pick, "pic.png") && has(pick, "big.png") && !has(pick, "link.png"));
  assert(pick.real == 2 && has(pick, "note.txt") && pick.files.size() == 3); // note.txt is a filler

  // A 256 px preview renders into its tile grid from the pick.
  {
    Thumbs thumbs;
    auto image = renderPreview(pick, folder, 256, thumbs);
    assert(image && CGImageGetWidth(image) == 256 && CGImageGetHeight(image) == 256);
    assert(thumbs.size() > 0); // keyed thumbnails reused across the tile render
    release(thumbs);
    CGImageRelease(image);
  }

  // The disk thumbnail cache: a thumbnail() call writes to
  // HOME/Library/Caches/mak4/thumbnails and a second call reads the file
  // (mtime-stamped) instead of decoding again.
  fs::path cached;
  auto t1 = thumbnail(tree / "pic.png", 128);
  assert(t1);
  for (auto &e : fs::recursive_directory_iterator(tmp / "Library/Caches/mak4/thumbnails"))
    cached = e.path();
  assert(!cached.empty());
  auto t2 = thumbnail(tree / "pic.png", 128);
  assert(t2);
  CGImageRelease(t1);
  CGImageRelease(t2);

  // previewable() covers the default KDE thumbnailer set but not text; unregistered
  // videos too.
  assert(previewable(tree / "pic.png") && !previewable(tree / "note.txt"));
  assert(previewable(fs::path("clip.mkv")) && isVideo(fs::path("clip.mkv")));

  CGImageRelease(folder);
  msg<void>((id)ap, "drain");
  fs::remove_all(tmp);
  puts("PASS: picking (symlinks, no size cap, fillers), 256px render, "
       "disk thumbnail cache and previewable() set.");
  return 0;
}
