struct mak4_clock_label {
	CFStringRef date, time, label;
};
id mak4_panel_clock_label(struct mak4_clock_label *, CFStringRef, CFStringRef);
void mak4_panel_clock_label_clear(struct mak4_clock_label *);
