/* Requires stdint.h, stdio.h and sys/types.h. */
#define MKD_REP_MAXPROCS 256
struct mkd_report {
	unsigned long long peak;
	pid_t seen[MKD_REP_MAXPROCS];
	uint64_t seen_rss[MKD_REP_MAXPROCS];
	pid_t cache_pid[MKD_REP_MAXPROCS];
	uint64_t cache_rss[MKD_REP_MAXPROCS];
	void *procs;
	size_t nprocs;
	FILE *out;
	uint64_t (*rss_fn)(pid_t);
	int procs_loaded, nseen, ncache, header_printed, colour, verbose;
};
void mkd_report_init(struct mkd_report *);
void mkd_report_free(struct mkd_report *);
void mkd_report_cache_rss(struct mkd_report *, pid_t, uint64_t);
int mkd_report_row(struct mkd_report *, const char *, int, char *const[]);
int mkd_report_realtime(struct mkd_report *, uint64_t);
