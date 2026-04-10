#pragma once
// Folder previews: which files a folder shows and how they are drawn on its icon.
// The drawing follows KDE 4.14's thumbnail slave, ThumbnailProtocol::thumbForDirectory
// in kde-runtime (kioslave/thumbnail/thumbnail.cpp). The file-type set and the picking
// rules follow KDE's current default thumbnailers. Shared by the folderpreview CLI and
// the Finder runtime (src/finder/preview.cpp).
#include "iconcache.hpp"
#include <QuickLook/QuickLook.h>
#include <crt_externs.h>
#include <dlfcn.h>
#include <dirent.h>
#include <mutex>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <signal.h>
#include <cerrno>
#include <sys/wait.h>
namespace preview {
// Thumbnails keyed by (file, pixel size), reused across the sizes of one preview.
using Thumbs = std::map<std::pair<std::string, int>, CGImageRef>;
inline void release(Thumbs &thumbs) {
  for (auto &[key, t] : thumbs)
    if (t)
      CFRelease(t);
  thumbs.clear();
}
// Deterministic randomness, like KDE 4 seeding qsrand(qHash(filePath)) per file.
struct Random {
  uint64_t state;
  explicit Random(const std::string &seed) : state(1469598103934665603ULL) {
    for (unsigned char c : seed)
      state = (state ^ c) * 1099511628211ULL;
  }
  int bounded(int lo, int hiExclusive) { // like QRandomGenerator::bounded(lo, hi)
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return lo + int((state >> 33) % uint64_t(hiExclusive - lo));
  }
};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
// UTIs by extension, at most limit of them; utiFor retains what it hands out.
struct UtiCache {
  struct Entry { CFStringRef uti; uint64_t used; };
  std::map<std::string, Entry> entries;
  uint64_t clock = 0;
  static constexpr size_t limit = 128;
  UtiCache() = default;
  UtiCache(const UtiCache &) = delete;
  UtiCache &operator=(const UtiCache &) = delete;
  ~UtiCache() { for (auto &entry : entries) if (entry.second.uti) CFRelease(entry.second.uti); }
  CFStringRef get(const std::string &ext) {
    auto it = entries.find(ext);
    if (it != entries.end()) {
      it->second.used = ++clock;
      return it->second.uti;
    }
    CFStringRef uti = nullptr;
    if (ext.size() >= 2)
      if (auto tag = CFStringCreateWithCString(nullptr, ext.c_str() + 1, kCFStringEncodingUTF8)) {
        uti = UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, tag, nullptr);
        CFRelease(tag);
      }
    if (entries.size() >= limit) {
      auto oldest = entries.begin();
      for (auto entry = entries.begin(); entry != entries.end(); ++entry)
        if (entry->second.used < oldest->second.used) oldest = entry;
      if (oldest->second.uti) CFRelease(oldest->second.uti);
      entries.erase(oldest);
    }
    entries.emplace(ext, Entry{uti, ++clock});
    return uti;
  }
};
// A retained UTI, released with the holder. The cache is shared and locked, so
// another thread may evict an entry; thread-local storage would keep the Finder
// runtime from unloading.
struct Uti {
  CFStringRef ref = nullptr;
  Uti(CFStringRef value) : ref(value) {}
  Uti(const Uti &) = delete;
  Uti &operator=(const Uti &) = delete;
  ~Uti() { if (ref) CFRelease(ref); }
};
inline Uti utiFor(const std::string &ext) {
  static UtiCache cache;
  static std::mutex lock;
  std::lock_guard<std::mutex> guard(lock);
  CFStringRef uti = cache.get(ext);
  return Uti(uti ? (CFStringRef)CFRetain(uti) : nullptr);
}
// The file types the preview shows: every thumbnailer KDE enables by default (all of
// them except text). Here: images (incl. raw, HEIF, AVIF, WebP, SVG, EXR, PSD), videos,
// audio cover art, PDF and PostScript, fonts, e-books and OpenDocument files. Text and
// source code are not.
inline bool previewable(const fs::path &file) {
  auto ext = file.extension().string();
  Uti held = utiFor(ext);
  CFStringRef uti = held.ref;
  if (!uti)
    return false;
  bool ok = false;
  for (auto type : {CFSTR("public.image"), CFSTR("public.audiovisual-content"), CFSTR("public.audio"),
                    CFSTR("com.adobe.pdf"), CFSTR("com.adobe.postscript"),
                    CFSTR("com.adobe.encapsulated-postscript"), CFSTR("public.font"),
                    CFSTR("org.idpf.epub-container"), CFSTR("org.oasis-open.opendocument")})
    if (UTTypeConformsTo(uti, type)) {
      ok = true;
      break;
    }
  if (ok && (UTTypeConformsTo(uti, CFSTR("public.text")) || CFStringHasPrefix(uti, CFSTR("dyn."))))
    ok = false;
  if (ok)
    return true;
  // Unregistered video types (e.g. .mkv, .webm without a player installed).
  static const std::set<std::string> videos = {".mkv", ".webm", ".avi", ".flv", ".wmv", ".ogv",
                                               ".mpg", ".mpeg", ".ts", ".m2ts", ".3gp", ".vob"};
  auto lower = ext;
  for (auto &c : lower)
    c = char(tolower(c));
  return videos.count(lower);
}
inline bool isVideo(const fs::path &file) {
  auto ext = file.extension().string();
  Uti uti = utiFor(ext);
  bool movie = uti.ref && UTTypeConformsTo(uti.ref, CFSTR("public.movie"));
  for (auto &c : ext)
    c = char(tolower(c));
  return movie || ext == ".mkv" || ext == ".webm" || ext == ".avi" || ext == ".flv" ||
         ext == ".wmv" || ext == ".ogv" || ext == ".ts" || ext == ".m2ts" || ext == ".vob";
}
inline CGImageRef quickLook(const fs::path &file, int maxPixels) {
  auto u = CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8 *)file.c_str(),
                                                   strlen(file.c_str()), false);
  const void *keys[] = {kQLThumbnailOptionIconModeKey};
  const void *values[] = {kCFBooleanFalse};
  auto options = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                                    &kCFTypeDictionaryValueCallBacks);
  auto image = QLThumbnailImageCreate(nullptr, u, CGSizeMake(maxPixels, maxPixels), options);
  CFRelease(options);
  CFRelease(u);
  return image;
}
#pragma clang diagnostic pop

// Runs argv, returns its stdout (at most 64 MiB); empty on failure.
inline Bytes capture(const std::vector<std::string> &args) {
  if (args.empty()) return {};
  std::vector<char *> argv;
  for (auto &a : args)
    argv.push_back(const_cast<char *>(a.c_str()));
  argv.push_back(nullptr);
  int out[2];
  if (pipe(out))
    return {};
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, out[1], 1);
  posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
  if (out[0] > STDERR_FILENO) posix_spawn_file_actions_addclose(&actions, out[0]);
  if (out[1] > STDERR_FILENO) posix_spawn_file_actions_addclose(&actions, out[1]);
  posix_spawnattr_t attributes;
  posix_spawnattr_init(&attributes);
  posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
  pid_t pid;
  int rc = posix_spawn(&pid, argv[0], &actions, &attributes, argv.data(), *_NSGetEnviron());
  posix_spawnattr_destroy(&attributes);
  posix_spawn_file_actions_destroy(&actions);
  close(out[1]);
  Bytes data;
  if (rc == 0) {
    struct Child {
      pid_t pid; int output;
      ~Child() {
        if (output >= 0) close(output);
        if (pid > 0) {
          kill(pid, SIGKILL);
          while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        }
      }
    } child{pid, out[0]};
    unsigned char buf[65536];
    bool failed = false;
    for (;;) {
      ssize_t n = read(out[0], buf, sizeof buf);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) { failed = n < 0; break; }
      if (size_t(n) > (64u << 20) - data.size()) { failed = true; break; }
      data.insert(data.end(), buf, buf + n);
    }
    if (failed) return {};
    close(child.output); child.output = -1;
    int status = 0;
    pid_t waited;
    do { waited = waitpid(pid, &status, 0); } while (waited < 0 && errno == EINTR);
    child.pid = -1;
    if (waited != pid || !WIFEXITED(status) || WEXITSTATUS(status))
      data.clear();
  } else close(out[0]);
  return data;
}
// mak4-thumbnail (src/thumbnail.c): beside this image, or in an install prefix.
inline std::string thumbnailTool() {
  static const std::string tool = [] {
    Dl_info info{};
    std::vector<std::string> paths;
    if (dladdr((void *)&thumbnailTool, &info) && info.dli_fname)
      paths.push_back((fs::path(info.dli_fname).parent_path() / "mak4-thumbnail").string());
    for (auto prefix : {"/opt/homebrew", "/usr/local"})
      paths.push_back(std::string(prefix) + "/libexec/mak4/build/mak4-thumbnail");
    for (auto &path : paths)
      if (access(path.c_str(), X_OK) == 0)
        return path;
    return std::string();
  }();
  return tool;
}
// Media Quick Look can't open, from the helper's BGRA reply: a video frame
// (e.g. Matroska, WebM), like KDE's ffmpegthumbs, or with cover an attached
// picture (Ogg, Opus, WMA, ...). The helper runs out of process, so a corrupt
// file cannot take its decoder into the caller.
inline CGImageRef mediaThumbnail(const fs::path &file, int maxPixels, bool cover) {
  auto tool = thumbnailTool();
  if (tool.empty())
    return nullptr;
  std::vector<std::string> args{tool};
  if (cover)
    args.push_back("-c");
  args.push_back(file.string());
  args.push_back(std::to_string(maxPixels));
  auto reply = capture(args);
  unsigned w = 0, h = 0;
  int header = 0;
  std::string head(reply.begin(), reply.begin() + std::min<size_t>(reply.size(), 64));
  if (sscanf(head.c_str(), "mak4-thumbnail %u %u\n%n", &w, &h, &header) != 2 || !header || !w || !h ||
      w > 16384 || h > 16384 || reply.size() != size_t(header) + size_t(w) * h * 4)
    return nullptr;
  auto data = CFDataCreate(nullptr, reply.data() + header, CFIndex(size_t(w) * h * 4));
  auto provider = CGDataProviderCreateWithCFData(data);
  CFRelease(data);
  auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGImageRef image = CGImageCreate(w, h, 8, 32, size_t(w) * 4, space,
                                   kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little, provider,
                                   nullptr, false, kCGRenderingIntentDefault);
  CGColorSpaceRelease(space);
  CGDataProviderRelease(provider);
  return image;
}

// True when the file's type conforms to type (e.g. public.image).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
inline bool conformsTo(const fs::path &file, CFStringRef type) {
  Uti uti = utiFor(file.extension().string());
  return uti.ref && UTTypeConformsTo(uti.ref, type);
}
#pragma clang diagnostic pop
inline CGImageRef decodeImage(const unsigned char *data, size_t length, int maxPixels) {
  auto cf = CFDataCreate(nullptr, data, CFIndex(length));
  auto src = CGImageSourceCreateWithData(cf, nullptr);
  CFRelease(cf);
  if (!src)
    return nullptr;
  // A thumbnail no larger than maxPixels, taken from the full image.
  const void *keys[] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceThumbnailMaxPixelSize,
                        kCGImageSourceCreateThumbnailWithTransform};
  int px = maxPixels;
  auto num = CFNumberCreate(nullptr, kCFNumberIntType, &px);
  const void *values[] = {kCFBooleanTrue, num, kCFBooleanTrue};
  auto options = CFDictionaryCreate(nullptr, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
                                    &kCFTypeDictionaryValueCallBacks);
  auto image = CGImageSourceCreateThumbnailAtIndex(src, 0, options);
  CFRelease(options);
  CFRelease(num);
  CFRelease(src);
  return image;
}
// FLAC's PICTURE metadata block (macOS can't read it): the front cover, else the first.
inline CGImageRef flacCover(const fs::path &file, int maxPixels) {
  std::ifstream in(file, std::ios::binary);
  char magic[4];
  if (!in.read(magic, 4) || memcmp(magic, "fLaC", 4))
    return nullptr;
  Bytes best;
  for (bool last = false; !last && in;) {
    unsigned char h[4];
    if (!in.read((char *)h, 4))
      break;
    last = h[0] & 0x80;
    int type = h[0] & 0x7f;
    uint32_t length = uint32_t(h[1]) << 16 | uint32_t(h[2]) << 8 | h[3];
    if (type != 6) {
      in.seekg(length, std::ios::cur);
      continue;
    }
    Bytes block(length);
    if (!in.read((char *)block.data(), length))
      break;
    size_t at = 0;
    auto u32 = [&](uint32_t &v) {
      if (at + 4 > block.size())
        return false;
      v = uint32_t(block[at]) << 24 | uint32_t(block[at + 1]) << 16 | uint32_t(block[at + 2]) << 8 | block[at + 3];
      at += 4;
      return true;
    };
    uint32_t pictureType, n, skip, size;
    if (!u32(pictureType) || !u32(n) || (at += n) > block.size() || !u32(n) || (at += n) > block.size())
      continue; // MIME type, description
    for (int i = 0; i < 4; i++)
      if (!u32(skip))
        continue; // width, height, depth, colours
    if (!u32(size) || at + size > block.size())
      continue;
    if (best.empty() || pictureType == 3)
      best.assign(block.begin() + long(at), block.begin() + long(at + size));
    if (pictureType == 3)
      break;
  }
  return best.empty() ? nullptr : decodeImage(best.data(), best.size(), maxPixels);
}
// Embedded artwork AVFoundation can read (MP3, AAC/M4A, AIFF, WAV ID3...).
inline CGImageRef avfoundationCover(const fs::path &file, int maxPixels) {
  static bool loaded = dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", RTLD_LAZY);
  if (!loaded || !objc_getClass("AVURLAsset"))
    return nullptr;
  void *pool = msg(cls("NSAutoreleasePool"), "new");
  CGImageRef image = nullptr;
  id asset = msg(cls("AVURLAsset"), "URLAssetWithURL:options:", url(file), (id) nullptr);
  id items = asset ? msg(asset, "commonMetadata") : nil;
  for (unsigned long i = 0, n = items ? msg<unsigned long>(items, "count") : 0; i < n && !image; i++) {
    id item = msg(items, "objectAtIndex:", i);
    if (text(msg(item, "commonKey")) != "artwork")
      continue;
    id data = msg(item, "dataValue");
    if (data)
      image = decodeImage(msg<const unsigned char *>(data, "bytes"), msg<unsigned long>(data, "length"), maxPixels);
  }
  msg<void>((id)pool, "drain");
  return image;
}
// Cover art, like KDE's audiothumbnail: a file without one has no thumbnail (Quick
// Look would answer with a generic note instead).
inline CGImageRef audioCover(const fs::path &file, int maxPixels) {
  auto ext = file.extension().string();
  for (auto &c : ext)
    c = char(tolower(c));
  if (ext == ".flac")
    return flacCover(file, maxPixels);
  if (auto image = avfoundationCover(file, maxPixels))
    return image;
  if (ext == ".mp3" || ext == ".m4a" || ext == ".aac" || ext == ".aiff" || ext == ".aif" || ext == ".wav")
    return nullptr; // AVFoundation reads these fully
  return mediaThumbnail(file, maxPixels, true);
}
// The file's ordinary icon (IconServices, so themed icons apply): the fallback when
// a folder has fewer than four real pictures.
inline CGImageRef typeIcon(const fs::path &file, int pixels) {
  void *pool = msg(cls("NSAutoreleasePool"), "new");
  CGImageRef cg = nullptr;
  id icon = msg(msg(cls("ISIcon"), "alloc"), "initWithURL:", url(file));
  if (icon) {
    double scale = pixels >= 32 ? 2 : 1;
    id d = msg(msg(cls("ISImageDescriptor"), "alloc"), "initWithSize:scale:",
               CGSizeMake(pixels / scale, pixels / scale), scale);
    id im = msg(icon, "imageForDescriptor:", d);
    if (!im || msg<bool>(im, "placeholder"))
      im = msg(icon, "generateImageWithDescriptor:", d);
    if (im && (cg = msg<CGImageRef>(im, "CGImage")))
      CGImageRetain(cg);
    msg<void>(d, "release");
    msg<void>(icon, "release");
  }
  msg<void>((id)pool, "drain");
  return cg;
}

// Thumbnails are kept on disk like KDE's ~/.cache/thumbnails pools (128, 256, 512,
// 1024 px), as PNGs in ~/Library/Caches/mak4/thumbnails/SIZE/, stamped with the
// source's mtime. An empty file records that no thumbnail could be made.
inline int pool(int pixels) {
  for (int p : {128, 256, 512})
    if (pixels <= p)
      return p;
  return 1024;
}
inline fs::path cacheFile(const fs::path &file, int size) {
  static const fs::path root = fs::path(getenv("HOME") ? getenv("HOME") : "/tmp") /
                               "Library/Caches/mak4/thumbnails/v2"; // v2: audio = cover art only
  auto key = file.string();
  return root / std::to_string(size) / (hash(Bytes(key.begin(), key.end())).substr(0, 32) + ".png");
}
inline void store(const fs::path &cached, CGImageRef image, const struct stat &source) {
  std::error_code ec;
  fs::create_directories(cached.parent_path(), ec);
  auto tmp = cached.string() + "." + std::to_string(getpid()) + "." +
             std::to_string((uintptr_t)pthread_self());
  if (image) {
    auto u = CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8 *)tmp.c_str(), tmp.size(), false);
    auto dest = CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, nullptr);
    CFRelease(u);
    if (!dest)
      return;
    CGImageDestinationAddImage(dest, image, nullptr);
    bool ok = CGImageDestinationFinalize(dest);
    CFRelease(dest);
    if (!ok)
      return void(unlink(tmp.c_str()));
  } else if (int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600); fd >= 0)
    close(fd);
  else
    return;
  struct timespec times[2] = {source.st_mtimespec, source.st_mtimespec};
  utimensat(AT_FDCWD, tmp.c_str(), times, 0);
  rename(tmp.c_str(), cached.c_str());
}
// A thumbnail of file fitting size x size (a cache pool size), or nullptr.
inline CGImageRef thumbnail(const fs::path &file, int size) {
  struct stat src{}, hit{};
  if (stat(file.c_str(), &src))
    return nullptr;
  auto cached = cacheFile(file, size);
  if (stat(cached.c_str(), &hit) == 0 && hit.st_mtimespec.tv_sec == src.st_mtimespec.tv_sec &&
      hit.st_mtimespec.tv_nsec == src.st_mtimespec.tv_nsec) {
    if (hit.st_size == 0)
      return nullptr;
    if (auto image = loadImage(cached))
      return image;
  }
  CGImageRef image = nullptr;
  if (conformsTo(file, CFSTR("public.audio")) && !conformsTo(file, CFSTR("public.movie")))
    image = audioCover(file, size);
  else {
    // ImageIO decodes images directly (faster than Quick Look, and it reads raw
    // formats); Quick Look covers the rest, then mak4-thumbnail for videos it cannot open.
    if (conformsTo(file, CFSTR("public.image"))) {
      auto source = CGImageSourceCreateWithURL((CFURLRef)url(file), nullptr);
      if (source) {
        auto limit = CFNumberCreate(nullptr, kCFNumberIntType, &size);
        const void *keys[] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceThumbnailMaxPixelSize,
                              kCGImageSourceCreateThumbnailWithTransform};
        const void *values[] = {kCFBooleanTrue, limit, kCFBooleanTrue};
        auto options = CFDictionaryCreate(nullptr, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        image = CGImageSourceCreateThumbnailAtIndex(source, 0, options);
        CFRelease(options); CFRelease(limit); CFRelease(source);
      }
    }
    if (!image) image = quickLook(file, size);
    if (!image && isVideo(file))
      image = mediaThumbnail(file, size, false);
  }
  store(cached, image, src);
  return image;
}
inline CGImageRef thumbnailOrNull(const fs::path &file, int size) noexcept {
  try {
    return thumbnail(file, size);
  } catch (...) {
    return nullptr;
  }
}

// Opaque if all four corner pixels are opaque (KDE isOpaque).
inline bool opaque(CGImageRef image) {
  auto alpha = CGImageGetAlphaInfo(image);
  if (alpha == kCGImageAlphaNone || alpha == kCGImageAlphaNoneSkipFirst || alpha == kCGImageAlphaNoneSkipLast)
    return true;
  auto px = imagePixels(image);
  size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
  auto a = [&](size_t x, size_t y) { return px[(y * w + x) * 4 + 3]; };
  return a(0, 0) == 255 && a(w - 1, 0) == 255 && a(0, h - 1) == 255 && a(w - 1, h - 1) == 255;
}
// KDE 4 drawPictureFrame: scale the image (only down) to its aspect-fit in the
// segment, the frame going around it; rotate, white rounded frame for opaque images,
// and a black 50% shadow blurred by max(border, 1).
// Coordinates here are top-left based; ctx is flipped to match.
inline void drawPictureFrame(CGContextRef ctx, CGPoint centre, CGImageRef image, int border,
                      CGSize target, int angle) {
  double w = CGImageGetWidth(image), h = CGImageGetHeight(image);
  // targetSize is the image scaled KeepAspectRatio into the segment; KDE 4 only shrinks.
  double scaling = std::min({1.0, target.width / w, target.height / h});
  double frame = border / scaling; // in image units
  double fw = w + 2 * frame, fh = h + 2 * frame;
  int radius = std::max(border, 1);
  CGContextSaveGState(ctx);
  CGContextTranslateCTM(ctx, centre.x, centre.y);
  CGContextRotateCTM(ctx, angle * M_PI / 180);
  CGContextScaleCTM(ctx, scaling, scaling);
  CGContextTranslateCTM(ctx, -fw / 2, -fh / 2);
  // KDE draws the blurred shadow radius/2 above-left of a canvas padded by
  // radius, i.e. offset +radius/2 right and down from the picture.
  auto black = CGColorCreateSRGB(0, 0, 0, 0.5);
  CGContextSetShadowWithColor(ctx, CGSizeMake(radius / 2.0, radius / 2.0), radius, black);
  CGColorRelease(black);
  CGContextBeginTransparencyLayer(ctx, nullptr);
  CGRect frameRect = CGRectMake(0, 0, fw, fh);
  if (opaque(image)) {
    auto white = CGColorCreateSRGB(1, 1, 1, 1);
    CGContextSetFillColorWithColor(ctx, white);
    CGColorRelease(white);
    auto path = CGPathCreateWithRoundedRect(frameRect, frame / 2, frame / 2, nullptr);
    CGContextAddPath(ctx, path);
    CGContextFillPath(ctx);
    CGPathRelease(path);
  }
  // ctx is flipped (y down); draw the image upright.
  CGContextSaveGState(ctx);
  CGContextTranslateCTM(ctx, frame, frame + h);
  CGContextScaleCTM(ctx, 1, -1);
  CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), image);
  CGContextRestoreGState(ctx);
  CGContextEndTransparencyLayer(ctx);
  CGContextRestoreGState(ctx);
}

struct Pick {
  std::vector<fs::path> files; // thumbnails followed by ordinary-icon filler tiles
  size_t real = 0;             // files[0, real) have thumbnails; the rest are icons
  fs::path dir;                // directory the files came from (VIDEO_TS propagation)
};
// Directory order like QDir::Files: hidden files skipped, symlinks and empty files
// skipped, no size limit. Files whose thumbnail fails are passed over until four
// pictures are found; at most 500 entries are examined. Thumbnails are made at the
// 128 px pool (and cached), so later renders are cheap.
inline Pick choose(const fs::path &dir, int depth = 0) {
  Pick pick{{}, 0, dir};
  std::vector<fs::path> others;

  DIR *d = opendir(dir.c_str());
  if (!d)
    return pick;
  int iterations = 0;
  std::vector<fs::path> subdirs;
  while (auto *e = readdir(d)) {
    std::string name = e->d_name;
    if (name.empty() || name[0] == '.' || name == "Icon\r")
      continue;
    fs::path p = dir / name;
    if (e->d_type == DT_DIR) {
      subdirs.push_back(p);
      continue;
    }
    struct stat st{};
    if (e->d_type == DT_LNK)
      continue;
    if (stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
      continue;
    if (++iterations > 500)
      break;
    if (st.st_size == 0)
      continue;
    auto t = previewable(p) ? thumbnailOrNull(p, 128) : nullptr;
    if (!t) {
      if (others.size() < 4) others.push_back(p);
      continue;
    }
    CGImageRelease(t);
    pick.files.push_back(p);
    if (pick.files.size() == 4)
      break;
  }
  closedir(d);
  // KDE propagates into PropagationDirectories (default VIDEO_TS) when empty.
  if (pick.files.empty() && depth < 2)
    for (auto &s : subdirs)
      if (s.filename() == "VIDEO_TS") {
        auto inner = choose(s, depth + 1);
        if (inner.real)
          return inner;
      }
  pick.real = pick.files.size(); // files[0, real) have thumbnails
  // The first other files fill the remaining tiles with their ordinary icons. KDE
  // shows fewer than four pictures (or none).
  for (auto &o : others) {
    if (pick.files.size() >= 4)
      break;
    pick.files.push_back(o);
  }
  return pick;
}

// One representation of the preview at size x size pixels, or nullptr when KDE
// would show no preview (segments under 5 px or no thumbnails).
// folder is the folder's own icon drawn at size x size (KDE: the current folder icon).
inline CGImageRef renderPreview(const Pick &pick, CGImageRef folder, int size, Thumbs &thumbs) {
  const int tiles = 2, spacing = 1;
  int width = size, height = size;
  int top = height * 30 / 100, bottom = height / 6, left = width / 13, right = left;
  int border = int(std::lround(width / 85.0)); // KDE 4 frameWidth
  int segW = (width - left - right + spacing) / tiles - spacing;
  int segH = (height - top - bottom + spacing) / tiles - spacing;
  auto cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  auto ctx = CGBitmapContextCreate(nullptr, width, height, 8, 0, cs, kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(cs);
  CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
  CGContextDrawImage(ctx, CGRectMake(0, 0, width, height), folder);
  bool drew = false;
  if (segW >= 5 && segH >= 5 && !pick.files.empty()) {
    // Flip to top-left coordinates like Qt.
    CGContextTranslateCTM(ctx, 0, height);
    CGContextScaleCTM(ctx, 1, -1);
    bool one = pick.files.size() == 1;
    int tileW = one ? width - left - right : segW, tileH = one ? height - top - bottom : segH;
    int x = left, y = top;
    // KDE createSubThumbnail: the smallest cache pool (128/256/512/1024) covering the segment.
    int thumbSize = pool(std::max(tileW, tileH));
    for (size_t i = 0; i < pick.files.size(); i++) {
      auto &file = pick.files[i];
      bool icon = i >= pick.real;
      auto key = std::make_pair((icon ? "icon:" : "") + file.string(), thumbSize);
      if (!thumbs.count(key))
        thumbs[key] = icon ? typeIcon(file, thumbSize) : thumbnailOrNull(file, thumbSize);
      auto t = thumbs[key];
      if (!t)
        continue;
      // KDE scaleDownImage: fit within the segment, never enlarge.
      double k = std::min(1.0, std::min(double(tileW) / CGImageGetWidth(t),
                                         double(tileH) / CGImageGetHeight(t)));
      auto sized = t;
      if (k < 1) {
        int tw = std::max(1, int(CGImageGetWidth(t) * k)), th = std::max(1, int(CGImageGetHeight(t) * k));
        auto scs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        auto sctx = CGBitmapContextCreate(nullptr, tw, th, 8, 0, scs, kCGImageAlphaPremultipliedLast);
        CGColorSpaceRelease(scs);
        CGContextSetInterpolationQuality(sctx, kCGInterpolationHigh);
        CGContextDrawImage(sctx, CGRectMake(0, 0, tw, th), t);
        sized = CGBitmapContextCreateImage(sctx);
        CGContextRelease(sctx);
      }
      // Per-file tilt, seeded by the file's path (KDE seeds one generator per folder).
      drawPictureFrame(ctx, CGPointMake(x + tileW / 2, y + tileH / 2), sized, border,
                       CGSizeMake(tileW, tileH), Random(file.string()).bounded(-8, 9));
      if (sized != t)
        CGImageRelease(sized);
      drew = true;
      x += segW + spacing;
      if (x > width - right - segW) {
        x = left;
        y += segH + spacing;
      }
    }
  }
  auto image = drew ? CGBitmapContextCreateImage(ctx) : nullptr;
  CGContextRelease(ctx);
  return image;
}
} // namespace preview
