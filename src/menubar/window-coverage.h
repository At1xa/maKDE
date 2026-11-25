/*
 * Requires CoreGraphics, stdint.h and sys/types.h. Descriptors use
 * CGWindowList dictionary keys.
 */
#ifndef MAK4_WINDOW_COVERAGE_H
#define MAK4_WINDOW_COVERAGE_H

/* Client processes only; never call this query in WindowServer. */
CFArrayRef mak4_coverage_windows(void) CF_RETURNS_RETAINED;
CFArrayRef mak4_space_coverage_windows(uint64_t space) CF_RETURNS_RETAINED;
int mak4_coverage_owner_eligible(pid_t pid);
CGRect mak4_coverage_region(CGRect panel, CGRect screen,
    const char *location, double distance);
double mak4_coverage_primary_height(void);
int mak4_coverage_needed(CFDictionaryRef configuration);
CFArrayRef mak4_background_coverage(CFDictionaryRef configuration)
    CF_RETURNS_RETAINED;
int mak4_window_covers(CFDictionaryRef info, CGRect region,
    double primary_height);
int mak4_windows_cover(CFArrayRef windows, CGRect region,
    double primary_height);

#endif
