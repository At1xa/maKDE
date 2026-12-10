Commands between a controller and a loaded menu runtime.

## Synopsis

`mak4_menu_control_listen(image, call)`

`mak4_control_name(path, pid)`

`mak4_control_send_image(path, pid, command, argument, reply)`

`mak4_control_send(endpoint, command, argument, reply)`

## Description

The menu control channel delivers commands on an owner's main run loop.
A request contains a command, a zero byte, an argument and a final zero byte.
The listener rejects missing terminators and extra trailing data before calling
the runtime.

- `mak4_menu_control_listen()`: Finds the image containing *image* and registers a local message port.
  Returns an owned port, or `NULL` when registration fails.
  The caller invalidates and releases the port during retirement.
  The reply returned by *call* must survive until the listener copies the reply.
  A null reply becomes an error response.

- `mak4_control_name()`: Returns an owned name in the form `org.mak4.menu.STEM.PID`.
  The stem is the UTF-8 basename of *path*, with a trailing `.dylib` removed.
  Invalid UTF-8, an empty basename or a nonpositive PID returns `NULL`.

- `mak4_control_send_image()`: Builds the endpoint name with the same function as the listener, then sends
  one request.

- `mak4_control_send()`: Sends one request to an explicit endpoint.

The send functions set *reply* to an owned data object on success and to `NULL`
on failure. A return value of `1` means delivery completed; `0` means no endpoint
exists. A negative result is a delivery error. The controller must not replay
a delivery error because the command may already have changed the runtime.

## Files

- `src/menubar/menu-control.h`: Listener registration declaration.

- `src/menubar/menubar-ipc.h`: Shared endpoint construction, client send and reply declarations.

- `src/menubar/menubar-ipc.c`: Endpoint framing, client delivery and main-loop listener.

## See Also

- [Mak4](../Commands/Mak4.md)
- [Research Index](../Overviews/Research-Index.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)
