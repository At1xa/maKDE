// KDE Dolphin-style folder previews for Finder: up to four file thumbnails drawn
// on the folder's icon, applied as the folder's custom icon. Dolphin only enables
// the directorythumbnail plugin; the drawing follows KDE 4.14's thumbnail slave,
// ThumbnailProtocol::thumbForDirectory in kde-runtime (kioslave/thumbnail/thumbnail.cpp).
#include "fit.hpp"
#include "preview.hpp"
#include <CoreServices/CoreServices.h>
#include <sys/xattr.h>
using namespace preview;
static const char *markerName = "local.poc.folderpreview";
static const int algorithmVersion = 3; // 3: one algorithm (KDE 4 frames, per-file tilt)
// Representation sizes in pixels for the custom icon (16 pt to 512 pt @2x).
static const int repSizes[] = {16, 32, 64, 128, 256, 512, 1024};

std::string marker(const fs::path &dir) {
  char buf[4096];
  auto n = getxattr(dir.c_str(), markerName, buf, sizeof buf - 1, 0, 0);
  return n > 0 ? std::string(buf, size_t(n)) : "";
}
std::string field(const std::string &text, const std::string &key) {
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);)
    if (line.rfind(key + "=", 0) == 0)
      return line.substr(key.size() + 1);
  return "";
}
bool hasCustomIcon(const fs::path &dir) { return fs::exists(dir / "Icon\r"); }

// The folder's own (themed) icon, as KDE uses QIcon::fromTheme(item.iconName()).
// Once our preview is set the folder resolves to a custom icon, so the
// underlying icon is remembered in the marker.
std::string baseTarget(const fs::path &dir) {
  auto saved = field(marker(dir), "base");
  if (!saved.empty())
    return saved;
  id icon = newIcon(url(dir), "initWithURL:");
  std::string kind = object_getClassName(icon), result = "folder";
  if (kind == "ISTypeIcon" && msg<bool>(icon, "respondsToSelector:", sel_registerName("type")))
    result = "type:" + text(msg(icon, "type"));
  msg<void>(icon, "release");
  return result;
}
CGImageRef iconImage(const std::string &target, int pixels) {
  id icon = targetIcon(target);
  double scale = pixels >= 32 ? 2 : 1;
  id d = descriptor(int(pixels / scale), scale);
  id im = msg(icon, "imageForDescriptor:", d);
  if (!im || msg<bool>(im, "placeholder"))
    im = msg(icon, "generateImageWithDescriptor:", d);
  CGImageRef cg = im ? msg<CGImageRef>(im, "CGImage") : nullptr;
  need(cg, "Cannot render base icon " + target);
  CGImageRetain(cg);
  msg<void>(d, "release");
  msg<void>(icon, "release");
  return cg;
}

// Identifies what a preview shows, to skip folders whose preview is current.
std::string signature(const Pick &pick, const std::string &base) {
  std::ostringstream s;
  s << "v" << algorithmVersion << ' ' << base << ' ' << pick.dir.string();
  for (auto &f : pick.files) {
    struct stat st{};
    stat(f.c_str(), &st);
    s << '\n' << f.filename().string() << ' ' << st.st_size << ' ' << st.st_mtimespec.tv_sec;
  }
  auto text = s.str();
  return hash(Bytes(text.begin(), text.end()));
}

id previewImage(const Pick &pick, const std::string &base, std::vector<CGImageRef> &reps) {
  Thumbs thumbs;
  for (int size : repSizes) {
    auto folder = iconImage(base, size);
    if (auto r = renderPreview(pick, folder, size, thumbs))
      reps.push_back(r);
    CGImageRelease(folder);
  }
  release(thumbs);
  if (reps.empty())
    return nullptr;
  id image = msg(msg(cls("NSImage"), "alloc"), "initWithSize:", CGSizeMake(512, 512));
  for (auto r : reps) {
    id rep = msg(msg(cls("NSBitmapImageRep"), "alloc"), "initWithCGImage:", r);
    // Point size: 1024 px is 512 pt @2x; smaller reps are 1x.
    double points = CGImageGetWidth(r) == 1024 ? 512 : CGImageGetWidth(r);
    msg<void>(rep, "setSize:", CGSizeMake(points, points));
    msg<void>(image, "addRepresentation:", rep);
    msg<void>(rep, "release");
  }
  return image;
}

enum class Result { set, unchanged, empty, skipped, cleared };
Result apply(const fs::path &dir, bool force) {
  auto mark = marker(dir);
  if (mark.empty() && hasCustomIcon(dir))
    return Result::skipped; // the user's own custom icon
  auto base = baseTarget(dir);
  auto pick = choose(dir);
  auto sig = signature(pick, base);
  if (!force && !mark.empty() && field(mark, "sig") == sig)
    return Result::unchanged;
  id ws = msg(cls("NSWorkspace"), "sharedWorkspace");
  std::vector<CGImageRef> reps;
  id image = pick.files.empty() ? nullptr : previewImage(pick, base, reps);
  for (auto r : reps)
    CGImageRelease(r);
  if (!image) {
    // Nothing to preview: drop our icon so the folder shows its normal one.
    if (!mark.empty()) {
      msg<bool>(ws, "setIcon:forFile:options:", (id) nullptr, str(dir.string()), 0UL);
      removexattr(dir.c_str(), markerName, 0);
    }
    return Result::empty;
  }
  need(msg<bool>(ws, "setIcon:forFile:options:", image, str(dir.string()), 0UL),
       "Finder refused the custom icon for " + dir.string());
  msg<void>(image, "release");
  std::string value = "base=" + base + "\nsig=" + sig + "\n";
  need(setxattr(dir.c_str(), markerName, value.data(), value.size(), 0, 0) == 0,
       "Cannot record preview marker on " + dir.string());
  return Result::set;
}
Result clear(const fs::path &dir) {
  if (marker(dir).empty())
    return Result::skipped;
  id ws = msg(cls("NSWorkspace"), "sharedWorkspace");
  msg<bool>(ws, "setIcon:forFile:options:", (id) nullptr, str(dir.string()), 0UL);
  removexattr(dir.c_str(), markerName, 0);
  return Result::cleared;
}

bool isPackage(const fs::path &p) {
  id ws = msg(cls("NSWorkspace"), "sharedWorkspace");
  return msg<bool>(ws, "isFilePackageAtPath:", str(p.string()));
}
// DIR, or with recursive every non-hidden, non-package subfolder. Folders in git
// work trees are skipped unless includeGit: the Icon\r file would show up there.
std::vector<fs::path> folders(const fs::path &root, bool recursive, bool includeGit) {
  std::vector<fs::path> out;
  auto inGit = [&](const fs::path &p) {
    for (auto q = p; !q.empty() && q != q.parent_path(); q = q.parent_path())
      if (fs::exists(q / ".git"))
        return true;
    return false;
  };
  if (!includeGit && inGit(root))
    return out;
  out.push_back(root);
  if (!recursive)
    return out;
  std::error_code ec;
  fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
  for (; it != end; it.increment(ec)) {
    if (ec)
      break;
    auto &p = it->path();
    if (!it->is_directory(ec) || it->is_symlink(ec))
      continue;
    auto name = p.filename().string();
    if (name.empty() || name[0] == '.' || isPackage(p) || (!includeGit && fs::exists(p / ".git"))) {
      it.disable_recursion_pending();
      continue;
    }
    out.push_back(p);
  }
  return out;
}

// watch: keep previews current. FSEvents reports folders whose contents changed;
// each is re-evaluated (unchanged signatures, including our own Icon\r writes,
// are no-ops).
struct WatchContext {
  std::vector<fs::path> roots;
  bool includeGit;
};
bool eligible(const fs::path &dir, const WatchContext &w) {
  bool under = false;
  for (auto &r : w.roots) {
    auto rel = dir.lexically_relative(r);
    if (!rel.empty() && *rel.begin() != "..") {
      under = true;
      for (const auto &part : rel)
        if (part != "." && !part.string().empty() && part.string()[0] == '.')
          return false;
    }
  }
  if (!under || !fs::is_directory(dir) || isPackage(dir))
    return false;
  if (!w.includeGit)
    for (auto q = dir; !q.empty() && q != q.parent_path(); q = q.parent_path())
      if (fs::exists(q / ".git"))
        return false;
  return true;
}
void onEvents(ConstFSEventStreamRef, void *info, size_t count, void *paths,
              const FSEventStreamEventFlags *, const FSEventStreamEventId *) {
  auto &w = *static_cast<WatchContext *>(info);
  auto list = static_cast<char **>(paths);
  std::set<fs::path> dirs;
  for (size_t i = 0; i < count; i++)
    dirs.insert(fs::path(list[i]).lexically_normal());
  for (auto dir : dirs) {
    if (dir.filename().empty())
      dir = dir.parent_path();
    if (!eligible(dir, w))
      continue;
    try {
      id pool = msg(cls("NSAutoreleasePool"), "new");
      auto r = apply(dir, false);
      if (r == Result::set)
        std::cout << "preview " << dir.string() << std::endl;
      msg<void>(pool, "drain");
    } catch (const std::exception &e) {
      std::cerr << "folderpreview: " << dir.string() << ": " << e.what() << std::endl;
    }
  }
}
void watch(const WatchContext &w) {
  auto paths = CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks);
  for (auto &r : w.roots) {
    auto s = CFStringCreateWithCString(nullptr, r.c_str(), kCFStringEncodingUTF8);
    CFArrayAppendValue(paths, s);
    CFRelease(s);
  }
  FSEventStreamContext context{0, (void *)&w, nullptr, nullptr, nullptr};
  auto stream = FSEventStreamCreate(nullptr, onEvents, &context, paths, kFSEventStreamEventIdSinceNow,
                                    2.0, kFSEventStreamCreateFlagNone);
  CFRelease(paths);
  need(stream, "Cannot watch folders");
  auto queue = dispatch_queue_create("folderpreview", DISPATCH_QUEUE_SERIAL);
  FSEventStreamSetDispatchQueue(stream, queue);
  need(FSEventStreamStart(stream), "Cannot start folder watch");
  std::cout << "Watching " << w.roots.size() << " folder tree(s); Ctrl-C to stop." << std::endl;
  dispatch_main();
}

void writePng(CGImageRef image, const fs::path &output) {
  auto dest = CGImageDestinationCreateWithURL((CFURLRef)url(output), CFSTR("public.png"), 1, nullptr);
  need(dest, "Cannot create PNG output");
  CGImageDestinationAddImage(dest, image, nullptr);
  need(CGImageDestinationFinalize(dest), "PNG export failed");
  CFRelease(dest);
}

int main(int argc, char **argv) {
  return runCli("folderpreview", [&] {
    std::string command = argc > 1 ? argv[1] : "";
    bool recursive = false, includeGit = false, force = false;
    int renderSize = 512;
    std::vector<fs::path> dirs;
    for (int i = 2; i < argc; i++) {
      std::string a = argv[i];
      if (a == "--recursive" || a == "-r")
        recursive = true;
      else if (a == "--include-git")
        includeGit = true;
      else if (a == "--force")
        force = true;
      else if (a == "--size" && i + 1 < argc)
        renderSize = std::stoi(argv[++i]);
      else
        dirs.push_back(fs::exists(a) ? fs::canonical(a) : fs::absolute(a).lexically_normal());
    }
    if (command == "render" && dirs.size() == 2) {
      // render DIR OUTPUT.png: a 512 px preview without changing anything.
      auto pick = choose(dirs[0]);
      Thumbs thumbs;
      auto folder = iconImage(baseTarget(dirs[0]), renderSize);
      auto image = renderPreview(pick, folder, renderSize, thumbs);
      CGImageRelease(folder);
      release(thumbs);
      need(image, "No previewable files in " + dirs[0].string());
      writePng(image, dirs[1]);
      CGImageRelease(image);
      std::cout << "Rendered " << pick.files.size() << "-file preview: " << dirs[1] << "\n";
      return;
    }
    if (command == "watch" && !dirs.empty()) {
      for (auto &d : dirs)
        need(fs::is_directory(d), "Not a folder: " + d.string());
      static WatchContext context{dirs, includeGit};
      watch(context);
    }
    need((command == "set" || command == "clear") && !dirs.empty(),
         "Usage: folderpreview-core set|clear [--recursive] [--include-git] [--force] DIR... | "
         "render [--size PX] DIR OUTPUT.png | watch [--include-git] DIR...");
    std::map<Result, size_t> counts;
    for (auto &root : dirs) {
      need(fs::is_directory(root), "Not a folder: " + root.string());
      for (auto &dir : folders(root, recursive, includeGit)) {
        try {
          auto r = command == "set" ? apply(dir, force) : clear(dir);
          counts[r]++;
          if (r == Result::set || r == Result::cleared)
            std::cout << (r == Result::set ? "preview " : "cleared ") << dir.string() << "\n";
        } catch (const std::exception &e) {
          std::cerr << "folderpreview: " << dir.string() << ": " << e.what() << "\n";
        }
      }
    }
    std::cout << counts[Result::set] << " set, " << counts[Result::unchanged] << " unchanged, "
              << counts[Result::empty] << " without previewable files, " << counts[Result::cleared]
              << " cleared, " << counts[Result::skipped] << " skipped (own custom icon or not ours)\n";
  });
}
