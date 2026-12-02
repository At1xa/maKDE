# menu-output(3)

Count menu outputs and request Space output recreation.

## Synopsis

`unsigned mak4_menu_output_count(void (*walk)(void (^)(void *)));`

`void mak4_menu_output_recreate(void (*walk)(void (^)(void *)));`

## Description

The caller supplies the admitted native managed-menu-Space walker.
Null Spaces are ignored.
The census counts non-null output pointers at Space offset `0x60`.
Recreation sets only the byte at Space offset `0xb2`.
The caller then invokes the native rebuild, which consumes that flag.

These offsets belong to SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.
The module runs inside WindowServer and makes no client display requests.
Native routine admission and rebuild invocation remain in `server-outputs.c`.

## Verification

**make test-menu-output AUTO_INSTALL=0** checks mixed output presence,
null Spaces, repeated recreation and preservation of every other fixture byte.

**make probe-menu-gate AUTO_INSTALL=0** checks native gate execution and
restoration in the probe process.

## See Also

- [menu-outputs(9)](menu-outputs.9)
- [code-page(3)](code-page.3)
