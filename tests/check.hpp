// Minimal test helpers shared by every test program.
//
//   check::section("Clock");
//   check::equal(row.menu.x, 204, "menus start right after the tasks");
//   check::that(row.fits, "the row fits in 600 points");
//   return check::finish("Panel row");
//
// A failing `equal` prints what it got and what it expected, so a failure can
// be understood without reading the test's code.
#pragma once
#include <cstdio>
#include <sstream>
#include <string>

namespace check {

inline int passed = 0;
inline int failed = 0;

inline void section(const char *name) {
    printf("\n== %s\n", name);
}

inline void that(bool ok, const char *description) {
    printf("  %s  %s\n", ok ? "PASS" : "FAIL", description);
    if (ok) passed++; else failed++;
}

template <class Actual, class Expected>
void equal(const Actual &actual, const Expected &expected, const char *description) {
    bool ok = actual == expected;
    that(ok, description);
    if (!ok) {
        std::ostringstream text;
        text << "        got " << actual << ", expected " << expected;
        puts(text.str().c_str());
    }
}

// Prints the summary; use as main's return value.
inline int finish(const char *suite) {
    printf("\n%s: %d passed, %d failed\n", suite, passed, failed);
    return failed ? 1 : 0;
}

}
