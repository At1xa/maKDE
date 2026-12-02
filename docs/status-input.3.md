# status-input(3)

Decode forwarded status-item input.

## Synopsis

`src/menubar/status-input.h`

## Description

mak4_status_input_parse() decodes one text packet into a `mak4_status_input`.
The parser returns 1 on success and 0 on malformed input; failure leaves the
output unchanged. Parsing allocates no storage.

The legacy packet has six fields separated by single spaces:

```
IDENTITY TYPE X Y TIMESTAMP DELTAY
```

The extended packet appends six fields:

```
DELTAX CLICKS BUTTON FLAGS KEYCODE CHARS
```

- IDENTITY: A positive integer no greater than `INT64_MAX`.

- TYPE: An AppKit mouse, crossing, drag, keyboard, modifier or scroll event type
  supported by the status runtime.

- X, Y, TIMESTAMP, DELTAY, DELTAX — Finite numbers. The timestamp must be nonnegative.

- CLICKS, BUTTON, FLAGS, KEYCODE — Unsigned decimal fields bounded by their destination types.
  The key code must fit an unsigned short.

- CHARS: Up to 64 bytes encoded as hexadecimal pairs, or `-` for no characters.
  `charshex` borrows this final token from the input string, which must stay
  alive through event construction. Legacy packets have a null `charshex`.

Legacy packets default to one click, zero horizontal delta and no supplied
modifier flags. The runtime uses current process modifiers for those packets.
Extended packets supply their own modifier flags.

The status runtime rejects invalid packets before finding an item or sending
an event. UTF-8 interpretation remains part of Cocoa event construction.

## See Also

- [status-items(7)](status-items.7)
- [status-swiftui-probe(8)](status-swiftui-probe.8)
