Replace one executable code page while preserving its neighbours.

## Synopsis

`const char *mak4_code_page_patch(uint32_t *target, const uint32_t *words, size_t count, int *kernel_error);`

## Description

The caller admits the target image and instruction contract before patching.
The target must address readable code on one page and have instruction alignment.
The module checks alignment and patch bounds before comparing memory.
A zero-length patch succeeds without reading either pointer.

The C module copies the page into writable memory, changes the requested words,
and makes the copy executable before replacing the original mapping.
**mach_vm_remap** replaces the mapping under the VM map lock.
Instruction-cache invalidation precedes and follows replacement.
The caller executes outside the replaced page.

The return is null on success or a constant error message.
An optional *kernel_error* receives the remap error code, or zero.
Repeated unchanged patches perform no replacement.

## Verification

**make test-code-page AUTO_INSTALL=0** checks executing replacement code,
unchanged neighbouring bytes, executable protection, invalid bounds and restoration.

**make probe-menu-gate AUTO_INSTALL=0** and
**make probe-menu-companions AUTO_INSTALL=0** check the admitted native SkyLight
pages in the probe process and restore their original bytes.

## See Also

- [Menu Outputs](../Internals/Menu-Outputs.md)
- [Menu Companions](../Internals/Menu-Companions.md)
- [Server Retirement](../Overviews/Server-Retirement.md)
