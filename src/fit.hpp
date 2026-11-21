// Measured fitting shared by appicon (--size match) and foldericon.
#pragma once
#include "iconcache.hpp"
#include <climits>
#include <cstdio>
#include <cstring>
#include "asset-path.h"
// Pixels at or above half opacity count as the artwork body; this excludes soft
// drop shadows. The same rule measures Apple's bitmaps and the replacement source.
inline const int bodyAlpha = 128;
struct Source {
  fs::path path;
  CGImageRef image;
  CGRect body;
};
inline Source decode(const fs::path &p) {
  auto cg = loadImage(p);
  auto r = imageBounds(cg, bodyAlpha);
  need(!CGRectIsNull(r), "Image has no visible artwork: " + p.string());
  return {p, cg, r};
}
// IMAGE may be one file or a directory of sizes of the same artwork (an iconset).
inline std::vector<Source> sources(const fs::path &input) {
  std::vector<Source> result;
  if (fs::is_directory(input)) {
    std::set<fs::path> files;
    for (auto &e : fs::directory_iterator(input)) {
      auto ext = e.path().extension().string();
      std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
      if (e.is_regular_file() && (ext == ".png" || ext == ".tif" || ext == ".tiff" ||
                                  ext == ".webp" || ext == ".jpg" || ext == ".jpeg"))
        files.insert(e.path());
    }
    for (auto &f : files)
      result.push_back(decode(f));
  } else
    result.push_back(decode(input));
  need(!result.empty(), "No images found in " + input.string());
  return result;
}
inline CGRect region(const Source &s, bool useBody) {
  return useBody ? s.body : CGRectMake(0, 0, CGImageGetWidth(s.image), CGImageGetHeight(s.image));
}
// Aspect-preserving scale that fits a source region into a destination size.
inline double fitScale(CGRect src, CGSize want) {
  return std::min(want.width / src.size.width, want.height / src.size.height);
}
// Prefer the rendition needing the least downscaling (scale closest to 1 from
// below), so hand-hinted small renditions are used at their own sizes and
// nothing is upscaled when a larger rendition exists.
inline const Source &pick(const std::vector<Source> &all, CGSize want, bool useBody) {
  const Source *best = nullptr, *largest = nullptr;
  for (auto &s : all) {
    double k = fitScale(region(s, useBody), want);
    if (!largest || k < fitScale(region(*largest, useBody), want))
      largest = &s;
    if (k <= 1 && (!best || k > fitScale(region(*best, useBody), want)))
      best = &s;
  }
  return best ? *best : *largest;
}
struct Plan {
  Bytes pixels;
  CGRect reference, placed;
  fs::path source;
};
// match: fit the source body inside Apple's measured body for this exact bitmap,
// preserving aspect ratio and centring it. canvas: fit the whole source canvas.
inline Plan fitRepaint(const Bytes &old, const std::vector<Source> &all, bool match) {
  auto c = canvas(old);
  CGRect reference = match ? cacheBounds(old, bodyAlpha) : CGRectMake(0, 0, c.width, c.height);
  need(!CGRectIsNull(reference), "Original cache bitmap has no visible artwork");
  auto &s = pick(all, reference.size, match);
  CGRect src = region(s, match);
  double ratio = fitScale(src, reference.size);
  // Whole-pixel placement keeps 1:1 hand-hinted renditions crisp; centring is
  // therefore exact to within half a pixel.
  CGRect placed = CGRectMake(
      std::round(reference.origin.x + (reference.size.width - src.size.width * ratio) / 2),
      std::round(reference.origin.y + (reference.size.height - src.size.height * ratio) / 2),
      src.size.width * ratio, src.size.height * ratio);
  // Rectangles use a top-left origin; the drawing context uses bottom-left.
  double imageW = CGImageGetWidth(s.image) * ratio, imageH = CGImageGetHeight(s.image) * ratio;
  double x = placed.origin.x - src.origin.x * ratio;
  double top = placed.origin.y - src.origin.y * ratio;
  CGContextDrawImage(c.context, CGRectMake(x, c.height - top - imageH, imageW, imageH), s.image);
  CGContextRelease(c.context);
  return {std::move(c.bytes), reference, placed, s.path};
}
// Targets for measured themeing (stored as line 3 of BACKUP/fit.txt):
//   folder     the generic folder icon used by every plain folder
//   type:UTI   a type icon, e.g. type:com.apple.home-folder or type:com.apple.trash-full
//   app:PATH   an application bundle
//   PATH       whatever icon IconServices resolves for that path, e.g. / (Macintosh HD)
inline fs::path applicationPath(const std::string &arg) {
  fs::path p = arg;
  if (!fs::exists(p)) {
    id found = msg(msg(cls("NSWorkspace"), "sharedWorkspace"),
                   "URLForApplicationWithBundleIdentifier:", str(arg));
    need(found, "Application not found. Supply a .app path or bundle identifier.");
    p = text(msg(found, "path"));
  }
  p = fs::canonical(p);
  need(p.extension() == ".app" && fs::exists(p / "Contents/Info.plist"), "Not a .app bundle");
  return p;
}
inline id newIcon(id url_or_type, const char *init) {
  return msg(msg(cls("ISIcon"), "alloc"), init, url_or_type);
}
// Confirm that an ordinary directory resolves to the same icon as public.folder
// on this macOS release, so the cache entries changed are the ones folders use.
// The probe name has no dot: "a.b" folders resolve to a per-extension ISTagIcon.
inline void checkGenericFolder(id icon) {
  char tmp[] = "/tmp/foldericon-probe-XXXXXX";
  need(mkdtemp(tmp), "Cannot create probe directory");
  id probe = newIcon(url(tmp), "initWithURL:");
  std::string a = text(msg(icon, "digest")), b = probe ? text(msg(probe, "digest")) : "";
  rmdir(tmp);
  need(!a.empty() && a == b, "A plain folder does not use the generic public.folder icon on "
                             "this macOS release (" +
                                 std::string(probe ? object_getClassName(probe) : "nil") +
                                 "); refusing to continue.");
  msg<void>(probe, "release");
}
// Returns a retained ISIcon for a target.
inline id targetIcon(const std::string &target) {
  id icon;
  if (target == "folder") {
    icon = newIcon(str("public.folder"), "initWithType:");
    supports(icon, "digest");
    checkGenericFolder(icon);
  } else if (target.rfind("type:", 0) == 0) {
    icon = newIcon(str(target.substr(5)), "initWithType:");
  } else if (target.rfind("app:", 0) == 0) {
    icon = newIcon(url(applicationPath(target.substr(4))), "initWithURL:");
  } else {
    need(fs::exists(target), "Target not found: " + target);
    icon = newIcon(url(target), "initWithURL:");
    std::string kind = object_getClassName(icon);
    need(kind != "ISGenericFolderIcon",
         target + " uses the generic folder icon; use the folder target instead.");
  }
  supports(icon, "digest");
  return icon;
}
// Digest of TARGET without warming or creating temporary directories, or "" if
// the target is absent on disk.
inline std::string targetDigest(const std::string &target) {
  id icon = nil;
  if (target == "folder") {
    icon = newIcon(str("public.folder"), "initWithType:");
  } else if (target.rfind("type:", 0) == 0) {
    icon = newIcon(str(target.substr(5)), "initWithType:");
  } else if (target.rfind("app:", 0) == 0) {
    std::string arg = target.substr(4);
    if (!fs::exists(arg)) {
      id found = msg(msg(cls("NSWorkspace"), "sharedWorkspace"),
                     "URLForApplicationWithBundleIdentifier:", str(arg));
      if (!found)
        return "";
      arg = text(msg(found, "path"));
    }
    if (!fs::exists(arg))
      return "";
    fs::path p = fs::canonical(arg);
    if (p.extension() != ".app" || !fs::exists(p / "Contents/Info.plist"))
      return "";
    icon = newIcon(url(p), "initWithURL:");
  } else {
    if (!fs::exists(target))
      return "";
    icon = newIcon(url(target), "initWithURL:");
  }
  supports(icon, "digest");
  std::string dig = text(msg(icon, "digest"));
  msg<void>(icon, "release");
  return dig;
}
inline std::set<std::string> targetCacheNames(const std::string &target, bool warm,
                                              const CacheIndex *index = nullptr) {
  if (!warm && index) {
    std::string dig = targetDigest(target);
    if (dig.empty())
      return {};
    auto it = index->find(dig);
    return it != index->end() ? it->second : std::set<std::string>{};
  }
  id icon = targetIcon(target);
  // Finder draws with the normal background style; NSWorkspace iconForFile: uses 1.
  auto result = cacheNames(icon, warm, {0, 1});
  msg<void>(icon, "release");
  return result;
}
struct FitInfo {
  std::string fit, image, target;
};
inline FitInfo readFit(const fs::path &dir) {
  std::ifstream meta(dir / "fit.txt");
  FitInfo f;
  need(bool(std::getline(meta, f.fit)) && bool(std::getline(meta, f.image)),
       "Missing fit.txt; not a measured-fit backup");
  // Backups made before artwork moved to role directories name assets/oxygen.
  char legacy[PATH_MAX];
  f.image = resolvePath(mak4_asset_path(f.image.c_str(), legacy, sizeof legacy));
  if (!std::getline(meta, f.target) || f.target.empty())
    f.target = "folder"; // backups made before targets existed
  return f;
}
// Plans replacements for the named live bitmaps, then (re)writes the backup with
// them plus any kept entries from an earlier run of the same backup.
inline void writePlan(const fs::path &output, const FitInfo &info,
                      const std::set<std::string> &names, std::map<std::string, std::string> before,
                      std::map<std::string, Bytes> replacements,
                      std::vector<std::string> layoutLines) {
  auto all = sources(info.image);
  size_t planned = 0;
  for (auto &name : names) {
    need(validName(name), "Unexpected cache filename");
    auto p = store / name;
    if (!fs::exists(p))
      continue;
    auto original = read(p);
    before[name] = hash(original);
    auto plan = fitRepaint(original, all, info.fit == "match");
    replacements[name] = std::move(plan.pixels);
    auto h = header(original);
    auto &r = plan.reference, &q = plan.placed;
    std::ostringstream line;
    line << name << '\t' << h.width << '@' << h.scale << '\t' << r.origin.x << ' ' << r.origin.y
         << ' ' << r.size.width << ' ' << r.size.height << '\t' << q.origin.x << ' ' << q.origin.y
         << ' ' << q.size.width << ' ' << q.size.height << '\t' << plan.source.filename().string();
    layoutLines.push_back(line.str());
    planned++;
  }
  for (auto &s : all)
    CGImageRelease(s.image);
  saveBackup(output, before, replacements);
  std::ofstream layout(output / "layout.tsv");
  layout << "# name\tpoints@scale\treference x y w h\tplaced x y w h\tsource\n";
  std::sort(layoutLines.begin(), layoutLines.end());
  for (auto &line : layoutLines)
    layout << line << '\n';
  layout.close();
  need(bool(layout), "Cannot write layout.tsv");
  std::ofstream meta(output / "fit.txt");
  meta << info.fit << "\n" << storePath(info.image) << "\n" << info.target << "\n";
  meta.close();
  need(bool(meta), "Cannot write fit.txt");
  std::cout << "Prepared " << planned << " cache images for " << info.target << " ("
            << before.size() << " in backup)\nFit: " << info.fit
            << (info.fit == "match" ? " (each bitmap's measured Apple body)"
                                    : " (whole source canvas)")
            << "\nBackup: " << output << "\n";
}
inline void prepareFit(const FitInfo &info, const fs::path &output) {
  need(info.fit == "match" || info.fit == "canvas", "Fit must be match or canvas");
  need(!fs::exists(output),
       "Backup directory already exists; restore first or choose a new directory.");
  auto names = targetCacheNames(info.target, true);
  need(!names.empty(), "No icon cache entries resolved for " + info.target);
  writePlan(output, info, names, {}, {}, {});
}
// macOS renders new variants (or regenerates stock ones) on demand from Apple's
// sealed resources. Adds every bitmap of the backup's target that is not
// currently ours, using the same image and fit. Returns false if there are none.
// Without WARM only the variants already cached are looked at; IconServices renders
// nothing, which takes it about two seconds per target after the cache changed.
inline bool updateFit(const fs::path &dir, bool warm = true, const CacheIndex *index = nullptr) {
  auto info = readFit(dir);
  std::map<std::string, std::string> before;
  std::map<std::string, Bytes> replacements;
  std::set<std::string> kept, stale;
  for (auto &r : records(dir)) {
    auto p = store / r.name;
    auto now = fs::exists(p) ? hash(read(p)) : r.after;
    if (now != r.before && now != r.after) {
      // Regenerated with different content: measure it afresh.
      stale.insert(r.name);
      continue;
    }
    before[r.name] = r.before;
    replacements[r.name] = read(dir / "replacement" / r.name);
    need(hash(replacements[r.name]) == r.after, "Backup checksum mismatch: " + r.name);
    kept.insert(r.name);
  }
  std::vector<std::string> layoutLines;
  std::ifstream oldLayout(dir / "layout.tsv");
  for (std::string line; std::getline(oldLayout, line);)
    if (!line.empty() && line[0] != '#' && kept.count(line.substr(0, line.find('\t'))))
      layoutLines.push_back(line);
  // Bitmaps shared with another target that owns them (see forgetNames).
  std::set<std::string> excluded;
  std::ifstream excludes(dir / "exclude.txt");
  for (std::string name; excludes >> name;)
    excluded.insert(name);
  std::set<std::string> names;
  for (auto &name : targetCacheNames(info.target, warm, index))
    if (!kept.count(name) && !excluded.count(name))
      names.insert(name);
  names.insert(stale.begin(), stale.end());
  if (names.empty()) {
    std::cout << "No new variants of " << info.target << "; backup already covers " << kept.size()
              << " cache images.\n";
    return false;
  }
  writePlan(dir, info, names, before, replacements, layoutLines);
  return true;
}
// IconServices stores bitmaps by content, so two targets whose Apple artwork is
// identical at some size share a file. When their replacements differ, only one
// can win: this removes NAMES from a not-yet-applied backup and records them in
// exclude.txt so update does not add them back.
inline void forgetNames(const fs::path &dir, const std::set<std::string> &names) {
  std::map<std::string, std::string> before;
  std::map<std::string, Bytes> replacements;
  for (auto &r : records(dir)) {
    if (names.count(r.name)) {
      auto p = store / r.name;
      need(!fs::exists(p) || hash(read(p)) != r.after,
           "Bitmap is applied from this backup; restore it first: " + r.name);
      continue;
    }
    before[r.name] = r.before;
    replacements[r.name] = read(dir / "replacement" / r.name);
  }
  std::vector<std::string> layoutLines;
  std::ifstream oldLayout(dir / "layout.tsv");
  for (std::string line; std::getline(oldLayout, line);)
    if (!line.empty() && line[0] != '#' && !names.count(line.substr(0, line.find('\t'))))
      layoutLines.push_back(line);
  oldLayout.close();
  for (auto &name : names) {
    fs::remove(dir / "original" / name);
    fs::remove(dir / "replacement" / name);
    fs::remove(dir / "original" / (name + ".gz"));
    fs::remove(dir / "replacement" / (name + ".gz"));
  }
  saveBackup(dir, before, replacements);
  std::ofstream layout(dir / "layout.tsv");
  layout << "# name\tpoints@scale\treference x y w h\tplaced x y w h\tsource\n";
  for (auto &line : layoutLines)
    layout << line << '\n';
  std::ofstream excludes(dir / "exclude.txt", std::ios::app);
  for (auto &name : names)
    excludes << name << '\n';
  need(bool(layout) && bool(excludes), "Cannot rewrite backup");
}
// Alpha mass and alpha-weighted centre of RGBA8 pixels. Unlike a thresholded
// bounding box, both survive resampling of soft or thin artwork.
struct Moments {
  double mass, cx, cy;
};
inline Moments moments(const unsigned char *rgba, int w, int h) {
  Moments m{0, 0, 0};
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      double a = rgba[(size_t(y) * w + x) * 4 + 3];
      m.mass += a;
      m.cx += a * (x + 0.5);
      m.cy += a * (y + 0.5);
    }
  if (m.mass > 0) {
    m.cx /= m.mass;
    m.cy /= m.mass;
  }
  return m;
}
// Two-part size audit for measured backups; never writes.
// 1. Plan: the planned body rectangle (layout.tsv) against the body measured
//    from Apple's original bitmap when the backup was prepared (layout.tsv
//    reference; the bitmap itself is not kept). It fills Apple's body on one axis exactly,
//    stays inside it, and is centred to within the half pixel lost by
//    whole-pixel placement.
// 2. Rendering: the bitmap (live cache, or for check-size the prepared
//    replacement) against the source rendition transformed by the plan. Its
//    alpha-weighted centre must be within 0.5 px and its alpha mass within 5%.
//    Over the 1,750 bitmaps of the Oxygen theme these measured at most 0.22 px
//    and -4.2%/+2.3% (16 px renditions); a thresholded bounding box is not used
//    here because thin or soft artwork crosses the threshold differently after
//    resampling.
inline void verifyFitSize(const fs::path &dir, bool prepared) {
  auto info = readFit(dir);
  need(info.fit == "match", "Size audit applies to measured (match) backups.");
  if (!prepared)
    reportVerify(verify(dir, false));
  struct Planned {
    CGRect rect, apple;
    std::string source;
  };
  std::map<std::string, Planned> planned;
  std::ifstream layout(dir / "layout.tsv");
  for (std::string line; std::getline(layout, line);) {
    if (line.empty() || line[0] == '#')
      continue;
    std::istringstream row(line);
    std::string name, size, source;
    double rx, ry, rw, rh, x, y, w, h;
    if (row >> name >> size >> rx >> ry >> rw >> rh >> x >> y >> w >> h >> source)
      planned[name] = {CGRectMake(x, y, w, h), CGRectMake(rx, ry, rw, rh), source};
  }
  std::map<std::string, Source> sourceCache;
  std::map<std::string, Moments> sourceMoments;
  size_t good = 0, total = 0;
  for (auto &r : records(dir)) {
    auto now = read(prepared ? dir / "replacement" / r.name : store / r.name);
    auto h = header(now);
    int w = int(h.width * h.scale), ht = int(h.height * h.scale);
    need(planned.count(r.name), "No planned layout for " + r.name);
    auto &plan = planned[r.name];
    CGRect a = plan.apple;
    need(!CGRectIsEmpty(a), "No measured Apple body for " + r.name);
    CGRect p = plan.rect;
    double l = p.origin.x - a.origin.x, t = p.origin.y - a.origin.y;
    double rr = CGRectGetMaxX(a) - CGRectGetMaxX(p), bb = CGRectGetMaxY(a) - CGRectGetMaxY(p);
    bool fills = std::abs(p.size.width - a.size.width) < 0.01 ||
                 std::abs(p.size.height - a.size.height) < 0.01;
    bool inside = l >= -0.5 && t >= -0.5 && rr >= -0.5 && bb >= -0.5;
    bool centred = std::abs(l - rr) <= 1.0 && std::abs(t - bb) <= 1.0;
    if (!sourceCache.count(plan.source)) {
      auto s = decode(fs::path(info.image) / plan.source);
      auto pixels = imagePixels(s.image);
      sourceMoments[plan.source] =
          moments(pixels.data(), int(CGImageGetWidth(s.image)), int(CGImageGetHeight(s.image)));
      sourceCache[plan.source] = s;
    }
    auto &s = sourceCache[plan.source];
    auto sm = sourceMoments[plan.source];
    double k = p.size.width / s.body.size.width;
    double ex = p.origin.x + (sm.cx - s.body.origin.x) * k;
    double ey = p.origin.y + (sm.cy - s.body.origin.y) * k;
    auto pixels = cachePixels(now);
    auto m = moments(pixels.data(), w, ht);
    double offset = std::hypot(m.cx - ex, m.cy - ey), mass = m.mass / (sm.mass * k * k);
    bool rendered = offset <= 0.5 && std::abs(mass - 1) <= 0.05;
    bool ok = fills && inside && centred && rendered;
    CGRect b = mak4_image_alpha_bounds(pixels.data(), w, ht, bodyAlpha);
    std::cout << int(h.width) << "pt@" << h.scale << "x " << r.name.substr(0, 8) << ": Apple body ("
              << a.origin.x << "," << a.origin.y << ") " << a.size.width << "x" << a.size.height
              << "; planned (" << p.origin.x << "," << p.origin.y << ") " << p.size.width << "x"
              << p.size.height << (prepared ? "; new body (" : "; live body (") << b.origin.x
              << "," << b.origin.y << ") " << b.size.width << "x" << b.size.height
              << "; centre off " << offset << " px, mass x" << mass << (ok ? " OK" : " FAIL")
              << (fills ? "" : " [does not fill Apple's body]") << (inside ? "" : " [outside]")
              << (centred ? "" : " [off-centre]") << (rendered ? "" : " [rendered off plan]")
              << "\n";
    good += ok;
    total++;
  }
  for (auto &[name, s] : sourceCache)
    CGImageRelease(s.image);
  need(good == total, "Sizing audit failed for " + info.target + ".");
  std::cout << "PASS: all " << total << (prepared ? " prepared " : " live ") << info.target
            << " bitmaps: planned body fills Apple's measured body on one axis, inside and "
               "centred; rendering matches the plan (centre <= 0.5 px, mass within 5%).\n";
}
inline void inspectTarget(const std::string &target) {
  // Resolve like set does: the per-user index is an LRU view that can lose entries.
  for (auto &name : targetCacheNames(target, true)) {
    auto p = store / name;
    std::cout << p.string();
    if (fs::exists(p)) {
      auto b = read(p);
      auto h = header(b);
      auto r = cacheBounds(b, bodyAlpha);
      std::cout << '\t' << h.width << "pt@" << h.scale << "x\tbody " << r.origin.x << ','
                << r.origin.y << ' ' << r.size.width << 'x' << r.size.height;
    }
    std::cout << '\n';
  }
}
