Finder folder icon factories and bitmap records.

## Synopsis

**build/finder-contract-probe** *output-directory*

**make test-finder-contract test-icon-bitmap**

**make build/finder-factory-probe.dylib**

## Description

When KDE icon theming or Dolphin-style folder previews are active, this patch
replaces Finder's generic folder icons without applying macOS 27's rounded app
enclosure.
Other file types and custom icons keep native Finder rendering.

`src/finder/factory.c` replaces generic folder icons returned by the URL
initializers of `ISIconFactory`. The module resolves `initWithURL:`,
`initWithURL:options:` and `initWithURL:iconConfiguration:` by selector and checks
their complete Objective-C type encodings before installing any hook.
Configured `ISTypeIcon` results match only the exact `public.folder` type;
other types and subclasses retain their native icons.
Each callback receives an owned icon and returns an owned replacement.
Restoration puts back each original implementation still owned by the module.

Finder on macOS 27.2.1, build 26B131, requests icons through
`initWithURL:iconConfiguration:` and returns `ISTypeIcon` with `public.folder`.
The `ISTypeIcon type` accessor starts at `0x1975da6c8` and returns the stored
type identity without rendering. IconServices has arm64e UUID
`b66052f0-f10e-3df1-9269-ba14f15b9de1`; this method starts at unslid address
`0x197589ea4`. The URL-only initializer starts at `0x19758a25c` and the options
initializer at `0x19758a090`. Runtime resolution uses none of these addresses.

`src/icon-bitmap.c` recognizes version 5 and version 9 IconFoundation bitmap
records. Their headers occupy 36 and 48 bytes respectively.
Version 9 records contain a layer-data length before the scale and geometry.
The parser accepts integral dimensions, scale one or two, a complete payload
and no layer archive.

The parser matches two version 9 formats: 8-bit sRGB RGBA (`0x00200000`, 4
bytes per pixel) and 16-bit half-float RGBA (`0x00400201`, 8 bytes per pixel).
Extended sRGB half-float records preserve HDR headroom in the header.
Repainting preserves the matched header and writes from the pixel offset.
`mak4_icon_bitmap_rgba8` converts half-float or 8-bit records to premultiplied
8-bit RGBA for sizing audits.

IconFoundation on 26B131 has arm64e UUID
`a87e6580-3491-34a3-826d-f70fc95e100a`.
The version 9 producer, `IFImage bitmapData`, starts at `0x19753a784` and writes
a header of length `0x30`. Its serialized data may include allocation padding;
cache files contain the header and declared payload.

### Folder image rendering

`src/finder/image.c` resamples the stored RGBA folder images directly into an
`IFImage` at the requested pixel dimensions and scale. Both the plain folder
and completed preview use this path. Native `ISImageBagIcon` rendering applies
a rounded application enclosure on macOS 27, which shrinks the folder and adds
an opaque background. The replacement bypasses that appearance producer and
preserves the folder silhouette and transparent pixels.

A `set` command also rebinds retired folder-preview classes retained by Finder
to that renderer and reloads existing views. Classes still running another
preview runtime are left with that runtime until the owner retires. Restoration puts
the migrated image methods back before the runtime begins its unload grace
period. Finder windows remain open.

`tests/folder-image.c` checks the returned scale and pixel dimensions and compares
transparent and translucent source pixels byte for byte after native decoding.
The test also checks retained-class migration, current-class exclusion and method
restoration.

### Themed folder artwork

With the KDE icon theme enabled, `src/finder/artwork.c` loads the shipped
folder artwork for plain folders and preview backgrounds at all six sizes.
Rendering uses the artwork directly, independent of cached IconServices
folder renditions. Retired preview objects receive the current artwork during
migration.

The runtime reads the theme marker once and caches the images.
Rendering performs no artwork file reads. Unload releases the images and native
image wrappers. With the theme disabled, the original folder image remains
the source.

`make test-folder-artwork AUTO_INSTALL=0` checks both theme states, all sizes
and alpha-bearing images in an isolated home directory.

### Probes

- `build/finder-contract-probe`: Takes an existing output directory, prints method encodings, unslid addresses
  and image UUIDs, and captures 4096 instruction bytes per method.
  The probe generates a plain folder image and resolves the image through an image bag in its
  own process. Existing capture files are refused.

- `build/finder-factory-probe.dylib`: Traces the three URL initializers in the process loading the image.
  The probe appends selector and result-class pairs to
  `/private/tmp/mak4-finder-factory-probe.txt` and restores its hooks after eight
  seconds on the main queue. Keep the image loaded until the process exits.

- `tests/finder-contract.c`: Checks all three factory entry points, restoration and a native decode of
  repainted serialized RGBA pixels in its own process.

## Files

- `build/probe/finder-26B131/`: Exact-build instruction captures, REA responses and local verification output.

## Exit Status

The contract probe and tests return zero on success and nonzero on failure.

## See Also

- [Themes](../Overviews/Themes.md)
- [Native analysis](../Overviews/Research.md)
- [Implementation](../Overviews/Implementation.md)
- [Tests](../Tools/Tests.md)
