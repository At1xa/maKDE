KWin backdrop rendering and validation.

## Synopsis

**mkd -p** **blur** [*STRENGTH* | **off**]

**mkd -p** **noise** [*STRENGTH*]

**mkd -p** **contrast** [**1|0|reset** | *CONTRAST* *INTENSITY* *SATURATION*]

`scripts/windowserver.lua kawase-on` [*STRENGTH SATURATION NOISE*]

`scripts/windowserver.lua kawase-off|kawase-status|kawase-trace`

## Description

The panel uses KWin 6.8's dual Kawase backdrop blur behind translucent panel
artwork.
Tune blur, noise and contrast with **mkd -p blur**, **mkd -p noise** and
**mkd -p contrast**, or disable blur with **mkd -p blur off**.
See [Configuration](Configuration.md) for all JSON keys and defaults.

- **BlurStrength**: 1 to 15 (default 15, JSON `blurStrength`).
- **Saturation**: 100 to 500 (default 150, JSON `saturation`).
- **NoiseStrength**: 0 to 14 (default 5, JSON `noiseStrength`).

The hook replaces admitted Gaussian backdrop chains headed by `makde.panel.kawase`.
HiDPI captures use scale 1 by default, or scale 0.5 when `NoiseStrength` is 0.
Trailing colour filters on that chain are skipped only after replacement
succeeds, because KWin's final pass supplies contrast, saturation, intensity
and noise.
Refused replacements, unmarked system backdrops (Control Center, Mission
Control, Spotlight, Liquid Glass and other apps), leading-colour chains and
ordinary content blurs keep QuartzCore's native pipeline.
Control Center, status-item and menu popups also keep native Apple Liquid Glass.

KWin blurs in the output's blending encoding directly on QuartzCore's
display-space capture.
The source region copies to logical resolution, downsamples, upsamples and
writes at device resolution with clamped sampling.
The final pass applies KWin's saturation matrix and repeating 256-by-256 noise
texture.
Mission Control's KDE Overview desktop blur is tracked separately in
[Overview tasks](../todo/overview.md).

### Panel material

`src/menubar/surface.c` owns one WindowServer-aware backdrop layer
through a replacement provider installed before the visual-effect view updates.
`mkd_panel_material_install()` admits AppKit UUID
`84d3429a-075d-366d-95d1-36b2d44e8b5d`, QuartzCore UUID
`6564b206-0813-35d3-bdb4-91a27b734190`, the implementation ivar and method
encodings before installing.
`mkd_panel_material_configure()` updates filters and the compact mask layer;
native material and tint layers are never constructed.

Run **make test-suite** (`tests/panel-background.c`) to check provider, backdrop and
mask disposal and repeated geometry or appearance changes.

### Native contract

The admitted QuartzCore UUID is `5b8ceda1-6957-3595-9775-333dde684699`.
Installation validates exact instructions and call sites in
`src/menubar/kawase.c`:

- **`CA::OGL::emit_filter`**: Matches `makde.panel.kawase` Gaussian nodes from
  admitted backdrop visitors and `filter_backdrop` callers.
- **`GaussianBlurFilter::render`**: Pairs the pending surface and radius with
  `CA::OGL::Context::blur_surface`.
- **`Context::array_flush` and `MetalContext::stop_encoders`**: Finish
  QuartzCore's current batch before Kawase passes use the command buffer.
- **`MetalContext::create_surface` and `Context::release_surface`**: Allocate
  and recycle the result surface; QuartzCore composes the result at zero radius.
- **`BlurFilter::DOD`**: Grows damage below a replaced Gaussian by KWin's
  `expandSize` on the `Updater::FilterOp::apply_filter` path.

Source captures stay read-only.
Intermediate passes `1..2*it-1` use a backward-cone dilated scissor derived from the composed destination rectangle.
Those passes shade only contributing texels under `MTLLoadActionDontCare`, while the final pass draws inside QuartzCore's clip.

### Texture ownership

Intermediate textures reuse per-queue allocations rounded up to 64 texels, preferring matching `cap.lay` layer keys.
Each pyramid entry pre-allocates reusable `MTLRenderPassDescriptor` objects, and command-buffer busy checks cache `_currentCommandEncoder` ivar offsets per class.
Level 0 retains the capture texture and refreshes only the native damage
bounding rectangle grown by one logical texel.
New captures or geometry changes perform a full copy.

Cache overflow or nonuniform capture scales fall back to QuartzCore's pipeline.
Disabling the hook restores original instructions while loaded continuations
stay mapped for active threads.
Final retirement releases capture references after GPU callbacks drain; see
[Server Retirement](Server-Retirement.md).

### Validation and debugging

Inspect live blur state and recent captures with:

```sh
scripts/windowserver.lua kawase-status
scripts/windowserver.lua kawase-trace
```

Validation checks:

- **make test-panel-ui**: Own-process CARenderer checks (`tests/panel-gpu.c`)
  for panel blur, saturation, noise, partial redraw and P3 output.
- **make test-runtime-unload**: Verifies WindowServer Kawase hook removal and
  unloading (`tests/runtime-unload.c`).

## Files

- `src/menubar/kawase.c`: WindowServer and QuartzCore integration and GPU passes.
- `src/menubar/panel-background.c`: Artwork composition and material setup.
- `src/menubar/surface.c`: Panel backdrop, filters and mask lifecycle.

## See Also

- [Mkd](../Commands/Mkd.md)
- [Overview tasks](../todo/overview.md)
- [Panel](Panel.md)
- [implementation map](Implementation.md)
- [native analysis](Research.md)
