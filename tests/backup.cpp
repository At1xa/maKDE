#include "../src/iconcache.hpp"
#include <cassert>
int main() {
  char pattern[] = "/tmp/mak4-backup-test.XXXXXX";
  auto dir = fs::path(mkdtemp(pattern));
  fs::create_directory(dir / "original");
  auto p = dir / "original/a.isdata";
  Bytes a(1 << 20, 42), b(65537, 99);
  write(p, a); assert(!fs::exists(p)); assert(read(p) == a);
  assert(read(p.string()+".gz") == a);
  write(p, b); assert(read(p) == b);
  { std::ofstream legacy(p, std::ios::binary); legacy << "legacy"; }
  assert(read(p) == Bytes({'l','e','g','a','c','y'}));
  fs::remove(p);
  fs::resize_file(p.string()+".gz", 20);
  bool rejected = false;
  try { read(p); } catch (const std::exception &) { rejected = true; }
  assert(rejected);
  fs::remove_all(dir);
  puts("PASS: compressed backup round-trip, replacement, legacy reads and truncated archive rejection.");
}
