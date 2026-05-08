#ifndef MAK4_COMMAND_REPLY_H
#define MAK4_COMMAND_REPLY_H

#ifdef __cplusplus
extern "C" {
#endif
/* Valid until this thread stores another reply under the same name. */
const char *mak4_command_reply(const char *name, const char *text);
#ifdef __cplusplus
}
#endif
#endif
