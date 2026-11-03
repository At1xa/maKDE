#ifndef MAK4_SERVER_CHANNEL_H
#define MAK4_SERVER_CHANNEL_H

#ifdef __cplusplus
extern "C" {
#endif
void mak4_server_channel_listen(int (*run)(const char *, const char *,
                                           const char *));
int mak4_server_channel_retire(int (*ready)(void));
int mak4_server_channel_closed(void);
void mak4_server_class_restore(void *value);
#ifdef __cplusplus
}
#endif
#endif
