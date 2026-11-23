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
#include <mutex>
#include <objc/message.h>
#include <objc/runtime.h>
#include <set>
#include <spawn.h>
#include <sstream>
#include <stdexcept>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>
#include <zlib.h>
#include "icon-bitmap.h"
#include "image.h"

namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
inline const fs::path store = "/Library/Caches/com.apple.iconservices.store";
inline const char *const themeTag = "org.mak4.icon-theme";
extern "C" char **environ;

inline void need(bool ok, const std::string &s) { if (!ok) throw std::runtime_error(s); }
inline fs::path repoRoot() { const char *r = getenv("MAK4_ROOT"); return (r && *r) ? fs::path(r) : fs::path(); }
inline std::string storePath(const fs::path &p) {
  auto abs = fs::absolute(p).lexically_normal(), root = repoRoot();
  if (!root.empty()) {
    auto rel = abs.lexically_relative(fs::absolute(root).lexically_normal()).generic_string();
    if (!rel.empty() && rel != "." && rel != ".." && rel.rfind("../", 0) != 0) return rel;
  }
  return abs.string();
}
inline std::string resolvePath(const std::string &stored) {
  fs::path p = stored;
  if (p.is_absolute()) return p.lexically_normal().string();
  auto root = repoRoot();
  return ((root.empty() ? fs::current_path() : root) / p).lexically_normal().string();
}
template <class R = id, class... A> R msg(id o, const char *s, A... a) { return ((R (*)(id, SEL, A...))objc_msgSend)(o, sel_registerName(s), a...); }
inline id cls(const char *n) { id c = (id)objc_getClass(n); return need(c, std::string("Missing macOS class: ") + n), c; }
inline id str(const std::string &s) { return msg(cls("NSString"), "stringWithUTF8String:", s.c_str()); }
inline std::string text(id o) { auto p = o ? msg<const char *>(msg(o, "description"), "UTF8String") : nullptr; return p ? p : ""; }
inline id url(const fs::path &p) { return msg(cls("NSURL"), "fileURLWithPath:", str(p.string())); }
inline void supports(id o, const char *s) { need(o && msg<bool>(o, "respondsToSelector:", sel_registerName(s)), std::string("Unsupported macOS private API: ") + s); }
inline std::string hash(const Bytes &b) {
  unsigned char d[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256(b.data(), (CC_LONG)b.size(), d);
  char out[65];
  for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
  return out;
}
inline Bytes read(const fs::path &p) {
  bool backup = p.parent_path().filename() == "original" || p.parent_path().filename() == "replacement";
  auto compressed = p.extension() == ".gz" ? p : fs::path(p.string() + ".gz");
  if (backup && (p.extension() == ".gz" || (!fs::exists(p) && fs::exists(compressed)))) {
    gzFile f = gzopen(compressed.c_str(), "rb");
    need(f, "Cannot read " + compressed.string());
    Bytes b;
    unsigned char chunk[65536];
    int n;
    while ((n = gzread(f, chunk, sizeof chunk)) > 0 && b.size() + n <= 32u * 1024 * 1024)
      b.insert(b.end(), chunk, chunk + n);
    need(n == 0 && gzeof(f) && gzclose(f) == Z_OK, "Invalid/oversized compressed backup: " + compressed.string());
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
  return need(bool(f), "Read failed: " + p.string()), b;
}
inline void compress(const fs::path &p) {
  auto tmp = p.string() + ".compressed";
  const char *argv[] = {"/usr/bin/ditto", "--hfsCompression", p.c_str(), tmp.c_str(), nullptr};
  pid_t pid;
  int status = 0;
  need(posix_spawn(&pid, argv[0], nullptr, nullptr, (char *const *)argv, environ) == 0,
       "Cannot run ditto for " + p.string());
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  if (!WIFEXITED(status) || WEXITSTATUS(status) || rename(tmp.c_str(), p.c_str())) {
    unlink(tmp.c_str());
    throw std::runtime_error("Cannot compress " + p.string());
  }
}
inline bool writeAllFd(int fd, const unsigned char *data, size_t size, bool usePwrite) {
  for (size_t pos = 0; pos < size;) {
    auto n = usePwrite ? pwrite(fd, data + pos, size - pos, pos) : ::write(fd, data + pos, size - pos);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return false;
    pos += (size_t)n;
  }
  return true;
}
inline void write(const fs::path &p, const Bytes &b) {
  auto role = p.parent_path().filename();
  if (role == "replacement" || role == "original") {
    std::string tmp = p.string() + ".XXXXXX", name = tmp;
    int fd = mkstemp(name.data());
    need(fd >= 0, "Cannot create backup: " + p.string());
    bool repl = role == "replacement", ok = false;
    if (repl) {
      auto sum = hash(b);
      ok = writeAllFd(fd, b.data(), b.size(), false) && !fchmod(fd, 0644) &&
           !fsetxattr(fd, themeTag, sum.data(), sum.size(), 0, 0);
      ok = !close(fd) && ok;
    } else if (gzFile f = gzdopen(fd, "wb6")) {
      ok = gzwrite(f, b.data(), unsigned(b.size())) == int(b.size());
      ok = gzclose(f) == Z_OK && ok;
    } else close(fd);
    auto dest = repl ? p.string() : p.string() + ".gz";
    if (!ok || rename(name.c_str(), dest.c_str())) { unlink(name.c_str()); need(false, "Cannot finish backup: " + p.string()); }
    unlink((repl ? p.string() + ".gz" : p.string()).c_str());
    if (repl) compress(p);
    return;
  }
  std::ofstream f(p, std::ios::binary);
  need(bool(f), "Cannot write " + p.string());
  f.write((const char *)b.data(), b.size());
  f.close();
  need(bool(f), "Write failed: " + p.string());
}
inline void writeText(const fs::path &p, const std::string &s) { write(p, Bytes(s.begin(), s.end())); }
using Header = mak4_icon_bitmap;
inline Header header(const Bytes &b) {
  Header h{};
  return need(mak4_icon_bitmap_read(b.data(), b.size(), &h), "Unsupported cache image header or pixel layout"), h;
}
inline Bytes cachePixels(const Bytes &b) {
  auto h = header(b);
  Bytes px(size_t(h.width * h.scale) * size_t(h.height * h.scale) * 4);
  return need(mak4_icon_bitmap_rgba8(b.data(), b.size(), px.data(), px.size()), "Unsupported cache image header or pixel layout"), px;
}
inline CGRect cacheBounds(const Bytes &b, int minAlpha) {
  auto h = header(b);
  return mak4_image_alpha_bounds(cachePixels(b).data(), int(h.width * h.scale), int(h.height * h.scale), minAlpha);
}
inline CGImageRef loadImage(const fs::path &p) { auto cg = mak4_image_load(p.c_str()); return need(cg, "Cannot decode image: " + p.string()), cg; }
inline Bytes imagePixels(CGImageRef image) {
  size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
  need(w && h && w <= 8192 && h <= 8192, "Image is too large to measure (maximum 8192 pixels per side)");
  Bytes pixels(w * h * 4);
  return need(mak4_image_draw_pixels(image, pixels.data(), w, h), "Cannot measure source artwork"), pixels;
}
inline CGRect imageBounds(CGImageRef image, int minAlpha) {
  return mak4_image_alpha_bounds(imagePixels(image).data(), int(CGImageGetWidth(image)), int(CGImageGetHeight(image)), minAlpha);
}
struct Canvas { Bytes bytes; CGContextRef context; int width, height; };
inline Canvas canvas(const Bytes &old) {
  auto h = header(old);
  Canvas c{Bytes(old.size(), 0), nullptr, int(h.width * h.scale), int(h.height * h.scale)};
  memcpy(c.bytes.data(), old.data(), h.offset);
  bool f16 = h.format == MAK4_ICON_RGBA16F;
  auto cs = CGColorSpaceCreateWithName(f16 ? kCGColorSpaceExtendedSRGB : kCGColorSpaceSRGB);
  CGBitmapInfo info = kCGImageAlphaPremultipliedLast | (f16 ? (kCGBitmapFloatComponents | kCGBitmapByteOrder16Host) : kCGBitmapByteOrderDefault);
  c.context = CGBitmapContextCreate(c.bytes.data() + h.offset, c.width, c.height, f16 ? 16 : 8, (size_t)c.width * (f16 ? 8 : 4), cs, info);
  CGColorSpaceRelease(cs);
  need(c.context, "Cannot create bitmap context");
  return CGContextSetInterpolationQuality(c.context, kCGInterpolationHigh), c;
}
inline id descriptor(double size, double scale) { return msg(msg(cls("ISImageDescriptor"), "alloc"), "initWithSize:scale:", CGSizeMake(size, size), scale); }
inline id descriptorImage(id icon, id desc, bool generatePlaceholder = true) {
  id im = msg(icon, "imageForDescriptor:", desc);
  return (generatePlaceholder && (!im || msg<bool>(im, "placeholder"))) ? msg(icon, "generateImageWithDescriptor:", desc) : im;
}
inline bool writePng(const fs::path &p, CGImageRef cg) {
  auto u = CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8 *)p.c_str(), p.string().size(), false);
  auto dest = u ? CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, nullptr) : nullptr;
  if (u) CFRelease(u);
  if (!dest) return false;
  CGImageDestinationAddImage(dest, cg, nullptr);
  bool ok = CGImageDestinationFinalize(dest);
  return CFRelease(dest), ok;
}
using CacheIndex = std::unordered_map<std::string, std::set<std::string>>;
inline CacheIndex parseCacheDescription(const std::string &description) {
  CacheIndex index;
  std::istringstream lines(description);
  std::string line, digest;
  auto stripCr = [](std::string &s) { if (!s.empty() && s.back() == '\r') s.pop_back(); };
  while (std::getline(lines, line)) {
    if (line.rfind("Item [", 0) == 0) { digest.clear(); continue; }
    auto first = line.find_first_not_of(" \t");
    if (first != std::string::npos && line.compare(first, 6, "UUID: ") == 0) {
      stripCr(digest = line.substr(first + 6));
      continue;
    }
    if (auto start = line.find("Bitmap filename: "); !digest.empty() && start != std::string::npos) {
      auto name = line.substr(start + 17);
      stripCr(name);
      index[digest].insert(std::move(name));
    }
  }
  return index;
}
inline CacheIndex cacheIndex() { return parseCacheDescription(text(msg(cls("ISIconCache"), "defaultIconCache"))); }
inline std::set<std::string> cacheNames(id icon, bool warm, std::initializer_list<long> backgroundStyles = {0}) {
  supports(icon, "generateImageWithDescriptor:");
  id cache = msg(cls("ISIconCache"), "defaultIconCache");
  supports(cache, "findStoreUnitForIcon:descriptor:UUID:validationToken:");
  std::set<std::string> result;
  if (warm)
    for (long bg : backgroundStyles)
      for (int app : {0, 1, 2})
        for (int sel : {0, 1})
          for (int sz : {16, 18, 24, 32, 48, 64, 96, 128, 256, 512})
            for (double sc : {1., 2.}) {
              id d = descriptor(sz, sc);
              msg<void>(d, "setAppearance:", (long)app);
              msg<void>(d, "setSelectedVariant:", (bool)sel);
              if (bg) msg<void>(d, "setBackgroundStyle:", bg);
              id image = descriptorImage(icon, d);
              need(image && !msg<bool>(image, "placeholder"),
                   "IconServices returned a placeholder; refusing to replace a generic icon.");
              id uuid = nullptr, token = nullptr;
              if (msg<bool>(cache, "findStoreUnitForIcon:descriptor:UUID:validationToken:", icon, d,
                            &uuid, &token) && uuid)
                result.insert(text(uuid) + ".isdata");
              msg<void>(d, "release");
            }
  auto index = cacheIndex();
  if (auto it = index.find(text(msg(icon, "digest"))); it != index.end())
    result.insert(it->second.begin(), it->second.end());
  return result;
}
inline bool validName(const std::string &s) {
  if (s.size() != 43 || s.compare(36, 7, ".isdata") != 0) return false;
  for (size_t i = 0; i < 36; i++)
    if (i == 8 || i == 13 || i == 18 || i == 23 ? s[i] != '-'
        : !((s[i] >= 'A' && s[i] <= 'F') || (s[i] >= '0' && s[i] <= '9')))
      return false;
  return true;
}
struct DirFd {
  int fd;
  explicit DirFd(const fs::path &p, const char *err) : fd(open(p.c_str(), O_DIRECTORY | O_CLOEXEC)) { need(fd >= 0, err); }
  ~DirFd() { if (fd >= 0) close(fd); }
};
inline void unlinkEntries(const std::set<std::string> &names) {
  need(geteuid() == 0, "Administrator access required to write the shared icon cache.");
  need(!names.empty(), "No cache entries to reset for this icon");
  DirFd dir(store, "Cannot open the icon cache store");
  size_t removed = 0;
  for (auto &name : names) {
    need(validName(name), "Unexpected cache filename: " + name);
    int fd = openat(dir.fd, name.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT) continue;
    need(fd >= 0, "Cannot open cache: " + name + ": " + strerror(errno));
    struct stat st{};
    bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
    close(fd);
    need(ok, "Refusing to delete a non-regular cache entry: " + name);
    need(unlinkat(dir.fd, name.c_str(), 0) == 0 || errno == ENOENT,
         "Cannot delete cache: " + name + ": " + strerror(errno));
    removed++;
  }
  std::cout << "Deleted " << removed << " cache bitmaps; macOS will re-render them from source.\n";
}
struct Record { std::string name, before, after; };
inline bool owned(const Record &r) { return r.before != r.after; }
inline std::vector<Record> records(const fs::path &dir) {
  std::ifstream f(dir / "manifest.tsv");
  need(bool(f), "Missing manifest.tsv");
  std::vector<Record> r;
  for (Record v; f >> v.name >> v.before >> v.after;) {
    need(validName(v.name) && v.before.size() == 64 && v.after.size() == 64, "Invalid manifest");
    r.push_back(v);
  }
  need(f.eof() && !r.empty() && r.size() < 1000, "Invalid/empty manifest");
  return r;
}
inline void saveBackup(const fs::path &output, const std::map<std::string, std::string> &before,
                       const std::map<std::string, Bytes> &replacements) {
  need(!before.empty(), "No accessible rendered cache entries");
  fs::create_directories(output / "replacement");
  fs::remove_all(output / "original");
  chmod(output.c_str(), 0700);
  std::ostringstream manifest;
  for (auto &[name, sum] : before) {
    write(output / "replacement" / name, replacements.at(name));
    manifest << name << '\t' << sum << '\t' << hash(replacements.at(name)) << '\n';
  }
  writeText(output / "manifest.tsv", manifest.str());
  std::ofstream(output / ".compressed").close();
}
inline std::string tag(const fs::path &p) {
  char value[65];
  auto n = getxattr(p.c_str(), themeTag, value, sizeof(value) - 1, 0, XATTR_NOFOLLOW);
  if (n != 64) return "";
  value[n] = 0;
  return value;
}
inline bool ourClone(const fs::path &dir, const Record &r, const fs::path &entry, const struct stat &st) {
  struct stat source{};
  return tag(entry) == r.after && stat((dir / "replacement" / r.name).c_str(), &source) == 0 &&
         source.st_size == st.st_size && source.st_mtimespec.tv_sec == st.st_mtimespec.tv_sec &&
         source.st_mtimespec.tv_nsec == st.st_mtimespec.tv_nsec;
}
inline bool applied(const fs::path &dir, const Record &r) {
  auto p = store / r.name;
  struct stat st{};
  return lstat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
         (ourClone(dir, r, p, st) || hash(read(p)) == r.after);
}
inline bool claim(const std::string &name) {
  static std::mutex lock;
  static std::set<std::string> claimed;
  std::lock_guard<std::mutex> guard(lock);
  return claimed.insert(name).second;
}
inline void cloneEntry(int storefd, const struct stat &owner, const fs::path &dir, const Record &r) {
  auto source = dir / "replacement" / r.name;
  if (clonefileat(AT_FDCWD, source.c_str(), storefd, r.name.c_str(), CLONE_NOFOLLOW)) {
    auto next = read(source);
    need(hash(next) == r.after, "Backup checksum mismatch: " + r.name);
    header(next);
    int fd = openat(storefd, r.name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    need(fd >= 0, "Cannot create cache: " + r.name + ": " + strerror(errno));
    bool wrote = writeAllFd(fd, next.data(), next.size(), true);
    close(fd);
    if (!wrote) { unlinkat(storefd, r.name.c_str(), 0); need(false, "Cache write failed: " + r.name); }
  }
  if (fchownat(storefd, r.name.c_str(), owner.st_uid, owner.st_gid, AT_SYMLINK_NOFOLLOW) ||
      fchmodat(storefd, r.name.c_str(), 0644, AT_SYMLINK_NOFOLLOW)) {
    unlinkat(storefd, r.name.c_str(), 0);
    need(false, "Cannot give the cache entry the store's owner: " + r.name);
  }
}
inline size_t change(const fs::path &dir, bool restore) {
  need(geteuid() == 0, "Administrator access required to write the shared icon cache.");
  auto rs = records(dir);
  DirFd sdir(store, "Cannot open the icon cache store");
  struct stat owner{};
  need(fstat(sdir.fd, &owner) == 0, "Cannot inspect the icon cache store");
  std::vector<std::string> created;
  size_t count = 0;
  try {
    for (auto &r : rs) {
      if (!owned(r) || !claim(r.name)) continue;
      auto entry = store / r.name;
      struct stat st{};
      bool present = fstatat(sdir.fd, r.name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0;
      need(present || errno == ENOENT, "Cannot inspect cache: " + r.name + ": " + strerror(errno));
      need(!present || (S_ISREG(st.st_mode) && st.st_nlink == 1), "Cache layout changed: " + r.name);
      bool exact = present && ourClone(dir, r, entry, st), ours = exact || (present && hash(read(entry)) == r.after);
      if (restore) {
        if (!ours) continue;
        need(!unlinkat(sdir.fd, r.name.c_str(), 0) || errno == ENOENT, "Cannot delete cache: " + r.name + ": " + strerror(errno));
        count++;
        continue;
      }
      if (exact) continue;
      if (present) {
        need(ours || hash(read(entry)) == r.before, "Cache changed since backup; refusing to overwrite " + r.name);
        need(!unlinkat(sdir.fd, r.name.c_str(), 0), "Cannot replace cache: " + r.name);
      }
      cloneEntry(sdir.fd, owner, dir, r);
      created.push_back(r.name);
      count++;
    }
  } catch (...) {
    for (auto &name : created) unlinkat(sdir.fd, name.c_str(), 0);
    throw;
  }
  return count;
}
inline size_t expand(const fs::path &dir) {
  size_t done = 0;
  bool stamped = fs::exists(dir / ".compressed");
  for (auto &r : records(dir)) {
    auto plain = dir / "replacement" / r.name;
    if (fs::exists(plain) && tag(plain) == r.after) { if (!stamped) compress(plain); continue; }
    auto bytes = read(plain);
    need(hash(bytes) == r.after, "Backup checksum mismatch: " + r.name);
    write(plain, bytes);
    done++;
  }
  return std::ofstream(dir / ".compressed").close(), done;
}
template <class F> void eachParallel(int n, F body) {
  std::vector<std::string> errors(n);
  std::atomic<int> next{0};
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); t++)
    pool.emplace_back([&] {
      for (int i; (i = next++) < n;)
        try { body(i); } catch (const std::exception &e) { errors[i] = e.what(); }
    });
  for (auto &t : pool) t.join();
  for (auto &e : errors) need(e.empty(), e);
}
inline void reportChange(size_t n, bool restore) {
  std::cout << (restore ? "Removed " : "Replaced ") << n << " shared cache bitmaps"
            << (restore ? "; macOS renders Apple's again.\n" : ".\n");
}
inline size_t verify(const fs::path &dir, bool restored) {
  size_t good = 0;
  for (auto &r : records(dir)) {
    if (!owned(r)) continue;
    auto p = store / r.name;
    if (restored && !fs::exists(p)) { good++; continue; }
    need(fs::exists(p), "Cache entry was evicted: " + r.name);
    need(restored ? hash(read(p)) == r.before : applied(dir, r), "Cache verification failed: " + r.name);
    good++;
  }
  return good;
}
inline void reportVerify(size_t n) { std::cout << "Verified " << n << " cache files byte-for-byte.\n"; }
inline const char *applyState(const fs::path &dir, const std::set<std::string> *live = nullptr) {
  try {
    size_t ours = 0, total = 0;
    std::set<std::string> covered;
    for (auto &r : records(dir)) {
      if (live) covered.insert(r.name);
      if (!owned(r)) continue;
      total++;
      ours += applied(dir, r);
    }
    if (ours == total && live && !live->empty()) {
      std::ifstream excludes(dir / "exclude.txt");
      for (std::string name; excludes >> name;) covered.insert(name);
      for (auto &name : *live) if (!covered.count(name) && fs::exists(store / name)) return "partial";
    }
    return ours == total ? "applied" : ours ? "partial" : "none";
  } catch (const std::exception &) { return "invalid"; }
}
inline void renderIcon(id icon, const fs::path &output, int size) {
  id d = descriptor(size, 1), im = descriptorImage(icon, d);
  CGImageRef cg = msg<CGImageRef>(im, "CGImage");
  need(cg && writePng(output, cg), cg ? "PNG export failed" : "Cannot render icon");
  msg<void>(d, "release");
}
template <class F> int runCli(const char *name, F body) {
  try {
    need(dlopen("/System/Library/PrivateFrameworks/IconServices.framework/IconServices", RTLD_NOW), "Cannot load IconServices");
    dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW);
    id pool = msg(cls("NSAutoreleasePool"), "new");
    body();
    return msg<void>(pool, "drain"), 0;
  } catch (const std::exception &e) { return std::cerr << name << ": " << e.what() << '\n', 1; }
}
