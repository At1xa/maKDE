# MAK4-BLUR(7)

## NAME

mak4-blur - KWin backdrop rendering and validation

## SYNOPSIS

`mak4 panel on|off|status`

`research/tools/windowserver kawase-on [STRENGTH SATURATION NOISE]`

`research/tools/windowserver kawase-off|kawase-status|kawase-trace`

## DESCRIPTION

The WindowServer runtime implements KWin 6.8's dual Kawase backdrop blur.
BlurStrength ranges from 1 to 15 (default 15), Saturation from 100 to 500
(default 150), and NoiseStrength from 0 to 14 (default 5). Panel configuration
uses `blurStrength`, `saturation` and `noiseStrength`; panel startup passes
these settings to the runtime.

The hook replaces admitted Gaussian backdrop chains, including system materials
that reach those callers. Later colour filters are skipped only after KWin's
replacement succeeds, since its final pass supplies saturation and noise.
Refused replacements and chains with colour filters before the Gaussian keep
the native chain. Ordinary content blurs retain QuartzCore's
pipeline. Mission Control's overview blur takes a separate, unidentified path
and remains native.

KWin blurs in the output's blending encoding. The passes operate directly on
QuartzCore's display-space capture and preserve its pixel format. The source
region is copied to logical resolution, downsampled, upsampled and written at
device resolution with clamped sampling. The last pass applies KWin's saturation
matrix and repeating 256-by-256 noise texture.

KWin 6.8 has no backgroundcontrast effect. The panel's effect view uses a
Gaussian fallback with matching width, normalised edges and saturation when the
hook is inactive. The theme's translucent artwork and solid opacity twin are
composed over the backdrop.

### Native contract

The admitted QuartzCore UUID is `5b8ceda1-6957-3595-9775-333dde684699`.
Installation validates the exact instructions and private call sites used by
`src/menubar/server-kawase.mm`:

- `CA::OGL::emit_filter` identifies Gaussian nodes in backdrop chains from the
  admitted backdrop visitor and `filter_backdrop` callers.
- `GaussianBlurFilter::render` associates the pending surface and input radius
  with `CA::OGL::Context::blur_surface`.
- The capture-scale instruction makes backdrop captures use device resolution.
- `Context::array_flush` and `MetalContext::stop_encoders` finish QuartzCore's
  current batch before the Kawase passes use its command buffer.
- `MetalContext::create_surface` supplies the result surface with QuartzCore's
  format/usage flags; the original compositor consumes it with zero blur radius.
  `Context::release_surface` returns it to the native pool after composition.

Source captures are read-only. QuartzCore retains and damages them across frames.
Intermediate textures are reused per command queue. Regions too small for the
required downsample levels remain unblurred. Nonuniform or incompatible capture
scales retain QuartzCore's filter chain.

Disabling the hook restores the original instructions. Loaded continuations stay
mapped while a thread could still be executing them.

### Validation

Panel blur has passed live visual acceptance, including the panel edges.
Retain the algorithm/restore regression checks when changing the renderer:

| Command | Contract |
|---|---|
| `make probe-kawase-hook` | Own-process CARenderer: inactive/restored equivalence, backdrop rendering, saturation/noise, partial redraw, capture scale and P3 output |
| `make probe-kawase-metal` | Metal passes against the KWin mathematical model |
| `make probe-panel-kwin` | Read-only live panel comparison; requires screen capture |
| `make probe-backdrop-kwin` | Live strip comparison; its reference encoding still needs correction |
| `make probe-blur-cost` | GPU cost comparison on a controlled pattern |

These probes do not require stored desktop screenshots. GPU checks use local
patterns and the model in `research/tools/kawase.hpp`. Live probes need an
unlocked session and screen-capture access. The panel comparison reads artwork
from `MAK4_PANEL_ASSETS` or the checkout-relative `assets/oxygen-panel` directory.

`kawase-status` reports hook state, render/fallback counts, settings and GPU
timing. `kawase-trace` reports bounded recent capture and destination details.

## FILES

`src/menubar/server-kawase.mm` - WindowServer/QuartzCore integration and GPU passes.

`src/menubar/panel-background.hpp` - panel effect view, artwork and fallback filters.

`research/tools/kawase.hpp` - KWin reference model.

## SEE ALSO

[Panel tasks](../PANEL_CHECKLIST.md#kwin-blur),
[implementation map](NOTES.md), [native analysis](REA.md).
