// Themes a Dock tile's image in the live Dock process, through the private Dock
// ObjC API. No on-disk Apple resources or icon caches are modified.
//
// Two tiles share this code:
//   kind "finder"  one still image replaces Finder's tile (dockicon).
//   kind "trash"   two images (empty/full) with a changeState: hook (docktrash).
//
// Both locate their tile the same way, fit the artwork to the tile's own body,
// swap the layer image with setReplacementAppImage:, and restore from the Dock's
// saved original. Only Trash adds the empty/full state hook.
#include "image.hpp"
#include "port.hpp"
#include "../inject/calls.h"

namespace {
// The Dock runs the hooks inside the image's call group (calls.h).
struct Call {
  Call() { dispatch_group_enter(mak4_calls()); }
  ~Call() { dispatch_group_leave(mak4_calls()); }
};

// --- shared tile helpers ---------------------------------------------------

// The live Dock tile whose row type is `type` (e.g. "finder", "trash").
id tileOfType(const char *type, id requiredClass = nil) {
  auto tx = msg(cls("DOCKInstallTransaction"), "new");
  supports(tx, "dockContents"); supports(tx, "tileForIdentifer:");
  auto rows = msg(tx, "dockContents"); id result = nil;
  for (unsigned long i = 0; i < msg<unsigned long>(rows, "count"); i++) {
    auto row = msg(rows, "objectAtIndex:", i);
    if (text(msg(row, "objectForKey:", str("type"))) != type) continue;
    auto number = msg(row, "objectForKey:", str("id"));
    auto tile = msg(tx, "tileForIdentifer:", msg<int>(number, "intValue"));
    need(!result, std::string("Multiple ") + type + " tiles");
    result = tile;
  }
  msg<void>(tx, "release");
  need(result, std::string(type) + " tile unavailable");
  if (requiredClass) need(msg<bool>(result, "isKindOfClass:", requiredClass),
                          std::string(type) + " tile has an unexpected class");
  return result;
}

// The CGImage the tile's layer is currently drawing.
CGImageRef currentImage(id tile) {
  auto layer = msg(tile, "layer"); supports(layer, "imageLayer");
  auto image = msg(msg(layer, "imageLayer"), "contents");
  need(image && CFGetTypeID((CFTypeRef)image) == CGImageGetTypeID(),
       "Dock tile has no CGImage contents; reveal the Dock and retry");
  return (CGImageRef)image;
}

// The Dock's saved original image for the tile (the layer's _savedImage slot).
CGImageRef savedOriginal(id tile) {
  auto layer = msg(tile, "layer");
  auto iv = class_getInstanceVariable(object_getClass(layer), "_savedImage");
  need(iv, "Unsupported Dock: missing saved-image slot");
  auto saved = object_getIvar(layer, iv);
  if (saved && CFGetTypeID((CFTypeRef)saved) == CGImageGetTypeID()) return (CGImageRef)saved;
  return currentImage(tile);
}

std::string bodyLine(const char *label, CGRect b) {
  std::ostringstream s;
  s << label << " " << b.size.width << "x" << b.size.height
    << " at (" << b.origin.x << "," << b.origin.y << ").\n";
  return s.str();
}
CGRect bodyOf(CGImageRef image) {
  auto b = pixels(image);
  return alphaBounds(b.data(), int(CGImageGetWidth(image)), int(CGImageGetHeight(image)), 128);
}

// --- Finder tile (single still image) --------------------------------------
// The Dock drops the image itself: when Finder quits it calls -[Tile
// removeReplacementAppImage] on Finder's tile, and a recreated tile starts with
// Apple's image (-[Tile setImage:]). Both are hooked to put the replacement back.

namespace finder {
CGImageRef expected = nullptr; id targetTile = nil; CGRect referenceBounds = CGRectNull; std::string imagePath;
Method removeMethod = nullptr, imageMethod = nullptr; IMP originalRemove = nullptr, originalImage = nullptr;
bool ours = false; // our own calls go through the hooks too
unsigned long reapplied = 0;

bool isFinder(id tile) {
  return msg<bool>(tile, "isKindOfClass:", cls("DOCKDesktopTile")) &&
         text(msg(tile, "bundleIdentifier")) == "com.apple.finder";
}
void apply(id tile) {
  ours = true; msg<void>(tile, "setReplacementAppImage:", (id)expected); ours = false;
  msg<void>(cls("CATransaction"), "flush");
  targetTile = tile;
}
void removed(id self, SEL cmd) {
  Call call;
  ((void(*)(id, SEL))originalRemove)(self, cmd);
  if (!ours && expected && isFinder(self)) try { apply(self); reapplied++; } catch (...) {}
}
void imageSet(id self, SEL cmd, id image) {
  Call call;
  ((void(*)(id, SEL, id))originalImage)(self, cmd, image);
  if (!ours && expected && isFinder(self)) try {
    if (self != targetTile || !equal(currentImage(self), expected)) { apply(self); reapplied++; }
  } catch (...) {}
}
void hook(id tile) {
  if (removeMethod) return;
  auto remove = class_getInstanceMethod(object_getClass(tile), sel_registerName("removeReplacementAppImage"));
  auto image = class_getInstanceMethod(object_getClass(tile), sel_registerName("setImage:"));
  need(remove && image, "Unsupported Dock: missing tile image methods");
  removeMethod = remove; originalRemove = method_setImplementation(remove, (IMP)removed);
  imageMethod = image; originalImage = method_setImplementation(image, (IMP)imageSet);
}
void unhook() {
  for (auto [method, original, ours_] : {std::tuple{removeMethod, originalRemove, (IMP)removed}, std::tuple{imageMethod, originalImage, (IMP)imageSet}})
    if (method) {
      need(method_getImplementation(method) == ours_, "Another plug-in changed Dock tile handling; refusing to overwrite it");
      method_setImplementation(method, original);
    }
  removeMethod = imageMethod = nullptr; originalRemove = originalImage = nullptr;
}
bool hooked() {
  return removeMethod && method_getImplementation(removeMethod) == (IMP)removed &&
         imageMethod && method_getImplementation(imageMethod) == (IMP)imageSet;
}
void check(id tile) {
  need(expected && targetTile == tile, "No active Finder tile theme in this Dock process; set again");
  need(equal(currentImage(tile), expected), "Finder Dock layer no longer matches the replacement");
  need(hooked(), "Finder tile hook is inactive");
}

void execute(const std::string &command, const char *path, std::ostringstream &report) {
  auto tile = tileOfType("finder");
  need(isFinder(tile), "Finder identity mismatch");
  if (command == "set") {
    if (expected && imagePath == path) try { // already on: nothing to redo
      check(tile);
      report << "PASS: Finder Dock layer already matches the replacement.\n"; return;
    } catch (const std::exception &) {}
    auto input = loadImage(path); auto reference = savedOriginal(tile);
    auto replacement = fitted(input, reference); CGImageRelease(input);
    supports(tile, "setReplacementAppImage:");
    if (expected) CGImageRelease(expected);
    expected = replacement; imagePath = path; referenceBounds = bodyOf(reference);
    hook(tile); apply(tile);
    need(equal(currentImage(tile), replacement), "Live layer differs from replacement");
    report << "PASS: Finder Dock layer matches replacement pixels exactly.\n"
           << bodyLine("Rendered body", bodyOf(currentImage(tile)))
           << bodyLine("Fitted to original body", referenceBounds);
  } else if (command == "verify") {
    check(tile);
    report << "PASS: Finder Dock layer matches replacement pixels exactly; kept across "
           << reapplied << " Dock resets.\n";
  } else if (command == "restore") {
    if (!expected) { report << "PASS: Finder Dock layer was not themed.\n"; return; }
    unhook();
    auto original = CGImageRetain(savedOriginal(tile));
    ours = true; msg<void>(tile, "removeReplacementAppImage"); ours = false;
    msg<void>(cls("CATransaction"), "flush");
    bool ok = equal(currentImage(tile), original); CGImageRelease(original);
    CGImageRelease(expected); expected = nullptr; targetTile = nil; imagePath.clear();
    need(ok, "Restore verification failed");
    report << "PASS: Finder Dock layer restored to its saved original pixels.\n";
  } else throw std::runtime_error("Unknown command for finder: " + command);
}
} // namespace finder

// --- Trash tile (empty/full, with a state hook) ----------------------------

namespace trash {
id target = nil; CGImageRef replacements[2] = {nullptr, nullptr}; std::string imagePath;
Method changeMethod = nullptr; IMP originalChange = nullptr; std::string error;

bool full(id tile) {
  auto iv = class_getInstanceVariable(object_getClass(tile), "_trashFull");
  need(iv && std::string(ivar_getTypeEncoding(iv)) == "B", "Unsupported Trash state field");
  bool value = false; memcpy(&value, (char*)tile + ivar_getOffset(iv), sizeof(value)); return value;
}
void apply() {
  need(target && replacements[0] && replacements[1], "No active Trash theme");
  msg<void>(target, "setReplacementAppImage:", (id)replacements[full(target)]);
  msg<void>(cls("CATransaction"), "flush");
}
void change(id self, SEL cmd, bool value) {
  Call call;
  ((void(*)(id, SEL, bool))originalChange)(self, cmd, value);
  if (self == target) try { apply(); } catch (const std::exception &e) { error = e.what(); }
}
void verify() {
  need(error.empty(), error);
  need(target && target == tileOfType("trash", cls("DOCKTrashTile")), "No active Trash theme in this Dock process");
  need(equal(currentImage(target), replacements[full(target)]), "Trash pixels do not match the current empty/full Oxygen image");
  need(changeMethod && method_getImplementation(changeMethod) == (IMP)change, "Trash state hook is inactive");
}
void restore() {
  if (changeMethod) {
    need(method_getImplementation(changeMethod) == (IMP)change, "Another plug-in changed Trash handling; refusing to overwrite it");
    method_setImplementation(changeMethod, originalChange); changeMethod = nullptr; originalChange = nullptr;
  }
  if (target) {
    auto reference = CGImageRetain(savedOriginal(target));
    msg<void>(target, "removeReplacementAppImage");
    bool same = equal(currentImage(target), reference); CGImageRelease(reference);
    need(same, "Original Trash pixels were not restored");
    msg<void>(target, "release"); target = nil;
  }
  for (auto &image : replacements) { if (image) CGImageRelease(image); image = nullptr; }
  error.clear(); imagePath.clear(); msg<void>(cls("CATransaction"), "flush");
}
void execute(std::string cmd, const char *path, std::ostringstream &out) {
  if (cmd == "set") {
    if (target && imagePath == path) try { verify(); cmd = "verify"; } catch (const std::exception &) {}
  }
  if (cmd == "set") {
    auto tile = tileOfType("trash", cls("DOCKTrashTile"));
    auto method = class_getInstanceMethod(object_getClass(tile), sel_registerName("changeState:"));
    need(method, "Missing Trash state method");
    char *argType = method_copyArgumentType(method, 2); std::string type = argType ? argType : ""; free(argType);
    need(type == "B", "Unsupported Trash state method signature");
    CGImageRef prepared[2] = {nullptr, nullptr};
    try {
      for (int i = 0; i < 2; i++) {
        auto source = loadImage(fs::path(path) / (i ? "user-trash-full" : "user-trash") / "256.png");
        auto ref = loadImage(fs::path("/System/Library/CoreServices/Dock.app/Contents/Resources") / (i ? "trashfull@2x.png" : "trashempty@2x.png"));
        prepared[i] = fitted(source, ref); CGImageRelease(source); CGImageRelease(ref);
      }
    } catch (...) { for (auto image : prepared) if (image) CGImageRelease(image); throw; }
    if (target) restore();
    target = msg(tile, "retain"); replacements[0] = prepared[0]; replacements[1] = prepared[1]; imagePath = path;
    changeMethod = method; originalChange = method_setImplementation(method, (IMP)change);
    try { apply(); verify(); } catch (...) { restore(); throw; }
  } else if (cmd == "test-states") {
    verify(); bool initial = full(target);
    try {
      msg<void>(target, "changeState:", !initial); verify();
      need(full(target) != initial, "Trash state did not change");
      msg<void>(target, "changeState:", initial); verify();
    } catch (...) { msg<void>(target, "changeState:", initial); throw; }
    out << "PASS: both empty/full images verified via Dock state changes; original state restored; no files touched.\n";
  } else if (cmd == "verify") {
    verify();
  } else if (cmd == "restore") {
    if (!target) { out << "PASS: Dock Trash was not themed.\n"; return; }
    restore();
    out << "PASS: stock Trash restored; state hook removed.\n"; return;
  } else throw std::runtime_error("Unknown command for trash: " + cmd);
  out << "PASS: Dock Trash is Oxygen " << (full(target) ? "full" : "empty")
      << "; live pixels match; empty/full state hook active.\n";
}
} // namespace trash


} // namespace

// args: KIND COMMAND [PATH]; kind is "finder" or "trash".
void runtime::handle(const std::vector<std::string> &args, std::ostringstream &out) {
  need(args.size() == 3, "usage: KIND COMMAND PATH");
  if (args[0] == "finder") finder::execute(args[1], args[2].c_str(), out);
  else if (args[0] == "trash") trash::execute(args[1], args[2].c_str(), out);
  else throw std::runtime_error("Unknown tile kind: " + args[0]);
}
// Released with nothing hooked, the image unloads itself (unload.h).
static int readyToUnload() { return !finder::removeMethod && !finder::imageMethod && !trash::changeMethod; }
void runtime::release() {
  std::ostringstream ignored;
  if (finder::expected) finder::execute("restore", "", ignored);
  else finder::unhook();
  if (trash::target) trash::restore();
  if (readyToUnload()) runtime::unload(mak4_calls(), readyToUnload);
}
