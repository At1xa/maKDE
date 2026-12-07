Update status assignment after a retired menu-output rebuild.

## Synopsis

`void mak4_menu_status_rebuild(struct mak4_menu_status *state, void *space);`

## Description

The C module runs after WindowServer rebuilds a menu Space.
A null Space, native busy flag, missing update routine or existing native output
leaves status state to Apple.

An outputless Space uses the current front connection and its AppMenuBarInfo.
The module calls the admitted native status update with the session's current
visibility, avoiding an extra visibility-change notification.
The module then writes the panel appearance before calling native status assignment.
The update count advances after assignment.

The module then selectively destroys an existing drawing context through the
admitted native destructor, frees its allocation and clears Space `+0xc8`.
An output or busy Space retains its context. Repeated updates release nothing
twice. The separate context counter counts actual releases.

The session visibility byte follows pointers at offsets `0x20`, `0xd8`, `8`
and `0`, then byte `0x34`.
A missing link selects hidden state.
Space output, busy and appearance fields are at `0x60`, `0xb3` and `0xa4`.
These contracts belong to SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.

`server-menu-status.c` and `server-menu-status.h` admit native routines.
The C `menu-status-code` module installs the rebuild stub and owns its executable
continuation. The continuation survives hook removal until image unload, so an
in-flight native rebuild can still return through the original instructions.
The stub calls the original rebuild before the C module.
The C module makes no client display requests.

## Verification

**make test-menu-status AUTO_INSTALL=0** checks output and busy guards,
update and assignment order, appearance, visibility and missing session links.
The callbacks in this own-process fixture replace native routines.
The fixture does not establish live wake or recreation independence for every
hosted source.

**make test-menu-status-code AUTO_INSTALL=0** executes an authenticated
own-process fixture through the hook, proving that original execution precedes
status assignment. Reinstall and removal preserve execution and original bytes.
**make probe-menu-gate AUTO_INSTALL=0** also runs the admitted native rebuild's
guarded path through the C hook and checks full page restoration.

Installed off/on and fullscreen reveal checks passed with the C module.
The installed status report showed zero native menu outputs and five retired
Space rebuilds updated. This observation does not prove all hosted-source transitions.

## See Also

- [Menu Outputs](../Internals/Menu-Outputs.md)
- [Status Lifecycle](../Internals/Status-Lifecycle.md)
- [Spaces](../Overviews/Spaces.md)
