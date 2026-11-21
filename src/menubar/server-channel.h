/* WindowServer vnode request channel and menubar runtime lifecycle.
 * Requires stdio.h. */

int mkd_kawase_execute(const char *cmd, FILE *out);
int mkd_kawase_retire_check(void);
int mkd_server_rearm(void);
int mkd_server_schedule_retire(void);
