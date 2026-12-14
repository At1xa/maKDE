/*
 * The Dock minimize target among the panel windows: host answers viewIn:,
 * windows is its window array, background its panel background and current
 * the indices of windows on the current Spaces (may be nil).
 */
CFDataRef mak4_minimize_targets_query(id host, id windows, id background,
                                      id current, CFDataRef request)
	CF_RETURNS_RETAINED;
