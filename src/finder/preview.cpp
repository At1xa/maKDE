// KDE 4 folder previews drawn live by Finder, for every plain folder. Loaded into
// Finder like the Dock runtimes (src/inject.sh); nothing is written to folders or to
// the icon cache. The drawing is shared with the folderpreview CLI (src/preview.hpp).
//
// Finder gets a folder's icon from IconServices with [ISIconFactory initWithURL:].
// For plain folders (ISGenericFolderIcon: no custom icon, not a special folder or
// package) on local volumes, the hook hands back one icon object per path whose
// images come from the rendered preview. Finder asks for images on its main thread
// while drawing, so a missing size is rendered on a worker thread and Finder's views
// are told to reload (reloadIconsInView) when it is ready; until then the folder's
// own icon shows. Finder doesn't refetch a folder's icon when files inside it change,
// so the runtime watches with FSEvents (like KDE's KDirWatch) and redraws a preview
// when its folder or the pictured files changed.
//
// Folders Finder already holds an icon for keep it, so mak4 loads this runtime while
// Finder is launching (inject.sh finder_load); "set" and "restore" only flip it on/off.
#include "../dock/port.hpp"
#include "../preview.hpp"
#include "watch.h"
#include <CoreServices/CoreServices.h>
#include <atomic>
#include <condition_variable>
#include <dispatch/dispatch.h>
#include <mutex>
#include <memory>
#include <sys/mount.h>
#include <unordered_map>

namespace {
using namespace preview;

// Rendered sizes in pixels; a request uses the smallest that covers it.
const int buckets[] = {32, 64, 128, 256, 512, 1024};
const unsigned maxWorkers = 4;
const size_t entryLimit = 4096;
const size_t cacheLimit = 128u << 20; // bytes of rendered previews kept

struct Entry {
  id icon = nil;                  // what Finder holds for this folder (our class)
  id base = nil;                  // the folder's own icon from IconServices
  id bag = nil;                   // ISImageBagIcon of the rendered sizes, or nil
  std::map<uint64_t, id> resolved; // the bag's answer per request size (it resamples)
  std::map<int, CGImageRef> reps; // size -> preview; nullptr: nothing to draw
  std::set<int> done, queued;     // sizes rendered for the current files / waiting
  Pick pick;
  bool picked = false;
  std::string sig;     // what the preview shows (folder and pictured file times)
  uint64_t gen = 0;    // bumped when sig changes; stale renders are dropped
  uint64_t used = 0;   // LRU clock
  size_t bytes = 0, resolvedBytes = 0;
};

std::mutex lock;
std::condition_variable wake;
std::unordered_map<std::string, Entry> entries;
struct Job { std::string path; int size; uint64_t gen; };
std::vector<Job> jobs; // a stack: the newest request first
size_t cacheBytes = 0;
uint64_t useClock = 0, generation = 0;
bool workersRunning = false;
std::atomic<unsigned> workerCount{0}, busyWorkers{0};
std::atomic<bool> enabled{false}, reloadPending{false};
std::atomic<unsigned long> rendered{0};
// Every piece of work that runs this image's code off the caller: workers, folder
// callbacks and deferred reloads. Unloading waits for all of it (unload.h).
dispatch_group_t work = dispatch_group_create();
Method initMethod = nullptr;
IMP realInit = nullptr;
Class iconClass = nil;
id placeholder = nil; // NSArray of IFImage: the plain folder, shown without a preview
std::mutex plainLock;
std::map<uint64_t, id> plainResolved; // the plain folder's answer per request size
const char pathKey = 0, baseKey = 0;

size_t repBytes(CGImageRef r) { return r ? CGImageGetBytesPerRow(r) * CGImageGetHeight(r) : 0; }

// What a preview depends on: the folder's visible entries (the first 500, as choose()
// reads) and the pictured files. Not the folder's mtime: Finder rewrites .DS_Store
// (window position, view options) when a window is moved, which would redraw every
// icon mid-move.
std::string signature(const std::string &dir, const Pick &pick) {
  std::ostringstream s;
  size_t names = 0;
  if (DIR *d = opendir(dir.c_str())) {
    int n = 0;
    while (auto *e = readdir(d)) {
      if (++n > 500) break;
      // FNV-1a over the name: no std::string allocation per entry.
      if (e->d_name[0] != '.')
        for (const char *c = e->d_name; *c; c++)
          names = (names ^ (unsigned char)*c) * 1099511628211ULL;
    }
    closedir(d);
  }
  s << std::hex << names;
  for (auto &f : pick.files) {
    struct stat fs_{};
    stat(f.c_str(), &fs_);
    s << ' ' << fs_.st_size << '.' << fs_.st_mtimespec.tv_sec << '.' << fs_.st_mtimespec.tv_nsec;
  }
  return s.str();
}

// Drops an entry's previews (the icon object stays: Finder may hold it).
void clearResolved(std::map<uint64_t, id> &m) {
  for (auto &[k, im] : m)
    msg<void>(im, "release");
  m.clear();
}

void forget(Entry &e) {
  for (auto &[size, r] : e.reps)
    if (r)
      CGImageRelease(r);
  e.reps.clear();
  cacheBytes -= e.resolvedBytes;
  e.resolvedBytes = 0;
  e.done.clear();
  cacheBytes -= e.bytes;
  e.bytes = 0;
  if (e.bag)
    msg<void>(e.bag, "release");
  e.bag = nil;
  clearResolved(e.resolved);
}

// Builds the bag Finder's requests are answered from. Called with lock held.
void rebuildBag(Entry &e) {
  id images = msg(cls("NSMutableArray"), "array");
  for (auto &[size, r] : e.reps)
    if (r) {
      id im = msg(msg(cls("IFImage"), "alloc"), "initWithCGImage:scale:", r, 2.0);
      msg<void>(images, "addObject:", im);
      msg<void>(im, "release");
    }
  cacheBytes -= e.resolvedBytes;
  e.resolvedBytes = 0;
  clearResolved(e.resolved);
  id old = e.bag;
  e.bag = msg<unsigned long>(images, "count")
              ? msg(msg(cls("ISIcon"), "alloc"), "initWithImages:", images)
              : nil;
  if (old)
    msg<void>(old, "release"); // readers hold their own (autoreleased) reference
}

void evict(const std::string &keep) {
  while (cacheBytes > cacheLimit) {
    Entry *oldest = nullptr;
    for (auto &[path, e] : entries)
      if ((e.bytes || e.resolvedBytes) && path != keep && (!oldest || e.used < oldest->used))
        oldest = &e;
    if (!oldest)
      return;
    forget(*oldest);
    oldest->picked = false;
  }
}

// Finder can retain an evicted icon; its associated base recreates the entry on demand.
void trimEntries(const std::string &keep) {
  while (entries.size() > entryLimit) {
    auto oldest = entries.end();
    for (auto it = entries.begin(); it != entries.end(); ++it)
      if (it->first != keep && (oldest == entries.end() || it->second.used < oldest->second.used))
        oldest = it;
    if (oldest == entries.end()) return;
    auto path = oldest->first;
    forget(oldest->second);
    msg<void>(oldest->second.icon, "release");
    msg<void>(oldest->second.base, "release");
    entries.erase(oldest);
    jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](const Job &j) { return j.path == path; }), jobs.end());
  }
}

// Every Finder view (windows, desktop) re-asks its icons for images.
void collectViews(id view, std::set<id> &out) {
  id r = msg(view, "nextResponder");
  if (r && msg<bool>(r, "respondsToSelector:", sel_registerName("reloadIconsInView"))) {
    out.insert(r);
    return;
  }
  id subviews = msg(view, "subviews");
  for (unsigned long i = 0, n = msg<unsigned long>(subviews, "count"); i < n; i++)
    collectViews(msg(subviews, "objectAtIndex:", i), out);
}
void reloadViews(void * = nullptr) {
  reloadPending = false;
  void *pool = msg(cls("NSAutoreleasePool"), "new");
  std::set<id> controllers;
  id windows = msg(msg(cls("NSApplication"), "sharedApplication"), "windows");
  for (unsigned long i = 0, n = msg<unsigned long>(windows, "count"); i < n; i++)
    if (id content = msg(msg(windows, "objectAtIndex:", i), "contentView"))
      collectViews(content, controllers);
  for (id c : controllers)
    msg<void>(c, "reloadIconsInView");
  msg<void>((id)pool, "drain");
}
void reloadLater(void *) { reloadViews(); dispatch_group_leave(work); }
void scheduleReload() { // coalesces bursts of finished renders
  if (!reloadPending.exchange(true)) {
    dispatch_group_enter(work);
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC),
                     dispatch_get_main_queue(), nullptr, reloadLater);
  }
}

// The folder's own icon at size x size pixels.
CGImageRef baseImage(id base, int size) {
  id d = descriptor(size / 2, 2);
  id im = msg(base, "imageForDescriptor:", d);
  if (!im || msg<bool>(im, "placeholder"))
    im = msg(base, "generateImageWithDescriptor:", d);
  msg<void>(d, "release");
  CGImageRef cg = im ? msg<CGImageRef>(im, "CGImage") : nullptr;
  return cg ? CGImageRetain(cg) : nullptr;
}

void render(const Job &job) {
  const auto &path = job.path; int size = job.size;
  id base;
  Pick pick;
  bool picked;
  uint64_t gen;
  {
    std::lock_guard<std::mutex> g(lock);
    auto it = entries.find(path);
    if (it == entries.end() || it->second.gen != job.gen) return;
    if (it->second.done.count(size)) {
      if (it != entries.end())
        it->second.queued.erase(size);
      return;
    }
    auto &e = it->second;
    base = msg(e.base, "retain");
    pick = e.pick;
    picked = e.picked;
    gen = e.gen;
  }
  std::shared_ptr<objc_object> baseOwner(base, [](id o) { msg<void>(o, "release"); });
  std::string sig;
  if (!picked) {
    pick = choose(path);
    sig = signature(path, pick);
  }
  CGImageRef image = nullptr;
  if (!pick.files.empty())
    if (auto folder = baseImage(base, size)) {
      Thumbs thumbs;
      image = renderPreview(pick, folder, size, thumbs);
      release(thumbs);
      CGImageRelease(folder);
    }
  bool changed = false;
  {
    std::lock_guard<std::mutex> g(lock);
    auto it = entries.find(path);
    if (it == entries.end() || it->second.gen != gen) {
      if (image)
        CGImageRelease(image);
      return;
    }
    auto &e = it->second;
    if (!picked) {
      if (!e.picked || e.sig != sig)
        for (auto &[s, r] : e.reps) // previews of the old files are stale now
          changed |= r != nullptr, e.done.erase(s);
      e.pick = pick, e.sig = sig, e.picked = true;
      if (pick.files.empty() && (changed || e.bag)) {
        forget(e);
        changed = true;
      }
    }
    auto &slot = e.reps[size];
    if (slot) {
      cacheBytes -= repBytes(slot), e.bytes -= repBytes(slot);
      CGImageRelease(slot);
    }
    slot = image;
    cacheBytes += repBytes(image), e.bytes += repBytes(image);
    e.done.insert(size);
    e.queued.erase(size);
    if (image || changed) {
      rebuildBag(e);
      changed = true;
    }
    evict(path);
  }
  rendered++;
  if (changed)
    scheduleReload();
}

void worker(void *) {
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> g(lock);
      wake.wait(g, [] { return !workersRunning || !jobs.empty(); });
      if (!workersRunning) { --workerCount; return; }
      job = jobs.back();
      jobs.pop_back();
      ++busyWorkers;
    }
    void *pool = msg(cls("NSAutoreleasePool"), "new");
    try {
      render(job);
    } catch (...) {
      std::lock_guard<std::mutex> g(lock);
      auto it = entries.find(job.path);
      if (it != entries.end() && it->second.gen == job.gen)
        it->second.queued.erase(job.size);
    }
    --busyWorkers;
    msg<void>((id)pool, "drain");
  }
}

// One worker per queued job, up to maxWorkers: small batches stay serial. Called
// with lock held. Workers run at utility QoS, below Finder's own work, in the
// work group, so an unload waits until each has returned.
void addWorkers() {
  size_t want = std::min<size_t>(maxWorkers, busyWorkers + jobs.size());
  while (workerCount < want) {
    ++workerCount;
    dispatch_group_async_f(work, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), nullptr, worker);
  }
}

void startWorkers() {
  std::lock_guard<std::mutex> g(lock);
  workersRunning = true;
  addWorkers();
}
void stopWorkers() {
  std::lock_guard<std::mutex> g(lock);
  workersRunning = false; wake.notify_all();
}

int bucketFor(id descriptor) {
  auto size = msg<CGSize>(descriptor, "size");
  double px = std::max(size.width, size.height) * msg<double>(descriptor, "scale");
  for (int b : buckets)
    if (px <= b)
      return b;
  return buckets[sizeof buckets / sizeof *buckets - 1];
}

// The image for a request: the preview when its size is ready (or another size to
// scale meanwhile), otherwise the folder's own icon from this icon's own image bag.
// (Not from the IconServices icon: Finder prepares images on this object, so that one
// would answer with placeholders and Finder would re-request forever.)
// Request key: size in quarter points, scale, and which of the two selectors.
uint64_t requestKey(SEL cmd, id descriptor) {
  auto size = msg<CGSize>(descriptor, "size");
  auto q = [](double v) { return uint64_t(std::llround(v * 4)) & 0xffff; };
  return q(size.width) << 32 | q(size.height) << 16 | q(msg<double>(descriptor, "scale")) << 1 |
         (cmd == sel_registerName("imageForImageDescriptor:"));
}

// Finder asks for the same images over and over while drawing. Each answer is kept
// per request size, so a repeat costs a map lookup (IconServices' own folder icon
// takes ~19 us per request; a bag resamples in-between sizes at ~50 us).
id previewImageCall(id self, SEL cmd, id descriptor) {
  id path = objc_getAssociatedObject(self, &pathKey);
  uint64_t rkey = requestKey(cmd, descriptor);
  id bag = nil;
  if (path && enabled) {
    std::string key = msg<const char *>(path, "UTF8String");
    std::lock_guard<std::mutex> g(lock);
    auto it = entries.find(key);
    if (it == entries.end()) {
      auto &e = entries[key];
      e.icon = msg(self, "retain"); e.base = msg(objc_getAssociatedObject(self, &baseKey), "retain");
      e.gen = ++generation; e.used = ++useClock;
      trimEntries(key); it = entries.find(key);
    }
    if (it != entries.end()) {
      auto &e = it->second;
      e.used = ++useClock;
      int size = bucketFor(descriptor);
      bool ready = e.done.count(size);
      if (!ready && !e.queued.count(size)) {
        e.queued.insert(size);
        jobs.push_back({key, size, e.gen});
        addWorkers();
        wake.notify_one();
      }
      if (e.bag && !(ready && !e.reps[size])) {
        auto hit = e.resolved.find(rkey);
        if (hit != e.resolved.end()) // a worker may replace it: hand out our own reference
          return msg(msg(hit->second, "retain"), "autorelease");
        bag = msg(msg(e.bag, "retain"), "autorelease");
      }
    }
  }
  if (bag) {
    id image = msg(bag, sel_getName(cmd), descriptor);
    if (image) {
      std::lock_guard<std::mutex> g(lock);
      auto it = entries.find(msg<const char *>(path, "UTF8String"));
      if (it != entries.end() && it->second.bag == bag && !it->second.resolved.count(rkey))
        {
          auto &e = it->second;
          if (e.resolved.size() >= 16) {
            cacheBytes -= e.resolvedBytes; e.resolvedBytes = 0; clearResolved(e.resolved);
          }
          e.resolved[rkey] = msg(image, "retain");
          auto cg = msg<CGImageRef>(image, "CGImage");
          size_t bytes = repBytes(cg);
          e.resolvedBytes += bytes; cacheBytes += bytes;
          evict("");
        }
    }
    return image;
  }
  {
    std::lock_guard<std::mutex> g(plainLock);
    auto hit = plainResolved.find(rkey);
    if (hit != plainResolved.end())
      return msg(msg(hit->second, "retain"), "autorelease");
  }
  objc_super super{self, class_getSuperclass(iconClass)};
  id image = ((id(*)(objc_super *, SEL, id))objc_msgSendSuper)(&super, cmd, descriptor);
  if (image) {
    std::lock_guard<std::mutex> g(plainLock);
    if (!plainResolved.count(rkey)) {
      if (plainResolved.size() >= 16) clearResolved(plainResolved);
      plainResolved[rkey] = msg(image, "retain");
    }
  }
  return image;
}

bool localFolder(const std::string &path) {
  struct statfs fs_{};
  return !path.empty() && statfs(path.c_str(), &fs_) == 0 && (fs_.f_flags & MNT_LOCAL);
}

id makeIcon(const std::string &path, id base) {
  if (!placeholder) { // the plain folder's images (all plain folders share them)
    id images = msg(cls("NSMutableArray"), "array");
    for (int size : buckets) {
      CGImageRef cg = baseImage(base, size);
      if (!cg)
        continue;
      id im = msg(msg(cls("IFImage"), "alloc"), "initWithCGImage:scale:", cg, 2.0);
      msg<void>(images, "addObject:", im);
      msg<void>(im, "release");
      CGImageRelease(cg);
    }
    placeholder = msg(images, "copy");
  }
  id icon = msg(msg(cls("ISIcon"), "alloc"), "initWithImages:", placeholder);
  if (!icon)
    return nil;
  object_setClass(icon, iconClass);
  objc_setAssociatedObject(icon, &pathKey, str(path), OBJC_ASSOCIATION_RETAIN);
  objc_setAssociatedObject(icon, &baseKey, base, OBJC_ASSOCIATION_RETAIN);
  return icon;
}

// [ISIconFactory initWithURL:] hook. Returns +1 like init.
id iconForURLCall(id self, SEL cmd, id u) {
  id icon = ((id(*)(id, SEL, id))realInit)(self, cmd, u);
  static Class generic = objc_getClass("ISGenericFolderIcon");
  if (!icon || !u || !generic || !msg<bool>(icon, "isKindOfClass:", generic) ||
      !msg<bool>(u, "isFileURL"))
    return icon;
  auto p = msg<const char *>(msg(u, "path"), "UTF8String");
  std::string path = p ? p : "";
  if (!localFolder(path))
    return icon;
  std::lock_guard<std::mutex> g(lock);
  auto &e = entries[path];
  if (!e.icon) {
    e.icon = makeIcon(path, icon);
    if (!e.icon) {
      entries.erase(path);
      return icon;
    }
    e.base = icon; // keeps the +1
  } else {
    msg<void>(icon, "release"); // changes are picked up by the FSEvents watcher
  }
  e.used = ++useClock;
  if (!e.gen) e.gen = ++generation;
  id result = msg(e.icon, "retain");
  trimEntries(path);
  return result;
}

// A folder's contents changed: if its preview is out of date, redraw it. The old
// preview stays up until the new one is ready.
void recheck(const std::string &path) {
  Pick pick; uint64_t gen;
  {
    std::lock_guard<std::mutex> g(lock);
    auto it = entries.find(path);
    if (it == entries.end() || !it->second.picked)
      return;
    pick = it->second.pick; gen = it->second.gen;
  }
  auto sig = signature(path, pick);
  std::lock_guard<std::mutex> g(lock);
  auto it = entries.find(path);
  if (it == entries.end() || !it->second.picked || it->second.gen != gen || it->second.sig == sig)
    return;
  auto &e = it->second;
  e.picked = false;
  e.done.clear();
  e.gen = ++generation;
  e.queued.clear();
  jobs.erase(std::remove_if(jobs.begin(), jobs.end(), [&](const Job &j) { return j.path == path; }), jobs.end());
  // Queue the sizes Finder used; their renders reload the views.
  for (auto &[size, r] : e.reps)
    if (!e.queued.count(size)) {
      e.queued.insert(size);
      jobs.push_back({path, size, e.gen});
    }
  if (e.reps.empty() && !e.queued.count(buckets[1])) { // had nothing to draw before
    e.queued.insert(buckets[1]);
    jobs.push_back({path, buckets[1], e.gen});
  }
  addWorkers();
  wake.notify_one();
}

// Directory-level FSEvents for the whole disk; each names the folder whose entries
// changed (or whose files were written), which is all a preview depends on.
void changed(ConstFSEventStreamRef, void *, size_t n, void *paths, const FSEventStreamEventFlags *,
             const FSEventStreamEventId *) {
  if (!enabled)
    return;
  auto list = (char **)paths;
  for (size_t i = 0; i < n; i++) {
    std::string path = list[i];
    while (path.size() > 1 && path.back() == '/')
      path.pop_back();
    recheck(path);
  }
}
mak4_folder_watch folderWatch{};

void dropAll() {
  std::lock_guard<std::mutex> g(lock);
  jobs.clear();
  for (auto &[path, e] : entries) {
    forget(e);
    e.picked = false;
    e.queued.clear();
    e.gen = ++generation;
  }
}

std::string stats() {
  std::lock_guard<std::mutex> g(lock);
  size_t withPreview = 0;
  for (auto &[path, e] : entries)
    withPreview += e.bag != nil;
  std::ostringstream s;
  s << entries.size() << " folders seen, " << withPreview << " with previews, "
    << (cacheBytes >> 20) << " MiB cached, " << rendered << " renders, " << jobs.size()
    << " waiting, " << workerCount.load() << " workers";
  return s.str();
}

// Finder's icon threads run the hooks; each call is in the work group, so an
// unload also waits for calls already under way.
id previewImage(id self, SEL cmd, id descriptor) {
  dispatch_group_enter(work);
  id image = previewImageCall(self, cmd, descriptor);
  dispatch_group_leave(work);
  return image;
}
id iconForURL(id self, SEL cmd, id u) {
  dispatch_group_enter(work);
  id icon = iconForURLCall(self, cmd, u);
  dispatch_group_leave(work);
  return icon;
}

bool install() {
  initMethod = class_getInstanceMethod(objc_getClass("ISIconFactory"), sel_registerName("initWithURL:"));
  Class bag = objc_getClass("ISImageBagIcon");
  if (!initMethod || !bag || !objc_getClass("IFImage"))
    return false;
  // One class per loaded build: a rebuilt runtime loads beside the old one.
  if (!iconClass) {
    char name[64];
    snprintf(name, sizeof name, "MAK4FolderPreviewIcon_%lx", (unsigned long)(uintptr_t)&install);
    iconClass = objc_allocateClassPair(bag, name, 0);
    if (!iconClass)
      return false;
    for (auto sel : {"imageForDescriptor:", "imageForImageDescriptor:"})
      class_addMethod(iconClass, sel_registerName(sel), (IMP)previewImage, "@@:@");
    objc_registerClassPair(iconClass);
  }
  // Released and enabled again before the unload: hooked once more.
  if (method_getImplementation(initMethod) != (IMP)iconForURL)
    realInit = method_setImplementation(initMethod, (IMP)iconForURL);
  return true;
}
// After the globals above (a constructor would run before their initializers, and
// Finder's icon threads may call the hook while this image loads).
bool installed = install();

} // namespace

// args: COMMAND (set, restore, verify).
void runtime::handle(const std::vector<std::string> &args, std::ostringstream &out) {
  need(args.size() == 1, "usage: set|restore|verify");
  auto &command = args[0];
  if (command == "set" && initMethod && method_getImplementation(initMethod) != (IMP)iconForURL)
    installed = install();
  if (command != "restore")
    need(installed && realInit && method_getImplementation(initMethod) == (IMP)iconForURL,
         "Folder preview hook is not installed in this Finder");
  if (command == "set") {
    if (!enabled.load()) {
      need(mak4_folder_watch_start(&folderWatch, CFSTR("/"), changed), "Cannot watch folder changes");
      try { startWorkers(); } catch (...) { mak4_folder_watch_stop(&folderWatch, nullptr); throw; }
      enabled = true;
      reloadViews();
    }
    out << "PASS: Finder draws folder previews (" << stats() << ").\n";
  } else if (command == "restore") {
    runtime::release();
    out << "PASS: Finder folder previews off; folders show their own icons.\n";
  } else if (command == "verify") {
    need(enabled, "Folder previews are off in this Finder");
    out << "PASS: Finder draws folder previews (" << stats() << ").\n";
  } else
    throw std::runtime_error("Unknown command: " + command);
}
// Released, the image unloads itself once its work has returned. Finder may still
// hold icons of this build's class, so at the unload its methods go back to the
// image bag's own.
static int readyToUnload() {
  if (enabled || (initMethod && method_getImplementation(initMethod) == (IMP)iconForURL)) return 0;
  if (iconClass) {
    Class bag = class_getSuperclass(iconClass);
    for (auto name : {"imageForDescriptor:", "imageForImageDescriptor:"}) {
      SEL selector = sel_registerName(name);
      Method own = class_getInstanceMethod(bag, selector);
      if (!own) return 0;
      class_replaceMethod(iconClass, selector, method_getImplementation(own), method_getTypeEncoding(own));
    }
  }
  return 1;
}
void runtime::release() {
  enabled = false;
  mak4_folder_watch_stop(&folderWatch, work);
  stopWorkers();
  if (initMethod && realInit && method_getImplementation(initMethod) == (IMP)iconForURL)
    method_setImplementation(initMethod, realInit);
  dropAll();
  reloadViews();
  if (initMethod && method_getImplementation(initMethod) == (IMP)iconForURL) return;
  runtime::unload(work, readyToUnload);
}
