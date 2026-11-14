/* Shared service-directory and libnotify channel for panel fade windows and status. */
#ifndef MAK4_DOCK_FADE_CHANNEL_H
#define MAK4_DOCK_FADE_CHANNEL_H

#include <stddef.h>

#define MAK4_FADE_OVERVIEW_NAME "user.%u.org.mak4.panel.overview"

#ifdef __cplusplus
extern "C" {
#endif

void mak4_fade_channel_name(char *name, size_t size);
int mak4_fade_channel_path(char *path, size_t size, const char *leaf);
int mak4_fade_channel_publish(const char *data, size_t length);
int mak4_fade_channel_read(char *buf, size_t size, size_t *length);
int mak4_fade_channel_write_status(const char *text);

#ifdef __cplusplus
}
#endif

#endif
