Update status assignment after a retired menu-output rebuild.

## Synopsis

`const char *mak4_menu_status_hook(uint32_t *site, const uint32_t original[4], struct mak4_menu_status *state, Mak4ServerPatch patch);`

`int mak4_menu_status_hook_owns(const uint32_t *site);`

`int mak4_menu_status_hooked(const uint32_t *site);`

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

`src/menubar/server-sky.c` and `src/menubar/server-sky.h` admit native routines, install the rebuild stub and own its executable continuation. The continuation survives hook removal until image unload, so an
in-flight native rebuild can still return through the original instructions.
The stub calls the original rebuild before updating status assignment.
The WindowServer runtime makes no client display requests.

## Verification

**make test-suite AUTO_INSTALL=0** runs `tests/menu-status-code.c`.
The test checks output and busy guards, update order, appearance, visibility and missing links.
The suite also verifies own-process execution across reinstall and removal.
The callbacks in this own-process fixture replace native routines.
The fixture does not establish live wake or recreation independence for every
hosted source.

Installed off/on and fullscreen reveal checks passed with the C module.
The installed status report showed zero native menu outputs and five retired
Space rebuilds updated. This observation does not prove all hosted-source transitions.

## See Also

- [Menu Outputs](../Internals/Menu-Outputs.md)
- [Status Lifecycle](../Internals/Status-Lifecycle.md)
- [Spaces](../Overviews/Spaces.md)
