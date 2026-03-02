#include "fit.hpp"
using Profile = std::map<std::tuple<int, int, int>, CGRect>;
Profile loadProfile(const fs::path &path) {
  std::ifstream input(path);
  need(bool(input), "Cannot read measured sizing profile: " + path.string());
  Profile profile;
  std::string line;
  while (std::getline(input, line)) {
    if (line.empty() || line[0] == '#')
      continue;
    int w, h, scale, x, y, bw, bh;
    std::string digest, extra;
    std::istringstream row(line);
    need(bool(row >> w >> h >> scale >> x >> y >> bw >> bh >> digest) && !(row >> extra),
         "Malformed sizing profile");
    need(w > 0 && h > 0 && w <= 4096 && h <= 4096 && (scale == 1 || scale == 2) && x >= 0 &&
             y >= 0 && bw > 0 && bh > 0 && x + bw <= w * scale && y + bh <= h * scale &&
             digest.size() == 64,
         "Invalid sizing profile bounds");
    need(profile.emplace(std::make_tuple(w, h, scale), CGRectMake(x, y, bw, bh)).second,
         "Duplicate sizing profile entry");
  }
  need(!profile.empty(), "Empty sizing profile");
  return profile;
}
CGRect targetBounds(const Header &h, const Profile &profile) {
  auto it = profile.find(std::make_tuple(int(h.width), int(h.height), int(h.scale)));
  need(it != profile.end(), "No measured square-icon bounds for " + std::to_string(int(h.width)) +
                                "x" + std::to_string(int(h.height)) + "@" +
                                std::to_string(h.scale) +
                                "; refusing to guess. Use --size large to preserve canvas sizing.");
  return it->second;
}
// Source-body normalization is an explicit image-processing policy, not an Apple API.
// Fully opaque pixels exclude this input's existing padding and semi-transparent shadow.
CGRect opaqueBounds(CGImageRef image) {
  auto r = imageBounds(image, 255);
  need(!CGRectIsNull(r),
       "Small sizing needs an opaque artwork body; use --size large for translucent artwork.");
  return r;
}
Bytes repaint(const Bytes &old, CGImageRef image, const CGRect *target = nullptr,
              const CGRect *body = nullptr) {
  auto c = canvas(old);
  auto ctx = c.context;
  double height = c.height;
  CGRect src = body ? *body : CGRectMake(0, 0, CGImageGetWidth(image), CGImageGetHeight(image));
  CGRect dst = target ? *target : CGRectMake(0, 0, c.width, c.height);
  double ratio = std::min(dst.size.width / src.size.width, dst.size.height / src.size.height);
  double x = dst.origin.x + (dst.size.width - src.size.width * ratio) / 2 - src.origin.x * ratio;
  // Measured pixel bounds use a top-left origin; the drawing context uses bottom-left.
  double y = height - dst.origin.y - (dst.size.height - src.size.height * ratio) / 2 -
             (CGImageGetHeight(image) - src.origin.y) * ratio;
  CGContextDrawImage(
      ctx, CGRectMake(x, y, CGImageGetWidth(image) * ratio, CGImageGetHeight(image) * ratio),
      image);
  if (body && target) {
    // Render the normalized body separately so CoreGraphics' thumbnail reduction of
    // the padded source cannot shift its edges at small resolutions. Keep the
    // original shadow outside this rectangle from the first pass.
    auto cropped = CGImageCreateWithImageInRect(image, src);
    need(cropped, "Cannot isolate source artwork body");
    CGRect placement =
        CGRectMake(dst.origin.x + (dst.size.width - src.size.width * ratio) / 2,
                   height - dst.origin.y - (dst.size.height + src.size.height * ratio) / 2,
                   src.size.width * ratio, src.size.height * ratio);
    CGContextSetBlendMode(ctx, kCGBlendModeCopy);
    CGContextDrawImage(ctx, placement, cropped);
    CGImageRelease(cropped);
  }
  CGContextRelease(ctx);
  return std::move(c.bytes);
}
id iconFor(const fs::path &p) {
  id icon = msg(msg(cls("ISIcon"), "alloc"), "initWithURL:", url(p));
  supports(icon, "generateImageWithDescriptor:");
  return icon;
}
std::set<std::string> cacheNames(const fs::path &app, bool warm) {
  id icon = iconFor(app);
  auto result = cacheNames(icon, warm);
  msg<void>(icon, "release");
  return result;
}
void prepare(const fs::path &app, const fs::path &image, const fs::path &output,
             const std::string &size, const fs::path &profilePath) {
  need(size == "small" || size == "large", "Size must be small or large");
  Profile profile;
  if (size == "small")
    profile = loadProfile(profilePath);
  need(!fs::exists(output),
       "Backup directory already exists; restore first or choose a new directory.");
  CGImageRef cg = loadImage(image);
  CGRect body = size == "small" ? opaqueBounds(cg) : CGRectZero;
  auto names = cacheNames(app, true);
  need(!names.empty(), "No icon cache entries resolved");
  std::map<std::string, std::string> before;
  std::map<std::string, Bytes> replacements;
  for (auto &name : names) {
    need(validName(name), "Unexpected cache filename");
    auto p = store / name;
    if (!fs::exists(p))
      continue;
    auto old = read(p);
    before[name] = hash(old);
    if (size == "small") {
      auto target = targetBounds(header(old), profile);
      replacements[name] = repaint(old, cg, &target, &body);
    } else
      replacements[name] = repaint(old, cg);
  }
  CGImageRelease(cg);
  saveBackup(output, before, replacements);
  std::ofstream meta(output / "app.txt");
  meta << app.string() << '\n';
  meta.close();
  std::ofstream sizing(output / "size.txt");
  sizing << size << "\n";
  sizing.close();
  if (size == "small")
    write(output / "reference-profile.tsv", read(profilePath));
  std::cout << "Prepared " << before.size() << " cache images for " << app
            << "\nArtwork size: " << size
            << (size == "small" ? " (measured stock Settings body bounds)"
                                : " (original canvas fit)")
            << "\nBackup: " << output << "\n";
}
// A strict square-body audit against the recorded native reference. This reads
// the live cache, not a preview or a newly rendered image, and never writes it.
void verifySize(const fs::path &dir) {
  std::ifstream modeFile(dir / "size.txt");
  std::string mode;
  modeFile >> mode;
  need(mode == "small",
       "Size audit requires a small-mode backup with a measured reference profile.");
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
    std::cout << int(h.width) << "pt @" << h.scale << "x: opaque body (" << actual.origin.x << ","
              << actual.origin.y << ") " << actual.size.width << "x" << actual.size.height
              << "; native reference (" << expected.origin.x << "," << expected.origin.y << ") "
              << expected.size.width << "x" << expected.size.height
              << (equal ? " MATCH\n" : " MISMATCH\n");
    matched += equal;
  }
  need(matched == records(dir).size(),
       "Square-body sizing audit failed. This strict check expects a square opaque body; "
       "freeform or translucent artwork can have different bounds.");
  std::cout << "PASS: all " << matched
            << " live cache images match the measured square-body bounds exactly.\n";
}
int main(int argc, char **argv) {
  int status = 0;
  int failed = runCli("appicon", [&] {
    std::string command = argc > 1 ? argv[1] : "";
    std::string size = argc >= 6 ? argv[5] : "large";
    if (command == "prepare" && argc == 6 && size == "match")
      prepareFit({"match", fs::absolute(argv[3]).string(),
                  "app:" + applicationPath(argv[2]).string()},
                 fs::absolute(argv[4]));
    else if (command == "prepare" && (argc == 5 || argc == 6 || argc == 7))
      prepare(applicationPath(argv[2]), fs::absolute(argv[3]), fs::absolute(argv[4]), size,
              argc == 7 ? fs::path(argv[6]) : fs::path());
    else if (command == "reset-list" && argc == 3)
      // User: the app's live cache bitmaps (resolution needs the per-user store index).
      for (auto &name : cacheNames(applicationPath(argv[2]), false))
        std::cout << name << '\n';
    else if (command == "reset-delete" && argc >= 3)
      // Privileged: drop those bitmaps so macOS re-renders the bundle icon from source.
      unlinkEntries(std::set<std::string>(argv + 2, argv + argc));
    else if (command == "update" && argc == 3)
      status = updateFit(fs::absolute(argv[2])) ? 0 : 3; // 3: nothing new to apply
    else if (command == "expand" && argc >= 3)
      for (int i = 2; i < argc; i++)
        expand(fs::absolute(argv[i]));
    else if ((command == "apply" || command == "restore") && argc >= 3)
      for (int i = 2; i < argc; i++)
        reportChange(change(fs::absolute(argv[i]), command == "restore"), command == "restore");
    else if ((command == "verify" || command == "verify-restored") && argc >= 3)
      for (int i = 2; i < argc; i++)
        reportVerify(verify(fs::absolute(argv[i]), command == "verify-restored"));
    else if (command == "verify-size" && argc == 3) {
      // Measured (match) backups carry fit.txt; small backups carry a sizing profile.
      if (fs::exists(fs::absolute(argv[2]) / "fit.txt"))
        verifyFitSize(fs::absolute(argv[2]), false);
      else
        verifySize(fs::absolute(argv[2]));
    } else if (command == "check-size" && argc == 3)
      verifyFitSize(fs::absolute(argv[2]), true);
    else if (command == "render" && argc == 4) {
      id icon = iconFor(applicationPath(argv[2]));
      renderIcon(icon, fs::absolute(argv[3]), 256);
      std::cout << "Rendered actual IconServices icon: " << fs::absolute(argv[3]) << "\n";
    } else if (command == "inspect" && argc == 3) {
      auto app = applicationPath(argv[2]);
      for (auto &name : cacheNames(app, false))
        std::cout << (store / name) << '\n';
    } else
      throw std::runtime_error(
          "Usage: appicon-core prepare APP IMAGE BACKUP_DIR [small|large|match] [PROFILE.tsv] | "
          "reset-list APP | reset-delete NAME... | "
          "update BACKUP_DIR | expand BACKUP_DIR... | apply BACKUP_DIR... | restore BACKUP_DIR... | verify BACKUP_DIR... "
          "| verify-size BACKUP_DIR | check-size BACKUP_DIR | verify-restored BACKUP_DIR... | "
          "render APP OUTPUT.png | inspect APP");
  });
  return failed ? failed : status;
}
