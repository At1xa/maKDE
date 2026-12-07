KWin backdrop rendering and validation.

## Synopsis

**mak4 -p** **blur** [*STRENGTH* | **off**]

**mak4 -p** **noise** [*STRENGTH*]

**mak4 -p** **contrast** [**1|0|reset** | *CONTRAST* *INTENSITY* *SATURATION*]

`scripts/windowserver kawase-on` [*STRENGTH SATURATION NOISE*]

`scripts/windowserver kawase-off|kawase-status|kawase-trace`

## Description

The panel uses KWin 6.8's dual Kawase backdrop blur behind translucent panel
artwork.
Tune blur, noise and contrast with **mak4 -p blur**, **mak4 -p noise** and
**mak4 -p contrast**, or disable blur with **mak4 -p blur off**.

- **BlurStrength**: 1 to 15 (default 15, JSON `blurStrength`).
- **Saturation**: 100 to 500 (default 150, JSON `saturation`).
- **NoiseStrength**: 0 to 14 (default 5, JSON `noiseStrength`).

The hook replaces only admitted Gaussian backdrop chains headed by the panel's
named `mak4.panel.kawase` filter at capture scale 1.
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
[Overview tasks](../../todo/overview.md).

### Panel material

`src/menubar/panel-material.c` owns one WindowServer-aware backdrop layer
through a replacement provider installed before the visual-effect view updates.
`mak4_panel_material_install()` admits AppKit UUID
`84d3429a-075d-366d-95d1-36b2d44e8b5d`, QuartzCore UUID
`6564b206-0813-35d3-bdb4-91a27b734190`, the implementation ivar and method
encodings before installing.
`mak4_panel_material_configure()` updates filters and the compact mask layer;
native material and tint layers are never constructed.

Run **make test-panel-material AUTO_INSTALL=0** to check provider, backdrop and
mask disposal and repeated geometry or appearance changes.

### Native contract

The admitted QuartzCore UUID is `5b8ceda1-6957-3595-9775-333dde684699`.
Installation validates exact instructions and call sites in
`src/menubar/kawase.c`:

- **`CA::OGL::emit_filter`**: Matches `mak4.panel.kawase` Gaussian nodes from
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
Each downsample level keeps at least one texel, and the last pass draws inside
QuartzCore's clip while every level covers the full region.

### Texture ownership

Intermediate textures reuse per-queue allocations rounded up to 64 texels, with
each level clamped to its corner.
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
scripts/windowserver kawase-status
scripts/windowserver kawase-trace
```

Regression probes:

- **make probe-kawase-hook**: Own-process CARenderer checks for panel blur,
  saturation, noise, partial redraw, P3 output and stock-identical negative
  cases (plain Gaussian, Liquid Glass, sub-1 capture scale).
- **make probe-blur-damage**: Live moving-layer damage probe verifying partial
  capture copies in `kawase-status`.
- **make probe-kawase-metal**: Metal passes against `scripts/kawase.h`.
- **make probe-panel-kwin** and **make probe-backdrop-kwin**: Read-only live
  comparisons (require screen capture).
- **make probe-blur-cost**: Controlled GPU cost comparison.

## Files

- `src/menubar/kawase.c`: WindowServer and QuartzCore integration and GPU passes.
- `src/menubar/panel-background.c`: Artwork composition and material setup.
- `src/menubar/panel-material.c`: Panel backdrop, filters and mask lifecycle.
- `scripts/kawase.h`: KWin reference model.

## See Also

- [Mak4](../Commands/Mak4.md)
- [Overview tasks](../../todo/overview.md)
- [Panel](Panel.md)
- [implementation map](Implementation.md)
- [native analysis](Research.md)
