/* Requires stddef.h. Shared channel for panel fade windows and status. */
#define MKD_FADE_OVERVIEW_NAME "user.%u.org.makde.panel.overview"

void mkd_fade_channel_name(char *name, size_t size);
int mkd_fade_channel_path(char *path, size_t size, const char *leaf);
int mkd_fade_channel_publish(const char *data, size_t length);
int mkd_fade_channel_read(char *buf, size_t size, size_t *length);
int mkd_fade_channel_write_status(const char *text);
