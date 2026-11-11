#ifndef MAK4_NOTIFICATION_PADDING_H
#define MAK4_NOTIFICATION_PADDING_H

/* Requires stdint.h and stddef.h. Returns the unique instruction index
 * immediately after the revealed-height call, or zero if absent/ambiguous. */
size_t mak4_notification_padding(const uint32_t *text, size_t count);

#endif
