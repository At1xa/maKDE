// Shared IconServices cache access for appicon and foldericon.
// Rendered icons are RGBA bitmaps in /Library/Caches/com.apple.iconservices.store;
// these helpers resolve an ISIcon's bitmaps, back them up, and replace them in place.
#pragma once
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <objc/message.h>
#include <objc/runtime.h>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <stdexcept>
#include <spawn.h>
#include <sys/clonefile.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>
#include <zlib.h>
#include "icon-bitmap.h"
#include "image.h"
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
inline const fs::path store = "/Library/Caches/com.apple.iconservices.store";
// The mak4 directory, from the env var the front ends export. Backups store image
// paths relative to it (see storePath/resolvePath) so the folder can be moved or
// renamed; empty when a core is run on its own, which keeps paths absolute.
inline fs::path repoRoot() {
  const char *r = getenv("MAK4_ROOT");
  return (r && *r) ? fs::path(r) : fs::path();
}
// How an image path is written into a backup: relative to the mak4 directory when it
// lives inside it (the bundled Oxygen artwork), absolute otherwise (a user's own file
// elsewhere, which moving mak4 does not affect).
inline std::string storePath(const fs::path &p) {
  auto abs = fs::absolute(p).lexically_normal();
  auto root = repoRoot();
  if (!root.empty()) {
    auto rel = abs.lexically_relative(fs::absolute(root).lexically_normal()).generic_string();
    if (!rel.empty() && rel != "." && rel != ".." && rel.rfind("../", 0) != 0)
      return rel;
  }
  return abs.string();
}
// Resolves a stored image path: absolute ones as written, relative ones against the
// current mak4 directory (so the backup follows the folder wherever it moves).
inline std::string resolvePath(const std::string &stored) {
  fs::path p = stored;
  if (p.is_absolute())
    return p.lexically_normal().string();
  auto root = repoRoot();
  return ((root.empty() ? fs::current_path() : root) / p).lexically_normal().string();
}
template <class R = id, class... A> R msg(id o, const char *s, A... a) {
  return ((R (*)(id, SEL, A...))objc_msgSend)(o, sel_registerName(s), a...);
}
inline id cls(const char *n) {
  id c = (id)objc_getClass(n);
  if (!c)
    throw std::runtime_error(std::string("Missing macOS class: ") + n);
  return c;
}
inline id str(const std::string &s) {
  return msg(cls("NSString"), "stringWithUTF8String:", s.c_str());
}
inline std::string text(id o) {
  if (!o)
    return "";
  auto p = msg<const char *>(msg(o, "description"), "UTF8String");
  return p ? p : "";
}
inline id url(const fs::path &p) {
  return msg(cls("NSURL"), "fileURLWithPath:", str(p.string()));
}
inline void need(bool ok, const std::string &s) {
  if (!ok)
    throw std::runtime_error(s);
}
inline void supports(id o, const char *s) {
  need(o && msg<bool>(o, "respondsToSelector:", sel_registerName(s)),
       std::string("Unsupported macOS private API: ") + s);
}
inline Bytes read(const fs::path &p) {
  bool backup = p.parent_path().filename() == "original" || p.parent_path().filename() == "replacement";
  auto compressed = p.extension() == ".gz" ? p : fs::path(p.string() + ".gz");
  if (backup && (p.extension() == ".gz" || (!fs::exists(p) && fs::exists(compressed)))) {
    gzFile f = gzopen(compressed.c_str(), "rb");
    need(f, "Cannot read " + compressed.string());
    Bytes b; unsigned char chunk[65536]; int n;
    while ((n = gzread(f, chunk, sizeof chunk)) > 0 && b.size() + n <= 32u * 1024 * 1024)
      b.insert(b.end(), chunk, chunk + n);
    bool ok = n == 0 && gzeof(f); int rc = gzclose(f);
    need(ok && rc == Z_OK, "Invalid/oversized compressed backup: " + compressed.string());
    return b;
  }
  std::ifstream f(p, std::ios::binary);
  need(bool(f), "Cannot read " + p.string());
  f.seekg(0, std::ios::end);
  auto n = f.tellg();
  need(n >= 0 && n <= 32 * 1024 * 1024, "Invalid/oversized file: " + p.string());
  f.seekg(0);
  Bytes b((size_t)n);
  f.read((char *)b.data(), n);
  need(bool(f), "Read failed: " + p.string());
  return b;
}
// A replacement bitmap carries this attribute, its SHA-256; the cache entries cloned
// from it inherit it with the replacement's size and modification time.
inline const char *const themeTag = "org.mak4.icon-theme";
inline std::string hash(const Bytes &b);
extern "C" char **environ;
// Stores P with APFS transparent compression (ditto keeps its attributes and times):
// readers, IconServices included, see the plain bytes, and clones stay compressed.
inline void compress(const fs::path &p) {
  auto tmp = p.string() + ".compressed";
  const char *argv[] = {"/usr/bin/ditto", "--hfsCompression", p.c_str(), tmp.c_str(), nullptr};
  pid_t pid;
  int status = 0;
  if (posix_spawn(&pid, argv[0], nullptr, nullptr, (char *const *)argv, environ) != 0)
    throw std::runtime_error("Cannot run ditto for " + p.string());
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  if (!WIFEXITED(status) || WEXITSTATUS(status) || rename(tmp.c_str(), p.c_str())) {
    unlink(tmp.c_str());
    throw std::runtime_error("Cannot compress " + p.string());
  }
}
inline void write(const fs::path &p, const Bytes &b) {
  if (p.parent_path().filename() == "replacement") {
    // Uncompressed, so applying clones it into the cache instead of copying.
    std::string tmp = p.string() + ".XXXXXX";
    std::vector<char> name(tmp.begin(), tmp.end()); name.push_back(0);
    int fd = mkstemp(name.data()); need(fd >= 0, "Cannot create backup: " + p.string());
    size_t pos = 0;
    while (pos < b.size()) {
      auto n = ::write(fd, b.data() + pos, b.size() - pos);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) { close(fd); unlink(name.data()); throw std::runtime_error("Cannot write backup: " + p.string()); }
      pos += n;
    }
    auto sum = hash(b);
    bool ok = fchmod(fd, 0644) == 0 && fsetxattr(fd, themeTag, sum.data(), sum.size(), 0, 0) == 0;
    ok = close(fd) == 0 && ok;
    if (!ok || rename(name.data(), p.c_str())) {
      unlink(name.data()); throw std::runtime_error("Cannot finish backup: " + p.string());
    }
    unlink((p.string() + ".gz").c_str());
    compress(p);
    return;
  }
  if (p.parent_path().filename() == "original") {
    std::string tmp = p.string() + ".XXXXXX";
    std::vector<char> name(tmp.begin(), tmp.end()); name.push_back(0);
    int fd = mkstemp(name.data()); need(fd >= 0, "Cannot create backup: " + p.string());
    gzFile f = gzdopen(fd, "wb6");
    if (!f) { close(fd); unlink(name.data()); throw std::runtime_error("Cannot compress backup"); }
    bool ok = gzwrite(f, b.data(), unsigned(b.size())) == int(b.size());
    int rc = gzclose(f);
    auto dest = p.string() + ".gz";
    if (!ok || rc != Z_OK || rename(name.data(), dest.c_str())) {
      unlink(name.data()); throw std::runtime_error("Cannot finish backup: " + p.string());
    }
    unlink(p.c_str());
    return;
  }
  std::ofstream f(p, std::ios::binary);
  need(bool(f), "Cannot write " + p.string());
  f.write((const char *)b.data(), b.size());
  f.close();
  need(bool(f), "Write failed: " + p.string());
}
inline std::string hash(const Bytes &b) {
  unsigned char d[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256(b.data(), (CC_LONG)b.size(), d);
  char out[65];
  for (int i = 0; i < 32; i++)
    snprintf(out + 2 * i, 3, "%02x", d[i]);
  return out;
}
using Header = mak4_icon_bitmap;
inline Header header(const Bytes &b) {
  Header h{};
  need(mak4_icon_bitmap_read(b.data(), b.size(), &h),
       "Unsupported cache image header or pixel layout");
  return h;
}
// Decoded cache pixels as premultiplied sRGB RGBA8, top row first.
inline Bytes cachePixels(const Bytes &b) {
  auto h = header(b);
  Bytes pixels(size_t(h.width * h.scale) * size_t(h.height * h.scale) * 4);
  need(mak4_icon_bitmap_rgba8(b.data(), b.size(), pixels.data(), pixels.size()),
       "Unsupported cache image header or pixel layout");
  return pixels;
}
// Bounding box (top-left origin, pixels) of RGBA8 pixels with alpha >= minAlpha,
// or CGRectNull when there are none.
inline CGRect cacheBounds(const Bytes &b, int minAlpha) {
  auto h = header(b);
  auto pixels = cachePixels(b);
  return mak4_image_alpha_bounds(pixels.data(), int(h.width * h.scale), int(h.height * h.scale), minAlpha);
}
inline CGImageRef loadImage(const fs::path &p) {
  auto cg = mak4_image_load(p.c_str());
  need(cg, "Cannot decode image: " + p.string());
  return cg;
}
// The image's own pixels as premultiplied sRGB RGBA8, top row first.
inline Bytes imagePixels(CGImageRef image) {
  size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
  need(w && h && w <= 8192 && h <= 8192,
       "Image is too large to measure (maximum 8192 pixels per side)");
  Bytes pixels(w * h * 4);
  need(mak4_image_draw_pixels(image, pixels.data(), w, h), "Cannot measure source artwork");
  return pixels;
}
inline CGRect imageBounds(CGImageRef image, int minAlpha) {
  auto pixels = imagePixels(image);
  return mak4_image_alpha_bounds(pixels.data(), int(CGImageGetWidth(image)), int(CGImageGetHeight(image)),
                     minAlpha);
}
// A drawing context over a copy of a cache bitmap's header with blank pixels.
struct Canvas {
  Bytes bytes;
  CGContextRef context;
  int width, height;
};
inline Canvas canvas(const Bytes &old) {
  auto h = header(old);
  Canvas c{Bytes(old.size(), 0), nullptr, int(h.width * h.scale), int(h.height * h.scale)};
  memcpy(c.bytes.data(), old.data(), h.offset);
  bool f16 = h.format == MAK4_ICON_RGBA16F;
  auto cs = CGColorSpaceCreateWithName(f16 ? kCGColorSpaceExtendedSRGB : kCGColorSpaceSRGB);
  CGBitmapInfo info = kCGImageAlphaPremultipliedLast |
                      (f16 ? (kCGBitmapFloatComponents | kCGBitmapByteOrder16Host)
                           : kCGBitmapByteOrderDefault);
  c.context = CGBitmapContextCreate(c.bytes.data() + h.offset, c.width, c.height, f16 ? 16 : 8,
                                    (size_t)c.width * (f16 ? 8 : 4), cs, info);
  CGColorSpaceRelease(cs);
  need(c.context, "Cannot create bitmap context");
  CGContextSetInterpolationQuality(c.context, kCGInterpolationHigh);
  return c;
}
inline id descriptor(int size, double scale) {
  return msg(msg(cls("ISImageDescriptor"), "alloc"), "initWithSize:scale:", CGSizeMake(size, size),
             scale);
}
using CacheIndex = std::unordered_map<std::string, std::set<std::string>>;
// Maps each ISIcon digest UUID in ISIconCache.description to its live .isdata filenames.
inline CacheIndex parseCacheDescription(const std::string &description) {
  CacheIndex index;
  std::istringstream lines(description);
  std::string line, digest;
  while (std::getline(lines, line)) {
    if (line.rfind("Item [", 0) == 0) {
      digest.clear();
      continue;
    }
    auto first = line.find_first_not_of(" \t");
    if (first != std::string::npos && line.compare(first, 6, "UUID: ") == 0) {
      digest = line.substr(first + 6);
      if (!digest.empty() && digest.back() == '\r')
        digest.pop_back();
      continue;
    }
    auto start = line.find("Bitmap filename: ");
    if (!digest.empty() && start != std::string::npos) {
      auto name = line.substr(start + 17);
      if (!name.empty() && name.back() == '\r')
        name.pop_back();
      index[digest].insert(std::move(name));
    }
  }
  return index;
}
inline CacheIndex cacheIndex() {
  id cache = msg(cls("ISIconCache"), "defaultIconCache");
  return parseCacheDescription(text(cache));
}
// Every rendered cache bitmap of an ISIcon. warm generates missing renditions first.
// backgroundStyles adds NSBackgroundStyle variants; e.g. NSWorkspace iconForFile: uses 1.
inline std::set<std::string> cacheNames(id icon, bool warm,
                                        std::initializer_list<long> backgroundStyles = {0}) {
  supports(icon, "generateImageWithDescriptor:");
  id cache = msg(cls("ISIconCache"), "defaultIconCache");
  supports(cache, "findStoreUnitForIcon:descriptor:UUID:validationToken:");
  std::set<std::string> result;
  if (warm) {
    // Include normal, selected, and appearance variants used by Finder and Dock.
    for (long background : backgroundStyles)
      for (int appearance : {0, 1, 2})
        for (int selected : {0, 1})
          for (int size : {16, 18, 24, 32, 48, 64, 96, 128, 256, 512})
            for (double scale : {1., 2.}) {
              id d = descriptor(size, scale);
              msg<void>(d, "setAppearance:", (long)appearance);
              msg<void>(d, "setSelectedVariant:", (bool)selected);
              if (background)
                msg<void>(d, "setBackgroundStyle:", background);
              id image = msg(icon, "imageForDescriptor:", d);
              if (!image || msg<bool>(image, "placeholder")) {
                image = msg(icon, "generateImageWithDescriptor:", d);
                need(image && !msg<bool>(image, "placeholder"),
                     "IconServices returned a placeholder; refusing to replace a generic icon.");
              }
              id uuid = nullptr, token = nullptr;
              if (msg<bool>(cache, "findStoreUnitForIcon:descriptor:UUID:validationToken:", icon, d,
                            &uuid, &token) &&
                  uuid)
                result.insert(text(uuid) + ".isdata");
              msg<void>(d, "release");
            }
  }
  // Read cached variants from the cache index (covers sizes outside the warm grid too).
  std::string digest = text(msg(icon, "digest"));
  auto index = cacheIndex();
  auto it = index.find(digest);
  if (it != index.end())
    result.insert(it->second.begin(), it->second.end());
  return result;
}
inline bool validName(const std::string &s) {
  if (s.size() != 43 || s.compare(36, 7, ".isdata") != 0)
    return false;
  for (size_t i = 0; i < 36; i++) {
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (s[i] != '-')
        return false;
    } else if (!((s[i] >= 'A' && s[i] <= 'F') || (s[i] >= '0' && s[i] <= '9'))) {
      return false;
    }
  }
  return true;
}
// Privileged: deletes the given cache bitmaps so IconServices re-renders them from
// their source (the app bundle, type, …) on next access. Validates each is a regular
// file named like a cache entry inside the store, following no symlink.
inline void unlinkEntries(const std::set<std::string> &names) {
  need(geteuid() == 0, "Administrator access required to write the shared icon cache.");
  need(!names.empty(), "No cache entries to reset for this icon");
  int dir = open(store.c_str(), O_DIRECTORY | O_CLOEXEC);
  need(dir >= 0, "Cannot open the icon cache store");
  size_t removed = 0;
  try {
    for (auto &name : names) {
      need(validName(name), "Unexpected cache filename: " + name);
      int fd = openat(dir, name.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
      if (fd < 0 && errno == ENOENT)
        continue;
      need(fd >= 0, "Cannot open cache: " + name + ": " + strerror(errno));
      struct stat st{};
      bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
      close(fd);
      need(ok, "Refusing to delete a non-regular cache entry: " + name);
      need(unlinkat(dir, name.c_str(), 0) == 0 || errno == ENOENT,
           "Cannot delete cache: " + name + ": " + strerror(errno));
      removed++;
    }
  } catch (...) {
    close(dir);
    throw;
  }
  close(dir);
  std::cout << "Deleted " << removed << " cache bitmaps; macOS will re-render them from source.\n";
}
struct Record {
  std::string name, before, after;
};
// A bitmap the backup leaves as it found it belongs to another backup that shares the
// file, so this one neither writes nor checks it.
inline bool owned(const Record &r) { return r.before != r.after; }
inline std::vector<Record> records(const fs::path &dir) {
  std::ifstream f(dir / "manifest.tsv");
  need(bool(f), "Missing manifest.tsv");
  std::vector<Record> r;
  Record v;
  while (f >> v.name >> v.before >> v.after) {
    need(validName(v.name) && v.before.size() == 64 && v.after.size() == 64, "Invalid manifest");
    r.push_back(v);
  }
  need(f.eof() && !r.empty() && r.size() < 1000, "Invalid/empty manifest");
  return r;
}
// Writes BACKUP/replacement and manifest.tsv (name, before, after hashes). Apple's
// bitmaps are not kept: deleted, IconServices renders them again from the app's own
// icon, byte for byte (restore below).
inline void saveBackup(const fs::path &output, const std::map<std::string, std::string> &before,
                       const std::map<std::string, Bytes> &replacements) {
  need(!before.empty(), "No accessible rendered cache entries");
  fs::create_directories(output / "replacement");
  fs::remove_all(output / "original"); // copies earlier versions kept
  chmod(output.c_str(), 0700);
  std::ofstream manifest(output / "manifest.tsv");
  for (auto &[name, sum] : before) {
    write(output / "replacement" / name, replacements.at(name));
    manifest << name << '\t' << sum << '\t' << hash(replacements.at(name)) << '\n';
  }
  manifest.close();
  need(bool(manifest), "Cannot finish manifest");
  std::ofstream(output / ".compressed").close();
}
// The tag a file carries, or "".
inline std::string tag(const fs::path &p) {
  char value[65];
  auto n = getxattr(p.c_str(), themeTag, value, sizeof(value) - 1, 0, XATTR_NOFOLLOW);
  if (n != 64)
    return "";
  value[n] = 0;
  return value;
}
// Whether the cache entry STATED is a clone of this record's replacement: same tag,
// size and modification time. A file IconServices rewrote has other times.
inline bool ourClone(const fs::path &dir, const Record &r, const fs::path &entry, const struct stat &st) {
  struct stat source{};
  return tag(entry) == r.after && stat((dir / "replacement" / r.name).c_str(), &source) == 0 &&
         source.st_size == st.st_size && source.st_mtimespec.tv_sec == st.st_mtimespec.tv_sec &&
         source.st_mtimespec.tv_nsec == st.st_mtimespec.tv_nsec;
}
// Whether the live entry holds this record's replacement.
inline bool applied(const fs::path &dir, const Record &r) {
  auto p = store / r.name;
  struct stat st{};
  if (lstat(p.c_str(), &st) || !S_ISREG(st.st_mode))
    return false;
  return ourClone(dir, r, p, st) || hash(read(p)) == r.after;
}
// Backups can share a bitmap with identical bytes, and apply and restore handle the
// backups in parallel: the first to claim a name creates or deletes it, the others
// leave it, so no thread meets a file another has just unlinked.
inline bool claim(const std::string &name) {
  static std::mutex lock;
  static std::set<std::string> claimed;
  std::lock_guard<std::mutex> guard(lock);
  return claimed.insert(name).second;
}
// Puts the replacement at the cache entry: an APFS clone sharing its blocks, or a copy
// when cloning is impossible, owned and readable like the store's own entries.
inline void cloneEntry(int storefd, const struct stat &owner, const fs::path &dir, const Record &r) {
  auto source = dir / "replacement" / r.name;
  if (clonefileat(AT_FDCWD, source.c_str(), storefd, r.name.c_str(), CLONE_NOFOLLOW) != 0) {
    auto next = read(source);
    need(hash(next) == r.after, "Backup checksum mismatch: " + r.name);
    header(next);
    int fd = openat(storefd, r.name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    need(fd >= 0, "Cannot create cache: " + r.name + ": " + strerror(errno));
    size_t pos = 0;
    while (pos < next.size()) {
      auto n = pwrite(fd, next.data() + pos, next.size() - pos, pos);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) { close(fd); unlinkat(storefd, r.name.c_str(), 0); throw std::runtime_error("Cache write failed: " + r.name); }
      pos += n;
    }
    close(fd);
  }
  if (fchownat(storefd, r.name.c_str(), owner.st_uid, owner.st_gid, AT_SYMLINK_NOFOLLOW) ||
      fchmodat(storefd, r.name.c_str(), 0644, AT_SYMLINK_NOFOLLOW)) {
    unlinkat(storefd, r.name.c_str(), 0);
    throw std::runtime_error("Cannot give the cache entry the store's owner: " + r.name);
  }
}
// Privileged. Apply clones a backup's replacement bitmaps into the cache, over Apple's
// or into entries IconServices has not rendered again yet. Restore deletes the entries
// that hold the replacement; IconServices renders Apple's again on demand, byte for
// byte. An entry holding anything else is not ours: apply refuses it, restore leaves it.
inline size_t change(const fs::path &dir, bool restore) {
  need(geteuid() == 0, "Administrator access required to write the shared icon cache.");
  auto rs = records(dir);
  int storefd = open(store.c_str(), O_DIRECTORY | O_CLOEXEC);
  need(storefd >= 0, "Cannot open the icon cache store");
  struct stat owner{};
  std::vector<std::string> created;
  size_t count = 0;
  try {
    need(fstat(storefd, &owner) == 0, "Cannot inspect the icon cache store");
    for (auto &r : rs) {
      if (!owned(r) || !claim(r.name))
        continue;
      auto entry = store / r.name;
      struct stat st{};
      bool present = fstatat(storefd, r.name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0;
      need(present || errno == ENOENT, "Cannot inspect cache: " + r.name + ": " + strerror(errno));
      need(!present || (S_ISREG(st.st_mode) && st.st_nlink == 1), "Cache layout changed: " + r.name);
      bool ours = present && (ourClone(dir, r, entry, st) || hash(read(entry)) == r.after);
      if (restore) {
        if (!ours)
          continue;
        need(unlinkat(storefd, r.name.c_str(), 0) == 0 || errno == ENOENT,
             "Cannot delete cache: " + r.name + ": " + strerror(errno));
        count++;
        continue;
      }
      if (ours && ourClone(dir, r, entry, st))
        continue;
      if (present) {
        need(ours || hash(read(entry)) == r.before,
             "Cache changed since backup; refusing to overwrite " + r.name);
        need(unlinkat(storefd, r.name.c_str(), 0) == 0, "Cannot replace cache: " + r.name);
      }
      cloneEntry(storefd, owner, dir, r);
      created.push_back(r.name);
      count++;
    }
  } catch (...) {
    for (auto &name : created)
      unlinkat(storefd, name.c_str(), 0);
    close(storefd);
    throw;
  }
  close(storefd);
  return count;
}
// Rewrites the gzip or untagged replacements of earlier versions as tagged files with
// transparent compression, so applying clones them; once per backup (.compressed).
// Runs as the backup's owner.
inline size_t expand(const fs::path &dir) {
  size_t done = 0;
  bool stamped = fs::exists(dir / ".compressed");
  for (auto &r : records(dir)) {
    auto plain = dir / "replacement" / r.name;
    if (fs::exists(plain) && tag(plain) == r.after) {
      if (!stamped)
        compress(plain);
      continue;
    }
    auto bytes = read(plain);
    need(hash(bytes) == r.after, "Backup checksum mismatch: " + r.name);
    write(plain, bytes);
    done++;
  }
  std::ofstream(dir / ".compressed").close();
  return done;
}
// Runs body(i) for every i < n, one per core at a time: backups hold hundreds of MB of
// compressed bitmaps to inflate and hash. Every i runs; the first failure in order is
// rethrown after all have finished.
template <class F> void eachParallel(int n, F body) {
  std::vector<std::string> errors(n);
  std::atomic<int> next{0};
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); t++)
    pool.emplace_back([&] {
      for (int i; (i = next++) < n;)
        try {
          body(i);
        } catch (const std::exception &e) {
          errors[i] = e.what();
        }
    });
  for (auto &t : pool)
    t.join();
  for (auto &e : errors)
    need(e.empty(), e);
}
inline void reportChange(size_t n, bool restore) {
  std::cout << (restore ? "Removed " : "Replaced ") << n << " shared cache bitmaps"
            << (restore ? "; macOS renders Apple's again.\n" : ".\n");
}
inline size_t verify(const fs::path &dir, bool restored) {
  auto rs = records(dir);
  size_t good = 0;
  for (auto &r : rs) {
    if (!owned(r))
      continue;
    auto p = store / r.name;
    // Restored: deleted, or rendered by IconServices again as Apple's.
    if (restored && !fs::exists(p)) {
      good++;
      continue;
    }
    need(fs::exists(p), "Cache entry was evicted: " + r.name);
    need(restored ? hash(read(p)) == r.before : applied(dir, r), "Cache verification failed: " + r.name);
    good++;
  }
  return good;
}
inline void reportVerify(size_t n) { std::cout << "Verified " << n << " cache files byte-for-byte.\n"; }
// How much of a backup's replacement the live cache holds: "applied" (every bitmap,
// as verify requires), "partial", "none", or "invalid" (unreadable backup). Lets the
// shell classify every backup with one process instead of one verify per backup.
inline const char *applyState(const fs::path &dir, const std::set<std::string> *live = nullptr) {
  try {
    auto rs = records(dir);
    size_t ours = 0, total = 0;
    std::set<std::string> covered;
    for (auto &r : rs) {
      if (live)
        covered.insert(r.name);
      if (!owned(r))
        continue;
      total++;
      if (applied(dir, r))
        ours++;
    }
    if (ours == total && live && !live->empty()) {
      std::ifstream excludes(dir / "exclude.txt");
      for (std::string name; excludes >> name;)
        covered.insert(name);
      for (auto &name : *live)
        if (!covered.count(name) && fs::exists(store / name))
          return "partial";
    }
    return ours == total ? "applied" : ours ? "partial" : "none";
  } catch (const std::exception &) {
    return "invalid";
  }
}
// Exports what IconServices actually returns for an icon at SIZE points, 1x.
inline void renderIcon(id icon, const fs::path &output, int size) {
  id d = descriptor(size, 1);
  id im = msg(icon, "imageForDescriptor:", d);
  if (!im || msg<bool>(im, "placeholder"))
    im = msg(icon, "generateImageWithDescriptor:", d);
  CGImageRef cg = msg<CGImageRef>(im, "CGImage");
  need(cg, "Cannot render icon");
  auto dest =
      CGImageDestinationCreateWithURL((CFURLRef)url(output), CFSTR("public.png"), 1, nullptr);
  need(dest, "Cannot create PNG output");
  CGImageDestinationAddImage(dest, cg, nullptr);
  need(CGImageDestinationFinalize(dest), "PNG export failed");
  CFRelease(dest);
}
// Loads the private framework, runs body, and reports errors as "NAME: message".
template <class F> int runCli(const char *name, F body) {
  try {
    need(dlopen("/System/Library/PrivateFrameworks/IconServices.framework/IconServices", RTLD_NOW),
         "Cannot load IconServices");
    dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW);
    id pool = msg(cls("NSAutoreleasePool"), "new");
    body();
    msg<void>(pool, "drain");
    return 0;
  } catch (const std::exception &e) {
    std::cerr << name << ": " << e.what() << '\n';
    return 1;
  }
}
