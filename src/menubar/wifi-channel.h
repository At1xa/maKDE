#ifndef MAK4_WIFI_CHANNEL_H
#define MAK4_WIFI_CHANNEL_H

/* Requires stdint.h. Main-thread control, concurrent post from CoreWLAN. */
struct mak4_wifi_channel;
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_wifi_channel *mak4_wifi_channel_create(void);
void mak4_wifi_channel_destroy(struct mak4_wifi_channel *channel);
uint32_t mak4_wifi_channel_start(struct mak4_wifi_channel *channel);
void mak4_wifi_channel_stop(struct mak4_wifi_channel *channel);
uint32_t mak4_wifi_channel_session(struct mak4_wifi_channel *channel);
void mak4_wifi_channel_follow(struct mak4_wifi_channel *channel,
    const char *name);
void mak4_wifi_channel_clear(struct mak4_wifi_channel *channel);
/* True when the caller must schedule a main-thread drain. */
int mak4_wifi_channel_post(struct mak4_wifi_channel *channel, uint32_t session,
    const char *name, int level);
/* Rearm before taking, so a concurrent report schedules another drain. */
void mak4_wifi_channel_rearm(struct mak4_wifi_channel *channel);
int mak4_wifi_channel_take(struct mak4_wifi_channel *channel, int *level);
/* Coalesce reads; begin clears only the named queued session. */
int mak4_wifi_channel_request_read(struct mak4_wifi_channel *channel,
    uint32_t session);
int mak4_wifi_channel_begin_read(struct mak4_wifi_channel *channel,
    uint32_t session);
#ifdef __cplusplus
}
#endif
#endif
