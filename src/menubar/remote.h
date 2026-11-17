/* Requires CoreFoundation and objc/runtime.h. */
id mkd_remote_channel(const char *name);
id mkd_remote_encode(id value);
id mkd_remote_decode(id text);
id mkd_remote_own_port(void);
int mkd_remote_command(id name, const char *verb, id argument);
