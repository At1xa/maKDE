Oxygen close, minimize and zoom buttons in AppKit windows.

**mak4 -b 1** draws the KDE 4 Oxygen window buttons in running apps.
**mak4 -b 0** restores the macOS buttons.
See [Mak4](../Commands/Mak4.md).

### Artwork

`src/buttons/export.c` follows the Oxygen window decoration of KDE 4.11.
The program renders each button at 22 points in five states, light and dark, at two scales.
The images are committed under `assets/buttons`.

### Controller

`src/buttons/controller.c` loads the runtime into each eligible app.

- Eligible app: A regular app, or an accessory `.app` outside the system directories.

- Sandboxed app: Receives sandbox read extensions for the runtime and the artwork.

- Command port: `org.mak4.NAME.PID` takes `set`, `restore` and `verify`.

The controller observes the running applications, so a new app receives the buttons at launch.

### Runtime

`src/buttons/runtime.c` replaces `updateLayerWithFrame:inView:` of `_NSThemeWidgetCell`
and the layout and update methods of `NSThemeWidgetAquaduckVisualProvider`
and `NSThemeWidgetAppearanceBasedVisualProvider`.
All paths remain hooked because AppKit selects a renderer using the application's linked SDK.
Applications linked against SDK 15.5 use the appearance provider on macOS 27.
The replacement sets the Oxygen image for the state of the button as the layer contents.
The visual-provider path removes its native hosted subviews before drawing.

AppKit lights all three buttons when the pointer enters the group.
Oxygen highlights only the button under the pointer.
A tracking area on each button redraws that button on entry and exit.

Restore removes those areas, clears replacement contents and restores both sets of methods.
The tracker class survives image unloading; a reloaded runtime reuses the class
and binds its current callbacks before adding tracking areas.

### Verification

`scripts/buttons-provider-probe.c` captures method encodings, image UUIDs and
4096 instruction bytes for the appearance provider without calling its methods.
The probe takes an existing empty output directory and refuses existing captures.

`scripts/buttons-restore-probe.c` checks native actions, frames, tracking areas,
rendering and restoration across eight cycles and four image reloads.
Build the probe against SDK 15.5 as well as the current SDK to exercise both providers.

### Appearance catalogs

AppKit reads the macOS button artwork from the catalogs in `SystemAppearance.bundle`.
That bundle is on the sealed system volume.
No user setting or environment variable redirects the bundle path.

Replacing the catalogs needs authenticated root turned off, and a macOS update restores the originals.
A redirect inside each app needs the same loading as the runtime.
AppKit would then also light all three buttons together.
mak4 therefore keeps the runtime and does not patch catalogs.

## Files

- `assets/buttons/`: The button images, named `KIND_STATE[_dark]@SCALEx.png`.

- `build/window-buttons.dylib`: The runtime.

## See Also

- [Getting Started](Getting-Started.md)
- [Implementation](Implementation.md)
- [Mak4](../Commands/Mak4.md)
- [Research Index](Research-Index.md)
