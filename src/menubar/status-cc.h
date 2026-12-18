/* ControlCenter timer test seams (requires stdint.h). */
void mkd_status_cc_set_virtual_time_for_test(int enabled);
int mkd_status_cc_step_timers_for_test(uint64_t advance_ms);
