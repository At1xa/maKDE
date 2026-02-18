// Measures the shared macOS rendering port; includes child CPU for ffmpeg.
#include "../src/preview.hpp"
#include <chrono>
#include <sys/resource.h>
using namespace preview;
int main(int argc, char **argv) {
  if (argc != 2) return 2;
  void *ap = msg(cls("NSAutoreleasePool"), "new");
  auto folder = loadImage("assets/oxygen/places/folder/256.png");
  std::cout << "[";
  bool first = true;
  for (const auto &d : fs::directory_iterator(argv[1])) {
    if (!d.is_directory()) continue;
    auto start = std::chrono::steady_clock::now();
    auto pick = choose(d.path());
    Thumbs thumbs;
    auto image = renderPreview(pick, folder, 256, thumbs);
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count();
    if (image) {
      auto out = fs::path(argv[1]).parent_path() / ("preview-"+d.path().filename().string()+".png");
      auto u = url(out); auto dest = CGImageDestinationCreateWithURL((CFURLRef)u, CFSTR("public.png"), 1, nullptr);
      if (dest) { CGImageDestinationAddImage(dest, image, nullptr); CGImageDestinationFinalize(dest); CFRelease(dest); }
      CGImageRelease(image);
    }
    release(thumbs);
    rusage self{}, child{}; getrusage(RUSAGE_SELF, &self); getrusage(RUSAGE_CHILDREN, &child);
    auto cpu = [](const rusage &r) { return r.ru_utime.tv_sec*1000.0+r.ru_utime.tv_usec/1000.0+r.ru_stime.tv_sec*1000.0+r.ru_stime.tv_usec/1000.0; };
    if (!first) std::cout << ','; first = false;
    std::cout << "{\"folder\":\"" << d.path().filename().string() << "\",\"ms\":" << ms
              << ",\"pictures\":" << pick.real << ",\"cpu_ms_cumulative\":" << cpu(self)+cpu(child)
              << ",\"peak_bytes\":" << self.ru_maxrss << ",\"child_peak_bytes\":" << child.ru_maxrss << "}";
  }
  std::cout << "]\n";
  CGImageRelease(folder); msg<void>((id)ap, "drain");
}
