# NAME

mak4-hosted-input - WindowServer input and composition contracts for hosted sources

# SYNOPSIS

`mak4 menubar input-on|input-off|input-status`

`research/local/hidden-input/mirror [-s]`

`research/local/hidden-input/window-alpha-probe`

# DESCRIPTION

Production tray sources sit over their visible slots at system alpha zero and
client alpha one. The panel hosts their layer contexts; WindowServer delivers
their native pointer events. Menu sources remain offscreen and use the pointer
relay. `panel on` enables the WindowServer hit-test hook with `input-on`;
`panel off` disables it after source restoration with `input-off`.

The host pushes changed tray frames through each owner's existing control port
without requesting a reply. Unchanged layouts send nothing. Owners move sources
to these frames and order them out when absent, hidden or in Mission Control.
Source frames follow the current Space and the panel's quantized floating poses.
Tray popup and global-monitor paths use these local frames without synchronous
placement queries. A source is suppressed before it moves onto the screen.

The admitted SkyLight UUID is `995bcbdd-5656-3d16-bfa1-0ab357c2a13e`.
`WSWindowHitTest` at `0x185dde828` rejects system alpha below 0.05 with result 9,
empty drawn content with result 8, and per-pixel alpha below 0.05 with result 10.
The hook admits those rejections for windows tagged with bit 61, subject to its
geometry and click-through checks. It does not suppress composition.

`WSWindowGetEffectiveAlpha` at `0x185de68f0` multiplies client alpha at window
offset `0x190`, system alpha at `0x194`, and Space alpha at `0x198`, clamping the
product to zero through one. The instruction sequence, including its clamp,
is authoritative where decompiler output omits the upper bound.
`window-alpha-probe` checks the admitted image and entry instructions before
calling this getter on synthetic fields in its own process. Seven cases cover
each zero factor, multiplication, and both clamp bounds. It does not test
rendering, hosted-context visibility, or event delivery.

`SLSSetWindowListSystemAlpha` at `0x185cba8f4` sends window IDs and float alphas
to WindowServer. Its server path, `CGXWindow::set_window_list_system_alpha`
at `0x185dd7a54`, calls `update_alphas` with the client and Space values retained.
`CGXWindow::alpha_at_point` at `0x185dd7880` multiplies the same three fields;
changing system alpha therefore needs the hosted-input hook too.

The mirror probe first exports a source with the production
`remoteSurface::context` helper. It rejects a missing desktop screen or a zero
context. A three-second control phase places the opaque source offscreen and
shows only its CALayerHost mirror. The probe then suppresses the source, moves
it over the mirror for ten seconds, and counts source and slot clicks.
The mirror must remain visible and only the source must receive those clicks.
No desktop or context means the mirror has not been tested. A zero click count
without clicks is not evidence of working native input.

# OPTIONS

`-s`
: Keep client alpha at one and set system alpha to zero. The default sets
  client alpha to zero through AppKit. System-alpha suppression preserves the
  live mirror and native delivery: the own-panel probe received 20 source clicks
  and zero slot clicks with a nonzero context. Client-alpha mirror visibility
  is not established.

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
