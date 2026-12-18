Admit loaded native images by Mach-O UUID.

## Synopsis

`int mkd_image_uuid(const void *image, size_t size, const uint8_t expected[16]);`

`int mkd_symbol_uuid(const void *symbol, const uint8_t expected[16]);`

## Description

**mkd_image_uuid** accepts a bounded Mach-O 64-bit image header and command region.
The parser requires exactly one matching UUID command and validates the complete
command region before accepting the image.
Truncated, oversized, unaligned or duplicate commands fail admission.

**mkd_symbol_uuid** obtains the loaded image containing a symbol through **dladdr**.
The dynamic loader supplies that image's header and command region.
The bounded parser then checks the UUID and command layout.
A missing symbol or image fails admission.

The WindowServer adapter uses this C module before resolving native retirement
routines. AppKit method admission uses the same reader before installing title
producer hooks. Instruction admission remains separate from image admission.

## Verification

**make test-menubar-contracts** (`tests/binary-contract.c`) covers matching
UUIDs, all truncated fixture lengths, mismatches, duplicate UUIDs and invalid
command sizes or counts.

The native gate and companion probes exercise admission against the installed
SkyLight image before applying and restoring their own-process patches.

## See Also

- [Menu Outputs](../Internals/Menu-Outputs.md)
- [Menu Companions](../Internals/Menu-Companions.md)
- [Code Page](Code-Page.md)
