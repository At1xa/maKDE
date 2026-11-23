// Measured fitting shared by appicon (--size match) and foldericon.
#pragma once
#include "iconcache.hpp"
#include <climits>
#include <cstdio>
#include <cstring>
#include "asset-path.h"

inline const int bodyAlpha = 128;
struct Source { fs::path path; CGImageRef image; CGRect body; };
inline Source decode(const fs::path &p) {
  auto cg = loadImage(p);
  auto r = imageBounds(cg, bodyAlpha);
  need(!CGRectIsNull(r), "Image has no visible artwork: " + p.string());
  return {p, cg, r};
}
inline std::vector<Source> sources(const fs::path &input) {
  static const std::set<std::string> exts = {".png", ".tif", ".tiff", ".webp", ".jpg", ".jpeg"};
  std::vector<Source> result;
  if (fs::is_directory(input)) {
    std::set<fs::path> files;
    for (auto &e : fs::directory_iterator(input)) {
      auto ext = e.path().extension().string();
      std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
      if (e.is_regular_file() && exts.count(ext)) files.insert(e.path());
    }
    for (auto &f : files) result.push_back(decode(f));
  } else result.push_back(decode(input));
  return need(!result.empty(), "No images found in " + input.string()), result;
}
inline CGRect region(const Source &s, bool useBody) { return useBody ? s.body : CGRectMake(0, 0, CGImageGetWidth(s.image), CGImageGetHeight(s.image)); }
inline double fitScale(CGRect src, CGSize want) { return std::min(want.width / src.size.width, want.height / src.size.height); }
inline const Source &pick(const std::vector<Source> &all, CGSize want, bool useBody) {
  const Source *best = nullptr, *largest = nullptr;
  for (auto &s : all) {
    double k = fitScale(region(s, useBody), want);
    if (!largest || k < fitScale(region(*largest, useBody), want)) largest = &s;
    if (k <= 1 && (!best || k > fitScale(region(*best, useBody), want))) best = &s;
  }
  return best ? *best : *largest;
}
struct Plan { Bytes pixels; CGRect reference, placed; fs::path source; };
inline Plan fitRepaint(const Bytes &old, const std::vector<Source> &all, bool match) {
  auto c = canvas(old);
  CGRect ref = match ? cacheBounds(old, bodyAlpha) : CGRectMake(0, 0, c.width, c.height);
  need(!CGRectIsNull(ref), "Original cache bitmap has no visible artwork");
  auto &s = pick(all, ref.size, match);
  CGRect src = region(s, match);
  double ratio = fitScale(src, ref.size);
  CGRect placed = CGRectMake(std::round(ref.origin.x + (ref.size.width - src.size.width * ratio) / 2),
                             std::round(ref.origin.y + (ref.size.height - src.size.height * ratio) / 2),
                             src.size.width * ratio, src.size.height * ratio);
  double iw = CGImageGetWidth(s.image) * ratio, ih = CGImageGetHeight(s.image) * ratio;
  CGContextDrawImage(c.context, CGRectMake(placed.origin.x - src.origin.x * ratio, c.height - (placed.origin.y - src.origin.y * ratio) - ih, iw, ih), s.image);
  return CGContextRelease(c.context), Plan{std::move(c.bytes), ref, placed, s.path};
}
inline fs::path applicationPath(const std::string &arg, bool requireValid = true) {
  fs::path p = arg;
  if (!fs::exists(p)) {
    id found = msg(msg(cls("NSWorkspace"), "sharedWorkspace"), "URLForApplicationWithBundleIdentifier:", str(arg));
    if (!found) { need(!requireValid, "Application not found. Supply a .app path or bundle identifier."); return {}; }
    p = text(msg(found, "path"));
  }
  if (!fs::exists(p)) return {};
  p = fs::canonical(p);
  if (p.extension() != ".app" || !fs::exists(p / "Contents/Info.plist")) { need(!requireValid, "Not a .app bundle"); return {}; }
  return p;
}
inline id newIcon(id url_or_type, const char *init) { return msg(msg(cls("ISIcon"), "alloc"), init, url_or_type); }
inline void checkGenericFolder(id icon) {
  char tmp[] = "/tmp/foldericon-probe-XXXXXX";
  need(mkdtemp(tmp), "Cannot create probe directory");
  id probe = newIcon(url(tmp), "initWithURL:");
  std::string a = text(msg(icon, "digest")), b = probe ? text(msg(probe, "digest")) : "";
  rmdir(tmp);
  need(!a.empty() && a == b, "A plain folder does not use the generic public.folder icon on this macOS release (" +
                                 std::string(probe ? object_getClassName(probe) : "nil") + "); refusing to continue.");
  msg<void>(probe, "release");
}
inline id openTargetIcon(const std::string &target, bool strict) {
  id icon = nil;
  if (target == "folder") {
    icon = newIcon(str("public.folder"), "initWithType:");
    supports(icon, "digest");
    if (strict) checkGenericFolder(icon);
  } else if (target.rfind("type:", 0) == 0) {
    icon = newIcon(str(target.substr(5)), "initWithType:");
  } else if (target.rfind("app:", 0) == 0) {
    fs::path p = applicationPath(target.substr(4), strict);
    if (p.empty()) return nil;
    icon = newIcon(url(p), "initWithURL:");
  } else {
    if (!fs::exists(target)) { need(!strict, "Target not found: " + target); return nil; }
    icon = newIcon(url(target), "initWithURL:");
    if (strict)
      need(std::string(object_getClassName(icon)) != "ISGenericFolderIcon",
           target + " uses the generic folder icon; use the folder target instead.");
  }
  return supports(icon, "digest"), icon;
}
inline id targetIcon(const std::string &target) { return openTargetIcon(target, true); }
inline std::string targetDigest(const std::string &target) {
  id icon = openTargetIcon(target, false);
  if (!icon) return "";
  std::string dig = text(msg(icon, "digest"));
  return msg<void>(icon, "release"), dig;
}
inline std::set<std::string> targetCacheNames(const std::string &target, bool warm, const CacheIndex *index = nullptr) {
  if (!warm && index) {
    auto dig = targetDigest(target);
    auto it = dig.empty() ? index->end() : index->find(dig);
    return it != index->end() ? it->second : std::set<std::string>{};
  }
  id icon = targetIcon(target);
  auto r = cacheNames(icon, warm, {0, 1});
  return msg<void>(icon, "release"), r;
}
struct FitInfo { std::string fit, image, target; };
inline FitInfo readFit(const fs::path &dir) {
  std::ifstream meta(dir / "fit.txt");
  FitInfo f;
  need(bool(std::getline(meta, f.fit)) && bool(std::getline(meta, f.image)),
       "Missing fit.txt; not a measured-fit backup");
  char legacy[PATH_MAX];
  f.image = resolvePath(mak4_asset_path(f.image.c_str(), legacy, sizeof legacy));
  if (!std::getline(meta, f.target) || f.target.empty()) f.target = "folder";
  return f;
}
inline std::vector<std::string> readLayoutLines(const fs::path &dir, const std::set<std::string> &names, bool keepInSet) {
  std::vector<std::string> lines;
  std::ifstream oldLayout(dir / "layout.tsv");
  for (std::string line; std::getline(oldLayout, line);)
    if (!line.empty() && line[0] != '#' && (names.count(line.substr(0, line.find('\t'))) != 0) == keepInSet)
      lines.push_back(line);
  return lines;
}
inline void writeLayout(const fs::path &dir, std::vector<std::string> lines, bool sortLines) {
  if (sortLines) std::sort(lines.begin(), lines.end());
  std::ostringstream out;
  out << "# name\tpoints@scale\treference x y w h\tplaced x y w h\tsource\n";
  for (auto &line : lines) out << line << '\n';
  writeText(dir / "layout.tsv", out.str());
}
inline void writePlan(const fs::path &output, const FitInfo &info, const std::set<std::string> &names,
                      std::map<std::string, std::string> before, std::map<std::string, Bytes> replacements,
                      std::vector<std::string> layoutLines) {
  auto all = sources(info.image);
  size_t planned = 0;
  for (auto &name : names) {
    need(validName(name), "Unexpected cache filename");
    auto p = store / name;
    if (!fs::exists(p)) continue;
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
  for (auto &s : all) CGImageRelease(s.image);
  saveBackup(output, before, replacements);
  writeLayout(output, std::move(layoutLines), true);
  writeText(output / "fit.txt", info.fit + "\n" + storePath(info.image) + "\n" + info.target + "\n");
  std::cout << "Prepared " << planned << " cache images for " << info.target << " ("
            << before.size() << " in backup)\nFit: " << info.fit
            << (info.fit == "match" ? " (each bitmap's measured Apple body)" : " (whole source canvas)")
            << "\nBackup: " << output << "\n";
}
inline void prepareFit(const FitInfo &info, const fs::path &output) {
  need(info.fit == "match" || info.fit == "canvas", "Fit must be match or canvas");
  need(!fs::exists(output), "Backup directory already exists; restore first or choose a new directory.");
  auto names = targetCacheNames(info.target, true);
  need(!names.empty(), "No icon cache entries resolved for " + info.target);
  writePlan(output, info, names, {}, {}, {});
}
inline bool updateFit(const fs::path &dir, bool warm = true, const CacheIndex *index = nullptr) {
  auto info = readFit(dir);
  std::map<std::string, std::string> before;
  std::map<std::string, Bytes> replacements;
  std::set<std::string> kept, stale, excluded, names;
  for (auto &r : records(dir)) {
    auto p = store / r.name;
    auto now = fs::exists(p) ? hash(read(p)) : r.after;
    if (now != r.before && now != r.after) { stale.insert(r.name); continue; }
    before[r.name] = r.before;
    replacements[r.name] = read(dir / "replacement" / r.name);
    need(hash(replacements[r.name]) == r.after, "Backup checksum mismatch: " + r.name);
    kept.insert(r.name);
  }
  auto layoutLines = readLayoutLines(dir, kept, true);
  std::ifstream excludes(dir / "exclude.txt");
  for (std::string name; excludes >> name;) excluded.insert(name);
  for (auto &name : targetCacheNames(info.target, warm, index))
    if (!kept.count(name) && !excluded.count(name)) names.insert(name);
  names.insert(stale.begin(), stale.end());
  if (names.empty()) {
    std::cout << "No new variants of " << info.target << "; backup already covers " << kept.size() << " cache images.\n";
    return false;
  }
  writePlan(dir, info, names, before, replacements, std::move(layoutLines));
  return true;
}
inline void forgetNames(const fs::path &dir, const std::set<std::string> &names) {
  std::map<std::string, std::string> before;
  std::map<std::string, Bytes> replacements;
  for (auto &r : records(dir)) {
    if (names.count(r.name)) {
      auto p = store / r.name;
      need(!fs::exists(p) || hash(read(p)) != r.after, "Bitmap is applied from this backup; restore it first: " + r.name);
      continue;
    }
    before[r.name] = r.before;
    replacements[r.name] = read(dir / "replacement" / r.name);
  }
  auto layoutLines = readLayoutLines(dir, names, false);
  for (auto &name : names)
    for (auto sub : {"original", "replacement"})
      for (auto ext : {"", ".gz"}) fs::remove(dir / sub / (name + ext));
  saveBackup(dir, before, replacements);
  writeLayout(dir, std::move(layoutLines), false);
  std::ofstream excludes(dir / "exclude.txt", std::ios::app);
  for (auto &name : names) excludes << name << '\n';
  need(bool(excludes), "Cannot rewrite backup");
}
struct Moments { double mass, cx, cy; };
inline Moments moments(const unsigned char *rgba, int w, int h) {
  Moments m{0, 0, 0};
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      double a = rgba[(size_t(y) * w + x) * 4 + 3];
      m.mass += a; m.cx += a * (x + 0.5); m.cy += a * (y + 0.5);
    }
  if (m.mass > 0) { m.cx /= m.mass; m.cy /= m.mass; }
  return m;
}
inline void verifyFitSize(const fs::path &dir, bool prepared) {
  auto info = readFit(dir);
  need(info.fit == "match", "Size audit applies to measured (match) backups.");
  if (!prepared) reportVerify(verify(dir, false));
  struct Planned { CGRect rect, apple; std::string source; };
  std::map<std::string, Planned> planned;
  std::ifstream layout(dir / "layout.tsv");
  for (std::string line, name, size, src; std::getline(layout, line);) {
    if (line.empty() || line[0] == '#') continue;
    double rx, ry, rw, rh, x, y, w, h;
    if (std::istringstream row(line); row >> name >> size >> rx >> ry >> rw >> rh >> x >> y >> w >> h >> src)
      planned[name] = {CGRectMake(x, y, w, h), CGRectMake(rx, ry, rw, rh), src};
  }
  std::map<std::string, Source> sourceCache;
  std::map<std::string, Moments> sourceMoments;
  size_t good = 0, total = 0;
  for (auto &r : records(dir)) {
    auto now = read(prepared ? dir / "replacement" / r.name : store / r.name);
    auto h = header(now);
    int w = int(h.width * h.scale), ht = int(h.height * h.scale);
    need(planned.count(r.name), "No planned layout for " + r.name);
    CGRect a = planned[r.name].apple, p = planned[r.name].rect;
    need(!CGRectIsEmpty(a), "No measured Apple body for " + r.name);
    double l = p.origin.x - a.origin.x, t = p.origin.y - a.origin.y;
    double rr = CGRectGetMaxX(a) - CGRectGetMaxX(p), bb = CGRectGetMaxY(a) - CGRectGetMaxY(p);
    bool fills = std::abs(p.size.width - a.size.width) < 0.01 || std::abs(p.size.height - a.size.height) < 0.01;
    bool inside = l >= -0.5 && t >= -0.5 && rr >= -0.5 && bb >= -0.5;
    bool centred = std::abs(l - rr) <= 1.0 && std::abs(t - bb) <= 1.0;
    const auto &srcName = planned[r.name].source;
    if (!sourceCache.count(srcName)) {
      auto s = decode(fs::path(info.image) / srcName);
      auto px = imagePixels(s.image);
      sourceMoments[srcName] = moments(px.data(), int(CGImageGetWidth(s.image)), int(CGImageGetHeight(s.image)));
      sourceCache[srcName] = s;
    }
    auto &s = sourceCache[srcName];
    auto sm = sourceMoments[srcName];
    double k = p.size.width / s.body.size.width;
    auto pixels = cachePixels(now);
    auto m = moments(pixels.data(), w, ht);
    double offset = std::hypot(m.cx - (p.origin.x + (sm.cx - s.body.origin.x) * k),
                               m.cy - (p.origin.y + (sm.cy - s.body.origin.y) * k));
    double mass = m.mass / (sm.mass * k * k);
    bool rendered = offset <= 0.5 && std::abs(mass - 1) <= 0.05, ok = fills && inside && centred && rendered;
    CGRect b = mak4_image_alpha_bounds(pixels.data(), w, ht, bodyAlpha);
    std::cout << int(h.width) << "pt@" << h.scale << "x " << r.name.substr(0, 8) << ": Apple body (" << a.origin.x << ","
              << a.origin.y << ") " << a.size.width << "x" << a.size.height << "; planned (" << p.origin.x << ","
              << p.origin.y << ") " << p.size.width << "x" << p.size.height << (prepared ? "; new body (" : "; live body (")
              << b.origin.x << "," << b.origin.y << ") " << b.size.width << "x" << b.size.height << "; centre off "
              << offset << " px, mass x" << mass << (ok ? " OK" : " FAIL")
              << (fills ? "" : " [does not fill Apple's body]") << (inside ? "" : " [outside]")
              << (centred ? "" : " [off-centre]") << (rendered ? "" : " [rendered off plan]") << "\n";
    good += ok; total++;
  }
  for (auto &[name, s] : sourceCache) CGImageRelease(s.image);
  need(good == total, "Sizing audit failed for " + info.target + ".");
  std::cout << "PASS: all " << total << (prepared ? " prepared " : " live ") << info.target
            << " bitmaps: planned body fills Apple's measured body on one axis, inside and "
               "centred; rendering matches the plan (centre <= 0.5 px, mass within 5%).\n";
}
inline void inspectTarget(const std::string &target) {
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
template <class Work, class Rep> void runBatch(int argc, char **argv, bool parallel, Work work, Rep rep) {
  if (!parallel) { for (int i = 2; i < argc; i++) rep(work(fs::absolute(argv[i]))); return; }
  std::vector<size_t> counts(argc - 2);
  eachParallel(argc - 2, [&](int i) { counts[i] = work(fs::absolute(argv[i + 2])); });
  for (auto n : counts) rep(n);
}
inline bool dispatchCommon(const std::string &cmd, int argc, char **argv, bool parallel, int &status,
                           void (*onSmall)(const fs::path &) = nullptr) {
  if (cmd == "update" && argc == 3) return status = updateFit(fs::absolute(argv[2])) ? 0 : 3, true;
  if (cmd == "expand" && argc >= 3) {
    if (parallel) eachParallel(argc - 2, [&](int i) { expand(fs::absolute(argv[i + 2])); });
    else for (int i = 2; i < argc; i++) expand(fs::absolute(argv[i]));
    return true;
  }
  if ((cmd == "apply" || cmd == "restore") && argc >= 3) {
    bool rest = cmd == "restore";
    return runBatch(argc, argv, parallel, [&](const fs::path &d) { return change(d, rest); }, [&](size_t n) { reportChange(n, rest); }), true;
  }
  if ((cmd == "verify" || cmd == "verify-restored") && argc >= 3) {
    bool rest = cmd == "verify-restored";
    return runBatch(argc, argv, parallel, [&](const fs::path &d) { return verify(d, rest); }, reportVerify), true;
  }
  if (cmd == "verify-size" && argc == 3) {
    auto dir = fs::absolute(argv[2]);
    return (onSmall && !fs::exists(dir / "fit.txt")) ? onSmall(dir) : verifyFitSize(dir, false), true;
  }
  return cmd == "check-size" && argc == 3 ? (verifyFitSize(fs::absolute(argv[2]), true), true) : false;
}
