Commands between a controller and a loaded menu runtime.

## Synopsis

`mkd_menu_control_listen(image, call)`

`mkd_control_name(path, pid)`

`mkd_control_send_image(path, pid, command, argument, reply)`

`mkd_command_reply(name, text)`

## Description

The menu control channel delivers commands on an owner's main run loop.
A request contains a command, a zero byte, an argument and a final zero byte.
The listener rejects missing terminators and extra trailing data before calling
the runtime.

- `mkd_menu_control_listen()`: Finds the image containing *image* and registers a local message port.
  Returns an owned port, or `NULL` when registration fails.
  The caller invalidates and releases the port during retirement.
  The reply returned by *call* must survive until the listener copies the reply.
  A null reply becomes an error response.

- `mkd_control_name()`: Returns an owned name in the form `org.makde.menu.STEM.PID`.
  The stem is the UTF-8 basename of *path*, with a trailing `.dylib` removed.
  Invalid UTF-8, an empty basename or a nonpositive PID returns `NULL`.

- `mkd_control_send_image()`: Builds the endpoint name with `mkd_control_name()`, then sends
  one request to that endpoint.

- `mkd_command_reply()`: Copies *text* into the current thread's dictionary under
  `org.makde.reply.NAME` and returns the stored string.
  A formatted reply then outlives *call* until the listener copies the reply.
  The pointer stays valid until the same thread stores another reply under *name*.
  Null arguments or allocation failure return a static error string.

`mkd_control_send_image()` sets *reply* to an owned data object on success and to `NULL`
on failure. A return value of `1` means delivery completed; `0` means no endpoint
exists. A negative result is a delivery error. The controller must not replay
a delivery error because the command may already have changed the runtime.

## Files

- `src/menubar/menu-control.h`: Listener registration declaration.

- `src/menubar/command-reply.h`: Thread-local reply buffer declaration.

- `src/menubar/menubar-ipc.h`: Shared endpoint construction, client send, listener and reply declarations.

- `src/menubar/menubar-ipc.c`: Endpoint framing, client delivery, main-loop listener and reply storage.

## See Also

- [Mkd](../Commands/Mkd.md)
- [Research Index](../Overviews/Research-Index.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)
