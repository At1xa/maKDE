# NAME

mak4-hosted-input - WindowServer input and composition contracts for hosted sources

# SYNOPSIS

`research/tools/windowserver input-on|input-off|input-status`

`research/local/hidden-input/mirror [-s]`

`research/local/hidden-input/window-alpha-probe`

# DESCRIPTION

Production tray and Global Menu sources sit over their visible slots at system
alpha zero and client alpha one. The panel hosts their layer contexts; WindowServer
delivers their native pointer events. On each Space only the front application's
menu source is placed; the others stay offscreen. A placed menu source sets its
window event shape to the titles, so its leading padding passes clicks to the panel
(`SLSSetWindowEventShape`; `research/tools/hidden-shape-input-probe.mm`). `panel on` enables the WindowServer hit-test hook with `input-on`;
`panel off` disables it after source restoration with `input-off`.

The host pushes changed tray and menu frames through each owner's existing control port
without requesting a reply. Unchanged layouts send nothing. Owners move sources
to these frames. Hidden slots and Mission Control disable source input while
keeping the window mapped and its hosted context intact.
Source frames follow the current Space and the panel's quantized floating poses.
Tray popup, global-monitor, menu tracking and accessibility paths use these frames
without synchronous placement queries. A source is suppressed before it moves onto the screen.

The admitted SkyLight UUID is `995bcbdd-5656-3d16-bfa1-0ab357c2a13e`.
`WSWindowHitTest` at `0x185dde828` rejects system alpha below 0.05 with result 9,
empty drawn content with result 8, and per-pixel alpha below 0.05 with result 10.
The hook admits those rejections for windows tagged with bit 61, subject to its
geometry and click-through checks. Explicit event regions retain their native
inside/outside results, including when the system-alpha check precedes them.

The companion hook at `WSWindowSetROTags` (`0x185dd7098`) preserves native tag
processing, then applies system alpha zero through WindowServer's internal
`CGXWindow::set_window_list_system_alpha` (`0x185dd7a54`). Clients only set tag
bit 61. Original alpha and owner/window identity are retained for tag removal or
`input-off`; closed or replaced windows are skipped during restoration.
`input-status` reports both the system field and native effective-alpha getter
for live suppressed sources. Both must be zero.

The setter itself is wrapped as well. Space and full-screen transitions
(`PKGTransactionSetWindowSystemAlpha`), `update_menu_bar_alpha_on_space` and the
status-item list code set system alpha on the windows they manage. After the
original returns, a tagged window left above zero is set back to zero on the same
call, before WindowServer composes again; `input-status` counts these as held
sets. `input-on` also walks `WSFindWindow`'s window list (`*sessionControlRef`
`0x1e7090338`, +0x20, +0x90; windows at +0x38, count at +0x40) and suppresses
windows already tagged, as a replaced runtime image's `input-off` restores their
alpha before the new image installs.

`WSWindowGetEffectiveAlpha` at `0x185de68f0` multiplies client alpha at window
offset `0x190`, system alpha at `0x194`, and Space alpha at `0x198`, clamping the
product to zero through one. The instruction sequence, including its clamp,
is authoritative where decompiler output omits the upper bound.
`window-alpha-probe` checks the admitted image and entry instructions before
calling this getter on synthetic fields in its own process. Seven cases cover
each zero factor, multiplication, and both clamp bounds. It does not test
rendering, hosted-context visibility, or event delivery.

`SLSSetWindowListSystemAlpha` at `0x185cba8f4` sends window IDs and float alphas
to WindowServer. Its dispatcher at `0x185d43c80` requires connection rights that
ordinary source owners lack; the client call can return zero without applying
the change. Suppression therefore runs inside WindowServer. The internal setter
calls `update_alphas` with the client and Space values retained.
`CGXWindow::alpha_at_point` at `0x185dd7880` multiplies the same three fields;
changing system alpha therefore needs the hosted-input hook too.

The mirror probe first exports a source with the production
`remoteSurface::context` helper. It rejects a missing desktop screen or a zero
context. A three-second control phase places the source offscreen and
shows only its CALayerHost mirror. The probe then suppresses the source, moves
it over the mirror for ten seconds, and counts source and slot clicks.
The mirror must remain visible and only the source must receive those clicks.
No desktop or context means the mirror has not been tested. A zero click count
without clicks is not evidence of working native input.

# OPTIONS

`-s`
: Keep client alpha at one; WindowServer enforces system alpha zero through the
  hosted tag. The default also sets client alpha to zero through AppKit.
  Client-alpha mirror visibility is not established.

# FILES

`src/menubar/server-input.hpp`
: WindowServer hook and exact-build admission.

`research/tools/hidden-mirror-probe.mm`
: Own-window mirror and manual click probe. Both windows close on completion or
  failed setup. `MAK4_MIRROR_INJECTED` builds its asynchronous entry point for a
  probe inside mak4's own panel when the caller lacks desktop access. The panel's
  activation policy is preserved.

`research/tools/hidden-mirror-client.cpp`
: Signed client for the own-panel probe, using the existing injection loader.

`research/tools/hidden-shape-probe.mm`
: Own-panel native window-finder probe for an undrawn source's input inset.
  It posts no clicks and closes both test windows. The window-list alpha is a
  client-facing value; `input-status` supplies the server suppression evidence.

`tests/server-input.cpp`
: Thirteen checks of event regions, ignore-mouse policy, saved alpha and safe
  restoration using synthetic windows and CoreGraphics regions.

`research/tools/window-alpha-probe.cpp`
: Desktop-independent effective-alpha contract probe.

# EXIT STATUS

The mirror probe returns zero after observation, one for a missing context or
failed window setup operation, two for invalid arguments, and three when no
desktop screen is available. Zero does not certify visual correctness.

The alpha probe returns zero when all seven cases pass, one for a mismatch,
and two when the image or entry instructions are not admitted.

# EXAMPLES

Build the mirror probe:

```sh
clang++ -arch arm64e -std=c++17 -fobjc-arc -framework AppKit -framework QuartzCore \
  -F/System/Library/PrivateFrameworks -framework SkyLight \
  research/tools/hidden-mirror-probe.mm -o research/local/hidden-input/mirror
```

Build and run the alpha contract probe:

```sh
clang++ -arch arm64e -std=c++17 -O2 -framework CoreGraphics \
  -F/System/Library/PrivateFrameworks -framework SkyLight \
  research/tools/window-alpha-probe.cpp -o research/local/hidden-input/window-alpha-probe
research/local/hidden-input/window-alpha-probe
```

# SEE ALSO

[Implementation map](NOTES.md), [remaining work](../PANEL_CHECKLIST.md),
[tray contract](TRAY.md).
