#pragma once
// Folder previews: which files a folder shows and how they are drawn on its icon.
// The drawing follows KDE 4.14's thumbnail slave, ThumbnailProtocol::thumbForDirectory.
#include "iconcache.hpp"
#include <QuickLook/QuickLook.h>
#include <cerrno>
#include <crt_externs.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

namespace preview {
using Thumbs = std::map<std::pair<std::string, int>, CGImageRef>;
inline void release(Thumbs &thumbs) { for (auto &[key, t] : thumbs) if (t) CFRelease(t); thumbs.clear(); }
struct Random {
  uint64_t state;
  explicit Random(const std::string &seed) : state(1469598103934665603ULL) {
    for (unsigned char c : seed) state = (state ^ c) * 1099511628211ULL;
  }
  int bounded(int lo, int hiExclusive) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return lo + int((state >> 33) % uint64_t(hiExclusive - lo));
  }
};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
struct UtiCache {
  struct Entry { CFStringRef uti; uint64_t used; };
  std::map<std::string, Entry> entries;
  uint64_t clock = 0;
  static constexpr size_t limit = 128;
  UtiCache() = default;
  UtiCache(const UtiCache &) = delete;
  UtiCache &operator=(const UtiCache &) = delete;
  ~UtiCache() { for (auto &e : entries) if (e.second.uti) CFRelease(e.second.uti); }
  CFStringRef get(const std::string &ext) {
    if (auto it = entries.find(ext); it != entries.end()) return it->second.used = ++clock, it->second.uti;
    CFStringRef uti = nullptr;
    if (ext.size() >= 2)
      if (auto tag = CFStringCreateWithCString(nullptr, ext.c_str() + 1, kCFStringEncodingUTF8))
        uti = UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, tag, nullptr), CFRelease(tag);
    if (entries.size() >= limit) {
      auto oldest = std::min_element(entries.begin(), entries.end(),
          [](const auto &a, const auto &b) { return a.second.used < b.second.used; });
      if (oldest->second.uti) CFRelease(oldest->second.uti);
      entries.erase(oldest);
    }
    return entries.emplace(ext, Entry{uti, ++clock}).first->second.uti;
  }
};
struct Uti {
  CFStringRef ref = nullptr;
  Uti(CFStringRef value) : ref(value) {}
  Uti(const Uti &) = delete;
  Uti &operator=(const Uti &) = delete;
  ~Uti() { if (ref) CFRelease(ref); }
};
inline Uti utiFor(const std::string &ext) {
  static UtiCache cache; static std::mutex lock;
  std::lock_guard<std::mutex> guard(lock);
  CFStringRef uti = cache.get(ext);
  return Uti(uti ? (CFStringRef)CFRetain(uti) : nullptr);
}
inline std::string lowerExt(const fs::path &file) {
  auto ext = file.extension().string();
  for (auto &c : ext) c = char(tolower((unsigned char)c));
  return ext;
}
inline bool isExtraVideoExt(const std::string &ext, bool includeMpeg3gp) {
  static const std::set<std::string> common = {".mkv", ".webm", ".avi", ".flv", ".wmv", ".ogv", ".ts", ".m2ts", ".vob"};
  return common.count(ext) || (includeMpeg3gp && (ext == ".mpg" || ext == ".mpeg" || ext == ".3gp"));
}
inline bool previewable(const fs::path &file) {
  Uti held = utiFor(file.extension().string());
  if (!held.ref) return false;
  bool ok = false;
  for (auto type : {CFSTR("public.image"), CFSTR("public.audiovisual-content"), CFSTR("public.audio"),
                    CFSTR("com.adobe.pdf"), CFSTR("com.adobe.postscript"), CFSTR("com.adobe.encapsulated-postscript"),
                    CFSTR("public.font"), CFSTR("org.idpf.epub-container"), CFSTR("org.oasis-open.opendocument")})
    if (UTTypeConformsTo(held.ref, type)) { ok = true; break; }
  return (ok && !UTTypeConformsTo(held.ref, CFSTR("public.text")) && !CFStringHasPrefix(held.ref, CFSTR("dyn."))) ||
         (!ok && isExtraVideoExt(lowerExt(file), true));
}
inline bool isVideo(const fs::path &file) {
  Uti uti = utiFor(file.extension().string());
  return (uti.ref && UTTypeConformsTo(uti.ref, CFSTR("public.movie"))) || isExtraVideoExt(lowerExt(file), false);
}
inline bool conformsTo(const fs::path &file, CFStringRef type) {
  Uti uti = utiFor(file.extension().string()); return uti.ref && UTTypeConformsTo(uti.ref, type);
}
inline CGImageRef quickLook(const fs::path &file, int maxPixels) {
  auto u = CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8 *)file.c_str(), strlen(file.c_str()), false);
  const void *keys[] = {kQLThumbnailOptionIconModeKey}, *vals[] = {kCFBooleanFalse};
  auto opts = CFDictionaryCreate(nullptr, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  auto image = QLThumbnailImageCreate(nullptr, u, CGSizeMake(maxPixels, maxPixels), opts);
  return CFRelease(opts), CFRelease(u), image;
}
#pragma clang diagnostic pop

// Runs argv, returns its stdout (at most 64 MiB); empty on failure.
inline Bytes capture(const std::vector<std::string> &args) {
  if (args.empty()) return {};
  std::vector<char *> argv;
  for (auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
  argv.push_back(nullptr);
  int out[2];
  if (pipe(out)) return {};
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, out[1], 1);
  posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
  for (int fd : out) if (fd > STDERR_FILENO) posix_spawn_file_actions_addclose(&fa, fd);
  posix_spawnattr_t attr;
  posix_spawnattr_init(&attr);
  posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
  pid_t pid;
  int rc = posix_spawn(&pid, argv[0], &fa, &attr, argv.data(), *_NSGetEnviron()), status = 0;
  posix_spawnattr_destroy(&attr);
  posix_spawn_file_actions_destroy(&fa);
  close(out[1]);
  if (rc) { close(out[0]); return {}; }
  struct Child {
    pid_t pid; int output;
    ~Child() {
      if (output >= 0) close(output);
      if (pid > 0) { kill(pid, SIGKILL); while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {} }
    }
  } child{pid, out[0]};
  Bytes data;
  unsigned char buf[65536];
  for (ssize_t n;;) {
    if ((n = read(out[0], buf, sizeof buf)) < 0 && errno == EINTR) continue;
    if (n < 0 || (n > 0 && size_t(n) > (64u << 20) - data.size())) return {};
    if (n == 0) break;
    data.insert(data.end(), buf, buf + n);
  }
  close(child.output);
  child.output = -1;
  pid_t waited;
  while ((waited = waitpid(pid, &status, 0)) < 0 && errno == EINTR) {}
  child.pid = -1;
  if (waited != pid || !WIFEXITED(status) || WEXITSTATUS(status)) data.clear();
  return data;
}
inline std::string thumbnailTool() {
  static const std::string tool = [] {
    Dl_info info{};
    std::vector<std::string> paths;
    if (dladdr((void *)&thumbnailTool, &info) && info.dli_fname)
      paths.push_back((fs::path(info.dli_fname).parent_path() / "mak4-thumbnail").string());
    for (auto pfx : {"/opt/homebrew", "/usr/local"}) paths.push_back(std::string(pfx) + "/libexec/mak4/build/mak4-thumbnail");
    for (auto &path : paths) if (access(path.c_str(), X_OK) == 0) return path;
    return std::string();
  }();
  return tool;
}
inline CGContextRef rgbaContext(int w, int h) {
  auto cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  auto ctx = CGBitmapContextCreate(nullptr, w, h, 8, 0, cs, kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(cs);
  if (ctx) CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
  return ctx;
}
inline CGImageRef mediaThumbnail(const fs::path &file, int maxPixels, bool cover) {
  auto tool = thumbnailTool();
  if (tool.empty()) return nullptr;
  std::vector<std::string> args{tool};
  if (cover) args.push_back("-c");
  args.push_back(file.string()); args.push_back(std::to_string(maxPixels));
  auto reply = capture(args);
  unsigned w = 0, h = 0;
  int hdr = 0;
  std::string head(reply.begin(), reply.begin() + std::min<size_t>(reply.size(), 64));
  if (sscanf(head.c_str(), "mak4-thumbnail %u %u\n%n", &w, &h, &hdr) != 2 || !hdr ||
      !w || !h || w > 16384 || h > 16384 || reply.size() != size_t(hdr) + size_t(w) * h * 4)
    return nullptr;
  auto data = CFDataCreate(nullptr, reply.data() + hdr, CFIndex(size_t(w) * h * 4));
  auto provider = CGDataProviderCreateWithCFData(data);
  CFRelease(data);
  auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGImageRef image = CGImageCreate(w, h, 8, 32, size_t(w) * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little,
                                   provider, nullptr, false, kCGRenderingIntentDefault);
  return CGColorSpaceRelease(space), CGDataProviderRelease(provider), image;
}
inline CGImageRef audioCover(const fs::path &file, int maxPixels) { return mediaThumbnail(file, maxPixels, true); }
inline CGImageRef typeIcon(const fs::path &file, int pixels) {
  void *pool = msg(cls("NSAutoreleasePool"), "new");
  CGImageRef cg = nullptr;
  if (id icon = msg(msg(cls("ISIcon"), "alloc"), "initWithURL:", url(file))) {
    double scale = pixels >= 32 ? 2 : 1;
    id d = descriptor(pixels / scale, scale);
    if (id im = descriptorImage(icon, d); im && (cg = msg<CGImageRef>(im, "CGImage"))) CGImageRetain(cg);
    msg<void>(d, "release"); msg<void>(icon, "release");
  }
  return msg<void>((id)pool, "drain"), cg;
}
inline int pool(int pixels) { for (int p : {128, 256, 512}) if (pixels <= p) return p; return 1024; }
inline fs::path cacheFile(const fs::path &file, int size) {
  static const fs::path root = fs::path(getenv("HOME") ? getenv("HOME") : "/tmp") / "Library/Caches/mak4/thumbnails/v2";
  auto key = file.string();
  return root / std::to_string(size) / (hash(Bytes(key.begin(), key.end())).substr(0, 32) + ".png");
}
inline void store(const fs::path &cached, CGImageRef image, const struct stat &source) {
  std::error_code ec;
  fs::create_directories(cached.parent_path(), ec);
  auto tmp = cached.string() + "." + std::to_string(getpid()) + "." + std::to_string((uintptr_t)pthread_self());
  if (image) { if (!writePng(tmp, image)) return void(unlink(tmp.c_str())); }
  else if (int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600); fd >= 0) close(fd);
  else return;
  struct timespec times[2] = {source.st_mtimespec, source.st_mtimespec};
  utimensat(AT_FDCWD, tmp.c_str(), times, 0);
  rename(tmp.c_str(), cached.c_str());
}
inline CGImageRef thumbnail(const fs::path &file, int size) {
  struct stat src{}, hit{};
  if (stat(file.c_str(), &src)) return nullptr;
  auto cached = cacheFile(file, size);
  if (stat(cached.c_str(), &hit) == 0 && hit.st_mtimespec.tv_sec == src.st_mtimespec.tv_sec &&
      hit.st_mtimespec.tv_nsec == src.st_mtimespec.tv_nsec)
    return !hit.st_size ? nullptr : loadImage(cached);
  CGImageRef image = nullptr;
  if (conformsTo(file, CFSTR("public.audio")) && !conformsTo(file, CFSTR("public.movie")))
    image = audioCover(file, size);
  else {
    if (conformsTo(file, CFSTR("public.image")))
      if (auto source = CGImageSourceCreateWithURL((CFURLRef)url(file), nullptr)) {
        auto limit = CFNumberCreate(nullptr, kCFNumberIntType, &size);
        const void *keys[] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceThumbnailMaxPixelSize,
                              kCGImageSourceCreateThumbnailWithTransform}, *vals[] = {kCFBooleanTrue, limit, kCFBooleanTrue};
        auto opts = CFDictionaryCreate(nullptr, keys, vals, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        image = CGImageSourceCreateThumbnailAtIndex(source, 0, opts);
        CFRelease(opts); CFRelease(limit); CFRelease(source);
      }
    if (!image) image = quickLook(file, size);
    if (!image && isVideo(file)) image = mediaThumbnail(file, size, false);
  }
  return store(cached, image, src), image;
}
inline CGImageRef thumbnailOrNull(const fs::path &file, int size) noexcept {
  try { return thumbnail(file, size); } catch (...) { return nullptr; }
}
inline bool opaque(CGImageRef image) {
  auto alpha = CGImageGetAlphaInfo(image);
  if (alpha == kCGImageAlphaNone || alpha == kCGImageAlphaNoneSkipFirst || alpha == kCGImageAlphaNoneSkipLast)
    return true;
  auto px = imagePixels(image);
  size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
  auto a = [&](size_t x, size_t y) { return px[(y * w + x) * 4 + 3]; };
  return a(0, 0) == 255 && a(w - 1, 0) == 255 && a(0, h - 1) == 255 && a(w - 1, h - 1) == 255;
}
inline void drawPictureFrame(CGContextRef ctx, CGPoint centre, CGImageRef image, int border, CGSize target, int angle) {
  double w = CGImageGetWidth(image), h = CGImageGetHeight(image), sc = std::min({1.0, target.width / w, target.height / h});
  double frame = border / sc, fw = w + 2 * frame, fh = h + 2 * frame;
  int radius = std::max(border, 1);
  CGContextSaveGState(ctx);
  CGContextTranslateCTM(ctx, centre.x, centre.y);
  CGContextRotateCTM(ctx, angle * M_PI / 180);
  CGContextScaleCTM(ctx, sc, sc);
  CGContextTranslateCTM(ctx, -fw / 2, -fh / 2);
  auto black = CGColorCreateSRGB(0, 0, 0, 0.5);
  CGContextSetShadowWithColor(ctx, CGSizeMake(radius / 2.0, radius / 2.0), radius, black);
  CGColorRelease(black);
  CGContextBeginTransparencyLayer(ctx, nullptr);
  if (opaque(image)) {
    auto white = CGColorCreateSRGB(1, 1, 1, 1);
    CGContextSetFillColorWithColor(ctx, white);
    CGColorRelease(white);
    auto path = CGPathCreateWithRoundedRect(CGRectMake(0, 0, fw, fh), frame / 2, frame / 2, nullptr);
    CGContextAddPath(ctx, path);
    CGContextFillPath(ctx);
    CGPathRelease(path);
  }
  CGContextSaveGState(ctx);
  CGContextTranslateCTM(ctx, frame, frame + h);
  CGContextScaleCTM(ctx, 1, -1);
  CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), image);
  CGContextRestoreGState(ctx);
  CGContextEndTransparencyLayer(ctx);
  CGContextRestoreGState(ctx);
}

struct Pick { std::vector<fs::path> files; size_t real = 0; fs::path dir; };
inline Pick choose(const fs::path &dir, int depth = 0) {
  Pick pick{{}, 0, dir};
  std::vector<fs::path> others, subdirs;
  DIR *d = opendir(dir.c_str());
  if (!d) return pick;
  for (int it = 0; auto *e = readdir(d);) {
    std::string name = e->d_name;
    if (name.empty() || name[0] == '.' || name == "Icon\r") continue;
    fs::path p = dir / name;
    if (e->d_type == DT_DIR) { subdirs.push_back(p); continue; }
    struct stat st{};
    if (e->d_type == DT_LNK || stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
    if (++it > 500) break;
    if (!st.st_size) continue;
    auto t = previewable(p) ? thumbnailOrNull(p, 128) : nullptr;
    if (!t) { if (others.size() < 4) others.push_back(p); continue; }
    CGImageRelease(t);
    pick.files.push_back(p);
    if (pick.files.size() == 4) break;
  }
  closedir(d);
  if (pick.files.empty() && depth < 2)
    for (auto &s : subdirs)
      if (s.filename() == "VIDEO_TS")
        if (auto inner = choose(s, depth + 1); inner.real) return inner;
  pick.real = pick.files.size();
  for (auto &o : others) if (pick.files.size() < 4) pick.files.push_back(o); else break;
  return pick;
}
inline CGImageRef renderPreview(const Pick &pick, CGImageRef folder, int size, Thumbs &thumbs) {
  const int spacing = 1;
  int top = size * 30 / 100, bottom = size / 6, left = size / 13, border = int(std::lround(size / 85.0));
  int segW = (size - 2 * left + spacing) / 2 - spacing, segH = (size - top - bottom + spacing) / 2 - spacing;
  auto ctx = rgbaContext(size, size);
  CGContextDrawImage(ctx, CGRectMake(0, 0, size, size), folder);
  bool drew = false;
  if (segW >= 5 && segH >= 5 && !pick.files.empty()) {
    CGContextTranslateCTM(ctx, 0, size);
    CGContextScaleCTM(ctx, 1, -1);
    bool one = pick.files.size() == 1;
    int tileW = one ? size - 2 * left : segW, tileH = one ? size - top - bottom : segH;
    int x = left, y = top, thumbSize = pool(std::max(tileW, tileH));
    for (size_t i = 0; i < pick.files.size(); i++) {
      auto &file = pick.files[i];
      bool icon = i >= pick.real;
      auto key = std::make_pair((icon ? "icon:" : "") + file.string(), thumbSize);
      if (!thumbs.count(key))
        thumbs[key] = icon ? typeIcon(file, thumbSize) : thumbnailOrNull(file, thumbSize);
      auto t = thumbs[key];
      if (!t) continue;
      double k = std::min(1.0, std::min(double(tileW) / CGImageGetWidth(t), double(tileH) / CGImageGetHeight(t)));
      auto sized = t;
      if (k < 1) {
        int tw = std::max(1, int(CGImageGetWidth(t) * k)), th = std::max(1, int(CGImageGetHeight(t) * k));
        auto sctx = rgbaContext(tw, th);
        CGContextDrawImage(sctx, CGRectMake(0, 0, tw, th), t);
        sized = CGBitmapContextCreateImage(sctx);
        CGContextRelease(sctx);
      }
      drawPictureFrame(ctx, CGPointMake(x + tileW / 2, y + tileH / 2), sized, border,
                       CGSizeMake(tileW, tileH), Random(file.string()).bounded(-8, 9));
      if (sized != t) CGImageRelease(sized);
      drew = true;
      if ((x += segW + spacing) > size - left - segW) { x = left; y += segH + spacing; }
    }
  }
  auto image = drew ? CGBitmapContextCreateImage(ctx) : nullptr;
  return CGContextRelease(ctx), image;
}
} // namespace preview
