/* Requires stdint.h and sys/types.h. */
#define MAK4_REP_MAXPROCS 256
struct mak4_report {
	unsigned long long peak;
	pid_t seen[MAK4_REP_MAXPROCS];
	int nseen, header_printed, colour;
};
void mak4_report_init(struct mak4_report *);
int mak4_report_row(struct mak4_report *, const char *, int, char *const[]);
int mak4_report_realtime(struct mak4_report *, uint64_t);
