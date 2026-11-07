#ifndef MAK4_REMOTE_H
#define MAK4_REMOTE_H

/*
 * Requires CoreFoundation, stdint.h and objc/runtime.h.
 *
 * Messages from owner runtimes to the panel host: its message port, with a
 * distributed notification when the port cannot be reached. Strings returned
 * are autoreleased NSStrings. MAK4_PANEL_CHANNEL keeps a disposable owner (a
 * test) apart from the session's panel host.
 */
#ifdef __cplusplus
extern "C" {
#endif

id mak4_remote_channel(const char *name);
/* JSON text of value, or 0. */
id mak4_remote_encode(id value);
/* The JSON value of text, or 0. */
id mak4_remote_decode(id text);
/* A tray or menu surface message. */
void mak4_remote_publish(const char *kind, id message);
/* Menu bounds ("PID END") or an amount-free wake-up ("PID rSPACE"). */
void mak4_remote_announce(id object);
/* The Core Animation context of window, shown, or 0. */
uint32_t mak4_remote_context(id window);
/* The control port of the image this is linked into: runtimes load from
 * content-hashed copies, so only the runtime itself knows the name. */
id mak4_remote_own_port(void);
/* One command to a runtime's control port, without waiting for a reply. */
int mak4_remote_command(id name, const char *verb, id argument);

#ifdef __cplusplus
}
#endif
#endif
