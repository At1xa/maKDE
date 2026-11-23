#include "fit.hpp"
using Profile = std::map<std::tuple<int, int, int>, CGRect>;
Profile loadProfile(const fs::path &path) {
  std::ifstream input(path);
  need(bool(input), "Cannot read measured sizing profile: " + path.string());
  Profile profile;
  for (std::string line, digest, extra; std::getline(input, line);) {
    if (line.empty() || line[0] == '#') continue;
    int w, h, s, x, y, bw, bh;
    std::istringstream row(line);
    need(bool(row >> w >> h >> s >> x >> y >> bw >> bh >> digest) && !(row >> extra), "Malformed sizing profile");
    need(w > 0 && h > 0 && w <= 4096 && h <= 4096 && (s == 1 || s == 2) && x >= 0 && y >= 0 && bw > 0 && bh > 0 &&
             x + bw <= w * s && y + bh <= h * s && digest.size() == 64,
         "Invalid sizing profile bounds");
    need(profile.emplace(std::make_tuple(w, h, s), CGRectMake(x, y, bw, bh)).second, "Duplicate sizing profile entry");
  }
  need(!profile.empty(), "Empty sizing profile");
  return profile;
}
CGRect targetBounds(const Header &h, const Profile &profile) {
  auto it = profile.find(std::make_tuple(int(h.width), int(h.height), int(h.scale)));
  need(it != profile.end(), "No measured square-icon bounds for " + std::to_string(int(h.width)) + "x" +
                                std::to_string(int(h.height)) + "@" + std::to_string(h.scale) +
                                "; refusing to guess. Use --size large to preserve canvas sizing.");
  return it->second;
}
CGRect opaqueBounds(CGImageRef image) {
  auto r = imageBounds(image, 255);
  need(!CGRectIsNull(r), "Small sizing needs an opaque artwork body; use --size large for translucent artwork.");
  return r;
}
Bytes repaint(const Bytes &old, CGImageRef image, const CGRect *target = nullptr, const CGRect *body = nullptr) {
  auto c = canvas(old);
  double iw = CGImageGetWidth(image), ih = CGImageGetHeight(image);
  CGRect src = body ? *body : CGRectMake(0, 0, iw, ih);
  CGRect dst = target ? *target : CGRectMake(0, 0, c.width, c.height);
  double ratio = std::min(dst.size.width / src.size.width, dst.size.height / src.size.height);
  double ox = dst.origin.x + (dst.size.width - src.size.width * ratio) / 2;
  double oy = c.height - dst.origin.y - (dst.size.height - src.size.height * ratio) / 2;
  CGContextDrawImage(c.context, CGRectMake(ox - src.origin.x * ratio, oy - (ih - src.origin.y) * ratio, iw * ratio, ih * ratio), image);
  if (body && target) {
    auto cropped = CGImageCreateWithImageInRect(image, src);
    need(cropped, "Cannot isolate source artwork body");
    CGContextSetBlendMode(c.context, kCGBlendModeCopy);
    CGContextDrawImage(c.context, CGRectMake(ox, c.height - dst.origin.y - (dst.size.height + src.size.height * ratio) / 2,
                                             src.size.width * ratio, src.size.height * ratio),
                       cropped);
    CGImageRelease(cropped);
  }
  CGContextRelease(c.context);
  return std::move(c.bytes);
}
id iconFor(const fs::path &p) {
  id icon = newIcon(url(p), "initWithURL:");
  return supports(icon, "generateImageWithDescriptor:"), icon;
}
std::set<std::string> cacheNames(const fs::path &app, bool warm) {
  id icon = iconFor(app);
  auto r = cacheNames(icon, warm);
  return msg<void>(icon, "release"), r;
}
void prepare(const fs::path &app, const fs::path &image, const fs::path &output, const std::string &size, const fs::path &profilePath) {
  bool small = size == "small";
  need(small || size == "large", "Size must be small or large");
  Profile profile = small ? loadProfile(profilePath) : Profile{};
  need(!fs::exists(output), "Backup directory already exists; restore first or choose a new directory.");
  CGImageRef cg = loadImage(image);
  CGRect body = small ? opaqueBounds(cg) : CGRectZero;
  auto names = cacheNames(app, true);
  need(!names.empty(), "No icon cache entries resolved");
  std::map<std::string, std::string> before;
  std::map<std::string, Bytes> replacements;
  for (auto &name : names) {
    need(validName(name), "Unexpected cache filename");
    auto p = store / name;
    if (!fs::exists(p)) continue;
    auto old = read(p);
    before[name] = hash(old);
    if (small) {
      auto t = targetBounds(header(old), profile);
      replacements[name] = repaint(old, cg, &t, &body);
    } else
      replacements[name] = repaint(old, cg);
  }
  CGImageRelease(cg);
  saveBackup(output, before, replacements);
  writeText(output / "app.txt", app.string() + '\n');
  writeText(output / "size.txt", size + "\n");
  if (small) write(output / "reference-profile.tsv", read(profilePath));
  std::cout << "Prepared " << before.size() << " cache images for " << app << "\nArtwork size: " << size
            << (small ? " (measured stock Settings body bounds)" : " (original canvas fit)")
            << "\nBackup: " << output << "\n";
}
void verifySize(const fs::path &dir) {
  std::string mode;
  std::ifstream(dir / "size.txt") >> mode;
  need(mode == "small", "Size audit requires a small-mode backup with a measured reference profile.");
  auto profile = loadProfile(dir / "reference-profile.tsv");
  reportVerify(verify(dir, false));
  size_t matched = 0;
  for (const auto &record : records(dir)) {
    auto pixels = read(store / record.name);
    auto h = header(pixels);
    auto actual = cacheBounds(pixels, 255);
    need(!CGRectIsNull(actual), "Live cache image has no opaque body: " + record.name);
    auto expected = targetBounds(h, profile);
    bool equal = CGRectEqualToRect(actual, expected);
    std::cout << int(h.width) << "pt @" << h.scale << "x: opaque body (" << actual.origin.x << "," << actual.origin.y
              << ") " << actual.size.width << "x" << actual.size.height << "; native reference (" << expected.origin.x
              << "," << expected.origin.y << ") " << expected.size.width << "x" << expected.size.height
              << (equal ? " MATCH\n" : " MISMATCH\n");
    matched += equal;
  }
  need(matched == records(dir).size(),
       "Square-body sizing audit failed. This strict check expects a square opaque body; freeform or translucent artwork can have different bounds.");
  std::cout << "PASS: all " << matched << " live cache images match the measured square-body bounds exactly.\n";
}
int main(int argc, char **argv) {
  int status = 0;
  int failed = runCli("appicon", [&] {
    std::string cmd = argc > 1 ? argv[1] : "", size = argc >= 6 ? argv[5] : "large";
    if (cmd == "prepare" && argc == 6 && size == "match")
      prepareFit({"match", fs::absolute(argv[3]).string(), "app:" + applicationPath(argv[2]).string()}, fs::absolute(argv[4]));
    else if (cmd == "prepare" && argc >= 5 && argc <= 7)
      prepare(applicationPath(argv[2]), fs::absolute(argv[3]), fs::absolute(argv[4]), size, argc == 7 ? fs::path(argv[6]) : fs::path());
    else if (cmd == "reset-list" && argc == 3)
      for (auto &n : cacheNames(applicationPath(argv[2]), false)) std::cout << n << '\n';
    else if (cmd == "reset-delete" && argc >= 3)
      unlinkEntries(std::set<std::string>(argv + 2, argv + argc));
    else if (dispatchCommon(cmd, argc, argv, false, status, verifySize))
      ;
    else if (cmd == "render" && argc == 4) {
      renderIcon(iconFor(applicationPath(argv[2])), fs::absolute(argv[3]), 256);
      std::cout << "Rendered actual IconServices icon: " << fs::absolute(argv[3]) << "\n";
    } else if (cmd == "inspect" && argc == 3) {
      for (auto &n : cacheNames(applicationPath(argv[2]), false)) std::cout << (store / n) << '\n';
    } else
      throw std::runtime_error(
          "Usage: appicon-core prepare APP IMAGE BACKUP_DIR [small|large|match] [PROFILE.tsv] | reset-list APP | "
          "reset-delete NAME... | update BACKUP_DIR | expand BACKUP_DIR... | apply BACKUP_DIR... | restore BACKUP_DIR... | "
          "verify BACKUP_DIR... | verify-size BACKUP_DIR | check-size BACKUP_DIR | verify-restored BACKUP_DIR... | "
          "render APP OUTPUT.png | inspect APP");
  });
  return failed ? failed : status;
}
