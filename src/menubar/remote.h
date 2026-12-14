/* Requires CoreFoundation and objc/runtime.h. */
id mak4_remote_channel(const char *name);
id mak4_remote_encode(id value);
id mak4_remote_decode(id text);
void mak4_remote_publish(const char *kind, id message);
void mak4_remote_announce(id object);
void mak4_remote_popup(id message);
id mak4_remote_own_port(void);
int mak4_remote_command(id name, const char *verb, id argument);
