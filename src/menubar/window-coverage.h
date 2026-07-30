/* Requires CoreGraphics. Descriptors use CGWindowList dictionary keys. */
#ifndef MAK4_WINDOW_COVERAGE_H
#define MAK4_WINDOW_COVERAGE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Client processes only; never call this query in WindowServer. */
CFArrayRef mak4_coverage_windows(void) CF_RETURNS_RETAINED;
int mak4_window_covers(CFDictionaryRef info, CGRect region,
    double primary_height);
int mak4_windows_cover(CFArrayRef windows, CGRect region,
    double primary_height);

#ifdef __cplusplus
}
#endif
#endif
