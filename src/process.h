#ifndef MAK4_PROCESS_H
#define MAK4_PROCESS_H

/* Requires libproc.h, stdint.h and sys/proc.h. */
static inline uint64_t
mak4_process_birth(pid_t pid, int living)
{
	struct proc_bsdinfo info;

	if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) !=
	    sizeof(info) || (living && info.pbi_status == SZOMB))
		return 0;
	return info.pbi_start_tvsec * UINT64_C(1000000) +
	    info.pbi_start_tvusec;
}

#endif
