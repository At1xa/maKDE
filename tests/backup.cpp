// Icon-cache backup files (src/iconcache.hpp): write() stores NAME.gz, read() returns
// the original bytes, accepts an uncompressed legacy NAME and rejects a truncated archive.
#include "../src/iconcache.hpp"
#include "check.hpp"

int main() {
    char pattern[] = "/tmp/mak4-backup-test.XXXXXX";
    auto dir = fs::path(mkdtemp(pattern));
    fs::create_directory(dir / "original");
    auto p = dir / "original/a.isdata";
    Bytes a(1 << 20, 42), b(65537, 99);

    write(p, a);
    check::that(!fs::exists(p) && fs::exists(p.string() + ".gz"), "write() stores only the compressed NAME.gz");
    check::that(read(p) == a && read(p.string() + ".gz") == a, "read() by either name returns the original 1 MiB");
    write(p, b);
    check::that(read(p) == b, "a second write() replaces the first");
    { std::ofstream legacy(p, std::ios::binary); legacy << "legacy"; }
    check::that(read(p) == Bytes({'l', 'e', 'g', 'a', 'c', 'y'}), "an uncompressed legacy NAME takes precedence");
    fs::remove(p);
    fs::resize_file(p.string() + ".gz", 20);
    bool rejected = false;
    try { read(p); } catch (const std::exception &) { rejected = true; }
    check::that(rejected, "a truncated archive is rejected");

    fs::remove_all(dir);
    return check::finish("Icon-cache backup");
}
