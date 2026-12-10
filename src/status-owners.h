/* Status-owner discovery, batch adoption and parallel restore/status. */
int mak4_status_owners_apply(const char *, const char *, const char *,
                             const char *, int, char *const *);
int mak4_status_owners_restore(const char *, const char *, int, char *const *);
int mak4_status_owners_status(const char *, const char *, int, char *const *);
