/* Shared IconServices cache access and measured fitting.
 * Requires stddef.h. */

#define MAK4_ICON_ERRSZ 256

struct mak4_icon_bytes {
	unsigned char *data;
	size_t len;
};

void mak4_icon_bytes_free(struct mak4_icon_bytes *b);
int mak4_icon_read(const char *p, struct mak4_icon_bytes *o, char *e,
                   size_t c);
int mak4_icon_write(const char *p, const unsigned char *d, size_t n, char *e,
                    size_t c);
int mak4_icon_main(int argc, char **argv, int is_app);
