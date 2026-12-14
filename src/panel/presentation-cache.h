struct mkd_clock_label {
	CFStringRef date, time, label;
};
id mkd_panel_clock_label(struct mkd_clock_label *, CFStringRef, CFStringRef);
void mkd_panel_clock_label_clear(struct mkd_clock_label *);
