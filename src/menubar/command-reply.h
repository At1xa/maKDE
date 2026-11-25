#ifndef MAK4_COMMAND_REPLY_H
#define MAK4_COMMAND_REPLY_H

/* Valid until this thread stores another reply under the same name. */
const char *mak4_command_reply(const char *name, const char *text);
#endif
