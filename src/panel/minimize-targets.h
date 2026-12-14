/*
 * The Dock minimize target among the panel windows: host answers viewIn:,
 * windows is its window array, base_frames holds the panel base frames
 * (may be NULL), and current the indices of windows on the current Spaces
 * (may be nil).
 */
CFDataRef mak4_minimize_targets_query(id host, id windows,
                                      const CGRect *base_frames,
                                      size_t base_frame_count, id current,
                                      CFDataRef request) CF_RETURNS_RETAINED;
