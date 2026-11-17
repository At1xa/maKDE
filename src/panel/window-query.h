CFArrayRef mkd_window_descriptions(CFArrayRef) CF_RETURNS_RETAINED;
CFArrayRef mkd_window_descriptions_u32(const uint32_t *,
                                       size_t) CF_RETURNS_RETAINED;
CFArrayRef mkd_window_spaces(uint32_t);
int mkd_windows_have_space(const uint32_t *, size_t);
CFArrayRef mkd_space_window_ids(uint64_t);
int mkd_panel_input_region(uint32_t, CGRect);
int mkd_window_bounds(uint32_t, CGRect *);
