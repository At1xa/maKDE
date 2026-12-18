/* Requires stddef.h, stdint.h and sys/types.h. */

enum {
	MKD_DRIFT_NONE,
	MKD_DRIFT_MATCH,
	MKD_DRIFT_DIFF
};

pid_t mkd_diag_exe_pid(const char *path);
int mkd_diag_ping_root(const char *sock_path, char *err, size_t err_sz);
int mkd_diag_ping_root_rss(const char *sock_path, char *err, size_t err_sz,
                           uint64_t *rss_bytes);
int mkd_diag_binary_drift(const char *self_path, const char *build_path);
int mkd_diag_bootarg_has(const char *args, const char *token);
void mkd_diag_format_uuid(const uint8_t uuid[16], char out[37]);
int mkd_diag_macho_uuid(const void *image, size_t size, uint8_t out[16]);
int mkd_diag_file_uuid(const char *path, uint8_t out[16]);
int mkd_diag_libval_disabled(const char *plist_path);
void mkd_diag_print_verbose(const char *self_path, const char *build_path);
