KWin backdrop rendering and validation.

## Synopsis

`mak4 -p 1|0|-s`

`scripts/windowserver kawase-on [STRENGTH SATURATION NOISE]`

`scripts/windowserver kawase-off|kawase-status|kawase-trace`

## Description

The panel uses KWin 6.8's dual Kawase backdrop blur behind translucent panel
artwork.
Adjust blur, noise and contrast with **mak4 -p blur**, **mak4 -p noise** and
**mak4 -p contrast**, or disable blur with **mak4 -p blur off**.

BlurStrength ranges from 1 to 15 (default 15), Saturation from 100 to 500
(default 150), and NoiseStrength from 0 to 14 (default 5). Panel configuration
uses `blurStrength`, `saturation` and `noiseStrength`; panel startup passes
these settings to the runtime.

The hook replaces only admitted Gaussian backdrop chains headed by the panel's
named `mak4.panel.kawase` filter at capture scale 1. Trailing colour filters on
that chain are skipped only after KWin's replacement succeeds, since its final
pass supplies contrast, saturation, intensity and noise. Refused replacements retain the native chain. Unmarked system backdrops
(Control Center, Mission Control, Spotlight, Liquid Glass, and other
applications) keep QuartzCore's native pipeline and capture scales. Chains
with colour filters before the Gaussian and ordinary content blurs also keep
the native pipeline.

Mission Control's KDE Overview desktop blur remains tracked under the future
standalone `overview` module ([Overview tasks](../../todo/overview.md)).

KWin blurs in the output's blending encoding. The passes operate directly on
QuartzCore's display-space capture and preserve its pixel format. The source
region is copied to logical resolution, downsampled, upsampled and written at
device resolution with clamped sampling. The last pass applies KWin's saturation
matrix and repeating 256-by-256 noise texture.

### Panel material

`src/menubar/panel-material.c` owns one backdrop layer through a replacement provider installed
before the visual-effect view first updates.
`mak4_panel_material_install()` validates AppKit UUID
`84d3429a-075d-366d-95d1-36b2d44e8b5d`, the implementation ivar and method
encodings before installing an instance provider.
`mak4_panel_material_configure()` updates filters and the mask.

Native material and tint layers
are never constructed. Geometry and mask updates reuse the owned backdrop;
appearance changes preserve the replacement provider.

The owned backdrop is WindowServer-aware, matching AppKit's native
behind-window material. QuartzCore UUID
`6564b206-0813-35d3-bdb4-91a27b734190` and the setter's complete Objective-C
encoding are admitted before installation. The property keeps capture
lifecycle with WindowServer across occlusion and window ordering.
The capture probe checks alpha-zero transitions and window ordering without
an explicit display refresh; the replacement matches the native reference.
No filter scanning,
hidden native tint layers or retry timer remains in this path.

The backdrop uses the admitted behind-window capture group, `scale` 1, and a
Gaussian filter named `mak4.panel.kawase` with normalised edges. The WindowServer
hook replaces this filter with KWin's passes when active. The panel owns a mask
layer with compact centre stretching and applies contrast and saturation through
its configured filter list. The theme's translucent artwork and solid opacity twin
compose over the backdrop.

`make test-panel-material AUTO_INSTALL=0` checks provider, backdrop and mask
disposal and repeated geometry, appearance and state changes without native
material construction. The capture probe compares the replacement against
the native capture group and verifies masked and unmasked pixels.

### Native contract

The admitted QuartzCore UUID is `5b8ceda1-6957-3595-9775-333dde684699`.
Installation validates the exact instructions and private call sites used by
`src/menubar/kawase.c`:

- `CA::OGL::emit_filter`: Identifies Gaussian nodes named `mak4.panel.kawase` in
  backdrop chains from the admitted backdrop visitor and `filter_backdrop` callers.

- `GaussianBlurFilter::render`: Associates the pending surface and input radius with
  `CA::OGL::Context::blur_surface`.

- `Context::array_flush` and `MetalContext::stop_encoders` — Finish QuartzCore's current batch before the Kawase passes use QuartzCore's
  command buffer.

- `MetalContext::create_surface`: Supplies the result surface with QuartzCore's format and usage flags; the
  original compositor consumes that surface with zero blur radius.

- `Context::release_surface`: Returns the result surface to the native pool after composition.

- `BlurFilter::DOD`: On the damage path from `Updater::FilterOp::apply_filter`, grows the damage
  under a replaced backdrop Gaussian by KWin's expandSize. KWin grows its repaints
  below a blur the same way; Apple's reach falls short of expandSize for small
  radii.

Source captures are read-only. QuartzCore retains and damages each capture
across frames.

The passes blur the capture clipped to the destination, as KWin blurs its
background rectangle. Each downsample level keeps at least one texel, so a
region thinner than the levels require is still blurred.

The last pass draws only inside the clip that QuartzCore composes. Every level
still covers the whole region, as in KWin.

### Popup materials

Control Center, status item, and menu popups preserve native Apple Liquid Glass;
`src/menubar/status.c` does not install a custom popup material over those popups.

### Texture ownership

Intermediate textures are reused per command queue at sizes rounded up to 64
texels. Each level fills a corner of its texture, and every tap is clamped to
that corner, as GL_CLAMP_TO_EDGE clamps a texture of the level's size.

Level 0 retains the capture texture and matches the native render layer,
source bounds, clipped region, logical size and capture scale. A matching
capture refreshes the bounding rectangle of the current native damage, grown
by one logical texel for bilinear sampling. The copy pass loads the existing
texture outside that rectangle. A new capture or changed geometry receives a
full copy. Every downsample and upsample level still covers the whole region.

A replaced capture reference lives through the current command buffer, whose
queue orders the reference after earlier users. Cache overflow on a new queue
keeps the native pipeline. Final runtime retirement releases capture references
after GPU callbacks drain; see [Server Retirement](Server-Retirement).

Nonuniform or incompatible capture
scales retain QuartzCore's filter chain.

Disabling the hook restores the original instructions. Loaded continuations stay
mapped while a thread could still be executing those continuations.

### Validation

Panel blur has passed live visual acceptance, including the panel edges.
Retain the algorithm and restoration regression checks when changing the
renderer:

- `make probe-kawase-hook`: Own-process CARenderer checks inactive, passive,
  and restored equivalence, marked panel backdrop rendering, saturation, noise,
  partial redraw, and P3 output. Negative checks verify that unmarked plain
  Gaussian, Liquid Glass (leading and trailing colour filters), and sub-1
  capture-scale backdrops stay pixel-identical to stock QuartzCore.
  A dirty-copy fixture supplies a known changed rectangle and compares the
  retained capture with a full redraw at strengths 1 and 15. Production uses
  the native gstate clip.

- `make probe-blur-damage`: Live native material over a moving layer in two disposable windows. Closes
  the windows and restores the foreground application. Inspect `kawase-status`
  for copied logical texels and partial-copy counts. The installed renderer
  recorded 13 partial copies in the controlled damage run.

- `make probe-kawase-metal`: Metal passes against the KWin mathematical model.

- `make probe-panel-kwin`: Read-only live panel comparison; requires screen capture.

- `make probe-backdrop-kwin`: Live strip comparison; the reference encoding still needs correction.

- `make probe-blur-cost`: GPU cost comparison on a controlled pattern.

These probes do not require stored desktop screenshots. GPU checks use local
patterns and the model in `scripts/kawase.h`. Live probes need an
unlocked session and screen-capture access. The panel comparison reads artwork
from `MAK4_PANEL_ASSETS` or the checkout-relative `assets/panel` directory.

`kawase-status` reports hook state, render and fallback counts and settings.
Capture-copy counters report copied logical texels, the full-copy
equivalent and the number of partial copies. `kawase-trace` reports bounded recent capture and destination details.

## Files

`src/menubar/kawase.c` - WindowServer/QuartzCore integration and GPU passes.

`src/menubar/panel-background.c` - artwork composition and material configuration.

`src/menubar/panel-material.c` - panel backdrop, filters and mask lifecycle.

`scripts/kawase.h` - KWin reference model.

## See Also

- [Mak4](Mak4)
- [Overview tasks](../../todo/overview.md)
- [Panel](Panel)
- [implementation map](Implementation)
- [native analysis](Research)
