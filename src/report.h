/* Requires stdint.h and sys/types.h. */
#define MKD_REP_MAXPROCS 256
struct mkd_report {
	unsigned long long peak;
	pid_t seen[MKD_REP_MAXPROCS];
	int nseen, header_printed, colour, verbose;
};
void mkd_report_init(struct mkd_report *);
int mkd_report_row(struct mkd_report *, const char *, int, char *const[]);
int mkd_report_realtime(struct mkd_report *, uint64_t);
